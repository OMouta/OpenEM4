#include "content/error.hpp"
#include "content/prototype.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using content::Error;

namespace {
// Everything below is authored for these tests. No game data is involved.
struct Bytes {
    std::vector<std::byte> data;

    Bytes& u32(std::uint32_t value) {
        for (int i = 0; i < 4; ++i) data.push_back(static_cast<std::byte>(value >> (8 * i)));
        return *this;
    }
    Bytes& text(std::u16string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char16_t unit : value) {
            data.push_back(static_cast<std::byte>(unit & 0xFF));
            data.push_back(static_cast<std::byte>(unit >> 8));
        }
        return *this;
    }
    Bytes& raw(std::string_view value) {
        for (const char c : value) data.push_back(static_cast<std::byte>(c));
        return *this;
    }
    Bytes& open(std::u16string_view name, std::uint32_t children) { return u32(1).text(name).u32(children); }
    Bytes& integer(std::u16string_view name, std::int32_t value) { return text(name).u32(1).u32(static_cast<std::uint32_t>(value)); }
    Bytes& real(std::u16string_view name, float value) { return text(name).u32(2).u32(std::bit_cast<std::uint32_t>(value)); }
    Bytes& string(std::u16string_view name, std::u16string_view value) { return text(name).u32(4).text(value); }
};

Bytes crate_prototype(std::u16string_view model = u"mod:Models/Props/crate.v3o") {
    Bytes file;
    file.text(u"mod:Prototypes/Props/crate.e4p").u32(1);
    file.open(u"Prototype", 2);
    file.open(u"Children", 0).u32(0);
    file.open(u"lights", 1);
    file.open(u"light", 0).u32(2).integer(u"id", -7).string(u"offset", u"1, 2, 3");
    file.u32(0);  // attributes of "lights"
    file.u32(4).string(u"Name", u"Kiste \u00e9 \U0001F4E6").string(u"ModelName", model).integer(u"Placement", 3).real(u"Scale", 1.5f);
    return file;
}

// A square pyramid. Positions are in hundredths, normals have length 256.
constexpr std::string_view pyramid_text =
    "[VNUM=1.43]\r\n"
    "// authored test model\r\n"
    "\r\n"
    "[NUMSURFACES=1]\r\n"
    "[NUMVERTICES=5]\r\n"
    "[NUMBLENDVERTS=0]\r\n"
    "[NUMPOLYGONS=6]\r\n"
    "[NUMBONES=0]\r\n"
    "\r\n"
    "SRF, crate_skin, 0, 0, 0, crate_skin.dds, 517, 0, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0\r\n"
    "D, -250, -250, 0, 0, 0, -256, 0, 0, 0, 0, 0, 0\r\n"
    "D, 250, -250, 0, 0, 0, -256, 1024, 0, 0, 0, 0, 1\r\n"
    "D, 250, 250, 0, 0, 0, -256, 1024, 1024, 0, 0, 0, 2\r\n"
    "D, -250, 250, 0, 0, 0, -256, 0, 1024, 0, 0, 0, 3\r\n"
    "D, 0, 0, 731, 0, 0, 256, 512, 512, 0, 0, 0, 4\r\n"
    "P, 3, 1, 3, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 1, 4, 3, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 1, 2, 5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 2, 3, 5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 3, 4, 5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 4, 1, 5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "BOX, -3, -3, 0, 3, 3, 8\r\n"
    "N, 0, 0, 0, 9\r\n"
    "CBOX, -2.500, -2.500, 0.000, 2.500, 2.500, 7.310\r\n";

std::span<const std::byte> bytes_of(std::string_view text) { return std::as_bytes(std::span(text)); }

// Wraps text in the packed container using one stored deflate block, which needs no compressor.
Bytes packed(std::string_view text) {
    std::uint32_t a = 1, b = 0;
    for (const unsigned char c : text) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    const auto size = static_cast<std::uint16_t>(text.size());
    Bytes file;
    file.u32(0x1337C0D3).u32(1).u32(static_cast<std::uint32_t>(text.size())).u32(0).u32(0);
    file.raw("\x78\x01\x01");
    file.raw({reinterpret_cast<const char*>(&size), 2});
    const std::uint16_t inverse = static_cast<std::uint16_t>(~size);
    file.raw({reinterpret_cast<const char*>(&inverse), 2});
    file.raw(text);
    for (const std::uint32_t part : {b >> 8, b & 0xFF, a >> 8, a & 0xFF}) file.data.push_back(static_cast<std::byte>(part));
    return file;
}

