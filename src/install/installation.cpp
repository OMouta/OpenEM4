#include "install/installation.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "content/xml.hpp"
#include "install/sha256.hpp"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace install {
namespace {
namespace fs = std::filesystem;
using content::Error;

constexpr std::string_view steam_app = "757210";

// A path as UTF-8 with forward slashes, for messages and the settings file.
std::string text(const fs::path& path) {
    const std::u8string name = path.generic_u8string();
    return {name.begin(), name.end()};
}

fs::path utf8_path(std::string_view text) {
    if (!content::valid_utf8(text)) throw Error("a path is not UTF-8");
    return fs::path(std::u8string(text.begin(), text.end()));
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same_letters(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

std::string join(const std::vector<std::string>& parts, std::string_view between) {
    std::string joined;
    for (const std::string& part : parts) joined += (joined.empty() ? "" : std::string(between)) + part;
    return joined;
}

// Absolute and normal, without a trailing separator, so that its last part is the folder's name.
fs::path absolute_folder(const fs::path& folder) {
    std::error_code error;
    fs::path absolute = fs::absolute(folder, error);
    if (error) absolute = folder;
    absolute = absolute.lexically_normal();
    if (!absolute.has_filename() && absolute != absolute.root_path()) absolute = absolute.parent_path();
    return absolute;
}

// The folder with every link followed and, on Windows, its letters' case on disk, for telling
// two spellings of one folder apart from two folders.
fs::path identity(const fs::path& folder) {
    std::error_code error;
    fs::path real = fs::canonical(folder, error);
    return error ? absolute_folder(folder) : real;
}

void add_unique(std::vector<fs::path>& folders, const fs::path& folder) {
    const fs::path id = identity(folder);
    if (std::ranges::none_of(folders, [&](const fs::path& known) { return identity(known) == id; })) folders.push_back(absolute_folder(folder));
}

std::vector<std::byte> read_small(const fs::path& file, std::uintmax_t limit) {
    std::error_code error;
    const std::uintmax_t size = fs::file_size(file, error);
    if (!error && size > limit) throw Error("larger than " + std::to_string(limit) + " bytes");
    return content::read_file(file);
}

bool is_folder(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(path, error);
}

bool is_file(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}

class KeyValuesReader {
public:
    explicit KeyValuesReader(std::string_view text) : text(text) {}

    // Keys and values up to the brace that closes the block, or the end at depth 0.
    void block(KeyValues& parent, int depth) {
        for (;;) {
            Token token = next();
            if (token == Token::end) {
                if (depth == 0) return;
                fail("a block is not closed");
            }
            if (token == Token::close) {
                if (depth > 0) return;
                fail("'}' closes no block");
            }
            if (token == Token::open) fail("a block has no key");
            KeyValues& node = parent.children.emplace_back();
            node.key = std::move(word);
            token = next();
            if (token == Token::string) {
                node.value = std::move(word);
            } else if (token == Token::open) {
                if (depth + 1 > 16) fail("blocks nest deeper than 16");
                block(node, depth + 1);
            } else {
                fail("a key has no value");
            }
        }
    }

private:
    enum class Token { end, open, close, string };
    static constexpr std::size_t max_string = 64 * 1024;

    std::string_view text;
    std::size_t at = 0;
    std::string word;

    [[noreturn]] void fail(const std::string& message) const {
        throw Error("line " + std::to_string(std::ranges::count(text.substr(0, at), '\n') + 1) + ": " + message);
    }

    static bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

    Token next() {
        for (;;) {
            while (at < text.size() && space(text[at])) ++at;
            if (text.substr(at, 2) != "//") break;
            at = std::min(text.find('\n', at), text.size());
        }
        if (at == text.size()) return Token::end;
        if (text[at] == '{' || text[at] == '}') return text[at++] == '{' ? Token::open : Token::close;
        word.clear();
        if (text[at] == '"') {
            for (++at;;) {
                if (at == text.size()) fail("a string is not closed");
                char c = text[at++];
                if (c == '"') break;
                // Steam escapes backslashes in paths. \n and \t are the other escapes Valve's
                // readers know; any other character stands for itself.
                if (c == '\\' && at < text.size()) {
                    c = text[at++];
                    c = c == 'n' ? '\n' : c == 't' ? '\t' : c;
                }
                word += c;
                if (word.size() > max_string) fail("a string is longer than " + std::to_string(max_string) + " bytes");
            }
            return Token::string;
        }
        const std::size_t start = at;
        while (at < text.size() && !space(text[at]) && text[at] != '{' && text[at] != '}' && text[at] != '"') ++at;
        if (at - start > max_string) fail("a string is longer than " + std::to_string(max_string) + " bytes");
        word = text.substr(start, at - start);
        return Token::string;
    }
};

// What Steam's manifest records for a folder under a library's steamapps/common, or nothing if the
// folder is not in a Steam library or the manifest names another folder.
std::string steam_record(const fs::path& folder) {
    const fs::path steamapps = folder.parent_path().parent_path();
    if (!same_letters(text(folder.parent_path().filename()), "common") || !same_letters(text(steamapps.filename()), "steamapps")) return {};
    const fs::path manifest = steamapps / ("appmanifest_" + std::string(steam_app) + ".acf");
    if (!is_file(manifest)) return {};
    try {
        const KeyValues file = read_key_values(read_small(manifest, 4 << 20));
        const KeyValues* app = file.child("AppState");
        const KeyValues* folder_name = app ? app->child("installdir") : nullptr;
        if (!folder_name || !same_letters(folder_name->value, text(folder.filename()))) return {};
        const KeyValues* build = app->child("buildid");
        const KeyValues* config = app->child("UserConfig");
        const KeyValues* language = config ? config->child("language") : nullptr;
        return "Steam app " + std::string(steam_app) + ", build " + (build ? build->value : "not recorded") + ", language " + (language ? language->value : "not recorded");
    } catch (const Error& error) {
        return "Steam's manifest cannot be read: " + std::string(error.what());
    }
}

// The title an e4mod.info gives its mod: <e4mod><mod name="..."/></e4mod>, as every installed mod's
// is. Throws Error.
std::string mod_title(const fs::path& info) {
    const content::XmlElement root = content::read_xml(read_small(info, 64 * 1024));
    if (root.name != "e4mod") throw Error("the root element is not e4mod");
    for (const content::XmlElement& child : root.children) {
        if (const std::string* name = child.name == "mod" ? child.attribute("name") : nullptr) return *name;
    }
    throw Error("no mod element with a name");
}

// The files the engine reads by a fixed name whatever map or mod it loads, from Data under any mod.
// Without them a load fails later with less to go on.
constexpr std::string_view required[]{"base:Specs/campaign.xml",   "base:Specs/freeplaybase.xml", "base:Specs/fp_params_endless.xml",   "base:Specs/materials.xml",
                                      "base:Specs/terrain.xml",    "base:Specs/vehicles.xml",     "base:Models/Persons/adult_anim.vmo"};
// The commands are every script in this folder.
constexpr std::string_view commands = "base:Scripts/Game/Command/";

// Only Steam Deluxe's English has been inspected (the reference inventory). The publisher lists
// German and Spanish, and tools/fetch_game.py can fetch French and Italian too; what their Data/Lang
// holds has not been seen.
constexpr std::string_view languages[]{"en"};
}

const KeyValues* KeyValues::child(std::string_view name) const {
    const auto found = std::ranges::find_if(children, [&](const KeyValues& child) { return same_letters(child.key, name); });
    return found == children.end() ? nullptr : &*found;
}

KeyValues read_key_values(std::span<const std::byte> data) {
    if (data.size() > 4 << 20) throw Error("larger than " + std::to_string(4 << 20) + " bytes");
    std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    KeyValues root;
    KeyValuesReader(text).block(root, 0);
    return root;
}

Installation inspect(const fs::path& folder, std::span<const Edition> known) {
    Installation found;
    found.folder = absolute_folder(folder);
    if (!is_folder(found.folder)) {
        found.problems.push_back("there is no folder here");
        return found;
    }

    const fs::path executable = found.folder / "Em4.exe";
    std::error_code error;
    const std::uintmax_t size = fs::file_size(executable, error);
    if (!is_file(executable)) {
        found.executable = "no Em4.exe";
        found.problems.push_back("there is no Em4.exe to tell the edition by");
    } else if (error || size > 64 << 20) {
        found.executable = error ? "Em4.exe cannot be sized: " + error.message() : "Em4.exe, " + std::to_string(size) + " bytes";
        found.problems.push_back(found.executable + ", is not a recorded edition");
    } else {
        try {
            const std::string hash = sha256(content::read_file(executable));
            found.executable = "Em4.exe, " + std::to_string(size) + " bytes, SHA-256 " + hash;
            const auto edition = std::ranges::find_if(known, [&](const Edition& edition) { return edition.size == size && edition.sha256 == hash; });
            if (edition != known.end()) found.edition = edition->name;
            else found.problems.push_back(found.executable + ", is not a recorded edition");
        } catch (const Error& read) {
            found.executable = "Em4.exe cannot be read: " + std::string(read.what());
            found.problems.push_back(found.executable);
        }
    }
    found.steam = steam_record(found.folder);

    const fs::path data = found.folder / "Data";
    if (!is_folder(data)) {
        found.problems.push_back(is_folder(found.folder / "Specs") ? "there is no Data folder; this looks like Data itself, so choose the folder that holds it"
                                                                   : "there is no Data folder");
        return found;
    }

    for (fs::directory_iterator entry(data / "Lang", error), end; !error && entry != end; entry.increment(error)) {
        std::error_code kind;
        if (!entry->is_directory(kind)) continue;
        try {
            found.languages.push_back(text(entry->path().filename()));
        } catch (const std::system_error&) {
            found.notes.push_back("Data/Lang holds a folder whose name is not Unicode");
        }
    }
    std::ranges::sort(found.languages);
    if (found.languages.empty()) {
        found.problems.push_back("Data/Lang holds no language folder");
    } else if (!std::ranges::equal(found.languages, languages)) {
        found.problems.push_back("Data/Lang holds " + join(found.languages, ", ") + "; only en, Steam Deluxe's English, has been inspected");
    }

    const fs::path roots[]{data};
    for (const std::string_view name : required) {
        try {
            if (content::trace_logical(roots, name).selected.empty()) found.problems.push_back("missing " + std::string(name));
        } catch (const Error& lookup) {
            found.problems.push_back(lookup.what());
        }
    }
    if (!is_folder(content::resolve_logical(data, commands))) found.problems.push_back("missing " + std::string(commands));

    found.profiles.push_back({"base", {}, {data}, {}});
    std::vector<Profile> mods;
    const fs::path mod_folder = found.folder / "Mods";
    constexpr std::size_t max_mods = 1024;
    for (fs::directory_iterator entry(mod_folder, error), end; is_folder(mod_folder) && !error && entry != end; entry.increment(error)) {
        std::error_code kind;
        if (!entry->is_directory(kind)) continue;
        if (mods.size() == max_mods) {
            found.notes.push_back("Mods holds more than " + std::to_string(max_mods) + " folders; the rest are left out");
            break;
        }
        Profile mod;
        try {
            mod.name = text(entry->path().filename());
        } catch (const std::system_error&) {
            found.notes.push_back("Mods holds a folder whose name is not Unicode; it is left out");
            continue;
        }
        // Chosen here: base names the base game's profile, so a mod of that name cannot be chosen.
        if (same_letters(mod.name, "base")) {
            found.notes.push_back("Mods/" + mod.name + " is left out: base names the base game");
            continue;
        }
        mod.roots = {entry->path(), data};
        // Every installed mod has an e4mod.info. Whether the original lists a folder without one is
        // not known, so such a folder is still a profile.
        const fs::path info = entry->path() / "e4mod.info";
        if (!is_file(info)) {
            mod.problem = "no e4mod.info";
        } else {
            try {
                mod.title = mod_title(info);
            } catch (const Error& read) {
                mod.problem = "e4mod.info: " + std::string(read.what());
            }
        }
        mods.push_back(std::move(mod));
    }
    if (error && is_folder(mod_folder)) found.notes.push_back("Mods cannot be listed: " + error.message());
    std::ranges::sort(mods, {}, &Profile::name);
    std::ranges::move(mods, std::back_inserter(found.profiles));
    return found;
}

std::string describe(const Installation& installation) {
    std::string lines = text(installation.folder) + "\n";
    if (!installation.edition.empty()) lines += "  edition " + installation.edition + " (" + installation.executable + ")\n";
    else lines += "  edition unknown (" + installation.executable + ")\n";
    if (!installation.steam.empty()) lines += "  " + installation.steam + "\n";
    if (!installation.languages.empty()) lines += "  language " + join(installation.languages, ", ") + "\n";
    for (const Profile& profile : installation.profiles) {
        std::vector<std::string> roots;
        for (const fs::path& root : profile.roots) roots.push_back(text(root.lexically_relative(installation.folder)));
        lines += "  profile " + profile.name + (profile.title.empty() ? "" : ", \"" + profile.title + "\"") + ": " + join(roots, " then ");
        lines += (profile.problem.empty() ? "" : " (" + profile.problem + ")") + "\n";
    }
    for (const std::string& note : installation.notes) lines += "  note: " + note + "\n";
    for (const std::string& problem : installation.problems) lines += "  unsupported: " + problem + "\n";
    return lines;
}

std::vector<fs::path> steam_folders() {
    std::vector<fs::path> folders;
#ifdef _WIN32
    // Where the Steam client records itself: the user's key, then the machine's for 32-bit programs.
    const auto read = [&](HKEY root, const wchar_t* key, const wchar_t* name) {
        wchar_t value[2048];
        DWORD size = sizeof value;
        if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS && value[0] != 0) folders.emplace_back(value);
    };
    read(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    read(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
#endif
    return folders;
}

std::vector<fs::path> steam_installations(const fs::path& steam, std::vector<std::string>& problems) {
    std::vector<fs::path> libraries;
    if (!is_folder(steam)) return {};
    add_unique(libraries, steam);
    const fs::path list = steam / "steamapps" / "libraryfolders.vdf";
    if (is_file(list)) {
        try {
            const KeyValues file = read_key_values(read_small(list, 4 << 20));
            const KeyValues* folders = file.child("libraryfolders");
            if (!folders) throw Error("no libraryfolders block");
            // Each library is a numbered block with a path, or in older files a numbered path.
            for (const KeyValues& library : folders->children) {
                if (library.key.empty() || !std::ranges::all_of(library.key, [](char c) { return c >= '0' && c <= '9'; })) continue;
                const KeyValues* path = library.child("path");
                const std::string& folder = library.children.empty() ? library.value : path ? path->value : library.value;
                if (!folder.empty()) add_unique(libraries, utf8_path(folder));
            }
        } catch (const Error& error) {
            problems.push_back(text(list) + ": " + error.what());
        }
    }

    std::vector<fs::path> found;
    for (const fs::path& library : libraries) {
        const fs::path manifest = library / "steamapps" / ("appmanifest_" + std::string(steam_app) + ".acf");
        if (!is_file(manifest)) continue;
        try {
            const KeyValues file = read_key_values(read_small(manifest, 4 << 20));
            const KeyValues* app = file.child("AppState");
            const KeyValues* folder = app ? app->child("installdir") : nullptr;
            if (!folder || folder->value.empty()) throw Error("no AppState installdir");
            const std::string& name = folder->value;
            if (name == "." || name == ".." || name.find_first_of(std::string_view("/\\:\0", 4)) != std::string::npos) throw Error("installdir is not a folder name");
            const fs::path installed = library / "steamapps" / "common" / utf8_path(name);
            if (is_folder(installed)) add_unique(found, installed);
            else problems.push_back(text(manifest) + " names " + text(installed) + ", which is not there");
        } catch (const Error& error) {
            problems.push_back(text(manifest) + ": " + error.what());
        }
    }
    return found;
}

Discovery discover() {
    Discovery discovered;
    std::vector<fs::path> steams;
    for (const fs::path& steam : steam_folders()) add_unique(steams, steam);
    for (const fs::path& steam : steams) {
        for (const fs::path& folder : steam_installations(steam, discovered.problems)) add_unique(discovered.folders, folder);
    }
    std::error_code error;
    const fs::path game = fs::current_path(error) / "game";
    if (!error && is_folder(game)) add_unique(discovered.folders, game);
    return discovered;
}

UserFolders user_folders(const fs::path& user) { return {user / "settings.txt", user / "logs", user / "cache", user / "saves"}; }

Settings read_settings(const fs::path& file) {
    std::error_code error;
    if (!fs::exists(file, error) && !error) return {};
    try {
        const std::vector<std::byte> data = read_small(file, 64 * 1024);
        const std::string_view all(reinterpret_cast<const char*>(data.data()), data.size());
        Settings settings;
        bool has_game = false, has_profile = false;
        std::size_t number = 0;
        for (std::size_t start = 0; start < all.size();) {
            const std::size_t end = std::min(all.find('\n', start), all.size());
            std::string_view line = all.substr(start, end - start);
            start = end + 1;
            ++number;
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (line.empty() || line.starts_with('#')) continue;
            const std::string where = "line " + std::to_string(number);
            if (!content::valid_utf8(line) || line.find('\0') != std::string_view::npos) throw Error(where + " is not UTF-8 text");
            const std::size_t equals = line.find('=');
            if (equals == std::string_view::npos) throw Error(where + " is not a setting");
            const std::string_view key = line.substr(0, equals), value = line.substr(equals + 1);
            if (key == "game" && !has_game) {
                settings.game = utf8_path(value);
                if (!settings.game.is_absolute()) throw Error(where + ": the game folder is not an absolute path");
                has_game = true;
            } else if (key == "profile" && !has_profile) {
                settings.profile = value;
                has_profile = true;
            } else {
                throw Error(where + (key == "game" || key == "profile" ? " repeats a setting" : " is not a setting"));
            }
        }
        return settings;
    } catch (const Error& read) {
        throw Error("The settings file " + text(file) + " cannot be used: " + read.what());
    }
}

void write_settings(const fs::path& file, const Settings& settings) {
    const std::string game = text(settings.game);
    if (game.find_first_of("\r\n") != std::string::npos || settings.profile.find_first_of("\r\n") != std::string::npos) {
        throw Error("The settings file cannot hold a name with a line break");
    }
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    if (error) throw Error("Cannot create " + text(file.parent_path()) + ": " + error.message());
    fs::path temporary = file;
    temporary += ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << "game=" << game << "\nprofile=" << settings.profile << "\n";
        out.close();
        if (!out) {
            fs::remove(temporary, error);
            throw Error("Cannot write " + text(temporary));
        }
    }
    fs::rename(temporary, file, error);
    if (error) {
        const std::string reason = error.message();
        fs::remove(temporary, error);
        throw Error("Cannot replace " + text(file) + ": " + reason);
    }
}

Selected select(const fs::path& game, std::string_view profile, const fs::path& user, const Discovery& discovered, std::span<const Edition> known) {
    Selected selected;
    const fs::path settings_file = user_folders(user).settings;
    Settings settings;
    bool readable = true;
    try {
        settings = read_settings(settings_file);
    } catch (const Error& error) {
        readable = false;
        selected.notes.push_back(std::string(error.what()) + "; it is left as it is");
    }

    if (!game.empty() || !settings.game.empty()) {
        selected.installation = inspect(game.empty() ? settings.game : game, known);
        if (!selected.installation.problems.empty()) {
            throw Error(text(selected.installation.folder) + (game.empty() ? ", the installation the settings remember," : "") + " is not supported: " +
                        join(selected.installation.problems, "; "));
        }
    } else {
        std::vector<Installation> supported;
        std::vector<std::string> listed;
        for (const fs::path& folder : discovered.folders) {
            Installation installation = inspect(folder, known);
            listed.push_back(text(installation.folder) + (installation.problems.empty() ? "" : " (unsupported: " + join(installation.problems, "; ") + ")"));
            if (installation.problems.empty()) supported.push_back(std::move(installation));
        }
        if (supported.size() != 1) {
            std::string message = supported.empty() ? "No supported installation of the game was found" : "Several supported installations were found";
            if (!listed.empty()) message += ": " + join(listed, ", ");
            for (const std::string& problem : discovered.problems) message += "; " + problem;
            throw Error(message + ". Choose the folder that holds the game's Data folder.");
        }
        selected.installation = std::move(supported.front());
    }

    const bool remembered = profile.empty() && !settings.profile.empty() && !settings.game.empty() && identity(settings.game) == identity(selected.installation.folder);
    const std::string wanted = !profile.empty() ? std::string(profile) : remembered ? settings.profile : "base";
    const auto& profiles = selected.installation.profiles;
    const auto found = std::ranges::find_if(profiles, [&](const Profile& candidate) { return same_letters(candidate.name, wanted); });
    if (found == profiles.end()) {
        std::vector<std::string> names;
        for (const Profile& candidate : profiles) names.push_back(candidate.name);
        throw Error("No profile " + wanted + (remembered ? ", the one the settings remember," : "") + " in " + text(selected.installation.folder) +
                    "; its profiles are " + join(names, ", "));
    }
    selected.profile = *found;

    if (!game.empty() || !profile.empty()) {
        const Settings chosen{selected.installation.folder, selected.profile.name};
        if (!readable) {
            selected.notes.push_back("The choice is not remembered");
        } else if (chosen.game != settings.game || chosen.profile != settings.profile) {
            try {
                write_settings(settings_file, chosen);
            } catch (const Error& error) {
                selected.notes.push_back(std::string(error.what()) + "; the choice is not remembered");
            }
        }
    }
    return selected;
}
}
