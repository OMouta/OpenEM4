#include "content/error.hpp"
#include "content/dialog.hpp"
#include "content/files.hpp"
#include "content/font.hpp"
#include "content/keys.hpp"
#include "content/strings.hpp"
#include "heap.hpp"
#include "hud_buttons.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <algorithm>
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

TEST_CASE("Game strings come from the files metastrings.xml lists: Data's from the installation, a mod's own only where it brings a list") {
    const std::filesystem::path top = std::filesystem::temp_directory_path() / "openem4-tests-strings";
    std::filesystem::remove_all(top);
    write(top / "base/Lang/en/command.xml", utf16(u"<strings><string name=\"Heal\">Treat casualty</string><string name=\"Arrest\">Arrest person</string></strings>"));
    write(top / "base/Lang/en/gui.xml", utf16(u"<strings><string name=\"ID_STATIC_OK\">Continue</string></strings>"));
    write(top / "base/Lang/en/mainmenu.xml", utf16(u"<strings><string name=\"ID_STATIC_OK\">OK</string></strings>"));
    write(top / "base/Lang/en/unlisted.xml", utf16(u"<strings><string name=\"Unlisted\">x</string></strings>"));
    write(top / "base/Lang/de/command.xml", utf16(u"<strings><string name=\"Heal\">Behandeln</string></strings>"));
    write(top / "base/Specs/metastrings.xml",
          utf16(u"<meta><file name=\"lang:command.xml\" /><file name=\"lang:credits.xml\" /><file name=\"lang:mainmenu.xml\" /><file name=\"lang:gui.xml\" /></meta>"));
    write(top / "mod/Lang/en/command.xml", utf16(u"<strings><string name=\"Heal\">Treat patient</string></strings>"));

    const std::array<std::filesystem::path, 2> roots{top / "mod", top / "base"};
    const content::GameStrings strings = content::load_game_strings(roots, "en");
    // Without a list of its own, the mod's command.xml is not read.
    REQUIRE(*strings.find("Heal") == "Treat casualty");
    // gui.xml is read after mainmenu.xml, so its text is kept.
    REQUIRE(*strings.find("ID_STATIC_OK") == "Continue");
    REQUIRE(strings.find("Unlisted") == nullptr);
    REQUIRE(strings.find("heal") == nullptr);
    REQUIRE(strings.files == std::vector<std::string>{"lang:command.xml", "lang:mainmenu.xml", "lang:gui.xml"});
    REQUIRE(*content::load_game_strings(std::span(roots).subspan(1), "de").find("Heal") == "Behandeln");

    // The mod's list stands in for the base's; a name the mod lacks is the base's file.
    write(top / "mod/Specs/metastrings.xml", utf16(u"<meta><file name=\"mod:Lang/en/command.xml\" /><file name=\"mod:Lang/en/gui.xml\" /></meta>"));
    const content::GameStrings listed = content::load_game_strings(roots, "en");
    REQUIRE(*listed.find("Heal") == "Treat patient");
    REQUIRE(listed.find("Arrest") == nullptr);
    REQUIRE(*listed.find("ID_STATIC_OK") == "Continue");
    REQUIRE(listed.files == std::vector<std::string>{"mod:Lang/en/command.xml", "mod:Lang/en/gui.xml"});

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

namespace {
// A dialog in the shape of the navigator's and the vehicle browser's: a stylesheet, defines that
// call each other, a box of command slots and speed buttons, a list, a background last, and an
// end tag after the root, as ingame_defs.xml has.
constexpr std::u16string_view dialog_text =
    u"<?xml version=\"1.0\" ?>\r\n<dialog version=\"1\" id=\"hud\" x=\"0\" y=\"0\" width=\"630\" height=\"455\">\r\n"
    u"\t<stylesheet file=\"base:UI/sheet.xml\"/>\r\n"
    u"\t<!-- <define id=\"defA\" font=\"dropped\"/> -->\r\n"
    u"\t<define id=\"defA\" font=\"base:Fonts/a\" charspaceh=\"-60\" textcolor=\"ffffff\"/>\r\n"
    u"\t<define id=\"defB\" call=\"defA\" textcolor=\"ff0000\" texthalign=\"right\"/>\r\n"
    u"\t<box id=\"box\" x=\"10\" y=\"20\" Y=\"99\" width=\"245\" height=\"135\">\r\n"
    u"\t\t<togglebutton id=\"button0\" x=\"0\" y=\"0\" width=\"45\" height=\"30\"/>\r\n"
    u"\t\t<togglebutton id=\"button1\" x=\"50\" y=\"0\" width=\"45\" height=\"30\"/>\r\n"
    u"\t\t<button id=\"buttonEqu0\" x=\"50\" y=\"0\" width=\"45\" height=\"30\"/>\r\n"
    u"\t\t<statictext id=\"label\" x=\"1\" y=\"2\" call=\"defB; defX\" texthalign=\"center\"/>\r\n"
    u"\t\t<togglebutton id = \"btnSpeed0\" x=\"155\" y=\"84\" width=\"32\" height=\"20\">\r\n"
    u"\t\t\t<normal image=\"base:UI/speed0_on.dds\" call=\"defA\"/>\r\n"
    u"\t\t</togglebutton>\r\n"
    u"\t</box>\r\n"
    u"\t<em3vehiclelist id=\"listVehicles\" x=\"300\" y=\"0\" width=\"165\" height=\"600\" contentTopEdge=\"14\" elementHeight=\"61\" numDisplayElements=\"2\">\r\n"
    u"\t\t<prev id=\"btnUp\" x=\"14\" y=\"150\" width=\"31\" height=\"19\"/>\r\n"
    u"\t\t<element id=\"vehicle\">\r\n"
    u"\t\t\t<statictext id=\"textPrice\" text=\"(price)\" x=\"93\" y=\"2\" width=\"30\" height=\"11\"/>\r\n"
    u"\t\t\t<button id=\"btnSelect\" x=\"14\" width=\"112\" height=\"60\"/>\r\n"
    u"\t\t</element>\r\n"
    u"\t</em3vehiclelist>\r\n"
    u"\t<em3missionlist id=\"listMissions\"><element id=\"mission\"><button id=\"btnMission\"/></element></em3missionlist>\r\n"
    u"\t<staticbitmap id=\"bg\" image=\"base:UI/background.dds\"/>\r\n"
    u"</dialog>\r\n</box>\r\n";

const content::UiDefines sheet_defines{{"defX", {{"texthalign", "left"}, {"color", "00ff00"}}}};

content::UiElement resolved_dialog() {
    const content::UiFile file = content::read_ui(utf16(dialog_text));
    content::UiDefines defines = sheet_defines;
    for (const auto& [id, attributes] : file.defines) defines.insert_or_assign(id, attributes);
    return content::resolve(file.root, defines);
}
}

TEST_CASE("A UI dialog reads with its stylesheets and defines, its calls resolve in order, and its elements place from their parents") {
    const content::UiFile file = content::read_ui(utf16(dialog_text));
    REQUIRE(file.stylesheets == std::vector<std::string>{"base:UI/sheet.xml"});
    REQUIRE(file.defines.size() == 2);
    REQUIRE(file.root.kind == "dialog");
    REQUIRE(file.root.children.size() == 4);

    const content::UiElement root = resolved_dialog();
    const std::vector<content::UiPlaced> placed = content::place(root, 100, 200);
    std::vector<std::string> ids;
    for (const content::UiPlaced& entry : placed) ids.push_back(*entry.element->attribute("id"));
    // Later siblings first, so the background is drawn under the rest; a list's element and a
    // button's states are not placed.
    REQUIRE(ids == std::vector<std::string>{"hud", "bg", "listMissions", "listVehicles", "btnUp", "box", "btnSpeed0", "label", "buttonEqu0", "button1", "button0"});

    // The first of a repeated attribute counts, whatever its case.
    const content::UiPlaced* box = content::find(placed, "box");
    REQUIRE((box->x == 110 && box->y == 220 && box->width == 245 && box->height == 135));
    const content::UiPlaced* label = content::find(placed, "label");
    REQUIRE((label->x == 111 && label->y == 222));
    // defB brings defA's then its own, defX follows, and the element's own come last.
    REQUIRE(*label->element->attribute("font") == "base:Fonts/a");
    REQUIRE(*label->element->attribute("charspaceh") == "-60");
    REQUIRE(*label->element->attribute("textcolor") == "ff0000");
    REQUIRE(*label->element->attribute("color") == "00ff00");
    REQUIRE(*label->element->attribute("texthalign") == "center");
    REQUIRE(label->element->attribute("call") == nullptr);
    // A button's state is resolved too.
    const content::UiPlaced* pause = content::find(placed, "btnSpeed0");
    REQUIRE(*pause->element->child("normal")->attribute("font") == "base:Fonts/a");
    REQUIRE(content::find(placed, "btnSelect") == nullptr);
    // A picture ends where its parent does, if the parent has a size, and other elements do not.
    const content::UiFile window = content::read_ui(utf16(u"<dialog x=\"164\" width=\"610\" height=\"512\">"
                                                         u"<staticbitmap id=\"background\" width=\"1024\" height=\"768\"/>"
                                                         u"<staticbitmap id=\"away\" x=\"9999\" width=\"16\" height=\"16\"/>"
                                                         u"<statictext id=\"label\" y=\"500\" width=\"100\" height=\"30\"/>"
                                                         u"<box><staticbitmap id=\"free\" width=\"1024\" height=\"768\"/></box></dialog>"));
    const std::vector<content::UiPlaced> pictures = content::place(window.root, 0, -499);
    REQUIRE(content::find(pictures, "background")->width == 610);
    REQUIRE(content::find(pictures, "background")->height == 512);
    REQUIRE(content::find(pictures, "away")->width == 16);
    REQUIRE(content::find(pictures, "label")->height == 30);
    REQUIRE(content::find(pictures, "free")->height == 768);

    const auto error = [](std::u16string_view text, const content::UiDefines& defines = {}) {
        return error_from([&] { content::resolve(content::read_ui(utf16(text)).root, defines); });
    };
    REQUIRE_THAT(error(u"<strings></strings>"), ContainsSubstring("not <dialog>, <page> or <stylesheet>"));
    REQUIRE_THAT(error(u"<dialog><stylesheet/></dialog>"), ContainsSubstring("names no file"));
    REQUIRE_THAT(error(u"<stylesheet><define font=\"a\"/></stylesheet>"), ContainsSubstring("has no id"));
    REQUIRE_THAT(error(u"<dialog><box call=\"defX\"/></dialog>"), ContainsSubstring("'defX', which no define has"));
    REQUIRE_THAT(error(u"<dialog><box call=\"loop\"/></dialog>", {{"loop", {{"call", "loop"}}}}), ContainsSubstring("calls nest 8 deep"));
    REQUIRE_THAT(error_from([] { content::place(content::read_ui(utf16(u"<dialog><box x=\"1O\"/></dialog>")).root, 0, 0); }),
                 ContainsSubstring("x '1O' is not a number"));

    const std::vector<std::byte> fixture = utf16(dialog_text);
    REQUIRE(sweep(fixture, heap_for(fixture, 256), [](std::span<const std::byte> data) {
                content::UiFile read = content::read_ui(data);
                content::UiDefines defines = sheet_defines;
                for (const auto& [id, attributes] : read.defines) defines.insert_or_assign(id, attributes);
                const content::UiElement resolved = content::resolve(read.root, defines);
                content::place(resolved, 0, 0);
            }) == "");
}

TEST_CASE("A click on a HUD button gives the key of the panel button that gave the same order") {
    const content::UiElement root = resolved_dialog();
    const std::vector<content::UiPlaced> placed = content::place(root, 0, 500);

    // The command slots take the commands in order.
    const std::vector<std::string> commands{"MoveTo", "Heal"};
    const std::vector<HudButton> navigator = navigator_buttons(placed, commands, {}, false);
    std::vector<std::string> keys;
    for (const HudButton& button : navigator) keys.push_back(button.key);
    REQUIRE(keys == std::vector<std::string>{"pause", "command MoveTo", "command Heal"});
    // button1 lies at the box's (10, 20) plus its own (50, 0).
    REQUIRE(button_at(navigator, 10 + 50 + 22, 500 + 20 + 15)->key == "command Heal");
    REQUIRE(button_at(navigator, 10 + 22, 500 + 20 + 15)->key == "command MoveTo");
    REQUIRE(button_at(navigator, 10 + 155 + 1, 500 + 20 + 84 + 1)->key == "pause");
    // Between the slots, and in the third slot, which no command fills.
    REQUIRE(button_at(navigator, 10 + 47, 500 + 20 + 15) == nullptr);
    REQUIRE(button_at(navigator, 10 + 100 + 22, 500 + 20 + 15) == nullptr);

    // With equipment to fetch, its menu's button comes first, and the open menu takes the commands' place.
    const std::vector<std::string> equipment{"GetAxe"};
    const auto keys_with = [&](bool open) {
        std::vector<std::string> out;
        for (const HudButton& button : navigator_buttons(placed, commands, equipment, open)) out.push_back(button.key);
        return out;
    };
    REQUIRE(keys_with(false) == std::vector<std::string>{"pause", "equipment", "command MoveTo"});
    REQUIRE(keys_with(true) == std::vector<std::string>{"pause", "equipment", "command GetAxe"});

    // The browser's rows from the second unit on: two rows, 61 apart under a top edge of 14.
    const std::vector<std::string> units{"RW", "RTW", "NEF", "LF"};
    const std::vector<HudButton> browser = browser_buttons(placed, units, 1);
    keys.clear();
    for (const HudButton& button : browser) keys.push_back(button.key);
    REQUIRE(keys == std::vector<std::string>{"unit RTW", "unit NEF", "browser up"});
    REQUIRE(button_at(browser, 300 + 14 + 56, 500 + 14 + 30)->key == "unit RTW");
    REQUIRE(button_at(browser, 300 + 14 + 56, 500 + 14 + 61 + 30)->key == "unit NEF");
    REQUIRE(button_at(browser, 300 + 14 + 56, 500 + 14 + 2 * 61 + 30) == nullptr);
    REQUIRE(button_at(browser, 300 + 14 + 1, 500 + 150 + 1)->key == "browser up");
    const content::UiPlaced* list = content::find(placed, "listVehicles");
    REQUIRE(browser_rows(*list) == 2);
    REQUIRE(content::find(browser_row(*list, 1), "textPrice")->y == 500 + 14 + 61 + 2);
}

TEST_CASE("A tooltip names the game string of the HUD element under the point") {
    // Written for this test, as basewindow.xml lays these out.
    const content::UiElement window = content::resolve(
        content::read_ui(utf16(u"<dialog x=\"164\" width=\"610\" height=\"512\">"
                               u"<button id=\"btnOpen\" x=\"255\" y=\"499\" width=\"95\" height=\"13\" tooltip=\"ID_TOOLTIP_EXIT\"><normal image=\"a.dds\"/></button>"
                               u"<box id=\"boxObjectives\" x=\"33\" y=\"48\" width=\"542\" height=\"386\"><statictext id=\"ob_text0\" x=\"20\" width=\"330\" height=\"20\"/></box>"
                               u"</dialog>"))
            .root,
        {});
    const std::vector<content::UiPlaced> placed = content::place(window, 0, 0);
    REQUIRE(*tooltip_at(placed, 164 + 255 + 1, 499 + 1) == "ID_TOOLTIP_EXIT");
    REQUIRE(tooltip_at(placed, 164 + 255 + 1, 499 + 14) == nullptr);
    REQUIRE(tooltip_at(placed, 164 + 33 + 21, 48 + 1) == nullptr);
}

TEST_CASE("The navigator's department buttons come before its others, and the browser has a close button") {
    const content::UiFile navigator =
        content::read_ui(utf16(u"<dialog><button id=\"btnSpeed0\" x=\"90\" width=\"10\" height=\"10\"/>"
                               u"<button id=\"btnFireDept\" width=\"10\" height=\"10\"/><button id=\"btnTHW\" y=\"30\" width=\"10\" height=\"10\"/></dialog>"));
    const std::vector<HudButton> buttons = navigator_buttons(content::place(navigator.root, 0, 0), {}, {}, false);
    REQUIRE(buttons.size() == 3);
    REQUIRE(button_at(buttons, 5, 5)->key == "fire department");
    REQUIRE(button_at(buttons, 5, 35)->key == "tec");
    REQUIRE(button_at(buttons, 95, 5)->key == "pause");

    const content::UiFile browser = content::read_ui(utf16(u"<dialog><button id=\"btnClose\" x=\"152\" y=\"229\" width=\"13\" height=\"96\"/>"
                                                           u"<em3vehiclelist id=\"listVehicles\" numDisplayElements=\"2\"/></dialog>"));
    REQUIRE(button_at(browser_buttons(content::place(browser.root, 0, 0), {}, 0), 155, 230)->key == "browser close");
}

TEST_CASE("The crew screen has a button for each person it can add, each seated and each way to send") {
    const content::UiFile screen =
        content::read_ui(utf16(u"<dialog><button id=\"btnOk\" y=\"90\" width=\"10\" height=\"10\"/><button id=\"btnTargetOk\" x=\"20\" y=\"90\" width=\"10\" height=\"10\"/>"
                               u"<em3simplebutton id=\"bntActCrewp0\" width=\"10\" height=\"10\"/><em3simplebutton id=\"bntActCrewp1\" x=\"20\" width=\"10\" height=\"10\"/>"
                               u"<em3simplebutton id=\"bntPotCrewp0\" y=\"30\" width=\"10\" height=\"10\"/><em3simplebutton id=\"bntPotCrewp1\" x=\"20\" y=\"30\" width=\"10\" height=\"10\"/></dialog>"));
    const std::vector<std::string> persons{"HOSEMAN", "MEDIC"};
    const std::vector<HudButton> buttons = crew_buttons(content::place(screen.root, 0, 0), persons, 1);
    REQUIRE(button_at(buttons, 25, 35)->key == "add MEDIC");
    REQUIRE(button_at(buttons, 5, 5)->key == "remove 1");
    REQUIRE(button_at(buttons, 25, 5) == nullptr);
    REQUIRE(button_at(buttons, 5, 95)->key == "send");
    REQUIRE(button_at(buttons, 25, 95)->key == "send to");
}

TEST_CASE("The objectives window opens down from above the view") {
    // Written for this test, as basewindow.xml lays these out.
    const content::UiElement window = content::resolve(
        content::read_ui(utf16(u"<dialog x=\"164\" width=\"610\" height=\"512\">"
                               u"<button id=\"btnOpen\" x=\"255\" y=\"499\" width=\"95\" height=\"13\"><normal image=\"a.dds\"/></button>"
                               u"<button id=\"btnClose\" x=\"255\" y=\"499\" width=\"95\" height=\"13\"><normal image=\"b.dds\"/></button>"
                               u"<box id=\"boxObjectives\" x=\"33\" y=\"48\" width=\"542\" height=\"386\"><statictext id=\"ob_text0\" x=\"20\" width=\"330\" height=\"20\"/></box>"
                               u"</dialog>"))
            .root,
        {});
    // Closed, it is raised until only its open button's row shows at the top.
    REQUIRE(window_top(window, true) == 0);
    REQUIRE(window_top(window, false) == -499);
    const std::vector<content::UiPlaced> closed = content::place(window, 0, window_top(window, false));
    const std::vector<HudButton> open_button = objectives_buttons(closed, false);
    REQUIRE(open_button.size() == 1);
    REQUIRE(*open_button[0].placed.element->attribute("id") == "btnOpen");
    REQUIRE(button_at(open_button, 164 + 255 + 1, 1)->key == "objectives");
    REQUIRE(button_at(open_button, 164 + 255 + 1, 14) == nullptr);
    const std::vector<content::UiPlaced> open = content::place(window, 0, window_top(window, true));
    const std::vector<HudButton> close_button = objectives_buttons(open, true);
    REQUIRE(*close_button[0].placed.element->attribute("id") == "btnClose");
    REQUIRE(button_at(close_button, 164 + 255 + 1, 499 + 1)->key == "objectives");
    REQUIRE(content::find(open, "ob_text0")->x == 164 + 33 + 20);
}

TEST_CASE("The minimap has a button for each view it keeps and each mark it shows, and closes to its tab") {
    // Written for this test, as radar.xml lays these out.
    const content::UiElement box = content::resolve(
        content::read_ui(utf16(u"<dialog width=\"250\" height=\"205\">"
                               u"<button id=\"radar_position1\" x=\"15\" y=\"160\" width=\"29\" height=\"21\"/><button id=\"radar_position3\" x=\"75\" y=\"160\" width=\"29\" height=\"21\"/>"
                               u"<button id=\"radar_injuries\" x=\"143\" y=\"160\" width=\"29\" height=\"21\"/><button id=\"radar_vehicles\" x=\"203\" y=\"160\" width=\"29\" height=\"21\"/>"
                               u"<button id=\"btnOpen\" x=\"84\" y=\"188\" width=\"95\" height=\"13\"/><button id=\"radar_map\" x=\"18\" y=\"4\" width=\"210\" height=\"150\"/></dialog>"))
            .root,
        {});
    const std::vector<content::UiPlaced> open = content::place(box, 774, window_top(box, true)), closed = content::place(box, 774, window_top(box, false));
    std::vector<std::string> keys;
    for (const HudButton& button : minimap_buttons(open, true)) keys.push_back(button.key);
    REQUIRE(keys == std::vector<std::string>{"minimap", "map", "view 1", "view 3", "show casualties", "show vehicles"});
    const std::vector<HudButton> tab = minimap_buttons(closed, false);
    REQUIRE(tab.size() == 1);
    REQUIRE(button_at(tab, 774 + 84 + 1, 1)->key == "minimap");

    // Mission 01's ground, 10,240 units a side, is as high as the picture and in its middle.
    const MinimapPicture square{.ground = {-6144, -4096, 4096, 6144}, .placed = *content::find(open, "radar_map")};
    REQUIRE(square.at(-1024, 1024) == std::array<float, 2>{774 + 18 + 105, 4 + 75});
    REQUIRE(square.at(-6144, 6144) == std::array<float, 2>{774 + 18 + 30, 4});
    REQUIRE(square.ground_at(774 + 18 + 180, 4 + 150) == std::array<float, 2>{4096, -4096});
    // Beside the ground, a point gives the ground's edge.
    REQUIRE(square.ground_at(774 + 18, 4 + 75) == std::array<float, 2>{-6144, 1024});
    // One wider than the picture fills its width.
    const MinimapPicture wide{.ground = {0, 0, 2100, 750}, .placed = square.placed};
    REQUIRE(wide.at(0, 750) == std::array<float, 2>{774 + 18, 4 + 37.5f});
}

TEST_CASE("The success dialog's next mission button continues the campaign") {
    // Written for this test, as MissionSucceeded.xml lays these out.
    const content::UiElement result = content::resolve(
        content::read_ui(utf16(u"<dialog><box id=\"content\" x=\"179\"><button id=\"btnMainMenu\" x=\"24\" y=\"412\" width=\"90\" height=\"29\"/>"
                               u"<button id=\"btnRepeat\" x=\"143\" y=\"412\" width=\"90\" height=\"29\"/>"
                               u"<button id=\"btnNextMission\" x=\"476\" y=\"412\" width=\"90\" height=\"29\" tooltip=\"ID_TOOLTIP_CONTINUE_GAME\"/></box></dialog>"))
            .root,
        {});
    const std::vector<content::UiPlaced> placed = content::place(result, 100, 50);
    const std::vector<HudButton> next = result_buttons(placed, false);
    REQUIRE(next.size() == 1);
    REQUIRE(button_at(next, 100 + 179 + 476 + 45, 50 + 412 + 14)->key == "next");
    // Repeating the mission is not built.
    REQUIRE(button_at(next, 100 + 179 + 143 + 45, 50 + 412 + 14) == nullptr);
    // A game launched with the main menu leads back to it.
    REQUIRE(button_at(next, 100 + 179 + 24 + 45, 50 + 412 + 14) == nullptr);
    REQUIRE(button_at(result_buttons(placed, true), 100 + 179 + 24 + 45, 50 + 412 + 14)->key == "main menu");
    REQUIRE(*tooltip_at(placed, 100 + 179 + 476 + 45, 50 + 412 + 14) == "ID_TOOLTIP_CONTINUE_GAME");
}

// Every file under Data/UI/Game, read with the stylesheets it names by base:. Two
// multiplayer dialogs call defines no file has.
TEST_CASE("The installed game UI files read and resolve") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const auto read = [&](const std::string& logical) { return content::read_logical(roots, logical, [](const std::vector<std::byte>& data) { return content::read_ui(data); }); };
    std::size_t files = 0, dialogs = 0, elements = 0;
    std::vector<std::string> failed;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(std::filesystem::path(data_directory) / "UI" / "Game")) {
        if (entry.path().extension() != ".xml") continue;
        ++files;
        const std::string logical = "base:" + entry.path().lexically_relative(data_directory).generic_string();
        try {
            const content::UiFile file = read(logical);
            content::UiDefines defines;
            for (const std::string& sheet : file.stylesheets) {
                for (const auto& [id, attributes] : read(sheet).defines) defines.insert_or_assign(id, attributes);
            }
            for (const auto& [id, attributes] : file.defines) defines.insert_or_assign(id, attributes);
            if (file.root.kind == "stylesheet") continue;
            ++dialogs;
            elements += content::place(content::resolve(file.root, defines), 0, 0).size();
        } catch (const content::Error& error) {
            failed.push_back(logical + ": " + error.what());
        }
    }
    std::ranges::sort(failed);
    REQUIRE(failed.size() == 2);
    REQUIRE_THAT(failed[0], ContainsSubstring("createserver.xml: call to 'defMatchMakingTextStyle', which no define has"));
    REQUIRE_THAT(failed[1], ContainsSubstring("lobby.xml: call to 'defImgReadySize', which no define has"));
    // Three stylesheets, and the dialogs and pages, the two that fail among them.
    REQUIRE(files == 57);
    REQUIRE(dialogs == 54);
    REQUIRE(elements == 1201);
}

