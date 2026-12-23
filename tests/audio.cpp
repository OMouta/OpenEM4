#include "audio/formats.hpp"
#include "audio/player.hpp"
#include "content/e4m.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "game/session.hpp"
#include "heap.hpp"
#include "mission01.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace {
std::vector<std::byte> bytes_of(std::string_view text) {
    const auto* data = reinterpret_cast<const std::byte*>(text.data());
    return {data, data + text.size()};
}

void put16(std::vector<std::byte>& out, std::uint32_t value) {
    for (int i = 0; i < 2; ++i) out.push_back(static_cast<std::byte>(value >> (8 * i)));
}
void put32(std::vector<std::byte>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::byte>(value >> (8 * i)));
}
void put(std::vector<std::byte>& out, std::string_view text) {
    for (const char c : text) out.push_back(static_cast<std::byte>(c));
}

// A 16-bit PCM WAV of a cosine at the amplitude given, mono: its first sample is the amplitude.
std::vector<std::byte> wav(std::uint32_t rate, std::uint32_t frames, float amplitude, float hertz = 441) {
    std::vector<std::byte> out;
    put(out, "RIFF");
    put32(out, 36 + frames * 2);
    put(out, "WAVEfmt ");
    put32(out, 16);
    put16(out, 1);
    put16(out, 1);
    put32(out, rate);
    put32(out, rate * 2);
    put16(out, 2);
    put16(out, 16);
    put(out, "data");
    put32(out, frames * 2);
    for (std::uint32_t i = 0; i < frames; ++i) {
        const double value = amplitude * std::cos(2 * std::numbers::pi * hertz * i / rate);
        put16(out, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(value * 32767))));
    }
    return out;
}

// An MPEG-1 program stream as the supervisor's comments are, with a pack header, a system header,
// a video packet and the given number of MPEG-1 Layer II frames, 32 kHz mono at 64 kbit/s, in
// audio packets of two frames each. Every frame allocates no bits, so it decodes to 1,152 frames
// of silence.
std::vector<std::byte> comment_stream(int frames) {
    std::vector<std::byte> frame(288);
    frame[0] = std::byte{0xFF}, frame[1] = std::byte{0xFD}, frame[2] = std::byte{0x48}, frame[3] = std::byte{0xC0};
    std::vector<std::byte> out;
    const auto start = [&](int code) {
        for (const int b : {0, 0, 1, code}) out.push_back(static_cast<std::byte>(b));
    };
    start(0xBA);
    for (const int b : {0x21, 0x00, 0x01, 0x00, 0x01, 0x80, 0x15, 0x19}) out.push_back(static_cast<std::byte>(b));
    start(0xBB);
    for (const int b : {0x00, 0x06, 0x80, 0x15, 0x19, 0x04, 0xE1, 0xFF}) out.push_back(static_cast<std::byte>(b));
    start(0xE0);
    for (const int b : {0x00, 0x04, 0x0F, 0xAB, 0xCD, 0xEF}) out.push_back(static_cast<std::byte>(b));
    for (int i = 0; i < frames; i += 2) {
        const int count = std::min(2, frames - i);
        start(0xC0);
        const std::uint32_t length = 2 + 5 + 288 * count;  // Buffer size, a time stamp, the frames.
        out.push_back(static_cast<std::byte>(length >> 8));
        out.push_back(static_cast<std::byte>(length & 0xFF));
        for (const int b : {0x40, 0x20, 0x21, 0x00, 0x01, 0x00, 0x01}) out.push_back(static_cast<std::byte>(b));
        for (int k = 0; k < count; ++k) out.insert(out.end(), frame.begin(), frame.end());
    }
    start(0xBE);
    for (const int b : {0x00, 0x02, 0xFF, 0xFF}) out.push_back(static_cast<std::byte>(b));
    start(0xB9);
    return out;
}

// An Ogg Vorbis stream, mono at 8 kHz, as the Vorbis I specification lays it out: the
// identification header alone on the first page, the comment and setup headers on the second, and
// the given number of audio packets on the last. The setup holds the least a decoder takes: one
// codebook of two one-bit entries, a floor 1 without partitions, a residue 0 that covers nothing,
// one mapping and one mode of 256-sample blocks. Each audio packet is one zero byte, a floor that
// is not used, so every block after the first gives 128 samples of silence.
std::vector<std::byte> vorbis_stream(int packets) {
    // Vorbis packs fields from the least significant bit of each byte.
    struct Bits {
        std::vector<std::uint8_t> bytes;
        int used = 8;
        void put(std::uint32_t value, int count) {
            for (int i = 0; i < count; ++i) {
                if (used == 8) bytes.push_back(0), used = 0;
                bytes.back() |= static_cast<std::uint8_t>(((value >> i) & 1) << used++);
            }
        }
        void put(std::string_view text) {
            for (const char c : text) put(static_cast<std::uint8_t>(c), 8);
        }
    };
    Bits identification;
    identification.put(1, 8), identification.put("vorbis"), identification.put(0, 32), identification.put(1, 8), identification.put(8000, 32);
    identification.put(0, 32), identification.put(0, 32), identification.put(0, 32), identification.put(8, 4), identification.put(8, 4), identification.put(1, 8);
    Bits comment;
    comment.put(3, 8), comment.put("vorbis"), comment.put(4, 32), comment.put("test"), comment.put(0, 32), comment.put(1, 8);
    Bits setup;
    setup.put(5, 8), setup.put("vorbis"), setup.put(0, 8);
    setup.put("BCV"), setup.put(1, 16), setup.put(2, 24), setup.put(0, 1), setup.put(0, 1), setup.put(0, 5), setup.put(0, 5), setup.put(0, 4);
    setup.put(0, 6), setup.put(0, 16);                                                 // One time domain transform, 0.
    setup.put(0, 6), setup.put(1, 16), setup.put(0, 5), setup.put(0, 2), setup.put(7, 4);  // Floor 1 from 0 to 128.
    setup.put(0, 6), setup.put(0, 16), setup.put(0, 24), setup.put(0, 24), setup.put(0, 24), setup.put(0, 6), setup.put(0, 8), setup.put(0, 3), setup.put(0, 1);
    setup.put(0, 6), setup.put(0, 16), setup.put(0, 1), setup.put(0, 1), setup.put(0, 2), setup.put(0, 8), setup.put(0, 8), setup.put(0, 8);
    setup.put(0, 6), setup.put(0, 1), setup.put(0, 16), setup.put(0, 16), setup.put(0, 8), setup.put(1, 1);

    std::vector<std::byte> out;
    std::uint32_t sequence = 0;
    const auto page = [&](std::uint8_t flags, std::uint64_t granule, const std::vector<std::vector<std::uint8_t>>& contents) {
        const std::size_t start = out.size();
        put(out, "OggS");
        out.push_back(std::byte{0});
        out.push_back(static_cast<std::byte>(flags));
        put32(out, static_cast<std::uint32_t>(granule)), put32(out, static_cast<std::uint32_t>(granule >> 32));
        put32(out, 1), put32(out, sequence++), put32(out, 0);
        std::vector<std::uint8_t> lacing;
        for (const std::vector<std::uint8_t>& packet : contents) {
            std::size_t left = packet.size();
            for (; left >= 255; left -= 255) lacing.push_back(255);
            lacing.push_back(static_cast<std::uint8_t>(left));
        }
        out.push_back(static_cast<std::byte>(lacing.size()));
        for (const std::uint8_t value : lacing) out.push_back(static_cast<std::byte>(value));
        for (const std::vector<std::uint8_t>& packet : contents) {
            for (const std::uint8_t value : packet) out.push_back(static_cast<std::byte>(value));
        }
        // The page's CRC-32, of polynomial 0x04C11DB7 from the most significant bit, with its own
        // field 0.
        std::uint32_t crc = 0;
        for (std::size_t i = start; i < out.size(); ++i) {
            crc ^= std::to_integer<std::uint32_t>(out[i]) << 24;
            for (int bit = 0; bit < 8; ++bit) crc = crc & 0x80000000u ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
        }
        for (int i = 0; i < 4; ++i) out[start + 22 + i] = static_cast<std::byte>(crc >> (8 * i));
    };
    page(2, 0, {identification.bytes});
    page(0, 0, {comment.bytes, setup.bytes});
    page(4, static_cast<std::uint64_t>(packets - 1) * 128, std::vector<std::vector<std::uint8_t>>(static_cast<std::size_t>(packets), {0}));
    return out;
}

