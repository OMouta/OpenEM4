#include "content/error.hpp"
#include "content/files.hpp"
#include "content/font.hpp"
#include "content/strings.hpp"
#include "heap.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;

namespace {
// Everything below is authored for these tests. No game data is involved.
template <typename Call>
std::string error_from(Call&& call) {
    try {
        call();
    } catch (const content::Error& error) {
        return error.what();
    }
    return {};
}

// UTF-8 text as UTF-16 little-endian with a byte-order mark, as the language files are.
std::vector<std::byte> utf16(std::u16string_view text) {
    std::vector<std::byte> out{std::byte{0xFF}, std::byte{0xFE}};
    for (const char16_t unit : text) {
        out.push_back(static_cast<std::byte>(unit & 0xFF));
        out.push_back(static_cast<std::byte>(unit >> 8));
    }
    return out;
}

using Strings = std::vector<std::pair<std::string, std::string>>;

// In the layout of the installed files: CRLF lines, one string a line.
constexpr std::u16string_view commands_text =
    u"<strings>\r\n<string name=\"Aim\">Aim</string>\r\n<!-- dropped -->\r\n<string name=\"Heal\">Treat casualty</string>\r\n"
    u"<string name=\"Get\">Get H&K ($1000)</string>\r\n<string name = \"Tip\" >\u00a7(11)Look \u00fcber\u2026\\nthere\u00a7(-1)</string>\r\n"
    u"<string name=\"Esc\">&lt;a&gt; &amp; &quot;b&quot; &apos;c&apos; &#65;&#x42; &unknown;</string>\r\n<string name=\"Empty\"></string>\r\n"
    u"<string name=\"Aim\">Aim again</string>\r\n</strings>\r\n";

void write(const std::filesystem::path& file, std::span<const std::byte> data) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}
}

TEST_CASE("A language file reads as named strings in UTF-8, with its markup and escapes kept") {
    const Strings strings = content::read_strings(utf16(commands_text));
    std::vector<std::string> names, texts;
    for (const auto& [name, text] : strings) {
        names.push_back(name);
        texts.push_back(text);
    }
    REQUIRE(names == std::vector<std::string>{"Aim", "Heal", "Get", "Tip", "Esc", "Empty", "Aim"});
    REQUIRE(texts == std::vector<std::string>{"Aim", "Treat casualty", "Get H&K ($1000)", "\xC2\xA7(11)Look \xC3\xBC" "ber\xE2\x80\xA6\\nthere\xC2\xA7(-1)",
                                              "<a> & \"b\" 'c' AB &unknown;", "", "Aim again"});
    // A character beyond the basic plane, as a surrogate pair.
    REQUIRE(content::read_strings(utf16(u"<?xml version=\"1.0\"?><strings><string name=\"x\">\U0001F692</string></strings>")) ==
            Strings{{"x", "\xF0\x9F\x9A\x92"}});
    REQUIRE(content::read_strings(utf16(u"<strings></strings>")).empty());

    const auto error = [](std::u16string_view text) { return error_from([&] { content::read_strings(utf16(text)); }); };
    REQUIRE_THAT(error(u"<strings><string name=\"a\">x<b/></string></strings>"), ContainsSubstring("holds markup"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">x</strings>"), ContainsSubstring("not closed"));
    REQUIRE_THAT(error(u"<strings><string id=\"a\">x</string></strings>"), ContainsSubstring("expected 'name'"));
    REQUIRE_THAT(error(u"<strings><string name=\"\">x</string></strings>"), ContainsSubstring("no name"));
    REQUIRE_THAT(error(u"<texts></texts>"), ContainsSubstring("expected '<strings'"));
    REQUIRE_THAT(error(u"<strings></strings><strings></strings>"), ContainsSubstring("follows the root"));
    REQUIRE_THAT(error(u"<strings><!-- open </strings>"), ContainsSubstring("comment is not closed"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">&#xD800;</string></strings>"), ContainsSubstring("names no character"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">&#1114112;</string></strings>"), ContainsSubstring("above U+10FFFF"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">&#x;</string></strings>"), ContainsSubstring("no digits"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">\xD800</string></strings>"), ContainsSubstring("lone surrogate"));
    REQUIRE_THAT(error(u"<strings><string name=\"a\">\x01</string></strings>"), ContainsSubstring("control character"));

    // Only UTF-16 little-endian with its mark: the plain and odd-sized forms are rejected.
    const std::string_view ascii = "<strings></strings>";
    REQUIRE_THAT(error_from([&] { content::read_strings(std::as_bytes(std::span(ascii))); }), ContainsSubstring("byte-order mark"));
    std::vector<std::byte> odd = utf16(u"<strings></strings>");
    odd.push_back(std::byte{0});
    REQUIRE_THAT(error_from([&] { content::read_strings(odd); }), ContainsSubstring("odd number"));

    const std::vector<std::byte> fixture = utf16(commands_text);
    REQUIRE(sweep(fixture, heap_for(fixture, 64), [](std::span<const std::byte> data) { content::read_strings(data); }) == "");
}

