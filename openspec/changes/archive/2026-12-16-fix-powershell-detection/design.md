# Design

## Context

`PsfPowershellScriptRunner::Initialize` (`PsfLauncher/PsfPowershellScriptRunner.h`) calls `CheckIfPowershellIsInstalled()` whenever a start or end script is configured. See `proposal.md` for the three defects. The relevant code:

- **Detection on `main`:** opens `PowerShell\1` with `RegCreateKeyExW`, falls back to `\3` only if that open fails with something other than `ERROR_FILE_NOT_FOUND`, then reads `Install` inside `THROW_IF_WIN32_ERROR_MSG`. A missing value throws 0x80070002.
- **Failure path:** `THROW_HR_IF_MSG(ERROR_NOT_SUPPORTED, ...)` passes the value 50. `include/wil/result_macros.h` (`LogFailure`) fail-fasts when a throwing macro receives a success code.
- **Launch:** `MakeCommandString` builds `Powershell.exe ... -file "<wrapper>" "Powershell.exe ... -file '<script>' <args>"`, and `RunScript` passes it to `StartProcess` with a null application name. `powershell.exe` is not directly in the system directory, so it is found through the package folder (the launcher's own directory) or `PATH`.
- **Silent skip:** if `StartProcess` fails and `stopOnScriptError` is off, `exitCode` stays `ERROR_SUCCESS`, so nothing is reported and a `runOnce` script stays marked as run.

The WIL and silent-skip behavior come from reading the source; neither has been reproduced, because nothing has been compiled yet.

## Goals / Non-Goals

**Goals:**
- Detection and launch use the same file, so they cannot disagree.
- A missing PowerShell produces a readable error, not a crash.
- Same behavior for `PsfLauncher32.exe` and `PsfLauncher64.exe`.

**Non-Goals:**
- Supporting PowerShell 7 (`pwsh.exe`) as the script host.
- Changing script working directories, `runOnce` or `stopOnScriptError` behavior, or any `config.json` key. No keys are added or changed.
- Reporting other process-start failures (for example, an application control policy blocking `powershell.exe`). That silent path stays and should get its own issue.
- The same success-code mistake in `main.cpp` (`THROW_HR_IF_MSG(ERROR_NOT_FOUND, ...)`). It should get its own issue.
- The launcher's exit code for caught WIL errors. `win32_from_caught_exception` returns `ERROR_UNHANDLED_EXCEPTION` for them, so the spec asks only for a non-zero code.

## Decisions

**1. Resolve the path once and use it for both.** `Initialize` builds `GetSystemDirectoryW` + `\WindowsPowerShell\v1.0\powershell.exe`, checks it with `GetFileAttributesW` (exists, not a directory), and stores it. The command line starts with that path in quotes, and `RunScript` passes it to `StartProcess` as the application name (both the waiting and the threaded call).
- Why: the thing checked is the thing run.
- Alternative: detect by file but keep launching by name (78404bb). Rejected: check and launch can still disagree.
- Alternative: `SearchPathW`, or let `CreateProcess` search. Rejected: the result depends on the package contents, current directory and `PATH`.

**2. No registry check.**
- Why: with a full-path launch, a registry fallback can only add a wrong answer, reporting "installed" for a file that is not there.
- Alternative: keep the `\3` → `\1` fallback (PR #267 and 78404bb). Rejected for that reason. Windows PowerShell has no supported install location other than the one checked.

**3. Nested call uses `$PSHOME`.** The inner command becomes `& (Join-Path $PSHOME 'powershell.exe') <mode> -file '<script>' <args>`. The wrapper runs it with `Invoke-Expression`, and `$PSHOME` is the folder of the outer PowerShell.
- Why: no extra quoting layer, and the wrapper script, which packages ship themselves, does not change.
- Alternative: embed the quoted full path. Rejected: quoting inside an already quoted argument is fragile.
- Alternative: leave the inner name bare. Rejected: it could run a different PowerShell.
- Checked outside a package on build 26300 with the real wrapper, from both 64-bit and 32-bit PowerShell: the call ran and `$PSHOME` pointed to `System32` and `SysWOW64` respectively. Task 3.3 covers it inside a package.

**4. Raise the error with an HRESULT.** `THROW_HR_IF_MSG(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), ...)`. The message text stays the same, and `launcher_main`'s existing handler shows it.

### Processes, bitness and child processes

- Affected: PsfLauncher only (both bitness builds), and only when a start or end script is configured.
- 32-bit launcher on 64-bit Windows: `GetSystemDirectoryW` returns `System32`, and WOW64 file system redirection maps both the existence check and the process start to `SysWOW64`.
- Child processes: the script's PowerShell is created with the same attribute list and flags as before, so injection and package context do not change. Processes that a script starts are unaffected.

## Risks / Trade-offs

- [A package or machine relied on a different `powershell.exe` found by name] → Behavior change, called out in the proposal. Mention it in the upstream PR.
- [The executable exists but is blocked or broken] → Same as today: handled by the script's exit code or `stopOnScriptError`, or silently skipped if the process cannot be created (non-goal above).
- [Nothing has been compiled yet] → `/W4` warnings are errors. Task 2.1 builds all four configurations.
- [A package cannot make PowerShell absent] → Manual VM check (task 3.5).
- [PR #267 is not ours and has had no maintainer review since September 2025] → Open our own PR and credit its author.

## Migration Plan

No data or config migration. Existing packages pick up the fix by repackaging with the new `PsfLauncher32/64.exe`. Machines that applied the manual `PowerShell\1\Install = 1` workaround keep working, and the value can be left in place. Rollback: repackage with the previous launcher.
