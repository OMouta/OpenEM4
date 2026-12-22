#include "content/e4m.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"

namespace content {
namespace {
// Text in a map is length-prefixed and followed by a terminator the length does not count.
std::string wide(ByteReader& reader) {
    std::string text = reader.utf16_string();
    if (reader.u16() != 0) {
        reader.back(2);
        reader.fail("string is not followed by a zero terminator");
    }
    return text;
}

std::string narrow(ByteReader& reader) {
    std::string text = reader.ascii_string();
    if (reader.u8() != 0) {
        reader.back(1);
        reader.fail("string is not followed by a zero terminator");
    }
    return text;
}

void expect_version(ByteReader& reader, std::uint32_t expected, const char* what) {
    if (const std::uint32_t version = reader.u32(); version != expected) {
        reader.back(4);
        reader.fail(std::string(what) + " version " + std::to_string(version) + " is not supported, expected " +
                    std::to_string(expected));
    }
}

// A count followed by that many fixed-size entries whose meaning is not established.
void skip_list(ByteReader& reader, std::size_t entry_size, const char* item) {
    const std::uint32_t count = reader.count(entry_size, item);
    reader.skip(std::size_t{count} * entry_size);
}

// A point list, a closed flag and a bounding box. The flag is one byte followed by three that
// vary between files.
void outline(ByteReader& reader, E4mShape& shape) {
    expect_version(reader, 0x102, "outline");
    const std::uint32_t points = reader.count(12, "outline point");
    shape.points.reserve(points);
    for (std::uint32_t i = 0; i < points; ++i) shape.points.push_back({reader.f32(), reader.f32(), reader.f32()});
    if (const std::uint8_t closed = reader.u8(); closed > 1) {
        reader.back(1);
        reader.fail("outline closed flag " + std::to_string(closed) + " is neither 0 nor 1");
    } else {
        shape.closed = closed == 1;
    }
    reader.skip(3 + 24);
}

// A count of records, each at least min_size bytes. Errors name the record that failed.
template <typename Read>
void records(ByteReader& reader, std::size_t min_size, const char* what, Read read) {
    const std::uint32_t count = reader.count(min_size, what);
    for (std::uint32_t i = 0; i < count; ++i) {
        try {
            read();
        } catch (const Error& error) {
            throw Error(std::string(what) + " " + std::to_string(i + 1) + " of " + std::to_string(count) + ": " + error.what());
        }
    }
}

// Records after the placed objects start like object records: a version, the record type, an ID,
// a name and bounds. The section's own version follows.
constexpr std::size_t record_min = 46;

E4mShape record_start(ByteReader& reader, std::uint32_t type, const char* what) {
    expect_version(reader, 0x103, what);
    if (const std::uint32_t stored = reader.u32(); stored != type) {
        reader.back(4);
        reader.fail(std::string(what) + " has record type " + std::to_string(stored) + ", expected " + std::to_string(type));
    }
    E4mShape shape{.id = reader.u32(), .name = wide(reader), .points = {}, .closed = false};
    reader.skip(24);
    return shape;
}

E4mShape record_start(ByteReader& reader, std::uint32_t type, std::uint32_t version, const char* what) {
    E4mShape shape = record_start(reader, type, what);
    expect_version(reader, version, what);
    return shape;
}

E4mWater water(ByteReader& reader) {
    E4mWater result{record_start(reader, 32, 0x105, "water body")};
    outline(reader, result);
    reader.skip(12);
    result.effect = narrow(reader);
    reader.skip(6);
    return result;
}

E4mVirtualObject virtual_object(ByteReader& reader) {
    E4mVirtualObject result{record_start(reader, 64, 0x104, "virtual object")};
    result.height = reader.f32();
    result.terrain = narrow(reader);
    outline(reader, result);
    // Three flags and an effect name, set exactly when the third flag is. The editor's dialog has
    // Leave Tracks, Snow Effects and Dust Effects with a dust effect file.
    reader.skip(3);
    narrow(reader);
    return result;
}

// A mode, a lane offset per segment, the speed and a flag. A path's mode is 2 exactly when its
// outline is closed, and only then does the last point join the first as another segment.
E4mPath path(ByteReader& reader) {
    E4mPath result{record_start(reader, 256, 0x105, "path")};
    outline(reader, result);
    if (const std::uint32_t mode = reader.u32(); mode > 3) {
        reader.back(4);
        reader.fail("path mode " + std::to_string(mode) + " is not supported");
    } else {
        result.mode = static_cast<PathMode>(mode);
    }
    const std::size_t points = result.points.size();
    const std::size_t segments = result.closed ? points : (points > 0 ? points - 1 : 0);
    result.lane_offsets.reserve(segments);
    for (std::size_t i = 0; i < segments; ++i) result.lane_offsets.push_back(reader.f32());
    result.speed = reader.f32();
    if (const std::uint8_t flag = reader.u8(); flag > 1) {
        reader.back(1);
        reader.fail("path flag " + std::to_string(flag) + " is neither 0 nor 1");
    } else {
        result.delete_at_end = flag == 1;
    }
    return result;
}

E4mFireObject fire_object(ByteReader& reader) {
    const E4mShape start = record_start(reader, 128, 0x104, "fire object");
    E4mFireObject result{.id = start.id, .name = start.name, .position = {reader.f32(), reader.f32(), reader.f32()}, .material = {}};
    result.inner_radius = reader.f32();
    result.outer_radius = reader.f32();
    result.material = narrow(reader);
    reader.skip(4);  // 0 in all 66 installed fire objects.
    // Two lists of effects, each an emitter name from Data's Emitters directory and two vectors.
    for (int i = 0; i < 2; ++i) {
        records(reader, 29, "fire effect", [&] {
            narrow(reader);
            reader.skip(24);
        });
    }
    return result;
}

// The height, a float, then the kinds, a u32 whose bits follow the dialog's boxes: in Data's 28 maps
// bit 8 is set on exactly the 15 triggers that name an object, and mission 01's target_church,
// which waits for a vehicle, holds 2 and move_plank 4. Then the name By name selects.
E4mTrigger trigger(ByteReader& reader) {
    E4mTrigger result{record_start(reader, 2048, 0x102, "trigger")};
    result.height = reader.f32();
    result.kinds = reader.u32();
    result.target = wide(reader);
    outline(reader, result);
    return result;
}

// A lane offset per pair of consecutive points, then the water flag.
E4mStreet street(ByteReader& reader) {
    E4mStreet result{record_start(reader, 4096, 0x101, "street")};
    outline(reader, result);
    const std::size_t segments = result.points.empty() ? 0 : result.points.size() - 1;
    result.lane_offsets.reserve(segments);
    for (std::size_t i = 0; i < segments; ++i) result.lane_offsets.push_back(reader.f32());
    if (const std::uint32_t water = reader.u32(); water > 1) {
        reader.back(4);
        reader.fail("street water flag " + std::to_string(water) + " is neither 0 nor 1");
    } else {
        result.water = water == 1;
    }
    return result;
}

E4mSpawnPoint spawn_point(ByteReader& reader) {
    const E4mShape start = record_start(reader, 16384, 0x103, "spawn point");
    E4mSpawnPoint result{.id = start.id, .name = start.name, .vehicles = false, .path = {}, .prototypes = {}, .speed = 0};
    if (const std::uint32_t type = reader.u32(); type > 1) {
        reader.back(4);
        reader.fail("spawn point type " + std::to_string(type) + " is not supported");
    } else {
        result.vehicles = type == 1;
    }
    // Two numbers and two flags. The editor's dialog has Interval, Variance, Enabled at start and
    // Spawn on path; which field is which is not established.
    reader.skip(10);
    result.path = wide(reader);
    wide(reader);  // Empty or a second path. The dialog names a target and an escape path.
    reader.skip(16);
    records(reader, 10, "spawn prototype", [&] {
        result.prototypes.push_back(wide(reader));
        reader.skip(4);  // 1 in 15,448 of 15,481 entries. The dialog lists a probability.
    });
    result.speed = reader.f32();
    reader.skip(4);  // 3 or 4 on 12 person spawn points, 0 on the rest. The dialog lists a civilian behaviour type.
    return result;
}

E4mEntryExit entry_exit(ByteReader& reader) {
    expect_version(reader, 0x102, "entry or exit point");
    E4mEntryExit result{};
    if (const std::uint32_t exit = reader.u32(); exit > 1) {
        reader.back(4);
        reader.fail("entry or exit flag " + std::to_string(exit) + " is neither 0 nor 1");
    } else {
        result.exit = exit == 1;
    }
    if (const std::uint32_t kind = reader.u32(); kind > 2) {
        reader.back(4);
        reader.fail("vehicle kind " + std::to_string(kind) + " is not supported");
    } else {
        result.kind = static_cast<VehicleKind>(kind);
    }
    result.position = {reader.f32(), reader.f32(), reader.f32()};
    result.direction = {reader.f32(), reader.f32(), reader.f32()};
    result.length = reader.f32();
    result.vehicle_type = reader.u32();
    return result;
}

// The time of day, entry and exit points, settings whose meaning is not established, and the
// light texture.
void properties(ByteReader& reader, E4mMap& map) {
    for (std::uint32_t& value : map.time_of_day) value = reader.u32();
    records(reader, 44, "entry or exit point", [&] { map.entries_and_exits.push_back(entry_exit(reader)); });
    reader.skip(23);
    map.light_texture = narrow(reader);
}

E4mDetailPolygon detail_polygon(ByteReader& reader) {
    E4mDetailPolygon result{record_start(reader, 32768, 0x102, "detail polygon")};
    outline(reader, result);
    reader.skip(20);
    result.texture = narrow(reader);
    reader.skip(5);
    // The triangles covering the outline, three vertices of 36 bytes each.
    const std::uint32_t triangles = reader.count(108, "detail triangle");
    reader.skip(std::size_t{triangles} * 108);
    return result;
}

// A direction, the position, the zone's size, a byte that is 1 in every map, the type, the
// probability, two numbers and the catchment radius. The editor's dialog has Duration and
// Variance.
E4mWaitingPoint waiting_point(ByteReader& reader) {
    const E4mShape start = record_start(reader, 65536, 0x104, "waiting point");
    E4mWaitingPoint result{};
    result.direction = {reader.f32(), reader.f32(), reader.f32()};
    result.id = start.id;
    result.name = start.name;
    result.position = {reader.f32(), reader.f32(), reader.f32()};
    result.size = reader.f32();
    result.active = reader.u8() != 0;
    result.type = reader.u32();
    result.probability = reader.f32();
    result.duration = reader.f32();
    result.variance = reader.f32();
    result.catchment_radius = reader.f32();
    return result;
}

E4mAmbientSound ambient_sound(ByteReader& reader) {
    E4mAmbientSound result{record_start(reader, 131072, 0x101, "ambient sound")};
    outline(reader, result);
    result.sound = wide(reader);
    return result;
}

// The start view, then the named camera locations: each a position, a yaw, a pitch and a roll.
void cameras(ByteReader& reader, E4mMap& map) {
    const auto angles = [&](E4mCamera& camera) {
        camera.yaw = reader.f32();
        camera.pitch = reader.f32();
        camera.roll = reader.f32();
    };
    map.start_view.position = {reader.f32(), reader.f32(), reader.f32()};
    angles(map.start_view);
    records(reader, 29, "camera", [&] {
        E4mCamera camera{.name = narrow(reader), .position = {reader.f32(), reader.f32(), reader.f32()}};
        angles(camera);
        map.cameras.push_back(std::move(camera));
    });
}

void message_groups(ByteReader& reader, E4mMap& map) {
    records(reader, 9, "message group", [&] {
        E4mMessageGroup group{.name = narrow(reader), .messages = {}};
        records(reader, 6, "message", [&] { group.messages.push_back(wide(reader)); });
        map.message_groups.push_back(std::move(group));
    });
    map.default_message_group = narrow(reader);
}

// Unlike the other records, a bridge point starts with its version. No installed map holds more
// than one, so the version may belong to the section instead.
E4mPoint bridge_point(ByteReader& reader) {
    expect_version(reader, 0x102, "bridge point");
    const E4mShape start = record_start(reader, 262144, "bridge point");
    reader.skip(12);
    E4mPoint result{.id = start.id, .name = start.name, .position = {reader.f32(), reader.f32(), reader.f32()}};
    reader.skip(70);
    return result;
}

// Two positions and a rotation, the area, a path name, the kind and a flag.
E4mStoppingPoint stopping_point(ByteReader& reader) {
    E4mStoppingPoint result{record_start(reader, 524288, 0x102, "stopping point")};
    reader.skip(60);
    outline(reader, result);
    result.path = wide(reader);
    if (const std::uint32_t kind = reader.u32(); kind > 2) {
        reader.back(4);
        reader.fail("stopping point kind " + std::to_string(kind) + " is not supported");
    } else {
        result.kind = static_cast<StopKind>(kind);
    }
    reader.skip(1);  // 1 on 30 of 31. The editor's dialog has one checkbox, Random halt.
    return result;
}

// Two points and lists of points in a space other than map coordinates. Missions start their
// first list near the first point, which is about (366, 128) in most of them.
void skip_point_lists(ByteReader& reader) {
    reader.skip(16);
    records(reader, 4, "point list", [&] {
        const std::uint32_t points = reader.count(8, "point");
        reader.skip(std::size_t{points} * 8);
    });
    reader.skip(5);
}

E4mDecal decal(ByteReader& reader) {
    const E4mShape start = record_start(reader, 1048576, 0x102, "decal");
    E4mDecal result{.id = start.id, .texture = wide(reader), .position = {}};
    reader.skip(12);
    result.position = {reader.f32(), reader.f32(), reader.f32()};
    // A mesh: vertices of 32 bytes, then 16-bit indices, three for each triangle, then bounds.
    const std::uint32_t vertices = reader.count(32, "decal vertex");
    const std::uint32_t indices = reader.count(2, "decal index");
    if (const std::uint32_t triangles = reader.u32(); std::uint64_t{triangles} * 3 != indices) {
        reader.back(4);
        reader.fail(std::to_string(triangles) + " decal triangles do not match " + std::to_string(indices) + " indices");
    }
    reader.skip(std::size_t{vertices} * 32 + std::size_t{indices} * 2 + 24);
    return result;
}

// Everything after the decals: the scoring table, as 23 signed values in the dialog's order, row by
// row min, max and factor, then the medal and its score; a 24th value, 0 in every map but m08,
// whose bits there are those of 1.0f; then 21 bytes of settings, a grid of bytes, a list of named
// records, 44 bytes, a list of named places and 16 bytes. Only the table has an established
// meaning: each value lines up with a field of UI/Dialogs/scoring.xml, as plan/TASKS.md T09 gives.
void closing_data(ByteReader& reader, E4mMap& map) {
    E4mScoring& scoring = map.scoring;
    for (E4mScoreRow* row : {&scoring.injuries, &scoring.deaths, &scoring.burnt_houses, &scoring.burnt_vehicles, &scoring.burnt_objects, &scoring.minutes, &scoring.budget}) {
        row->min = static_cast<std::int32_t>(reader.u32());
        row->max = static_cast<std::int32_t>(reader.u32());
        row->factor = static_cast<std::int32_t>(reader.u32());
    }
    scoring.medal = static_cast<std::int32_t>(reader.u32());
    scoring.medal_score = static_cast<std::int32_t>(reader.u32());
    reader.skip(4 + 21);
    const std::uint32_t columns = reader.u32();
    const std::uint32_t rows = reader.u32();
    if (std::uint64_t{columns} * rows > reader.remaining()) {
        reader.back(8);
        reader.fail("grid of " + std::to_string(columns) + " by " + std::to_string(rows) + " bytes is larger than the rest of the file");
    }
    reader.skip(std::size_t{columns} * rows);
    records(reader, 14, "named record", [&] {
        narrow(reader);
        if (const std::uint8_t placed = reader.u8(); placed > 1) {
            reader.back(1);
            reader.fail("named record flag " + std::to_string(placed) + " is neither 0 nor 1");
        } else if (placed == 1) {
            reader.skip(68);
        }
        reader.skip(8);
    });
    reader.skip(44);
    records(reader, 21, "named place", [&] {
        narrow(reader);
        reader.skip(16);
    });
    reader.skip(16);
}

// What follows the shared part of an object record depends on the object's type. Each form
// starts with its own version number. Sets the path a vehicle or person follows and a person's
// role.
void type_data(ByteReader& reader, E4mObject& object) {
    const std::uint32_t type = object.type;
    std::string& path = object.path;
    switch (type) {
    case 2:
    case 4:
    case 8192:
        expect_version(reader, 0x101, "object data");
        break;
    case 8:
        expect_version(reader, 0x108, "vehicle data");
        // The traits dialog's energy and the maximum it is shown against, then two bytes.
        object.energy = reader.f32();
        object.max_energy = reader.f32();
        reader.skip(2);
        path = wide(reader);
        wide(reader);
        // Empty or the name of a person on the map: 579 of the 652 vehicles that name one hold
        // the flag OF_PERSON_ENCLOSED, the traits dialog's Enclosed Person.
        object.enclosed = wide(reader);
        reader.skip(8);
        break;
    case 16: {
        expect_version(reader, 0x10C, "person data");
        // Counted over the 9,285 persons of the installed maps. The equipment, one bit per item in
        // an order T08 established for two bits, then the injured flag in bit 0 of a byte and the
        // dead flag in bit 1 (on 227 persons, 221 of them animals; in Data's 28 maps on exactly
        // the 69 persons whose life is 0, four of them named dead01 to dead04), health, life and
        // the injury reason.
        object.equipment = reader.u32();
        const std::uint8_t state = reader.u8();
        object.injured = (state & 1) != 0;
        object.dead = (state & 2) != 0;
        reader.skip(3);
        object.health = reader.f32();
        object.life = reader.f32();
        object.injury_reason = reader.u32();
        reader.skip(19);
        // The resistances, then the life drains and gain in the traits dialog's order: injury,
        // contamination, medication; and a byte set on injured persons, which fits Blood Puddle.
        skip_list(reader, 8, "person list");
        object.life_drain = reader.f32();
        reader.skip(4);
        object.life_gain = reader.f32();
        reader.skip(1);
        path = wide(reader);
        wide(reader);
        expect_version(reader, 0x101, "person behaviour");
        // Five behaviour forms occur in the installed maps. Their lengths were found by reading
        // every person in 58 maps; their fields are not decoded. The form is the editor's
        // per-object Role: it differs from the prototype's Role on 227 of the 9,285 persons, as
        // on m03's dealers, gangsters of civilian prototypes.
        object.role = reader.u32();
        switch (const std::uint32_t behaviour = object.role) {
        case 1:
        case 2:
        case 5:
            reader.skip(6);
            reader.ascii_string();
            reader.skip(10);
            break;
        case 3: {
            E4mGangster& gangster = object.gangster.emplace();
            reader.skip(1);
            gangster.reaction_range = reader.f32();
            gangster.shoot_range = reader.f32();
            gangster.spread = reader.f32();
            gangster.shoot_power = reader.f32();
            gangster.shoot_frequency_ms = reader.u32();
            gangster.sight_angle = reader.f32();
            gangster.behaviour = reader.u32();
            gangster.civils_flee_range = reader.f32();
            reader.skip(15);
            break;
        }
        case 4: reader.skip(16); break;
        default:
            reader.back(4);
            reader.fail("person behaviour " + std::to_string(behaviour) + " is not supported");
        }
        break;
    }
    default:
        reader.fail("object type " + std::to_string(type) + " is not supported");
    }
}

E4mObject object(ByteReader& reader) {
    E4mObject result;
    result.type = reader.u32();
    expect_version(reader, 0x103, "object");
    if (const std::uint32_t repeated = reader.u32(); repeated != result.type) {
        reader.back(4);
        reader.fail("object type " + std::to_string(result.type) + " is followed by " + std::to_string(repeated));
    }
    result.id = reader.u32();
    result.name = wide(reader);
    for (float& value : result.bounds) value = reader.f32();
    expect_version(reader, 0x118, "object body");
    reader.skip(4);
    result.category = wide(reader);
    result.prototype = wide(reader);
    reader.skip(4);
    for (float& value : result.position) value = reader.f32();
    for (float& value : result.rotation) value = reader.f32();
    reader.skip(8);

    const std::uint32_t children = reader.count(4, "child");
    result.children.reserve(children);
    for (std::uint32_t i = 0; i < children; ++i) result.children.push_back(reader.u32());
    reader.skip(4);
    result.animation = narrow(reader);

    const std::uint32_t commands = reader.count(5, "command");
    result.commands.reserve(commands);
    for (std::uint32_t i = 0; i < commands; ++i) result.commands.push_back(narrow(reader));
    reader.skip(4);
    skip_list(reader, 4, "object list");
    reader.skip(4);
    skip_list(reader, 4, "object list");
    // A byte, the flags, a u32 that is -1 in every installed map and a byte. The flags start as
    // the prototype's Flags: m01's plank holds its prototype's 160.
    reader.skip(1);
    result.flags = reader.u32();
    reader.skip(5);
    // An entry for some of the prototype's fire children: its ID and two bytes, 0 0 or 1 1 in all
    // 569 installed entries. 1 1 lies only in the maps of missions that start with fire, as on
    // mission 01's barrel, so the fire child burns at load (T08 item 4).
    const std::uint32_t fires = reader.count(6, "fire child entry");
    for (std::uint32_t i = 0; i < fires; ++i) {
        const auto id = static_cast<std::int32_t>(reader.u32());
        const std::uint8_t first = reader.u8(), second = reader.u8();
        if (first > 1 || second != first) {
            reader.back(2);
            reader.fail("fire child entry " + std::to_string(i + 1) + " holds " + std::to_string(first) + " " + std::to_string(second) + ", not 0 0 or 1 1");
        }
        if (first == 1) result.burning.push_back(id);
    }
    reader.skip(2);
    result.blocks = wide(reader);

    type_data(reader, result);
    return result;
}
}

E4mMap read_e4m(std::span<const std::byte> data) {
    ByteReader reader(data, "E4M");
    if (reader.u32() != 0x4D334D45) throw Error("not an E4M map, the file does not start with EM3M");
    const std::uint32_t version = reader.u32();
    E4mMap map{};
    map.revision = reader.u32();
    if (version != 0x103 || (map.revision != 291 && map.revision != 292)) {
        throw Error("E4M version " + std::to_string(version) + " revision " + std::to_string(map.revision) +
                    " is not supported");
    }
    if (map.revision == 292) reader.skip(1);
    reader.skip(4);

    constexpr std::uint32_t max_side = 4097;
    map.height_columns = reader.u32();
    map.height_rows = reader.u32();
    if (map.height_columns < 2 || map.height_columns > max_side || map.height_rows < 2 || map.height_rows > max_side) {
        reader.back(8);
        reader.fail("height grid of " + std::to_string(map.height_columns) + " by " + std::to_string(map.height_rows) +
                    " is outside 2 to " + std::to_string(max_side));
    }
    const std::size_t samples = std::size_t{map.height_columns} * map.height_rows;
    if (samples > reader.remaining() / 2) reader.fail("file ends inside the height grid");
    map.heights.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) map.heights.push_back(reader.u16());

