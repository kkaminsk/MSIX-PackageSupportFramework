# Design

## Context

See `proposal.md` for the motivation. The code this builds on is the head of PR #272 (`origin/fix/powershell-detection`, commit e34ccbd), not `main`:

- `PsfPowershellScriptRunner::Initialize` (`PsfLauncher/PsfPowershellScriptRunner.h`) calls `GetPowershellPath()` when a start or end script is configured. That function returns `<system directory>\WindowsPowerShell\v1.0\powershell.exe` if the file exists, and the result is kept in `m_powershellPath`. An empty path throws `HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)` with "PowerShell is not installed".
- `MakeCommandString` builds `"<host>" <scriptExecutionMode> -file "<StartingScriptWrapper.ps1>" "& '<host>' <scriptExecutionMode> -file '<script>' <args>"`. There are two PowerShell processes: the outer one runs the wrapper, and the wrapper starts a nested one that runs the packager's script. The host path is written into the command line twice.
- `RunScript` passes that command line to `StartProcess` with a null application name (both the waiting call and the threaded call), so Windows takes the executable from the first token of the command line.
- `StartProcess` is called with the launcher's `ProcThreadAttributeList` (`include/proc_helper.h`), which sets `PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY` to 0x02. Microsoft documents that value as keeping the child processes of the created process inside the desktop app environment. The created process here is the outer host and its child is the nested host, which is where the packager's script runs. This has not been tested for this change beyond what PR #272's packaged tests show for Windows PowerShell.
- Application-level settings are read in `Initialize` with `appConfig->try_get(...)` whether or not a script is configured: `stopOnScriptError`, `scriptExecutionMode`. Unknown keys are ignored. `as_string()` on a value of another type throws "Invalid JSON cast", which does not name the key.
- Errors are shown through `PSFReportError`, which does nothing when `enableReportError` is false in `config.json` (`PsfRuntime/Config.cpp`).
- `PsfRuntime/CreateProcessHook.cpp` injects the PSF runtime into a child process only when the child's executable is inside the package, or when the application has `inPackageContext` set to true. Both PowerShell hosts are outside the package, so by default neither gets the PSF runtime.
- `xmlToJsonConverter/Format.xsl` on `main` does not carry `scriptExecutionMode`. PR #274 rewrites the stylesheet, adds it, and adds `Test-XmlToJson.ps1` with test cases under `xmlToJsonConverter/TestCases`. PR #276 adds checks for unknown elements under some parents.
- `tests/scenarios/PowershellScriptTest` has five entry points, all through PsfLauncher. Its scripts create a file in `%LOCALAPPDATA%` and the test program checks that the file exists. Nothing records which PowerShell ran the script. The package uses `config.json`, which is UTF-16 with a byte-order mark, so git treats it as binary. `TestRunner` waits for each entry point with no timeout, so an error box stops a run.

Observed on the development machine (Windows build 26300, PowerShell 7.6.11 installed from the MSI):

- `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\pwsh.exe` is a `REG_SZ` holding `C:\Program Files\PowerShell\7\pwsh.exe`. The 32-bit and 64-bit registry views show the same value.
- `C:\Program Files\PowerShell\7` can be changed only by administrators. `%LOCALAPPDATA%\Microsoft\WindowsApps`, where execution aliases live, gives the user full control.
- There is no PowerShell MSIX package and no `pwsh.exe` under `System32`.

From Microsoft's published material, not tested here:

- From PowerShell 7.7 there is no MSI. Microsoft says the MSIX package does not yet support every scenario the MSI did (running as SYSTEM, the DISM cmdlets, machine-wide settings).
- The in-box PowerShell 7 of the next Windows version "is delivered as an MSIX package" (PowerShell team blog, 17 November 2026). The first Insider build reported to have it is 29712.1000. The path of `pwsh.exe` and the package name are not published.
- From PowerShell 7.3, arguments passed to native commands are built differently from Windows PowerShell 5.1.

## Goals / Non-Goals

