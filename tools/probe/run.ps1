# The third probe run in the original game, from one command:
#
#   pwsh tools/probe/run.ps1
#
# It installs the mod "OpenEM4 Probe", then waits for the game to be started, by hand, and records
# it until it exits: the log with times, frames, memory, pictures of the game while it is in front,
# and the sound of mission S. It sends the game no input. Results go to build/probe/run3-<time>.
#
# After a crash, or to go on another day, run it again: missions that ended are left out, and one
# that broke off is played again, after the others and without the step it crashed in, up to three
# times in all. -Fresh starts over.
#
# It changes two things of the installation: the probe's own mod folder, and em4.cfg, where the
# game is set to a 1600x900 window while the probe runs. The old em4.cfg is put back when the game
# exits, or by the next run if this window was closed before that.
#
# Three beeps mean that a mission did not start or does not end. This window then says which.
#
# Optional, in build/tools: PresentMon-2.6.0-x64.exe for frames, looprec.exe (looprec.cpp) for sound,
# deskshot.exe (deskshot.cpp) for pictures.
param(
    [string]$Game,   # The folder that holds Em4.exe. Found through Steam without it.
    [switch]$Fresh,
    [string]$Out = (Join-Path $PSScriptRoot '..\..\build\probe')
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'missions.ps1')

