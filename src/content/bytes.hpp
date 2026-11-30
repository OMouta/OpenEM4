#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace content {
// Little-endian cursor over untrusted bytes. Every read is bounds-checked and throws Error.
class ByteReader {
public:
    // format names the file kind in error messages, for example "E4P".
    ByteReader(std::span<const std::byte> data, const char* format) : data_(data), format_(format) {}

    std::size_t remaining() const { return data_.size() - offset_; }
    [[noreturn]] void fail(const std::string& what) const;

    std::uint8_t u8();
    std::uint16_t u16();
    std::uint32_t u32();
    float f32();
    void skip(std::size_t bytes);
    // Moves back so that fail() reports the offset of a value just read.
    void back(std::size_t bytes) { offset_ -= bytes; }

    // A count of items that each occupy at least min_size bytes.
    std::uint32_t count(std::size_t min_size, const char* item);
    // A 32-bit length in UTF-16 units followed by that many units. Returns UTF-8.
    std::string utf16_string();
    // A 32-bit length in bytes followed by that many ASCII characters.
    std::string ascii_string();

private:
    std::span<const std::byte> data_;
    const char* format_;
    std::size_t offset_ = 0;
};
}
