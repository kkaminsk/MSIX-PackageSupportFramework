#-------------------------------------------------------------------------------------------------------
# Copyright (C) Microsoft Corporation. All rights reserved.
# Licensed under the MIT license. See LICENSE file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------

<#
.DESCRIPTION
    Records which PowerShell is running this script, for the script host tests.
    Writes four lines to a file in the local application data folder:
    the PowerShell edition (Desktop or Core), the major version, whether the process is 64-bit,
    and the package family name of the process ("none" when it has no package identity).

.PARAMETER OutputFileName
    The name of the file to write.
#>

Param (
    [Parameter(Mandatory=$true)]
    [string]$OutputFileName
)

$signature = @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
public static extern int GetCurrentPackageFamilyName(ref uint packageFamilyNameLength, System.Text.StringBuilder packageFamilyName);
'@
$appModel = Add-Type -MemberDefinition $signature -Name 'AppModel' -Namespace 'PsfScriptHostTest' -PassThru

# APPMODEL_ERROR_NO_PACKAGE: the process has no package identity.
$noPackage = 15700

$length = [uint32]256
$builder = New-Object System.Text.StringBuilder 256
$result = $appModel::GetCurrentPackageFamilyName([ref]$length, $builder)
if ($result -eq 0)
{
    $packageFamilyName = $builder.ToString()
}
elseif ($result -eq $noPackage)
{
    $packageFamilyName = 'none'
}
else
{
    $packageFamilyName = "error $result"
}

$lines = @(
    [string]$PSVersionTable.PSEdition,
    [string]$PSVersionTable.PSVersion.Major,
    [string][Environment]::Is64BitProcess,
    $packageFamilyName
)

# The same text encoding from both hosts.
[System.IO.File]::WriteAllLines((Join-Path $env:LOCALAPPDATA $OutputFileName), $lines)