    map.terrain = narrow(reader);
    // Two outlines whose meaning is not established.
    for (int i = 0; i < 2; ++i) {
        E4mShape unused{};
        outline(reader, unused);
    }

    // The smallest record seen is a plain object with empty names, about 150 bytes.
    const std::uint32_t objects = reader.count(150, "object");
    const std::uint32_t prototypes = reader.count(6, "prototype");
    map.prototypes.reserve(prototypes);
    for (std::uint32_t i = 0; i < prototypes; ++i) map.prototypes.push_back(wide(reader));

    map.objects.reserve(objects);
    for (std::uint32_t i = 0; i < objects; ++i) {
        try {
            map.objects.push_back(object(reader));
        } catch (const Error& error) {
            throw Error("object " + std::to_string(i + 1) + " of " + std::to_string(objects) + ": " + error.what());
        }
    }

    records(reader, record_min, "water body", [&] { map.water.push_back(water(reader)); });
    records(reader, record_min, "virtual object", [&] { map.virtual_objects.push_back(virtual_object(reader)); });
    records(reader, record_min, "path", [&] { map.paths.push_back(path(reader)); });
    records(reader, record_min, "fire object", [&] { map.fire_objects.push_back(fire_object(reader)); });
    // Two sections that are empty in every installed map, so their records' layout is unknown.
    for (int i = 1; i <= 2; ++i) {
        if (const std::uint32_t count = reader.u32(); count != 0) {
            reader.back(4);
            reader.fail("section " + std::to_string(i) + " after the fire objects holds " + std::to_string(count) +
                        " records, whose layout is unknown");
        }
    }
    records(reader, record_min, "trigger", [&] { map.triggers.push_back(trigger(reader)); });
    records(reader, record_min, "street", [&] { map.streets.push_back(street(reader)); });
    records(reader, record_min, "spawn point", [&] { map.spawn_points.push_back(spawn_point(reader)); });
    properties(reader, map);
    records(reader, record_min, "detail polygon", [&] { map.detail_polygons.push_back(detail_polygon(reader)); });
    records(reader, record_min, "waiting point", [&] { map.waiting_points.push_back(waiting_point(reader)); });
    records(reader, record_min, "ambient sound", [&] { map.ambient_sounds.push_back(ambient_sound(reader)); });
    cameras(reader, map);
    message_groups(reader, map);
    records(reader, record_min, "bridge point", [&] { map.bridge_points.push_back(bridge_point(reader)); });
    records(reader, record_min, "stopping point", [&] { map.stopping_points.push_back(stopping_point(reader)); });
    skip_point_lists(reader);
    records(reader, record_min, "decal", [&] { map.decals.push_back(decal(reader)); });
    closing_data(reader, map);
    if (reader.remaining() != 0) reader.fail(std::to_string(reader.remaining()) + " bytes follow the last section");
    return map;
}
}
