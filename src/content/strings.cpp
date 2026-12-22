#include "content/strings.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <cstdint>

namespace content {
namespace {
void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) {
        out.push_back(static_cast<char>(code));
    } else if (code < 0x800) {
        out.push_back(static_cast<char>(0xC0 | code >> 6));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | code >> 12));
        out.push_back(static_cast<char>(0x80 | (code >> 6 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | code >> 18));
        out.push_back(static_cast<char>(0x80 | (code >> 12 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code >> 6 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

std::string utf16_to_utf8(std::span<const std::byte> data) {
    if (data.size() < 2 || data[0] != std::byte{0xFF} || data[1] != std::byte{0xFE}) throw Error("a language file must start with a UTF-16 little-endian byte-order mark");
    if (data.size() % 2 != 0) throw Error("UTF-16 text has an odd number of bytes");
    std::string out;
    out.reserve(data.size() / 2);
    const auto unit = [&](std::size_t i) { return std::to_integer<std::uint32_t>(data[i]) | std::to_integer<std::uint32_t>(data[i + 1]) << 8; };
    for (std::size_t i = 2; i < data.size(); i += 2) {
        std::uint32_t code = unit(i);
        if (code >= 0xD800 && code < 0xDC00) {
            const std::uint32_t low = i + 2 < data.size() ? unit(i + 2) : 0;
            if (low < 0xDC00 || low >= 0xE000) throw Error("UTF-16 character " + std::to_string(i / 2 - 1) + " is a lone surrogate");
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            i += 2;
        } else if (code >= 0xDC00 && code < 0xE000) {
            throw Error("UTF-16 character " + std::to_string(i / 2 - 1) + " is a lone surrogate");
        } else if (code < 0x20 && code != '\t' && code != '\r' && code != '\n') {
            throw Error("UTF-16 character " + std::to_string(i / 2 - 1) + " is a control character");
        }
        append_utf8(out, code);
    }
    return out;
}

class Parser {
public:
    explicit Parser(std::string text) : text_(std::move(text)) {}

    std::vector<std::pair<std::string, std::string>> document() {
        space();
        if (text_.compare(at_, 5, "<?xml") == 0) {
            const std::size_t end = text_.find("?>", at_);
            if (end == std::string::npos) fail("the XML declaration is not closed");
            at_ = end + 2;
            space();
        }
        literal("<strings");
        space();
        literal(">");
        std::vector<std::pair<std::string, std::string>> strings;
        for (;;) {
            space();
            if (text_.compare(at_, 10, "</strings>") == 0) break;
            strings.push_back(string());
        }
        at_ += 10;
        space();
        if (at_ != text_.size()) fail("text follows the root element");
        return strings;
    }

private:
    [[noreturn]] void fail(const std::string& what) const { throw Error("language file at character " + std::to_string(at_) + ": " + what); }

    void space() {
        for (;;) {
            while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\r' || text_[at_] == '\n')) ++at_;
            if (text_.compare(at_, 4, "<!--") != 0) return;
            const std::size_t end = text_.find("-->", at_ + 4);
            if (end == std::string::npos) fail("a comment is not closed");
            at_ = end + 3;
        }
    }

    void literal(std::string_view expected) {
        if (text_.compare(at_, expected.size(), expected) != 0) fail("expected '" + std::string(expected) + "'");
        at_ += expected.size();
    }

    // Text with its references replaced, up to the first '<' or end.
    std::string text(char stop) {
        std::string out;
        while (at_ < text_.size() && text_[at_] != '<' && text_[at_] != stop) {
            if (text_[at_] != '&') {
                out.push_back(text_[at_++]);
                continue;
            }
            const std::size_t semicolon = text_.find(';', at_);
            const std::string_view reference = semicolon == std::string::npos || semicolon - at_ > 10 ? std::string_view() : std::string_view(text_).substr(at_ + 1, semicolon - at_ - 1);
            std::uint32_t code = 0;
            if (reference == "amp") code = '&';
            else if (reference == "lt") code = '<';
            else if (reference == "gt") code = '>';
            else if (reference == "quot") code = '"';
            else if (reference == "apos") code = '\'';
            else if (reference.size() >= 2 && reference[0] == '#') {
                const bool hex = reference[1] == 'x' || reference[1] == 'X';
                const std::string_view digits = reference.substr(hex ? 2 : 1);
                if (digits.empty()) fail("a character reference has no digits");
                for (const char c : digits) {
                    std::uint32_t digit = 0;
                    if (c >= '0' && c <= '9') digit = static_cast<std::uint32_t>(c - '0');
                    else if (hex && c >= 'a' && c <= 'f') digit = static_cast<std::uint32_t>(c - 'a' + 10);
                    else if (hex && c >= 'A' && c <= 'F') digit = static_cast<std::uint32_t>(c - 'A' + 10);
                    else fail("a character reference has a digit that is not one");
                    code = code * (hex ? 16 : 10) + digit;
                    if (code > 0x10FFFF) fail("a character reference is above U+10FFFF");
                }
                if (code == 0 || (code >= 0xD800 && code < 0xE000)) fail("a character reference names no character");
            }
            if (code == 0) {
                // A bare '&', as LA Mod's "H&K".
                out.push_back(text_[at_++]);
                continue;
            }
            append_utf8(out, code);
            at_ = semicolon + 1;
        }
        return out;
    }

    std::pair<std::string, std::string> string() {
        literal("<string");
        space();
        literal("name");
        space();
        literal("=");
        space();
        literal("\"");
        std::string name = text('"');
        literal("\"");
        if (name.empty()) fail("a string has no name");
        space();
        literal(">");
        std::string value = text('<');
        if (text_.compare(at_, 9, "</string>") != 0) fail("the string '" + name + "' holds markup or is not closed");
        at_ += 9;
        return {std::move(name), std::move(value)};
    }

    std::string text_;
    std::size_t at_ = 0;
};
}

std::vector<std::pair<std::string, std::string>> read_strings(std::span<const std::byte> data) { return Parser(utf16_to_utf8(data)).document(); }

const std::string* GameStrings::find(std::string_view name) const {
    const auto found = texts.find(name);
    return found == texts.end() ? nullptr : &found->second;
}

GameStrings load_game_strings(Roots roots, std::string_view language) {
    GameStrings strings;
    constexpr std::string_view list = "mod:Specs/metastrings.xml", installed = "lang:";
    if (trace_logical(roots, list).selected.empty()) return strings;
    const XmlElement meta = read_logical(roots, list, [](const std::vector<std::byte>& data) { return read_xml(data); });
    for (const XmlElement& file : meta.children) {
        const std::string* listed = file.attribute("name");
        if (!listed) throw Error(std::string(list) + " lists a file without a name");
        const bool from_installation = listed->starts_with(installed);
        const Roots from = from_installation ? roots.last(1) : roots;
        const std::string logical = from_installation ? "mod:Lang/" + std::string(language) + "/" + listed->substr(installed.size()) : *listed;
        if (trace_logical(from, logical).selected.empty()) continue;
        for (auto& [name, text] : read_logical(from, logical, [](const std::vector<std::byte>& data) { return read_strings(data); })) {
            strings.texts.insert_or_assign(std::move(name), std::move(text));
        }
        strings.files.push_back(*listed);
    }
    return strings;
}
}
