# Spec Delta

## MODIFIED Requirements

### Requirement: Detect PowerShell by its executable
When an application's configuration has a start or end script, the launcher SHALL treat a script host as available only if its executable exists at a location the launcher resolves itself: Windows PowerShell in the system directory as the launcher process sees it, and PowerShell 7 at the location its MSI installation has registered with Windows. The legacy `HKLM\SOFTWARE\Microsoft\PowerShell` registry values SHALL NOT affect the result.

#### Scenario: PowerShell 2.0 removed, PowerShell 5.1 present
- **GIVEN** a machine where `HKLM\SOFTWARE\Microsoft\PowerShell\1` exists but has no `Install` value, and `powershell.exe` exists under `System32\WindowsPowerShell\v1.0`
- **WHEN** a packaged application with a `startScript` is started through the launcher
- **THEN** the launcher runs the start script and then starts the application

#### Scenario: Registry says installed but the executable is missing
- **GIVEN** `PowerShell\3\Install` = 1 and no `powershell.exe` under the system directory
- **WHEN** an application with a script is started through the launcher
- **THEN** the launcher treats Windows PowerShell as unavailable

#### Scenario: PowerShell 7 registered but its executable is missing
- **GIVEN** a machine-wide registration for `pwsh.exe` that points to a file that does not exist
- **WHEN** an application with a script is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable

#### Scenario: No scripts configured
- **WHEN** an application with no `startScript`, no `endScript` and no `scriptHost` is started through the launcher
- **THEN** the launcher does not look for a script host and starts the application, whatever the PowerShell state on the machine

### Requirement: Run scripts with the detected PowerShell
The launcher SHALL run start and end scripts with the executable it detected. It SHALL NOT select a PowerShell by file name through the package folder, the current directory or `PATH`.

#### Scenario: Another powershell.exe in the package folder
- **GIVEN** a package with its own file named `powershell.exe` in the package root
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the script is run by the system Windows PowerShell, not by the packaged file

#### Scenario: A pwsh.exe in the package folder
- **GIVEN** a package with its own file named `pwsh.exe` in the package root, and PowerShell 7 installed on the machine
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the script is run by the installed PowerShell 7, not by the packaged file

#### Scenario: PowerShell 7 reachable only through PATH
- **GIVEN** a `pwsh.exe` in a folder on `PATH` that is not registered with Windows as a PowerShell 7 installation
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable and does not run that file

#### Scenario: PowerShell folder missing from PATH
- **GIVEN** `PATH` does not include the Windows PowerShell folder
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the start script runs

#### Scenario: 32-bit launcher on 64-bit Windows
- **GIVEN** a 64-bit machine with Windows PowerShell installed
- **WHEN** `PsfLauncher32.exe` starts an application with a `startScript` that runs with Windows PowerShell
- **THEN** the script runs in the 32-bit Windows PowerShell

#### Scenario: 32-bit launcher with 64-bit PowerShell 7
- **GIVEN** a 64-bit machine where the installed PowerShell 7 is 64-bit
- **WHEN** `PsfLauncher32.exe` starts an application with a `startScript` and `scriptHost` set to `pwsh`
- **THEN** the script runs in the installed 64-bit PowerShell 7

#### Scenario: Host folder name contains an apostrophe
- **GIVEN** the detected host is in a folder whose name contains `'` or `’`
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the script runs in that host

### Requirement: Clear failure when PowerShell is unavailable
If a start or end script is configured and no script host that the configuration allows is available, the launcher SHALL report an error saying that PowerShell is not installed, naming the host when `scriptHost` requires one. It SHALL exit with a non-zero code without starting the application, and SHALL NOT crash or fail-fast.

#### Scenario: PowerShell absent
- **GIVEN** no `powershell.exe` under the system directory, no PowerShell 7 installed and no `scriptHost` setting
- **WHEN** an application with a `startScript` is started through the launcher
- **THEN** the user sees the "PowerShell is not installed" error, the application does not start, and Windows records no application crash for the launcher

#### Scenario: Windows PowerShell required but absent
- **GIVEN** no `powershell.exe` under the system directory, and PowerShell 7 installed
- **WHEN** an application with a `startScript` and `scriptHost` set to `windowsPowerShell` is started through the launcher
- **THEN** the user sees an error saying Windows PowerShell is not installed, the script is not run by PowerShell 7, and the application does not start

#### Scenario: PowerShell 7 required but absent
- **GIVEN** Windows PowerShell installed and no PowerShell 7 installed
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the user sees an error saying PowerShell 7 is not installed from the MSI, the script is not run by Windows PowerShell, and the application does not start

