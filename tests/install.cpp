#include "content/error.hpp"
#include "install/installation.hpp"
#include "install/sha256.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#endif

namespace {
namespace fs = std::filesystem;
using Catch::Matchers::ContainsSubstring;

std::span<const std::byte> bytes(std::string_view text) { return std::as_bytes(std::span(text)); }

// A folder of its own for each test, removed afterwards.
struct Scratch {
    fs::path path = fs::temp_directory_path() / ("openem4-install-test-" + std::to_string(std::random_device{}()));

    Scratch() { fs::create_directories(path); }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    fs::path write(const fs::path& relative, std::string_view data) const {
        const fs::path file = path / relative;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
        return file;
    }
};

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// ASCII text as UTF-16LE with a byte-order mark, as the installed e4mod.info files are.
std::string utf16(std::string_view text) {
    std::string wide = "\xFF\xFE";
    for (const char c : text) wide += std::string{c, '\0'};
    return wide;
}

constexpr std::string_view executable = "an authored executable";

// The edition the authored executable is.
std::vector<install::Edition> authored_editions() {
    static const std::string hash = install::sha256(bytes(executable));
    return {{executable.size(), hash, "Authored edition"}};
}

// An installation as the engine needs it: Em4.exe, English, the files read by a fixed name and the
// command folder, with mod A, titled in a UTF-16 e4mod.info, and mod B without one.
fs::path author_installation(const Scratch& scratch, const fs::path& relative) {
    scratch.write(relative / "Em4.exe", executable);
    fs::create_directories(scratch.path / relative / "Data/Lang/en");
    for (const char* name : {"Specs/campaign.xml", "Specs/freeplaybase.xml", "Specs/fp_params_endless.xml", "Specs/materials.xml", "Specs/terrain.xml",
                             "Specs/vehicles.xml", "Models/Persons/adult_anim.vmo", "Scripts/Game/Command/move.script"}) {
        scratch.write(relative / "Data" / name, "authored");
    }
    scratch.write(relative / "Mods/A/e4mod.info", utf16("<e4mod>\r\n    <mod name=\"Alpha Mod\" author=\"OpenEM4\" />\r\n</e4mod>\r\n"));
    fs::create_directories(scratch.path / relative / "Mods/B/Maps");
    return scratch.path / relative;
}

bool contains(const std::vector<std::string>& lines, std::string_view part) {
    return std::ranges::any_of(lines, [&](const std::string& line) { return line.find(part) != std::string::npos; });
}

// Takes away everyone's right to change folder, or gives it back. Windows ignores the read-only
// attribute on folders, so there the folder gets an access list allowing only reading.
void set_read_only(const fs::path& folder, bool read_only) {
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    REQUIRE(ConvertStringSecurityDescriptorToSecurityDescriptorW(read_only ? L"D:P(A;OICI;FRFX;;;WD)" : L"D:P(A;OICI;FA;;;WD)", SDDL_REVISION_1, &descriptor,
                                                                 nullptr));
    const BOOL set = SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, descriptor);
    LocalFree(descriptor);
    REQUIRE(set);
#else
    using enum fs::perms;
    fs::permissions(folder, read_only ? owner_read | owner_exec : owner_all);
#endif
}

// Whether a file can still be made in folder, as it can for an administrator on some systems.
bool writable(const fs::path& folder) {
    const fs::path probe = folder / "probe";
    const bool made = static_cast<bool>(std::ofstream(probe));
    std::error_code ignored;
    fs::remove(probe, ignored);
    return made;
}

std::vector<fs::path> listing(const fs::path& folder) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) files.push_back(entry.path());
    std::ranges::sort(files);
    return files;
}
}

