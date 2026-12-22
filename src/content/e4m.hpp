#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace content {
// A gangster's behaviour block, the traits dialog's gangster box as the 49 installed gangsters
// hold it (T08's gangster block in plan/TASKS.md): ranges in the scripts' unit of 50 map units,
// the shoot frequency in milliseconds, the sight angle in degrees and the box's Behaviour as an
// index whose BEHAVIOUR_ value is not established. A last flag, 1 on 7 of them, is not decoded.
struct E4mGangster {
    float reaction_range = 0, shoot_range = 0, spread = 0, shoot_power = 0;
    std::uint32_t shoot_frequency_ms = 0;
    float sight_angle = 0;
    std::uint32_t behaviour = 0;
    float civils_flee_range = 0;
};

// An object placed on a map. Fields the reader does not understand are checked for shape and
// skipped, so this holds only what has a known meaning.
struct E4mObject {
    // As stored: 2 for plain objects, 4 houses, 8 vehicles, 16 persons, 8192 open-house parts.
    std::uint32_t type;
    std::uint32_t id;
    std::string name;
    std::string category;   // Equals the prototype's folder name in the maps examined.
    std::string prototype;  // Logical path.
    std::array<float, 3> position;
    std::array<float, 9> rotation;        // Nine values in file order.
    std::array<float, 6> bounds;          // Minimum x, y, z then maximum, in map coordinates.
    std::string animation;                // "none" when the object has no animation set.
    std::vector<std::uint32_t> children;  // IDs of other objects on the map.
    std::vector<std::string> commands;    // Command names as stored, such as "EnterCar".
    // For vehicles and persons, the name of the path they follow, or empty. A few name a path
    // their map does not hold.
    std::string path;
    // For persons, the editor's per-object Role, the form of the record's behaviour block: 1
    // civilian, 2 squad, 3 gangster, 4 drowning, 5 animal, as the scripts' ROLE_ values (T08 item
    // 3 (c)). 0 for other objects.
    std::uint32_t role = 0;
    // For persons of role 3, their gangster block.
    std::optional<E4mGangster> gangster;
    // The object's flags: its prototype's Flags as placed, changed per object in the editor's
    // traits dialogs. The bits T08 item 3 (c) established are named where the session reads them.
    std::uint32_t flags = 0;
    // For a vehicle, the name of the person the editor encloses in it, or empty.
    std::string enclosed;
    // The name of the person the object lies on, the editor's BlockedTarget, or empty: the record's
    // last string before its type's data. 19 of the 20 persons that hold OF_BLOCKED are named so by
    // a debris object, m01's Injured by its Plank (T08 item 3 (c)).
    std::string blocks;
    // For persons, the traits dialog's injury: whether injured, health and life (1000 each on the
    // uninjured, health 0 on the injured), the injury reason, and the life lost per second while
    // injured and regained while treated (T08 item 3 (c)).
    // A person's equipment, the traits dialog's droplist, one bit per item (0 when none), and
    // whether the map has it dead.
    std::uint32_t equipment = 0;
    bool injured = false, dead = false;
    float health = 1000, life = 1000;  // The editor's default, for objects made without a map.
    std::uint32_t injury_reason = 0;
    float life_drain = 0, life_gain = 0;
    // The IDs of the prototype's fire children that burn when the map loads: entries of a list
    // the record keeps for fire children, holding 1 in the 189 of 569 installed entries that lie in
    // the maps of missions starting with fire (T08 item 4).
    std::vector<std::int32_t> burning;
    // For vehicles, the traits dialog's energy and its maximum: 5,000 and 5,000 on all but three
    // of the 10,912 placed vehicles.
    float energy = 5000, max_energy = 5000;
};

// A named outline or line drawn in the editor, such as a water body or a path.
struct E4mShape {
    std::uint32_t id;
    std::string name;
    std::vector<std::array<float, 3>> points;  // Map coordinates in stored order.
    bool closed;
};

// A trigger: how far above its outline it reaches, which movers it reports, as the editor's
// trigger dialog's boxes Objects, Vehicles, Persons, By name, Person squads and Vehicle squads in
// bits 1 to 32, and the name By name selects.
struct E4mTrigger : E4mShape {
    float height = 0;
    std::uint32_t kinds = 0;
    std::string target;
};

struct E4mWater : E4mShape {
    std::string effect;  // A shader in Data's shader.vsf, such as "Liquid4" or "River2".
};

