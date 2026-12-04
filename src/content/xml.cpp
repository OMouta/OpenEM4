#include "content/xml.hpp"
#include "content/error.hpp"
#include <cstdint>

namespace content {
namespace {
constexpr std::size_t max_depth = 16;
// Stands for a character above 127, which only a comment may hold: the freeplay parameter files'
// comments are German in Windows-1252.
constexpr char not_ascii = '\x01';

class Parser {
public:
    explicit Parser(std::string text) : text_(std::move(text)) {}

    XmlElement document(bool end_tags_after_root) {
        space();
        if (text_.compare(at_, 5, "<?xml") == 0) {
            const std::size_t end = text_.find("?>", at_);
            if (end == std::string::npos) fail("the XML declaration is not closed");
            at_ = end + 2;
            space();
        }
        XmlElement root = element(0);
        space();
        while (end_tags_after_root && text_.compare(at_, 2, "</") == 0) {
            at_ += 2;
            name();
            space();
            expect('>');
            space();
        }
        if (at_ != text_.size()) fail("text follows the root element");
        return root;
    }

private:
    [[noreturn]] void fail(const std::string& what) const { throw Error("XML at character " + std::to_string(at_) + ": " + what); }

    // White space and the comments between elements, which the freeplay parameter files hold.
    void space() {
        for (;;) {
            while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\r' || text_[at_] == '\n')) ++at_;
            if (text_.compare(at_, 4, "<!--") != 0) return;
            const std::size_t end = text_.find("-->", at_ + 4);
            if (end == std::string::npos) fail("a comment is not closed");
            at_ = end + 3;
        }
    }

    void expect(char c) {
        if (at_ >= text_.size() || text_[at_] != c) fail(std::string("expected '") + c + "'");
        ++at_;
    }

    std::string name() {
        const std::size_t start = at_;
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':')) break;
            ++at_;
        }
        if (at_ == start) fail("expected a name");
        return text_.substr(start, at_ - start);
    }

    XmlElement element(std::size_t depth) {
        if (depth >= max_depth) fail("elements nest deeper than " + std::to_string(max_depth));
        expect('<');
        XmlElement result{.name = name(), .attributes = {}, .children = {}};
        for (;;) {
            space();
            if (at_ < text_.size() && (text_[at_] == '/' || text_[at_] == '>')) break;
            std::string attribute = name();
            space();
            expect('=');
            space();
            expect('"');
            const std::size_t end = text_.find('"', at_);
            if (end == std::string::npos) fail("an attribute value is not closed");
            std::string value = text_.substr(at_, end - at_);
            if (value.find_first_of("<&") != std::string::npos) fail("attribute '" + attribute + "' holds markup, which is not supported");
            if (value.find(not_ascii) != std::string::npos) fail("attribute '" + attribute + "' holds text that is not ASCII, which is not supported");
            at_ = end + 1;
            result.attributes.emplace_back(std::move(attribute), std::move(value));
        }
        if (text_[at_] == '/') {
            ++at_;
            expect('>');
            return result;
        }
        ++at_;
        for (;;) {
            space();
            if (text_.compare(at_, 2, "</") == 0) break;
            if (at_ >= text_.size() || text_[at_] != '<') fail("element '" + result.name + "' holds text, which is not supported");
            if (text_.compare(at_, 2, "<!") == 0 || text_.compare(at_, 2, "<?") == 0) fail("declarations and processing instructions are not supported");
            result.children.push_back(element(depth + 1));
        }
        at_ += 2;
        if (name() != result.name) fail("element '" + result.name + "' is closed by another name");
        space();
        expect('>');
        return result;
    }

    std::string text_;
    std::size_t at_ = 0;
};
}

const std::string* XmlElement::attribute(std::string_view attribute_name) const {
    for (const auto& [key, value] : attributes) {
        if (key == attribute_name) return &value;
    }
    return nullptr;
}

XmlElement read_xml(std::span<const std::byte> data, bool end_tags_after_root) {
    std::string text;
    const bool utf16 = data.size() >= 2 && data[0] == std::byte{0xFF} && data[1] == std::byte{0xFE};
    if (utf16 && data.size() % 2 != 0) throw Error("UTF-16 XML has an odd number of bytes");
    text.reserve(utf16 ? data.size() / 2 : data.size());
    for (std::size_t i = utf16 ? 2 : 0; i < data.size(); i += utf16 ? 2 : 1) {
        const std::uint32_t unit = std::to_integer<std::uint32_t>(data[i]) | (utf16 ? std::to_integer<std::uint32_t>(data[i + 1]) << 8 : 0);
        if (unit == 0 || unit == static_cast<unsigned char>(not_ascii)) throw Error("XML character " + std::to_string(text.size()) + " is a control character, which is not supported");
        text.push_back(unit > 0x7F ? not_ascii : static_cast<char>(unit));
    }
    return Parser(std::move(text)).document(end_tags_after_root);
}
}
