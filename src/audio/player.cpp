#include "audio/player.hpp"
#include "audio/decoder.hpp"
#include "audio/formats.hpp"
#include "content/files.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <stdexcept>
#include <type_traits>

namespace audio {
namespace {
// How the original mixes is not published; each figure below is chosen without evidence.
// Samples linear from full gain at this distance to silence at the original's soundMaxDistance
// (em4.cfg, 6,000 units, about 90 m), measured from the listener the window gives (probe 43).
constexpr float reference_distance = 1000, max_distance = 6000;
// Samples playing at once, music, comments and ambient sounds apart. A new one past the limit
// takes the place of the oldest that does not repeat, or is dropped if all repeat (probe 44).
constexpr std::size_t max_samples = 32;
// How long the music takes to fade from one piece into another for a "fade_sync" transition, and
// out of a piece that stops (probe 42).
constexpr ma_uint64 fade_ms = 2000;

// Map coordinates, x east, y north and z up, as miniaudio's, y up and -z ahead, keeping the hand.
void set_position(ma_sound& sound, game::Vec3 at) { ma_sound_set_position(&sound, at[0], at[2], -at[1]); }

// A sound file playing, decoded from its bytes as it plays.
struct Voice {
    std::vector<std::byte> bytes;
    ma_decoder decoder{};
    ma_sound sound{};
    bool decoding = false, initialized = false;
    std::string file;
    Bus bus = Bus::sound;
    std::int32_t number = 0;
    std::optional<game::Entity> owner;  // The object it follows, as GameObject::AttachSound sets.
    bool siren = false;                 // Its owner's siren, which stops when its blue lights go off.
    bool briefing = false, instruction = false;

    Voice() = default;
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;
    ~Voice() {
        if (initialized) ma_sound_uninit(&sound);
        if (decoding) ma_decoder_uninit(&decoder);
    }
    bool ended() const { return ma_sound_at_end(&sound) || !ma_sound_is_playing(&sound); }
};

// The output and what the device thread reports. The engine comes first: the device's user data
// is the engine, through which the notification reaches the rest.
struct Device {
    ma_engine engine{};
    std::atomic<bool> lost{false}, closing{false};
    std::atomic<int> rerouted{0};
};
static_assert(std::is_standard_layout_v<Device>);

void notified(const ma_device_notification* notification) {
    auto* device = reinterpret_cast<Device*>(notification->pDevice->pUserData);
    if (notification->type == ma_device_notification_type_rerouted) ++device->rerouted;
    if (notification->type == ma_device_notification_type_stopped && !device->closing) device->lost = true;
}

std::string text_of(const game::Presented& call, std::size_t i) {
    if (i < call.arguments.size()) {
        if (const auto* text = std::get_if<std::string>(&call.arguments[i])) return *text;
    }
    throw std::invalid_argument("argument " + std::to_string(i + 1) + " is not text");
}
float number_of(const game::Presented& call, std::size_t i, std::optional<float> otherwise = {}) {
    if (i < call.arguments.size()) {
        if (const auto* x = std::get_if<float>(&call.arguments[i])) return *x;
        if (const auto* x = std::get_if<std::int32_t>(&call.arguments[i])) return static_cast<float>(*x);
    }
    if (otherwise) return *otherwise;
    throw std::invalid_argument("argument " + std::to_string(i + 1) + " is not a number");
}
std::int32_t integer_of(const game::Presented& call, std::size_t i) {
    if (i < call.arguments.size()) {
        if (const auto* x = std::get_if<std::int32_t>(&call.arguments[i])) return *x;
    }
    throw std::invalid_argument("argument " + std::to_string(i + 1) + " is not an int");
}
game::Vec3 point_of(const game::Presented& call, std::size_t i) {
    if (i < call.arguments.size()) {
        if (const auto* x = std::get_if<game::Vec3>(&call.arguments[i])) return *x;
    }
    throw std::invalid_argument("argument " + std::to_string(i + 1) + " is not a Vector");
}
bool flag_of(const game::Presented& call, std::size_t i) {
    if (i < call.arguments.size()) {
        if (const auto* x = std::get_if<bool>(&call.arguments[i])) return *x;
    }
    return false;
}

// Levels are written with one decimal in the files and passed as floats by scripts.
bool same_level(float a, float b) { return std::abs(a - b) < 0.001f; }

// Where an ambient sound plays from: the point of its outline nearest to p in x and y at p's
// height, or p itself inside a closed outline, so that it is heard whole there and fades with
// distance outside. The maps give an outline and a file, no volume or range (chosen, probe 43).
game::Vec3 nearest(const content::E4mShape& shape, game::Vec3 p) {
    const auto& points = shape.points;
    bool inside = false;
    float best = INFINITY;
    game::Vec3 found = p;
    const std::size_t edges = shape.closed ? points.size() : points.size() - 1;
    for (std::size_t i = 0; i < edges && points.size() > 1; ++i) {
        const auto& a = points[i];
        const auto& b = points[(i + 1) % points.size()];
        if ((a[1] > p[1]) != (b[1] > p[1]) && p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0]) inside = !inside;
        const float dx = b[0] - a[0], dy = b[1] - a[1], length = dx * dx + dy * dy;
        const float t = length > 0 ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / length, 0.0f, 1.0f) : 0.0f;
        const float x = a[0] + t * dx, y = a[1] + t * dy, distance = (x - p[0]) * (x - p[0]) + (y - p[1]) * (y - p[1]);
        if (distance < best) best = distance, found = {x, y, p[2]};
    }
    if (points.size() == 1) found = {points[0][0], points[0][1], p[2]};
    return shape.closed && inside ? p : found;
}
}

