#include "content/dialog.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace content {
namespace {
constexpr int max_calls = 8;

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::pair<std::string, std::string>> attributes_of(const XmlElement& element) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [name, value] : element.attributes) {
        std::string key = lower(name);
        bool seen = false;
        for (const auto& kept : out) seen = seen || kept.first == key;
        if (!seen) out.emplace_back(std::move(key), value);
    }
    return out;
}

UiElement element_of(const XmlElement& xml) {
    UiElement out{.kind = lower(xml.name), .attributes = attributes_of(xml), .children = {}};
    for (const XmlElement& child : xml.children) out.children.push_back(element_of(child));
    return out;
}

const std::string* find_in(const std::vector<std::pair<std::string, std::string>>& attributes, std::string_view name) {
    for (const auto& [key, value] : attributes) {
        if (key == name) return &value;
    }
    return nullptr;
}

void set(std::vector<std::pair<std::string, std::string>>& attributes, const std::string& name, const std::string& value) {
    for (auto& [key, kept] : attributes) {
        if (key == name) {
            kept = value;
            return;
        }
    }
    attributes.emplace_back(name, value);
}

// The attributes the calls in a call attribute give, in order, without call itself.
void called(std::vector<std::pair<std::string, std::string>>& out, std::string_view calls, const UiDefines& defines, int depth) {
    if (depth >= max_calls) throw Error("calls nest " + std::to_string(max_calls) + " deep");
    for (std::size_t at = 0; at <= calls.size();) {
        const std::size_t end = std::min(calls.find(';', at), calls.size());
        std::string_view id = calls.substr(at, end - at);
        while (!id.empty() && id.front() == ' ') id.remove_prefix(1);
        while (!id.empty() && id.back() == ' ') id.remove_suffix(1);
        at = end + 1;
        if (id.empty()) continue;
        const auto define = defines.find(id);
        if (define == defines.end()) throw Error("call to '" + std::string(id) + "', which no define has");
        if (const std::string* inner = find_in(define->second, "call")) called(out, *inner, defines, depth + 1);
        for (const auto& [name, value] : define->second) {
            if (name != "call" && name != "id") set(out, name, value);
        }
    }
}

void place_into(std::vector<UiPlaced>& out, const UiElement& element, float x, float y, const UiPlaced* parent = nullptr) {
    UiPlaced placed{.element = &element,
                    .x = x + element.number("x"),
                    .y = y + element.number("y"),
                    .width = element.number("width"),
                    .height = element.number("height")};
    if (parent && element.kind == "staticbitmap") {
        const float right = parent->x + parent->width - placed.x, below = parent->y + parent->height - placed.y;
        if (parent->width > 0 && right > 0) placed.width = std::min(placed.width, right);
        if (parent->height > 0 && below > 0) placed.height = std::min(placed.height, below);
    }
    out.push_back(placed);
    if (element.kind == "button" || element.kind == "togglebutton" || element.kind == "prev" || element.kind == "next") return;
    for (auto child = element.children.rbegin(); child != element.children.rend(); ++child) {
        if ((element.kind == "em3vehiclelist" || element.kind == "em3missionlist") && child->kind == "element") continue;
        place_into(out, *child, placed.x, placed.y, &placed);
    }
}
}

const std::string* UiElement::attribute(std::string_view name) const { return find_in(attributes, name); }

float UiElement::number(std::string_view name, float fallback) const {
    const std::string* text = attribute(name);
    if (!text) return fallback;
    std::string value = *text;
    while (!value.empty() && value.back() == ' ') value.pop_back();
    // std::from_chars for float is missing from Apple's libc++. strtof skips the spaces before the
    // number.
    char* end = nullptr;
    const float out = std::strtof(value.c_str(), &end);
    if (value.empty() || end != value.c_str() + value.size() || !std::isfinite(out)) throw Error("<" + kind + "> " + std::string(name) + " '" + *text + "' is not a number");
    return out;
}

const UiElement* UiElement::child(std::string_view kind_name) const {
    for (const UiElement& element : children) {
        if (element.kind == kind_name) return &element;
    }
    return nullptr;
}

UiFile read_ui(std::span<const std::byte> data) {
    const XmlElement xml = read_xml(data, true);
    if (xml.name != "dialog" && xml.name != "page" && xml.name != "stylesheet") throw Error("a UI file's root is <" + xml.name + ">, not <dialog>, <page> or <stylesheet>");
    UiFile file;
    file.root = {.kind = lower(xml.name), .attributes = attributes_of(xml), .children = {}};
    for (const XmlElement& child : xml.children) {
        if (child.name == "stylesheet") {
            const std::string* name = child.attribute("file");
            if (!name) throw Error("a <stylesheet> names no file");
            file.stylesheets.push_back(*name);
        } else if (child.name == "define") {
            const std::string* id = child.attribute("id");
            if (!id) throw Error("a <define> has no id");
            file.defines.insert_or_assign(*id, attributes_of(child));
        } else {
            file.root.children.push_back(element_of(child));
        }
    }
    return file;
}

UiElement resolve(const UiElement& element, const UiDefines& defines) {
    UiElement out{.kind = element.kind, .attributes = {}, .children = {}};
    if (const std::string* calls = element.attribute("call")) called(out.attributes, *calls, defines, 0);
    for (const auto& [name, value] : element.attributes) {
        if (name != "call") set(out.attributes, name, value);
    }
    for (const UiElement& child : element.children) out.children.push_back(resolve(child, defines));
    return out;
}

std::vector<UiPlaced> place(const UiElement& root, float x, float y) {
    std::vector<UiPlaced> out;
    place_into(out, root, x, y);
    return out;
}

const UiPlaced* find(std::span<const UiPlaced> placed, std::string_view id) {
    for (const UiPlaced& entry : placed) {
        if (const std::string* own = entry.element->attribute("id"); own && *own == id) return &entry;
    }
    return nullptr;
}
}
