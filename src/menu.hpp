#pragma once
#include "content/strings.hpp"
#include "content/units.hpp"
#include "gpu.hpp"
#include "audio/player.hpp"
#include "hud.hpp"
#include "hud_buttons.hpp"
#include "overlay.hpp"
#include "play.hpp"
#include "video.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the player chose in the main menu, or how a mission played from it ended.
enum class MenuChoice {
    close,         // The window closed, or Back to Windows.
    resume,        // Continue Game.
    main_menu,     // Main Menu, on a finished mission's results.
    new_campaign,
};

// The game's screens outside its missions, drawn from its own files in the window the missions
// share: the videos, the main menu and the loading screens. The files lay a screen out at 1024 by
// 768 units; it is scaled to fit the window, in its middle (chosen without evidence of what the
// original does at other shapes).
class Menu {
public:
    explicit Menu(std::vector<std::filesystem::path> roots);

    // Plays a video to its end, or until Escape, Space, Enter or a click skips it. One that cannot
    // be played is logged and passed over. Returns false if the window closed.
    bool film(const std::string& logical);
    // The main menu, until the player chooses. in_game offers Continue Game, which Escape chooses
    // too. Buttons for what is not built are disabled.
    MenuChoice choose(bool in_game);
    // Before a campaign mission loads: its video, then its loading screen, which stays in the
    // window. Returns false if the window closed.
    bool introduce(const content::CampaignMission& mission);
    // The loading screen last introduced, with the mission's briefing. progress is the share
    // loaded; at 1 the screen offers Continue.
    void draw_loading(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high, float progress);
    // Whether an event chooses the loading screen's Continue: a click on it, Space or Enter.
    bool continues(const SDL_Event& event);

    Gpu gpu;
    Overlay overlay;
    UiPainter painter;

private:
    // Draws a frame over black. contents gets the window's size in its own units.
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high, const std::function<void(ImDrawList&, ImVec2 size)>& contents);
    void open(std::optional<Video>& video, const std::string& logical, bool repeat);
    // The enabled button the mouse is on, or null.
    const HudButton* under_mouse() const;
    // Follows the mouse. Returns the button a left click ended on, if it began there too.
    std::optional<std::string> clicked(const SDL_Event& event);
    // The state an enabled button is drawn in.
    std::string_view state_of(std::string_view id) const;

    std::vector<std::filesystem::path> roots_;
    content::GameStrings strings_;
    bool has_campaign_ = false;
    std::optional<audio::Player> sound_;  // Of the videos.
    std::vector<HudButton> buttons_;      // The enabled ones of the screen last drawn.
    std::optional<std::string> held_;     // The button a press began on.
    ImVec2 mouse_{};
    std::string loading_, briefing_;      // The loading screen's image and the name of its text.
};

// The game from its start, as the original runs: the 16 tons logo and the intro, then the main
// menu and what is played from it, until the player leaves. options says the roots and where the
// quick save goes; it names no map.
void launch(const PlayOptions& options);
