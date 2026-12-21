#include "audio/formats.hpp"
#include "audio/decoder.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>

namespace audio {
namespace {
// miniaudio's allocations through operator new, so that the tests' heap counter sees them. A
// block keeps its size ahead of it, for reallocation.
constexpr std::size_t header = alignof(std::max_align_t);
void* allocate(std::size_t size, void*) {
    auto* block = static_cast<std::byte*>(::operator new(size + header, std::nothrow));
    if (!block) return nullptr;
    std::memcpy(block, &size, sizeof size);
    return block + header;
}
void release(void* memory, void*) {
    if (memory) ::operator delete(static_cast<std::byte*>(memory) - header);
}
void* reallocate(void* memory, std::size_t size, void* user) {
    if (!memory) return allocate(size, user);
    std::size_t old = 0;
    std::memcpy(&old, static_cast<std::byte*>(memory) - header, sizeof old);
    void* moved = allocate(size, user);
    if (!moved) return nullptr;
    std::memcpy(moved, memory, std::min(old, size));
    release(memory, user);
    return moved;
}

float number(const content::XmlElement& element, std::string_view name) {
    const std::string* text = element.attribute(name);
    if (!text) throw content::Error("<" + element.name + "> has no " + std::string(name));
    // std::from_chars for float is missing from Apple's libc++. strtof reads the C locale's
    // decimal point; the program never sets another locale.
    char* end = nullptr;
    const float value = std::strtof(text->c_str(), &end);
    if (text->empty() || end != text->c_str() + text->size() || !std::isfinite(value)) throw content::Error(std::string(name) + " '" + *text + "' is not a number");
    return value;
}

const std::string& text(const content::XmlElement& element, std::string_view name) {
    const std::string* text = element.attribute(name);
    if (!text) throw content::Error("<" + element.name + "> has no " + std::string(name));
    return *text;
}
}

void open_decoder(ma_decoder& decoder, std::span<const std::byte> data) {
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    config.allocationCallbacks = {nullptr, allocate, reallocate, release};
    if (ma_decoder_init_memory(data.data(), data.size(), &config, &decoder) != MA_SUCCESS) throw content::Error("not WAV, Ogg Vorbis or MPEG audio");
    ma_uint32 channels = 0, rate = 0;
    ma_decoder_get_data_format(&decoder, nullptr, &channels, &rate, nullptr, 0);
    if (channels < 1 || channels > 2 || rate < 8000 || rate > 96000) {
        ma_decoder_uninit(&decoder);
        throw content::Error(std::to_string(channels) + " channels at " + std::to_string(rate) + " Hz, not 1 or 2 at 8 to 96 kHz");
    }
}

std::vector<Soundtrack> read_soundtracks(std::span<const std::byte> data) {
    const content::XmlElement root = content::read_xml(data);
    if (root.name != "soundtracks") throw content::Error("the root is <" + root.name + ">, not <soundtracks>");
    std::vector<Soundtrack> soundtracks;
    for (const content::XmlElement& element : root.children) {
        if (element.name != "soundtrack") throw content::Error("<" + element.name + "> in <soundtracks>");
        Soundtrack& soundtrack = soundtracks.emplace_back(Soundtrack{.name = text(element, "name")});
        for (const content::XmlElement& music : element.children) {
            if (music.name != "music") throw content::Error("<" + music.name + "> in <soundtrack>");
            Piece& piece = soundtrack.pieces.emplace_back(
                Piece{.id = text(music, "id"), .file = text(music, "file"), .level = number(music, "level"), .next = text(music, "next")});
            for (const content::XmlElement& change : music.children) {
                if (change.name != "transition") throw content::Error("<" + change.name + "> in <music>");
                // One transition of Data's soundtrack 7 also has return="0.0", which nothing here
                // reads (what it does is not known, probe 42).
                const std::string& mode = text(change, "mode");
                if (mode != "start" && mode != "fade_sync") throw content::Error("transition mode '" + mode + "'");
                piece.transitions.push_back({number(change, "target"), mode == "fade_sync"});
            }
        }
    }
    return soundtracks;
}

std::vector<Voiced> read_voiced(std::span<const std::byte> data, std::string_view element) {
    // Data's comments are German, which read_xml does not take; any character beyond ASCII is
    // read as '?', so that a name or file holding one matches nothing.
    std::vector<std::byte> ascii(data.begin(), data.end());
    const bool utf16 = ascii.size() >= 2 && ascii[0] == std::byte{0xFF} && ascii[1] == std::byte{0xFE};
    for (std::size_t i = utf16 ? 2 : 0; i < ascii.size(); i += utf16 ? 2 : 1) {
        const bool wide = utf16 && i + 1 < ascii.size() && ascii[i + 1] != std::byte{0};
        if (wide || std::to_integer<unsigned>(ascii[i]) > 0x7F) {
            ascii[i] = std::byte{'?'};
            if (utf16 && i + 1 < ascii.size()) ascii[i + 1] = std::byte{0};
        }
    }
    const content::XmlElement root = content::read_xml(ascii);
    if (root.name != "xml") throw content::Error("the root is <" + root.name + ">, not <xml>");
    std::vector<Voiced> voiced;
    for (const content::XmlElement& entry : root.children) {
        if (entry.name != element) throw content::Error("<" + entry.name + "> in <xml>");
        Voiced& one = voiced.emplace_back(Voiced{.name = text(entry, "name")});
        for (const content::XmlElement& sample : entry.children) {
            if (sample.name != "sample") throw content::Error("<" + sample.name + "> in <" + entry.name + ">");
            one.files.push_back(text(sample, "file"));
        }
    }
    return voiced;
}

std::vector<std::byte> mpeg_audio(std::span<const std::byte> data) {
    const auto byte = [&](std::size_t at) {
        if (at >= data.size()) throw content::Error("the stream ends inside a header at byte " + std::to_string(data.size()));
        return std::to_integer<std::uint8_t>(data[at]);
    };
    std::vector<std::byte> audio;
    int stream = 0;  // The audio stream read, the first one met.
    std::size_t at = 0;
    while (at < data.size()) {
        if (byte(at) != 0 || byte(at + 1) != 0 || byte(at + 2) != 1) throw content::Error("no start code at byte " + std::to_string(at));
        const int code = byte(at + 3);
        if (code == 0xB9) break;  // The end code.
        if (code == 0xBA) {
            // An MPEG-1 pack header is 12 bytes; MPEG-2's begins 01 in the next byte.
            if ((byte(at + 4) & 0xF0) != 0x20) throw content::Error("an MPEG-2 pack header at byte " + std::to_string(at));
            at += 12;
            continue;
        }
        if (code < 0xBB) throw content::Error("start code " + std::to_string(code) + " at byte " + std::to_string(at));
        const std::size_t length = static_cast<std::size_t>(byte(at + 4)) << 8 | byte(at + 5);
        const std::size_t begin = at + 6, end = begin + length;
        if (end > data.size()) throw content::Error("a packet at byte " + std::to_string(at) + " runs past the end");
        at = end;
        if (code < 0xC0 || code > 0xDF || (stream != 0 && code != stream)) continue;  // System header, padding, video, others.
        stream = code;
        // An MPEG-1 packet header: stuffing bytes, a buffer size, and a time stamp or none. The
        // standard allows 16 stuffing bytes; SUPERV_D03_COMMENT2.mpg has more.
        std::size_t payload = begin;
        while (payload < end && byte(payload) == 0xFF) ++payload;
        if (payload < end && (byte(payload) & 0xC0) == 0x40) payload += 2;
        if (payload >= end) throw content::Error("an audio packet at byte " + std::to_string(begin) + " ends in its header");
        const int stamps = byte(payload) & 0xF0;
        payload += stamps == 0x20 ? 5 : stamps == 0x30 ? 10 : byte(payload) == 0x0F ? 1 : 0;
        if (payload == begin || payload > end) throw content::Error("an audio packet header at byte " + std::to_string(begin) + " is not MPEG-1's");
        audio.insert(audio.end(), data.begin() + static_cast<std::ptrdiff_t>(payload), data.begin() + static_cast<std::ptrdiff_t>(end));
    }
    if (stream == 0) throw content::Error("no audio stream");
    return audio;
}

Decoded decode(std::span<const std::byte> data, std::uint64_t max_frames) {
    ma_decoder decoder;
    open_decoder(decoder, data);
    Decoded decoded;
    ma_decoder_get_data_format(&decoder, nullptr, &decoded.channels, &decoded.sample_rate, nullptr, 0);
    float block[4096];
    const ma_uint64 block_frames = std::size(block) / decoded.channels;
    for (;;) {
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&decoder, block, block_frames, &read);
        if (decoded.samples.size() / decoded.channels + read > max_frames) {
            ma_decoder_uninit(&decoder);
            throw content::Error("longer than " + std::to_string(max_frames) + " frames");
        }
        decoded.samples.insert(decoded.samples.end(), block, block + read * decoded.channels);
        if (result != MA_SUCCESS || read < block_frames) break;
    }
    ma_decoder_uninit(&decoder);
    return decoded;
}
}

// stb_vorbis's malloc, realloc and free (miniaudio.c).
extern "C" void* openem4_vorbis_allocate(std::size_t size) { return audio::allocate(size, nullptr); }
extern "C" void* openem4_vorbis_reallocate(void* memory, std::size_t size) { return audio::reallocate(memory, size, nullptr); }
extern "C" void openem4_vorbis_release(void* memory) { audio::release(memory, nullptr); }
