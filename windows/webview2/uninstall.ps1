<#
.SYNOPSIS
Removes Disk Scout for Windows installed by build.ps1.

.PARAMETER Destination
The install folder. Default: %LOCALAPPDATA%\Programs\Disk Scout

.PARAMETER RemoveData
Also delete %LOCALAPPDATA%\DiskScout: the remembered sizes, window position, server log
and the WebView2 profile. (The Mac and Linux apps keep their own copies.)

.EXAMPLE
powershell -ExecutionPolicy Bypass -File windows\webview2\uninstall.ps1
#>
param(
    [string]$Destination = (Join-Path $env:LOCALAPPDATA 'Programs\Disk Scout'),
    [switch]$RemoveData
)

$ErrorActionPreference = 'Stop'

Get-Process -Name DiskScout -ErrorAction SilentlyContinue | ForEach-Object {
    $_.CloseMainWindow() | Out-Null
    if (-not $_.WaitForExit(5000)) { $_.Kill() }
}

if (Test-Path (Join-Path $Destination 'DiskScout.exe')) {
    Remove-Item -Path $Destination -Recurse -Force
    Write-Host "Removed $Destination"
} elseif (Test-Path $Destination) {
    Write-Host "$Destination doesn't hold Disk Scout; left it alone."
}

$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'Disk Scout.lnk'
if (Test-Path $shortcutPath) {
    Remove-Item -Path $shortcutPath
    Write-Host 'Removed the Start menu shortcut'
}

$data = Join-Path $env:LOCALAPPDATA 'DiskScout'
if ($RemoveData -and (Test-Path $data)) {
    Remove-Item -Path $data -Recurse -Force
    Write-Host "Removed $data"
} elseif (Test-Path $data) {
    Write-Host "Kept remembered sizes and settings in $data (use -RemoveData to delete them)"
}
