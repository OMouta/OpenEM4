# Installs the OpenEM4 probe as a mod of an Emergency 4 installation.
#
#   pwsh tools/probe/install.ps1 -Game "D:\Games\EMERGENCY 4 Deluxe"
#
# The mod is the installation's own campaign with mission 1's script replaced by
# probe.script. Start a new campaign with the mod loaded; the mission runs by itself and ends
# after about three minutes. Its results are the lines starting "PRB " in logfile.txt.
param(
    [Parameter(Mandatory)][string]$Game,
    [string]$Name = 'OpenEM4 Probe'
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

New-Item -ItemType Directory -Force (Join-Path $mod 'Specs') | Out-Null
[System.IO.File]::WriteAllText((Join-Path $mod 'e4mod.info'),
    "<e4mod>`r`n    <mod name=`"$Name`" author=`"OpenEM4`" comment=`"Measures the original engine. See tools/probe in the OpenEM4 repository.`" />`r`n</e4mod>`r`n", $utf16)

# Mission 1 keeps its map and budget and gets the probe's script, without its video.
$spec = Get-Content -Raw $campaign
$mission = [regex]'<mission name="MISSION01"[^>]*>'
$entry = $mission.Match($spec).Value
if (-not $entry) { throw 'campaign.xml has no MISSION01 entry' }
$probe = $entry -replace 'script="[^"]*"', 'script="mod:Scripts/Game/Mission/probe.script"' -replace '\s+video="[^"]*"', ''
if ($probe -notmatch 'probe\.script') { throw 'MISSION01 names no script' }
[System.IO.File]::WriteAllText((Join-Path $mod 'Specs\campaign.xml'), $spec.Replace($entry, $probe), $utf16)

Write-Script (Join-Path $PSScriptRoot 'probe.script') (Join-Path $mod 'Scripts\Game\Mission\probe.script')
Write-Script (Join-Path $PSScriptRoot 'probecmd.script') (Join-Path $mod 'Scripts\Game\Command\probecmd.script')

"Installed to $mod"