// An area that sets which moving prototypes may enter it.
struct E4mVirtualObject : E4mShape {
    std::string terrain;  // A terrain name from Specs/terrain.xml, such as "Road".
    // The editor's Height for the area, 512 or 200 in most. Accessible areas over deep water, such
    // as bridge decks, mostly lie above the water's outline z plus its height. How the original
    // uses it is not established.
    float height;
};

// How a person or vehicle follows a path. Stored as 0 to 3 in this order, the editor manual's.
// Forward runs from the first point to the last and backward from the last to the first. Loop
// paths are the closed ones.
enum class PathMode { forward, backward, loop, ping_pong };

// A route for persons and civilian vehicles.
struct E4mPath : E4mShape {
    PathMode mode;
    // For each segment, including the closing one of a closed path, how far to the right of it a
    // vehicle drives, seen in its direction of travel. Placed vehicles stand there.
    std::vector<float> lane_offsets;
    float speed;  // Around 2 on the paths persons follow and 6 to 8 on those vehicles follow.
    // Taken for the editor's one checkbox, Delete at end (inventory probe 21): the last byte, set on
    // 1,279 of 1,516 paths and on each path the base missions call SetOnFinishDeleteObject(false)
    // for.
    bool delete_at_end;
};

// A street of the network emergency vehicles route on, drawn as its centre line. Vehicles drive
// on the right, at the lane offset from the line, in either direction. Streets join where an end
// lies close to another street; nothing stores the junctions.
struct E4mStreet : E4mShape {
    // One per pair of consecutive points. The one closed street among the installed maps has
    // none for its closing segment.
    std::vector<float> lane_offsets;
    bool water;  // A waterway for boats.
};

// A burning object placed on the map in addition to those its prototypes define.
struct E4mFireObject {
    std::uint32_t id;
    std::string name;
    std::array<float, 3> position;
    std::string material;  // A material from Specs/materials.xml.
    // The radius of its hottest core and the radius its energy reaches, as a prototype's fire
    // child holds them: the first is never beyond the second in the 66 installed (T08 item 4).
    float inner_radius = 0, outer_radius = 0;
};

// Places persons or vehicles at intervals on a path.
struct E4mSpawnPoint {
    std::uint32_t id;
    std::string name;
    bool vehicles;                        // Spawns vehicles; otherwise persons.
    std::string path;                     // Empty or the name of a path on the same map.
    std::vector<std::string> prototypes;  // Logical paths.
    float speed;                          // The editor's initial speed, usually the path's.
};

// Where emergency vehicles of a kind enter or leave the map. The kinds are the editor's list.
enum class VehicleKind { ground, sea, air };

struct E4mEntryExit {
    bool exit;
    VehicleKind kind;
    std::array<float, 3> position;   // On the ground.
    std::array<float, 3> direction;  // Of travel, a unit vector.
    // How far along the direction an entering vehicle drives from the position. Exits hold 0 or
    // values that were never written.
    float length;
    // The vehicle type the point is for, a prototype's TaskType, or 500 for any. Twelve maps, Data's
    // and the mods' freeplay and multiplayer maps and the campaign map, number 21 to 23 ground
    // entries with the types of the ground vehicles the unit files offer, and LA Mod's and South
    // Central's freeplay maps 1 to 3 ground exits; every other point holds 500 but the tutorial's
    // exit, whose bits are 0xBAADF00D.
    std::uint32_t vehicle_type;
};

// A texture laid over part of the ground.
struct E4mDetailPolygon : E4mShape {
    std::string texture;  // A file name in Data's Textures/Detailpoly, such as "detail_512_grass11.dds".
};

struct E4mAmbientSound : E4mShape {
    std::string sound;  // A file name such as "Rain02.wav".
};

// A named place on the map, such as a bridge point.
struct E4mPoint {
    std::uint32_t id;
    std::string name;
    std::array<float, 3> position;
};

// A place where persons on paths stop, or a landing stage for boats.
struct E4mWaitingPoint : E4mPoint {
    // As stored. 6 marks the editor manual's landing stage for the TFMB and 7 that for the FMB.
    // 0 is on most points; 5 is on points mostly named "gangster" and 8 on points mostly named
    // "Bench", which the files do not explain further.
    std::uint32_t type;
    float probability;  // That a person stops, 0 to 1.
    std::array<float, 3> direction;  // The way a person there faces, a unit vector.
    float size;                      // The radius of the circle in which persons stop.
    bool active;
    // A stay lasts this many seconds, give or take the variance.
    float duration;
    float variance;
    // The radius within which a landing stage can be clicked. 100 on every other type.
    float catchment_radius;
};

// Where a bus, a taxi or another car stops for persons, in the manual's order.
enum class StopKind { bus, taxi, halting_car };

