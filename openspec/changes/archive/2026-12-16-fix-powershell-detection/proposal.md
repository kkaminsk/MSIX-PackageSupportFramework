# Proposal

## Why

Any package that sets a PSF `startScript` or `endScript` fails to launch with "The system cannot find the file specified" (0x80070002) on machines where Windows PowerShell 2.0 has been removed. Microsoft removed it from Windows 11 24H2 as of August 2025 and from Windows Server 2025 as of September 2025, so ordinary, patched machines are affected and packages are breaking in production (GitHub #260, and its duplicate #262, which came from a Microsoft support case; Linear OSS-1 / OSS-29).

PsfLauncher decides whether PowerShell is installed by reading `HKLM\SOFTWARE\Microsoft\PowerShell\1\Install`. Removing PowerShell 2.0 deletes that value but leaves the key, so the read fails and the launcher stops before the app starts. PowerShell 5.1 is still installed and would run the script fine.

Reviewing the same code path turned up two related defects:

- When PowerShell really is missing, the "not installed" error is raised with a Win32 code where an HRESULT is required. The error library treats it as a success code and fail-fasts, so the launcher crashes without a message.
- The launcher starts scripts as bare `Powershell.exe`, which Windows looks up in the package folder, other system locations and `PATH`. That need not be the PowerShell that was detected. If none is found and `stopOnScriptError` is off, the script is silently skipped.

## What Changes

- PsfLauncher resolves one full path, `<system directory>\WindowsPowerShell\v1.0\powershell.exe`, and PowerShell is available only if that file exists.
- Start and end scripts run with that same file, both the outer process and the nested call inside `StartingScriptWrapper.ps1`.
- The PowerShell registry check is removed. It can no longer disagree with what is launched.
- When PowerShell is missing, the launcher shows its "PowerShell is not installed" error and exits instead of crashing.
- No `config.json` changes. Packages without scripts are not affected.
- Behavior change: a `powershell.exe` bundled in the package folder or found earlier on `PATH` is no longer used to run scripts.

Current code state: the fork branch `fix/powershell-detection` has PR #267's commit 9415cf0 (`\1` → `\3` registry fallback) and our 78404bb (executable check plus registry fallback). Neither fixes the crash or the bare-name launch, and this change removes the registry code both of them add.

## Capabilities

### New Capabilities

- `launcher-scripts`: How PsfLauncher decides it can run the start and end PowerShell scripts set in `config.json`, which PowerShell runs them, and what it does when there is none.

### Modified Capabilities

None. There are no existing specs in `openspec/specs/`.

## Impact

- Code: `PsfLauncher/PsfPowershellScriptRunner.h` (detection, command line, process start, error code). This applies to both `PsfLauncher32.exe` and `PsfLauncher64.exe`.
- Tests: `tests/scenarios/PowershellScriptTest` (`main.cpp`, `AppxManifest.xml`, the `FileMapping.txt` files).
- Not affected: PsfRuntime, PsfRunDll, the fixups, the `config.json` schema, `xmlToJsonConverter` and `StartingScriptWrapper.ps1`.
- Upstream: our own PR would replace PR #267's approach and close GitHub #260 and #262. Credit the PR #267 author.
- Field workaround that becomes unnecessary: creating `HKLM\SOFTWARE\Microsoft\PowerShell\1\Install` = 1 by hand.
