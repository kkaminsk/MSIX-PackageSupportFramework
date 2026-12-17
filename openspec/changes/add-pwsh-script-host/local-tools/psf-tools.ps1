# Local helpers for running PSF test scenarios without administrator rights.
# Packages are registered as unsigned loose-file layouts (needs Windows developer mode).
# Dot-source this file from PowerShell 7.

$script:RepoRoot = 'C:\Temp\tsscat\MSIX-PackageSupportFramework'
$script:LayoutRoot = Join-Path $PSScriptRoot 'layout'

if (-not ('PsfTools.Native' -as [type]))
{
    Add-Type -Language CSharp -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace PsfTools
{
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IApplicationActivationManager
    {
        [PreserveSig]
        int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string appUserModelId, [MarshalAs(UnmanagedType.LPWStr)] string arguments, int options, out uint processId);
        [PreserveSig]
        int ActivateForFile(IntPtr a, IntPtr b, IntPtr c, out uint processId);
        [PreserveSig]
        int ActivateForProtocol(IntPtr a, IntPtr b, out uint processId);
    }

    [ComImport, Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")]
    class ApplicationActivationManager { }

    public class LaunchResult
    {
        public int HResult;
        public uint ProcessId;
        public bool TimedOut;
        public int ExitCode;
        public List<string> WindowText = new List<string>();
    }

    public static class Native
    {
        delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);

        [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
        [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lParam);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr hwnd, StringBuilder text, int max);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr hwnd, StringBuilder text, int max);
        [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
        [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
        [DllImport("kernel32.dll", SetLastError = true)] static extern uint WaitForSingleObject(IntPtr handle, uint ms);
        [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetExitCodeProcess(IntPtr handle, out uint code);
        [DllImport("kernel32.dll", SetLastError = true)] static extern bool TerminateProcess(IntPtr handle, uint code);
        [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
        [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
        static readonly HashSet<IntPtr> closedDialogs = new HashSet<IntPtr>();

        // Text of every visible top-level window (and its children) that belongs to one of the processes.
        public static List<string> GetWindowText(HashSet<uint> pids)
        {
            var found = new List<string>();
            EnumWindows((hwnd, l) =>
            {
                uint pid;
                GetWindowThreadProcessId(hwnd, out pid);
                if (pids.Contains(pid) && IsWindowVisible(hwnd))
                {
                    var cls = new StringBuilder(256);
                    GetClassNameW(hwnd, cls, cls.Capacity);
                    if (cls.ToString() == "#32770")
                    {
                        var title = new StringBuilder(1024);
                        GetWindowTextW(hwnd, title, title.Capacity);
                        if (closedDialogs.Contains(hwnd)) { return true; }
                        closedDialogs.Add(hwnd);
                        found.Add("[dialog title] " + title);
                        EnumChildWindows(hwnd, (child, l2) =>
                        {
                            var text = new StringBuilder(4096);
                            GetWindowTextW(child, text, text.Capacity);
                            var ccls = new StringBuilder(256);
                            GetClassNameW(child, ccls, ccls.Capacity);
                            if (text.Length > 0) { found.Add("[" + ccls + "] " + text); }
                            return true;
                        }, IntPtr.Zero);
                        // Dismiss the box so the process goes on by itself and returns its own exit code.
                        PostMessageW(hwnd, 0x0010, IntPtr.Zero, IntPtr.Zero); // WM_CLOSE
                    }
                }
                return true;
            }, IntPtr.Zero);
            return found;
        }

        static HashSet<uint> ProcessTree(uint root)
        {
            // The launcher and anything it started (script hosts, target application).
            var all = new HashSet<uint> { root };
            bool grew = true;
            while (grew)
            {
                grew = false;
                foreach (var p in Process.GetProcesses())
                {
                    try
                    {
                        uint id = (uint)p.Id;
                        if (all.Contains(id)) { continue; }
                        uint parent = ParentOf(p.Handle);
                        if (all.Contains(parent)) { all.Add(id); grew = true; }
                    }
                    catch { }
                    finally { p.Dispose(); }
                }
            }
            return all;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct PROCESS_BASIC_INFORMATION { public IntPtr Reserved1; public IntPtr PebBaseAddress; public IntPtr Reserved2_0; public IntPtr Reserved2_1; public IntPtr UniqueProcessId; public IntPtr InheritedFromUniqueProcessId; }
        [DllImport("ntdll.dll")] static extern int NtQueryInformationProcess(IntPtr handle, int cls, ref PROCESS_BASIC_INFORMATION info, int size, out int ret);
        static uint ParentOf(IntPtr handle)
        {
            var info = new PROCESS_BASIC_INFORMATION();
            int ret;
            if (NtQueryInformationProcess(handle, 0, ref info, Marshal.SizeOf(info), out ret) != 0) { return 0; }
            return (uint)info.InheritedFromUniqueProcessId.ToInt64();
        }

        // Activates the application, waits for the activated process to exit, and returns its exit code.
        // On timeout it records the text of any dialog shown by the process tree and then ends those processes.
        public static LaunchResult Launch(string aumid, string arguments, int timeoutMs)
        {
            var result = new LaunchResult();
            var manager = (IApplicationActivationManager)new ApplicationActivationManager();
            uint pid;
            result.HResult = manager.ActivateApplication(aumid, arguments, 0, out pid);
            if (result.HResult < 0) { return result; }
            result.ProcessId = pid;

            IntPtr handle = OpenProcess(0x00100000 | 0x0400 | 0x0001, false, pid); // SYNCHRONIZE | QUERY_INFORMATION | TERMINATE
            if (handle == IntPtr.Zero) { result.HResult = Marshal.GetHRForLastWin32Error(); return result; }
            try
            {
                var watch = Stopwatch.StartNew();
                while (true)
                {
                    if (WaitForSingleObject(handle, 500) == 0) { break; }
                    var text = GetWindowText(ProcessTree(pid));
                    result.WindowText.AddRange(text);
                    if (watch.ElapsedMilliseconds > timeoutMs)
                    {
                        result.TimedOut = true;
                        foreach (var id in ProcessTree(pid))
                        {
                            if (id == pid) { continue; }
                            try { Process.GetProcessById((int)id).Kill(); } catch { }
                        }
                        TerminateProcess(handle, 0xDEAD);
                        WaitForSingleObject(handle, 5000);
                        break;
                    }
                }
                uint code;
                GetExitCodeProcess(handle, out code);
                result.ExitCode = unchecked((int)code);
            }
            finally { CloseHandle(handle); }
            return result;
        }
    }

    // Collects OutputDebugString text from every process in the session, as DebugView does.
    public class DebugCapture : IDisposable
    {
        readonly List<string> lines = new List<string>();
        readonly Thread thread;
        volatile bool stop;
        EventWaitHandle bufferReady, dataReady;
        MemoryMappedFile buffer;

        public DebugCapture()
        {
            buffer = MemoryMappedFile.CreateOrOpen("DBWIN_BUFFER", 4096);
            bufferReady = new EventWaitHandle(false, EventResetMode.AutoReset, "DBWIN_BUFFER_READY");
            dataReady = new EventWaitHandle(false, EventResetMode.AutoReset, "DBWIN_DATA_READY");
            thread = new Thread(Run) { IsBackground = true };
            thread.Start();
        }

        void Run()
        {
            using (var view = buffer.CreateViewAccessor(0, 4096, MemoryMappedFileAccess.Read))
            {
                var bytes = new byte[4092];
                while (!stop)
                {
                    bufferReady.Set();
                    if (!dataReady.WaitOne(200)) { continue; }
                    int pid = view.ReadInt32(0);
                    view.ReadArray(4, bytes, 0, bytes.Length);
                    int end = Array.IndexOf(bytes, (byte)0);
                    if (end < 0) { end = bytes.Length; }
                    string text = Encoding.Default.GetString(bytes, 0, end);
                    lock (lines) { lines.Add(pid + ": " + text.TrimEnd('\r', '\n')); }
                }
            }
        }

        public string[] Stop()
        {
            Thread.Sleep(400);
            stop = true;
            thread.Join(2000);
            lock (lines) { return lines.ToArray(); }
        }

        public void Dispose()
        {
            stop = true;
            if (bufferReady != null) { bufferReady.Dispose(); }
            if (dataReady != null) { dataReady.Dispose(); }
            if (buffer != null) { buffer.Dispose(); }
        }
    }
}
'@
}

function Get-ScenarioLayoutPath([string]$Name) { Join-Path $script:LayoutRoot $Name }

# Builds a loose-file layout from the scenario's file mapping and registers it for the current user.
function Register-Scenario
{
    param(
        [Parameter(Mandatory)] [string]$Name,
        [ValidateSet('x64','x86')] [string]$Arch = 'x64',
        [ValidateSet('Debug','Release')] [string]$Config = 'Debug',
        [string]$ConfigJson,            # replaces config.json in the layout
        [hashtable]$Extra = @{}         # extra files: destination (relative) -> source (absolute)
    )

    $scenario = Join-Path $script:RepoRoot "tests\scenarios\$Name"
    $mapping = Join-Path $scenario "$Arch$Config\FileMapping.txt"
    $layout = Get-ScenarioLayoutPath $Name

    Get-AppxPackage $Name | Remove-AppxPackage
    if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
    New-Item -ItemType Directory $layout -Force | Out-Null

    foreach ($line in Get-Content $mapping)
    {
        if ($line -match '^\s*"([^"]+)"\s+"([^"]+)"\s*$')
        {
            $source = Join-Path $scenario $Matches[1]
            $target = Join-Path $layout $Matches[2]
            if (-not (Test-Path $source)) { throw "Missing source file: $source" }
            New-Item -ItemType Directory (Split-Path $target) -Force | Out-Null
            Copy-Item $source $target -Force
        }
    }

    if ($ConfigJson) { Copy-Item $ConfigJson (Join-Path $layout 'config.json') -Force }
    foreach ($key in $Extra.Keys)
    {
        $target = Join-Path $layout $key
        New-Item -ItemType Directory (Split-Path $target) -Force | Out-Null
        Copy-Item $Extra[$key] $target -Force
    }

    Add-AppxPackage -Register (Join-Path $layout 'AppxManifest.xml')
    $layout
}

function Unregister-Scenario([string]$Name)
{
    Get-AppxPackage $Name | Remove-AppxPackage
    $layout = Get-ScenarioLayoutPath $Name
    if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
}

# Starts an application of an installed package and waits for it. Returns the exit code and any dialog text.
function Start-Aumid
{
    param([Parameter(Mandatory)] [string]$Aumid, [string]$Arguments = '', [int]$TimeoutSeconds = 90)
    [PsfTools.Native]::Launch($Aumid, $Arguments, $TimeoutSeconds * 1000)
}

# Where a packaged process's writes to %LOCALAPPDATA% may land.
function Get-ReportFile
{
    param([Parameter(Mandatory)] [string]$FileName, [string]$PackageFamilyName = 'PowershellScriptTest_8wekyb3d8bbwe')
    $places = @(
        (Join-Path $env:LOCALAPPDATA $FileName),
        (Join-Path $env:LOCALAPPDATA "Packages\$PackageFamilyName\LocalCache\Local\$FileName")
    )
    foreach ($place in $places)
    {
        if (Test-Path $place)
        {
            [pscustomobject]@{ Path = $place; Written = (Get-Item $place).LastWriteTime; Lines = @(Get-Content $place) }
        }
    }
}

function Remove-ReportFile
{
    param([Parameter(Mandatory)] [string]$FileName, [string]$PackageFamilyName = 'PowershellScriptTest_8wekyb3d8bbwe')
    Get-ReportFile $FileName $PackageFamilyName | ForEach-Object { Remove-Item $_.Path -Force }
}

# Writes a config.json for the PowershellScriptTest scenario from a PowerShell object, UTF-16 with a byte-order mark.
function Write-ConfigJson
{
    param([Parameter(Mandatory)] $Config, [Parameter(Mandatory)] [string]$Path)
    $json = $Config | ConvertTo-Json -Depth 10
    [IO.File]::WriteAllText($Path, $json, [Text.Encoding]::Unicode)
    $Path
}

# Incremental build of the PSF solution and, with -Tests, the tests solution. Returns $true when both succeed with no warnings.
function Build-Psf
{
    param([ValidateSet('x64','x86')] [string]$Platform = 'x64', [ValidateSet('debug','release')] [string]$Config = 'debug', [switch]$Tests)
    $vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
    $log = Join-Path $PSScriptRoot "build-$Platform-$Config.log"
    $cmd = "`"$vs\Common7\Tools\VsDevCmd.bat`" -no_logo -arch=x64 && msbuild `"$script:RepoRoot\CentennialFixups.sln`" /m /nologo /v:m /p:platform=$Platform;configuration=$Config"
    if ($Tests) { $cmd += " && msbuild `"$script:RepoRoot\tests\tests.sln`" /m /nologo /v:m /p:platform=$Platform;configuration=$Config" }
    cmd /c $cmd *> $log
    $exit = $LASTEXITCODE
    $problems = @(Select-String -Path $log -Pattern '(warning|error) [A-Z]+\d+' | ForEach-Object Line)
    "build $Platform $Config exit=$exit problems=$($problems.Count)"
    $problems | Select-Object -First 15
}

# Runs TestRunner and returns its text. With -Scenario, keeps only the parts about that package.
function Invoke-TestRunner
{
    param([ValidateSet('x64','x86')] [string]$Arch = 'x64', [ValidateSet('Debug','Release')] [string]$Config = 'Debug', [string]$Scenario, [switch]$Raw)
    $exe = Join-Path $script:RepoRoot ("tests\{0}\{1}\TestRunner.exe" -f $(if ($Arch -eq 'x86') { 'Win32' } else { 'x64' }), $Config)
    $previous = [Console]::OutputEncoding
    [Console]::OutputEncoding = [Text.Encoding]::Unicode
    try { $text = & $exe 2>&1 | Out-String } finally { [Console]::OutputEncoding = $previous }
    $exit = $LASTEXITCODE
    $text = $text -replace "`e\[[0-9;]*m", ''
    if ($Raw -or -not $Scenario) { $text; "TestRunner exit code: $exit"; return }
    # One block per launched application.
    $blocks = $text -split "(?=\r?\nLaunching: |\r?\nSkipping: |\*{80})"
    foreach ($block in $blocks)
    {
        if ($block -match "^\s*(Launching|Skipping): $Scenario")
        {
            $name = ($block -split "`r?`n" | Where-Object { $_ -match '^(Launching|Skipping): ' }) -replace '^\w+: ', ''
            $verdict = if ($block -match 'Skipping: ') { 'SKIPPED' } elseif ($block -match 'Result:\s*SUCCESS') { 'SUCCESS' } elseif ($block -match 'Result:\s*FAILED') { 'FAILED' } else { 'NO RESULT' }
            "{0,-62} {1}" -f $name, $verdict
            $block -split "`r?`n" | Where-Object { $_ -match 'Script host:|ERROR|Error Code|Failed to activate|Skipping' } | ForEach-Object { "      $($_.Trim())" }
        }
    }
    ($text -split "`r?`n" | Where-Object { $_ -match '^Skipped:' })
    "TestRunner exit code: $exit"
}

# A config for the PowershellScriptTest package where the script host entry points write H-<id>.txt,
# which the test program does not delete.
function New-HostCaseConfig
{
    param([string]$Path, [object[]]$ExtraApps = @())
    function App($id, $hostValue) {
        $app = [ordered]@{ id = $id; executable = 'PowershellScriptTest.exe' }
        if ($hostValue) { $app.scriptHost = $hostValue }
        $app.scriptExecutionMode = '-ExecutionPolicy Bypass'
        $app.startScript = [ordered]@{ scriptPath = 'ReportHost.ps1'; scriptArguments = "H-$id.txt"; runOnce = $false }
        $app
    }
    $apps = @(
        [ordered]@{ id = 'PSNoScripts'; executable = 'PowershellScriptTest.exe' },
        (App 'PSHostDefault' $null), (App 'PSHostWindowsPowerShell' 'windowsPowerShell'), (App 'PSHostPwsh' 'pwsh')
    ) + $ExtraApps
    Write-ConfigJson ([ordered]@{ applications = $apps; processes = @([ordered]@{ executable = 'PowershellScriptTest.*' }, [ordered]@{ executable = '.*' }) }) $Path
}

# Registers the scenario with local test hook settings and starts the given applications.
function Invoke-HostCase
{
    param([string]$Label, [string]$Arch = 'x64', [hashtable]$Hooks = @{}, [string[]]$Apps, [string]$ConfigJson, [hashtable]$Extra = @{})
    $hookFile = Join-Path $PSScriptRoot 'psf-local-test.txt'
    [IO.File]::WriteAllText($hookFile, (($Hooks.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join "`r`n") + "`r`n", [Text.Encoding]::Unicode)
    $files = @{ 'psf-local-test.txt' = $hookFile } + $Extra
    $params = @{ Name = 'PowershellScriptTest'; Arch = $Arch; Config = 'Debug'; Extra = $files }
    if ($ConfigJson) { $params.ConfigJson = $ConfigJson }
    Register-Scenario @params | Out-Null
    $pkgLocal = "$env:LOCALAPPDATA\Packages\PowershellScriptTest_8wekyb3d8bbwe\LocalCache\Local"
    "===== $Label [$Arch] hooks: $(($Hooks.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ', ')"
    foreach ($app in $Apps)
    {
        Remove-Item "$pkgLocal\H-*.txt", "$env:LOCALAPPDATA\H-*.txt" -ErrorAction SilentlyContinue
        $cap = [PsfTools.DebugCapture]::new()
        $r = Start-Aumid "PowershellScriptTest_8wekyb3d8bbwe!$app" -TimeoutSeconds 90
        $dbg = $cap.Stop(); $cap.Dispose()
        $started = [bool]($dbg | Where-Object { $_ -match 'Process Launch: ' })
        $hostLine = ($dbg | Where-Object { $_ -match 'Script host=' } | Select-Object -First 1) -replace '^.*Script host=', ''
        $box = (($r.WindowText | Where-Object { $_ -match '^\[Static\]' }) -join ' ')
        if ($box -match 'Msg:\[([^\]]*)\]') { $box = $Matches[1] }
        $reports = @(Get-ChildItem "$pkgLocal\H-*.txt", "$env:LOCALAPPDATA\H-*.txt" -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Name)=" + ((Get-Content $_.FullName) -join '/') + $(if ($_.FullName -notlike '*Packages*') { ' (real profile)' }) })
        "{0,-24} exit=0x{1:X} appStarted={2,-5} host={3}" -f $app, $r.ExitCode, $started, $hostLine
        if ($reports) { "      report: $($reports -join '; ')" }
        if ($box) { "      box: $box" }
        if ($r.TimedOut) { "      TIMED OUT" }
    }
    Remove-Item "$pkgLocal\H-*.txt", "$env:LOCALAPPDATA\H-*.txt" -ErrorAction SilentlyContinue
}

function ConvertFrom-TestRunnerText([string]$Text)
{
    $Text = $Text -replace "`e\[[0-9;]*m", ''
    $results = [ordered]@{}
    foreach ($block in ($Text -split "(?=\r?\nLaunching: |\r?\nSkipping: |\*{80})"))
    {
        if ($block -match "^\s*(Launching|Skipping): (\S+)")
        {
            $name = $Matches[2]
            $verdict = if ($block -match 'Skipping: ') { 'SKIPPED' } elseif ($block -match 'Failed to activate') { 'NOT ACTIVATED' } elseif ($block -match 'Result:\s*FAILED') { 'FAILED' } elseif ($block -match 'Result:\s*SUCCESS') { 'SUCCESS' } else { 'NO RESULT' }
            $passed = ([regex]::Matches($block, 'Result:\s*SUCCESS')).Count
            $failed = ([regex]::Matches($block, 'Result:\s*FAILED')).Count
            $results[$name] = "{0} ({1} passed, {2} failed)" -f $verdict, $passed, $failed
        }
    }
    $results
}

# Registers every scenario of one configuration, runs TestRunner over all of them, and removes them again.
# Dialogs shown by the test processes are recorded and dismissed so the run cannot hang.
function Invoke-FullRun
{
    param([string]$Root = $script:RepoRoot, [ValidateSet('x64','x86')] [string]$Arch, [ValidateSet('Debug','Release')] [string]$Config, [string]$RunnerConfig = 'Debug', [int]$TimeoutMinutes = 20)
    $saved = $script:RepoRoot
    $script:RepoRoot = $Root
    $names = @()
    try
    {
        foreach ($dir in Get-ChildItem (Join-Path $Root 'tests\scenarios') -Directory)
        {
            if (Test-Path (Join-Path $dir.FullName "$Arch$Config\FileMapping.txt"))
            {
                try { Register-Scenario -Name $dir.Name -Arch $Arch -Config $Config | Out-Null; $names += $dir.Name }
                catch { "REGISTER FAILED $($dir.Name): $($_.Exception.Message -replace '\s+', ' ')" }
            }
        }
        $exe = Join-Path $Root "tests\x64\$RunnerConfig\TestRunner.exe"
        $outFile = Join-Path $PSScriptRoot "fullrun-out.txt"
        Remove-Item $outFile -ErrorAction SilentlyContinue
        $process = Start-Process -FilePath $exe -RedirectStandardOutput $outFile -PassThru -WindowStyle Hidden
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $dialogs = @()
        while (-not $process.HasExited)
        {
            Start-Sleep -Seconds 2
            $ids = [System.Collections.Generic.HashSet[uint32]]::new()
            Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -like "$script:LayoutRoot*" -or $_.CommandLine -like '*StartingScriptWrapper*' } | ForEach-Object { [void]$ids.Add([uint32]$_.ProcessId) }
            if ($ids.Count) { $found = [PsfTools.Native]::GetWindowText($ids); if ($found.Count) { $dialogs += (($found -join ' ') -replace '\s+', ' ') } }
            if ($watch.Elapsed.TotalMinutes -gt $TimeoutMinutes) { Stop-Process -Id $process.Id -Force; "TIMED OUT after $TimeoutMinutes minutes"; break }
        }
        $process.WaitForExit()
        $text = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($outFile))
        [pscustomobject]@{ Arch = $Arch; Config = $Config; ExitCode = $process.ExitCode; Results = (ConvertFrom-TestRunnerText $text); Skipped = (($text -split "`r?`n" | Where-Object { $_ -match '^(\S*\s*)?Skipped:' }) -join ''); Dialogs = $dialogs; Minutes = [Math]::Round($watch.Elapsed.TotalMinutes, 1) }
    }
    finally
    {
        foreach ($name in $names) { Get-AppxPackage $name | Remove-AppxPackage; $layout = Get-ScenarioLayoutPath $name; if (Test-Path $layout) { Remove-Item $layout -Recurse -Force -ErrorAction SilentlyContinue } }
        $script:RepoRoot = $saved
    }
}