constexpr std::string_view soundtracks_text = R"(<soundtracks>
	<soundtrack name="1">
		<music id = "0" file="mod:Audio/Soundtracks/calm.wav" level="0.0" next="0">
			<transition target="0.1" mode="start" />
			<transition target="0.5" mode="fade_sync" />
		</music>
		<music id = "1" file="mod:Audio/Soundtracks/alarm.wav" level="0.1" next="prev">
		</music>
		<music id = "2" file="mod:Audio/Soundtracks/low.wav" level="0.5" next="stop">
			<transition target="0.1" mode="start" />
		</music>
	</soundtrack>
</soundtracks>
)";

// The layout of Data's Specs/audiocommands.xml and Specs/audioscreams.xml, which are UTF-16.
constexpr std::string_view answers_text = R"(<xml>
	<command name="Walk" comment="Aktion für die Tests">
		<sample file="yes01.wav"/>
		<sample file="yes02.wav"/>
	</command>
	<command name="Select" comment="">
		<sample file="here.wav"/>
	</command>
	<command name="Spawn" comment=""><sample file="sent.wav"/></command>
	<command name="VehicleArrived" comment=""><sample file="arrived.wav"/></command>
</xml>
)";
constexpr std::string_view screams_text = R"(<xml>
	<reason name="injured"><sample file="injured01.wav"/></reason>
	<reason name="death"><sample file="death01.wav"/></reason>
	<reason name="treated"><sample file="treated01.wav"/></reason>
	<reason name="carried"><sample file="carried01.wav"/></reason>
	<reason name="flee"><sample file="flee01.wav"/></reason>
</xml>
)";

std::vector<std::byte> utf16(std::string_view text) {
    std::vector<std::byte> out{std::byte{0xFF}, std::byte{0xFE}};
    for (const char c : text) out.insert(out.end(), {static_cast<std::byte>(c), std::byte{0}});
    return out;
}

