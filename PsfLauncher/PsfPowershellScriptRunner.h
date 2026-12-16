#pragma once
#include "psf_runtime.h"
#include "StartProcessHelper.h"
#include <wil\resource.h>
#include <known_folders.h>
#include "proc_helper.h"
#include "psf_tracelogging.h"
#include <appmodel.h>
#include <string_view>
#include <vector>

#ifndef SW_SHOW
	#define SW_SHOW 5
#endif

#ifndef SW_HIDE
	#define SW_HIDE 0
#endif


class PsfPowershellScriptRunner
{
public:
	PsfPowershellScriptRunner() = default;

	void Initialize(const psf::json_object* appConfig, const std::filesystem::path& currentDirectory, const std::filesystem::path& packageRootDirectory)
	{
		auto startScriptInformationObject = PSFQueryStartScriptInfo();
		auto endScriptInformationObject = PSFQueryEndScriptInfo();

		//A scriptHost value that is not supported is a configuration error, whether or not the application has scripts.
		const ScriptHostSetting scriptHostSetting = GetScriptHostSetting(appConfig);

		//If we want to run at least one script make sure the script host is installed on the computer.
		//Scripts are run with this exact file, so the PowerShell that was checked is the one that runs.
		if (startScriptInformationObject || endScriptInformationObject)
		{
			SelectScriptHost(scriptHostSetting);
			LogString("Script host", m_powershellPath.c_str());
		}

		bool stopOnScriptError = false;
		auto stopOnScriptErrorObject = appConfig->try_get("stopOnScriptError");
		if (stopOnScriptErrorObject)
		{
			stopOnScriptError = stopOnScriptErrorObject->as_boolean().get();
		}

		std::wstring scriptExecutionMode = L"";
		auto scriptExecutionModeObject = appConfig->try_get("scriptExecutionMode");  // supports options like "-ExecutionPolicy ByPass"
		if (scriptExecutionModeObject)
		{
			scriptExecutionMode = scriptExecutionModeObject->as_string().wstring();
		}

		// Note: the following path must be kept in sync with the FileRedirectionFixup PathRedirection.cpp
		std::filesystem::path writablePackageRootPath = psf::known_folder(FOLDERID_LocalAppData) / std::filesystem::path(L"Packages") / psf::current_package_family_name() / LR"(LocalCache\Local\Microsoft\WritablePackageRoot)";

		if (startScriptInformationObject)
		{
			this->m_startingScriptInformation = MakeScriptInformation(startScriptInformationObject, stopOnScriptError, scriptExecutionMode, currentDirectory, packageRootDirectory, writablePackageRootPath);
			this->m_startingScriptInformation.doesScriptExistInConfig = true;
		}

		if (endScriptInformationObject)
		{
			//Ending script ignores stopOnScriptError.  Keep it the default value
			this->m_endingScriptInformation = MakeScriptInformation(endScriptInformationObject, false, scriptExecutionMode, currentDirectory, packageRootDirectory, writablePackageRootPath);
			this->m_endingScriptInformation.doesScriptExistInConfig = true;

			//Ending script ignores this value.  Keep true to make sure
			//script runs on the current thread.
			this->m_endingScriptInformation.waitForScriptToFinish = true;
			this->m_endingScriptInformation.stopOnScriptError = false;
		}
	}

	//RunStartingScript should return an error only if stopOnScriptError is true
	void RunStartingScript()
	{
		LogString("StartingScript commandString", this->m_startingScriptInformation.commandString.c_str());
		LogString("StartingScript currentDirectory", this->m_startingScriptInformation.currentDirectory.c_str());
		if (this->m_startingScriptInformation.waitForScriptToFinish)
		{
			Log("StartingScript waitForScriptToFinish=true");
		}
		else
		{
			Log("StartingScript waitForScriptToFinish=false");
		}
		RunScript(this->m_startingScriptInformation);
	}

	void RunEndingScript()
	{
		LogString("EndingScript commandString", this->m_endingScriptInformation.commandString.c_str());
		LogString("EndingScript currentDirectory", this->m_endingScriptInformation.currentDirectory.c_str());
		RunScript(this->m_endingScriptInformation);
	}

private:
	struct ScriptInformation
	{
		std::wstring scriptPath;
		std::wstring commandString;
		DWORD timeout = INFINITE;
		bool shouldRunOnce = true;
		int showWindowAction = SW_HIDE;
		bool waitForScriptToFinish = true;
		bool stopOnScriptError = false;
		std::filesystem::path currentDirectory;
		std::filesystem::path packageRoot;
		bool doesScriptExistInConfig = false;
	};

