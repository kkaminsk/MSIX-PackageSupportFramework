# Proposal

## Why

PsfLauncher runs `startScript` and `endScript` with Windows PowerShell only (`powershell.exe` in the system directory). Microsoft deprecated Windows PowerShell 5.1 in November 2026 ([KB5137172](https://support.microsoft.com/en-us/help/5137172)). Windows Server 2025 and Windows 11 26H2 are the last versions that include it enabled by default. The next Windows version makes it a Feature on Demand, still enabled by default on new installs, and a later version drops it. On a machine without Windows PowerShell, every package that uses scripts will stop at "PowerShell is not installed", even when PowerShell 7 is there. Packagers also have no way today to run a script written for PowerShell 7.

Tracked upstream as GitHub issue #278, raised during review of PR #272.

**What task group 1 found.** Only the MSI install of PowerShell 7 keeps a script in the application's package context. A script started with the MSIX build runs with PowerShell's own package identity, not the application's, with a 64-bit and a 32-bit launcher alike. Microsoft ships no MSI from PowerShell 7.7, and says the in-box PowerShell 7 of the next Windows version is delivered as an MSIX package. That one was not tested, because no build that has it could be run. Task 1.6 was the stop-and-decide point for that result. Kevin first decided on 16 December 2026 to use the MSIX build as well, and then to put it first. Later the same day he reversed this: the MSIX build is expected to cause problems for PSF scripts, so the recommended PowerShell 7 is the PowerShell 7.6 LTS MSI, and the launcher does not use the MSIX build at all. So the fallback covers a machine without Windows PowerShell only when PowerShell 7 is installed from the MSI, and not a future Windows machine that has only the in-box (MSIX) PowerShell 7.

## What Changes

- New optional application setting `scriptHost` in `config.json`, beside `scriptExecutionMode`. Values: `windowsPowerShell` and `pwsh` (PowerShell 7, `pwsh.exe`).
- With `scriptHost` not set, the launcher uses Windows PowerShell when it is installed, as today, and falls back to PowerShell 7 when it is not. Existing packages keep their behaviour on every machine that has Windows PowerShell.
- With `scriptHost` set, the launcher uses only that host. If it is missing, the launcher reports an error that names the missing host and does not start the application.
- Wherever the launcher uses PowerShell 7, for `pwsh` and for the fallback, it uses only the MSI install. The PowerShell 7 app package (MSIX) is never used. The readme recommends the PowerShell 7.6 LTS MSI.
- A value that is not supported is a configuration error, whether or not the application has scripts.
- The launcher finds PowerShell 7 itself, and only from a place an ordinary user cannot redirect: the machine-wide registration that the MSI install writes. It never takes `pwsh.exe` by name from the package folder, the current directory or `PATH`, and never from a per-user setting or the per-user execution alias.
- Scripts run in the application's package context with Windows PowerShell and with the MSI install of PowerShell 7, which are the only hosts the launcher uses. (With the PowerShell 7 app package they would run under PowerShell's own package identity, which is why it is not used.)
- The nested PowerShell call no longer has the host's path written into it. This also applies to Windows PowerShell.
- `xmlToJsonConverter` carries `scriptHost` from `config.xml` to `config.json`.
- `PsfLauncher/Readme.md` documents the setting, the default, the fallback and its limits.
- No **BREAKING** changes. Launchers built before this change ignore the new key.

Not in this change:

- Making PowerShell 7 the default where both hosts are installed, and removing Windows PowerShell support. PSF packages still run on Windows 10, Windows Server 2019 to 2025 and Windows 11 up to 26H2, where Windows PowerShell is the only host that is always present.
- A value meaning "PowerShell 7 if present, otherwise Windows PowerShell".
- A `pwsh.exe` shipped inside the package. It would be its own change.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `launcher-scripts`: The script host is no longer always Windows PowerShell. Requirements for detection, for which executable runs the scripts and for the failure when no host is available change to cover two hosts. New requirements cover the `scriptHost` setting, the fallback, where a PowerShell 7 location may come from, the package context of scripts and the `config.xml` form of the setting.

`launcher-scripts` is defined by the change `fix-powershell-detection` (PR #272), which is not archived yet, so `openspec/specs/` is still empty. Archive that change before this one, so the modified requirements exist in the main spec.

## Impact

- Code: `PsfLauncher/PsfPowershellScriptRunner.h` (host selection, PowerShell 7 lookup, error messages, the nested call, the application name passed when the script host is started) and `PsfLauncher/Logger.h` (logging a path with a character outside the C locale no longer ends the launcher). This applies to `PsfLauncher32.exe` and `PsfLauncher64.exe`.
- Config: one new optional key, `applications[].scriptHost`. `xmlToJsonConverter/Format.xsl` gains the matching `<scriptHost>` element.
- Docs: `PsfLauncher/Readme.md`, `tests/README.md`.
- Tests: `tests/scenarios/PowershellScriptTest` (new script, entry points, config, file mappings), `tests/TestRunner/main.cpp` (new entry points, skipping those whose host is not installed).
- Not affected: PsfRuntime, PsfRunDll, the fixups, `StartingScriptWrapper.ps1`.
- Depends on open upstream PRs: #272 (the code this builds on), #273 (same test scenario files), and #274 and #276 (both rewrite `Format.xsl`; #274 also adds converter test cases).
