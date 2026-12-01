#pragma once
#include <cstddef>
#include <span>
#include <vector>

namespace content {
// The container the base game and mods use for models, images and scripts: a 20-byte header, then
// one zlib stream. The payload's own signature tells what it holds, not the file's extension.
bool is_packed(std::span<const std::byte> data);

// The payload. Throws Error if the stream is damaged or does not inflate to exactly the size the
// header declares. With cut given, a stream that ends before that size returns what it holds and
// sets *cut.
std::vector<std::byte> inflate_packed(std::span<const std::byte> data, bool* cut = nullptr);
}
