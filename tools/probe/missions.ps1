# The third probe run's missions in the order they are played; install3.ps1, run.ps1 and prb.ps1
# read it. P is played three times and tells its plays apart by the budget. B fails on purpose
# and so is last. For is how many seconds OpenEM4 runs each to predict it.
$probeMissions = @(
    @{ Key = 'P1'; Letter = 'P'; Script = 'probe3p'; Map = 'm01'; Budget = 7500; For = 25 }
    @{ Key = 'A'; Letter = 'A'; Script = 'probe2a'; Map = 'm01'; Budget = 7500; For = 140 }
    @{ Key = 'P2'; Letter = 'P'; Script = 'probe3p'; Map = 'm01'; Budget = 7501; For = 25 }
    @{ Key = 'C'; Letter = 'C'; Script = 'probe3c'; Map = 'm01'; Budget = 7500; For = 165 }
    @{ Key = 'D'; Letter = 'D'; Script = 'probe3d'; Map = 'm01'; Budget = 7500; For = 185 }
    @{ Key = 'P3'; Letter = 'P'; Script = 'probe3p'; Map = 'm01'; Budget = 7502; For = 25 }
    @{ Key = 'E'; Letter = 'E'; Script = 'probe3e'; Map = 'm01'; Budget = 7500; For = 145 }
    @{ Key = 'F'; Letter = 'F'; Script = 'probe3f'; Map = 'm01'; Budget = 7500; For = 80 }
    @{ Key = 'G'; Letter = 'G'; Script = 'probe3g'; Map = 'm01'; Budget = 7500; For = 105 }
    @{ Key = 'S'; Letter = 'S'; Script = 'probe3s'; Map = 'm01'; Budget = 7500; For = 135 }
    @{ Key = 'T'; Letter = 'T'; Script = 'probe3t'; Map = 'm05'; Budget = 40000; For = 50 }
    @{ Key = 'U'; Letter = 'U'; Script = 'probe3u'; Map = 'm10'; Budget = 31000; For = 55 }
    @{ Key = 'H'; Letter = 'H'; Script = 'probe3h'; Map = 'm01'; Budget = 7500; For = 420 }
    @{ Key = 'B'; Letter = 'B'; Script = 'probe2b'; Map = 'm07'; Budget = 21000; For = 15 }
)

# The Steam installation of the game, or null.
function Find-Game {
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if (-not $steam) { return $null }
    $libraries = @($steam)
    $list = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path $list) {
        $libraries += [regex]::Matches((Get-Content -Raw $list), '"path"\s+"([^"]+)"') | ForEach-Object { $_.Groups[1].Value -replace '\\\\', '\' }
    }
    $libraries | ForEach-Object { Join-Path $_ 'steamapps\common\EMERGENCY 4 Deluxe' } |
        Where-Object { Test-Path (Join-Path $_ 'Em4.exe') } | Select-Object -First 1
}