struct Player::State {
    std::vector<std::filesystem::path> roots;
    Options options;
    ma_context context{};
    bool has_context = false, has_engine = false;
    Device device;
    ma_sound_group buses[4]{};
    std::size_t made_buses = 0;
    game::Vec3 listener{};

    std::vector<std::unique_ptr<Voice>> samples;  // In the order started.
    struct Ambient {
        content::E4mShape shape;
        std::unique_ptr<Voice> voice;
    };
    std::vector<Ambient> ambients;
    std::deque<std::string> comments;  // Waiting for the one playing to end.
    std::unique_ptr<Voice> comment;
    std::unique_ptr<Voice> video;
    std::unique_ptr<Voice> heart;
    Pulse pulse = Pulse::silent;

    std::optional<std::vector<Soundtrack>> soundtracks;
    const Soundtrack* soundtrack = nullptr;
    std::size_t piece = 0;
    std::optional<std::size_t> previous, queued;
    std::unique_ptr<Voice> music, fading;

    std::optional<std::vector<Voiced>> answers, screams;
    std::map<std::string, std::size_t> turns;  // The sample a command or reason gives next.
    bool paused = false;

    std::optional<std::uint64_t> generation;  // Of the world last pumped; none after load_map.
    std::size_t consumed = 0;
    std::vector<Started> started;
    std::vector<std::string> diagnostics;
    int rerouted = 0;

    ~State() {
        // Sounds before their buses, buses before the engine.
        samples.clear();
        ambients.clear();
        comment.reset();
        video.reset();
        heart.reset();
        music.reset();
        fading.reset();
        device.closing = true;
        for (std::size_t i = made_buses; i-- > 0;) ma_sound_group_uninit(&buses[i]);
        if (has_engine) ma_engine_uninit(&device.engine);
        if (has_context) ma_context_uninit(&context);
    }

    void diagnose(std::string line) { diagnostics.push_back(std::move(line)); }