	ScriptInformation m_startingScriptInformation;
	ScriptInformation m_endingScriptInformation;
	ProcThreadAttributeList m_AttributeList;

	// The value of "scriptHost" in the application's configuration.
	enum class ScriptHostSetting
	{
		NotSet,             // Windows PowerShell, or PowerShell 7 where Windows PowerShell is not installed
		WindowsPowerShell,  // "windowsPowerShell"
		PowerShell7         // "pwsh"
	};

	// The full path of the script host that runs the scripts, and its file name.
	std::filesystem::path m_powershellPath;
	std::wstring m_powershellFileName;

	void RunScript(ScriptInformation& script)
	{
		if (!script.doesScriptExistInConfig)
		{
			return;
		}

		THROW_HR_IF(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), !DoesScriptExist(script.scriptPath, script.currentDirectory));

		bool canScriptRun = false;
		THROW_IF_FAILED(CheckIfShouldRun(script.shouldRunOnce, canScriptRun));

		if (!canScriptRun)
		{
			return;
		}

		DWORD exitCode = ERROR_SUCCESS;
		if (script.waitForScriptToFinish)
		{
			//The script host is passed as the application name, so Windows does not work it out from the command line.
			HRESULT startScriptResult = StartProcess(m_powershellPath.c_str(), script.commandString.data(), script.currentDirectory.c_str(), script.showWindowAction, script.timeout, m_AttributeList.get(), &exitCode);

			if (script.stopOnScriptError)
			{
				THROW_IF_FAILED(startScriptResult);
			}
		}
		else
		{
			//We don't want to stop on an error and we want to run async
			std::thread pwrShellThread = std::thread(StartProcess, m_powershellPath.c_str(), script.commandString.data(), script.currentDirectory.c_str(), script.showWindowAction, script.timeout, m_AttributeList.get(), &exitCode);
			pwrShellThread.detach();
		}

		if (exitCode != ERROR_SUCCESS)
		{
			// when powershell fails to run, reset first run of the powershell(when "runOnce" is set) till powershell successfully runs once
			THROW_IF_FAILED(resetFirstRunStatus(script.shouldRunOnce));
		}

		DWORD execPolicyFailExitCode = 0x01;
		if (exitCode == execPolicyFailExitCode)
		{
			MessageBoxEx(NULL, (script.scriptPath + std::wstring(L" failed due to an execution policy restriction. To change the executing policy, execute \"Set-ExecutionPolicy -ExecutionPolicy RemoteSigned -Scope LocalMachine\" and re-run the application.")).c_str(), L"Package Support Framework", MB_OK | MB_ICONWARNING, 0);
		}
		else if (exitCode != ERROR_SUCCESS) 
		{
			std::wstring exitCodeStr = std::to_wstring(exitCode);
			MessageBoxEx(NULL, (script.scriptPath + std::wstring(L" execution failed with Exit Code ") + exitCodeStr + std::wstring(L". To fix this, please run ") + script.scriptPath + std::wstring(L" standalone in a PowerShell window and confirm that the value of $LASTEXITCODE is 0 (Success) before using it with PSF.")).c_str(), L"Package Support Framework", MB_OK | MB_ICONWARNING, 0);
		}