TEST_CASE("Game strings come from the original's list of language files, a mod's file replacing the base file whole") {
    const std::filesystem::path top = std::filesystem::temp_directory_path() / "openem4-tests-strings";
    std::filesystem::remove_all(top);
    write(top / "base/Lang/en/command.xml", utf16(u"<strings><string name=\"Heal\">Treat casualty</string><string name=\"Arrest\">Arrest person</string></strings>"));
    write(top / "base/Lang/en/gui.xml", utf16(u"<strings><string name=\"ID_STATIC_OK\">Continue</string></strings>"));
    write(top / "base/Lang/en/mainmenu.xml", utf16(u"<strings><string name=\"ID_STATIC_OK\">OK</string></strings>"));
    write(top / "base/Lang/en/unlisted.xml", utf16(u"<strings><string name=\"Unlisted\">x</string></strings>"));
    write(top / "base/Lang/de/command.xml", utf16(u"<strings><string name=\"Heal\">Behandeln</string></strings>"));
    write(top / "mod/Lang/en/command.xml", utf16(u"<strings><string name=\"Heal\">Treat patient</string></strings>"));

    const std::array<std::filesystem::path, 2> roots{top / "mod", top / "base"};
    const content::GameStrings strings = content::load_game_strings(roots, "en");
    // The mod's command.xml replaces the base's, which leaves Arrest undefined.
    REQUIRE(*strings.find("Heal") == "Treat patient");
    REQUIRE(strings.find("Arrest") == nullptr);
    // gui.xml is read after mainmenu.xml, so its text is kept.
    REQUIRE(*strings.find("ID_STATIC_OK") == "Continue");
    REQUIRE(strings.find("Unlisted") == nullptr);
    REQUIRE(strings.find("heal") == nullptr);
    REQUIRE(strings.files == std::vector<std::string>{"mod:Lang/en/command.xml", "mod:Lang/en/mainmenu.xml", "mod:Lang/en/gui.xml"});
    REQUIRE(*content::load_game_strings(std::span(roots).subspan(1), "de").find("Heal") == "Behandeln");

    // A file that does not read names itself and its root.
    write(top / "mod/Lang/en/gui.xml", utf16(u"<strings><string>"));
    REQUIRE_THAT(error_from([&] { content::load_game_strings(roots, "en"); }), ContainsSubstring("mod:Lang/en/gui.xml in root 0"));
    std::filesystem::remove_all(top);
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory, and OPENEM4_LA_MOD to
// LA Mod's, to run it.
TEST_CASE("The installed language files hold the strings counted in T09") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::array<std::filesystem::path, 1> data{data_directory};
    const content::GameStrings strings = content::load_game_strings(data, "en");
    // 30 loads of 29 names; no root holds credits.xml, and supervobj.xml is read twice.
    REQUIRE(strings.files.size() == 29);
    REQUIRE(strings.texts.size() == 2226);
    REQUIRE(*strings.find("Heal") == "Treat casualty");
    REQUIRE(*strings.find("TRANSPORT_INJURED") == "Remove all victims!");
    REQUIRE(*strings.find("TOO_MANY_DIED") == "Too many victims!");

    const char* la_mod = std::getenv("OPENEM4_LA_MOD");
    if (!la_mod) return;
    const std::array<std::filesystem::path, 2> la{la_mod, data_directory};
    const content::GameStrings la_strings = content::load_game_strings(la, "en");
    REQUIRE(la_strings.texts.size() == 2657);
    REQUIRE(*la_strings.find("PcmdPSGGet") == "Get H&K PSG1 ($1000)");
}