    // A file as a sound on a bus, not yet started; null, diagnosed, if it cannot be read.
    std::unique_ptr<Voice> open(const std::string& logical, Bus bus, bool spatial) {
        auto voice = std::make_unique<Voice>();
        voice->file = logical;
        voice->bus = bus;
        try {
            content::read_logical(roots, logical, [&](std::vector<std::byte> bytes) {
                // The comments are MPEG-1 program streams, which start with a pack header.
                const bool video = bytes.size() >= 4 && bytes[0] == std::byte{0} && bytes[1] == std::byte{0} && bytes[2] == std::byte{1} &&
                                   bytes[3] == std::byte{0xBA};
                voice->bytes = video ? mpeg_audio(bytes) : std::move(bytes);
                open_decoder(voice->decoder, voice->bytes);
            });
        } catch (const content::Error& error) {
            diagnose(error.what());
            return nullptr;
        }
        voice->decoding = true;
        // No sound changes pitch. Saying so spares a sound at the mix's rate the resampler, which
        // would delay it by two frames.
        const ma_uint32 flags = MA_SOUND_FLAG_NO_PITCH | (spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
        if (ma_sound_init_from_data_source(&device.engine, &voice->decoder, flags, &buses[static_cast<int>(bus)], &voice->sound) != MA_SUCCESS) {
            diagnose(logical + ": cannot be mixed");
            return nullptr;
        }
        voice->initialized = true;
        if (spatial) {
            ma_sound_set_attenuation_model(&voice->sound, ma_attenuation_model_linear);
            ma_sound_set_min_distance(&voice->sound, reference_distance);
            ma_sound_set_max_distance(&voice->sound, max_distance);
            ma_sound_set_doppler_factor(&voice->sound, 0);  // Chosen without evidence (probe 43).
        }
        return voice;
    }

    void start(Voice& voice) {
        ma_sound_start(&voice.sound);
        started.push_back({ma_engine_get_time_in_pcm_frames(&device.engine), voice.file, voice.bus, voice.number});
    }

    Voice* sample(std::int32_t number) {
        if (number == 0) return nullptr;
        for (const auto& voice : samples) {
            if (voice->number == number) return voice.get();
        }
        return nullptr;
    }

    Voice* play_sample(const std::string& logical, std::int32_t number, std::optional<game::Vec3> at, bool loop) {
        std::unique_ptr<Voice> voice = open(logical, at ? Bus::spatial : Bus::sound, at.has_value());
        if (!voice) return nullptr;
        voice->number = number;
        ma_sound_set_looping(&voice->sound, loop);
        if (at) set_position(voice->sound, *at);
        if (samples.size() >= max_samples) {
            const auto oldest = std::ranges::find_if(samples, [](const auto& v) { return !ma_sound_is_looping(&v->sound); });
            if (oldest == samples.end()) {
                diagnose(logical + ": not played, " + std::to_string(max_samples) + " repeating samples play");
                return nullptr;
            }
            samples.erase(oldest);
        }
        start(*voice);
        return samples.emplace_back(std::move(voice)).get();
    }

    // A voice's file: the language's, where Data keeps its units' answers and the mission
    // briefings, else the root's own, where Data keeps its screams and LA Mod its answers; none if
    // neither exists. The executable names the briefings "mod:/Audio/FX/Voices/Mission/ID_%.2d.wav"
    // and Data has them only in Lang/<language>, so the original looks there too (how is not
    // known, probe 51). The lists name files in other case than Data has them, COMMAND_05.wav
    // for command_05.wav, so they are found by find_any_case and named as they are spelled.
    std::optional<std::string> voice_file(const std::string& path) {
        for (std::string logical : {"mod:Lang/" + options.language + "/" + path, "mod:" + path}) {
            try {
                if (std::optional<std::string> spelled = content::find_any_case(roots, logical)) return spelled;
            } catch (const content::Error&) {
            }
        }
        return {};
    }

    // Specs/audiocommands.xml or Specs/audioscreams.xml, read once.
    const std::vector<Voiced>& voiced(std::optional<std::vector<Voiced>>& list, const char* logical, std::string_view element) {
        if (!list) {
            try {
                list = content::read_logical(roots, logical, [&](std::vector<std::byte> bytes) { return read_voiced(bytes, element); });
            } catch (const content::Error& error) {
                diagnose(error.what());
                list.emplace();
            }
        }
        return *list;
    }

    // The sample a command or reason lists, from the voice the call names, or none if the list
    // names none or the person has no voice. Its samples take turns: which the original picks is
    // not known (probe 51).
    //
    // A voice is a folder of Audio/FX/voices by the person's prototype's Gender, 0 to 2 for
    // man, woman and child, and its Voice, from 0. Data has man/0 to 2, woman/0 and child/0; a
    // Voice of -1, or one without a folder, speaks from folder 0, as the executable holds
    // "mod:Audio/FX/voices/man/0/flee01.wav" and its woman/0 twin, and an animal, Gender 3, is
    // silent (chosen without evidence, probe 51).
    std::optional<std::string> spoken(const std::vector<Voiced>& list, const game::Presented& call) {
        const std::string name = game::lower(text_of(call, 0));
        const auto found = std::ranges::find_if(list, [&](const Voiced& v) { return game::lower(v.name) == name; });
        const std::int32_t gender = integer_of(call, 1), voice = integer_of(call, 2);
        if (found == list.end() || found->files.empty() || gender < 0 || gender > 2) return {};
        std::size_t& turn = turns[name];
        const std::string& file = found->files[turn++ % found->files.size()];
        const std::string kind = std::array{"man", "woman", "child"}[static_cast<std::size_t>(gender)];
        for (const std::int32_t folder : {std::max(voice, 0), 0}) {
            if (auto logical = voice_file("Audio/FX/voices/" + kind + "/" + std::to_string(folder) + "/" + file)) return logical;
        }
        diagnose("no " + kind + " voice has " + file);
        return {};
    }

    void play_comment() {
        while (!comment && !comments.empty()) {
            const std::string logical = "mod:Lang/" + options.language + "/Supervisor/" + comments.front() + ".mpg";
            comments.pop_front();
            comment = open(logical, Bus::speech, false);
            if (comment) start(*comment);
        }
    }

    void load_soundtracks() {
        if (soundtracks) return;
        try {
            soundtracks = content::read_logical(roots, "mod:Audio/Soundtracks/soundtracks.xml", [](std::vector<std::byte> bytes) { return read_soundtracks(bytes); });
        } catch (const content::Error& error) {
            diagnose(error.what());
            soundtracks.emplace();
        }
    }

    std::optional<std::size_t> piece_at(float level) const {
        for (std::size_t i = 0; i < soundtrack->pieces.size(); ++i) {
            if (same_level(soundtrack->pieces[i].level, level)) return i;
        }
        return {};
    }

    // Plays a piece of the soundtrack: from its start, or fading in at the time the piece playing
    // has reached, which fades out.
    void play_piece(std::size_t index, bool sync) {
        const Piece& next = soundtrack->pieces[index];
        float at = 0;
        if (music && sync) ma_sound_get_cursor_in_seconds(&music->sound, &at);
        if (music) previous = piece;
        fading.reset();
        if (music && sync) {
            ma_sound_stop_with_fade_in_milliseconds(&music->sound, fade_ms);
            fading = std::move(music);
        }
        music = open(next.file, Bus::music, false);
        piece = index;
        queued.reset();
        if (!music) return;
        // A piece whose next is itself repeats without a gap.
        ma_sound_set_looping(&music->sound, next.next == next.id);
        if (sync) {
            ma_uint32 rate = 0;
            ma_decoder_get_data_format(&music->decoder, nullptr, nullptr, &rate, nullptr, 0);
            ma_sound_seek_to_pcm_frame(&music->sound, static_cast<ma_uint64>(at * static_cast<float>(rate)));
            ma_sound_set_fade_in_milliseconds(&music->sound, 0, 1, fade_ms);
        }
        start(*music);
    }

    void stop_music() {
        music.reset();
        fading.reset();
        soundtrack = nullptr;
        previous.reset();
        queued.reset();
    }

    // What follows a piece that has ended: a level asked for without a transition, else its next.
    void piece_ended() {
        const Piece& ended = soundtrack->pieces[piece];
        std::optional<std::size_t> next = queued;
        if (!next && ended.next == "prev") next = previous;
        if (!next && ended.next != "stop" && ended.next != "prev") {
            for (std::size_t i = 0; i < soundtrack->pieces.size(); ++i) {
                if (soundtrack->pieces[i].id == ended.next) next = i;
            }
            if (!next) diagnose("soundtrack '" + soundtrack->name + "' has no piece '" + ended.next + "'");
        }
        if (!next) return stop_music();
        play_piece(*next, false);
    }

    void set_music_level(float level) {
        if (!soundtrack) return diagnose("music level " + std::to_string(level) + " with no soundtrack playing");
        const std::optional<std::size_t> target = piece_at(level);
        if (!target) return diagnose("soundtrack '" + soundtrack->name + "' has no piece for level " + std::to_string(level));
        if (*target == piece && music) {
            queued.reset();
            return;
        }
        const auto& transitions = soundtrack->pieces[piece].transitions;
        const auto transition = std::ranges::find_if(transitions, [&](const Transition& t) { return same_level(t.level, level); });
        if (transition != transitions.end() || !music) return play_piece(*target, transition != transitions.end() && transition->sync);
        // A level the piece playing lists no transition to waits for it to end (chosen, probe 42).
        queued = target;
        ma_sound_set_looping(&music->sound, false);
    }

    void play_soundtrack(const std::string& name, float level) {
        load_soundtracks();
        stop_music();
        for (const Soundtrack& candidate : *soundtracks) {
            if (candidate.name == name) soundtrack = &candidate;
        }
        if (!soundtrack) return diagnose("no soundtrack '" + name + "'");
        const std::optional<std::size_t> first = piece_at(level);
        if (!first) return diagnose("soundtrack '" + name + "' has no piece for level " + std::to_string(level));
        play_piece(*first, false);
    }

    void apply(const game::Presented& call) {
        const std::string& name = call.call;
        if (name == "Audio::PlaySoundtrack") {
            // The second argument, 0.0 wherever a script passes one, is taken for the level to
            // start at (probe 42).
            play_soundtrack(text_of(call, 0), number_of(call, 1, 0.0f));
        } else if (name == "Audio::SetMusicLevel") {
            set_music_level(number_of(call, 0));
        } else if (name == "Audio::PlaySample") {
            play_sample(text_of(call, 0), call.result, {}, false);
        } else if (name == "Audio::PlaySample3D") {
            play_sample(text_of(call, 0), call.result, point_of(call, 1), flag_of(call, 2));
        } else if (name == "Audio::StopSample") {
            const std::int32_t number = integer_of(call, 0);
            std::erase_if(samples, [&](const auto& voice) { return voice->number == number; });
        } else if (name == "Audio::UpdatePos") {
            if (Voice* voice = sample(integer_of(call, 0))) set_position(voice->sound, point_of(call, 1));
        } else if (name == "Audio::SetVolume") {
            if (Voice* voice = sample(integer_of(call, 0))) ma_sound_set_volume(&voice->sound, number_of(call, 1));
        } else if (name == "GameObject::AttachSound") {
            if (Voice* voice = sample(integer_of(call, 0))) voice->owner = call.object;
        } else if (name == "GameObject::UnattachSound") {
            if (Voice* voice = sample(integer_of(call, 0))) voice->owner.reset();
        } else if (name == "Game::StopAmbientSound") {
            for (Ambient& ambient : ambients) {
                if (ambient.shape.name == text_of(call, 0)) ambient.voice.reset();
            }
        } else if (name == "Game::SetAmbientSoundVolumeByName") {
            for (Ambient& ambient : ambients) {
                if (ambient.shape.name == text_of(call, 0) && ambient.voice) ma_sound_set_volume(&ambient.voice->sound, number_of(call, 1));
            }
        } else if (name == "Mission::PlayComment") {
            // One comment speaks at a time; the next waits for it (chosen, probe 45).
            comments.push_back(text_of(call, 0));
            play_comment();
        } else if (name == "ScriptInterface::ShowTutorialInstruction" || name == "ScriptInterface::CloseTutorialInstruction") {
            // The instruction before, read out so far, ends with its window.
            std::erase_if(samples, [&](const auto& voice) { return voice->instruction; });
            if (name.ends_with("ShowTutorialInstruction")) {
                if (Voice* voice = play_sample("mod:Lang/" + options.language + "/tutorial/" + text_of(call, 0) + ".wav", call.result, {}, false)) voice->instruction = true;
            }
        } else if (name == "acknowledge") {
            // Heard wherever the camera is, as a radio answer (chosen, probe 51).
            if (const auto file = spoken(voiced(answers, "mod:Specs/audiocommands.xml", "command"), call)) play_sample(*file, 0, {}, false);
        } else if (name == "scream") {
            if (const auto file = spoken(voiced(screams, "mod:Specs/audioscreams.xml", "reason"), call)) {
                if (Voice* voice = play_sample(*file, 0, point_of(call, 3), false)) voice->owner = call.object;
            }
        } else if (name == "siren") {
            // A loop at the vehicle, following it until its blue lights go off or it is deleted.
            const bool on = flag_of(call, 1);
            std::erase_if(samples, [&](const auto& voice) { return voice->siren && voice->owner == call.object; });
            if (on) {
                if (Voice* voice = play_sample(text_of(call, 0), 0, point_of(call, 2), true)) {
                    voice->owner = call.object;
                    voice->siren = true;
                }
            }
        } else if (name == "briefing") {
            const std::int32_t mission = integer_of(call, 0);
            const std::string file = std::string("Audio/FX/Voices/Mission/ID_") + (mission < 10 ? "0" : "") + std::to_string(mission) + ".wav";
            if (const auto logical = voice_file(file)) {
                if (Voice* voice = play_sample(*logical, 0, {}, false)) voice->briefing = true;
            } else diagnose("'mod:" + file + "' not found, nor in Lang/" + options.language);
        }
    }

    // Paused, the buses stop, and what they carry with them, where it was.
    void pause(bool now) {
        if (now == paused) return;
        paused = now;
        for (std::size_t i = 0; i < made_buses; ++i) now ? ma_sound_group_stop(&buses[i]) : ma_sound_group_start(&buses[i]);
    }

    // Moves the music, comments and finished samples on.
    void advance() {
        std::erase_if(samples, [](const auto& voice) { return voice->ended(); });
        if (fading && fading->ended()) fading.reset();
        if (comment && comment->ended()) comment.reset();
        play_comment();
        if (soundtrack && music && music->ended()) piece_ended();
    }

    void place_ambients() {
        for (Ambient& ambient : ambients) {
            if (ambient.voice) set_position(ambient.voice->sound, nearest(ambient.shape, listener));
        }
    }
};

Player::Player(std::vector<std::filesystem::path> roots, Options options) : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.roots = std::move(roots);
    state.options = std::move(options);
    ma_engine_config config = ma_engine_config_init();
    config.channels = 2;
    config.sampleRate = state.options.sample_rate;
    config.listenerCount = 1;
    config.noDevice = state.options.output == Output::none;
    config.notificationCallback = notified;
    if (state.options.output == Output::null_device) {
        const ma_backend null_backend = ma_backend_null;
        if (ma_context_init(&null_backend, 1, nullptr, &state.context) != MA_SUCCESS) throw std::runtime_error("cannot start miniaudio's null backend");
        state.has_context = true;
        config.pContext = &state.context;
    }
    if (ma_engine_init(&config, &state.device.engine) != MA_SUCCESS) throw std::runtime_error("cannot open the sound output");
    state.has_engine = true;
    // A bus is a node of its own that would otherwise be placed against the listener, and
    // resample, delaying what it carries by a frame.
    for (; state.made_buses < 4; ++state.made_buses) {
        if (ma_sound_group_init(&state.device.engine, MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &state.buses[state.made_buses]) != MA_SUCCESS) {
            throw std::runtime_error("cannot make a sound bus");
        }
    }
    ma_engine_listener_set_world_up(&state.device.engine, 0, 0, 1, 0);
}

