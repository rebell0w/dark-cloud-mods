@echo off
rem Installs the downloaded texture packs (HD-Textures-partN-of-M.zip, Remastered-Textures-...)
rem that sit next to this file into Dark Cloud's mods folder. Just double-click it.
set "SELF=%~f0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "& ([scriptblock]::Create(((Get-Content -LiteralPath $env:SELF -Raw) -split ('#'+'PS'+'#'), 2)[1]))"
pause
exit /b
#PS#
$ErrorActionPreference = 'Stop'
$here = Split-Path -LiteralPath $env:SELF

$parts = @(Get-ChildItem -LiteralPath $here -Filter '*-part*-of-*.zip' | Where-Object { $_.Name -match '^(.+)-part(\d+)-of-(\d+)\.zip$' })
if (-not $parts) {
    Write-Host "No texture parts found. Put the downloaded ...-partN-of-M.zip files in the same folder as this installer:"
    Write-Host "  $here"
    return
}

# Which packs are complete?
$ready = @()
foreach ($g in $parts | Group-Object { ($_.Name -replace '-part\d+-of-\d+\.zip$', '') }) {
    $total = [int]($g.Group[0].Name -replace '^.+-of-(\d+)\.zip$', '$1')
    $have = $g.Group | ForEach-Object { [int]($_.Name -replace '^.+-part(\d+)-of-\d+\.zip$', '$1') }
    $missing = 1..$total | Where-Object { $_ -notin $have }
    if ($missing) {
        Write-Host ("{0}: missing part(s) {1} of {2}. Download them, then run this again." -f $g.Name, ($missing -join ', '), $total) -ForegroundColor Yellow
    } else {
        $ready += , @($g.Name, ($g.Group | Sort-Object { [int]($_.Name -replace '^.+-part(\d+)-of-\d+\.zip$', '$1') }))
    }
}
if (-not $ready) { return }

# Find the mods folder: next to this file, in a folder above it, or ask.
function Find-Mods($dir) {
    if (-not $dir) { return $null }
    if ((Split-Path -Leaf $dir) -eq 'mods' -and (Test-Path -LiteralPath (Join-Path (Split-Path $dir) 'ModManager'))) { return $dir }
    if (Test-Path -LiteralPath (Join-Path $dir 'ModManager')) { return (Join-Path $dir 'mods') }
    return $null
}
$mods = $null
for ($d = $here; $d -and -not $mods; $d = Split-Path $d) { $mods = Find-Mods $d }
while (-not $mods) {
    Add-Type -AssemblyName System.Windows.Forms
    $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
    $dlg.Description = 'Pick your Dark Cloud PC folder (the one with ModManager and Chronicle in it)'
    if ($dlg.ShowDialog() -ne 'OK') { Write-Host 'Cancelled.'; return }
    $mods = Find-Mods $dlg.SelectedPath
    if (-not $mods) { Write-Host "That folder has no ModManager folder in it. Pick the Dark Cloud PC folder." -ForegroundColor Yellow }
}
New-Item -ItemType Directory -Force -Path $mods | Out-Null
Write-Host "Installing into $mods"

foreach ($r in $ready) {
    $name, $files = $r
    foreach ($f in $files) {
        Write-Host "  $($f.Name) ..."
        & (Join-Path $env:SystemRoot 'System32\tar.exe') -xf $f.FullName -C $mods  # Windows' own tar, not one from Git etc.
        if ($LASTEXITCODE) { throw "Could not unpack $($f.Name) (is the download complete?)" }
    }
}

Write-Host ''
Write-Host 'Done. Open Dark Cloud Mod Manager, turn on HD Texture Loader (from the mods download), HD Textures and Remastered Textures (in that order),' -ForegroundColor Green
Write-Host 'then press Build & Play. You can delete the downloaded zip parts now.' -ForegroundColor Green
