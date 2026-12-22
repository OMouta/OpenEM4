# Writes the third probe run's mod. run.ps1 calls it; prb.ps1 -Predict does too, into a folder of
# its own, so that OpenEM4 plays the very files the original gets.
#
# The mod is Data's campaign with its first missions replaced by the probe's, and the few files
# the missions ask about: materials, sounds, a soundtrack, a language file and two prototypes.
# Everything but the scripts is made here from the installation's own Data.
param(
    [Parameter(Mandatory)][string]$Data,  # The game's Data folder.
    [Parameter(Mandatory)][string]$Mod,   # The mod's folder. Its earlier probe files are replaced.
    [string]$Name = 'OpenEM4 Probe',
    [string[]]$Play,                      # Keys of missions.ps1 to play, in order. All without it.
    [hashtable]$Skip = @{}                # Steps to leave out, by key.
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'missions.ps1')
$utf16 = [System.Text.UnicodeEncoding]::new($false, $true)  # Little endian with a byte order mark, as the game's own.

function Write-Text([string]$path, [string]$text, $encoding) {
    $target = Join-Path $Mod $path
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    [System.IO.File]::WriteAllText($target, ($text -replace "`r?`n", "`r`n"), $encoding)
}

function Read-Script([string]$name) { Get-Content -Raw (Join-Path $PSScriptRoot $name) }

$info = Join-Path $Mod 'e4mod.info'
if ((Test-Path $Mod) -and -not ((Test-Path $info) -and (Get-Content -Raw $info) -match 'author="OpenEM4"')) { throw "$Mod is not the probe's mod" }

# Old scripts go, and with them the .pscript files the game wrote beside them: it might run those.
foreach ($folder in 'Scripts', 'Specs', 'Lang', 'Audio', 'Prototypes') {
    $old = Join-Path $Mod $folder
    if (Test-Path $old) { Remove-Item -Recurse -Force $old }
}

Write-Text 'e4mod.info' "<e4mod>`n    <mod name=`"$Name`" author=`"OpenEM4`" comment=`"Measures the original engine. See tools/probe in the OpenEM4 repository.`" />`n</e4mod>`n" $utf16

# ---- missions ----

$ascii = [System.Text.Encoding]::ASCII
$shared = (Read-Script 'probe3.inc').TrimEnd()
$list = @($probeMissions)
if ($Play) { $list = @($Play | ForEach-Object { $key = $_; $probeMissions | Where-Object Key -eq $key }) }

$written = @{}
for ($i = 0; $i -lt $list.Count; $i++) {
    $m = $list[$i]
    if ($written[$m.Script]) { continue }
    $written[$m.Script] = $true
    $text = (Read-Script "$($m.Script).script").Replace("`t//@include probe3.inc", $shared)
    $without = $Skip[$m.Key] ? (($Skip[$m.Key] | ForEach-Object { "mStep == $_" }) -join ' || ') : 'false'
    $text = $text.Replace('@LETTER@', $m.Letter).Replace('if (false) // steps left out', "if ($without)")
    Write-Text "Scripts/Game/Mission/$($m.Script).script" $text $ascii
}