**Goals:**
- One rule for both hosts: the launcher resolves a full path, checks the file, and runs exactly that file.
- No change for existing packages on machines that have Windows PowerShell.
- The launcher runs a script host only from a place that needs administrator rights to change.
- PowerShell 7 is taken only from its MSI install, and the readme recommends the PowerShell 7.6 LTS MSI. Every script keeps the application's package identity. The MSIX package of PowerShell 7 is not used (decision 4).
- Same behaviour for `PsfLauncher32.exe` and `PsfLauncher64.exe`, apart from the bitness difference in decision 6.

**Non-Goals:**
- Preferring PowerShell 7 when both hosts are installed and `scriptHost` is not set, and a `scriptHost` value that asks for that.
- Removing Windows PowerShell support.
- A `pwsh.exe` shipped inside the package, or a portable copy that is only on `PATH` or in a user's folder.
- The preview package `Microsoft.PowerShellPreview`.
- Checking the version or release channel of the registered `pwsh.exe`. Whatever is registered under that name is used.
- A per-script host. The setting is per application, like `scriptExecutionMode`.
- Translating `scriptExecutionMode` between hosts. It is passed to the chosen host as written.
- Changing `StartingScriptWrapper.ps1`, `runOnce`, `stopOnScriptError`, timeouts, or the message shown for a script exit code of 1.
- Matching the launcher's bitness when PowerShell 7 runs the script.
- ARM64. PSF has no ARM64 builds. x86 and x64 packages can run on ARM64 Windows, where the registered `pwsh.exe` may be ARM64; that is not tested.

## Decisions

**1. New application setting `scriptHost`, strict when set.**

| `scriptHost` | Host used | If that host is not available |
|---|---|---|
| not set | Windows PowerShell; PowerShell 7 if Windows PowerShell is not available | Error: PowerShell is not installed |
| `windowsPowerShell` | Windows PowerShell | Error: Windows PowerShell is not installed |
| `pwsh` | PowerShell 7 | Error: PowerShell 7 is not installed |

Wherever PowerShell 7 is used, it is the MSI install (decision 3). The MSIX package is never used.

Values are compared without regard to case and are not trimmed. Any other value, including an empty string and a value that is not a string, is a configuration error that names `scriptHost`. The launcher checks the type itself, because `as_string()` alone gives an error that does not name the key. The check runs whenever the key is present, as the other application settings are read whether or not a script is configured.

```json
{
  "applications": [
    {
      "id": "Sample",
      "executable": "Sample.exe",
      "scriptHost": "pwsh",
      "scriptExecutionMode": "-ExecutionPolicy Bypass",
      "startScript": { "scriptPath": "PackageStartScript.ps1" }
    }
  ]
}
```

In `config.xml`: `<scriptHost>pwsh</scriptHost>` inside `<application>`.

- Why a new key: launchers built before this change ignore it, so a `config.json` that has it still loads there. Those launchers run the script with Windows PowerShell whatever the value. The readme will say which PSF version honours it.
- Why `pwsh` as the value: it is the executable name, and it stays correct when PowerShell 7 is followed by 8.
- Why strict when set: a packager who names a host has stated a requirement. See decision 2 for why the default is different.
- Why unknown values are an error: running a script in a host the packager did not ask for is worse than not starting. The cost is that a value added later stops the application on launchers built from this change.
- Not included: a value meaning "PowerShell 7 if present, otherwise Windows PowerShell". It can be added later at the cost just described.
- Alternative: explicit values that also fall back. Rejected: the packager named the host.
- Alternative: reuse `scriptExecutionMode`. Rejected: it is a free-form argument string for the host, not a choice of host.