if (-not $Game) { $Game = Find-Game }
if (-not $Game -or -not (Test-Path (Join-Path $Game 'Em4.exe'))) { throw 'No game found. Add -Game "<the folder that holds Em4.exe>".' }
$Game = (Resolve-Path $Game).Path.TrimEnd('\')
$exe = Join-Path $Game 'Em4.exe'
$log = Join-Path $Game 'logfile.txt'
$cfg = Join-Path $Game 'em4.cfg'
$mod = Join-Path $Game 'Mods\OpenEM4 Probe'
$tools = Join-Path $PSScriptRoot '..\..\build\tools'

# The running game, or null. One started as administrator hides its path.
function Find-Process { Get-Process -Name Em4 -ErrorAction SilentlyContinue | Where-Object { -not $_.Path -or $_.Path -eq $exe } | Select-Object -First 1 }

if (Find-Process) { throw 'The game is running. Quit it, then run this again.' }

New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$kept = Join-Path $Out 'em4.cfg.before'  # Here only while em4.cfg is changed.

# ---- what is left to play ----

$ended = @{}
$begun = @{}
$skip = @{}
$dead = @{}
if (-not $Fresh) {
    foreach ($file in Get-ChildItem $Out -Directory -Filter 'run3-*' | ForEach-Object { Join-Path $_.FullName 'missions.txt' } | Where-Object { Test-Path $_ }) {
        foreach ($line in Get-Content $file) {
            $what, $key, $step = $line -split ' '
            if ($what -eq 'end') { $ended[$key] = $true }
            elseif ($what -eq 'dead') { $dead[$key] = $true }
            elseif ($what -eq 'begin') { $begun[$key] = 1 + $begun[$key] }
            # The step it crashed in. If it crashes again the cause may be an order given shortly before.
            else { $skip[$key] = @($skip[$key]) + @([math]::Max(2, [int]$step - ($skip[$key] ? 4 : 0))..[int]$step) | Where-Object { $_ } | Sort-Object -Unique }
        }
    }
}
$broken = @($probeMissions | Where-Object { $_.Key -ne 'P1' -and -not $ended[$_.Key] -and ($dead[$_.Key] -or $begun[$_.Key] -ge 3) } | ForEach-Object Key)
if ($broken) { "Left out, since they did not start or broke off three times: $($broken -join ' ')" }
$open = @($probeMissions | Where-Object { $_.Key -ne 'P1' -and -not $ended[$_.Key] -and $_.Key -notin $broken } | ForEach-Object Key)
# P1 always comes first: it takes the session's one error dialog, and is over in ten seconds.
# B always comes last: a campaign does not go on after a mission that failed. H, which needs the
# player, comes before it.
$play = @('P1') + @($open | Where-Object { $_ -notin 'H', 'B' -and -not $begun[$_] }) + @($open | Where-Object { $_ -notin 'H', 'B' -and $begun[$_] }) + @($open | Where-Object { $_ -in 'H', 'B' })
$campaign = $open.Count -gt 0
$freeplay = -not $ended['FP']
if (-not $campaign -and -not $freeplay) {
    "Everything has been played. The results are in $Out. -Fresh starts over."
    exit 0
}

$dir = (New-Item -ItemType Directory (Join-Path $Out "run3-$(Get-Date -Format yyyyMMdd-HHmmss)")).FullName
$shots = (New-Item -ItemType Directory (Join-Path $dir 'shots')).FullName

# ---- the installation ----

& (Join-Path $PSScriptRoot 'install3.ps1') -Data (Join-Path $Game 'Data') -Mod $mod -Play $play -Skip $skip | Out-Null
$short = Join-Path $mod 'Scripts\Game\Mission\probe3p.script'
if ($begun['P1'] -and -not $ended['P1']) { [System.IO.File]::WriteAllText($short, ([System.IO.File]::ReadAllText($short) -replace 'PRB_ERROR = 1', 'PRB_ERROR = 0')) }
Copy-Item -Recurse (Join-Path $mod 'Scripts') (Join-Path $dir 'scripts')  # Error messages name their lines.

if (Test-Path $kept) { Copy-Item $kept $cfg -Force }
if (Test-Path $cfg) {
    Copy-Item $cfg $kept -Force
    Copy-Item $cfg (Join-Path $dir 'em4.cfg')
    $text = [System.IO.File]::ReadAllText($cfg)
    foreach ($pair in @('r_fullscreen', 0), @('r_xres', 1600), @('r_yres', 900)) {
        $text = $text -replace "(name=`"$($pair[0])`" value=`")[^`"]*", "`${1}$($pair[1])"
    }
    [System.IO.File]::WriteAllText($cfg, $text, [System.Text.UnicodeEncoding]::new($false, $true))
}

# ---- pictures of the game's window ----

Add-Type -Namespace Probe -Name Window -MemberDefinition @'
public struct Rect { public int Left, Top, Right, Bottom; }
[System.Runtime.InteropServices.DllImport("user32")] public static extern System.IntPtr GetForegroundWindow();
[System.Runtime.InteropServices.DllImport("user32")] public static extern uint GetWindowThreadProcessId(System.IntPtr window, out uint id);
[System.Runtime.InteropServices.DllImport("user32")] public static extern bool GetClientRect(System.IntPtr window, out Rect rect);
public struct Point { public int X, Y; }
[System.Runtime.InteropServices.DllImport("user32")] public static extern bool ClientToScreen(System.IntPtr window, ref Point point);
[System.Runtime.InteropServices.DllImport("user32")] public static extern bool IsHungAppWindow(System.IntPtr window);
[System.Runtime.InteropServices.DllImport("user32")] public static extern bool IsIconic(System.IntPtr window);
[System.Runtime.InteropServices.DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(System.IntPtr context);
'@
$null = [Probe.Window]::SetProcessDpiAwarenessContext([IntPtr]-4)  # Sizes in real pixels on any monitor.

# Only while the game is in front, to leave other windows out.
function Save-Shot($process, [string]$name) {
    $window = $process.MainWindowHandle
    if (-not $camera -or $window -eq 0 -or [Probe.Window]::IsIconic($window) -or [Probe.Window]::IsHungAppWindow($window)) { return }
    [uint32]$owner = 0
    $null = [Probe.Window]::GetWindowThreadProcessId([Probe.Window]::GetForegroundWindow(), [ref]$owner)
    if ($owner -ne $process.Id) { return }
    $rect = [Probe.Window+Rect]::new()
    if (-not [Probe.Window]::GetClientRect($window, [ref]$rect) -or $rect.Right -lt 1 -or $rect.Bottom -lt 1) { return }
    $corner = [Probe.Window+Point]::new()
    $null = [Probe.Window]::ClientToScreen($window, [ref]$corner)
    $camera.StandardInput.WriteLine("$($corner.X) $($corner.Y) $($rect.Right) $($rect.Bottom) $shots\$name.jpg")
}

function Send-Beep([int]$times) { 1..$times | ForEach-Object { [console]::Beep(880, 250); Start-Sleep -Milliseconds 100 } }

function Show-Alarm([string]$text) {
    Write-Host "$([datetime]::Now.ToString('HH:mm:ss'))  $text" -ForegroundColor Yellow
    Send-Beep 3
}

# ---- waiting for the game ----

$steps = @('Start the game as you always do and load the mod "OpenEM4 Probe". Keep its window in front.')
if ($campaign) {
    $steps += "Start a NEW campaign and play its missions in order: $($play.Count) this time ($($play -join ' '))."
    $steps += 'The first opens one script error box. Click Ignore. After that the missions run by themselves; click through the screens between them.'
    if ('H' -in $play) { $steps += 'Mission H, near the end, needs you: follow its nine prompts.' }
    if ('B' -in $play) { $steps += 'Mission B, the last, fails on purpose and may open an error box. Click Ignore.' }
}
if ($freeplay) {
    $steps += 'From the main menu, start the endless freeplay game. One beep, seconds after the map shows, means that it is being recorded. Three beeps mean that it is not, or has stopped: quit the game.'
    $steps += 'Leave it alone for 5 minutes, until you hear two beeps. If an error box opens, click Ignore.'
}
if ($campaign) { $steps += 'If you hear three beeps, quit the game: a mission is stuck, and this window says which. Then run the same command again.' }
$steps += 'Quit the game. If it closes by itself before that, wait until this window says what it recorded, and run the same command again.'
''
for ($i = 0; $i -lt $steps.Count; $i++) { "  $($i + 1). $($steps[$i])" }
''
'Waiting for the game. Keep this window open.'

$process = $null
$frames = $null
$sound = $null
$camera = $null
try {
    while (-not $process) {
        $process = Find-Process
        if (-not $process) { Start-Sleep -Milliseconds 100 }
    }
    $null = $process.Handle  # Held open, so that the exit code can be read.
    $start = $process.StartTime.ToUniversalTime()

    $presentMon = Join-Path $tools 'PresentMon-2.6.0-x64.exe'
    if (Test-Path $presentMon) {
        $frames = Start-Process -FilePath $presentMon -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir\presentmon.log" -RedirectStandardError "$dir\presentmon.err" `
            -ArgumentList @('--session_name', 'OpenEM4Probe', '--stop_existing_session', '--process_id', $process.Id, '--date_time', '--terminate_on_proc_exit',
                '--no_console_stats', '--output_file', "`"$dir\frames.csv`"")
    }
    $recorder = Join-Path $tools 'looprec.exe'
    if (Test-Path "$tools\deskshot.exe") {
        $how = [System.Diagnostics.ProcessStartInfo]::new((Resolve-Path "$tools\deskshot.exe").Path, "`"$dir\shots.err`"")
        $how.UseShellExecute = $false
        $how.CreateNoWindow = $true
        $how.RedirectStandardInput = $true
        $how.StandardInputEncoding = [System.Text.UTF8Encoding]::new($false)
        $camera = [System.Diagnostics.Process]::Start($how)
        $camera.StandardInput.AutoFlush = $true
    }

    $memory = [System.IO.StreamWriter]::new("$dir\memory.csv")
    $memory.WriteLine('elapsed_s,working_bytes,private_bytes,foreground')
    $stamped = [System.IO.StreamWriter]::new("$dir\gamelog.tsv")
    $played = [System.IO.StreamWriter]::new("$dir\missions.txt")
    $played.AutoFlush = $true
    $offset = 0L
    $pending = ''
    $current = 'menu'
    $shorts = 0
    $step = 0
    $beats = 0
    $late = [double]::MaxValue  # When to say that a mission is stuck, and what to say.
    $alarm = ''
    $nextMemory = 0.0
    $nextShot = 0.0
    "Recording to $dir"

    do {
        $gone = $process.HasExited  # Read first, so that the last pass sees all the game wrote.
        $elapsed = ([datetime]::UtcNow - $start).TotalSeconds
        $lines = @()

        # The game writes a new log when it starts. Until then the file is the last session's.
        $file = Get-Item -LiteralPath $log -ErrorAction SilentlyContinue
        if ($file -and $file.LastWriteTimeUtc -ge $start.AddSeconds(-2)) {
            $stream = [System.IO.File]::Open($log, 'Open', 'Read', 'ReadWrite,Delete')
            try {
                if ($stream.Length -lt $offset) { $offset = 0L }
                if ($stream.Length -gt $offset) {
                    $null = $stream.Seek($offset, 'Begin')
                    $buffer = [byte[]]::new($stream.Length - $offset)
                    $read = $stream.Read($buffer, 0, $buffer.Length)
                    $offset += $read
                    $lines = ($pending + [System.Text.Encoding]::Latin1.GetString($buffer, 0, $read)) -split "`r?`n"
                    $pending = $lines[-1]
                    $lines = @($lines | Select-Object -SkipLast 1)
                }
            } finally { $stream.Dispose() }
        }

        $stamp = $elapsed.ToString('f3', [cultureinfo]::InvariantCulture)
        foreach ($line in $lines) {
            $stamped.WriteLine("$stamp`t$line")
            if ($line -match '^Load mission .*/(probe\w+)\.script') {
                $script = $Matches[1]
                $late = $elapsed + 30
                $alarm = ''
                continue
            }
            if (-not $alarm -and $line.StartsWith('!PRB ')) { $late = [double]::MaxValue }
            if ($line -match '^!PRB STEP (\d+)') { $step = [int]$Matches[1]; continue }
            if ($current -eq 'FP' -and $line.StartsWith('!PRB FP beat')) {
                if (-not $beats++) { "          The log is running."; Send-Beep 1 }  # The game may cover this window.
                $late = $elapsed + 20
                continue
            }
            if ($line -notmatch '^!PRB (START|END|SHOT|SAY|P1 play) (\w+)') { continue }
            $what = $Matches[1]
            $name = $Matches[2]
            if ($what -eq 'SAY') { "          $($line.Substring(9))" }
            elseif ($what -eq 'SHOT') { Save-Shot $process "$current-$name" }
            elseif ($what -eq 'END') {
                if ($name -eq 'P') { $name = $current }
                $played.WriteLine("end $name")
                $current = "$name-end"
                $late = [double]::MaxValue
                if ($name -eq 'FP') {
                    "$([datetime]::Now.ToString('HH:mm:ss'))  Freeplay is recorded. The game now tries calls that may close it. If it is still open in 15 seconds, quit it."
                    Send-Beep 2
                }
                if ($name -notlike 'P?') { continue }
                # Probe 1: the game wrote a .pscript beside the script. The next play of P finds the
                # script changed and newer than that, and the third play changed but older.
                $shorts++
                $cache = [System.IO.Path]::ChangeExtension($short, '.pscript')
                try {
                    if (Test-Path $cache) { Copy-Item $cache "$dir\probe3p-$name.pscript" }
                    $word = $shorts -eq 1 ? 'two' : 'three'
                    [System.IO.File]::WriteAllText($short, ([System.IO.File]::ReadAllText($short) -replace 'PRB_TEXT\[\] = "\w+"', "PRB_TEXT[] = `"$word`""), [System.Text.Encoding]::ASCII)
                    if ($word -eq 'three' -and (Test-Path $cache)) { (Get-Item $short).LastWriteTime = (Get-Item $cache).LastWriteTime.AddMinutes(-10) }
                    $stamped.WriteLine("$stamp`trun.ps1: probe3p.script says $word, $((Get-Item $short).LastWriteTime.ToString('o')); .pscript $(if (Test-Path $cache) { (Get-Item $cache).LastWriteTime.ToString('o') } else { 'none' })")
                } catch { $stamped.WriteLine("$stamp`trun.ps1: probe3p.script not changed: $_") }
            } else {
                if ($what -eq 'START' -and $name -eq 'P') { continue }  # Its next line says which play it is.
                if ($what -eq 'P1 play') { $name = "P$name" }
                if ($name -eq $current -or $current -eq "$name-end") { continue }  # Two START lines, or a game loaded.
                $current = $name
                $step = 0
                $played.WriteLine("begin $name")
                $most = ($probeMissions | Where-Object Key -eq $name).For
                $late = $elapsed + [math]::Max(180, 60 + ($name -eq 'H' ? 3 : 1.5) * $most)  # H waits for the player.
                $alarm = "$name should have ended by now. Quit the game and run the same command again."
                if ($name -eq 'FP') {
                    $late = $elapsed + 30
                    $alarm = 'Freeplay is not being recorded. Quit the game.'
                }
                "$([datetime]::Now.ToString('HH:mm:ss'))  $(if ($name -eq 'FP') { 'Freeplay' } else { "Mission $name, $([array]::IndexOf($play, $name) + 1) of $($play.Count), at most $([math]::Ceiling(($probeMissions | Where-Object Key -eq $name).For / 60)) minutes" })"
                if ($name -eq 'S' -and (Test-Path $recorder)) {
                    $sound = Start-Process -FilePath $recorder -WindowStyle Hidden -PassThru -RedirectStandardError "$dir\sound.err" -ArgumentList $process.Id, "`"$dir\sound.wav`"", 170
                }
            }
        }

        if ($elapsed -gt $late -and -not $gone) {
            $late = [double]::MaxValue
            if (-not $alarm) {
                # The game loaded its script but made no mission of it, and says nothing. No use in trying again.
                $name = ($probeMissions | Where-Object Script -eq $script | Select-Object -First 1).Key
                $played.WriteLine("dead $name")
                $alarm = "$name did not start. Quit the game and run the same command again, which will leave it out."
            }
            Show-Alarm $alarm
        }

        # A picture every five seconds, but not in the missions whose frames are measured.
        if ($elapsed -ge $nextShot -and $current -notin 'A', 'C' -and -not $gone) {
            $nextShot = $elapsed + 5
            Save-Shot $process "$current-$('{0:0000}' -f [int]$elapsed)"
        }
        if ($elapsed -ge $nextMemory -and -not $gone) {
            $nextMemory = $elapsed + 1
            $process.Refresh()
            [uint32]$owner = 0
            $null = [Probe.Window]::GetWindowThreadProcessId([Probe.Window]::GetForegroundWindow(), [ref]$owner)
            $memory.WriteLine("$stamp,$($process.WorkingSet64),$($process.PrivateMemorySize64),$($owner -eq $process.Id)")
        }
        if (-not $gone) { Start-Sleep -Milliseconds 50 }
    } until ($gone)

    $process.WaitForExit()
    if ($process.ExitCode -ne 0 -and $step -gt 1 -and $current -notlike '*-end') { $played.WriteLine("crash $current $step") }
    foreach ($writer in $memory, $stamped, $played) { $writer.Dispose() }
    if ($frames) { & $presentMon --session_name OpenEM4Probe --terminate_existing_session 2>&1 | Out-Null }  # It does not always see the exit.
    if ($camera) { $camera.StandardInput.Close() }
    foreach ($helper in $frames, $sound, $camera) { if ($helper) { $null = $helper.WaitForExit(15000) } }

    # ---- the results ----

    if (Test-Path $log) { Copy-Item $log $dir }
    # Whatever else the game wrote: saves, .pscript files, screenshots, its em4.cfg.
    Get-ChildItem $Game -Recurse -File | Where-Object { $_.LastWriteTimeUtc -ge $start -and $_.FullName -ne $log } | ForEach-Object {
        $target = Join-Path "$dir\written" $_.FullName.Substring($Game.Length + 1)
        New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
        Copy-Item -LiteralPath $_.FullName $target
    }
    $os = Get-CimInstance Win32_OperatingSystem
    @(
        "game: SHA-256 $((Get-FileHash $exe).Hash), exit code $($process.ExitCode), from $($start.ToString('o')) for $([int]($process.ExitTime.ToUniversalTime() - $start).TotalSeconds) s"
        "system: $($os.Caption) $($os.Version), $([math]::Round($os.TotalVisibleMemorySize / 1MB)) GB"
        "processor: $((Get-CimInstance Win32_Processor).Name)"
        Get-CimInstance Win32_VideoController | ForEach-Object { "graphics: $($_.Name) $($_.DriverVersion), $($_.CurrentHorizontalResolution)x$($_.CurrentVerticalResolution) at $($_.CurrentRefreshRate) Hz" }
        "commit: $(git -C $PSScriptRoot rev-parse HEAD)"
    ) | Set-Content "$dir\run.txt"
} finally {
    if ((Test-Path $kept) -and (-not $process -or $process.HasExited)) { Move-Item $kept $cfg -Force }
}

$now = @(Get-Content "$dir\missions.txt" | Where-Object { $_ -like 'end *' } | ForEach-Object { ($_ -split ' ')[1] })
$missing = @($play | Where-Object { $campaign -and $_ -notin $now })
if ($freeplay -and 'FP' -notin $now) { $missing += 'FP (freeplay)' }
''
"Recorded: $(if ($now) { $now -join ' ' } else { 'nothing' })"
"Results:  $dir"
$pictures = @(Get-ChildItem $shots | Get-FileHash)
"Pictures: $($pictures.Count), $(@($pictures.Hash | Select-Object -Unique).Count) of them different"
if ($missing) { "Missing:  $($missing -join ' '). Run the same command again to play these." } else { 'That is all of them.' }
