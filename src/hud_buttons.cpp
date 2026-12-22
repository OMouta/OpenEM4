#include "hud_buttons.hpp"
#include "content/error.hpp"
#include <algorithm>

std::vector<HudButton> navigator_buttons(std::span<const content::UiPlaced> navigator, std::span<const std::string> commands, std::span<const std::string> equipment,
                                         bool equipment_open) {
    std::vector<HudButton> out;
    for (const Department& department : departments) {
        if (const content::UiPlaced* button = content::find(navigator, department.id)) out.push_back({std::string(department.key), *button});
    }
    if (const content::UiPlaced* pause = content::find(navigator, "btnSpeed0")) out.push_back({"pause", *pause});
    for (std::size_t i = 0; i < std::size(hud_speeds); ++i) {
        if (const content::UiPlaced* speed = content::find(navigator, "btnSpeed" + std::to_string(i + 1))) {
            out.push_back({"speed " + std::to_string(hud_speeds[i]), *speed});
        }
    }
    const auto fill = [&](const std::string& slots, std::size_t first, std::span<const std::string> names) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            const content::UiPlaced* slot = content::find(navigator, slots + std::to_string(first + i));
            if (!slot) break;
            out.push_back({"command " + names[i], *slot});
        }
    };
    const content::UiPlaced* menu = equipment.empty() ? nullptr : content::find(navigator, "button0");
    if (menu) out.push_back({"equipment", *menu});
    if (menu && equipment_open) fill("buttonEqu", 0, equipment);
    else fill("button", menu ? 1 : 0, commands);
    return out;
}

std::vector<content::UiPlaced> browser_row(const content::UiPlaced& list, std::size_t row) {
    const content::UiElement* element = list.element->child("element");
    if (!element) throw content::Error("the vehicle list has no element");
    const float top = list.element->number("contenttopedge") + static_cast<float>(row) * list.element->number("elementheight");
    return content::place(*element, list.x, list.y + top);
}

std::size_t browser_rows(const content::UiPlaced& list) { return static_cast<std::size_t>(list.element->number("numdisplayelements")); }

std::vector<HudButton> browser_buttons(std::span<const content::UiPlaced> browser, std::span<const std::string> units, std::size_t first) {
    std::vector<HudButton> out;
    const content::UiPlaced* list = content::find(browser, "listVehicles");
    if (!list) return out;
    for (std::size_t row = 0; row < browser_rows(*list) && first + row < units.size(); ++row) {
        const std::vector<content::UiPlaced> element = browser_row(*list, row);
        if (const content::UiPlaced* select = content::find(element, "btnSelect")) out.push_back({"unit " + units[first + row], *select});
    }
    for (const content::UiPlaced& placed : browser) {
        if (placed.element->kind == "prev") out.push_back({"browser up", placed});
        if (placed.element->kind == "next") out.push_back({"browser down", placed});
    }
    if (const content::UiPlaced* close = content::find(browser, "btnClose")) out.push_back({"browser close", *close});
    return out;
}

std::vector<HudButton> crew_buttons(std::span<const content::UiPlaced> screen, std::span<const std::string> persons, std::size_t crew) {
    std::vector<HudButton> out;
    const auto add = [&](const std::string& id, std::string key) {
        if (const content::UiPlaced* button = content::find(screen, id)) out.push_back({std::move(key), *button});
    };
    for (std::size_t i = 0; i < persons.size(); ++i) add("bntPotCrewp" + std::to_string(i), "add " + persons[i]);
    for (std::size_t i = 0; i < crew; ++i) add("bntActCrewp" + std::to_string(i), "remove " + std::to_string(i + 1));
    add("btnCountUp", "more");
    add("btnCountDown", "fewer");
    add("btnOk", "send");
    add("btnTargetOk", "send to");
    add("btnCancel", "crew close");
    return out;
}

float window_top(const content::UiElement& window, bool open) {
    if (open) return 0;
    const std::vector<content::UiPlaced> placed = content::place(window, 0, 0);
    const content::UiPlaced* button = content::find(placed, "btnOpen");
    return button ? -button->y : 0;
}

std::vector<HudButton> minimap_buttons(std::span<const content::UiPlaced> minimap, bool open) {
    std::vector<HudButton> out;
    const auto add = [&](std::string_view id, std::string key) {
        if (const content::UiPlaced* button = content::find(minimap, id)) out.push_back({std::move(key), *button});
    };
    add("btnOpen", "minimap");
    if (!open) return out;
    add("radar_map", "map");
    for (int i = 1; i <= 3; ++i) add("radar_position" + std::to_string(i), "view " + std::to_string(i));
    for (const MinimapFilter& filter : minimap_filters) add(filter.id, std::string(filter.key));
    return out;
}

float MinimapPicture::scale() const { return std::min(placed.width / (ground[2] - ground[0]), placed.height / (ground[3] - ground[1])); }

std::array<float, 2> MinimapPicture::at(float x, float y) const {
    return {placed.x + placed.width / 2 + (x - (ground[0] + ground[2]) / 2) * scale(), placed.y + placed.height / 2 - (y - (ground[1] + ground[3]) / 2) * scale()};
}

std::array<float, 2> MinimapPicture::ground_at(float x, float y) const {
    return {std::clamp((ground[0] + ground[2]) / 2 + (x - placed.x - placed.width / 2) / scale(), ground[0], ground[2]),
            std::clamp((ground[1] + ground[3]) / 2 - (y - placed.y - placed.height / 2) / scale(), ground[1], ground[3])};
}

std::vector<HudButton> objectives_buttons(std::span<const content::UiPlaced> window, bool open) {
    std::vector<HudButton> out;
    if (const content::UiPlaced* button = content::find(window, open ? "btnClose" : "btnOpen")) out.push_back({"objectives", *button});
    return out;
}

std::vector<HudButton> result_buttons(std::span<const content::UiPlaced> result, bool from_menu) {
    std::vector<HudButton> out;
    if (const content::UiPlaced* button = content::find(result, "btnNextMission")) out.push_back({"next", *button});
    if (const content::UiPlaced* button = from_menu ? content::find(result, "btnMainMenu") : nullptr) out.push_back({"main menu", *button});
    return out;
}

const std::string* tooltip_at(std::span<const content::UiPlaced> drawn, float x, float y) {
    for (auto entry = drawn.rbegin(); entry != drawn.rend(); ++entry) {
        const std::string* tooltip = entry->element->attribute("tooltip");
        if (tooltip && entry->contains(x, y)) return tooltip;
    }
    return nullptr;
}

const HudButton* button_at(std::span<const HudButton> buttons, float x, float y) {
    for (auto button = buttons.rbegin(); button != buttons.rend(); ++button) {
        if (button->placed.contains(x, y)) return &*button;
    }
    return nullptr;
}