$spec = Get-Content -Raw (Join-Path $Data 'Specs\campaign.xml')
$number = 0
$spec = [regex]::Replace($spec, '<mission name="(MISSION[^"]*)"[^>]*>', {
    param($found)
    $entry = $found.Value
    $script:number++
    $index = $script:number - 1
    if ($found.Groups[1].Value -match '^MISSION\d\d$' -and $index -lt $list.Count) {
        $m = $list[$index]
        return "<mission name=`"$($found.Groups[1].Value)`" index=`"$($index + 1)`" order=`"$index`" budget=`"$($m.Budget)`" map=`"mod:Maps/$($m.Map).e4m`" script=`"mod:Scripts/Game/Mission/$($m.Script).script`" />"
    }
    return $entry -replace 'order="\d+"', "order=`"$(100 + $index)`""
})
Write-Text 'Specs/campaign.xml' $spec $utf16

Write-Text 'Scripts/Game/Mission/fp_freeplay.script' (Read-Script 'probe3fp.script') $ascii
Write-Text 'Scripts/Game/Command/probecmd.script' (Read-Script 'probecmd.script') $ascii
Write-Text 'Scripts/Game/Command/probe3cmd.script' (Read-Script 'probe3cmd.script') $ascii
Write-Text 'Scripts/Game/Command/probe3cmd2.script' (Read-Script 'probe3cmd2.script') $ascii
Write-Text 'Scripts/Game/Command/probe3faults.script' (Read-Script 'probe3faults.script') $ascii
Write-Text 'Scripts/Game/Command/MD01StopConvoy.script' (Read-Script 'probe3stop.script') $ascii

# ---- materials (mission D) ----

$materials = [ordered]@{
    # name           combustion maxtemp burntime chargetime cooling heatres
    prb_source   = 1, 200, 1000, 0, 0, 99999
    prb_hot      = 1, 1000, 1000, 0, 0, 99999
    prb_gauge    = 1000000, 200, 60, 0, 0, 0
    prb_gauge40  = 1000000, 200, 60, 0, 0, 40
    prb_gauge150 = 1000000, 200, 60, 0, 0, 150
    prb_gaugecool = 1000000, 200, 60, 0, 100, 0
    prb_burn5    = 1, 100, 5, 0, 0, 99999
    prb_burn10   = 1, 100, 10, 0, 0, 99999
    prb_burn20   = 1, 100, 20, 0, 0, 99999
    prb_charge10 = 1, 200, 30, 10, 0, 99999
    prb_brazier  = 1, 200, 1000, 0, 0, 99999
    prb_damp     = 3000, 150, 60, 10, 100, 0
    prb_dry      = 3000, 150, 60, 10, 0, 0
    prb_wood     = 1, 500, 1000, 0, 0, 99999
}
$rows = foreach ($n in $materials.Keys) {
    $v = $materials[$n]
    "    <material name=`"$n`" combustion=`"$($v[0]).00`" maxtemp=`"$($v[1]).00`" burntime=`"$($v[2]).00`" chargetime=`"$($v[3]).00`" cooling=`"$($v[4]).00`" heatres=`"$($v[5]).00`" force=`"0.00`" forceradius=`"0.00`" explode=`"0`" />"
}
$text = Get-Content -Raw (Join-Path $Data 'Specs\materials.xml')
Write-Text 'Specs/materials.xml' ($text -replace '</Materials>', (($rows -join "`n") + "`n</Materials>")) $utf16

# A wood pile of each material: Data's woodenslatpile01 with its own path and its fire object's
# material replaced. The file is a tree of strings, each a 32-bit length and UTF-16 characters.
$latin = [System.Text.Encoding]::Latin1  # A character a byte, so that Replace works on bytes.
function Get-Packed([string]$text) {
    $latin.GetString([System.BitConverter]::GetBytes([int]$text.Length)) + $latin.GetString([System.Text.Encoding]::Unicode.GetBytes($text))
}
$pile = 'Prototypes/Objects/Construction/woodenslatpile01.e4p'
$source = $latin.GetString([System.IO.File]::ReadAllBytes((Join-Path $Data $pile)))
$wood = Get-Packed 'Wood'
if ($source.Split($wood).Count -ne 2) { throw "$pile does not name the material Wood once" }
New-Item -ItemType Directory -Force (Join-Path $Mod 'Prototypes\Objects\prb') | Out-Null
foreach ($n in $materials.Keys) {
    $file = "Prototypes/Objects/prb/$($n -replace '^prb_').e4p"
    $made = $source.Replace($wood, (Get-Packed $n)).Replace((Get-Packed "mod:$pile"), (Get-Packed "mod:$file"))
    [System.IO.File]::WriteAllBytes((Join-Path $Mod $file), $latin.GetBytes($made))
}

# ---- files whose choice mission G reads back ----

$persons = 'Prototypes\Persons\Civil'
New-Item -ItemType Directory -Force (Join-Path $Mod $persons) | Out-Null
Copy-Item (Join-Path $Data "$persons\civilwoman01_red.e4p") (Join-Path $Mod "$persons\civilski01.e4p")
Copy-Item (Join-Path $Data "$persons\civilwoman02_red.e4p") (Join-Path $Mod "$persons\prb_new.e4p")
Write-Text 'Lang/en/command.xml' @'
<strings>
<string name="Heal">PRB heal</string>
<string name="PRB_TWICE">first</string>
<string name="PRB_TWICE">second</string>
<string name="PRB_MARKS">a\nb §c§d</string>
</strings>
'@ $utf16

# ---- sounds (mission S) ----

# A mono wave of 16 bits at 22,050 Hz, as Data's are, with a whole number of periods.
function Write-Tone([string]$path, [int]$hertz, [double]$seconds) {
    $rate = 22050
    $n = [int]($rate * $seconds)
    $target = Join-Path $Mod $path
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    $w = [System.IO.BinaryWriter]::new([System.IO.File]::Create($target))
    $w.Write($ascii.GetBytes('RIFF')); $w.Write([int](36 + 2 * $n)); $w.Write($ascii.GetBytes('WAVEfmt '))
    $w.Write([int]16); $w.Write([int16]1); $w.Write([int16]1); $w.Write([int]$rate); $w.Write([int](2 * $rate)); $w.Write([int16]2); $w.Write([int16]16)
    $w.Write($ascii.GetBytes('data')); $w.Write([int](2 * $n))
    for ($i = 0; $i -lt $n; $i++) { $w.Write([int16](8000 * [math]::Sin(2 * [math]::PI * $hertz * $i / $rate))) }
    $w.Dispose()
}
Write-Tone 'Audio/FX/prb/tone.wav' 1000 1
Write-Tone 'Audio/FX/prb/tone2.wav' 2500 1
Write-Tone 'Audio/FX/prb/beep.wav' 1000 1

$tracks = Get-Content -Raw (Join-Path $Data 'Audio\Soundtracks\soundtracks.xml')
Write-Text 'Audio/Soundtracks/soundtracks.xml' ($tracks -replace '</soundtracks>', @'
	<soundtrack name="prb">
		<music id="0" file="mod:Audio/Soundtracks/background_05.ogg" level="0.0" next="0">
			<transition target="0.3" mode="start" />
		</music>
		<music id="1" file="mod:Audio/Soundtracks/action_04.ogg" level="0.3" next="1">
			<transition target="0.5" mode="fade_sync" />
		</music>
		<music id="2" file="mod:Audio/Soundtracks/action_04_low.ogg" level="0.5" next="prev">
			<transition target="0.3" mode="fade_sync" />
		</music>
		<music id="3" file="mod:Audio/Soundtracks/mission_won.ogg" level="0.7" next="stop">
		</music>
	</soundtrack>
</soundtracks>
'@) $utf16

"Installed $($list.Count) missions to $Mod"
