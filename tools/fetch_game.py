#!/usr/bin/env python3
"""Download EMERGENCY 4 Deluxe from Steam and assemble it in game/.

    python3 tools/fetch_game.py [--language english] [--user ACCOUNT]

Needs Python 3.9 or later and a Steam account that owns the game (app 757210).
Runs on macOS, Windows and Linux; the Windows depots are fetched on all three.

SteamCMD does the download. One on PATH is used, otherwise it is fetched into
build/steamcmd. It keeps its own login, separate from the Steam client's: the
first run asks for the account's password and Steam Guard confirmation, later
runs do not. The account name defaults to the one the Steam client used last.

Both game/ and build/ are ignored by git. To fetch again, or to change language,
delete game/ first.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

APP = 757210

# Public branch, build 2745187. Depot: (manifest, bytes on disk).
SHARED = {
    757211: (1900766426383779672, 1527037650),
    757212: (863805378663140930, 5513008),
}
LANGUAGES = {
    "german": {757213: (7125550834731357988, 672617197)},
    "english": {757214: (4864045482597000955, 589139344)},
    "spanish": {757215: (7391965328488238700, 459981834)},
    "french": {757216: (3964560442928979943, 450082388)},
    "italian": {757217: (4480739763437721413, 520384893)},
}

INSTALLERS = {
    "darwin": ("steamcmd_osx.tar.gz", "steamcmd.sh"),
    "win32": ("steamcmd.zip", "steamcmd.exe"),
    "linux": ("steamcmd_linux.tar.gz", "steamcmd.sh"),
}

ROOT = Path(__file__).resolve().parent.parent
GAME = ROOT / "game"
STAMP = GAME / "openem4-depots.json"


def steam_homes():
    """Directories where a Steam client or SteamCMD may keep its data."""
    home = Path.home()
    if sys.platform == "darwin":
        return [home / "Library/Application Support/Steam"]
    if sys.platform == "win32":
        homes = []
        try:
            import winreg

            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
                homes.append(Path(winreg.QueryValueEx(key, "SteamPath")[0]))
        except OSError:
            pass
        programs = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
        return homes + [Path(programs) / "Steam"]
    return [home / ".local/share/Steam", home / ".steam/steam", home / "Steam"]


def last_account():
    """The account name the Steam client logged in most recently, if any."""
    for steam in steam_homes():
        try:
            text = (steam / "config/loginusers.vdf").read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        accounts = []
        for block in re.findall(r"\{([^{}]*)\}", text):
            fields = {key.lower(): value for key, value in re.findall(r'"([^"]+)"\s+"([^"]*)"', block)}
            if "accountname" in fields:
                accounts.append((int(fields.get("timestamp") or 0), fields["accountname"]))
        if accounts:
            return max(accounts)[1]
    return None


def find_steamcmd():
    """Path of a SteamCMD launcher, downloading Valve's into build/steamcmd if there is none."""
    found = shutil.which("steamcmd")
    if found:
        return Path(found).resolve()
    if sys.platform not in INSTALLERS:
        sys.exit(f"SteamCMD has no build for {sys.platform}")
    archive, launcher = INSTALLERS[sys.platform]
    directory = ROOT / "build/steamcmd"
    if not (directory / launcher).exists():
        print(f"Downloading SteamCMD into {directory}", flush=True)
        directory.mkdir(parents=True, exist_ok=True)
        urllib.request.urlretrieve(f"https://steamcdn-a.akamaihd.net/client/installer/{archive}", directory / archive)
        shutil.unpack_archive(directory / archive, directory)
        (directory / archive).unlink()
    return directory / launcher


def depot_directory(steamcmd, depot):
    """Where SteamCMD's download_depot left a depot, or None."""
    for base in [steamcmd.parent] + steam_homes():
        directory = base / f"steamapps/content/app_{APP}/depot_{depot}"
        if directory.is_dir():
            return directory
    return None


def files_under(directory):
    return sorted(path for path in directory.rglob("*") if path.is_file())


def move(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        os.replace(source, target)
    except OSError:  # another volume
        shutil.copy2(source, target)
        source.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--language", choices=sorted(LANGUAGES), default="english")
    parser.add_argument("--user", help="Steam account name; defaults to the Steam client's last login")
    options = parser.parse_args()

    depots = {**SHARED, **LANGUAGES[options.language]}
    wanted = {"app": APP, "depots": {str(depot): str(manifest) for depot, (manifest, _) in depots.items()}}
    if STAMP.exists():
        if json.loads(STAMP.read_text()) == wanted:
            print(f"{GAME} already holds these depots. Delete it to fetch again.")
            return
        sys.exit(f"{GAME} holds other depots. Delete it first.")

    user = options.user or last_account() or input("Steam account name: ").strip()
    steamcmd = find_steamcmd()
    command = [str(steamcmd), "+@sSteamCmdForcePlatformType", "windows", "+login", user]
    for depot, (manifest, _) in depots.items():
        command += ["+download_depot", str(APP), str(depot), str(manifest)]
    print(f"Logging in to Steam as {user} for {len(depots)} depots of app {APP}", flush=True)
    status = subprocess.run(command + ["+quit"]).returncode

    # SteamCMD's exit status is not dependable on every platform, so the bytes decide.
    sources = {}
    for depot, (_, size) in depots.items():
        directory = depot_directory(steamcmd, depot)
        found = sum(path.stat().st_size for path in files_under(directory)) if directory else 0
        if found != size:
            where = directory or "no directory"
            sys.exit(f"Depot {depot} is incomplete: {found} of {size} bytes in {where}. SteamCMD exited with {status}.")
        sources[depot] = directory

    count = 0
    for depot, directory in sources.items():
        for source in files_under(directory):
            move(source, GAME / source.relative_to(directory))
            count += 1
        shutil.rmtree(directory)
    STAMP.write_text(json.dumps(wanted, indent=2) + "\n")
    print(f"Assembled {count} files in {GAME}")
    print(f"Game data: {GAME / 'Data'}")


if __name__ == "__main__":
    main()