## ADDED Requirements

### Requirement: Select the script host
The launcher SHALL accept an optional application setting `scriptHost` with the values `windowsPowerShell` and `pwsh`, compared without regard to case. When it is set, the launcher SHALL run that application's start and end scripts with that host only: Windows PowerShell for `windowsPowerShell`, and PowerShell 7 (`pwsh.exe`) for `pwsh`.

#### Scenario: PowerShell 7 selected
- **GIVEN** a machine with both Windows PowerShell and PowerShell 7 installed
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the start script runs in PowerShell 7

#### Scenario: Windows PowerShell selected
- **GIVEN** a machine with both Windows PowerShell and PowerShell 7 installed
- **WHEN** an application with a `startScript` and `scriptHost` set to `windowsPowerShell` is started through the launcher
- **THEN** the start script runs in Windows PowerShell

#### Scenario: Value in a different case
- **GIVEN** a machine with PowerShell 7 installed
- **WHEN** an application with a `startScript` and `scriptHost` set to `PWSH` is started through the launcher
- **THEN** the start script runs in PowerShell 7

#### Scenario: Start and end script use the same host
- **GIVEN** a machine with both Windows PowerShell and PowerShell 7 installed
- **WHEN** an application with a `startScript`, an `endScript` and `scriptHost` set to `pwsh` is started through the launcher and then closed
- **THEN** both scripts run in PowerShell 7

### Requirement: Default to Windows PowerShell and fall back to PowerShell 7
When `scriptHost` is not set, the launcher SHALL run scripts with Windows PowerShell if it is available. If Windows PowerShell is not available and PowerShell 7 is, the launcher SHALL run them with PowerShell 7, found in the same way as for `scriptHost` `pwsh`.

#### Scenario: Both installed, no setting
- **GIVEN** a machine with both Windows PowerShell and PowerShell 7 installed
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the start script runs in Windows PowerShell

#### Scenario: Windows PowerShell not installed
- **GIVEN** a machine with no `powershell.exe` under the system directory, and PowerShell 7 installed
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the start script runs in PowerShell 7 and the application starts

#### Scenario: Fallback does not use the PowerShell 7 app package
- **GIVEN** a machine with no `powershell.exe` under the system directory, no machine-wide registration for `pwsh.exe`, and the PowerShell 7 app package (MSIX) installed
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the user sees the "PowerShell is not installed" error, no script runs, and the application does not start

#### Scenario: Fallback with the app package and a machine-wide install
- **GIVEN** a machine with no `powershell.exe` under the system directory, and PowerShell 7 installed both as the app package and with a machine-wide registration
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the start script runs in the PowerShell 7 of the machine-wide registration

#### Scenario: Only Windows PowerShell installed
- **GIVEN** a machine with Windows PowerShell installed and no PowerShell 7
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the start script runs in Windows PowerShell

#### Scenario: Fallback passes script arguments
- **GIVEN** a machine with no `powershell.exe` under the system directory, and PowerShell 7 installed
- **WHEN** an application whose `startScript` has `scriptArguments` and no `scriptHost` is started through the launcher
- **THEN** the script runs in PowerShell 7 and receives the configured arguments

#### Scenario: Fallback with only an end script
- **GIVEN** a machine with no `powershell.exe` under the system directory, and PowerShell 7 installed
- **WHEN** an application with an `endScript`, no `startScript` and no `scriptHost` is started through the launcher and then closed
- **THEN** the end script runs in PowerShell 7

#### Scenario: Fallback from a 32-bit launcher
- **GIVEN** a 64-bit machine with no `powershell.exe` under the 32-bit system directory, and a 64-bit PowerShell 7 installed
- **WHEN** `PsfLauncher32.exe` starts an application with a `startScript` and no `scriptHost`
- **THEN** the start script runs in PowerShell 7

### Requirement: Reject an unknown script host
If `scriptHost` is present and is not one of the supported values, the launcher SHALL report an error that names the setting, SHALL NOT run a script and SHALL NOT start the application. This applies whether or not the application has a start or end script.

#### Scenario: Unsupported value
- **WHEN** an application with a `startScript` and `scriptHost` set to `powershell7` is started through the launcher
- **THEN** the user sees an error that names `scriptHost` and its supported values, no script runs, and the application does not start

#### Scenario: Empty value
- **WHEN** an application with a `startScript` and `scriptHost` set to an empty string is started through the launcher
- **THEN** the user sees an error that names `scriptHost`, no script runs, and the application does not start

