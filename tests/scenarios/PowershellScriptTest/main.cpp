//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation. All rights reserved.
// Licensed under the MIT license. See LICENSE file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include <iostream>
#include <sstream>
#include <Windows.h>

#include <test_config.h>
#include <appmodel.h>
#include <algorithm>
#include <ShlObj.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace std::literals;

namespace details
{
    inline std::wstring appmodel_string(LONG(__stdcall *AppModelFunc)(UINT32*, PWSTR))
    {
        // NOTE: `length` includes the null character both as input and output, hence the +1/-1 everywhere
        UINT32 length = MAX_PATH + 1;
        std::wstring result(length - 1, '\0');

        const auto err = AppModelFunc(&length, result.data());
        if ((err != ERROR_SUCCESS) && (err != ERROR_INSUFFICIENT_BUFFER))
        {
            throw_win32(err, "could not retrieve AppModel string");
        }

        assert(length > 0);
        result.resize(length - 1);
        if (err == ERROR_INSUFFICIENT_BUFFER)
        {
            check_win32(AppModelFunc(&length, result.data()));
            result.resize(length - 1);
        }

        return result;
    }
}

bool DoesFileExist(std::filesystem::path localAppData, LPCWSTR fileName)
{
    std::filesystem::path pathToFile = localAppData / fileName;
    return std::filesystem::exists(pathToFile);
}

void RemoveFile(std::filesystem::path localAppData, LPCWSTR fileName)
{
    std::error_code ignored;
    std::filesystem::remove(localAppData / fileName, ignored);
}

// What ReportHost.ps1 wrote about the PowerShell process that ran it.
struct script_host_report
{
    std::wstring edition;           // "Desktop" for Windows PowerShell, "Core" for PowerShell 7
    int majorVersion = 0;
    bool is64Bit = false;
    std::wstring packageFamilyName; // "none" when the process had no package identity
};

constexpr wchar_t c_testPackageFamilyName[] = L"PowershellScriptTest_8wekyb3d8bbwe";
constexpr wchar_t c_powershellPackageFamilyName[] = L"Microsoft.PowerShell_8wekyb3d8bbwe";
constexpr wchar_t c_powershellLtsPackageFamilyName[] = L"Microsoft.PowerShell-LTS_8wekyb3d8bbwe";

