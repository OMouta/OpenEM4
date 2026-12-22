#pragma once
#include "content/e4m.hpp"
#include "game/session.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace audio {
// Where the mix goes.
enum class Output {
    none,         // Nowhere: render reads it. For tests and runs without a window.
    device,       // The system's default output, followed when the default changes. Only a window opens it.
    null_device,  // miniaudio's null backend: a device thread that plays nothing, to test the device path.
};

// The volume controls, as the original's settings name them in em4.cfg: a_2dvolume for samples
// without a position, a_3dvolume for those with one and the map's ambient sounds, a_musicvolume,
// and a_videovolume for the supervisor's comments, which are videos.
enum class Bus { sound, spatial, music, speech };

struct Options {
    Output output = Output::none;
    std::string language = "en";  // Lang/<language> holds the comments, as em4.cfg's s_language.
    std::uint32_t sample_rate = 44100;
};

// What the pulse of the patient on the infobar sounds like.
enum class Pulse { silent, beating, flat };

// A sound that started, for tests and diagnostics.
struct Started {
    std::uint64_t frame = 0;  // The mix's frame it started at.
    std::string file;         // Its logical name.
    Bus bus = Bus::sound;
    std::int32_t number = 0;  // The script's number for it, or 0.
};

// Plays what a session's scripts ask to be heard, from the content roots: music by soundtrack and
// level, samples with and without a position, loops a script stops or attaches to an object, the
// map's ambient sounds and the supervisor's comments in the chosen language. It reads the
// session's presentation calls and changes nothing in the world.
//
// A window's loop calls set_listener with the camera and pump after running its ticks, each frame.
// Without a device the caller mixes with render, at the rate the simulation advances.
class Player {
public:
    // Throws std::runtime_error if the output cannot be opened.
    Player(std::vector<std::filesystem::path> roots, Options options = {});
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // Starts the map's ambient sounds, replacing those playing. The next pump takes the session's
    // presentation calls from the first, as after a load: a session resumed from a save holds the
    // world generation it was saved with.
    void load_map(const content::E4mMap& map);
    // Applies the presentation calls the session has made since the last pump, follows its world
    // and moves the music and comments on. When the session has loaded or unloaded a world since,
    // every sound but the ambient ones stops first.
    void pump(game::Session& session);
    // Moves sounds attached to objects to them, and stops those whose object is gone.
    void follow(const game::World& world);
    // Applies one presentation call now; calls that are not about sound are ignored.
    void apply(const game::Presented& call);
    // Plays the sound of one of the game's videos, as "base:Video/Intro.mpg", in place of the
    // last one's. Empty stops it.
    void play_video(const std::string& logical, bool repeat);
    // Plays a sample once at a point, for what is drawn and the session does not present.
    void play_at(const std::string& logical, game::Vec3 at);
    // The heartbeat, repeating until told otherwise, or the flatline, once.
    void set_pulse(Pulse pulse);
    // Ends the mission's spoken briefing if it still plays, as the player leaves the loading screen.
    void end_briefing();
    // Where the listener is and the way it faces, in map coordinates with z up: the camera.
    void set_listener(game::Vec3 position, game::Vec3 forward);
    void set_volume(Bus bus, float volume);
    // Mixes the next frames, interleaved stereo, into out. Only for Output::none.
    void render(std::span<float> out);

    std::uint32_t sample_rate() const;
    // Sounds as they started, in order.
    const std::vector<Started>& started() const;
    // Sounds playing now, not counting ambient sounds.
    std::size_t playing() const;
    // What could not be played and why, and the output device's changes.
    const std::vector<std::string>& diagnostics() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