**2. Default order is Windows PowerShell, then PowerShell 7.**
- Why Windows PowerShell first: scripts in existing packages were written for 5.1.
- Why fall back at all, when decision 1 refuses to: with no setting, the packager has stated nothing, and the choice on a machine without Windows PowerShell is between running the script in PowerShell 7 and not starting the application. A script that fails there can leave partial changes, and with `stopOnScriptError` off the application starts anyway. That is accepted because the other outcome is that the package does not work at all on that machine.
- Known differences a script meets under the fallback: native argument passing (so `scriptArguments` with embedded quotes or empty strings can arrive differently), a separate execution policy, removed cmdlets and modules, and for a 32-bit package a 64-bit host (decision 6). The readme lists them, and `scriptHost: windowsPowerShell` turns the fallback off.
- The fallback finds PowerShell 7 the same way as `scriptHost` `pwsh`: the MSI install only (decision 3). On a machine without Windows PowerShell whose only PowerShell 7 is the MSIX package, the fallback reports that PowerShell is not installed. That includes a future Windows that has PowerShell 7 only in-box as an MSIX package, until its MSI install is added.
- Alternative: make the fallback opt-in. Rejected: existing packages cannot opt in without being rebuilt, and they are the ones the fallback is for.
- Alternative: PowerShell 7 first. Rejected: it changes the behaviour of every existing package on machines that have both.

**3. Find PowerShell 7 only through the machine-wide registration of the MSI install.** The candidates keep the letters they were given while the list was being settled; only candidate a is used.

- Why the MSI install only: it is the only PowerShell 7 that keeps a script in the application's package context (decision 4), and an administrator controls its folder. PowerShell 7.6 LTS is the last release with an MSI, so the readme recommends it.
- Alternative: the MSIX package first, then the MSI install, for `pwsh` and for the fallback. This change had that order for part of 16 December 2026. Dropped by Kevin's decision (Migration Plan): the MSIX package is expected to cause problems for PSF scripts.
- Alternative: the MSI install first and the MSIX package only for `scriptHost` `pwsh`, or as a last resort. Dropped by the same decision: Kevin chose to remove the MSIX package entirely.

| # | Candidate | Status |
|---|---|---|
| a | Default value of `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\pwsh.exe` | Included, the only candidate, for the fallback and for `pwsh`. Covers the MSI install of 7.6 or earlier, in its default or a custom folder. Scripts keep the application's package context (task 1.2). |
| b | In-box PowerShell 7 of the next Windows version | Not used. Microsoft says it is delivered as an MSIX package (see candidate c). |
| c | MSIX package of PowerShell 7 (`Microsoft.PowerShell_8wekyb3d8bbwe`, `Microsoft.PowerShell-LTS_8wekyb3d8bbwe`) | Not used. Scripts would run with PowerShell's package identity, outside the application's package context (task 1.3 and decision 4), and the package is registered per user. Used from task 1.6 until the second revision of 16 December 2026; removed by Kevin's decision. |

Checks on candidate a, all of which must pass:
- The value is a `REG_SZ`. An expandable string is rejected and nothing is expanded, because `%ProgramFiles%` expands differently in a 32-bit process. The value is read with `RRF_NOEXPAND` and its type is checked: without that flag `RegGetValue` expands an expandable string and reports it as a plain one, which the first test of this check showed.
- It is a fully qualified path that starts with a drive letter, with no quotes and nothing after the path.
- Its file name is `pwsh.exe`, compared without regard to case.
- The file exists and is not a folder.

The MSIX install writes only `HKCU\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\pwsh.exe`, pointing into `WindowsApps` (task 1.3). The launcher does not read that value: any program running as the user can change it. So the MSIX package is not found through candidate a either.

The execution alias `%LOCALAPPDATA%\Microsoft\WindowsApps\...\pwsh.exe` is never used. The user has full control of that folder, so any program running as the user could replace the alias, and an elevated launcher would run the replacement.

- Why the registry value is acceptable when PR #272 removed a registry check: here the value only names a path. The file must exist, and that file is what runs.
- Alternative: `SearchPathW` or `PATH`. Rejected: the result depends on the package contents, the current directory and the environment.
- Alternative: `HKCU` App Paths. Rejected: any program running as the user can change it.
- Alternative: the fixed path `%ProgramFiles%\PowerShell\7\pwsh.exe`. Rejected: it misses custom install folders and later major versions, and candidate a covers the default folder.
- Alternative: `HKLM\SOFTWARE\Microsoft\PowerShellCore\InstalledVersions`, which also holds the version. Not used: this change does not check the version, and one value is simpler to read and validate. Use it if a version check is added later.