Bytes dds_header(std::uint32_t width, std::uint32_t height, std::string_view four_cc) {
    Bytes file;
    file.raw("DDS ").u32(124).u32(0x1007).u32(height).u32(width);
    while (file.data.size() < 76) file.u32(0);
    file.u32(32).u32(0x4).raw(four_cc);
    while (file.data.size() < 128) file.u32(0);
    return file;
}

struct TemporaryRoot {
    std::filesystem::path path = std::filesystem::temp_directory_path() / "openem4-content-test";

    TemporaryRoot() {
        std::filesystem::remove_all(path);
    }
    ~TemporaryRoot() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    void write(const char* relative, std::span<const std::byte> data) const {
        const std::filesystem::path file = path / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
};
}

TEST_CASE("An authored prototype tree reads back with names, nesting and typed values") {
    const content::E4pFile file = content::read_e4p(crate_prototype().data);
    REQUIRE(file.path == "mod:Prototypes/Props/crate.e4p");
    REQUIRE(file.root.name == "Prototype");
    REQUIRE(file.root.children.size() == 2);
    REQUIRE(file.root.children[0].name == "Children");

    const content::E4pElement& light = file.root.children[1].children.at(0);
    REQUIRE(light.name == "light");
    REQUIRE(std::get<std::int32_t>(*light.attribute("id")) == -7);
    REQUIRE(std::get<std::string>(*light.attribute("offset")) == "1, 2, 3");

    REQUIRE(std::get<std::string>(*file.root.attribute("Name")) == "Kiste \xC3\xA9 \xF0\x9F\x93\xA6");
    REQUIRE(std::get<std::int32_t>(*file.root.attribute("Placement")) == 3);
    REQUIRE(std::get<float>(*file.root.attribute("Scale")) == 1.5f);
    REQUIRE(file.root.attribute("placement") == nullptr);
}

TEST_CASE("The prototype reader rejects damaged input without reading past it") {
    const std::vector<std::byte> good = crate_prototype().data;

    SECTION("every truncation") {
        for (std::size_t size = 0; size < good.size(); ++size) {
            REQUIRE_THROWS_AS(content::read_e4p(std::span(good).first(size)), Error);
        }
    }
    SECTION("trailing bytes") {
        std::vector<std::byte> data = good;
        data.push_back(std::byte{0});
        REQUIRE_THROWS_WITH(content::read_e4p(data), ContainsSubstring("follow the root element"));
    }
    SECTION("unknown attribute type") {
        Bytes file;
        file.text(u"x").u32(1).open(u"Prototype", 0).u32(1).text(u"colour").u32(3).u32(0);
        REQUIRE_THROWS_WITH(content::read_e4p(file.data), ContainsSubstring("'colour' has unsupported type 3"));
    }
    SECTION("a count larger than the file") {
        Bytes file;
        file.text(u"x").u32(1).open(u"Prototype", 0x40000000).u32(0);
        REQUIRE_THROWS_WITH(content::read_e4p(file.data), ContainsSubstring("cannot fit"));
    }
    SECTION("unbounded nesting") {
        Bytes file;
        file.text(u"x").u32(1);
        for (int i = 0; i < 40; ++i) file.open(u"e", 1);
        file.open(u"e", 0);
        for (int i = 0; i < 41; ++i) file.u32(0);
        REQUIRE_THROWS_WITH(content::read_e4p(file.data), ContainsSubstring("nest deeper"));
    }
    SECTION("the XML text form") {
        Bytes file;
        file.raw("\xFF\xFE").raw({"<\0P\0", 4});
        REQUIRE_THROWS_WITH(content::read_e4p(file.data), ContainsSubstring("XML text"));
    }
    SECTION("an unpaired surrogate") {
        Bytes file;
        file.text(u"x").u32(1).open(std::u16string_view(u"\xD800", 1), 0).u32(0);
        REQUIRE_THROWS_WITH(content::read_e4p(file.data), ContainsSubstring("surrogate"));
    }
}

