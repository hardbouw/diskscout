<#
.SYNOPSIS
Builds the native Disk Scout for Windows (x64 and x86) and checks its imports.

.DESCRIPTION
Compiles windows\src with the Visual Studio 2022 (v143) C++ tools, linking the C/C++
runtime statically, so the .exe runs on Windows 7 SP1 to 11 with nothing installed.
The v145 tools that come with Visual Studio 2026 can't target Windows 7, 8 or 8.1, so
this script refuses to use them.

After linking, tools\check-imports.ps1 makes sure each .exe imports only system DLLs and
functions that Windows 7 has (tools\allowed-imports.txt).

Output, per architecture in windows\build\<arch>\: DiskScout.exe, tests.exe (run after
each build; -NoTests skips it) and scan_check.exe (a command-line scan).

.PARAMETER Arch
x64, x86 or all (the default).

.PARAMETER DebugBuild
Build without optimisation and with debug information (a .pdb next to the .exe).

.EXAMPLE
powershell -ExecutionPolicy Bypass -File windows\build.ps1
#>
param(
    [ValidateSet('all', 'x64', 'x86')]
    [string]$Arch = 'all',
    [switch]$DebugBuild,
    [switch]$NoTests
)

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot

# --- Find the Visual Studio 2022 C++ tools (v143: MSVC 14.30 to 14.4x) -------------------

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found: install the Visual Studio 2022 Build Tools with the C++ workload.' }

$toolsetDir = $null
$vcvarsall = $null
$installs = & $vswhere -products * -all -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
foreach ($install in $installs) {
    $msvc = Join-Path $install 'VC\Tools\MSVC'
    if (-not (Test-Path $msvc)) { continue }
    $candidate = Get-ChildItem $msvc -Directory |
        Where-Object { $_.Name -match '^14\.(3\d|4\d)\.' } |
        Sort-Object { [version]$_.Name } -Descending |
        Select-Object -First 1
    if ($candidate -and (-not $toolsetDir -or [version]$candidate.Name -gt [version]$toolsetDir.Name)) {
        $toolsetDir = $candidate
        $vcvarsall = Join-Path $install 'VC\Auxiliary\Build\vcvarsall.bat'
    }
}
if (-not $toolsetDir) {
    throw ('No v143 C++ toolset (MSVC 14.3x/14.4x) found. Install "MSVC v143 - VS 2022 C++ x64/x86 build tools" ' +
           'from the Visual Studio Installer. The v145 tools (14.5x) can''t build for Windows 7.')
}
$toolset = $toolsetDir.Name
Write-Host "Using MSVC $toolset ($vcvarsall)"
# vcvarsall.bat looks for vswhere.exe on the PATH.
$env:PATH = "$(Split-Path $vswhere -Parent);$env:PATH"

# --- Helpers -------------------------------------------------------------------------------