**4. Scripts keep the application's package context: Windows PowerShell and the MSI install keep it, and the MSIX package of PowerShell 7, which would not, is not used.** The launcher does not test the context at run time. Which installation gives which context comes from the task group 1 experiments.

- The MSI install is an ordinary executable outside any package, started the same way as `System32` PowerShell, so it is expected to pass. Task 1.2 confirms it.
- The MSIX build is a packaged application with its own identity. Task 1.3 started `pwsh.exe` from its install folder with a 64-bit and a 32-bit launcher. Both times the script reported `Microsoft.PowerShell_8wekyb3d8bbwe` as its package family name and wrote to the real `%LOCALAPPDATA%`, not the application's. The package's manifest turns file and registry write virtualization off. A second probe showed what that means: a file written to `%APPDATA%` and a value written under `HKCU\Software` went to the real profile and the real registry, where with Windows PowerShell they went to the test package's private store. The working directory, the script arguments and reading files in the package folder were the same as with Windows PowerShell. Files in another Store package's folder under `WindowsApps` could be read from the MSIX PowerShell.
- So with the MSIX package a script cannot see the package's virtual files and registry, and what it writes is not removed with the package.
- Kevin decided on 16 December 2026 (task 1.6) to use the MSIX package anyway, and later the same day to put it first. Later that day he reversed both: the MSIX package is expected to cause problems for PSF scripts, so the recommended PowerShell 7 is the 7.6 LTS MSI and the launcher does not use the MSIX package at all. Every script therefore runs in the application's package context.
- Alternative: check the identity of the script host after starting it. The launcher has the outer host's process handle, but by the time the answer is known the nested host may already be running the script. Creating the host suspended to check first would change `StartProcess` for every caller. Rejected.
- Alternative: probe once and remember the answer for the package version. Rejected: it adds stored state and a first-launch delay to avoid a list that changes only when Microsoft ships a new way to install PowerShell.

**5. The nested call does not contain the host's path.** It becomes `& (Join-Path $PSHOME '<file name>') <scriptExecutionMode> -file '<script>' <args>`, where the file name is `powershell.exe` or `pwsh.exe`. `$PSHOME` is the folder of the outer host, so the nested host is the same file.
- Why: a path under a user's profile or a custom folder can contain `'`, and PowerShell also treats `‘`, `’`, `‚` and `‛` as closing a single-quoted string. Doubling `'` alone would leave the others to break the command or be read as code. Not writing the path removes the problem.
- This changes the nested call for Windows PowerShell too. PR #272 writes the path; the change `fix-powershell-detection` had planned the `$PSHOME` form and checked it outside a package from 64-bit and 32-bit PowerShell.
- The outer call keeps the path in double quotes, which a Windows path cannot contain. The same path is now also passed to `StartProcess` as the application name in both calls, so Windows does not derive the executable from the command line.
- `-ExecutionPolicy` and `-File` exist in both hosts, and the wrapper script runs in both. `scriptExecutionMode` is passed unchanged; the readme will say that its arguments must be valid for the host that runs.
- Alternative: escape all five quote characters. Rejected: more to get wrong than not writing the path.
- The launcher writes the host path and the command line to the debug output. `Log` in `PsfLauncher/Logger.h` passed wide strings through `%ls`, which fails for a character outside the C locale such as `’`; the negative result was then used as a length and the launcher ended with `abort()`. The launcher from before this change does the same for a script whose name has such a character. `Logger.h` is changed so that `Log` no longer does that and `LogString` writes wide text with `OutputDebugStringW`. Without this the scenario "Host folder name contains an apostrophe" could not pass.

**6. PowerShell 7 runs in the bitness it was installed in.** Windows PowerShell keeps following the launcher's bitness through WOW64 redirection, as today.
- Why: PowerShell 7 is normally installed once, in one architecture, and only one path is registered. Scripts that need a particular registry view can ask for it.
- Alternative: have `PsfLauncher32.exe` prefer a 32-bit install. Rejected: there is rarely one to prefer, and it adds a second lookup rule.

