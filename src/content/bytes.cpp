#include "content/bytes.hpp"
#include "content/error.hpp"
#include <bit>

namespace content {
namespace {
void append_utf8(std::string& out, char32_t code) {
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
}

void ByteReader::fail(const std::string& what) const {
    throw Error(std::string(format_) + " offset " + std::to_string(offset_) + ": " + what);
}

std::uint8_t ByteReader::u8() {
    if (remaining() < 1) fail("file ends inside a value");
    return std::to_integer<std::uint8_t>(data_[offset_++]);
}

std::uint16_t ByteReader::u16() {
    if (remaining() < 2) fail("file ends inside a value");
    const auto value = static_cast<std::uint16_t>(std::to_integer<unsigned>(data_[offset_]) |
                                                  (std::to_integer<unsigned>(data_[offset_ + 1]) << 8));
    offset_ += 2;
    return value;
}

std::uint32_t ByteReader::u32() {
    if (remaining() < 4) fail("file ends inside a value");
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data_[offset_ + i]) << (8 * i);
    offset_ += 4;
    return value;
}

float ByteReader::f32() { return std::bit_cast<float>(u32()); }

void ByteReader::skip(std::size_t bytes) {
    if (remaining() < bytes) fail("file ends " + std::to_string(bytes - remaining()) + " bytes early");
    offset_ += bytes;
}

std::uint32_t ByteReader::count(std::size_t min_size, const char* item) {
    const std::uint32_t value = u32();
    if (value > remaining() / min_size) {
        back(4);
        fail(std::to_string(value) + " " + item + " entries cannot fit in the remaining " +
             std::to_string(remaining() - 4) + " bytes");
    }
    return value;
}

std::string ByteReader::utf16_string() {
    const std::uint32_t units = count(2, "UTF-16 unit");
    std::string utf8;
    utf8.reserve(units);
    for (std::uint32_t i = 0; i < units; ++i) {
        char32_t code = u16();
        if (code >= 0xD800 && code <= 0xDBFF && i + 1 < units) {
            const char32_t low = u16();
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

std::string ByteReader::ascii_string() {
    const std::uint32_t length = count(1, "character");
    std::string text;
    text.reserve(length);
    for (std::uint32_t i = 0; i < length; ++i) {
        const std::uint8_t byte = u8();
        if (byte < 0x20 || byte > 0x7E) {
            back(1);
            fail("byte " + std::to_string(byte) + " in a string whose encoding beyond ASCII is not established");
        }
        text += static_cast<char>(byte);
    }
    return text;
}
}