TEST_CASE("A key bindings file reads as inputs and their actions, in file order") {
    constexpr std::u16string_view keys_text =
        u"<keys>\r\n      <binding key=\"Mouse0.Button0\" action=\"LeftClick\" />\r\n      <binding key=\"Keyboard0.PgUp\" action=\"TiltCamDown\" />\r\n"
        u"      <!-- <binding key=\"Keyboard0.X\" action=\"Dropped\" /> -->\r\n      <binding key=\"Keyboard0.NP+\" action=\"ZoomIn\" />\r\n"
        u"      <binding key=\"Keyboard0.Enter\" action=\"CenterCamZ\" />\r\n      <binding key=\"Keyboard0.Return\" action=\"CenterCamZ\" />\r\n</keys>\r\n";
    const std::vector<content::KeyBinding> bindings = content::read_key_bindings(utf16(keys_text));
    std::vector<std::string> read;
    for (const content::KeyBinding& binding : bindings) read.push_back(binding.key + "=" + binding.action);
    REQUIRE(read == std::vector<std::string>{"Mouse0.Button0=LeftClick", "Keyboard0.PgUp=TiltCamDown", "Keyboard0.NP+=ZoomIn", "Keyboard0.Enter=CenterCamZ",
                                             "Keyboard0.Return=CenterCamZ"});
    REQUIRE(content::read_key_bindings(utf16(u"<keys/>")).empty());

    const auto error = [](std::u16string_view text) { return error_from([&] { content::read_key_bindings(utf16(text)); }); };
    REQUIRE_THAT(error(u"<bindings></bindings>"), ContainsSubstring("not <keys>"));
    REQUIRE_THAT(error(u"<keys><key key=\"Keyboard0.P\" action=\"SwitchPause\"/></keys>"), ContainsSubstring("not a <binding>"));
    REQUIRE_THAT(error(u"<keys><binding key=\"Keyboard0.P\"/></keys>"), ContainsSubstring("without its key and action"));
    REQUIRE_THAT(error(u"<keys><binding action=\"SwitchPause\"/></keys>"), ContainsSubstring("without its key and action"));
    const std::vector<std::byte> fixture = utf16(keys_text);
    REQUIRE(sweep(fixture, heap_for(fixture, 64), [](std::span<const std::byte> data) { content::read_key_bindings(data); }) == "");
}

