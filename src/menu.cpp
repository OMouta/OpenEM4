#include "menu.hpp"
#include "content/dialog.hpp"
#include "content/files.hpp"
#include "imgui.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {
// Where a screen of 1024 by 768 units goes in a window.
struct Fit {
    float scale, x, y;
};

Fit fit(ImVec2 window) {
    const float scale = std::min(window.x / 1024, window.y / 768);
    return {scale, (window.x - 1024 * scale) / 2, (window.y - 768 * scale) / 2};
}

// Moves what draw adds to the list, laid out in a screen's units, to where the screen goes.
template <typename Draw>
void draw_fitted(ImDrawList& list, const Fit& to, Draw&& draw) {
    const int first = list.VtxBuffer.Size;
    draw();
    for (int i = first; i < list.VtxBuffer.Size; ++i) {
        ImVec2& at = list.VtxBuffer[i].pos;
        at = {to.x + at.x * to.scale, to.y + at.y * to.scale};
    }
}

void draw_video(ImDrawList& list, const Video& video, ImVec2 low, ImVec2 high) {
    list.AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(video.texture))), low, high);
}

std::string id_of(const content::UiPlaced& placed) {
    const std::string* id = placed.element->attribute("id");
    return id ? *id : std::string();
}
}

Menu::Menu(std::vector<std::filesystem::path> roots)
    : gpu(false, 1280, 800), overlay(gpu, SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window), gpu.window), painter(gpu.device, roots), roots_(std::move(roots)),
      strings_(content::load_game_strings(roots_, "en")) {
    overlay.set_visible(false);
    try {
        has_campaign_ = content::first_mission(roots_).has_value();
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No campaign: %s", error.what());
    }
    try {
        sound_.emplace(roots_, audio::Options{.output = audio::Output::device});
    } catch (const std::runtime_error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Videos play without sound: %s", error.what());
    }
}

void Menu::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high,
                const std::function<void(ImDrawList&, ImVec2 size)>& contents) {
    overlay.draw(commands, surface, wide, high, {}, {}, {}, [&] {
        ImDrawList& list = *ImGui::GetBackgroundDrawList();
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        list.AddRectFilled({0, 0}, size, IM_COL32_BLACK);
        contents(list, size);
    });
}

void Menu::open(std::optional<Video>& video, const std::string& logical, bool repeat) {
    try {
        video.emplace(gpu, roots_, logical, repeat);
        if (sound_) sound_->play_video(logical, repeat);
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Video not played: %s", error.what());
    }
}

const HudButton* Menu::under_mouse() const {
    int wide = 0, high = 0;
    SDL_GetWindowSize(gpu.window, &wide, &high);
    const Fit at = fit({static_cast<float>(std::max(wide, 1)), static_cast<float>(std::max(high, 1))});
    return button_at(buttons_, (mouse_.x - at.x) / at.scale, (mouse_.y - at.y) / at.scale);
}

std::optional<std::string> Menu::clicked(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION) mouse_ = {event.motion.x, event.motion.y};
    if ((event.type != SDL_EVENT_MOUSE_BUTTON_DOWN && event.type != SDL_EVENT_MOUSE_BUTTON_UP) || event.button.button != SDL_BUTTON_LEFT) return {};
    mouse_ = {event.button.x, event.button.y};
    const HudButton* on = under_mouse();
    const std::optional<std::string> key = on ? std::optional(on->key) : std::nullopt;
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        held_ = key;
        return {};
    }
    return std::exchange(held_, std::nullopt) == key ? key : std::nullopt;
}

std::string_view Menu::state_of(std::string_view id) const {
    const HudButton* under = under_mouse();
    if (!under || under->key != id) return "normal";
    return held_ == id ? "pressed" : "highlighted";
}

