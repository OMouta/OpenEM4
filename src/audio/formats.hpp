#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace audio {
// Audio/Soundtracks/soundtracks.xml: each soundtrack a mission plays with Audio::PlaySoundtrack is
// a set of pieces, one for each music level Audio::SetMusicLevel picks (the original's "No music
// entry found for level %f"). Data and LA Mod each have one; Data's holds 26 soundtracks.
struct Transition {
    float level = 0;    // The level it changes to.
    bool sync = false;  // "fade_sync": fade into the other piece at the same time in it; "start": start it.
};
struct Piece {
    std::string id;
    std::string file;  // A logical name, as "mod:Audio/Soundtracks/background_05.ogg".
    float level = 0;
    // What plays when the piece ends: a piece's id (its own to repeat it), "prev" for the piece
    // that played before it, or "stop".
    std::string next;
    std::vector<Transition> transitions;
};
struct Soundtrack {
    std::string name;
    std::vector<Piece> pieces;
};
// Throws content::Error for a file that is not such a list.
std::vector<Soundtrack> read_soundtracks(std::span<const std::byte> data);

// Specs/audiocommands.xml, whose <command> elements name the samples a unit answers an order
// with, and Specs/audioscreams.xml, whose <reason> elements name those a person screams with:
// file names in a voice's folder, one of which is heard. Data's commands list 88 names, three
// samples each but Spawn's two and SpawnBase's and VehicleArrived's one; its 10 reasons two each
// but push's one. LA Mod has its own list of commands.
struct Voiced {
    std::string name;
    std::vector<std::string> files;
};
// element is "command" or "reason". Throws content::Error for a file that is not such a list.
std::vector<Voiced> read_voiced(std::span<const std::byte> data, std::string_view element);

// The audio of an MPEG-1 program stream, as the supervisor's comments are (Lang/<language>/
// Supervisor/*.mpg, video with MPEG-1 Layer II sound): the payload of the first audio stream's
// packets in order, which is MPEG audio frames. Throws content::Error for anything else, MPEG-2
// program streams included.
std::vector<std::byte> mpeg_audio(std::span<const std::byte> data);

// A sound file read whole: interleaved float samples.
struct Decoded {
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::vector<float> samples;
};
// Decodes WAV, Ogg Vorbis or MPEG audio frames. Throws content::Error for other bytes, for other
// than 1 or 2 channels or rates outside 8 to 96 kHz, and past max_frames frames. The player
// decodes as it plays instead; this is for checking files.
Decoded decode(std::span<const std::byte> data, std::uint64_t max_frames);
}
