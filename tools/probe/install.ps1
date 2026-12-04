# Installs the OpenEM4 probe as a mod of an Emergency 4 installation.
#
#   pwsh tools/probe/install.ps1 -Game "D:\Games\EMERGENCY 4 Deluxe"
#
# The mod is the installation's own campaign with its first missions' scripts replaced.
#
# Second run (the default), about 6 minutes:
#   1. Run the command above, then start the game and load the mod "OpenEM4 Probe".
#   2. Start a new campaign. Mission 1 (mission 1's map) runs by itself for 2 min 15 s and
#      ends in success. Do not click on the map. If an error dialog opens, click Ignore.
#   3. Click through the result screens and start the next mission. It loads mission 7's map,
#      runs by itself for about 11 seconds and fails on purpose. If a dialog opens near its end,
#      click Ignore (or OK).
#   4. Quit the game. Send logfile.txt from the game's folder (beside Em4.exe).
#
# First run: add -Run 1. Mission 1 runs probe.script for about three minutes.
#
# Results are the lines starting "PRB " in logfile.txt; tools/probe/prb.ps1 compares them with
# OpenEM4's.
param(
    [Parameter(Mandatory)][string]$Game,
    [string]$Name = 'OpenEM4 Probe',
    [ValidateSet(1, 2)][int]$Run = 2
)

$ErrorActionPreference = 'Stop'
$data = Join-Path $Game 'Data'
$campaign = Join-Path $data 'Specs\campaign.xml'
if (-not (Test-Path $campaign)) { throw "No Data\Specs\campaign.xml under $Game" }

$mod = Join-Path $Game "Mods\$Name"
$utf16 = [System.Text.UnicodeEncoding]::new($false, $true)  # Little endian with a byte order mark, as the game's own.

function Write-Script([string]$source, [string]$target) {
    # The game's scripts are ASCII with CRLF line ends.
    $text = (Get-Content -Raw $source) -replace "`r?`n", "`r`n"
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    [System.IO.File]::WriteAllText($target, $text, [System.Text.Encoding]::ASCII)
}

# A campaign entry with the probe's script and, if given, another map, without its video.
function Set-Mission([string]$spec, [string]$mission, [string]$script, [string]$map) {
    $entry = ([regex]"<mission name=`"$mission`"[^>]*>").Match($spec).Value
    if (-not $entry) { throw "campaign.xml has no $mission entry" }
    $probe = $entry -replace 'script="[^"]*"', "script=`"mod:Scripts/Game/Mission/$script`"" -replace '\s+video="[^"]*"', ''
    if ($map) { $probe = $probe -replace 'map="[^"]*"', "map=`"$map`"" }
    if ($probe -notmatch [regex]::Escape($script)) { throw "$mission names no script" }
    return $spec.Replace($entry, $probe)
}

New-Item -ItemType Directory -Force (Join-Path $mod 'Specs') | Out-Null
[System.IO.File]::WriteAllText((Join-Path $mod 'e4mod.info'),
    "<e4mod>`r`n    <mod name=`"$Name`" author=`"OpenEM4`" comment=`"Measures the original engine. See tools/probe in the OpenEM4 repository.`" />`r`n</e4mod>`r`n", $utf16)

# Mission 1 keeps its map and budget. In the second run mission 2 plays mission 7's map.
$spec = Get-Content -Raw $campaign
if ($Run -eq 1) {
    $spec = Set-Mission $spec 'MISSION01' 'probe.script' $null
    Write-Script (Join-Path $PSScriptRoot 'probe.script') (Join-Path $mod 'Scripts\Game\Mission\probe.script')
} else {
    $spec = Set-Mission $spec 'MISSION01' 'probe2a.script' $null
    $spec = Set-Mission $spec 'MISSION02' 'probe2b.script' 'mod:Maps/m07.e4m'
    Write-Script (Join-Path $PSScriptRoot 'probe2a.script') (Join-Path $mod 'Scripts\Game\Mission\probe2a.script')
    Write-Script (Join-Path $PSScriptRoot 'probe2b.script') (Join-Path $mod 'Scripts\Game\Mission\probe2b.script')
}
[System.IO.File]::WriteAllText((Join-Path $mod 'Specs\campaign.xml'), $spec, $utf16)
Write-Script (Join-Path $PSScriptRoot 'probecmd.script') (Join-Path $mod 'Scripts\Game\Command\probecmd.script')

"Installed run $Run to $mod"