bool Menu::film(const std::string& logical) {
    std::optional<Video> video;
    open(video, logical, false);
    if (!video) return true;
    const bool stayed = gpu.present_loop(
        [&](const SDL_Event& event) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) return false;
            if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat) return true;
            return event.key.key != SDLK_ESCAPE && event.key.key != SDLK_SPACE && event.key.key != SDLK_RETURN;
        },
        [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high) {
            video->advance(commands);
            draw(commands, surface, wide, high, [&](ImDrawList& list, ImVec2 size) {
                const float across = static_cast<float>(video->width), down = static_cast<float>(video->height);
                const float scale = std::min(size.x / across, size.y / down);
                const ImVec2 low{(size.x - across * scale) / 2, (size.y - down * scale) / 2};
                draw_video(list, *video, low, {low.x + across * scale, low.y + down * scale});
            });
            return !video->ended();
        });
    if (sound_) sound_->play_video({}, false);
    return stayed;
}

MenuChoice Menu::choose(bool in_game) {
    // The background: a video, and an image over it.
    const content::UiElement* behind = painter.dialog("base:UI/Game/MainMenu/mainmenu_video.xml");
    std::vector<content::UiPlaced> background;
    if (behind) background = content::place(*behind, 0, 0);
    std::optional<Video> video;
    for (const content::UiPlaced& entry : background) {
        const std::string* source = entry.element->kind == "staticvideo" ? entry.element->attribute("source") : nullptr;
        if (source) open(video, *source, true);
    }

    bool campaign = false;  // The campaign's page is open rather than the first.
    std::optional<MenuChoice> chosen;
    const auto enabled = [&](std::string_view id) {
        if (campaign) return id == "btnCancel" || (id == "btnNewCampaign" && has_campaign_);
        return id == "startgame" || id == "quit" || (id == "back2game" && in_game);
    };
    const auto press = [&](std::string_view id) {
        if (id == "startgame") campaign = true;
        else if (id == "btnCancel") campaign = false;
        else if (id == "btnNewCampaign") chosen = MenuChoice::new_campaign;
        else if (id == "back2game") chosen = MenuChoice::resume;
        else if (id == "quit") chosen = MenuChoice::close;
    };
    // What the middle of the first page says of the button under the mouse.
    const auto about = [](std::string_view id) -> std::string {
        if (id == "startgame") return "ID_MAININFO_CAMPAIGN_DELUXE";
        if (id == "quit") return "ID_MAININFO_BACK2WINDOWS";
        if (id == "back2game") return "ID_MAININFO_BACK2GAME";
        return {};
    };
    buttons_.clear();
    held_.reset();
    SDL_GetMouseState(&mouse_.x, &mouse_.y);

    const bool stayed = gpu.present_loop(
        [&](const SDL_Event& event) {
            if (const std::optional<std::string> button = clicked(event)) press(*button);
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !event.key.repeat) {
                if (campaign) campaign = false;
                else if (in_game) chosen = MenuChoice::resume;
            }
            return !chosen;
        },
        [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high) {
            if (video) video->advance(commands);
            draw(commands, surface, wide, high, [&](ImDrawList& list, ImVec2 size) {
                draw_fitted(list, fit(size), [&] {
                    for (const content::UiPlaced& entry : background) {
                        if (entry.element->kind != "staticvideo") painter.draw(list, entry, strings_);
                        else if (video) draw_video(list, *video, {entry.x, entry.y}, {entry.x + entry.width, entry.y + entry.height});
                    }
                    const content::UiElement* page = painter.dialog(campaign ? "base:UI/Game/MainMenu/Campaign/campaignmenu.xml" : "base:UI/Game/MainMenu/mainmenu.xml");
                    if (!page) throw std::runtime_error("The main menu's files cannot be read");
                    const std::vector<content::UiPlaced> placed = content::place(*page, 0, 0);
                    buttons_.clear();
                    for (const content::UiPlaced& entry : placed) {
                        if (const std::string id = id_of(entry); entry.element->kind == "button" && enabled(id)) buttons_.push_back({id, entry});
                    }
                    const HudButton* under = under_mouse();
                    const std::string help = under ? about(under->key) : std::string();
                    for (const content::UiPlaced& entry : placed) {
                        const std::string id = id_of(entry);
                        if (id.starts_with("btnAward") || id == "textVersion") continue;  // No award is granted; the original's own version is not in its files.
                        const bool button = entry.element->kind == "button";
                        painter.draw(list, entry, strings_, button && !enabled(id) ? "disabled" : state_of(id), id == "helpText" ? &help : nullptr);
                    }
                });
            });
            return true;
        });
    if (sound_) sound_->play_video({}, false);
    return stayed ? *chosen : MenuChoice::close;
}