// A person's prototype file holding only its Gender, Voice and Role, in the layout tests/game.cpp
// writes; Role 2, a squad member, makes it selectable.
std::vector<std::byte> person_file(std::string_view logical, std::int32_t gender, std::int32_t voice, std::int32_t role) {
    std::vector<std::byte> out;
    const auto text = [&](std::string_view value) {
        put32(out, static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out.insert(out.end(), {static_cast<std::byte>(c), std::byte{0}});
    };
    text(logical);
    put32(out, 1);
    put32(out, 1);
    text("Prototype");
    put32(out, 0);
    put32(out, 3);
    for (const auto& [name, value] : {std::pair{"Gender", gender}, std::pair{"Voice", voice}, std::pair{"Role", role}}) {
        text(name);
        put32(out, 1);
        put32(out, static_cast<std::uint32_t>(value));
    }
    return out;
}

struct Root {
    std::filesystem::path path;
    explicit Root(std::string_view name) : path(std::filesystem::temp_directory_path() / name) { std::filesystem::remove_all(path); }
    ~Root() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    void write(std::string_view name, std::span<const std::byte> data) const {
        const std::filesystem::path file = path / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
};

constexpr std::uint32_t rate = 44100;
constexpr std::uint32_t frames_per_tick = rate / 20;  // 50 ms.

// The root's sounds: tones of a second at 0.5, music pieces of 2 s at different amplitudes, and a
// comment of 0.36 s.
void prepare_sounds(const Root& root) {
    root.write("Audio/FX/beep.wav", wav(rate, rate, 0.5f));
    root.write("Audio/FX/loop.wav", wav(rate, rate / 10, 0.5f));
    root.write("Audio/Soundtracks/soundtracks.xml", bytes_of(soundtracks_text));
    root.write("Audio/Soundtracks/calm.wav", wav(rate, 2 * rate, 0.1f));
    root.write("Audio/Soundtracks/alarm.wav", wav(rate, 2 * rate, 0.8f));
    root.write("Audio/Soundtracks/low.wav", wav(rate, 2 * rate, 0.3f));
    root.write("Lang/en/Supervisor/HELLO.mpg", comment_stream(10));
    root.write("Lang/en/Supervisor/AGAIN.mpg", comment_stream(4));
}

// A prototype file of nothing but its TaskType, an ambulance's: only squad vehicles have blue
// lights to switch.
std::vector<std::byte> ambulance() {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    text("mod:Prototypes/van.e4p");
    u32(1);
    u32(1);
    text("Prototype");
    u32(0);
    u32(1);
    text("TaskType");
    u32(1);
    u32(24);
    return bytes_of(out);
}

game::Presented called(std::string call, std::vector<std::variant<std::monostate, bool, std::int32_t, float, std::string, game::Vec3>> arguments,
                       std::int32_t result = 0) {
    return {.ms = 0, .call = std::move(call), .arguments = std::move(arguments), .result = result};
}

// Mixes ticks of 50 ms and returns them, interleaved stereo.
std::vector<float> mix(audio::Player& player, int ticks) {
    std::vector<float> out(static_cast<std::size_t>(ticks) * frames_per_tick * 2);
    for (int i = 0; i < ticks; ++i) player.render(std::span(out).subspan(static_cast<std::size_t>(i) * frames_per_tick * 2, frames_per_tick * 2));
    return out;
}

// The root mean square of one channel of frames [from, to).
float rms(const std::vector<float>& mixed, std::size_t from, std::size_t to, int channel = 0) {
    double sum = 0;
    for (std::size_t i = from; i < to; ++i) sum += mixed[2 * i + channel] * mixed[2 * i + channel];
    return static_cast<float>(std::sqrt(sum / static_cast<double>(to - from)));
}

std::size_t first_sound(const std::vector<float>& mixed) {
    std::size_t i = 0;
    while (i < mixed.size() / 2 && mixed[2 * i] == 0 && mixed[2 * i + 1] == 0) ++i;
    return i;
}
}

TEST_CASE("Authored sound files decode: a WAV, a comment's MPEG-1 Layer II audio, Ogg Vorbis and a soundtracks list") {
    const audio::Decoded tone = audio::decode(wav(22050, 2205, 0.5f), 1 << 20);
    CHECK(tone.channels == 1);
    CHECK(tone.sample_rate == 22050);
    REQUIRE(tone.samples.size() == 2205);
    CHECK(std::abs(*std::ranges::max_element(tone.samples) - 0.5f) < 0.01f);

    const std::vector<std::byte> stream = comment_stream(10);
    const std::vector<std::byte> frames = audio::mpeg_audio(stream);
    CHECK(frames.size() == 10 * 288);
    const audio::Decoded comment = audio::decode(frames, 1 << 20);
    CHECK(comment.channels == 1);
    CHECK(comment.sample_rate == 32000);
    CHECK(comment.samples.size() == 10 * 1152);
    CHECK(std::ranges::all_of(comment.samples, [](float s) { return s == 0; }));

    // Ogg Vorbis, as the soundtracks are: after the first block, each gives 128 samples.
    const audio::Decoded music = audio::decode(vorbis_stream(9), 1 << 20);
    CHECK(music.channels == 1);
    CHECK(music.sample_rate == 8000);
    CHECK(music.samples.size() == 8 * 128);
    CHECK(std::ranges::all_of(music.samples, [](float s) { return s == 0; }));

    const std::vector<audio::Soundtrack> soundtracks = audio::read_soundtracks(bytes_of(soundtracks_text));
    REQUIRE(soundtracks.size() == 1);
    const std::vector<audio::Piece>& pieces = soundtracks[0].pieces;
    REQUIRE(pieces.size() == 3);
    CHECK(pieces[0].file == "mod:Audio/Soundtracks/calm.wav");
    CHECK(pieces[0].next == "0");
    CHECK(pieces[1].next == "prev");
    CHECK(pieces[2].level == 0.5f);
    REQUIRE(pieces[0].transitions.size() == 2);
    CHECK_FALSE(pieces[0].transitions[0].sync);
    CHECK(pieces[0].transitions[1].sync);

    CHECK_THROWS_AS(audio::decode(bytes_of("RIFF....WAVEjunk"), 1 << 20), content::Error);
    CHECK_THROWS_AS(audio::decode(wav(22050, 2205, 0.5f), 1000), content::Error);
    CHECK_THROWS_AS(audio::mpeg_audio(bytes_of(std::string_view("\0\0\1\xBA\x44\0\0\0\0\0\0\0\0\0", 14))), content::Error);
}

TEST_CASE("Sound readers fail with content::Error within a heap bound on truncated and corrupted fixtures") {
    // The decoder's state, MPEG audio's above all, is a fixed amount; what a file decodes to is
    // bounded by the caller's frames.
    constexpr std::size_t decoder_heap = 96 * 1024;
    const std::vector<std::byte> tone = wav(8000, 200, 0.5f);
    CHECK(sweep(tone, decoder_heap + 8 * tone.size(), [](std::span<const std::byte> data) { audio::decode(data, 4096); }) == "");
    const std::vector<std::byte> stream = comment_stream(4);
    CHECK(sweep(stream, heap_for(stream, 2), [](std::span<const std::byte> data) { audio::mpeg_audio(data); }) == "");
    const std::vector<std::byte> frames = audio::mpeg_audio(stream);
    CHECK(sweep(frames, decoder_heap + 8 * 4096, [](std::span<const std::byte> data) { audio::decode(data, 4096); }) == "");
    // Ogg Vorbis is cut short only: stb_vorbis allocates what its headers' sizes ask for before it
    // reads that much, and one byte of the comment header changed asks for 134 MB.
    const std::vector<std::byte> music = vorbis_stream(4);
    std::size_t most = 0;
    for (std::size_t size = 0; size <= music.size(); ++size) {
        most = std::max(most, peak_heap([&] {
            try {
                audio::decode(std::span(music).first(size), 4096);
            } catch (const content::Error&) {
            }
        }));
    }
    CHECK(most <= decoder_heap + 8 * 4096);
    CHECK(sweep(bytes_of(soundtracks_text), heap_for(bytes_of(soundtracks_text), 64), [](std::span<const std::byte> data) { audio::read_soundtracks(data); }) == "");
    const std::vector<std::byte> answers = utf16(answers_text);
    CHECK(sweep(answers, heap_for(answers, 64), [](std::span<const std::byte> data) { audio::read_voiced(data, "command"); }) == "");
}

TEST_CASE("Authored lists of the units' answers and the screams read back, and other lists fail with content::Error") {
    const std::vector<audio::Voiced> answers = audio::read_voiced(utf16(answers_text), "command");
    REQUIRE(answers.size() == 4);
    CHECK(answers[0].name == "Walk");
    CHECK(answers[0].files == std::vector<std::string>{"yes01.wav", "yes02.wav"});
    CHECK(answers[3].files == std::vector<std::string>{"arrived.wav"});
    const std::vector<audio::Voiced> screams = audio::read_voiced(bytes_of(screams_text), "reason");
    REQUIRE(screams.size() == 5);
    CHECK(screams[1].name == "death");
    CHECK_THROWS_AS(audio::read_voiced(bytes_of(screams_text), "command"), content::Error);
    CHECK_THROWS_AS(audio::read_voiced(bytes_of("<xml><command name=\"Walk\"><take file=\"a.wav\"/></command></xml>"), "command"), content::Error);
    CHECK_THROWS_AS(audio::read_voiced(bytes_of("<xml><command><sample file=\"a.wav\"/></command></xml>"), "command"), content::Error);
    CHECK_THROWS_AS(audio::read_voiced(bytes_of(soundtracks_text), "command"), content::Error);
}

TEST_CASE("A sample a mission plays starts at its call's simulated time, and a session keeps its presentation calls until it unloads") {
    const Root root("openem4-audio-mission");
    prepare_sounds(root);
    root.write("Scripts/Game/Mission/beep.script", bytes_of(R"(
object Beep : MissionScript
{
	Beep() {}
	void Start() { Mission::StartSingleTimer("Beep", 1.f); }
	void OnTimer(const char *timer, float time) { Audio::PlaySample("mod:Audio/FX/beep.wav"); }
	void Update() {}
};
)"));
    game::Session session({root.path}, content::E4mMap{}, "none");
    session.load_mission("mod:Scripts/Game/Mission/beep.script");
    audio::Player player({root.path});
    std::vector<float> mixed(2 * 2 * rate);
    for (std::size_t tick = 0; tick < 40; ++tick) {
        session.run_until(static_cast<std::int64_t>(tick) * 50);
        player.pump(session);
        player.render(std::span(mixed).subspan(tick * frames_per_tick * 2, frames_per_tick * 2));
    }
    REQUIRE(session.presented().size() == 1);
    const game::Presented& call = session.presented()[0];
    CHECK(call.ms == 1000);
    CHECK(call.call == "Audio::PlaySample");
    CHECK(std::get<std::string>(call.arguments.at(0)) == "mod:Audio/FX/beep.wav");
    CHECK_FALSE(call.object);
    // The first frame of the 1.000 s tick, and not one before.
    REQUIRE(player.started().size() == 1);
    CHECK(player.started()[0].frame == rate);
    CHECK(first_sound(mixed) == rate);
    CHECK(rms(mixed, rate, 2 * rate) > 0.3f);
    CHECK(player.diagnostics().empty());
    session.unload_world();
    CHECK(session.presented().empty());
}

TEST_CASE("After load_map, a session resumed from a save with its world's generation is heard from its first call") {
    const Root root("openem4-audio-resume");
    prepare_sounds(root);
    root.write("Scripts/Game/Mission/beep.script", bytes_of(R"(
object Beep : MissionScript
{
	Beep() {}
	void Start() { Mission::StartSingleTimer("Beep", 1.f); }
	void OnTimer(const char *timer, float time) { Audio::PlaySample("mod:Audio/FX/beep.wav"); }
	void Update() {}
};
)"));
    game::Session session({root.path}, content::E4mMap{}, "none");
    session.load_mission("mod:Scripts/Game/Mission/beep.script");
    audio::Player player({root.path});
    const auto play_to = [&](game::Session& played, std::int64_t ms) {
        for (std::int64_t at = played.world().now_ms + 50; at <= ms; at += 50) {
            played.run_until(at);
            player.pump(played);
        }
    };
    play_to(session, 500);
    const std::string saved = session.save();
    play_to(session, 2000);
    REQUIRE(player.started().size() == 1);
    // The beep was heard after the save, so it is heard again from it.
    const std::unique_ptr<game::Session> resumed = game::Session::resume({root.path}, content::E4mMap{}, "none", saved, "beep save");
    REQUIRE(resumed->generation() == session.generation());
    player.load_map(content::E4mMap{});
    play_to(*resumed, 2000);
    REQUIRE(player.started().size() == 2);
    CHECK(player.started()[1].file == player.started()[0].file);
    CHECK(player.diagnostics().empty());
}

TEST_CASE("Music follows the soundtrack's levels: a transition starts or fades into its piece, a level without one waits, and pieces end as their next says") {
    const Root root("openem4-audio-music");
    prepare_sounds(root);
    audio::Player player({root.path});
    const auto piece = [&] { return player.started().back().file; };
    player.apply(called("Audio::PlaySoundtrack", {"1"}));
    CHECK(piece() == "mod:Audio/Soundtracks/calm.wav");
    std::vector<float> mixed = mix(player, 10);
    CHECK(std::abs(rms(mixed, 0, 10 * frames_per_tick) - 0.1f / std::sqrt(2.f)) < 0.01f);
    // calm lists 0.1 with "start": alarm starts at once. It ends after 2 s and its next, "prev",
    // takes the music back to calm.
    player.apply(called("Audio::SetMusicLevel", {0.1f}));
    CHECK(piece() == "mod:Audio/Soundtracks/alarm.wav");
    CHECK(player.started().back().frame == 10 * frames_per_tick);
    mixed = mix(player, 10);
    CHECK(std::abs(rms(mixed, 0, 10 * frames_per_tick) - 0.8f / std::sqrt(2.f)) < 0.02f);
    mix(player, 31);
    CHECK(piece() == "mod:Audio/Soundtracks/calm.wav");
    CHECK(player.started().back().frame - 10 * frames_per_tick >= 2 * rate);
    CHECK(player.started().back().frame - 10 * frames_per_tick <= 2 * rate + frames_per_tick);
    // 0.5 fades into low at the time calm had reached; low ends after its 2 s in all and stops.
    player.apply(called("Audio::SetMusicLevel", {0.5f}));
    CHECK(piece() == "mod:Audio/Soundtracks/low.wav");
    mix(player, 60);
    CHECK(player.playing() == 0);
    // A level with no soundtrack playing, or with no piece, is a diagnostic.
    player.apply(called("Audio::SetMusicLevel", {0.9f}));
    CHECK(player.diagnostics().back() == "music level 0.900000 with no soundtrack playing");
    player.apply(called("Audio::PlaySoundtrack", {"1", 0.5f}));
    CHECK(piece() == "mod:Audio/Soundtracks/low.wav");
    player.apply(called("Audio::SetMusicLevel", {0.9f}));
    CHECK(player.diagnostics().back() == "soundtrack '1' has no piece for level 0.900000");
    // low lists no transition to 0.0: calm waits for low to end, 2 s after it started.
    const std::uint64_t low_started = player.started().back().frame;
    player.apply(called("Audio::SetMusicLevel", {0.0f}));
    CHECK(piece() == "mod:Audio/Soundtracks/low.wav");
    mix(player, 41);
    CHECK(piece() == "mod:Audio/Soundtracks/calm.wav");
    CHECK(player.started().back().frame - low_started <= 2 * rate + frames_per_tick);
    CHECK(player.started().back().frame - low_started >= 2 * rate);
}

TEST_CASE("A loop plays until it is stopped or its object is deleted, and a missing file is a diagnostic") {
    const Root root("openem4-audio-loops");
    prepare_sounds(root);
    game::World world;
    const game::Entity car = game::spawn(world, {.kind = game::Kind::vehicle, .map_id = 1, .name = "car"}, {100, 0, 0}, {});
    audio::Player player({root.path});
    player.apply(called("Audio::PlaySample3D", {"mod:Audio/FX/loop.wav", game::Vec3{0, 0, 0}, true}, 1));
    player.apply(called("Audio::PlaySample3D", {"mod:Audio/FX/loop.wav", game::Vec3{0, 0, 0}, true}, 2));
    game::Presented attach = called("GameObject::AttachSound", {std::int32_t{2}});
    attach.object = car;
    player.apply(attach);
    // A tenth of a second repeats for a second and more.
    mix(player, 30);
    CHECK(player.playing() == 2);
    player.apply(called("Audio::StopSample", {std::int32_t{1}}));
    CHECK(player.playing() == 1);
    player.follow(world);
    CHECK(player.playing() == 1);
    game::remove_object(world, car);
    player.follow(world);
    CHECK(player.playing() == 0);
    CHECK(rms(mix(player, 2), 0, 2 * frames_per_tick) == 0);

    player.apply(called("Audio::PlaySample", {"mod:Audio/FX/none.wav"}));
    CHECK(player.playing() == 0);
    CHECK(player.diagnostics() == std::vector<std::string>{"'mod:Audio/FX/none.wav' not found (tried Audio/FX/none.wav in root 0)"});
    root.write("Audio/FX/bad.wav", bytes_of(std::string_view("RIFF\x10\0\0\0WAVEjunk", 16)));
    player.apply(called("Audio::PlaySample", {"mod:Audio/FX/bad.wav"}));
    CHECK(player.diagnostics().back() == "mod:Audio/FX/bad.wav in root 0: not WAV, Ogg Vorbis or MPEG audio");
    player.apply(called("Audio::PlaySample3D", {"mod:Audio/FX/beep.wav"}));
    CHECK(player.diagnostics().back() == "Audio::PlaySample3D: argument 2 is not a Vector");
    CHECK(player.playing() == 0);
}

namespace {
// A flat map at z -782, as mission 01's ground, with persons and a van.
content::E4mMap street(std::initializer_list<std::pair<std::uint32_t, const char*>> objects) {
    content::E4mMap map;
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    std::uint32_t id = 100;
    for (const auto& [type, name] : objects) {
        content::E4mObject object{};
        object.type = type;
        object.id = ++id;
        object.name = name;
        object.prototype = "mod:Prototypes/" + object.name + ".e4p";
        object.position = {500, 500, -782};
        object.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        object.commands = {"Walk"};
        map.objects.push_back(std::move(object));
    }
    return map;
}

// Ticks a session and mixes its sound in step, as a window's loop would, and keeps each tick's
// level, from tick 0 at 0 s.
std::vector<float> play(game::Session& session, audio::Player& player, int ticks, const std::function<void(int)>& before = {}) {
    std::vector<float> levels;
    std::vector<float> block(2 * frames_per_tick);
    for (int tick = 0; tick < ticks; ++tick) {
        if (before) before(tick);
        session.run_until(tick * 50);
        player.pump(session);
        player.render(block);
        levels.push_back(rms(block, 0, frames_per_tick));
    }
    return levels;
}
}

// LA Mod's sirens and station alarms: a loop PlaySample3D starts, attached with AttachSound to a
// car or dummy that moves, and ended with UnattachSound and StopSample.
TEST_CASE("Through a session, a loop PlaySample3D numbers follows the vehicle AttachSound ties it to, stays where it was after UnattachSound, and ends with StopSample") {
    const Root root("openem4-audio-attached");
    prepare_sounds(root);
    root.write("Scripts/Game/Mission/siren.script", bytes_of(R"(
object Siren : MissionScript
{
	int mSiren;
	Siren() {}
	void Start()
	{
		Mission::StartSingleTimer("On", 1.f);
		Mission::StartSingleTimer("Away", 2.f);
		Mission::StartSingleTimer("Loose", 3.f);
		Mission::StartSingleTimer("Back", 4.f);
		Mission::StartSingleTimer("Off", 5.f);
	}
	void OnTimer(const char *timer, float time)
	{
		GameObjectList list = Game::GetGameObjects("van");
		GameObject *van = list.GetObject(0);
		switch (timer)
		{
			case "On": { mSiren = Audio::PlaySample3D("mod:Audio/FX/loop.wav", van->GetPosition(), true); van->AttachSound(mSiren); } break;
			case "Away": { van->SetPosition(Vector(500.f, 9000.f, -782.f)); } break;
			case "Loose": { van->UnattachSound(mSiren); } break;
			case "Back": { van->SetPosition(Vector(500.f, 500.f, -782.f)); } break;
			case "Off": { Audio::StopSample(mSiren); } break;
		}
	}
	void Update() {}
};
)"));
    game::Session session({root.path}, street({{8, "van"}}), "none");
    session.load_mission("mod:Scripts/Game/Mission/siren.script");
    const game::Entity van = session.find_object("van");
    audio::Player player({root.path});
    player.set_listener({500, 500, -782}, {0, 1, 0});
    std::vector<std::size_t> playing;
    const std::vector<float> levels = play(session, player, 110, [&](int) { playing.push_back(player.playing()); });
    INFO("diagnostics: " << Catch::Detail::stringify(player.diagnostics()));
    CHECK_FALSE(session.failed());
    CHECK(player.diagnostics().empty());

    std::vector<std::string> calls;
    for (const game::Presented& call : session.presented()) {
        std::string line = std::to_string(call.ms) + " " + call.call;
        if (const auto* number = call.arguments.empty() ? nullptr : std::get_if<std::int32_t>(&call.arguments[0])) line += " " + std::to_string(*number);
        if (call.result) line += " = " + std::to_string(call.result);
        if (call.object) line += call.object == van ? " on the van" : " on another";
        calls.push_back(line);
    }
    CHECK(calls == std::vector<std::string>{"1000 Audio::PlaySample3D = 1", "1000 GameObject::AttachSound 1 on the van", "3000 GameObject::UnattachSound 1 on the van",
                                            "5000 Audio::StopSample 1"});
    CHECK(std::ranges::find(session.world().trace, "1.000 present #101 'van' GameObject::AttachSound(1)") != session.world().trace.end());

    // Heard from its first frame at 1 s; silent from 2 s, 8,500 units off with the van; still
    // silent after 4 s, where the van came back without it; gone at 5 s.
    CHECK(levels[19] == 0);
    CHECK(levels[20] > 0.3f);
    CHECK(levels[39] > 0.3f);
    CHECK(std::ranges::all_of(levels.begin() + 41, levels.end(), [](float level) { return level == 0; }));
    CHECK(playing[99] == 1);
    CHECK(player.playing() == 0);
}

// Data's sirens, which no script names: the engine sounds one at a vehicle that drives with its
// blue lights on, whether a script or the player's key switched them.
TEST_CASE("A driving vehicle's siren loops at it from the tick its blue lights go on, follows it, stops when they go off or it stands and ends with the vehicle") {
    const Root root("openem4-audio-siren");
    prepare_sounds(root);
    root.write("Audio/FX/sirens/Emsiren01.wav", wav(rate, rate / 10, 0.5f));
    root.write("Prototypes/van.e4p", ambulance());
    root.write("Scripts/Game/Mission/lights.script", bytes_of(R"(
object Lights : MissionScript
{
	Lights() {}
	void Start()
	{
		Mission::StartSingleTimer("On", 1.f);
		Mission::StartSingleTimer("Away", 2.f);
		Mission::StartSingleTimer("Back", 3.f);
		Mission::StartSingleTimer("Stand", 6.f);
		Mission::StartSingleTimer("Drive", 7.f);
		Mission::StartSingleTimer("Gone", 8.f);
		Drive();
	}
	void Drive()
	{
		GameObjectList list = Game::GetGameObjects("van");
		GameObject *van = list.GetObject(0);
		van->PushActionMove(ACTION_NEWLIST, Vector(500.f, 20000.f, -782.f));
	}
	void OnTimer(const char *timer, float time)
	{
		GameObjectList list = Game::GetGameObjects("van");
		GameObject *van = list.GetObject(0);
		switch (timer)
		{
			case "On": { van->EnableBlueLights(true); } break;
			case "Away": { van->SetPosition(Vector(500.f, 9000.f, -782.f)); Drive(); } break;
			case "Back": { van->SetPosition(Vector(500.f, 500.f, -782.f)); Drive(); } break;
			case "Stand": { van->ClearActions(); van->SetPosition(Vector(500.f, 500.f, -782.f)); } break;
			case "Drive": { Drive(); } break;
			case "Gone": { Game::RemoveGameObject(van); } break;
		}
	}
	void Update() {}
};
)"));
    game::Session session({root.path}, street({{8, "van"}}), "none");
    session.load_mission("mod:Scripts/Game/Mission/lights.script");
    const game::Entity van = session.find_object("van");
    // The player's key, off at 4 s and on again at 5 s.
    session.toggle_blue_lights("van", 4000);
    session.toggle_blue_lights("van", 5000);
    audio::Player player({root.path});
    player.set_listener({500, 500, -782}, {0, 1, 0});
    const std::vector<float> levels = play(session, player, 180);
    INFO("diagnostics: " << Catch::Detail::stringify(player.diagnostics()));
    CHECK_FALSE(session.failed());
    CHECK(player.diagnostics().empty());

    std::vector<std::string> calls;
    for (const game::Presented& call : session.presented()) {
        std::string line = std::to_string(call.ms) + " " + call.call;
        if (call.call == "siren") line += std::get<bool>(call.arguments.at(1)) ? " on" : " off";
        if (call.object) line += call.object == van ? " at the van" : " at another";
        calls.push_back(line);
    }
    CHECK(calls == std::vector<std::string>{"1000 siren on at the van", "4000 siren off at the van", "5000 siren on at the van", "6000 siren off at the van",
                                            "7000 siren on at the van"});
    std::vector<std::string> sounds;
    for (const audio::Started& started : player.started()) sounds.push_back(std::to_string(started.frame * 1000 / rate) + " " + started.file);
    CHECK(sounds == std::vector<std::string>{"1000 mod:Audio/FX/sirens/Emsiren01.wav", "5000 mod:Audio/FX/sirens/Emsiren01.wav", "7000 mod:Audio/FX/sirens/Emsiren01.wav"});

    // Heard from 1 s; silent while the van is 8,500 units off, and heard again when it is back;
    // silent from 4 s to 5 s, its lights off, and from 6 s to 7 s, where it stands; gone with the van
    // at 8 s.
    CHECK(levels[19] == 0);
    CHECK(levels[20] > 0.1f);
    CHECK(levels[39] > 0.1f);
    CHECK(std::ranges::all_of(levels.begin() + 41, levels.begin() + 60, [](float level) { return level == 0; }));
    CHECK(std::ranges::all_of(levels.begin() + 61, levels.begin() + 80, [](float level) { return level > 0.1f; }));
    CHECK(std::ranges::all_of(levels.begin() + 80, levels.begin() + 100, [](float level) { return level == 0; }));
    CHECK(std::ranges::all_of(levels.begin() + 100, levels.begin() + 120, [](float level) { return level > 0.1f; }));
    CHECK(std::ranges::all_of(levels.begin() + 121, levels.begin() + 140, [](float level) { return level == 0; }));
    CHECK(std::ranges::all_of(levels.begin() + 141, levels.begin() + 160, [](float level) { return level > 0.1f; }));
    CHECK(std::ranges::all_of(levels.begin() + 161, levels.end(), [](float level) { return level == 0; }));
    CHECK(player.playing() == 0);
}

TEST_CASE("Pausing the session pauses its sound where it was, music and samples alike, and resuming plays on") {
    const Root root("openem4-audio-pause");
    prepare_sounds(root);
    game::Session session({root.path}, content::E4mMap{}, "none");
    audio::Player player({root.path});
    player.pump(session);
    player.apply(called("Audio::PlaySoundtrack", {"1"}));
    player.apply(called("Audio::PlaySample", {"mod:Audio/FX/beep.wav"}));
    const float before = rms(mix(player, 10), 0, 10 * frames_per_tick);
    CHECK(before > 0.3f);
    session.set_paused(true);
    player.pump(session);
    const std::vector<float> paused = mix(player, 40);
    CHECK(std::ranges::all_of(paused, [](float sample) { return sample == 0; }));
    CHECK(player.playing() == 2);
    // The beep had 0.5 s left and has it still; then the music plays on alone.
    session.set_paused(false);
    player.pump(session);
    CHECK(std::abs(rms(mix(player, 9), 0, 9 * frames_per_tick) - before) < 0.01f);
    CHECK(player.playing() == 2);
    mix(player, 2);
    CHECK(player.playing() == 1);
    CHECK(std::abs(rms(mix(player, 10), 0, 10 * frames_per_tick) - 0.1f / std::sqrt(2.f)) < 0.01f);
}

// The answers and briefings in the language's folder and the screams in the root's, as Data
// keeps them; the patient's voice, a woman's 2, has no folder and speaks from woman/0. As in Data,
// the briefing's folder is voices where the engine asks for Voices, and one answer's file differs in
// case from its list: both are found and named as on disk.
TEST_CASE("The engine's own sounds start on the frame of their events: the briefing, a unit's answers to selection and orders, and screams as a person is harmed") {
    const Root root("openem4-audio-engine");
    prepare_sounds(root);
    root.write("Specs/audiocommands.xml", utf16(answers_text));
    root.write("Specs/audioscreams.xml", utf16(screams_text));
    root.write("Specs/campaign.xml", bytes_of("<campaign><mission name=\"STREET\" index=\"7\" budget=\"2000\" map=\"mod:Maps/street.e4m\" /></campaign>"));
    root.write("Prototypes/walker.e4p", person_file("mod:Prototypes/walker.e4p", 0, 0, 2));
    root.write("Prototypes/patient.e4p", person_file("mod:Prototypes/patient.e4p", 1, 2, 1));
    for (const char* file : {"here.wav", "yes01.wav", "YES02.wav"}) root.write(std::string("Lang/en/Audio/FX/voices/man/0/") + file, wav(rate, rate / 10, 0.5f));
    for (const char* file : {"injured01.wav", "death01.wav", "treated01.wav", "carried01.wav"}) root.write(std::string("Audio/FX/voices/woman/0/") + file, wav(rate, rate / 10, 0.5f));
    root.write("Audio/FX/voices/man/0/flee01.wav", wav(rate, rate / 10, 0.5f));
    root.write("Lang/en/Audio/FX/voices/Mission/ID_07.wav", wav(rate, rate / 10, 0.5f));
    root.write("Scripts/Game/Command/walk.script", bytes_of(R"(
object Walk : CommandScript
{
	Walk() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 0.1f); }
};
)"));
    root.write("Scripts/Game/Mission/street.script", bytes_of(R"(
object Street : MissionScript
{
	Street() {}
	void Start() { Mission::StartSingleTimer("Hurt", 2.f); }
	void OnTimer(const char *timer, float time)
	{
		GameObjectList list = Game::GetGameObjects("patient");
		Person p(list.GetObject(0));
		p.Injure(INJUREREASON_FIRE);
	}
	void Update() {}
};
)"));
    game::Session session({root.path}, street({{16, "walker"}, {16, "patient"}}), "mod:Maps/street.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/street.script");
    session.select({"walker"}, 500);
    session.issue("Walk", "walker", 600, 500, 1000);
    session.issue("Walk", "walker", 600, 500, 1500);
    game::World& world = session.world();
    const game::Entity walker = session.find_object("walker"), patient = session.find_object("patient");
    audio::Player player({root.path});
    player.set_listener({500, 500, -782}, {0, 1, 0});
    // Carried, treated, dead and fleeing as the world's lift, heal, death and SetFleeing leave a
    // person, each set before the tick it is heard at.
    play(session, player, 81, [&](int tick) {
        if (tick == 50) game::hold(world, walker, patient, false, "the test");
        if (tick == 60) world.registry.get<game::Traits>(patient).classified = true;
        if (tick == 70) game::kill(world, patient, "the test");
        if (tick == 80) world.registry.emplace<game::EscapePath>(walker, game::EscapePath{0, true});
    });
    INFO("diagnostics: " << Catch::Detail::stringify(player.diagnostics()));
    CHECK_FALSE(session.failed());
    CHECK(player.diagnostics().empty());
    std::vector<std::string> sounds;
    for (const audio::Started& started : player.started()) sounds.push_back(std::to_string(started.frame * 1000 / rate) + " " + started.file);
    CHECK(sounds == std::vector<std::string>{
                        "0 mod:Lang/en/Audio/FX/voices/Mission/ID_07.wav",
                        "500 mod:Lang/en/Audio/FX/voices/man/0/here.wav",
                        "1000 mod:Lang/en/Audio/FX/voices/man/0/yes01.wav",
                        "1500 mod:Lang/en/Audio/FX/voices/man/0/YES02.wav",
                        "2000 mod:Audio/FX/voices/woman/0/injured01.wav",
                        "2500 mod:Audio/FX/voices/woman/0/carried01.wav",
                        "3000 mod:Audio/FX/voices/woman/0/treated01.wav",
                        "3500 mod:Audio/FX/voices/woman/0/death01.wav",
                        "4000 mod:Audio/FX/voices/man/0/flee01.wav",
                    });
    // A scream is placed at the person and follows it; an answer is heard wherever the camera is.
    const game::Presented& scream = *std::ranges::find(session.presented(), std::string("scream"), &game::Presented::call);
    CHECK(scream.object == patient);
    CHECK(std::get<game::Vec3>(scream.arguments.at(3)) == game::Vec3{500, 500, -782});
    CHECK(player.started()[2].bus == audio::Bus::sound);
    CHECK(player.started()[4].bus == audio::Bus::spatial);
}

TEST_CASE("The patient's heartbeat repeats until it stops or falls to one flatline, and the briefing ends as the player goes on") {
    const Root root("openem4-audio-pulse");
    root.write("Audio/FX/misc/72_ecg_heartbeat.wav", wav(rate, rate / 10, 0.5f));
    root.write("Audio/FX/misc/73_ecg_flatline.wav", wav(rate, rate / 10, 0.5f));
    root.write("Lang/en/Audio/FX/voices/Mission/ID_07.wav", wav(rate, 2 * rate, 0.5f));
    audio::Player player({root.path});
    const auto heard = [&] { return rms(mix(player, 10), 0, 10 * frames_per_tick) > 0; };
    player.set_pulse(audio::Pulse::beating);
    CHECK(heard());
    player.set_pulse(audio::Pulse::beating);
    CHECK(heard());
    CHECK(player.started().size() == 1);
    player.set_pulse(audio::Pulse::flat);
    CHECK(heard());
    CHECK_FALSE(heard());
    CHECK(player.started().back().file == "mod:Audio/FX/misc/73_ecg_flatline.wav");
    player.set_pulse(audio::Pulse::beating);
    player.set_pulse(audio::Pulse::silent);
    CHECK_FALSE(heard());

    player.apply(called("briefing", {std::int32_t{7}}));
    CHECK(heard());
    player.end_briefing();
    CHECK_FALSE(heard());
    CHECK(player.diagnostics().empty());
}

TEST_CASE("Sounds with a position fall with distance and pan to their side; the volume controls and a script's volume scale them") {
    const Root root("openem4-audio-space");
    prepare_sounds(root);
    // Facing north, east is to the right. The listener stands far from the origin, where nothing
    // but the sound may be placed against it.
    const auto level = [&](game::Vec3 at, int channel, audio::Bus bus = audio::Bus::spatial, float volume = 1) {
        audio::Player player({root.path});
        player.set_listener({20000, 20000, 0}, {0, 1, 0});
        player.set_volume(bus, volume);
        const game::Vec3 where{20000 + at[0], 20000 + at[1], at[2]};
        if (bus == audio::Bus::sound) player.apply(called("Audio::PlaySample", {"mod:Audio/FX/beep.wav"}, 1));
        else player.apply(called("Audio::PlaySample3D", {"mod:Audio/FX/beep.wav", where}, 1));
        return rms(mix(player, 10), 0, 10 * frames_per_tick, channel);
    };
    const float near = level({0, 500, 0}, 0), mid = level({0, 3000, 0}, 0), far = level({0, 5500, 0}, 0);
    CHECK(near > mid);
    CHECK(mid > far);
    CHECK(far > 0);
    CHECK(level({0, 7000, 0}, 0) == 0);
    CHECK(level({2000, 0, 0}, 1) > 2 * level({2000, 0, 0}, 0));
    CHECK(level({-2000, 0, 0}, 0) > 2 * level({-2000, 0, 0}, 1));
    const float full = level({}, 0, audio::Bus::sound);
    CHECK(std::abs(level({}, 0, audio::Bus::sound, 0.5f) - full / 2) < 0.01f);

    audio::Player player({root.path});
    player.apply(called("Audio::PlaySample", {"mod:Audio/FX/beep.wav"}, 1));
    player.apply(called("Audio::SetVolume", {std::int32_t{1}, 0.25f}));
    CHECK(std::abs(rms(mix(player, 10), 0, 10 * frames_per_tick) - full / 4) < 0.01f);
}

TEST_CASE("The map's ambient sounds repeat by their outline and follow the scripts' volume and stop; comments speak one at a time") {
    const Root root("openem4-audio-ambient");
    prepare_sounds(root);
    root.write("Audio/Ambient/rain.wav", wav(rate, rate / 10, 0.5f));
    content::E4mMap map;
    content::E4mAmbientSound rain{};
    rain.name = "rain";
    rain.points = {{0, 0, 0}, {1000, 0, 0}, {1000, 1000, 0}, {0, 1000, 0}};
    rain.closed = true;
    rain.sound = "rain.wav";
    map.ambient_sounds.push_back(rain);
    audio::Player player({root.path});
    player.set_listener({500, 500, 0}, {0, 1, 0});
    player.load_map(map);
    const float inside = rms(mix(player, 4), 0, 4 * frames_per_tick);
    player.set_listener({500, 5500, 0}, {0, 1, 0});
    const float outside = rms(mix(player, 4), 0, 4 * frames_per_tick);
    CHECK(inside > 0.3f);
    CHECK(outside > 0);
    CHECK(outside < inside / 2);
    player.set_listener({500, 500, 0}, {0, 1, 0});
    player.apply(called("Game::SetAmbientSoundVolumeByName", {"rain", 0.5f}));
    CHECK(std::abs(rms(mix(player, 4), 0, 4 * frames_per_tick) - inside / 2) < 0.02f);
    player.apply(called("Game::StopAmbientSound", {"rain"}));
    CHECK(rms(mix(player, 2), 0, 2 * frames_per_tick) == 0);

    // HELLO lasts 0.36 s; AGAIN starts once it has ended.
    player.apply(called("Mission::PlayComment", {"HELLO"}));
    player.apply(called("Mission::PlayComment", {"AGAIN"}));
    const std::uint64_t spoken = player.started().back().frame;
    CHECK(player.started().back().file == "mod:Lang/en/Supervisor/HELLO.mpg");
    CHECK(player.started().back().bus == audio::Bus::speech);
    mix(player, 9);
    CHECK(player.started().back().file == "mod:Lang/en/Supervisor/AGAIN.mpg");
    CHECK(player.started().back().frame - spoken == 8 * frames_per_tick);
    player.apply(called("Mission::PlayComment", {"MISSING"}));
    mix(player, 4);
    CHECK(player.diagnostics().back() == "'mod:Lang/en/Supervisor/MISSING.mpg' not found (tried Lang/en/Supervisor/MISSING.mpg in root 0)");
}

TEST_CASE("Through miniaudio's null backend the output device starts, plays and closes") {
    const Root root("openem4-audio-null");
    prepare_sounds(root);
    audio::Player player({root.path}, {.output = audio::Output::null_device});
    player.apply(called("Audio::PlaySample", {"mod:Audio/FX/beep.wav"}));
    CHECK(player.playing() == 1);
    std::vector<float> two(2);
    CHECK_THROWS_AS(player.render(two), std::logic_error);
}

namespace {
// Mission 01 on Data's map with its ambient sounds, the listener above the yard.
struct Mission01 {
    std::vector<std::filesystem::path> roots;
    content::E4mMap map;
    game::Session session;
    audio::Player player;
    std::vector<float> block = std::vector<float>(2 * frames_per_tick);
    std::int64_t next = 0;  // The next tick to run and mix.

    explicit Mission01(const char* data)
        : roots{data}, map(content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/m01.e4m")))), session(roots, map, "mod:Maps/m01.e4m"),
          player(roots) {
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/1.script");
        player.set_listener({-700, 1100, 1500}, {0, 1, 0});
        player.load_map(map);
    }
    // Ticks and mixes in step, as a window's loop would: the calls of each tick, then its 50 ms.
    void run_until(std::int64_t until) {
        for (; next <= until; next += 50) {
            session.run_until(next);
            player.pump(session);
            player.render(block);
        }
    }
    // The sound calls made, as "<ms> <call> <arguments>".
    std::vector<std::string> calls() const {
        std::vector<std::string> shown;
        for (const game::Presented& call : session.presented()) {
            if (!call.call.starts_with("Audio::") && call.call != "Mission::PlayComment") continue;
            std::string line = std::to_string(call.ms) + " " + call.call;
            for (const auto& argument : call.arguments) {
                if (const auto* text = std::get_if<std::string>(&argument)) line += " " + *text;
                if (const auto* level = std::get_if<float>(&argument)) line += " " + std::to_string(*level).substr(0, 3);
            }
            shown.push_back(line);
        }
        return shown;
    }
    // The sounds started but the ambient ones and the voices the engine plays, as "<ms of the
    // frame> <file>".
    std::vector<std::string> sounds() const {
        std::vector<std::string> shown;
        for (const audio::Started& started : player.started()) {
            if (started.bus != audio::Bus::spatial && !started.file.contains("oices/")) shown.push_back(std::to_string(started.frame * 1000 / rate) + " " + started.file);
        }
        return shown;
    }
    // The voices the engine plays, the same way.
    std::vector<std::string> voices() const {
        std::vector<std::string> shown;
        for (const audio::Started& started : player.started()) {
            if (started.file.contains("oices/")) shown.push_back(std::to_string(started.frame * 1000 / rate) + " " + started.file);
        }
        return shown;
    }
};
}

// Needs a lawful installation. The orders of mission01.hpp. The pieces the levels
// choose start on the frame of their calls' ticks; action_04_low, at the level set once the fire is
// out, follows action_short_08 as its next. The Collapse timer and the debris on the barrel play the
// collapse's samples.
TEST_CASE("Installed mission 01 plays its soundtrack and levels at the times its calls were made") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    Mission01 run(data_directory);
    game::Session& session = run.session;
    order_mission_01(session);
    run.run_until(121000);
    REQUIRE(session.outcome() == game::Outcome::succeeded);
    INFO("diagnostics: " << Catch::Detail::stringify(run.player.diagnostics()));
    CHECK(run.calls() == std::vector<std::string>{"0 Audio::PlaySoundtrack 1", "53550 Audio::SetMusicLevel 0.1",
                                                  "54550 Audio::PlaySample mod:Audio/FX/destruction/csmission01_a.wav",
                                                  "57300 Audio::PlaySample mod:Audio/FX/destruction/csmission01_b.wav", "57350 Mission::PlayComment SUPERV_M01_OBJ04",
                                                  "75750 Audio::SetMusicLevel 0.5", "120250 Audio::SetMusicLevel 0.7"});
    CHECK(run.sounds() == std::vector<std::string>{"0 mod:Audio/Soundtracks/background_05.ogg", "53550 mod:Audio/Soundtracks/action_short_08.ogg",
                                                   "54550 mod:Audio/FX/destruction/csmission01_a.wav", "57300 mod:Audio/FX/destruction/csmission01_b.wav",
                                                   "57350 mod:Lang/en/Supervisor/SUPERV_M01_OBJ04.mpg", "82550 mod:Audio/Soundtracks/action_04_low.ogg",
                                                   "120250 mod:Audio/Soundtracks/mission_won.ogg"});
    CHECK(run.player.diagnostics().empty());
    // The won piece sounds in the last tick mixed.
    CHECK(rms(run.block, 0, frames_per_tick) > 0);
    // The engine's voices: the briefing as the mission starts, each called unit's crew as it is
    // sent and as it arrives from 4 s later, one after the other, and the units answering the orders that start before the
    // patients are treated, in the voices of their prototypes and of each vehicle's first
    // passenger. Then the patients scream as they are treated and carried, and a worker as it
    // flees the collapse, at times the actions decide.
    const std::vector<std::string> voices = run.voices();
    const std::string lang = "mod:Lang/en/Audio/FX/voices/";
    REQUIRE(voices.size() >= 12);
    CHECK(std::vector(voices.begin(), voices.begin() + 12) == std::vector<std::string>{
                                                                 "0 mod:Lang/en/Audio/FX/voices/Mission/ID_01.wav",
                                                                 "0 " + lang + "man/2/command_05.wav",
                                                                 "0 " + lang + "man/0/command_06.wav",
                                                                 "0 " + lang + "man/0/command_05.wav",
                                                                 "0 " + lang + "man/0/command_06.wav",
                                                                 "4000 " + lang + "man/2/command_15.wav",
                                                                 "5100 " + lang + "man/0/command_15.wav",
                                                                 "6050 " + lang + "man/0/command_15.wav",
                                                                 "7000 " + lang + "man/0/command_15.wav",
                                                                 "30000 " + lang + "man/2/command_29.wav",
                                                                 "30000 " + lang + "man/0/command_11.wav",
                                                                 "30000 " + lang + "man/0/command_17.wav",
                                                             });
    const auto count = [&](std::string_view file) { return std::ranges::count_if(voices, [&](const std::string& voice) { return voice.contains(file); }); };
    CHECK(count("/command_") == 31);
    CHECK(count("/Treated0") == 3);
    CHECK(count("/Carried0") == 3);
    CHECK(count("/Flee0") == 1);
}

// Needs a lawful installation. The collapse sets the heap burning in mission 01, and the mission's
// GetMissionState then adds the fire objective and plays its comment; here the session sets it
// burning, without the collapse. The comment is the English supervisor's, and it is heard.
TEST_CASE("Installed mission 01 speaks its fire comment from Lang/en when the heap burns") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    Mission01 run(data_directory);
    run.player.set_volume(audio::Bus::music, 0);
    run.player.set_volume(audio::Bus::spatial, 0);
    run.session.burn("Heap", 20000);
    run.run_until(20000);
    const std::size_t before = run.sounds().size();
    run.run_until(20050);
    INFO("diagnostics: " << Catch::Detail::stringify(run.player.diagnostics()));
    REQUIRE(run.calls().back() == "20050 Mission::PlayComment SUPERV_M01_OBJ04");
    REQUIRE(run.sounds().size() == before + 1);
    CHECK(run.sounds().back() == "20050 mod:Lang/en/Supervisor/SUPERV_M01_OBJ04.mpg");
    run.run_until(21000);
    CHECK(rms(run.block, 0, frames_per_tick) > 0.01f);
    CHECK(run.player.diagnostics().empty());
}

// Needs a lawful installation; LA Mod's files too when OPENEM4_LA_MOD is set. Every sound file
// decodes whole, every comment's audio is found and decodes, and every soundtrack's pieces exist.
TEST_CASE("Installed sound files, comments and soundtracks decode") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    std::vector<std::filesystem::path> trees{data_directory};
    if (const char* mod = std::getenv("OPENEM4_LA_MOD")) trees.insert(trees.begin(), mod);
    std::size_t counts[3]{}, failures = 0;
    std::string failed;
    for (const std::filesystem::path& tree : trees) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(tree)) {
            if (!entry.is_regular_file()) continue;
            std::string extension = entry.path().extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const int kind = extension == ".wav" ? 0 : extension == ".ogg" ? 1 : extension == ".mpg" && entry.path().parent_path().filename() == "Supervisor" ? 2 : -1;
            if (kind < 0) continue;
            ++counts[kind];
            try {
                const std::vector<std::byte> bytes = content::read_file(entry.path());
                const audio::Decoded decoded = audio::decode(kind == 2 ? audio::mpeg_audio(bytes) : bytes, 20ull * 60 * 96000);
                if (decoded.samples.empty()) throw content::Error("no samples");
            } catch (const content::Error& error) {
                ++failures;
                failed += entry.path().filename().string() + ": " + error.what() + "; ";
            }
        }
    }
    INFO(failed);
    CHECK(failures == 0);
    CHECK(counts[0] >= 1083);
    CHECK(counts[1] >= 31);
    CHECK(counts[2] >= 330);
    for (const std::filesystem::path& tree : trees) {
        const std::vector<std::filesystem::path> roots = tree == trees.back() ? std::vector{tree} : std::vector{tree, trees.back()};
        const std::vector<audio::Soundtrack> soundtracks = audio::read_soundtracks(content::read_file(tree / "Audio" / "Soundtracks" / "soundtracks.xml"));
        CHECK_FALSE(soundtracks.empty());
        for (const audio::Soundtrack& soundtrack : soundtracks) {
            for (const audio::Piece& piece : soundtrack.pieces) {
                INFO(soundtrack.name << " " << piece.id << " " << piece.file);
                CHECK(content::trace_logical(roots, piece.file).selected != std::filesystem::path());
            }
        }
    }
}

// Needs a lawful installation with Los Angeles Mod v2.1: set OPENEM4_GAME_DATA to its Data
// directory and OPENEM4_LA_MOD to the mod's. On LA's freeplay map, LA's MoveTo drives the one
// vehicle that holds VcmdAutoSirenOff, a police wreck, which runs VcmdSiren. The player's button
// sounds the fire station's alarm with VcmdAlarm on its control panel, and LA's freeplay script,
// which this engine does not run (T10), starts both stations with VcmdStart; an authored mission
// runs both commands as LA's scripts do, with Game::ExecuteCommand.
TEST_CASE("Installed LA Mod commands switch a car's blue lights and the fire stations' lights, and the stations' alarms are heard") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const Root root("openem4-audio-la-sirens");
    root.write("Scripts/Game/Mission/station.script", bytes_of(R"(
object Station : MissionScript
{
	Station() {}
	void Start()
	{
		Mission::StartSingleTimer("Alarm", 5.f);
		Mission::StartSingleTimer("Start", 6.f);
	}
	void OnTimer(const char *timer, float time)
	{
		GameObjectList panels = Game::GetGameObjects("fire_station_controlpanel");
		GameObject *panel = panels.GetObject(0);
		switch (timer)
		{
			case "Alarm": { Game::ExecuteCommand("VcmdAlarm", panel, panel); } break;
			case "Start": { Game::ExecuteCommand("VcmdStart", panel, panel); } break;
		}
	}
	void Update() {}
};
)"));
    const std::vector<std::filesystem::path> roots{root.path, mod_directory, data_directory};
    const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/freeplay.e4m")));
    game::Session session(roots, map, "mod:Maps/freeplay.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/station.script");
    session.issue("MoveTo", "#252475", 0, 0, 1000);
    audio::Player player(roots);
    player.set_listener({-4323.90f, 7251.87f, -783.90f}, {0, 1, 0});
    const std::vector<float> levels = play(session, player, 160);
    const game::World& world = session.world();
    const auto has = [&](std::string_view line) { return std::ranges::find(world.trace, line) != world.trace.end(); };
    const auto count = [&](std::string_view part) { return std::ranges::count_if(world.trace, [&](const std::string& line) { return line.contains(part); }); };

    // VcmdSiren asks for the wreck's blue lights, which only a squad vehicle has, and attaches its
    // sound to a hidden dummy, but the wreck's prototype is on none of its lists of sirens, so the
    // sound is 0, none. The dummy's DummyUpdatePos sets it on the car and pushes itself again as a
    // new list each time it runs, so once a tick.
    CHECK(has("1.000 blue lights of #252475 'ccar_2' not switched: it is no squad vehicle"));
    CHECK(has("1.000 user data of #252475 'ccar_2' set to 0"));
    CHECK(has("1.000 present #454875 'HelpingObjekt_Hoppah' GameObject::AttachSound(0)"));
    CHECK(count("1.050 place #454875 'HelpingObjekt_Hoppah' at (12206.20, 4606.28, -782.00)") == 1);
    CHECK(count("place #454875 'HelpingObjekt_Hoppah'") == world.now_ms / 50 - 20);
    CHECK(count(" error ") == count("'Vehicle::IsCollidingWithVirtualObject(char[11])' is not registered") * 3);
    // VcmdAlarm lights the first station and attaches its alarm; VcmdStart the second, the first
    // being lit. Each sends the stations' vehicles DummyCallCrew, which stops at
    // IsCollidingWithVirtualObject.
    CHECK(has("5.000 special lights of #8276 'fire_station' switched on by a script"));
    CHECK(has("5.000 present #8276 'fire_station' GameObject::AttachSound(1)"));
    CHECK(has("6.000 special lights of #29401 'fire_station2' switched on by a script"));
    CHECK(has("6.000 present #29401 'fire_station2' GameObject::AttachSound(2)"));
    CHECK(count("special lights of #8276") == 1);
    CHECK(count("method 'Vehicle::IsCollidingWithVirtualObject(char[11])' is not registered") > 0);
    CHECK(count("DummyCallCrew::PushActions(") > 0);

    std::vector<std::string> sounds;
    for (const audio::Started& started : player.started()) sounds.push_back(std::to_string(started.frame * 1000 / rate) + " " + started.file);
    // MoveTo's answer at 1 s; the alarms; and the gates VcmdStart opens, its new list on the first
    // panel having replaced VcmdAlarm's.
    CHECK(sounds == std::vector<std::string>{"1000 mod:Audio/Fx/voices/man/0/ACTION05.wav", "5000 mod:Audio/FX/Misc/fire_alarm.wav",
                                             "6000 mod:Audio/FX/Misc/fire_alarm.wav", "7600 mod:Audio/FX/Misc/fire_gate.wav",
                                             "7600 mod:Audio/FX/Misc/fire_gate.wav"});
    // At the first station nothing is heard after the answer until its alarm at 5 s.
    INFO("diagnostics: " << Catch::Detail::stringify(player.diagnostics()));
    CHECK(player.diagnostics().empty());
    CHECK(std::ranges::all_of(levels.begin() + 30, levels.begin() + 100, [](float level) { return level == 0; }));
    CHECK(std::ranges::all_of(levels.begin() + 101, levels.end(), [](float level) { return level > 0.03f; }));
}