		const wchar_t* scriptType = (&script == &(this->m_startingScriptInformation)) ? L"StartScript" : L"EndScript";
		psf::TraceLogScriptInformation(scriptType, script.scriptPath.c_str(), script.commandString.c_str(), script.waitForScriptToFinish,
										script.timeout, script.shouldRunOnce, script.showWindowAction, exitCode);
	}

	ScriptInformation MakeScriptInformation(const psf::json_object* scriptInformation, bool stopOnScriptError, std::wstring scriptExecutionMode, std::filesystem::path currentDirectory, std::filesystem::path packageRoot, std::filesystem::path packageWritableRoot)
	{
		ScriptInformation scriptStruct;
		scriptStruct.scriptPath = ReplacePsuedoRootVariables(GetScriptPath(*scriptInformation), packageRoot, packageWritableRoot);
		scriptStruct.commandString = ReplacePsuedoRootVariables(MakeCommandString(*scriptInformation, scriptExecutionMode, scriptStruct.scriptPath, packageRoot), packageRoot, packageWritableRoot);
		scriptStruct.timeout = GetTimeout(*scriptInformation);
		scriptStruct.shouldRunOnce = GetRunOnce(*scriptInformation);
		scriptStruct.showWindowAction = GetShowWindowAction(*scriptInformation);
		scriptStruct.waitForScriptToFinish = GetWaitForScriptToFinish(*scriptInformation);
		scriptStruct.stopOnScriptError = stopOnScriptError;
		scriptStruct.currentDirectory = currentDirectory;
		scriptStruct.packageRoot = packageRoot;

		//Async script run with a termination on failure is not a supported scenario.
		//Supporting this scenario would mean force terminating an executing user process
		//if the script fails.
		if (stopOnScriptError && !scriptStruct.waitForScriptToFinish)
		{
			THROW_HR_MSG(HRESULT_FROM_WIN32(ERROR_BAD_CONFIGURATION), "PSF does not allow stopping on a script error and running asynchronously.  Please either remove stopOnScriptError or add a wait");
		}

		return scriptStruct;
	}


	std::wstring ReplacePsuedoRootVariables(std::wstring inString, std::filesystem::path packageRoot, std::filesystem::path packageWritableRoot)
	{
		//Allow for a substitution in the strings for a new pseudo variable %MsixPackageRoot% so that arguments can point to files
		//inside the package using a syntax relative to the package root rather than rely on VFS pathing which can't kick in yet.
		std::wstring outString = inString;
		std::wstring var2rep1 = L"%MsixPackageRoot%";
		std::wstring var2rep2 = L"%MsixWritablePackageRoot%";

		std::wstring::size_type pos1 = 0u;
		std::wstring repargs1 = packageRoot.c_str();
		while ((pos1 = outString.find(var2rep1, pos1)) != std::string::npos) {
			outString.replace(pos1, var2rep1.length(), repargs1);
			pos1 += repargs1.length();
		}
		std::wstring::size_type pos2 = 0u;
		std::wstring repargs2 = packageWritableRoot.c_str();
		while ((pos2 = outString.find(var2rep2, pos2)) != std::string::npos) {
			outString.replace(pos2, var2rep2.length(), repargs2);
			pos2 += repargs2.length();
		}
		return outString;
	}

	std::wstring Dequote(std::wstring inString)
	{
		// Remove quotation-like marks around edges of a string reference to a file, if present.
		if (inString.length() > 2)
		{
			if (inString[0] == L'\"' && inString[inString.length() - 1] == L'\"')
			{
				return inString.substr(1, inString.length() - 2);
			}
			if (inString[0] == L'\'' && inString[inString.length() - 1] == L'\'')
			{
				return inString.substr(1, inString.length() - 2);
			}
			if (inString.length() > 4)
			{
				// Check for Powershell style references too
				if (inString[0] == L'`' && inString[1] == L'\'' && inString[inString.length() - 2] == L'`' && inString[inString.length() - 1] == L'\'')
				{
					return inString.substr(2, inString.length() - 4);
				}
				if (inString[0] == L'`' && inString[1] == L'\"' && inString[inString.length() - 2] == L'`' && inString[inString.length() - 1] == L'\"')
				{
					return inString.substr(2, inString.length() - 4);
				}
			}
		}
		return inString;
	}

	std::wstring EscapeFilenameForPowerShell(std::filesystem::path inputPath)
	{
		std::wstring outString = inputPath.c_str();
		std::wstring::size_type pos = 0u;
		std::wstring var2rep = L" ";
		std::wstring repargs = L"` ";
		while ((pos = outString.find(var2rep, pos)) != std::string::npos) {
			outString.replace(pos, var2rep.length(), repargs);
			pos += repargs.length();
		}
		return outString;

	}

	std::wstring MakeCommandString(const psf::json_object& scriptInformation, const std::wstring& scriptExecutionMode, const std::wstring& scriptPath, const std::filesystem::path packageRoot)
	{
		std::filesystem::path SSWrapper = L"StartingScriptWrapper.ps1";
		if (!std::filesystem::exists(SSWrapper))
		{
			// The wrapper isn't in this folder, so we should search for it elewhere in the package.
			for (const auto& file : std::filesystem::recursive_directory_iterator(packageRoot))
			{
				if (file.path().filename().compare(SSWrapper) == 0)
				{
					SSWrapper = file.path();
				}
			}

			if (!std::filesystem::exists(SSWrapper))
			{				
				MessageBoxEx(NULL, L"'StartingScriptWrapper.ps1' was not found. This is required to run the PowerShell scripts through PSF. The app might continue to run but not behave as expected. Kindly add it inside the package and re-install the application.", L"MSIX Packet Support Framework", MB_OK | MB_ICONWARNING, 0);
			}
		}
		std::wstring commandString = L"\"" + m_powershellPath.native() + L"\" ";
		commandString.append(scriptExecutionMode);
		commandString.append(L" -file \"" + SSWrapper.native() + L"\" "); /// StartingScriptWrapper.ps1 ");
		commandString.append(L"\"");


		// ScriptWrapper uses invoke-expression so we need the expression to launch another powershell to run a file with arguments.
		// $PSHOME is the folder of the PowerShell that runs the wrapper, so this starts the same file again.
		// The path itself is not written here: a folder name can contain an apostrophe, and PowerShell also treats
		// the typographic apostrophes as the end of a single-quoted string.
		commandString.append(L"& (Join-Path $PSHOME \'" + m_powershellFileName + L"\') ");
		commandString.append(scriptExecutionMode);
		commandString.append(L" -file ");

		const std::filesystem::path dequotedScriptPath = Dequote(scriptPath);
		std::wstring fixed4PowerShell = dequotedScriptPath; // EscapeFilenameForPowerShell(dequotedScriptPath);
		if (dequotedScriptPath.is_absolute())
		{
			commandString.append(L"\'");
			commandString.append(fixed4PowerShell);
			commandString.append(L"\'");
		}
		else
		{
			commandString.append(L"\'");
			commandString.append(L".\\");
			commandString.append(fixed4PowerShell);
			commandString.append(L"\'");
		}

		//Script arguments are optional.
		auto scriptArgumentsJObject = scriptInformation.try_get("scriptArguments");
		if (scriptArgumentsJObject)
		{
			commandString.append(L" ");
			commandString.append(scriptArgumentsJObject->as_string().wide());
		}

		//Add ending quote for the script inside a string literal.
		commandString.append(L"\"");

		return commandString;
	}

	const std::wstring GetScriptPath(const psf::json_object& scriptInformation) const
	{
		//.get throws if the key does not exist.
		return scriptInformation.get("scriptPath").as_string().wide();
	}

	DWORD GetTimeout(const psf::json_object& scriptInformation)
	{
		auto timeoutObject = scriptInformation.try_get("timeout");
		if (timeoutObject)
		{
			//Timout needs to be in milliseconds.
			//Multiple seconds from config by milliseconds.
			return (DWORD)(1000 * timeoutObject->as_number().get_unsigned());
		}

		return INFINITE;
	}

	bool DoesScriptExist(const std::wstring& scriptPath, std::filesystem::path currentDirectory)
	{
		std::filesystem::path powershellScriptPath(scriptPath);
		bool doesScriptExist = false;
		//The file might be on a network drive.
		doesScriptExist = std::filesystem::exists(powershellScriptPath);

		//Check on local computer.
		if (!doesScriptExist)
		{
			doesScriptExist = std::filesystem::exists(currentDirectory / powershellScriptPath);
		}

		return doesScriptExist;
	}

	bool GetRunOnce(const psf::json_object& scriptInformation)
	{
		auto runOnceObject = scriptInformation.try_get("runOnce");
		if (runOnceObject)
		{
			return runOnceObject->as_boolean().get();
		}

		return true;
	}

	int GetShowWindowAction(const psf::json_object& scriptInformation)
	{
		auto showWindowObject = scriptInformation.try_get("showWindow");
		if (showWindowObject)
		{
			bool showWindow = showWindowObject->as_boolean().get();
			if (showWindow)
			{
				//5 in SW_SHOW.
				return SW_SHOW;
			}
		}

		return SW_HIDE;
	}

	bool GetWaitForScriptToFinish(const psf::json_object& scriptInformation)
	{
		auto waitForStartingScriptToFinishObject = scriptInformation.try_get("waitForScriptToFinish");
		if (waitForStartingScriptToFinishObject)
		{
			return waitForStartingScriptToFinishObject->as_boolean().get();
		}

		return true;
	}

	HRESULT CheckIfShouldRun(bool shouldRunOnce, bool& shouldScriptRun)
	{
		shouldScriptRun = true;
		if (shouldRunOnce)
		{
			std::wstring runOnceSubKey = L"SOFTWARE\\";
			runOnceSubKey.append(psf::current_package_full_name());
			runOnceSubKey.append(L"\\PSFScriptHasRun ");

			DWORD keyDisposition;
			wil::unique_hkey registryHandle;
			LSTATUS createResult = RegCreateKeyExW(HKEY_CURRENT_USER, runOnceSubKey.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr, &registryHandle, &keyDisposition);

			if (createResult != ERROR_SUCCESS)
			{
				return createResult;
			}

			if (keyDisposition == REG_OPENED_EXISTING_KEY)
			{
				shouldScriptRun = false;
			}
		}
		
		return S_OK;
	}

	// resets first run status of powershell by deleting "PSFScriptHasRun" registry key in appplication package hive. 
	HRESULT resetFirstRunStatus(bool shouldRunOnce)
	{
		if (shouldRunOnce)
		{
			std::wstring runOnceSubKey = L"SOFTWARE\\";
			runOnceSubKey.append(psf::current_package_full_name());
			runOnceSubKey.append(L"\\PSFScriptHasRun ");

			LSTATUS deleteResult = RegDeleteKeyExW(HKEY_CURRENT_USER, runOnceSubKey.c_str(), KEY_WOW64_64KEY, 0);

			if (deleteResult != ERROR_SUCCESS)
			{
				return deleteResult;
			}
		}

		return S_OK;
	}

	// Reads "scriptHost" from the application's configuration.
	// Anything other than the two supported values is an error that names the setting.
	static ScriptHostSetting GetScriptHostSetting(const psf::json_object* appConfig)
	{
		auto scriptHostObject = appConfig->try_get("scriptHost");
		if (!scriptHostObject)
		{
			return ScriptHostSetting::NotSet;
		}

		// as_string() on another type throws an error that does not name the setting, so check the type here.
		if (auto scriptHostString = scriptHostObject->try_as_string())
		{
			const std::wstring_view scriptHost = scriptHostString->wstring();
			const iwstring_view scriptHostView(scriptHost.data(), scriptHost.size());
			if (scriptHostView == L"windowsPowerShell"_isv)
			{
				return ScriptHostSetting::WindowsPowerShell;
			}
			if (scriptHostView == L"pwsh"_isv)
			{
				return ScriptHostSetting::PowerShell7;
			}
		}

		THROW_HR_MSG(HRESULT_FROM_WIN32(ERROR_BAD_CONFIGURATION), "The scriptHost value in config.json is not supported.  Use windowsPowerShell or pwsh, or remove scriptHost");
	}

	// Chooses the script host and keeps its path in m_powershellPath. Throws if no host that the setting allows is installed.
	void SelectScriptHost(ScriptHostSetting scriptHostSetting)
	{
		std::filesystem::path powershellPath;
		const wchar_t* powershellFileName = L"powershell.exe";

		switch (scriptHostSetting)
		{
		case ScriptHostSetting::WindowsPowerShell:
			powershellPath = GetPowershellPath();
			THROW_HR_IF_MSG(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), powershellPath.empty(), "Windows PowerShell is not installed.  The scripts of this application need Windows PowerShell (scriptHost is windowsPowerShell in config.json)");
			break;

		case ScriptHostSetting::PowerShell7:
			powershellFileName = L"pwsh.exe";
			powershellPath = GetPowerShell7Path();
			THROW_HR_IF_MSG(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), powershellPath.empty(), "PowerShell 7 is not installed.  The scripts of this application need PowerShell 7 (scriptHost is pwsh in config.json)");
			break;

		default:
			// No setting: Windows PowerShell, as before. Where it is not installed, fall back to PowerShell 7.
			powershellPath = GetPowershellPath();
			if (powershellPath.empty())
			{
				powershellFileName = L"pwsh.exe";
				powershellPath = GetPowerShell7Path();
			}
			THROW_HR_IF_MSG(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), powershellPath.empty(), "PowerShell is not installed.  Please install PowerShell to run scripts in PSF");
			break;
		}

		m_powershellPath = powershellPath;
		m_powershellFileName = powershellFileName;
	}

	// Returns the full path to PowerShell 7, or an empty path if it is not installed.
	// The app package (MSIX) is used first: it is the only form of PowerShell 7 from version 7.7, and the form
	// that is included in Windows. The MSI install of an earlier version is used where there is no app package.
	// A script that the app package runs has the package identity of PowerShell, not of the application.
	static std::filesystem::path GetPowerShell7Path()
	{
		std::filesystem::path powershellPath = GetPackagedPowerShell7Path();
		if (powershellPath.empty())
		{
			powershellPath = GetRegisteredPowerShell7Path();
		}

		return powershellPath;
	}

	// Returns the full path to Windows PowerShell, or an empty path if it is not there.
	// The legacy HKLM\SOFTWARE\Microsoft\PowerShell registry values are not checked: removing
	// PowerShell 2.0 deletes PowerShell\1\Install but leaves the key in place (GitHub issues #260 and #262).
	static std::filesystem::path GetPowershellPath()
	{
		wchar_t systemDirectory[MAX_PATH]{};
		const UINT length = GetSystemDirectoryW(systemDirectory, ARRAYSIZE(systemDirectory));
		if (length == 0 || length >= ARRAYSIZE(systemDirectory))
		{
			return {};
		}

		// For a 32-bit launcher on 64-bit Windows, WOW64 file system redirection maps this to SysWOW64,
		// which has its own copy of powershell.exe.
		const std::filesystem::path powershellPath = std::filesystem::path(systemDirectory) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
		if (!IsExistingFile(powershellPath))
		{
			return {};
		}

		return powershellPath;
	}

	// Returns the full path to the PowerShell 7 that has a machine-wide registration, or an empty path.
	// The PowerShell 7 MSI writes the path of pwsh.exe to this value. Changing it needs administrator rights.
	// A script that this PowerShell 7 runs keeps the package identity of the application.
	// The per-user key under HKEY_CURRENT_USER is not read: any program running as the user can change it.
	static std::filesystem::path GetRegisteredPowerShell7Path()
	{
		return ReadRegisteredPowerShell7Path(HKEY_LOCAL_MACHINE, LR"(SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\pwsh.exe)");
	}

	static std::filesystem::path ReadRegisteredPowerShell7Path(HKEY rootKey, const wchar_t* subKey)
	{
		// Read only. The key is opened for query, so a missing key is never created.
		wil::unique_hkey key;
		if (RegOpenKeyExW(rootKey, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
		{
			return {};
		}

		// Only a plain string (REG_SZ) is accepted. An expandable string is refused and nothing is expanded:
		// %ProgramFiles% would expand differently in a 32-bit launcher. RRF_NOEXPAND is needed for that:
		// without it RegGetValue expands an expandable string and reports it as a plain one.
		const DWORD stringNotExpanded = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
		DWORD valueType = REG_NONE;
		DWORD sizeInBytes = 0;
		if ((RegGetValueW(key.get(), nullptr, nullptr, stringNotExpanded, &valueType, nullptr, &sizeInBytes) != ERROR_SUCCESS) || (valueType != REG_SZ) || (sizeInBytes < sizeof(wchar_t)))
		{
			return {};
		}

		std::wstring registeredPath(sizeInBytes / sizeof(wchar_t), L'\0');
		if ((RegGetValueW(key.get(), nullptr, nullptr, stringNotExpanded, &valueType, registeredPath.data(), &sizeInBytes) != ERROR_SUCCESS) || (valueType != REG_SZ))
		{
			return {};
		}
		registeredPath.resize(wcsnlen(registeredPath.c_str(), registeredPath.size()));

		// It must be a fully qualified path on a drive, with no quotes, and the file must be named pwsh.exe.
		// Arguments after the path, or a path to another file, give a different file name and are refused.
		const bool startsWithDrive = (registeredPath.size() > 3) &&
			(((registeredPath[0] >= L'A') && (registeredPath[0] <= L'Z')) || ((registeredPath[0] >= L'a') && (registeredPath[0] <= L'z'))) &&
			(registeredPath[1] == L':') && (registeredPath[2] == L'\\');
		if (!startsWithDrive || (registeredPath.find(L'"') != std::wstring::npos))
		{
			return {};
		}

		const std::filesystem::path powershellPath(registeredPath);
		const std::wstring fileName = powershellPath.filename().native();
		if (iwstring_view(fileName.data(), fileName.size()) != L"pwsh.exe"_isv)
		{
			return {};
		}

		if (!IsExistingFile(powershellPath))
		{
			return {};
		}

		return powershellPath;
	}

	// Returns the full path to pwsh.exe in the app package (MSIX) of PowerShell 7, or an empty path.
	// A script that this PowerShell 7 runs has the package identity of PowerShell, not of the application.
	static std::filesystem::path GetPackagedPowerShell7Path()
	{
		// The package names of the stable release and of the long-term-servicing release.
		for (const wchar_t* packageFamilyName : { L"Microsoft.PowerShell_8wekyb3d8bbwe", L"Microsoft.PowerShell-LTS_8wekyb3d8bbwe" })
		{
			const std::filesystem::path powershellPath = FindPowerShell7InPackageFamily(packageFamilyName);
			if (!powershellPath.empty())
			{
				return powershellPath;
			}
		}

		return {};
	}

	static std::filesystem::path FindPowerShell7InPackageFamily(const wchar_t* packageFamilyName)
	{
		// GetStagedPackageOrigin is exported by kernelbase.dll only. Without it the package is not used.
		using GetStagedPackageOriginFunction = LONG(WINAPI*)(PCWSTR, PackageOrigin*);
		const HMODULE kernelBase = GetModuleHandleW(L"kernelbase.dll");
		const auto getStagedPackageOrigin = kernelBase ? reinterpret_cast<GetStagedPackageOriginFunction>(GetProcAddress(kernelBase, "GetStagedPackageOrigin")) : nullptr;
		if (!getStagedPackageOrigin)
		{
			return {};
		}

		// The packages of this family that are registered for the user the launcher runs as.
		UINT32 packageCount = 0;
		UINT32 bufferLength = 0;
		if ((GetPackagesByPackageFamily(packageFamilyName, &packageCount, nullptr, &bufferLength, nullptr) != ERROR_INSUFFICIENT_BUFFER) || (packageCount == 0) || (bufferLength == 0))
		{
			return {};
		}

		std::vector<PWSTR> packageFullNames(packageCount);
		std::vector<wchar_t> buffer(bufferLength);
		if (GetPackagesByPackageFamily(packageFamilyName, &packageCount, packageFullNames.data(), &bufferLength, buffer.data()) != ERROR_SUCCESS)
		{
			return {};
		}

		std::filesystem::path newestPath;
		UINT64 newestVersion = 0;
		for (UINT32 index = 0; index < packageCount; ++index)
		{
			const PCWSTR packageFullName = packageFullNames[index];

			// Only a package signed by the Store or shipped with Windows. Its files are in a folder that
			// users cannot change. A package registered from a folder in developer mode can use the same
			// name, but it has another origin and its files can be anywhere.
			PackageOrigin origin = PackageOrigin_Unknown;
			if ((getStagedPackageOrigin(packageFullName, &origin) != ERROR_SUCCESS) || ((origin != PackageOrigin_Store) && (origin != PackageOrigin_Inbox)))
			{
				continue;
			}

			std::aligned_storage_t<sizeof(PACKAGE_ID) + (PACKAGE_FULL_NAME_MAX_LENGTH + 1) * sizeof(wchar_t) * 4, alignof(PACKAGE_ID)> packageIdStorage;
			UINT32 packageIdLength = sizeof(packageIdStorage);
			if (PackageIdFromFullName(packageFullName, PACKAGE_INFORMATION_BASIC, &packageIdLength, reinterpret_cast<BYTE*>(&packageIdStorage)) != ERROR_SUCCESS)
			{
				continue;
			}
			const UINT64 version = reinterpret_cast<const PACKAGE_ID*>(&packageIdStorage)->version.Version;

			UINT32 pathLength = 0;
			if ((GetPackagePathByFullName(packageFullName, &pathLength, nullptr) != ERROR_INSUFFICIENT_BUFFER) || (pathLength == 0))
			{
				continue;
			}
			std::wstring packagePath(pathLength, L'\0');
			if (GetPackagePathByFullName(packageFullName, &pathLength, packagePath.data()) != ERROR_SUCCESS)
			{
				continue;
			}
			packagePath.resize(wcsnlen(packagePath.c_str(), packagePath.size()));

			const std::filesystem::path powershellPath = std::filesystem::path(packagePath) / L"pwsh.exe";
			if (!IsExistingFile(powershellPath))
			{
				continue;
			}

			if (newestPath.empty() || (version > newestVersion))
			{
				newestPath = powershellPath;
				newestVersion = version;
			}
		}

		return newestPath;
	}

	static bool IsExistingFile(const std::filesystem::path& path)
	{
		const DWORD attributes = GetFileAttributesW(path.c_str());
		return (attributes != INVALID_FILE_ATTRIBUTES) && ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
	}

};