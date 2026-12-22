#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Finding the player's game, telling which edition it is, its profiles, and the per-user settings
// that remember the choice. Nothing here writes inside an installation or Steam's folders.
namespace install {
// A key with a value or a block of keys, in the text format of Steam's libraryfolders.vdf and
// appmanifest_*.acf. The result of read_key_values is a block with no key.
struct KeyValues {
    std::string key;
    std::string value;
    std::vector<KeyValues> children;

    // The first child whose key matches, ignoring ASCII case as Steam does, or null.
    const KeyValues* child(std::string_view name) const;
};

// Reads quoted or bare keys and values, blocks in braces and // comments, after an optional UTF-8
// byte-order mark. Throws content::Error for anything else, for input over 4 MiB, strings over
// 64 KiB and blocks nested deeper than 16.
KeyValues read_key_values(std::span<const std::byte> data);

// Em4.exe as an edition ships it.
struct Edition {
    std::uintmax_t size;
    std::string_view sha256;
    std::string_view name;
};

// The executables the local installation study records. Others are unsupported until someone
// records them.
inline constexpr Edition editions[]{
    // Steam's: depots 757211, 757212 and 757214 at manifests 1900766426383779672, 863805378663140930
    // and 4864045482597000955, the public branch's build 2745187, as tools/fetch_game.py fetched them.
    {7'080'080, "dc33176d003e6d88106504eb28c82ec2f3928295399ae8f55b6eee9d81b9a879", "Steam Deluxe, build 2745187"},
    // The reference installation's Em4.exe, which is not in those depots; Steam's sits beside it as
    // Em4_backup.exe. Its Data is Steam's build 2745187, the manifest beside it says, and the
    // engine reads only that.
    {6'930'432, "58be708110c4ff07f59833a040726e4a9f6cb2b804f8e14040b06cde1893b536", "Steam Deluxe, build 2745187, with a modified Em4.exe"},
};

// A set of content roots to play: the base game, or a mod over it.
struct Profile {
    std::string name;  // "base", or the mod's folder name: what --profile takes.
    std::string title;  // The name the mod's e4mod.info gives, if any.
    std::vector<std::filesystem::path> roots;  // The mod's folder, then Data; Data alone for base.
    std::string problem;  // Why there is no title. The profile can still be played.
};

struct Installation {
    std::filesystem::path folder;  // Absolute, the folder that holds Data.
    std::string edition;  // From editions, or empty.
    std::string executable;  // What Em4.exe is: its size and SHA-256, or why it was not read.
    std::string steam;  // What Steam's manifest records for this folder, if it is in a Steam library.
    std::vector<std::string> languages;  // The folders in Data/Lang.
    std::vector<Profile> profiles;  // base, then each mod by name. None without Data.
    std::vector<std::string> problems;  // Why it is unsupported; empty if it is supported.
    std::vector<std::string> notes;  // Mod folders left out, and why.
};

// Reads what folder holds: Em4.exe's hash against known, the language folders, the files the
// engine reads by a fixed name, and the mods. Missing files are named by their logical name.
Installation inspect(const std::filesystem::path& folder, std::span<const Edition> known = editions);

// The installation's folder, edition, language and profiles, a line each, for people to read.
std::string describe(const Installation& installation);

// Steam's folders on this machine, as Steam records them in the registry. None on macOS, where
// Steam does not install this game.
std::vector<std::filesystem::path> steam_folders();

// The folders Steam records for app 757210 under one Steam folder: the libraries in its
// steamapps/libraryfolders.vdf, itself among them, each with a steamapps/appmanifest_757210.acf
// naming a folder under steamapps/common. Files that cannot be read add to problems.
std::vector<std::filesystem::path> steam_installations(const std::filesystem::path& steam, std::vector<std::string>& problems);

struct Discovery {
    std::vector<std::filesystem::path> folders;
    std::vector<std::string> problems;
};

// The installations found without asking: Steam's on this machine, then the game folder in the
// current directory, where tools/fetch_game.py puts one when run from a checkout.
Discovery discover();

// The per-user files: settings, logs, caches and saves, under the folder the platform gives.
struct UserFolders {
    std::filesystem::path settings, logs, cache, saves;
};
UserFolders user_folders(const std::filesystem::path& user);

// What the settings file remembers: the installation last chosen. Never the profile: a mod is
// played only when asked for, so that a shortcut without one always starts the base game.
struct Settings {
    std::filesystem::path game;
};

// Reads a settings file, or returns empty settings if there is none. Throws content::Error naming
// the file if it cannot be read or holds anything but the lines write_settings writes, blank
// lines and # comments.
Settings read_settings(const std::filesystem::path& file);

// Writes the settings to a new file beside file, then puts it in file's place. Throws
// content::Error naming the file if it cannot.
void write_settings(const std::filesystem::path& file, const Settings& settings);

struct Selected {
    Installation installation;
    Profile profile;
    std::vector<std::string> notes;  // Settings that could not be read or written, and why.
};

// Chooses the installation and profile to play. The installation is game if given, otherwise the
// one the settings remember, otherwise the one supported installation among discovered. The
// profile is profile if given, otherwise base; names match ignoring ASCII case. A game given is
// remembered in the settings under user. Settings that cannot be read are not overwritten. Throws
// content::Error if there is no supported installation to choose or the profile is not in it.
Selected select(const std::filesystem::path& game, std::string_view profile, const std::filesystem::path& user, const Discovery& discovered,
                std::span<const Edition> known = editions);
}
