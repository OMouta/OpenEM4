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

struct GameStrings {
    std::map<std::string, std::string, std::less<>> texts;  // By name, compared with case.
    std::vector<std::string> files;                         // The logical files read, in order.

    // The text of a name, or null if no file defines it.
    const std::string* find(std::string_view name) const;
};

// Reads the language files Specs/metastrings.xml lists, in its order, a mod's list in place of
// Data's. Data names each of its 30 "lang:<file>", which is Lang/<language>/<file> of the last root,
// the installation; the installed mods name theirs "mod:Lang/en/<file>". So a language file in a mod
// without a list of its own is not read, as the original read none of such a mod's in the third probe
// run (inventory section 8). A name no root holds is skipped, as credits.xml. A string defined again,
// in the same file or a later one, takes the later text (chosen without evidence, probe 52). Without
// a list there are no strings. Throws Error naming the file for one that does not read.
GameStrings load_game_strings(Roots roots, std::string_view language);
}
