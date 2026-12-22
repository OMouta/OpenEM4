# The probe's "PRB " lines, as OpenEM4 predicts them and as the original wrote them.
#
#   pwsh tools/probe/prb.ps1 -Predict -Exe build/native/bin/openem4.exe -Data "<game>\Data"
#       Runs each mission of the second probe run under OpenEM4 headless and writes its lines to
#       tools/probe/<mission>.prb. A host call that fails in OpenEM4 is a line "ERR <message>".
#   pwsh tools/probe/prb.ps1 -Log "<game>\logfile.txt"
#       Splits the original's log by mission and writes <mission>.orig.prb beside the log.
#       Then: git diff --no-index tools/probe/probe2a.prb <log folder>/probe2a.orig.prb
#   pwsh tools/probe/prb.ps1 -Predict -Run 3 -Out <folder> -Exe ... -Data ...
#       The same for the third run's missions, probe3<letter>.prb, too long to keep in the
#       repository. -Log splits that run's logfile.txt too.
param(
    [switch]$Predict,
    [string]$Exe,
    [string]$Data,
    [string]$Log,
    [ValidateSet(2, 3)][int]$Run = 2,
    [string]$Out = $PSScriptRoot
)

$ErrorActionPreference = 'Stop'

# The second run's missions: script, map and how long it runs.
$missions = @(
    @{ Name = 'probe2a'; Map = 'mod:Maps/m01.e4m'; For = 140 },
    @{ Name = 'probe2b'; Map = 'mod:Maps/m07.e4m'; For = 15 }
)
if ($Run -eq 3) {
    . (Join-Path $PSScriptRoot 'missions.ps1')
    # OpenEM4 gives P the map's budget, so that it always plays its first part.
    $missions = $probeMissions | Where-Object Key -notin 'P2', 'P3' | ForEach-Object { @{ Name = $_.Script; Map = "mod:Maps/$($_.Map).e4m"; For = $_.For } }
}

function Get-Prediction($m, [string[]]$extra) {
    $trace = & $Exe --run $m.Map --root $root --root $Data --mission "mod:Scripts/Game/Mission/$($m.Name).script" --for $m.For @extra 2>&1
    foreach ($t in $trace) {
        $s = "$t"
        if ($s -match "^[0-9.]+ log '(PRB (?!MADE |STEP |SKIP ).*)'$") { $Matches[1] }
        elseif ($s -match '^[0-9.]+ error [^ ]+: (.*)$') { "ERR $($Matches[1])" }
    }
}

if ($Predict) {
    if (-not $Exe -or -not $Data) { throw '-Predict needs -Exe and -Data' }
    $root = Join-Path ([System.IO.Path]::GetTempPath()) "openem4-probe-$PID"
    New-Item -ItemType Directory -Force $Out | Out-Null
    try {
        if ($Run -eq 3) { & (Join-Path $PSScriptRoot 'install3.ps1') -Data $Data -Mod $root | Out-Null }
        else { New-Item -ItemType Directory -Force (Join-Path $root 'Scripts\Game\Mission') | Out-Null }
        foreach ($m in $missions) {
            if ($Run -eq 2) { Copy-Item (Join-Path $PSScriptRoot "$($m.Name).script") (Join-Path $root 'Scripts\Game\Mission') }
            $lines = Get-Prediction $m @()
            [System.IO.File]::WriteAllLines((Join-Path $Out "$($m.Name).prb"), [string[]]$lines)
            "$($m.Name): $(@($lines).Count) lines"
        }
        # Probe 17 under the other trigger rule: OpenEM4 tests a mover's shape by default, and
        # its origin with --triggers origin. Only the P17 lines differ.
        if ($Run -eq 2) {
            $origin = Get-Prediction $missions[0] @('--triggers', 'origin') | Where-Object { $_.StartsWith('PRB P17 ') }
            [System.IO.File]::WriteAllLines((Join-Path $Out 'probe2a.origin.prb'), [string[]]$origin)
        }
    } finally {
        Remove-Item -Recurse -Force $root
    }
}

if ($Log) {
    # The original prefixes a script's System::Log with '!'. A line from a later mission's Start
    # begins its section.
    $current = $null
    $sections = @{}
    # A script error is '?(<script>): Error: <message>'; it is kept as 'ERR <message>'.
    foreach ($line in [System.IO.File]::ReadLines($Log)) {
        if ($line -match '^\?\([^)]*\): Error: (.*)$') {
            if ($current) { $sections[$current].Add("ERR $($Matches[1])") }
            continue
        }
        # The first run's commands, which the mod keeps, log 'PRB C ' as they load.
        # MADE, STEP and SKIP lines are for run.ps1.
        if ($line -notmatch '^!PRB (?!C |MADE |STEP |SKIP )') { continue }
        $text = $line.Substring(1)
        # P's next line says which of its three plays it is.
        if ($text -match '^PRB START (\w+) version' -and $Matches[1] -ne 'P') { $current = $Matches[1] -in 'A', 'B' ? "probe2$($Matches[1].ToLower())" : "probe3$($Matches[1].ToLower())" }
        elseif ($text -match '^PRB P1 play (\d)') { $current = "probe3p$($Matches[1])" }
        if (-not $current) { continue }
        if (-not $sections[$current]) { $sections[$current] = [System.Collections.Generic.List[string]]::new() }
        $sections[$current].Add($text)
    }
    foreach ($name in $sections.Keys) {
        [System.IO.File]::WriteAllLines((Join-Path (Split-Path -Parent (Resolve-Path $Log)) "$name.orig.prb"), $sections[$name])
        "${name}: $($sections[$name].Count) lines"
    }
}
exit 0