TEST_CASE("An authored model decodes the same from text and from the packed container") {
    const Bytes container = packed(pyramid_text);
    for (const std::span<const std::byte> input : {bytes_of(pyramid_text), std::span<const std::byte>(container.data)}) {
        const content::V3oModel model = content::read_v3o(input);
        REQUIRE(model.version == "1.43");
        REQUIRE(model.surfaces.size() == 1);
        REQUIRE(model.surfaces[0].name == "crate_skin");
        REQUIRE(model.surfaces[0].texture == "crate_skin.dds");
        REQUIRE(model.surfaces[0].fields.size() == 18);
        REQUIRE(model.vertices.size() == 5);
        REQUIRE(model.vertices[4].position == std::array{0, 0, 731});
        REQUIRE(model.vertices[4].normal == std::array{0, 0, 256});
        REQUIRE(model.vertices[2].uv == std::array{1024, 1024});
        REQUIRE(model.vertices[3].rest == std::array{0, 0, 0, 3});
        REQUIRE(model.triangles.size() == 6);
        REQUIRE(model.triangles[5].vertices == std::array<std::uint32_t, 3>{3, 0, 4});
        REQUIRE(model.triangles[5].rest[4] == 1);
        REQUIRE(model.box == std::array{-3, -3, 0, 3, 3, 8});
    }
}

TEST_CASE("The model decoder names what it rejects") {
    const auto with = [](std::string_view from, std::string_view to) {
        std::string text(pyramid_text);
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    const auto read = [](std::string_view text) { return content::read_v3o(bytes_of(text)); };

    REQUIRE_THROWS_WITH(read(with("[NUMVERTICES=5]", "[NUMVERTICES=6]")), ContainsSubstring("NUMVERTICES=6 but holds 5"));
    REQUIRE_THROWS_WITH(read(with("P, 3, 4, 1, 5", "P, 3, 4, 1, 6")), ContainsSubstring("vertex 6 of 5"));
    REQUIRE_THROWS_WITH(read(with("P, 3, 4, 1, 5", "P, 3, 4, 0, 5")), ContainsSubstring("line 21"));
    REQUIRE_THROWS_WITH(read(with("P, 3, 4, 1, 5", "P, 4, 4, 1, 5")), ContainsSubstring("only triangles"));
    REQUIRE_THROWS_WITH(read(with("D, 0, 0, 731", "D, 0, 0, 7.31")), ContainsSubstring("'7.31' is not a 32-bit integer"));
    REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "Q, 1")), ContainsSubstring("unknown record 'Q'"));
    REQUIRE_THROWS_WITH(read(with("[NUMBONES=0]", "[NUMBONES=2]")), ContainsSubstring("animated models"));
    REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "A, 1, 2, 3")), ContainsSubstring("animated models"));
    REQUIRE_THROWS_WITH(read(std::string_view("DDS |\0\0\0", 8)), ContainsSubstring("not a packed or text V3O"));

    SECTION("a tool credit line in brackets is not data") {
        REQUIRE(read(with("// authored test model", "[(C) - somebody 2007]")).vertices.size() == 5);
    }
    SECTION("a packed stream may stop without its final block and checksum") {
        std::vector<std::byte> open_ended = packed(pyramid_text).data;
        open_ended.resize(open_ended.size() - 4);
        open_ended[22] = std::byte{0};  // Clear the stored block's final flag.
        REQUIRE(content::read_v3o(open_ended).triangles.size() == 6);
    }
    SECTION("damaged packed containers") {
        const std::vector<std::byte> good = packed(pyramid_text).data;
        // Losing any of the text is an error. Losing only the 4-byte checksum is not, see below.
        for (std::size_t size = 0; size < good.size() - 4; ++size) {
            REQUIRE_THROWS_AS(content::read_v3o(std::span(good).first(size)), Error);
        }
        std::vector<std::byte> longer = good;
        longer.push_back(std::byte{0});
        REQUIRE_THROWS_WITH(content::read_v3o(longer), ContainsSubstring("compressed bytes remain"));

        std::vector<std::byte> wrong_size = good;
        wrong_size[8] = static_cast<std::byte>(std::to_integer<unsigned>(wrong_size[8]) + 1);
        REQUIRE_THROWS_AS(content::read_v3o(wrong_size), Error);

        Bytes bomb;
        bomb.u32(0x1337C0D3).u32(1).u32(60 * 1024 * 1024).u32(0).u32(0).raw("\x78\x01");
        REQUIRE_THROWS_WITH(content::read_v3o(bomb.data), ContainsSubstring("declares"));
    }
}

