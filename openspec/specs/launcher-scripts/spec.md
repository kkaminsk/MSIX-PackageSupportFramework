# launcher-scripts Specification

## Purpose
Defines how PsfLauncher decides whether it can run the start and end PowerShell scripts configured for an application, which PowerShell runs them, and how it behaves when there is none.

## Requirements

### Requirement: Detect PowerShell by its executable
When an application's configuration has a start or end script, the launcher SHALL treat PowerShell as available only if the Windows PowerShell executable exists in the system directory as the launcher process sees it. PowerShell registry values SHALL NOT affect the result.

#### Scenario: PowerShell 2.0 removed, PowerShell 5.1 present
- **GIVEN** a machine where `HKLM\SOFTWARE\Microsoft\PowerShell\1` exists but has no `Install` value, and `powershell.exe` exists under `System32\WindowsPowerShell\v1.0`
- **WHEN** a packaged application with a `startScript` is started through the launcher
- **THEN** the launcher runs the start script and then starts the application

#### Scenario: Registry says installed but the executable is missing
- **GIVEN** `PowerShell\3\Install` = 1 and no `powershell.exe` under the system directory
- **WHEN** an application with a script is started through the launcher
- **THEN** the launcher treats PowerShell as unavailable

#### Scenario: No scripts configured
- **WHEN** an application with no `startScript` and no `endScript` is started through the launcher
- **THEN** the launcher does not check for PowerShell and starts the application, whatever the PowerShell state on the machine

### Requirement: Run scripts with the detected PowerShell
The launcher SHALL run start and end scripts with the executable it detected. It SHALL NOT select a PowerShell by file name through the package folder, the current directory or `PATH`.

#### Scenario: Another powershell.exe in the package folder
- **GIVEN** a package with its own file named `powershell.exe` in the package root
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the script is run by the system Windows PowerShell, not by the packaged file

#### Scenario: PowerShell folder missing from PATH
- **GIVEN** `PATH` does not include the Windows PowerShell folder
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the start script runs

#### Scenario: 32-bit launcher on 64-bit Windows
- **GIVEN** a 64-bit machine with Windows PowerShell installed
- **WHEN** `PsfLauncher32.exe` starts an application with a `startScript`
- **THEN** the script runs in the 32-bit Windows PowerShell

### Requirement: Clear failure when PowerShell is unavailable
If a start or end script is configured and PowerShell is unavailable, the launcher SHALL show an error saying PowerShell is not installed, exit with a non-zero code without starting the application, and SHALL NOT crash or fail-fast.

#### Scenario: PowerShell absent
- **GIVEN** no `powershell.exe` under the system directory
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the user sees the "PowerShell is not installed" error, the application does not start, and Windows records no application crash for the launcher