**7. Errors.** A missing host throws `HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)`. The message is the existing "PowerShell is not installed" text when no host was required, and names Windows PowerShell or PowerShell 7 when `scriptHost` required one. An invalid `scriptHost` throws `HRESULT_FROM_WIN32(ERROR_BAD_CONFIGURATION)`, as the existing check for `stopOnScriptError` with an asynchronous script does. `launcher_main`'s existing handler reports the message, so nothing is shown when `enableReportError` is false; the application still does not start. The chosen host path is written to the launcher's debug output.

**8. Tests record which host ran.** A new script writes four lines to a file in `%LOCALAPPDATA%`: the PowerShell edition (`Desktop` or `Core`), the major version, whether the process is 64-bit, and the package family name returned by `GetCurrentPackageFamilyName`. The script runs in the nested host, so these are facts about the process that runs the packager's script.
- Each entry point passes its own file name, and the test program rejects a file older than five minutes, so a file left by an earlier run cannot make a test pass.
- The test program's expectation for the entry point with no `scriptHost` depends on whether Windows PowerShell exists on the machine. For a script run by Windows PowerShell, the bitness must equal the test program's own.
- The expected package family name is always the test package's.
- `TestRunner` finds out which hosts are installed with its own check (for PowerShell 7, the `HKLM` registration only), not the launcher's code, so a fault in the launcher's lookup shows as a failed test and not as a skipped one. It skips the entry points whose required host is missing, prints each skip, and prints the number skipped in the summary. Without the skip, the launcher's error box would stop the run.
- Alternative: make PowerShell 7 a requirement for running the tests. Rejected: it stops contributors without it from running any test.
- The fallback, the missing-host errors and the registry checks cannot be reproduced inside a package on a normal machine. They are checked by hand in a virtual machine, as the missing-PowerShell case was for PR #272.

### Processes, bitness and child processes

- Affected: PsfLauncher only, both bitness builds. PsfRuntime, PsfRunDll and the fixups do not change.
- `PsfLauncher64.exe`: Windows PowerShell and PowerShell 7 are both 64-bit on a normal install.
- `PsfLauncher32.exe` on 64-bit Windows: Windows PowerShell is the 32-bit copy, as today. PowerShell 7 is usually 64-bit. A script run by it sees the 64-bit registry view and the real `System32`. The readme will say so.
- PSF runtime in the script host: by default neither host gets it, because both are outside the package. With `inPackageContext` set to true, `CreateProcessHook.cpp` picks the runtime DLL by the child's bitness. For a 32-bit launcher and a 64-bit PowerShell 7 that means `PsfRuntime64.dll`, injected through `PsfRunDll64.exe`. From reading the hook: if the DLL is not in the package, injection is skipped; if the DLL is there but the helper is not, the hook ends the child process, and with `stopOnScriptError` off the script is then skipped without a message. Task 2.9 tests these cases, and the readme will state what such a package must contain.
- The script host is created with the same attribute list and flags as today. Processes that a script starts are not affected.
- Debug builds only: the process hook in `PsfRuntime/CreateProcessHook.cpp` logs the path of every child process through PsfRuntime's own `Log`, which has the fault described in decision 5. For a script host in a folder whose name has a character outside the C locale, the hook then reports failure and the script does not run, without a message. Release builds do not compile that line and ran the script from such a folder for x64 and x86. PsfRuntime is not changed here; this is for a separate issue.

## Risks / Trade-offs

