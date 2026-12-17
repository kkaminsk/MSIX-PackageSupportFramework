# Handoff branch: local planning files for the scriptHost work

This branch is **not for merging**. It is `feature/pwsh-script-host` plus one commit that adds files
which are deliberately kept out of every other branch (they are listed in `.git/info/exclude`):

- `openspec/` - the OpenSpec changes `add-pwsh-script-host` (proposal, design, spec delta, and `tasks.md`
  with the results of every check that was run) and `fix-powershell-detection`.
- `CLAUDE.md` - notes for Claude Code about this repository.
- `openspec/changes/add-pwsh-script-host/local-tools/` - helper scripts used for testing.

## Resume on another machine

```
git clone https://github.com/kkaminsk/MSIX-PackageSupportFramework.git
cd MSIX-PackageSupportFramework
git remote add upstream https://github.com/microsoft/MSIX-PackageSupportFramework.git
git fetch --all
git switch feature/pwsh-script-host
git restore --source origin/handoff/openspec --worktree -- openspec CLAUDE.md
```

`git restore --worktree` writes the files without staging them. Then add these lines to
`.git/info/exclude` so they stay out of git:

```
CLAUDE.md
.claude/
.agents/
openspec/
```

Check with `openspec validate add-pwsh-script-host --strict`. The open tasks are 4.1 to 4.12 and 5.1 in
`openspec/changes/add-pwsh-script-host/tasks.md`; they need a virtual machine or administrator rights.

## local-tools

- `psf-tools.ps1`: functions to build the solutions, lay out a test scenario from its `FileMapping.txt`,
  register it without administrator rights (`Add-AppxPackage -Register`, needs Windows developer mode),
  start an entry point, capture the launcher's debug output, dismiss error boxes, and run `TestRunner`.
  The repository path and the Visual Studio path at the top of the functions are for the machine it was
  written on and need changing.
- `ProbeContext.ps1`: a start script that reports what a script sees and where its writes land under
  each PowerShell host.

## Temporary launcher switches

`Invoke-HostCase` in `psf-tools.ps1` simulates machine states that need administrator rights. It writes
`psf-local-test.txt` (UTF-16, `name=value` lines) into the package folder, and a **local-only** build of
the launcher reads it. The switches are not in the repository and must never be committed. To use them,
keep a clean copy of `PsfLauncher/PsfPowershellScriptRunner.h`, add the lines below, build, test, then
restore the copy, set its timestamp to now (otherwise msbuild does not rebuild) and build again.

Before `GetPowershellPath`:

```cpp
static std::wstring LocalTestSetting(const wchar_t* name)
{
	wchar_t modulePath[MAX_PATH]{};
	GetModuleFileNameW(nullptr, modulePath, ARRAYSIZE(modulePath));
	const std::filesystem::path settingsFile = std::filesystem::path(modulePath).parent_path() / L"psf-local-test.txt";
	FILE* file = nullptr;
	if ((_wfopen_s(&file, settingsFile.c_str(), L"rt, ccs=UTF-16LE") != 0) || !file) { return {}; }
	std::wstring value;
	const std::wstring prefix = std::wstring(name) + L"=";
	wchar_t line[2048]{};
	while (fgetws(line, ARRAYSIZE(line), file) != nullptr)
	{
		std::wstring text = line;
		while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r')) { text.pop_back(); }
		if (text.compare(0, prefix.size(), prefix) == 0) { value = text.substr(prefix.size()); }
	}
	fclose(file);
	return value;
}
```

First line of the three lookup functions:

```cpp
// GetPowershellPath: treat Windows PowerShell as missing
if (LocalTestSetting(L"skipWindowsPowerShell") == L"1") { return {}; }
// GetRegisteredPowerShell7Path: treat the MSI registration as missing
if (LocalTestSetting(L"skipRegistered") == L"1") { return {}; }
```

Example: `Invoke-HostCase 'no Windows PowerShell' x64 @{ skipWindowsPowerShell = 1 } 'PSHostDefault','PSHostPwsh' $config`,
with `$config` from `New-HostCaseConfig`. The test program's own checks are not switched, so under
`TestRunner` a simulated state makes `PSHostDefault` fail by design; read the report lines instead.
