#pragma once
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace content {
struct XmlElement {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<XmlElement> children;

    // The first attribute with this exact name, or null.
    const std::string* attribute(std::string_view attribute_name) const;
};

// Reads the root element of an XML file in UTF-16 with a byte-order mark, as the installed emitter
// files are, or in ASCII. Handles what those files hold: an XML declaration, elements, double-
// quoted attributes, and white space and comments between them. Throws Error for anything else,
// for text other than ASCII outside comments and for elements nested deeper than 16. With
// end_tags_after_root, end tags after the root are skipped: UI/Game/ingame_defs.xml closes a
// <dialog> after its <stylesheet>, and the original reads its defines.
XmlElement read_xml(std::span<const std::byte> data, bool end_tags_after_root = false);
}
