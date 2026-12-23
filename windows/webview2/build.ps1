<#
.SYNOPSIS
Builds Disk Scout for Windows and installs it for the current user.

.DESCRIPTION
Publishes the WebView2 app in windows\, puts the web version (app.py, winfs.py and web\)
next to it in a "server" folder, installs the result in %LOCALAPPDATA%\Programs\Disk Scout
and adds Disk Scout to the Start menu. No administrator rights are needed.

Run it again after changing the C# sources, app.py, winfs.py or web\.

.PARAMETER Destination
Where to install. Default: %LOCALAPPDATA%\Programs\Disk Scout

.PARAMETER NoInstall
Only build, into windows\build\Disk Scout.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File windows\webview2\build.ps1
#>
param(
    [string]$Destination = (Join-Path $env:LOCALAPPDATA 'Programs\Disk Scout'),
    [switch]$NoInstall
)

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$repo = Split-Path (Split-Path $here -Parent) -Parent
$output = Join-Path $here 'build\Disk Scout'
$runtime = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'win-arm64' } else { 'win-x64' }

if (Test-Path $output) { Remove-Item $output -Recurse -Force }

Write-Host "Building ($runtime)..."
& dotnet publish (Join-Path $here 'DiskScout.csproj') --nologo -c Release -r $runtime --self-contained false -p:DebugType=none -o $output
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed with exit code $LASTEXITCODE" }

$server = Join-Path $output 'server'
New-Item -ItemType Directory -Force -Path (Join-Path $server 'web') | Out-Null
Copy-Item -Path (Join-Path $repo 'app.py'), (Join-Path $repo 'winfs.py') -Destination $server
Copy-Item -Path (Join-Path $repo 'web\*') -Destination (Join-Path $server 'web')

if ($NoInstall) {
    Write-Host "Built $output"
    return
}

# Replace only an earlier install (or an empty folder), never some other folder by mistake.
if (Test-Path $Destination) {
    $isInstall = Test-Path (Join-Path $Destination 'DiskScout.exe')
    $isEmpty = -not (Get-ChildItem -Force -Path $Destination | Select-Object -First 1)
    if (-not ($isInstall -or $isEmpty)) {
        throw "$Destination isn't empty and doesn't hold Disk Scout. Pick another -Destination."
    }
    # Quit a running copy so its files can be replaced.
    Get-Process -Name DiskScout -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -and $_.Path.StartsWith($Destination, [StringComparison]::OrdinalIgnoreCase) } |
        ForEach-Object {
            Write-Host 'Closing the running Disk Scout...'
            $_.CloseMainWindow() | Out-Null
            if (-not $_.WaitForExit(5000)) { $_.Kill() }
        }
    Remove-Item -Path $Destination -Recurse -Force
}
New-Item -ItemType Directory -Force -Path (Split-Path $Destination -Parent) | Out-Null
Copy-Item -Path $output -Destination $Destination -Recurse

$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'Disk Scout.lnk'
$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = Join-Path $Destination 'DiskScout.exe'
$shortcut.WorkingDirectory = $Destination
$shortcut.Description = "Find what's taking up space"
$shortcut.Save()

Write-Host "Installed Disk Scout in $Destination"
Write-Host "Added it to the Start menu ($shortcutPath)"
