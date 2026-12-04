#include "content/font.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <string>

namespace content {
const Glyph* FontDef::find(std::uint32_t code) const {
    for (const std::uint32_t wanted : {code, 0u}) {
        const auto found = std::ranges::lower_bound(glyphs, wanted, {}, &Glyph::code);
        if (found != glyphs.end() && found->code == wanted) return &*found;
    }
    return nullptr;
}

FontDef read_font_def(std::span<const std::byte> data) {
    constexpr std::size_t record = 10;
    if (data.empty() || data.size() % record != 0) throw Error("a font definition of " + std::to_string(data.size()) + " bytes is not a whole number of 10-byte glyphs");
    // At most one record per 16-bit code, so the size bounds what is allocated.
    if (data.size() / record > 65536) throw Error("a font definition holds more glyphs than there are codes");
    const auto u16 = [&](std::size_t at) { return static_cast<std::uint16_t>(std::to_integer<unsigned>(data[at]) | std::to_integer<unsigned>(data[at + 1]) << 8); };
    FontDef font;
    font.glyphs.reserve(data.size() / record);
    for (std::size_t at = 0; at < data.size(); at += record) {
        const Glyph glyph{u16(at), u16(at + 2), u16(at + 4), u16(at + 6), u16(at + 8)};
        const std::string where = "glyph " + std::to_string(at / record) + " (code " + std::to_string(glyph.code) + ")";
        if (!font.glyphs.empty() && glyph.code <= font.glyphs.back().code) throw Error(where + " does not follow a lower code");
        if (glyph.right < glyph.left || glyph.bottom < glyph.top) throw Error(where + " ends before it starts");
        font.glyphs.push_back(glyph);
    }
    return font;
}
}
