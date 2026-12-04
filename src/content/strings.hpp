#pragma once
#include "content/files.hpp"
#include <cstddef>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace content {
// One language file, Lang/<language>/<name>.xml: UTF-16 little-endian with a byte-order mark,
// a <strings> root holding <string name="...">text</string> elements, with white space and
// comments between them. Returns the strings in file order, duplicates kept, as UTF-8.
//
// The text is kept as the file holds it but for the five XML entities and numeric character
// references: "\n" stays a backslash and an n, and the colour marks and links that start with U+00A7 stay,
// for whoever draws the text to read. A '&' that starts no reference is kept as it is: LA Mod's
// command.xml has "H&K". Throws Error for any other markup, a missing or empty name, text after
// the root, a lone surrogate or a control character other than tab, return and line feed.
std::vector<std::pair<std::string, std::string>> read_strings(std::span<const std::byte> data);

// The language files the original loads, in its order, as its logfile.txt lists them after
// "Loading strings meta list...": supervobj.xml twice, and credits.xml, which no root holds.
inline constexpr std::string_view language_files[]{
    "infotexts.xml", "poi.xml", "portraits.xml", "fail.xml", "ingamehelp.xml", "objectives.xml", "hints.xml", "missiontitles.xml",
    "missiontips.xml", "mission.xml", "talk.xml", "supervobj.xml", "supervfail.xml", "supervresult.xml", "supervtut.xml", "tutorial.xml",
    "command.xml", "supervobj.xml", "credits.xml", "supervquest.xml", "quest.xml", "supervaward.xml", "events.xml", "supervevents.xml",
    "superveventsobj.xml", "mainmenu.xml", "gui.xml", "score.xml", "strings.xml", "voices.xml"};

struct GameStrings {
    std::map<std::string, std::string, std::less<>> texts;  // By name, compared with case.
    std::vector<std::string> files;                         // The logical files read, in order.

    // The text of a name, or null if no file defines it.
    const std::string* find(std::string_view name) const;
};

// Reads each of language_files as "mod:Lang/<language>/<file>" through the roots, so that a mod's
// file replaces the base file of that name whole, and skips a name no root holds. A name defined
// again, in the same file or a later one, takes the later text. Both are chosen without evidence
// (probe 52). Throws Error naming the file for one that does not read.
GameStrings load_game_strings(Roots roots, std::string_view language);
}
