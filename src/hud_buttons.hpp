#pragma once
#include "content/dialog.hpp"
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A button of the HUD under the key the stopgap panel gave the same order, which play scripts
// name: "pause", "speed <n>", "command <name>" and "unit <ID>", the equipment menu's "equipment",
// the departments' keys, the vehicle browser's "browser up", "browser down" and "browser close", and
// the crew screen's (crew_buttons).
struct HudButton {
    std::string key;
    content::UiPlaced placed;
};

// The speeds btnSpeed1 to btnSpeed3 set, the panel's x1, x2 and x4; btnSpeed0 pauses. Chosen
// without evidence of the original's rates (probe 52).
inline constexpr int hud_speeds[] = {1, 2, 4};

// The navigator's four department buttons, each opening the vehicle browser on the units of a
// folder of Units/Vehicles, the action of Specs/keys.xml that does the same, and what radar.xml's
// marks of its units start with, before "vehicle" and "person".
struct Department {
    std::string_view id, key, folder, action, mark;
};
inline constexpr Department departments[]{{"btnFireDept", "fire department", "Fire Department", "SwitchBaseFireDept", "firedept"},
                                          {"btnPolice", "police", "Police", "SwitchBasePolice", "police"},
                                          {"btnAmbulance", "ambulance", "Ambulance", "SwitchBaseAmbulance", "ambulance"},
                                          {"btnTHW", "tec", "TEC", "SwitchBaseTHW", "civilprotection"}};

// The navigator's buttons, placed: the departments', btnSpeed0 to btnSpeed3, and the command slots button0 to
// button19 taking the commands in the order given, one each. With equipment to fetch, the first slot
// holds the button of its menu, "equipment", and while that is open the pieces fill buttonEqu0 to
// buttonEqu9, which lie where the other commands do, in their place.
std::vector<HudButton> navigator_buttons(std::span<const content::UiPlaced> navigator, std::span<const std::string> commands, std::span<const std::string> equipment,
                                         bool equipment_open);

// Where row of the vehicle browser's list shows its element: the element under the list's
// contentTopEdge, elementHeight a row.
std::vector<content::UiPlaced> browser_row(const content::UiPlaced& list, std::size_t row);
// How many rows the list shows: its numDisplayElements.
std::size_t browser_rows(const content::UiPlaced& list);
// The vehicle browser's buttons: each row's btnSelect for the units from first on, the list's prev
// and next, and btnClose.
std::vector<HudButton> browser_buttons(std::span<const content::UiPlaced> browser, std::span<const std::string> units, std::size_t first);

// How many persons, and pieces of equipment, the crew screen has places for.
inline constexpr std::size_t crew_places = 6;
// The buttons of the crew screen, VehicleBrowser/VehicleInfo.xml: "add <ID>" on the mini-portrait of
// each person unit the vehicle takes, "remove <seat>", from 1, on each of its crew, "more" and "fewer"
// for how many vehicles go, "send", "send to" and "crew close".
std::vector<HudButton> crew_buttons(std::span<const content::UiPlaced> screen, std::span<const std::string> persons, std::size_t crew);

// Where the objectives window, BaseWindow/basewindow.xml, and the minimap have their tops: at the
// window's top while open; closed, as far above it as btnOpen lies below the dialog's top, so that
// only the row of that button shows (chosen without evidence, probe 52).
float window_top(const content::UiElement& window, bool open);
// The objectives window's btnClose while it is open, else its btnOpen, under the key "objectives".
std::vector<HudButton> objectives_buttons(std::span<const content::UiPlaced> window, bool open);

// The minimap's buttons that show and hide its marks: their IDs in radar.xml, their keys and what the
// files of their pictures in UI/Game/Radar start with.
struct MinimapFilter {
    std::string_view id, key, image;
};
inline constexpr MinimapFilter minimap_filters[]{{"radar_fires", "show fires", "fire"},
                                                 {"radar_injuries", "show casualties", "injuries"},
                                                 {"radar_men", "show persons", "person"},
                                                 {"radar_vehicles", "show vehicles", "vehicles"}};
// The minimap's buttons, radar.xml's: "minimap", its btnOpen, which lies over its btnClose, and while it
// is open "map", its picture, "view 1" to "view 3" and the filters'.
std::vector<HudButton> minimap_buttons(std::span<const content::UiPlaced> minimap, bool open);

// Where a map's ground shows on the minimap. The pictures beside the maps show the rectangle its terrain
// tiles cover, as large as fits in the middle of the place radar.xml has for them: the streets of
// Data's maps lie so on theirs, and so do the units in a picture of the original.
struct MinimapPicture {
    std::array<float, 4> ground;  // Minimum x, minimum y, maximum x, maximum y.
    content::UiPlaced placed;

    // Where a point of the map shows, in the HUD's units.
    std::array<float, 2> at(float x, float y) const;
    // The point of the map shown there, or the nearest on the ground's edge.
    std::array<float, 2> ground_at(float x, float y) const;
    float scale() const;  // HUD units a map unit.
};

// The result dialogs' btnNextMission, which continues the campaign, under the key "next", and, in a
// game launched with the main menu, btnMainMenu, which goes back to it, under "main menu".
std::vector<HudButton> result_buttons(std::span<const content::UiPlaced> result, bool from_menu);

// The button a point falls on, of those given; the last given first, as the last is drawn on top.
const HudButton* button_at(std::span<const HudButton> buttons, float x, float y);
// The game string a tooltip at a point shows: the tooltip attribute of the last of the elements
// given that holds the point and has one, as the last is drawn on top; null if none.
const std::string* tooltip_at(std::span<const content::UiPlaced> drawn, float x, float y);
