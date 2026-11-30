#include "content/e4p.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <array>
#include <bit>

namespace content {
namespace {
constexpr std::size_t max_depth = 32;

class Reader {
public:
    explicit Reader(std::span<const std::byte> data) : data_(data) {}

    std::size_t remaining() const { return data_.size() - offset_; }

    [[noreturn]] void fail(const std::string& what) const {
        throw Error("E4P offset " + std::to_string(offset_) + ": " + what);
    }

    std::uint32_t u32() {
        if (remaining() < 4) fail("file ends inside a 32-bit value");
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            value |= std::to_integer<std::uint32_t>(data_[offset_ + i]) << (8 * i);
        }
        offset_ += 4;
        return value;
    }

    void marker() {
        if (const std::uint32_t value = u32(); value != 1) {
            offset_ -= 4;
            fail("expected marker 1, found " + std::to_string(value));
        }
    }

    // A count of items that each occupy at least min_size bytes.
    std::uint32_t count(std::size_t min_size, const char* item) {
        const std::uint32_t value = u32();
        if (value > remaining() / min_size) {
            fail(std::to_string(value) + " " + item + " entries cannot fit in the remaining " +
                 std::to_string(remaining()) + " bytes");
        }
        return value;
    }

    std::string string() {
        const std::uint32_t units = count(2, "UTF-16 unit");
        std::string utf8;
        utf8.reserve(units);
        for (std::uint32_t i = 0; i < units; ++i) {
            char32_t code = unit();
            if (code >= 0xD800 && code <= 0xDBFF && i + 1 < units) {
                const char32_t low = unit();
                ++i;
                if (low < 0xDC00 || low > 0xDFFF) fail("unpaired UTF-16 surrogate");
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            } else if (code >= 0xD800 && code <= 0xDFFF) {
                fail("unpaired UTF-16 surrogate");
            }
            append_utf8(utf8, code);
        }
        return utf8;
    }

    E4pElement element(std::size_t depth) {
        if (depth > max_depth) fail("elements nest deeper than " + std::to_string(max_depth));
        marker();
        E4pElement result;
        result.name = string();

        // The smallest element is a marker, an empty name and two zero counts.
        const std::uint32_t children = count(16, "child");
        result.children.reserve(children);
        for (std::uint32_t i = 0; i < children; ++i) result.children.push_back(element(depth + 1));

        // The smallest attribute is an empty name, a type and a four-byte value.
        const std::uint32_t attributes = count(12, "attribute");
        result.attributes.reserve(attributes);
        for (std::uint32_t i = 0; i < attributes; ++i) {
            E4pAttribute attribute;
            attribute.name = string();
            switch (const std::uint32_t type = u32()) {
            case 1: attribute.value = std::bit_cast<std::int32_t>(u32()); break;
            case 2: attribute.value = std::bit_cast<float>(u32()); break;
            case 4: attribute.value = string(); break;
            default:
                offset_ -= 4;
                fail("attribute '" + attribute.name + "' has unsupported type " + std::to_string(type));
            }
            result.attributes.push_back(std::move(attribute));
        }
        return result;
    }

private:
    char32_t unit() {
        const auto low = std::to_integer<char32_t>(data_[offset_]);
        const auto high = std::to_integer<char32_t>(data_[offset_ + 1]);
        offset_ += 2;
        return low | (high << 8);
    }

    static void append_utf8(std::string& out, char32_t code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    std::span<const std::byte> data_;
    std::size_t offset_ = 0;
};
}

const E4pValue* E4pElement::attribute(std::string_view attribute_name) const {
    for (const E4pAttribute& candidate : attributes) {
        if (candidate.name == attribute_name) return &candidate.value;
    }
    return nullptr;
}

E4pFile read_e4p(std::span<const std::byte> data) {
    // Two base-game person prototypes are UTF-16 XML text under the same extension.
    constexpr std::array xml_start{std::byte{0xFF}, std::byte{0xFE}, std::byte{'<'}, std::byte{0}};
    if (data.size() >= xml_start.size() && std::equal(xml_start.begin(), xml_start.end(), data.begin())) {
        throw Error("E4P is XML text, only the binary form is supported");
    }
    Reader reader(data);
    E4pFile file;
    file.path = reader.string();
    reader.marker();
    file.root = reader.element(0);
    if (reader.remaining() != 0) {
        reader.fail(std::to_string(reader.remaining()) + " bytes follow the root element");
    }
    return file;
}
}