TEST_CASE("A prototype resolves to its model and texture through logical paths") {
    const TemporaryRoot root;
    root.write("Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("Models/Props/crate.v3o", packed(pyramid_text).data);
    root.write("Models/Props/crate_skin.dds", dds_header(8, 4, "DXT5").data);

    const content::PrototypeAssets assets = content::load_prototype(root.path, "mod:Prototypes/Props/crate.e4p");
    REQUIRE(assets.model_reference == "mod:Models/Props/crate.v3o");
    REQUIRE(assets.model.triangles.size() == 6);
    REQUIRE(assets.textures.size() == 1);
    REQUIRE(assets.textures[0].file == root.path / "Models/Props/crate_skin.dds");
    REQUIRE(assets.textures[0].dds->width == 8);
    REQUIRE(assets.textures[0].dds->height == 4);
    REQUIRE(assets.textures[0].dds->four_cc == "DXT5");

    SECTION("a missing texture names the model and surface") {
        std::filesystem::remove(root.path / "Models/Props/crate_skin.dds");
        REQUIRE_THROWS_WITH(content::load_prototype(root.path, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Models/Props/crate.v3o surface 'crate_skin' texture 'crate_skin.dds'"));
    }
    SECTION("a damaged model names its logical path") {
        root.write("Models/Props/crate.v3o", bytes_of("D, 1, 2\r\n"));
        REQUIRE_THROWS_WITH(content::load_prototype(root.path, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Models/Props/crate.v3o: V3O line 1"));
    }
    SECTION("references cannot leave the root") {
        root.write("Prototypes/Props/crate.e4p", crate_prototype(u"mod:Models/../../outside.v3o").data);
        REQUIRE_THROWS_WITH(content::load_prototype(root.path, "mod:Prototypes/Props/crate.e4p"), ContainsSubstring("leaves the content root"));
        REQUIRE_THROWS_AS(content::resolve_logical(root.path, "C:/Windows/win.ini"), Error);
        REQUIRE_THROWS_AS(content::resolve_logical(root.path, "mod:C:/Windows/win.ini"), Error);
    }
    SECTION("the base game's leading slash form resolves") {
        REQUIRE(content::resolve_logical(root.path, "mod:/Emitter/a.xml") == root.path / "Emitter/a.xml");
    }
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("The installed ambulance prototype reproduces the recorded model and texture facts") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");

    const content::PrototypeAssets assets = content::load_prototype(data_directory, "mod:Prototypes/Vehicles/Ambulance/itw.e4p");
    REQUIRE(assets.model_reference == "mod:Models/Vehicles/Ambulance/itw.V3O");
    REQUIRE(assets.model.surfaces.size() == 1);
    REQUIRE(assets.model.vertices.size() == 1183);
    REQUIRE(assets.model.triangles.size() == 876);
    REQUIRE(assets.model.surfaces[0].texture == "itw_normal.dds");
    REQUIRE(assets.textures[0].dds->width == 256);
    REQUIRE(assets.textures[0].dds->height == 256);
    REQUIRE(assets.textures[0].dds->four_cc == "DXT1");

    // The BOX record equals the vertex bounds in hundredths, rounded outward to whole units.
    std::array<std::int32_t, 6> bounds{INT32_MAX, INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN, INT32_MIN};
    for (const content::V3oVertex& vertex : assets.model.vertices) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            bounds[axis] = std::min(bounds[axis], vertex.position[axis]);
            bounds[axis + 3] = std::max(bounds[axis + 3], vertex.position[axis]);
        }
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        REQUIRE(static_cast<std::int32_t>(std::floor(bounds[axis] / 100.0)) == (*assets.model.box)[axis]);
        REQUIRE(static_cast<std::int32_t>(std::ceil(bounds[axis + 3] / 100.0)) == (*assets.model.box)[axis + 3]);
    }
}
