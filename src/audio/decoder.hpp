#pragma once
#include <miniaudio.h>
#include <cstddef>
#include <span>

namespace audio {
// Opens decoder over data, which must outlive it, giving float samples in the file's own channels
// and rate; miniaudio picks WAV, Ogg Vorbis or MPEG audio by the bytes. Its allocations go through
// operator new. Throws content::Error for bytes it cannot read and for other than 1 or 2 channels
// or rates outside 8 to 96 kHz.
void open_decoder(ma_decoder& decoder, std::span<const std::byte> data);
}