#### Scenario: Value is not a string
- **WHEN** an application with a `startScript` and `scriptHost` set to the number `7` is started through the launcher
- **THEN** the user sees an error that names `scriptHost`, no script runs, and the application does not start

#### Scenario: Unsupported value and no scripts
- **WHEN** an application with no `startScript`, no `endScript` and `scriptHost` set to `powershell7` is started through the launcher
- **THEN** the user sees an error that names `scriptHost` and the application does not start

### Requirement: Take the PowerShell 7 location only from sources a user cannot redirect
The launcher SHALL take the location of PowerShell 7 only from the machine-wide registration that the MSI install writes, and never from a per-user setting, an app package or a folder the user can write to. It SHALL treat a registered location as unavailable unless it is a fully qualified path to an existing file named `pwsh.exe`.

#### Scenario: Registered location is a relative path
- **GIVEN** a machine-wide registration for `pwsh.exe` whose value is `pwsh.exe`
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable and searches no folder for that name

#### Scenario: Registered location needs environment variables expanded
- **GIVEN** a machine-wide registration for `pwsh.exe` whose value is `%ProgramFiles%\PowerShell\7\pwsh.exe`, stored as an expandable string
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable

#### Scenario: Registered location has arguments, or names a folder or another file
- **GIVEN** a machine-wide registration for `pwsh.exe` whose value has text after the path, or is the path of a folder, or is the path of a file not named `pwsh.exe`
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable

#### Scenario: Per-user registration
- **GIVEN** no machine-wide registration for `pwsh.exe`, and a per-user registration for `pwsh.exe` that points to an existing copy of PowerShell 7
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher treats PowerShell 7 as unavailable

#### Scenario: Execution alias in the user's folder
- **GIVEN** a file named `pwsh.exe` in the user's `Microsoft\WindowsApps` folder and no other PowerShell 7 on the machine
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the launcher does not run that file

### Requirement: Do not use the PowerShell 7 app package
The launcher SHALL NOT run scripts with the PowerShell 7 app package (MSIX), whether it was installed from the Microsoft Store, from a PowerShell release or with Windows. Where it uses PowerShell 7, for `scriptHost` `pwsh` and for the fallback alike, it SHALL use only the PowerShell 7 of the machine-wide registration. When `scriptHost` is `pwsh` and that is not available, the error SHALL say that PowerShell 7 is not installed from the MSI.

#### Scenario: Only the app package of PowerShell 7
- **GIVEN** Windows PowerShell installed, and the only PowerShell 7 on the machine is the app package (MSIX), signed by the Store
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the user sees an error saying PowerShell 7 is not installed from the MSI, no script runs, and the application does not start

#### Scenario: Machine-wide install and app package both present
- **GIVEN** a machine with PowerShell 7 installed with a machine-wide registration and also as the app package
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the script runs in the PowerShell 7 of the machine-wide registration, and its process reports the application's package family name

### Requirement: Package context of scripts
A script run by Windows PowerShell, or by the PowerShell 7 of a machine-wide registration, SHALL run with the application's package identity.

#### Scenario: Script run by PowerShell 7 from a machine-wide install
- **GIVEN** a machine with PowerShell 7 installed with a machine-wide registration
- **WHEN** an application with a `startScript` and `scriptHost` set to `pwsh` is started through the launcher
- **THEN** the script's process reports the application's package family name as its own

#### Scenario: Windows PowerShell keeps the application's package context
- **GIVEN** a machine with Windows PowerShell installed
- **WHEN** an application with a `startScript` and no `scriptHost` is started through the launcher
- **THEN** the script's process reports the application's package family name as its own

### Requirement: Script host setting in config.xml
The XML-to-JSON converter SHALL carry an application's `scriptHost` element from `config.xml` to the `scriptHost` setting of that application in `config.json` with the same value, and SHALL leave the setting out when the element is absent or empty.

#### Scenario: Element present
- **WHEN** a `config.xml` whose application has `<scriptHost>pwsh</scriptHost>` is converted
- **THEN** that application in `config.json` has `"scriptHost": "pwsh"`

#### Scenario: Element absent
- **WHEN** a `config.xml` whose application has no `scriptHost` element is converted
- **THEN** that application in `config.json` has no `scriptHost` setting

#### Scenario: Element empty
- **WHEN** a `config.xml` whose application has `<scriptHost/>` is converted
- **THEN** that application in `config.json` has no `scriptHost` setting
