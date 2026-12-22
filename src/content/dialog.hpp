#pragma once
#include "content/xml.hpp"
#include <cstddef>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace content {
// An element of a UI dialog under Data/UI: box, button, togglebutton, staticbitmap, statictext,
// em3blinktext, em3vehiclelist, and a button's state children normal, highlighted, pressed,
// disabled, true and false. Attribute names are kept in lower case, as the files spell some
// either way ("singleLine" and "singleline"); where a name repeats, the first is kept (chosen,
// probe 52: the navigator's box gives y twice).
struct UiElement {
    std::string kind;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<UiElement> children;

    const std::string* attribute(std::string_view name) const;
    // A number attribute, or fallback if absent. Throws Error if it is not a number.
    float number(std::string_view name, float fallback = 0) const;
    // The child of this kind, or null.
    const UiElement* child(std::string_view kind_name) const;
};

// The defines of a dialog and the stylesheets it names, by id: attributes an element takes with
// call="a;b".
using UiDefines = std::map<std::string, std::vector<std::pair<std::string, std::string>>, std::less<>>;

// A dialog, a page, which holds the same elements, or a stylesheet file: the stylesheets it names, in order, its own defines, and its
// root with the stylesheet and define elements left out.
struct UiFile {
    std::vector<std::string> stylesheets;
    UiDefines defines;
    UiElement root;
};

// Reads a UI file. Throws Error for a root other than <dialog>, <page> or <stylesheet>, a
// stylesheet element without a file or a define without an id.
UiFile read_ui(std::span<const std::byte> data);

// The element and its children with each call replaced by the attributes of the defines it names,
// in order, a later define's over an earlier one's and the element's own over all (chosen, probe
// 52). A define may call others. Throws Error for a call to no define, or calls 8 deep.
UiElement resolve(const UiElement& element, const UiDefines& defines);

// An element where it is drawn: its x and y added to its parents', and its width and height.
struct UiPlaced {
    const UiElement* element = nullptr;
    float x = 0, y = 0, width = 0, height = 0;
    bool contains(float px, float py) const { return px >= x && px < x + width && py >= y && py < y + height; }
};

// The element and those under it placed from (x, y), in the order they are drawn: a parent
// before its children and a later sibling before an earlier one, as the files put a dialog's
// background last (chosen, probe 52). A staticbitmap ends where its parent does: the files give
// many the whole screen's 1024 by 768 in a small box. Neither the state children of buttons nor
// the element an em3vehiclelist or em3missionlist repeats are placed: the HUD places those itself.
std::vector<UiPlaced> place(const UiElement& root, float x, float y);
// The first placed element with this id, or null.
const UiPlaced* find(std::span<const UiPlaced> placed, std::string_view id);
}