Player::~Player() = default;

void Player::load_map(const content::E4mMap& map) {
    State& state = *state_;
    state.generation.reset();
    state.ambients.clear();
    for (const content::E4mAmbientSound& ambient : map.ambient_sounds) {
        // The map names a file of Audio/Ambient, which the original's executable searches as
        // "mod:/Audio/Ambient/*.wav".
        std::unique_ptr<Voice> voice = state.open("mod:Audio/Ambient/" + ambient.sound, Bus::spatial, true);
        if (voice) {
            ma_sound_set_looping(&voice->sound, true);
            set_position(voice->sound, nearest(ambient, state.listener));
            state.start(*voice);
        }
        state.ambients.push_back({ambient, std::move(voice)});
    }
}

void Player::pump(game::Session& session) {
    State& state = *state_;
    if (session.generation() != state.generation) {
        state.generation = session.generation();
        state.consumed = 0;
        state.samples.clear();
        state.comments.clear();
        state.comment.reset();
        set_pulse(Pulse::silent);
        state.stop_music();
    }
    // Everything pauses with the game, music and comments too (chosen without evidence, probe 51).
    state.pause(session.paused());
    const std::vector<game::Presented>& calls = session.presented();
    for (; state.consumed < calls.size(); ++state.consumed) apply(calls[state.consumed]);
    follow(session.world());
    state.advance();

    // A default device that changed is followed by miniaudio; one that stopped by itself, gone
    // with no default to follow, is started again once each pump until it runs.
    if (const int rerouted = state.device.rerouted; rerouted != state.rerouted) {
        state.rerouted = rerouted;
        state.diagnose("the sound output moved to the new default device");
    }
    if (state.device.lost.exchange(false)) {
        if (ma_engine_start(&state.device.engine) == MA_SUCCESS) state.diagnose("the sound output stopped and was started again");
        else state.device.lost = true;
    }
}