bool Menu::introduce(const content::CampaignMission& mission) {
    if (!mission.video.empty() && !film(mission.video)) return false;
    // Em4.exe names these images and the briefing's string ID_%02i. When it shows the campaign's
    // own is not known: here, for a mission without one.
    char number[16];
    std::snprintf(number, sizeof number, "%02u", mission.index);
    loading_ = std::string("mod:UI/Game/Loading/bg_m") + number + ".dds";
    if (content::trace_logical(roots_, loading_).selected.empty()) loading_ = "mod:UI/Game/Loading/bg_campaign.dds";
    briefing_ = std::string("ID_") + number;
    if (!strings_.find(briefing_)) briefing_ = "ID_LOADING_CAMPAIGN";
    held_.reset();
    return gpu.present_loop([](const SDL_Event&) { return true; },
                            [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high) {
                                draw_loading(commands, surface, wide, high, 0);
                                return false;
                            });
}

void Menu::draw_loading(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 wide, Uint32 high, float progress) {
    const content::UiElement* page = painter.dialog("base:UI/Game/Loading/loading.xml");
    if (!page) throw std::runtime_error("The loading screen's file cannot be read");
    const std::vector<content::UiPlaced> placed = content::place(*page, 0, 0);
    buttons_.clear();
    if (const content::UiPlaced* button = progress >= 1 ? content::find(placed, "btnContinue") : nullptr) buttons_.push_back({"btnContinue", *button});
    draw(commands, surface, wide, high, [&](ImDrawList& list, ImVec2 size) {
        draw_fitted(list, fit(size), [&] {
            // The rest of the page is for loading a saved game.
            for (const content::UiPlaced& entry : placed) {
                const std::string id = id_of(entry);
                if (id == "background") {
                    if (const UiPainter::Image* image = painter.image(loading_)) UiPainter::draw_image(list, *image, {0, 0}, {1024, 768});
                } else if (id == "progressbar") {
                    // Fills as the results' scales do.
                    const std::string* file = entry.element->attribute("image");
                    const UiPainter::Image* image = file ? painter.image(*file) : nullptr;
                    const float across = entry.element->number("imagewidth") * std::clamp(progress, 0.0f, 1.0f);
                    if (image && across > 0) UiPainter::draw_image(list, *image, {entry.x, entry.y}, {entry.x + across, entry.y + entry.height}, IM_COL32_WHITE, {image->width, entry.height});
                } else if (id == "briefing") {
                    painter.draw(list, entry, strings_, "normal", &briefing_);
                } else if (id == "." || (id == "loading" && progress < 1) || (id == "btnContinue" && progress >= 1)) {
                    painter.draw(list, entry, strings_, state_of(id));
                }
            }
        });
    });
}

bool Menu::continues(const SDL_Event& event) {
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) return event.key.key == SDLK_SPACE || event.key.key == SDLK_RETURN;
    return clicked(event).has_value();
}

void launch(const PlayOptions& options) {
    Menu menu(options.roots);
    if (!menu.film("base:Video/16t.mpg") || !menu.film("base:Video/Intro.mpg")) return;
    for (MenuChoice choice = MenuChoice::main_menu;;) {
        if (choice == MenuChoice::main_menu) {
            choice = menu.choose(false);
        } else if (choice == MenuChoice::new_campaign) {
            const std::optional<content::CampaignMission> first = content::first_mission(options.roots);
            if (!menu.introduce(*first)) return;
            PlayOptions mission = options;
            mission.map = first->map;
            mission.mission = first->script;
            choice = play(mission, menu);
        } else {
            return;
        }
    }
}
