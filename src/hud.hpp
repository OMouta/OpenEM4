#pragma once
#include "content/dialog.hpp"
#include "content/files.hpp"
#include "content/font.hpp"
#include "content/strings.hpp"
#include "content/units.hpp"
#include "imgui.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The game's UI images and fonts, read through the content roots and uploaded as textures the
// first time they are asked for, and drawn as quads into a Dear ImGui draw list: Dear ImGui
// only carries the quads, the pixels and the glyphs are the game's.
class UiPainter {
public:
    struct Image {
        SDL_GPUTexture* texture = nullptr;
        float width = 0, height = 0;  // In texels.
    };
    struct Font {
        content::FontDef def;
        Image atlas;
        float height = 0;  // Of the first glyph's cell, which every installed font keeps for all.
        float stretch = 1;  // How many units wide a texel shows (stretch_text).
    };

    UiPainter(SDL_GPUDevice* device, std::vector<std::filesystem::path> roots);
    ~UiPainter();
    UiPainter(const UiPainter&) = delete;
    UiPainter& operator=(const UiPainter&) = delete;

    // An image, as "base:UI/Game/Navigator/background.dds", or null if no root holds it or it does
    // not read, which is logged once. A name ending .dds or .tga is also looked for with the other
    // ending: the dialogs name "_nos3tc.dds" files that are installed as .tga (chosen, probe 52).
    const Image* image(std::string_view logical);
    // A font, as "base:Fonts/arial_8_bold", from its .def and .dds, or null as for image.
    const Font* font(std::string_view logical);
    // A dialog under UI, as "base:UI/Game/Navigator/navigator.xml", resolved with the defines of the
    // stylesheets it names, in order, and its own over theirs; null as for image.
    const content::UiElement* dialog(std::string_view logical);
    // The defines a dialog resolved with, its own over its stylesheets', for those the executable
    // names rather than the elements, such as the objectives window's colours; null as for dialog.
    const content::UiDefines* defines(std::string_view logical);
    // Where the unit with this ID, in any case, keeps its images, as
    // "mod:Units/Vehicles/Fire Department/010RW/", from the unit files of the roots; empty if
    // none has the ID.
    std::string unit_folder(std::string_view id);
    // What Specs/portraits.xml gives a prototype, or null.
    const content::Portrait* portrait(std::string_view prototype);
    // Draws text this many units wide a texel from now on, one high: a HUD stretched to the window
    // more one way than the other keeps the shape of its letters so.
    void stretch_text(float stretch);

    // Draws a placed element: a staticbitmap's image, a statictext's or em3blinktext's text, and a
    // button's image and text from its state child, as "highlighted", else its "normal" one. text
    // replaces the element's own; a text that names a game string draws the string.
    void draw(ImDrawList& list, const content::UiPlaced& placed, const content::GameStrings& strings, std::string_view state = "normal",
              const std::string* text = nullptr);
    // Text in a rectangle, laid out as the element's attributes say: font, textheight, which scales
    // its glyphs and not the space between them, charspaceh in tenths of a unit, charspacev in tenths
    // added to the line height, color or textcolor, texthalign, textvalign, singleline and
    // textmarginleft, top, right and bottom. The buttons of the original's multiplayer menu, as its
    // manual shows them, are as wide as this gives.
    void draw_text_in(ImDrawList& list, const content::UiElement& style, const content::UiPlaced& placed, std::string_view text);

    // Draws an image's texels from the top left, one texel a unit, across a rectangle; past the
    // image's edge the edge texels repeat, as a 4-by-4 white image fills a bar. With a size, the
    // whole image is scaled to it from the rectangle's corner instead.
    static void draw_image(ImDrawList& list, const Image& image, ImVec2 low, ImVec2 high, ImU32 colour = IM_COL32_WHITE, ImVec2 size = {0, 0});

    // Text in UTF-8 as a language file holds it: "\n" as two characters breaks the line, and the
    // marks that start with U+00A7 are left out. A character the font lacks shows its glyph 0.
    // Glyphs follow each other by their cell's width times scale plus spacing, in units.
    static float text_width(const Font& font, std::string_view text, float spacing, float scale = 1);
    // The lines text breaks into: at "\n", and, with a width, before a word that would pass it.
    static std::vector<std::string> lines(const Font& font, std::string_view text, float spacing, float width = 0, float scale = 1);
    static void draw_text(ImDrawList& list, const Font& font, std::string_view line, ImVec2 at, ImU32 colour, float spacing, float scale = 1);

private:
    const Image* load(const std::string& logical, const std::string& key);
    SDL_GPUDevice* device_;
    std::vector<std::filesystem::path> roots_;
    std::map<std::string, Image> images_;  // By lower-case name; a null texture for one that failed.
    std::map<std::string, Font> fonts_;
    std::map<std::string, bool> font_failed_;
    std::map<std::string, std::optional<content::UiElement>> dialogs_;  // By lower-case name; empty for one that failed.
    std::map<std::string, content::UiDefines> dialog_defines_;          // Of those read, by lower-case name.
    std::map<std::string, std::string> unit_folders_;  // By lower-case ID.
    bool units_read_ = false;
    std::optional<std::map<std::string, content::Portrait>> portraits_;
    float stretch_ = 1;
};
