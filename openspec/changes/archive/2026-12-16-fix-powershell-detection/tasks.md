# Tasks

Work on branch `fix/powershell-detection` (fork `origin`), which is based on `upstream/main` and carries PR #267's commit 9415cf0 plus 78404bb. Add new commits on top so the original author keeps credit.

## 1. Launcher (`PsfLauncher/PsfPowershellScriptRunner.h`)

- [ ] 1.1 In `Initialize`, resolve the full `powershell.exe` path once, require the file to exist, and store it. Remove `IsPowershellRegistered` and the registry fallback. Verify: `grep -n "RegGetValueW\|Microsoft.*PowerShell" PsfLauncher/PsfPowershellScriptRunner.h` returns nothing.
- [ ] 1.2 Launch with that path: quoted at the start of the command line, and as the application name in both `StartProcess` calls. Build the nested call as `& (Join-Path $PSHOME 'powershell.exe')`. Verify: `grep -n 'L"Powershell.exe ' PsfLauncher/PsfPowershellScriptRunner.h` returns nothing, and neither script call passes `nullptr` as the application name.
- [ ] 1.3 Change the "not installed" throw to use `HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)`. Verify: read `Initialize`, then confirm behavior in task 3.5.

## 2. Build

- [ ] 2.1 Build `PsfLauncher` for x86/x64 × Debug/Release from an admin VS Developer Command Prompt (`msbuild CentennialFixups.sln /p:platform=<x86|x64>;configuration=<debug|release>`). Verify: all four configurations build with 0 errors and 0 warnings, and `PsfLauncher32.exe` / `PsfLauncher64.exe` are produced.

## 3. Packaged test: PowershellScriptTest

- [ ] 3.1 Add an un-fixed entry point `UnFixedOnlyStart` to `AppxManifest.xml` that starts `PowershellScriptTest.exe` directly, and make `main.cpp` require `Hello.txt` for `unfixedonlystart` as it does for `psonlystart` (today any unknown name passes). Verify: add its AUMID to `TestRunner`'s list in a local build only, confirm it is reported FAILED, then remove it.
- [ ] 3.2 Add a decoy to the package: map `C:\Windows\System32\whoami.exe` to `powershell.exe` in the scenario's `FileMapping.txt` and in the four per-configuration copies. Verify: `PSOnlyStart` passes with the new launcher and fails with a launcher built from 78404bb, which runs the decoy.
- [ ] 3.3 Run the fixed entry points (`PSOnlyStart`, `PSBothStartingFirst`, `PSScriptWithArg`, `PSWaitForScriptToFinish`) for x64 and x86 on a machine where `PowerShell\1` has no `Install` value. Record the output of `reg query HKLM\SOFTWARE\Microsoft\PowerShell\1 /v Install`. Verify: all pass. Baseline: with a launcher built from `main`, `PSOnlyStart` shows a 0x80070002 error box (click it to let the run continue).
- [ ] 3.4 On the same machine, remove the Windows PowerShell folder from `PATH` for a test user and start `PSOnlyStart`. Verify: the start script runs. Then restore `PATH`.
- [ ] 3.5 In a test VM, take ownership of and rename `powershell.exe` under both `System32` and `SysWOW64\WindowsPowerShell\v1.0`, leaving the registry unchanged. Start `PSOnlyStart` with each bitness. Verify: a "PowerShell is not installed" error box appears, the app does not start, and the Application event log shows no crash for `PsfLauncher.exe`. Then restore the VM.
- [ ] 3.6 Start `PSNoScripts` in the same VM state as 3.5. Verify: the app starts.

## 4. Full build and test run

- [ ] 4.1 Run `buildall.cmd` (admin VS Developer Command Prompt), then `tests\RunTests.ps1` (admin PowerShell with `makeappx.exe` / `signtool.exe` on PATH). Verify: the build succeeds. Record the failure count from the printed "tests have failed" line (the script does not return it as an exit code) and the `PowershellScriptTest` results here and in a comment on Linear OSS-1. Compare with a run on `main` on the same machine.

## Workflow follow-up

- Upstream: open our own PR against `main`, crediting the PR #267 author, linking #260 and #262, noting the behavior change and including the 4.1 results. Add a comment on PR #267 pointing to it and noting the crash, which our earlier approving review did not catch.
- File separate issues for the same HRESULT mistake in `PsfLauncher/main.cpp` and for silent process-start failures in `RunScript`.
- When the fix merges upstream, close GitHub #260 and #262 together, move Linear OSS-1 to Done, and note the fix on OSS-29.
- Archive this change once the upstream PR has merged.
