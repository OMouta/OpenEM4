#pragma once
#include "content/files.hpp"
#include "content/font.hpp"
#include "imgui.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <map>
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
    };

    UiPainter(SDL_GPUDevice* device, std::vector<std::filesystem::path> roots);
    ~UiPainter();
    UiPainter(const UiPainter&) = delete;
    UiPainter& operator=(const UiPainter&) = delete;

    // An image, as "base:UI/Game/Navigator/background.dds", or null if no root holds it or it does
    // not read, which is logged once. A name ending .dds or .tga is also looked for with the other
    // ending: the dialogs name "_nos3tc.dds" files that are installed as .tga.
    const Image* image(std::string_view logical);
    // A font, as "base:Fonts/arial_8_bold", from its .def and .dds, or null as for image.
    const Font* font(std::string_view logical);

    // Draws an image's texels from the top left, one texel a unit, across a rectangle; past the
    // image's edge the edge texels repeat, as a 4-by-4 white image fills a bar. With a size, the
    // whole image is scaled to it from the rectangle's corner instead.
    static void draw_image(ImDrawList& list, const Image& image, ImVec2 low, ImVec2 high, ImU32 colour = IM_COL32_WHITE, ImVec2 size = {0, 0});

    // Text in UTF-8 as a language file holds it: "\n" as two characters breaks the line, and the
    // marks that start with U+00A7 are left out. A character the font lacks shows its glyph 0.
    // Glyphs follow each other by their cell's width plus spacing, in units.
    static float text_width(const Font& font, std::string_view text, float spacing);
    // The lines text breaks into: at "\n", and, with a width, before a word that would pass it.
    static std::vector<std::string> lines(const Font& font, std::string_view text, float spacing, float width = 0);
    static void draw_text(ImDrawList& list, const Font& font, std::string_view line, ImVec2 at, ImU32 colour, float spacing);

private:
    const Image* load(const std::string& logical, const std::string& key);
    SDL_GPUDevice* device_;
    std::vector<std::filesystem::path> roots_;
    std::map<std::string, Image> images_;  // By lower-case name; a null texture for one that failed.
    std::map<std::string, Font> fonts_;
    std::map<std::string, bool> font_failed_;
};