void Player::follow(const game::World& world) {
    State& state = *state_;
    std::erase_if(state.samples, [&](const auto& voice) { return voice->owner && !game::alive(world, *voice->owner); });
    for (const auto& voice : state.samples) {
        if (!voice->owner) continue;
        if (const auto* position = world.registry.try_get<game::Position>(*voice->owner)) set_position(voice->sound, position->value);
    }
}

void Player::apply(const game::Presented& call) {
    try {
        state_->apply(call);
    } catch (const std::invalid_argument& error) {
        state_->diagnose(call.call + ": " + error.what());
    }
}

void Player::play_video(const std::string& logical, bool repeat) {
    State& state = *state_;
    state.video.reset();
    if (logical.empty()) return;
    state.video = state.open(logical, Bus::speech, false);
    if (!state.video) return;
    ma_sound_set_looping(&state.video->sound, repeat);
    state.start(*state.video);
}

void Player::play_at(const std::string& logical, game::Vec3 at) { state_->play_sample(logical, 0, at, false); }

void Player::set_pulse(Pulse pulse) {
    State& state = *state_;
    if (pulse == state.pulse) return;
    state.pulse = pulse;
    state.heart.reset();
    if (pulse == Pulse::silent) return;
    const bool beating = pulse == Pulse::beating;
    state.heart = state.open(beating ? "mod:Audio/FX/misc/72_ecg_heartbeat.wav" : "mod:Audio/FX/misc/73_ecg_flatline.wav", Bus::sound, false);
    if (!state.heart) return;
    ma_sound_set_looping(&state.heart->sound, beating);
    state.start(*state.heart);
}

