#include "content/units.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <string_view>

namespace content {
namespace {
std::int32_t whole(std::string_view text, std::string_view what) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    std::int32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) throw Error(std::string(what) + " '" + std::string(text) + "' is not a whole number");
    return value;
}

const std::string& needed(const XmlElement& element, std::string_view attribute) {
    const std::string* value = element.attribute(attribute);
    if (!value) throw Error("<" + element.name + "> has no " + std::string(attribute));
    return *value;
}

std::int32_t value_of(const XmlElement& element) { return whole(needed(element, "value"), element.name); }

void add_listed(std::vector<std::string>& listed, const std::string& prototype) {
    if (std::ranges::find(listed, prototype) == listed.end()) listed.push_back(prototype);
}

UnitOffer offer(const XmlElement& missions, std::vector<std::string>& listed) {
    UnitOffer result;
    const std::string_view list = needed(missions, "value");
    for (std::size_t at = 0; at < list.size();) {
        const std::size_t end = std::min(list.find_first_of(" \t", at), list.size());
        if (end > at) result.missions.push_back(static_cast<std::uint32_t>(whole(list.substr(at, end - at), "mission")));
        at = end + 1;
    }
    for (const XmlElement& field : missions.children) {
        if (field.name == "prototype") {
            result.prototype = needed(field, "name");
            add_listed(listed, result.prototype);
        } else if (field.name == "prototypes") {
            for (const XmlElement& level : field.children) {
                if (level.name != "prototype") continue;
                const std::string* number = level.attribute("level");
                if (number && whole(*number, "level") == 0) result.prototype = needed(level, "name");
                add_listed(listed, needed(level, "name"));
                if (const std::string* alternative = level.attribute("alternative")) add_listed(listed, *alternative);
            }
        } else if (field.name == "price") {
            result.price = value_of(field);
        } else if (field.name == "space") {
            result.space = value_of(field);
        } else if (field.name == "loadspace") {
            result.loadspace = value_of(field);
        } else if (field.name == "speed") {
            result.speed = value_of(field);
        } else if (field.name == "hidden") {
            result.hidden = value_of(field) != 0;
        } else if (field.name == "personnel") {
            for (const XmlElement& member : field.children) {
                std::int32_t count = 0;
                for (const XmlElement& part : member.children) {
                    if (part.name == "defaultcount") count = value_of(part);
                }
                result.crew.emplace_back(needed(member, "id"), count);
            }
        } else if (field.name == "equipment") {
            for (const XmlElement& piece : field.children) result.equipment.push_back(needed(piece, "id"));
        } else if (field.name == "sendmode") {
            result.to_target_only = value_of(field) == 2;
        }
    }
    return result;
}
}

Unit read_unit(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "unit") throw Error("a unit file starts with <" + root.name + ">, expected <unit>");
    Unit unit{needed(root, "id"), {}, {}, {}};
    for (const XmlElement& section : root.children) {
        if (section.name != "campaign" && section.name != "freeplay") continue;
        for (const XmlElement& missions : section.children) {
            if (missions.name == "missions") (section.name == "campaign" ? unit.campaign : unit.freeplay).push_back(offer(missions, unit.listed));
        }
    }
    return unit;
}

std::map<std::string, Portrait> read_portraits(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "portraits") throw Error("a portrait file starts with <" + root.name + ">, expected <portraits>");
    std::map<std::string, Portrait> portraits;
    for (const XmlElement& entry : root.children) {
        if (entry.name != "portrait") continue;
        std::string prototype = needed(entry, "prototype");
        for (char& c : prototype) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string* big = entry.attribute("big");
        const std::string* unit = entry.attribute("unit");
        portraits.try_emplace(std::move(prototype), Portrait{.unit = unit ? *unit : std::string(), .text = needed(entry, "text"), .big = big ? *big : std::string()});
    }
    return portraits;
}