// Needs a lawful installation, as above.
TEST_CASE("The installed key bindings are those T09 lists") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const std::vector<content::KeyBinding> bindings =
        content::read_logical(roots, "mod:Specs/keys.xml", [](const std::vector<std::byte>& data) { return content::read_key_bindings(data); });
    REQUIRE(bindings.size() == 46);
    const auto action_of = [&](std::string_view key) {
        const auto found = std::ranges::find(bindings, key, &content::KeyBinding::key);
        return found == bindings.end() ? std::string() : found->action;
    };
    REQUIRE(action_of("Keyboard0.W") == "Up");
    REQUIRE(action_of("Keyboard0.PgUp") == "TiltCamDown");
    REQUIRE(action_of("Keyboard0.Home") == "Entry");
    REQUIRE(action_of("Keyboard0.NP0") == "SendHome");
    REQUIRE(action_of("Keyboard0.NP3") == "SpeedThree");
    REQUIRE(action_of("Keyboard0.P") == "SwitchPause");
    REQUIRE(action_of("Keyboard0.Tab") == "SwitchObjectives");
    REQUIRE(action_of("Keyboard0.Space") == "OnVoice");
    REQUIRE(action_of("Mouse0.Z0+") == "ScrollUp");
    // LA Mod ships no keys.xml, so Data's binds there too.
    const char* la_mod = std::getenv("OPENEM4_LA_MOD");
    if (la_mod) REQUIRE(!std::filesystem::exists(std::filesystem::path(la_mod) / "Specs" / "keys.xml"));
}