# Runs vcvarsall for one architecture and returns the resulting environment.
function Get-VcEnvironment([string]$target) {
    $hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq 'AMD64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'AMD64') { 'x64' } else { 'x86' }
    $vcArch = if ($hostArch -eq $target) { $target } else { "${hostArch}_$target" }
    $output = & cmd.exe /d /c "`"$vcvarsall`" $vcArch -vcvars_ver=$toolset >nul && set"
    if ($LASTEXITCODE -ne 0) { throw "vcvarsall.bat $vcArch -vcvars_ver=$toolset failed" }
    $vars = @{}
    foreach ($line in $output) {
        $i = $line.IndexOf('=')
        if ($i -gt 0) { $vars[$line.Substring(0, $i)] = $line.Substring($i + 1) }
    }
    return $vars
}

function Invoke-Tool([string]$exe, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed with exit code $LASTEXITCODE" }
}

# --- Build ---------------------------------------------------------------------------------

$appSources = @(Join-Path $here 'src\main.cpp') + @(Get-ChildItem (Join-Path $here 'src\ui') -Filter *.cpp | ForEach-Object { $_.FullName })
$coreSources = @(Get-ChildItem (Join-Path $here 'src\core') -Filter *.cpp | ForEach-Object { $_.FullName })
$testSources = @(Get-ChildItem (Join-Path $here 'tests') -Filter *.cpp | ForEach-Object { $_.FullName })
$version = [regex]::Match((Get-Content (Join-Path $here 'res\resource.h') -Raw), 'DS_VERSION_STRING "([^"]+)"').Groups[1].Value
$rcFile = Join-Path $here 'res\DiskScout.rc'
$targets = if ($Arch -eq 'all') { @('x64', 'x86') } else { @($Arch) }

# Windows 7 is the oldest target: the SDK headers then hide every newer API.
$defines = @(
    '/DUNICODE', '/D_UNICODE', '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX',
    '/D_WIN32_WINNT=0x0601', '/DWINVER=0x0601', '/DNTDDI_VERSION=0x06010000'
)
$compileFlags = @('/nologo', '/c', '/std:c++17', '/utf-8', '/W4', '/permissive-', '/EHsc', '/MT', '/Zc:__cplusplus')
$linkFlags = @('/nologo', '/SUBSYSTEM:WINDOWS,6.01', '/DYNAMICBASE', '/NXCOMPAT', '/MANIFEST:NO')
if ($DebugBuild) {
    $compileFlags += @('/Od', '/Zi', '/D_DEBUG')
    $compileFlags = $compileFlags -replace '^/MT$', '/MTd'
    $linkFlags += @('/DEBUG')
} else {
    $compileFlags += @('/O2', '/GL', '/Gy', '/DNDEBUG')
    $linkFlags += @('/LTCG', '/OPT:REF', '/OPT:ICF', '/RELEASE')
}
$libs = @('kernel32.lib', 'user32.lib', 'gdi32.lib', 'comctl32.lib', 'shell32.lib', 'shlwapi.lib',
          'ole32.lib', 'oleaut32.lib', 'uxtheme.lib', 'dwmapi.lib', 'advapi32.lib')

$savedEnv = @{}
foreach ($item in Get-ChildItem Env:) { $savedEnv[$item.Name] = $item.Value }

$built = @()
try {
    foreach ($target in $targets) {
        Write-Host "Building $target..."
        $vars = Get-VcEnvironment $target
        foreach ($name in $vars.Keys) { [Environment]::SetEnvironmentVariable($name, $vars[$name], 'Process') }

        $out = Join-Path $here "build\$target"
        $obj = Join-Path $out 'obj'
        if (Test-Path $out) { Remove-Item $out -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $obj | Out-Null

        $archFlags = if ($target -eq 'x86') { @('/arch:SSE2') } else { @() }
        # The doubled backslash survives quoting: the folder has spaces, and a single
        # trailing backslash would escape the closing quote.
        Invoke-Tool 'cl.exe' ($compileFlags + $archFlags + $defines + @('/MP', "/Fo$obj\\", "/Fd$obj\vc.pdb", "/I$here\src", "/I$here\res") + $appSources + $coreSources + $testSources)
        & (Join-Path $here 'tools\make-about.ps1') -AboutKit (Join-Path $here '..\web\aboutkit') -Version $version -Out (Join-Path $obj 'about.html')
        Invoke-Tool 'rc.exe' (@('/nologo', '/DUNICODE', "/I$here\res", "/I$here", "/I$obj", "/fo$obj\DiskScout.res") + @($rcFile))

        $machine = if ($target -eq 'x86') { @('/MACHINE:X86', '/LARGEADDRESSAWARE', '/SAFESEH') } else { @('/MACHINE:X64') }
        $objectOf = { param($source) Join-Path $obj ([IO.Path]::GetFileNameWithoutExtension($source) + '.obj') }
        $coreObjects = @($coreSources | ForEach-Object { & $objectOf $_ })
        $appObjects = @($appSources | ForEach-Object { & $objectOf $_ })

        # The app, then two console programs built on the same core: the tests, and a
        # command-line scan (tests\scan_check.cpp).
        $exe = Join-Path $out 'DiskScout.exe'
        Invoke-Tool 'link.exe' ($linkFlags + $machine + @("/OUT:$exe") + $appObjects + $coreObjects + @("$obj\DiskScout.res") + $libs)
        $consoleFlags = $linkFlags -replace '^/SUBSYSTEM:WINDOWS,6.01$', '/SUBSYSTEM:CONSOLE,6.01'
        $scanCheck = Join-Path $out 'scan_check.exe'
        Invoke-Tool 'link.exe' ($consoleFlags + $machine + @("/OUT:$scanCheck", (& $objectOf 'scan_check.cpp')) + $coreObjects + $libs)
        $tests = Join-Path $out 'tests.exe'
        Invoke-Tool 'link.exe' ($consoleFlags + $machine + @("/OUT:$tests", (& $objectOf 'tests.cpp')) + $coreObjects + $libs)

        foreach ($checked in @($exe, $scanCheck)) {
            & (Join-Path $here 'tools\check-imports.ps1') -Exe $checked -Dumpbin (Get-Command dumpbin.exe).Source
            if ($LASTEXITCODE -ne 0) { throw "Import check failed for $checked" }
        }
        if (-not $NoTests) {
            Write-Host "Running tests ($target)..."
            & $tests
            if ($LASTEXITCODE -ne 0) { throw "Tests failed ($target)" }
        }
        $built += $exe

        # Restore the original environment before the next architecture.
        foreach ($item in Get-ChildItem Env:) {
            if (-not $savedEnv.ContainsKey($item.Name)) { Remove-Item "Env:$($item.Name)" }
        }
        foreach ($name in $savedEnv.Keys) { [Environment]::SetEnvironmentVariable($name, $savedEnv[$name], 'Process') }
    }
} finally {
    foreach ($item in Get-ChildItem Env:) {
        if (-not $savedEnv.ContainsKey($item.Name)) { Remove-Item "Env:$($item.Name)" }
    }
    foreach ($name in $savedEnv.Keys) { [Environment]::SetEnvironmentVariable($name, $savedEnv[$name], 'Process') }
}

foreach ($exe in $built) {
    $size = [math]::Round((Get-Item $exe).Length / 1KB)
    Write-Host "Built $exe ($size KB)"
}
