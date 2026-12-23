<#
.SYNOPSIS
Packs the shared About page (web\aboutkit, synced from AboutKit) into one HTML file.

.DESCRIPTION
There is no Win32 version of AboutKit, and Disk Scout has no web view, so Help > About Disk
Scout writes this file to its data folder and opens it in the default browser. A page opened
from disk can't fetch its data, so the script, texts, icons and licences all go inside.
build.ps1 runs this before compiling the resources.
#>
param(
    [Parameter(Mandatory)][string]$AboutKit,
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
$utf8 = New-Object Text.UTF8Encoding $false
$bundle = Join-Path $AboutKit 'bundle'
$types = @{ '.png' = 'image/png'; '.svg' = 'image/svg+xml'; '.txt' = 'text/plain;charset=utf-8' }

$data = [IO.File]::ReadAllText((Join-Path $bundle 'about.json'), $utf8)
$data = [regex]::Replace($data, '"((?:images|icons|licences)/[^"\\]+)"', {
    param($match)
    $file = Join-Path $bundle $match.Groups[1].Value
    $type = $types[[IO.Path]::GetExtension($file).ToLowerInvariant()]
    if (-not $type) { throw "No content type for $file" }
    '"data:' + $type + ';base64,' + [Convert]::ToBase64String([IO.File]::ReadAllBytes($file)) + '"'
})
# "</script>" inside the data or the script would end the script element early.
$data = $data.Replace('<', '\u003c')
$script = [IO.File]::ReadAllText((Join-Path $AboutKit 'aboutkit.js'), $utf8)
$script = [regex]::Replace($script, '(?i)</(script)', '<\/$1')

$page = @'
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>About Disk Scout</title>
<style>
body { margin: 0; background: #fff; color: #1b1b1b; font: 16px "Segoe UI", sans-serif; }
@media (prefers-color-scheme: dark) { body { background: #101311; color: #f1f3ed; } }
#about { max-width: 720px; margin: 0 auto; }
#about p { padding: 24px; }
</style>
</head>
<body>
<div id="about"><p>Disk Scout @VERSION@. This page needs a current browser, such as Edge, Chrome or Firefox.</p></div>
<script>
@SCRIPT@
</script>
<script>
(function () {
  var dark = matchMedia("(prefers-color-scheme: dark)").matches;
  var about = document.getElementById("about");
  var page = document.createElement("div");
  about.parentNode.insertBefore(page, about);
  page.style.cssText = "max-width:720px;margin:0 auto";
  AboutKit.mount(page, {
    version: "@VERSION@",
    data: @DATA@,
    theme: dark ? { background: "#101311", text: "#f1f3ed", accent: "#c5f36d" }
                : { background: "#ffffff", text: "#1b1b1b", accent: "#4a7a12" }
  }).then(function () { about.remove(); });
})();
</script>
</body>
</html>
'@
$page = $page.Replace('@VERSION@', $Version).Replace('@SCRIPT@', $script).Replace('@DATA@', $data)
[IO.File]::WriteAllText($Out, $page, $utf8)
Write-Host "About page: $([math]::Round((Get-Item $Out).Length / 1KB)) KB"