// This is deliberately not the launcher's code: the test decides for itself which host it expects.
bool DoesWindowsPowerShellExist()
{
    wchar_t systemDirectory[MAX_PATH]{};
    const UINT length = ::GetSystemDirectoryW(systemDirectory, ARRAYSIZE(systemDirectory));
    if (length == 0 || length >= ARRAYSIZE(systemDirectory))
    {
        return false;
    }

    std::error_code ignored;
    return std::filesystem::is_regular_file(std::filesystem::path(systemDirectory) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe", ignored);
}

// True if the PowerShell 7 app package (MSIX) is registered for this user. The launcher uses it before
// a PowerShell 7 installed from the MSI, and a script run by it has the package identity of PowerShell.
bool IsPowerShell7PackageRegistered()
{
    for (auto packageFamilyName : { c_powershellPackageFamilyName, c_powershellLtsPackageFamilyName })
    {
        UINT32 count = 0;
        UINT32 bufferLength = 0;
        if ((::GetPackagesByPackageFamily(packageFamilyName, &count, nullptr, &bufferLength, nullptr) == ERROR_INSUFFICIENT_BUFFER) && (count > 0))
        {
            return true;
        }
    }

    return false;
}

int ReadScriptHostReport(const std::filesystem::path& reportPath, script_host_report& report)
{
    std::error_code error;
    const auto lastWriteTime = std::filesystem::last_write_time(reportPath, error);
    if (error)
    {
        trace_messages(error_color, L"ERROR: The script did not write ", error_info_color, reportPath.native(), new_line);
        return ERROR_FILE_NOT_FOUND;
    }

    // A file left behind by an earlier run must not make this run pass.
    if ((std::filesystem::file_time_type::clock::now() - lastWriteTime) > std::chrono::minutes(5))
    {
        trace_messages(error_color, L"ERROR: The report is more than five minutes old: ", error_info_color, reportPath.native(), new_line);
        return ERROR_FILE_NOT_FOUND;
    }

    std::ifstream file(reportPath);
    std::string lines[4];
    for (auto& line : lines)
    {
        if (!std::getline(file, line))
        {
            trace_messages(error_color, L"ERROR: The report has fewer than four lines: ", error_info_color, reportPath.native(), new_line);
            return ERROR_INVALID_DATA;
        }

        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
        {
            line.pop_back();
        }
    }

    report.edition = widen(lines[0]);
    report.majorVersion = std::atoi(lines[1].c_str());
    report.is64Bit = (lines[2] == "True");
    report.packageFamilyName = widen(lines[3]);

    trace_messages(L"Script host: ", info_color, report.edition, L" ", std::to_wstring(report.majorVersion),
        console::color::gray, L", 64-bit: ", info_color, widen(lines[2]),
        console::color::gray, L", package family: ", info_color, report.packageFamilyName, new_line);
    return ERROR_SUCCESS;
}

// Checks which PowerShell ran the start script of a script host entry point.
int CheckScriptHost(const std::wstring& testType, const std::filesystem::path& localAppData, LPCWSTR reportFileName)
{
    script_host_report report;
    if (const int readResult = ReadScriptHostReport(localAppData / reportFileName, report); readResult != ERROR_SUCCESS)
    {
        return readResult;
    }

    std::wstring expectedEdition;
    bool expectPowerShellPackage = false;
    if (testType == L"pshostwindowspowershell")
    {
        expectedEdition = L"Desktop";
    }
    else if (testType == L"pshostpwsh")
    {
        expectedEdition = L"Core";
    }
    else
    {
        // No scriptHost: Windows PowerShell, or PowerShell 7 where Windows PowerShell is not installed.
        expectedEdition = DoesWindowsPowerShellExist() ? L"Desktop" : L"Core";
    }

    // The launcher uses the PowerShell 7 app package where there is one, and a script run by it has
    // the identity of that package. Otherwise it uses the MSI install, which keeps the identity of this package.
    if (expectedEdition == L"Core")
    {
        expectPowerShellPackage = IsPowerShell7PackageRegistered();
    }

    int result = ERROR_SUCCESS;
    if (report.edition != expectedEdition)
    {
        trace_messages(error_color, L"ERROR: Expected the script to run in PowerShell edition ", error_info_color, expectedEdition, new_line);
        result = ERROR_ASSERTION_FAILURE;
    }

    if ((report.edition == L"Core") && (report.majorVersion < 7))
    {
        trace_messages(error_color, L"ERROR: Expected PowerShell 7 or later", new_line);
        result = ERROR_ASSERTION_FAILURE;
    }

    // Windows PowerShell has the bitness of the launcher, which is the bitness of this program.
    const bool is64BitTest = (sizeof(void*) == 8);
    if ((report.edition == L"Desktop") && (report.is64Bit != is64BitTest))
    {
        trace_messages(error_color, L"ERROR: Expected Windows PowerShell to have the bitness of the package", new_line);
        result = ERROR_ASSERTION_FAILURE;
    }

    if (expectPowerShellPackage)
    {
        if ((report.packageFamilyName != c_powershellPackageFamilyName) && (report.packageFamilyName != c_powershellLtsPackageFamilyName))
        {
            trace_messages(error_color, L"ERROR: Expected the script to run with the identity of the PowerShell 7 app package", new_line);
            result = ERROR_ASSERTION_FAILURE;
        }
    }
    else if (report.packageFamilyName != c_testPackageFamilyName)
    {
        trace_messages(error_color, L"ERROR: Expected the script to run with the package identity ", error_info_color, c_testPackageFamilyName, new_line);
        result = ERROR_ASSERTION_FAILURE;
    }

    return result;
}

int wmain(int argc, const wchar_t** argv)
{
    auto result = parse_args(argc, argv);
    std::wstring aumid = details::appmodel_string(&::GetCurrentApplicationUserModelId);
    test_initialize("Powershell Script Tests", 1);
    test_begin("Powershell Script Test");

    //get rid of the !
    std::wstring testType = aumid.substr(aumid.find('!') + 1);
    std::transform(testType.begin(), testType.end(), testType.begin(), towlower);

    TCHAR localAppDataPath[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localAppDataPath);
    bool doesHelloExist = DoesFileExist(localAppDataPath, L"Hello.txt");
    bool doesArgumentExist = DoesFileExist(localAppDataPath, L"Argument.txt");


    if (testType.compare(L"psonlystart") == 0)
    {
        if (!doesHelloExist)
        {
            result = ERROR_FILE_NOT_FOUND;
        }
    }
    else if (testType.compare(L"psbothstartingfirst") == 0)
    {
        if (!doesHelloExist)
        {
            result = ERROR_FILE_NOT_FOUND;
        }
    }
    else if (testType.compare(L"psscriptwitharg") == 0)
    {
        if (!doesArgumentExist)
        {
            result = ERROR_FILE_NOT_FOUND;
        }
    }
    else if (testType.compare(L"pswaitforscripttofinish") == 0)
    {
       result = ERROR_ASSERTION_FAILURE;
       if (!doesHelloExist) 
       {
           // wait for 5sec and check if file exists
           Sleep(5000);
           doesHelloExist = DoesFileExist(localAppDataPath, L"Hello.txt");
           if (!doesHelloExist)
           {
               result = ERROR_FILE_NOT_FOUND;
           }
           else
           {
               result = ERROR_SUCCESS;
           }
       }
       else
       {
           std::wcout << error_text() << L"ERROR: Script executed before application start. \n";
       }
    }
    else if (testType.compare(L"pshostdefault") == 0)
    {
        result = CheckScriptHost(testType, localAppDataPath, L"ScriptHost-PSHostDefault.txt");
    }
    else if (testType.compare(L"pshostwindowspowershell") == 0)
    {
        result = CheckScriptHost(testType, localAppDataPath, L"ScriptHost-PSHostWindowsPowerShell.txt");
    }
    else if (testType.compare(L"pshostpwsh") == 0)
    {
        result = CheckScriptHost(testType, localAppDataPath, L"ScriptHost-PSHostPwsh.txt");
    }
    else if (testType.compare(L"pshostunfixed") == 0)
    {
        // Started without the launcher, so no script runs and there is no report: this entry point is expected to fail.
        result = CheckScriptHost(testType, localAppDataPath, L"ScriptHost-PSHostUnfixed.txt");
    }


    RemoveFile(localAppDataPath, L"Hello.txt");
    RemoveFile(localAppDataPath, L"Argument.txt");
    RemoveFile(localAppDataPath, L"ScriptHost-PSHostDefault.txt");
    RemoveFile(localAppDataPath, L"ScriptHost-PSHostWindowsPowerShell.txt");
    RemoveFile(localAppDataPath, L"ScriptHost-PSHostPwsh.txt");
    RemoveFile(localAppDataPath, L"ScriptHost-PSHostUnfixed.txt");

    test_end(result);

    test_cleanup();

    return result;
}