struct E4mStoppingPoint : E4mShape {
    StopKind kind;
    std::string path;  // "none", or for a halting car the path it follows.
};

// A view of the map: its start view, or a camera location that mission scripts move the camera to
// by name. Where the eye is; the heading it looks along in degrees, 0 along x and 90 along y; how
// far below the horizon it looks, in degrees; and its roll, 0 on every installed map.
struct E4mCamera {
    std::string name;
    std::array<float, 3> position;
    float yaw = 0, pitch = 0, roll = 0;
};

// Civilian talk: message IDs from Lang/<language>/talk.xml.
struct E4mMessageGroup {
    std::string name;
    std::vector<std::string> messages;
};

// A texture laid flat on the ground.
struct E4mDecal {
    std::uint32_t id;
    std::string texture;  // Logical path, such as "mod:/Textures/Decals/greenzones/gre_a_07.dds".
    std::array<float, 3> position;
};

// A row of the editor's mission scoring table (UI/Dialogs/scoring.xml): its min, max and factor
// in percent.
struct E4mScoreRow {
    std::int32_t min = 0, max = 0, factor = 0;
};

// The mission scoring table (editor manual section 10.4), in the dialog's rows. The factors add
// up to 100 on every campaign, Deluxe and LA Mod mission map; every freeplay, multiplayer,
// tutorial and campaign map holds zeros. medal is the dialog's MedalType, 0 none, 1 rescue,
// 2 police, 3 fire department, 4 rescue dog, 5 civil protection, 6 final, and medal_score the
// score it requires in percent: the missions and 90 of Specs/awards.xml.
struct E4mScoring {
    E4mScoreRow injuries, deaths, burnt_houses, burnt_vehicles, burnt_objects;
    E4mScoreRow minutes;  // Time, in minutes.
    E4mScoreRow budget;
    std::int32_t medal = 0, medal_score = 0;
};

// A whole map. Fields without an established meaning are checked for shape and skipped.
struct E4mMap {
    std::uint32_t revision;  // 291 in most base maps, 292 in Deluxe and mod maps.

    // Ground heights in stored order, height_columns values per row. The grid covers the square
    // of 32768 map units centred on the origin, with its first row along the largest y.
    std::uint32_t height_columns;
    std::uint32_t height_rows;
    std::vector<std::uint16_t> heights;

    // Where a height sample sits on the map: x, y and the ground's z there. A stored height
    // of 20000, the flat ground of mission 01, is z -782.
    std::array<float, 3> ground_point(std::uint32_t column, std::uint32_t row) const {
        constexpr float side = 32768;
        return {-side / 2 + side * static_cast<float>(column) / static_cast<float>(height_columns - 1),
                side / 2 - side * static_cast<float>(row) / static_cast<float>(height_rows - 1),
                static_cast<float>(heights[std::size_t{row} * height_columns + column]) / 16 - 2032};
    }

    std::string terrain;                  // Logical path of the EFT, e.g. "mod:Maps/campaign.eft".
    std::vector<std::string> prototypes;  // Logical paths, in table order.
    std::vector<E4mObject> objects;
    std::vector<E4mWater> water;
    std::vector<E4mVirtualObject> virtual_objects;
    std::vector<E4mPath> paths;
    std::vector<E4mFireObject> fire_objects;
    std::vector<E4mTrigger> triggers;  // Areas that report entering objects to the mission script.
    std::vector<E4mStreet> streets;
    std::vector<E4mSpawnPoint> spawn_points;
    std::array<std::uint32_t, 3> time_of_day;  // Hour, minute and second, as set in the editor.
    std::vector<E4mEntryExit> entries_and_exits;
    std::string light_texture;                  // A path in Data, such as "Textures/Timegradients/timegradient.tga".
    std::vector<E4mDetailPolygon> detail_polygons;
    std::vector<E4mWaitingPoint> waiting_points;
    std::vector<E4mAmbientSound> ambient_sounds;
    std::vector<E4mCamera> cameras;
    E4mCamera start_view{};  // Unnamed.
    std::vector<E4mMessageGroup> message_groups;
    std::string default_message_group;  // Not always one of message_groups.
    std::vector<E4mPoint> bridge_points;    // Where a pontoon bridge can be laid.
    std::vector<E4mStoppingPoint> stopping_points;
    std::vector<E4mDecal> decals;
    E4mScoring scoring;
};

// Throws Error for malformed input, for revisions other than 291 and 292, for object types and
// record versions the reader does not know, and for bytes after the last section.
E4mMap read_e4m(std::span<const std::byte> data);
}