std::vector<CampaignMission> read_campaign(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "campaign") throw Error("a campaign file starts with <" + root.name + ">, expected <campaign>");
    std::vector<CampaignMission> missions;
    for (const XmlElement& mission : root.children) {
        if (mission.name != "mission") continue;
        const std::string* budget = mission.attribute("budget");
        CampaignMission read{static_cast<std::uint32_t>(whole(needed(mission, "index"), "index")), needed(mission, "map"), budget ? whole(*budget, "budget") : 0};
        if (const std::string* script = mission.attribute("script")) read.script = *script;
        if (const std::string* video = mission.attribute("video")) read.video = *video;
        if (const std::string* order = mission.attribute("order")) read.order = whole(*order, "order");
        const auto flag = [&](std::string_view name) {
            const std::string* value = mission.attribute(name);
            return value && whole(*value, name) != 0;
        };
        read.final = flag("final");
        read.tutorial = flag("tutorial");
        read.has_campaign = flag("hasCampaign");
        missions.push_back(std::move(read));
    }
    return missions;
}

std::optional<CampaignMission> first_mission(Roots roots) {
    const std::vector<CampaignMission> campaign = read_logical(roots, "mod:Specs/campaign.xml", [](std::span<const std::byte> data) { return read_campaign(data); });
    const CampaignMission* first = nullptr;
    for (const CampaignMission& mission : campaign) {
        if (mission.tutorial || !mission.order) continue;
        if (!first || *mission.order < *first->order) first = &mission;
    }
    return first ? std::optional(*first) : std::nullopt;
}

std::optional<CampaignMission> opening_mission(Roots roots) {
    const std::vector<CampaignMission> campaign = read_logical(roots, "mod:Specs/campaign.xml", [](std::span<const std::byte> data) { return read_campaign(data); });
    const auto tutorial = std::ranges::find(campaign, true, &CampaignMission::tutorial);
    return tutorial != campaign.end() ? std::optional(*tutorial) : first_mission(roots);
}

std::vector<std::pair<std::string, std::int32_t>> read_freeplay_base(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "freeplaybase") throw Error("a freeplay base file starts with <" + root.name + ">, expected <freeplaybase>");
    std::vector<std::pair<std::string, std::int32_t>> vehicles;
    for (const XmlElement& vehicle : root.children) {
        if (vehicle.name == "vehicle") vehicles.emplace_back(needed(vehicle, "prototype"), whole(needed(vehicle, "count"), "count"));
    }
    return vehicles;
}

std::int32_t read_start_budget(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    for (const XmlElement& setting : root.children) {
        if (setting.name == "StartBudget") return value_of(setting);
    }
    throw Error("<" + root.name + "> has no StartBudget");
}

namespace {
// std::from_chars for double is missing from Apple's libc++. strtod skips the spaces before the
// number.
std::optional<double> number(std::string text) {
    while (!text.empty() && text.back() == ' ') text.pop_back();
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(value)) return std::nullopt;
    return value;
}

NamedValues values_under(const XmlElement& parent) {
    NamedValues values;
    for (const XmlElement& child : parent.children) {
        const std::string* text = child.attribute("value");
        if (!text) continue;
        if (const std::optional<double> value = number(*text)) values.emplace_back(child.name, *value);
    }
    return values;
}
}

FreeplayParameters read_freeplay_parameters(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "freeplayparameters") throw Error("a freeplay parameter file starts with <" + root.name + ">, expected <freeplayparameters>");
    FreeplayParameters parameters{values_under(root), {}};
    for (const XmlElement& group : root.children) {
        if (group.name != "events") continue;
        for (const XmlElement& event : group.children) parameters.events.push_back({event.name, values_under(event)});
    }
    return parameters;
}

std::optional<double> value_named(const NamedValues& values, std::string_view name) {
    for (const auto& [key, value] : values) {
        if (key == name) return value;
    }
    return std::nullopt;
}
}