namespace {
// A font definition of the installed layout: code, left, top, right and bottom, 16 bits each.
std::vector<std::byte> font_def(const std::vector<std::array<std::uint16_t, 5>>& glyphs) {
    std::vector<std::byte> out;
    for (const auto& glyph : glyphs) {
        for (const std::uint16_t value : glyph) {
            out.push_back(static_cast<std::byte>(value & 0xFF));
            out.push_back(static_cast<std::byte>(value >> 8));
        }
    }
    return out;
}
}

TEST_CASE("A font definition reads as glyph cells by code, with the missing-glyph cell for other codes") {
    const std::vector<std::byte> data = font_def({{0, 0, 0, 14, 20}, {32, 14, 0, 23, 20}, {65, 23, 0, 37, 20}, {255, 0, 20, 9, 40}});
    const content::FontDef font = content::read_font_def(data);
    REQUIRE(font.glyphs.size() == 4);
    REQUIRE(font.find('A')->left == 23);
    REQUIRE(font.find('A')->right == 37);
    REQUIRE(font.find(255)->top == 20);
    // A code the font lacks, as U+2026, gets glyph 0.
    REQUIRE(font.find(0x2026)->code == 0);
    REQUIRE(content::read_font_def(font_def({{65, 0, 0, 9, 20}})).find('B') == nullptr);

    const auto error = [](const std::vector<std::byte>& bytes) { return error_from([&] { content::read_font_def(bytes); }); };
    REQUIRE_THAT(error({}), ContainsSubstring("whole number"));
    REQUIRE_THAT(error(std::vector<std::byte>(data.begin(), data.end() - 1)), ContainsSubstring("whole number"));
    REQUIRE_THAT(error(font_def({{32, 0, 0, 9, 20}, {32, 9, 0, 18, 20}})), ContainsSubstring("does not follow a lower code"));
    REQUIRE_THAT(error(font_def({{32, 9, 0, 8, 20}})), ContainsSubstring("ends before it starts"));
    REQUIRE_THAT(error(font_def({{32, 0, 20, 9, 19}})), ContainsSubstring("ends before it starts"));
    REQUIRE(sweep(data, heap_for(data, 64), [](std::span<const std::byte> bytes) { content::read_font_def(bytes); }) == "");
}

// Needs a lawful installation, as above.
TEST_CASE("The installed fonts hold the glyphs counted in T09") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    std::size_t fonts = 0;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(data_directory) / "Fonts")) {
        if (entry.path().extension() != ".def") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const content::FontDef font = content::read_font_def(std::as_bytes(std::span(bytes)));
        ++fonts;
        // Glyph 0 and every code from 32 to 255 but 127 to 159; default.def lacks 124 too.
        REQUIRE(font.glyphs.front().code == 0);
        REQUIRE(font.glyphs.back().code == 255);
        REQUIRE(font.glyphs.size() == (entry.path().filename() == "default.def" ? 191u : 192u));
        REQUIRE(font.find(127)->code == 0);
        // Every cell of a font is as high as glyph 0's.
        for (const content::Glyph& glyph : font.glyphs) REQUIRE(glyph.bottom - glyph.top == font.glyphs.front().bottom - font.glyphs.front().top);
    }
    REQUIRE(fonts == 21);
}
