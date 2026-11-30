#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace content {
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
};

// A named outline or line drawn in the editor, such as a water body or a path.
struct E4mShape {
    std::uint32_t id;
    std::string name;
    std::vector<std::array<float, 3>> points;  // Map coordinates in stored order.
    bool closed;
};

struct E4mWater : E4mShape {
    std::string effect;  // A shader in Data's shader.vsf, such as "Liquid4" or "River2".
};

// An area that sets which moving prototypes may enter it.
struct E4mVirtualObject : E4mShape {
    std::string terrain;  // A terrain name from Specs/terrain.xml, such as "Road".
};

// A route for persons and civilian vehicles.
struct E4mPath : E4mShape {
    float speed;  // Around 2 on the paths persons follow and 6 to 8 on those vehicles follow.
};

// A burning object placed on the map in addition to those its prototypes define.
struct E4mFireObject {
    std::uint32_t id;
    std::string name;
    std::array<float, 3> position;
    std::string material;  // A material from Specs/materials.xml.
};

// Places persons or vehicles at intervals on a path.
struct E4mSpawnPoint {
    std::uint32_t id;
    std::string name;
    std::string path;                     // Empty or the name of a path on the same map.
    std::vector<std::string> prototypes;  // Logical paths.
};

// A texture laid over part of the ground.
struct E4mDetailPolygon : E4mShape {
    std::string texture;  // A file name in Data's Textures/Detailpoly, such as "detail_512_grass11.dds".
};

struct E4mAmbientSound : E4mShape {
    std::string sound;  // A file name such as "Rain02.wav".
};

// A named place on the map, such as a waiting point for persons on paths.
struct E4mPoint {
    std::uint32_t id;
    std::string name;
    std::array<float, 3> position;
};

// A camera location that mission scripts move the camera to by name.
struct E4mCamera {
    std::string name;
    std::array<float, 3> position;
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
    std::vector<E4mShape> triggers;  // Areas that report entering objects to the mission script.
    std::vector<E4mSpawnPoint> spawn_points;
    std::array<std::uint32_t, 3> time_of_day;  // Hour, minute and second, as set in the editor.
    std::string light_texture;                  // A path in Data, such as "Textures/Timegradients/timegradient.tga".
    std::vector<E4mDetailPolygon> detail_polygons;
    std::vector<E4mPoint> waiting_points;
    std::vector<E4mAmbientSound> ambient_sounds;
    std::vector<E4mCamera> cameras;
    std::vector<E4mMessageGroup> message_groups;
    std::string default_message_group;  // Not always one of message_groups.
    std::vector<E4mPoint> bridge_points;    // Where a pontoon bridge can be laid.
    std::vector<E4mShape> stopping_points;  // Areas where buses, taxis and halting cars stop.
    std::vector<E4mDecal> decals;
};

// Throws Error for malformed input, for revisions other than 291 and 292, for object types and
// record versions the reader does not know, and for bytes after the last section.
E4mMap read_e4m(std::span<const std::byte> data);
}