TEST_CASE("SHA-256 matches the standard's examples") {
    CHECK(install::sha256({}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(install::sha256(bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(install::sha256(bytes("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(install::sha256(bytes(std::string(1'000'000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("Steam's key-value text reads with blocks, escapes and comments") {
    const install::KeyValues file = install::read_key_values(bytes("\xEF\xBB\xBF// written by hand\n\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Games\\\\Steam\"\n"
                                                                   "\t\t\"apps\" { \"757210\" \"1\" }\n\t}\n\t\"1\"\t\"D:\\\\Old \\\"Library\\\"\"\n\tbare value\n}\n"));
    const install::KeyValues* folders = file.child("LibraryFolders");
    REQUIRE(folders);
    REQUIRE(folders->children.size() == 3);
    CHECK(folders->children[0].child("path")->value == "C:\\Games\\Steam");
    CHECK(folders->children[0].child("apps")->child("757210")->value == "1");
    CHECK(folders->children[1].value == "D:\\Old \"Library\"");
    CHECK(folders->children[2].key == "bare");
    CHECK(folders->children[2].value == "value");

    const auto rejects = [](std::string_view text, std::string_view message) {
        INFO(text);
        CHECK_THROWS_WITH(install::read_key_values(bytes(text)), ContainsSubstring(std::string(message)));
    };
    rejects("\"a\" \"unclosed", "line 1: a string is not closed");
    rejects("\"a\"\n{\n\"b\" \"c\"\n", "line 4: a block is not closed");
    rejects("\"a\" \"b\" }", "'}' closes no block");
    rejects("{ \"a\" \"b\" }", "a block has no key");
    rejects("\"a\" { \"b\" }", "a key has no value");
    std::string deep;
    for (int i = 0; i < 17; ++i) deep += "k {";
    rejects(deep, "nest deeper than 16");
    rejects("\"" + std::string(70'000, 'x') + "\"", "longer than 65536 bytes");
}

TEST_CASE("Steam's library list and the game's manifest lead to the installation") {
    Scratch scratch;
    const fs::path steam = scratch.path / "Steam";
    const fs::path library = scratch.path / "Second Library";
    std::string escaped;
    for (const char c : library.string()) escaped += c == '\\' ? std::string("\\\\") : std::string{c};
    scratch.write("Steam/steamapps/libraryfolders.vdf",
                  "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"" + escaped + "/../Steam\"\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"" + escaped + "\"\n\t}\n}\n");
    scratch.write("Second Library/steamapps/appmanifest_757210.acf",
                  "\"AppState\"\n{\n\t\"appid\"\t\t\"757210\"\n\t\"installdir\"\t\t\"EM4 Authored\"\n\t\"buildid\"\t\t\"42\"\n\t\"UserConfig\"\n\t{\n\t\t\"language\"\t\t\"english\"\n\t}\n}\n");
    const fs::path game = author_installation(scratch, "Second Library/steamapps/common/EM4 Authored");

    std::vector<std::string> problems;
    const std::vector<fs::path> found = install::steam_installations(steam, problems);
    CHECK(problems.empty());
    REQUIRE(found.size() == 1);
    CHECK(fs::equivalent(found[0], game));

    // The manifest beside it is reported with the installation.
    const install::Installation installation = install::inspect(game, authored_editions());
    CHECK(installation.steam == "Steam app 757210, build 42, language english");
    CHECK(installation.problems.empty());

    SECTION("A manifest naming a folder that is not there, or a path, is a problem") {
        fs::remove_all(game);
        CHECK(install::steam_installations(steam, problems).empty());
        REQUIRE(problems.size() == 1);
        CHECK_THAT(problems[0], ContainsSubstring("EM4 Authored, which is not there"));
        problems.clear();
        scratch.write("Second Library/steamapps/appmanifest_757210.acf", "\"AppState\" { \"installdir\" \"../../elsewhere\" }");
        CHECK(install::steam_installations(steam, problems).empty());
        REQUIRE(problems.size() == 1);
        CHECK_THAT(problems[0], ContainsSubstring("installdir is not a folder name"));
    }
    SECTION("A damaged library list is a problem, and Steam's own folder is still searched") {
        scratch.write("Steam/steamapps/libraryfolders.vdf", "\"libraryfolders\" {");
        CHECK(install::steam_installations(steam, problems).empty());
        REQUIRE(problems.size() == 1);
        CHECK_THAT(problems[0], ContainsSubstring("libraryfolders.vdf: line 1: a block is not closed"));
    }
}

TEST_CASE("An authored installation has its edition, language and a profile for each mod") {
    Scratch scratch;
    const fs::path game = author_installation(scratch, "Manual Tree");
    const install::Installation installation = install::inspect(scratch.path / "Manual Tree/", authored_editions());
    INFO(install::describe(installation));
    CHECK(installation.problems.empty());
    CHECK(installation.folder == game);
    CHECK(installation.edition == "Authored edition");
    CHECK(installation.steam.empty());
    CHECK(installation.languages == std::vector<std::string>{"en"});
    REQUIRE(installation.profiles.size() == 3);
    CHECK(installation.profiles[0].name == "base");
    CHECK(installation.profiles[0].roots == std::vector{game / "Data"});
    CHECK(installation.profiles[1].name == "A");
    CHECK(installation.profiles[1].title == "Alpha Mod");
    CHECK(installation.profiles[1].roots == std::vector{game / "Mods/A", game / "Data"});
    CHECK(installation.profiles[2].name == "B");
    CHECK(installation.profiles[2].problem == "no e4mod.info");
    CHECK_THAT(install::describe(installation), ContainsSubstring("  profile A, \"Alpha Mod\": Mods/A then Data\n"));

    SECTION("An executable no edition records is unsupported, and what was found is reported") {
        const install::Installation unknown = install::inspect(game);
        CHECK(unknown.edition.empty());
        REQUIRE(unknown.problems.size() == 1);
        CHECK(unknown.problems[0] == "Em4.exe, 22 bytes, SHA-256 " + install::sha256(bytes(executable)) + ", is not a recorded edition");
        CHECK(unknown.profiles.size() == 3);
    }
    SECTION("A missing file is named by its logical name") {
        fs::remove(game / "Data/Specs/vehicles.xml");
        fs::remove_all(game / "Data/Scripts");
        const install::Installation missing = install::inspect(game, authored_editions());
        CHECK(missing.problems == std::vector<std::string>{"missing base:Specs/vehicles.xml", "missing base:Scripts/Game/Command/"});
    }
    SECTION("A language nobody has inspected is unsupported") {
        fs::rename(game / "Data/Lang/en", game / "Data/Lang/de");
        CHECK(install::inspect(game, authored_editions()).problems == std::vector<std::string>{"Data/Lang holds de; only en, Steam Deluxe's English, has been inspected"});
    }
    SECTION("Without Em4.exe the edition cannot be told") {
        fs::remove(game / "Em4.exe");
        CHECK(install::inspect(game, authored_editions()).problems == std::vector<std::string>{"there is no Em4.exe to tell the edition by"});
    }
    SECTION("Choosing Data itself says to choose the folder above it") {
        CHECK_THAT(install::inspect(game / "Data", authored_editions()).problems.back(), ContainsSubstring("this looks like Data itself"));
    }
    SECTION("A read-only installation reads the same and is left unchanged") {
        const std::vector<fs::path> before = listing(game);
        set_read_only(game, true);
        if (writable(game)) {
            set_read_only(game, false);
            SKIP("this account writes to read-only folders");
        }
        const install::Installation read_only = install::inspect(game, authored_editions());
        set_read_only(game, false);
        CHECK(read_only.problems.empty());
        CHECK(read_only.profiles.size() == 3);
        CHECK(listing(game) == before);
    }
}

TEST_CASE("The settings file reads back what was written and rejects anything else") {
    Scratch scratch;
    const fs::path file = scratch.path / "user/settings.txt";
    CHECK(install::read_settings(file).game.empty());
    const install::Settings written{scratch.path / u8"Sp\u00e9cial Games/EM4", "\xC3\x89t\xC3\xA9 Mod"};
    install::write_settings(file, written);
    CHECK(!fs::exists(scratch.path / "user/settings.txt.new"));
    const install::Settings back = install::read_settings(file);
    CHECK(back.game == written.game);
    CHECK(back.profile == written.profile);

    const auto rejects = [&](std::string_view text, std::string_view message) {
        INFO(text);
        scratch.write("user/settings.txt", text);
        CHECK_THROWS_WITH(install::read_settings(file), ContainsSubstring(std::string(message)));
    };
    rejects("game=" + scratch.path.generic_string() + "\nprofile=b\nvolume=3\n", "line 3 is not a setting");
    rejects("# remembered\n\nprofile=b\nprofile=c\n", "line 4 repeats a setting");
    rejects("game=relative/folder\n", "line 1: the game folder is not an absolute path");
    rejects("profile=\xFF\xFE\n", "line 1 is not UTF-8 text");
    rejects("just text\n", "line 1 is not a setting");
    rejects(std::string(70'000, '#'), "larger than 65536 bytes");
    CHECK_THROWS_WITH(install::read_settings(file), ContainsSubstring("The settings file " + file.generic_string() + " cannot be used"));
}

TEST_CASE("Choosing an installation and profile remembers them in the settings") {
    Scratch scratch;
    const fs::path game = author_installation(scratch, "Game");
    const fs::path user = scratch.path / "user";
    const fs::path settings = user / "settings.txt";
    const auto editions = authored_editions();
    const install::Discovery none;

    // Neither given nor remembered nor found.
    CHECK_THROWS_WITH(install::select({}, {}, user, none, editions), ContainsSubstring("No supported installation of the game was found"));
    CHECK(!fs::exists(settings));

    // The one supported installation found is played, and not remembered: nobody chose it.
    install::Selected selected = install::select({}, {}, user, {{game}, {}}, editions);
    CHECK(selected.installation.folder == game);
    CHECK(selected.profile.name == "base");
    CHECK(selected.notes.empty());
    CHECK(!fs::exists(settings));

    // A folder and a profile given are remembered; the name matches ignoring case.
    selected = install::select(game, "a", user, none, editions);
    CHECK(selected.profile.name == "A");
    CHECK(selected.profile.roots == std::vector{game / "Mods/A", game / "Data"});
    CHECK(install::read_settings(settings).game == game);
    CHECK(install::read_settings(settings).profile == "A");

    // Then neither needs giving.
    selected = install::select({}, {}, user, none, editions);
    CHECK(selected.installation.folder == game);
    CHECK(selected.profile.name == "A");

    // Another profile alone replaces the remembered one.
    selected = install::select({}, "base", user, none, editions);
    CHECK(selected.profile.roots == std::vector{game / "Data"});
    CHECK(install::read_settings(settings).profile == "base");

    SECTION("A profile not in the installation is named with those that are") {
        CHECK_THROWS_WITH(install::select({}, "Gamma", user, none, editions), "No profile Gamma in " + game.generic_string() + "; its profiles are base, A, B");
    }
    SECTION("Two supported installations found and none chosen is an error naming both") {
        const fs::path other = author_installation(scratch, "Other");
        fs::remove(settings);
        CHECK_THROWS_WITH(install::select({}, {}, user, {{game, other}, {}}, editions), ContainsSubstring("Several supported installations were found: " + game.generic_string()));
    }
    SECTION("A remembered installation that is no longer supported is reported, not replaced") {
        fs::remove(game / "Data/Specs/terrain.xml");
        CHECK_THROWS_WITH(install::select({}, {}, user, {{game}, {}}, editions),
                          game.generic_string() + ", the installation the settings remember, is not supported: missing base:Specs/terrain.xml");
        CHECK(install::read_settings(settings).game == game);
    }
    SECTION("A corrupt settings file is reported and left as it is") {
        const std::string corrupt = "game=" + game.generic_string() + "\nprofile=A\n\x01\x02 garbage";
        scratch.write("user/settings.txt", corrupt);
        selected = install::select(game, "B", user, none, editions);
        CHECK(selected.profile.name == "B");
        REQUIRE(selected.notes.size() == 2);
        CHECK_THAT(selected.notes[0], ContainsSubstring("cannot be used: line 3 is not a setting; it is left as it is"));
        CHECK(selected.notes[1] == "The choice is not remembered");
        CHECK(read(settings) == corrupt);
    }
    SECTION("A read-only user folder is a diagnostic, and the run goes on") {
        set_read_only(user, true);
        if (writable(user)) {
            set_read_only(user, false);
            SKIP("this account writes to read-only folders");
        }
        selected = install::select(game, "B", user, none, editions);
        set_read_only(user, false);
        CHECK(selected.profile.name == "B");
        REQUIRE(selected.notes.size() == 1);
        CHECK_THAT(selected.notes[0], ContainsSubstring("; the choice is not remembered"));
        CHECK(install::read_settings(settings).profile == "base");
    }
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it, and
// OPENEM4_LA_MOD to a mod under its Mods folder to check that mod's profile.
TEST_CASE("This machine's installation is supported, with a profile for each mod") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const fs::path data = fs::canonical(data_directory);
    const fs::path game = data.parent_path();
    const install::Installation installation = install::inspect(game);
    INFO(install::describe(installation));
    CHECK(installation.problems.empty());
    CHECK(!installation.edition.empty());
    CHECK(installation.languages == std::vector<std::string>{"en"});
    REQUIRE(!installation.profiles.empty());
    CHECK(installation.profiles[0].name == "base");
    CHECK(fs::equivalent(installation.profiles[0].roots.at(0), data));
    if (const char* mod = std::getenv("OPENEM4_LA_MOD")) {
        const fs::path folder = fs::canonical(mod);
        const auto profile = std::ranges::find(installation.profiles, folder.filename().generic_u8string(),
                                               [](const install::Profile& profile) { return std::u8string(profile.name.begin(), profile.name.end()); });
        REQUIRE(profile != installation.profiles.end());
        CHECK(profile->roots.size() == 2);
        CHECK(fs::equivalent(profile->roots.at(0), folder));
        CHECK(fs::equivalent(profile->roots.at(1), data));
        CHECK(!profile->title.empty());
    }
    // Where it sits in a Steam library, Steam's records on this machine lead to it.
    if (game.parent_path().filename() == "common" && game.parent_path().parent_path().filename() == "steamapps") {
        CHECK_THAT(installation.steam, ContainsSubstring("Steam app 757210, build "));
#ifdef _WIN32
        const install::Discovery discovered = install::discover();
        INFO(discovered.problems.size() << " problems in Steam's files");
        CHECK(std::ranges::any_of(discovered.folders, [&](const fs::path& folder) { return fs::equivalent(folder, game); }));
#endif
    }
}
