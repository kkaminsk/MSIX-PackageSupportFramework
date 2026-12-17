# Local probe only. Reports what a start script can see and where its writes land.
Param ([string]$OutputFileName = 'ScriptHost-Context.txt')

$source = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class PsfProbe
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetCurrentPackageFamilyName(ref uint length, StringBuilder name);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetPackagesByPackageFamily(string family, ref uint count, IntPtr fullNames, ref uint bufferLength, IntPtr buffer);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetPackagePathByFullName(string fullName, ref uint length, StringBuilder path);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetStagedPackagePathByFullName(string fullName, ref uint length, StringBuilder path);
    [DllImport("kernelbase.dll", CharSet = CharSet.Unicode)]
    static extern int GetStagedPackageOrigin(string fullName, out int origin);

    public static List<string> Query(string family)
    {
        var result = new List<string>();
        uint count = 0, length = 0;
        int rc = GetPackagesByPackageFamily(family, ref count, IntPtr.Zero, ref length, IntPtr.Zero);
        result.Add("GetPackagesByPackageFamily rc=" + rc + " count=" + count + " length=" + length);
        if (rc != 122 || count == 0) { return result; }
        IntPtr names = Marshal.AllocHGlobal((int)count * IntPtr.Size);
        IntPtr buffer = Marshal.AllocHGlobal((int)length * 2);
        try
        {
            rc = GetPackagesByPackageFamily(family, ref count, names, ref length, buffer);
            result.Add("second call rc=" + rc);
            for (int i = 0; i < count; i++)
            {
                string fullName = Marshal.PtrToStringUni(Marshal.ReadIntPtr(names, i * IntPtr.Size));
                int origin;
                int orc = GetStagedPackageOrigin(fullName, out origin);
                uint plen = 1024;
                var path = new StringBuilder(1024);
                int prc = GetPackagePathByFullName(fullName, ref plen, path);
                uint slen = 1024;
                var spath = new StringBuilder(1024);
                int src = GetStagedPackagePathByFullName(fullName, ref slen, spath);
                result.Add(fullName + " | origin rc=" + orc + " value=" + origin + " | path rc=" + prc + " " + path + " | staged rc=" + src + " " + spath);
            }
        }
        finally { Marshal.FreeHGlobal(names); Marshal.FreeHGlobal(buffer); }
        return result;
    }
}
'@
Add-Type -TypeDefinition $source

$lines = New-Object System.Collections.Generic.List[string]
$length = [uint32]256
$builder = New-Object System.Text.StringBuilder 256
$rc = [PsfProbe]::GetCurrentPackageFamilyName([ref]$length, $builder)
$lines.Add("host: $($PSVersionTable.PSEdition) $($PSVersionTable.PSVersion) 64bit=$([Environment]::Is64BitProcess) exe=$((Get-Process -Id $PID).Path)")
$lines.Add("package family: rc=$rc $($builder.ToString())")
$lines.Add("cwd: $((Get-Location).Path)")
$lines.Add("can read config.json in cwd: $(Test-Path .\config.json)")
$lines.Add("args: $($args -join '|')")
foreach ($family in 'Microsoft.PowerShell_8wekyb3d8bbwe', 'PowershellScriptTest_8wekyb3d8bbwe')
{
    try { foreach ($line in [PsfProbe]::Query($family)) { $lines.Add("query $family : $line") } } catch { $lines.Add("query $family failed: $($_.Exception.InnerException.GetType().Name) $($_.Exception.InnerException.Message)") }
}

# Where do writes land?
$stamp = [Guid]::NewGuid().ToString('N')
try { Set-Content -Path (Join-Path $env:APPDATA "PsfProbe-Roaming.txt") -Value $stamp; $lines.Add("wrote APPDATA file: $stamp") } catch { $lines.Add("APPDATA write failed: $_") }
try
{
    New-Item -Path 'HKCU:\Software\PsfScriptHostProbe' -Force | Out-Null
    Set-ItemProperty -Path 'HKCU:\Software\PsfScriptHostProbe' -Name 'Stamp' -Value $stamp
    $lines.Add("wrote HKCU value: $stamp")
}
catch { $lines.Add("HKCU write failed: $_") }

[System.IO.File]::WriteAllLines((Join-Path $env:LOCALAPPDATA $OutputFileName), $lines)
