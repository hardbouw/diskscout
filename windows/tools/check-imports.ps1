<#
.SYNOPSIS
Fails if DiskScout.exe imports a DLL or function that isn't on the Windows 7 allowlist.

.DESCRIPTION
Reads the .exe's imports (normal and delay-loaded) with dumpbin and compares them with
allowed-imports.txt, which lists, one per line, dll!Function for every import that has
been checked to exist on Windows 7 SP1. Anything else, such as a C runtime DLL
(VCRUNTIME140.dll, ucrtbase.dll, api-ms-win-crt-*) or a Windows 8+ function, fails the
build. A new import is added to the list only after checking that Windows 7 has it:
the "Minimum supported client" on its Microsoft Learn page says Windows 7 or earlier.

build.ps1 runs this after linking each architecture.

.PARAMETER Exe
The .exe to check.

.PARAMETER Dumpbin
Path to dumpbin.exe (build.ps1 passes the one from the v143 tools).

.PARAMETER Show
Print every import, to review new ones before adding them to the list.
#>
param(
    [Parameter(Mandatory)] [string]$Exe,
    [string]$Dumpbin = 'dumpbin.exe',
    [switch]$Show
)

$ErrorActionPreference = 'Stop'
$listFile = Join-Path $PSScriptRoot 'allowed-imports.txt'

$allowed = @{}
foreach ($line in Get-Content $listFile -Encoding UTF8) {
    # Lines starting with # are comments; "#" inside an entry is an ordinal (comctl32.dll!#345).
    $entry = $line.Trim().TrimStart([char]0xFEFF)
    if ($entry -and -not $entry.StartsWith('#')) { $allowed[$entry.ToLowerInvariant()] = $true }
}

$output = & $Dumpbin /nologo /imports $Exe
if ($LASTEXITCODE -ne 0) { throw "dumpbin failed on $Exe" }

$imports = New-Object System.Collections.Generic.SortedSet[string]
$dll = $null
foreach ($line in $output) {
    if ($line -match '^\s{4}(\S+\.dll)\s*$') {
        $dll = $Matches[1].ToLowerInvariant()
    } elseif ($dll -and $line -match '^\s+Ordinal\s+(\d+)\s*$') {
        [void]$imports.Add("$dll!#$($Matches[1])")
    } elseif ($dll -and $line -match '^\s+(?:[0-9A-Fa-f]+\s+)?[0-9A-Fa-f]+\s+([A-Za-z_?@$][\w@?$]*)\s*$') {
        [void]$imports.Add("$dll!$($Matches[1])")
    } elseif ($line -match '^\s+Summary\s*$') {
        break
    }
}

if ($imports.Count -eq 0) { throw "No imports found in $Exe; has dumpbin's output format changed?" }

$dlls = $imports | ForEach-Object { $_.Split('!')[0] } | Sort-Object -Unique
$unexpected = @($imports | Where-Object { -not $allowed.ContainsKey($_.ToLowerInvariant()) })

if ($Show) { $imports | ForEach-Object { Write-Host $_ } }

$name = Split-Path $Exe -Leaf
if ($unexpected.Count -gt 0) {
    Write-Host "$name imports $($unexpected.Count) function(s) not on the Windows 7 allowlist ($listFile):" -ForegroundColor Red
    $unexpected | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    Write-Host 'Check each one exists on Windows 7 SP1 before adding it to the list, or load it at runtime (src\win7.h).'
    exit 1
}
Write-Host "Import check passed: $($imports.Count) imports from $($dlls -join ', ')"
exit 0