- [Only the MSI install is used, and Microsoft ships no MSI from 7.7] → The change helps only machines with an MSI install of 7.6 or earlier, which is what the readme recommends (7.6 LTS). When 7.6 LTS reaches the end of its support, or a Windows version ships without Windows PowerShell and with only an in-box MSIX PowerShell 7, this needs another decision: see Open Questions.
- [A machine administrator registers `pwsh.exe` in a folder that ordinary users can write to, or a registration outlives its folder] → A program running as a user could put a file there, and an elevated launcher would run it. The checks in decision 3 do not look at folder permissions. The same exposure exists today for a `scriptPath` in a writable folder. The readme states that the registered folder must be writable only by administrators.
- [A PowerShell 6 or a preview build is registered as `pwsh.exe`] → It is used. PowerShell 6 is out of support, and according to the PowerShell 7.6.0 installer source the preview MSI does not write this value. Not checked on a machine.
- [A `scriptPath` with `'` or `’` in its name] → The nested call still writes the script path in single quotes, as before this change, so such a script fails with exit code 774. Not changed here.
- [A script written for 5.1 fails in PowerShell 7 under the fallback] → See decision 2. Task 4.1 runs the existing argument test under the fallback.
- [Execution policy is separate for each host] → `scriptExecutionMode` applies to whichever host runs. Documented.
- [`scriptExecutionMode` has an argument only one host accepts] → The packager's responsibility. Documented.
- [The `$PSHOME` form of the nested call behaves differently inside a package] → The existing five entry points exercise it for Windows PowerShell in both bitness builds (task 2.6).
- [A test machine lacks one host] → The affected entry points are skipped and counted in the summary, so a clean run there does not prove that host's path.
- [A machine has only the PowerShell 7 MSIX package] → `pwsh` reports that PowerShell 7 is not installed from the MSI; the fallback reports that PowerShell is not installed. The `pwsh` message names the 7.6 LTS MSI. Documented.
- [A user registers a loose-folder package with the family name of the PowerShell 7 package in developer mode] → Not relevant any more: the launcher does not look up packages.
- [PRs #272, #273, #274 and #276 are still open and touch the same files] → Start from `upstream/main` once #272 has merged, and rebase onto the others as they merge. `config.json` in the test scenario is binary to git, so its edits are redone by hand after a rebase. Task 3.1 depends on whether #274 and #276 have merged.

## Migration Plan

No migration for packages. Existing `config.json` and `config.xml` files stay valid. To go back, remove `scriptHost`; a launcher built before this change ignores the key.

Decision point after task group 1 (task 1.6):

- If candidate b or c can be used: continue with groups 2 to 5.
- If only candidate a can be used: stop and decide with Kevin between (1) continuing for MSI installs only, with the proposal's "Why" rewritten to say that the fallback does not cover machines without an MSI install; (2) a separate change that lets a package carry its own PowerShell 7; (3) not building this now. Record the outcome on issue #278.

Outcome, 16 December 2026: only candidate a kept the application's package context. Kevin chose a fourth option that the results made possible: also use the MSIX package, with scripts running outside the application's package context. Decisions 2, 3 and 4 record how.

Revision, 16 December 2026: the first implementation used the MSIX package only for `scriptHost` `pwsh`, after the MSI install, and never for the fallback. Kevin corrected that reading: the MSIX package is the preferred way to install PowerShell 7, so it is the first candidate for `pwsh` and for the fallback. The message that told the user to set `scriptHost` to `pwsh` is gone, because the fallback now uses the package.

Second revision, later on 16 December 2026: Kevin reversed the MSIX decisions. "PowerShell fix I am trying to build, unfortunately, will probably have issues with the MSIX version of PowerShell 7. So, as a result, we need to go with the 7.6 LTS MSI release as the recommended approach." Asked what the launcher should do with the MSIX package, he chose to drop it entirely. The launcher now uses only the MSI install (candidate a), for `pwsh` and for the fallback; the package lookup, `GetStagedPackageOrigin` and the `appmodel.h` include are removed; the `pwsh` error names the 7.6 LTS MSI; the readme recommends it.

## Open Questions

- When should PowerShell 7 become the default where both hosts are installed? This is for a later change, once a Windows version ships it in-box.
- What should PSF do when PowerShell 7.6 LTS is out of support, or on a Windows version that has no Windows PowerShell and only the in-box MSIX PowerShell 7? Both leave a script with no supported host that keeps the package context. A later change could revisit the MSIX package or a `pwsh.exe` shipped in the package.