void Player::end_briefing() {
    std::erase_if(state_->samples, [](const auto& voice) { return voice->briefing; });
}

void Player::set_listener(game::Vec3 position, game::Vec3 forward) {
    State& state = *state_;
    state.listener = position;
    ma_engine_listener_set_position(&state.device.engine, 0, position[0], position[2], -position[1]);
    ma_engine_listener_set_direction(&state.device.engine, 0, forward[0], forward[2], -forward[1]);
    state.place_ambients();
}

void Player::set_volume(Bus bus, float volume) { ma_sound_group_set_volume(&state_->buses[static_cast<int>(bus)], volume); }

void Player::render(std::span<float> out) {
    State& state = *state_;
    if (state.options.output != Output::none) throw std::logic_error("render mixes only without a device");
    ma_engine_read_pcm_frames(&state.device.engine, out.data(), out.size() / 2, nullptr);
    state.advance();
}

std::uint32_t Player::sample_rate() const { return ma_engine_get_sample_rate(&state_->device.engine); }
const std::vector<Started>& Player::started() const { return state_->started; }

std::size_t Player::playing() const {
    const State& state = *state_;
    return state.samples.size() + (state.music ? 1 : 0) + (state.fading ? 1 : 0) + (state.comment ? 1 : 0);
}

const std::vector<std::string>& Player::diagnostics() const { return state_->diagnostics; }
}
