#pragma once
#include "content/dialog.hpp"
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
// folder of Units/Vehicles, and the action of Specs/keys.xml that does the same.
struct Department {
    std::string_view id, key, folder, action;
};
inline constexpr Department departments[]{{"btnFireDept", "fire department", "Fire Department", "SwitchBaseFireDept"},
                                          {"btnPolice", "police", "Police", "SwitchBasePolice"},
                                          {"btnAmbulance", "ambulance", "Ambulance", "SwitchBaseAmbulance"},
                                          {"btnTHW", "tec", "TEC", "SwitchBaseTHW"}};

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

// Where the objectives window, BaseWindow/basewindow.xml, has its top: at the window's top while
// open; closed, as far above it as its btnOpen lies below the dialog's top, so that only the row
// of that button shows (chosen without evidence, probe 52).
float objectives_top(const content::UiElement& window, bool open);
// The objectives window's btnClose while it is open, else its btnOpen, under the key "objectives".
std::vector<HudButton> objectives_buttons(std::span<const content::UiPlaced> window, bool open);
// The result dialogs' btnNextMission, which continues the campaign, under the key "next", and, in a
// game launched with the main menu, btnMainMenu, which goes back to it, under "main menu".
std::vector<HudButton> result_buttons(std::span<const content::UiPlaced> result, bool from_menu);

// The button a point falls on, of those given; the last given first, as the last is drawn on top.
const HudButton* button_at(std::span<const HudButton> buttons, float x, float y);
// The game string a tooltip at a point shows: the tooltip attribute of the last of the elements
// given that holds the point and has one, as the last is drawn on top; null if none.
const std::string* tooltip_at(std::span<const content::UiPlaced> drawn, float x, float y);
