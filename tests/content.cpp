#include "content/error.hpp"
#include "content/files.hpp"
#include "content/fire.hpp"
#include "content/jpeg.hpp"
#include "content/map.hpp"
#include "content/packed.hpp"
#include "content/effect.hpp"
#include "content/prototype.hpp"
#include "content/router.hpp"
#include "content/terrain_rules.hpp"
#include "content/tga.hpp"
#include "content/units.hpp"
#include "content/xml.hpp"
#include "content/vmo.hpp"
#include "scene/animation.hpp"
#include "scene/light.hpp"
#include "scene/material.hpp"
#include "scene/mesh.hpp"
#include "scene/particles.hpp"
#include "scene/sprite.hpp"
#include "heap.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using content::Error;

namespace {
// The message of the content::Error a call throws, or empty if it returns.
template <typename Call>
std::string error_from(Call&& call) {
    try {
        call();
    } catch (const Error& error) {
        return error.what();
    }
    return {};
}
}

namespace {
// Everything below is authored for these tests. No game data is involved.
struct Bytes {
    std::vector<std::byte> data;

    Bytes& u32(std::uint32_t value) {
        for (int i = 0; i < 4; ++i) data.push_back(static_cast<std::byte>(value >> (8 * i)));
        return *this;
    }
    Bytes& u16(std::uint16_t value) {
        data.push_back(static_cast<std::byte>(value & 0xFF));
        data.push_back(static_cast<std::byte>(value >> 8));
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
    Bytes& u8(std::uint8_t value) {
        data.push_back(static_cast<std::byte>(value));
        return *this;
    }
    Bytes& f32(float value) { return u32(std::bit_cast<std::uint32_t>(value)); }
    // Map text: length-prefixed with a zero terminator the length does not count.
    Bytes& wide(std::u16string_view value) { return text(value).u16(0); }
    Bytes& narrow(std::string_view value) { return u32(static_cast<std::uint32_t>(value.size())).raw(value).u8(0); }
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
    file.open(u"light", 0).u32(9).integer(u"id", -7).string(u"offset", u"1, 2, 3").integer(u"lighttype", 3).integer(u"lightvis", 1);
    file.real(u"flashfreq", 0).real(u"flashoffs", 0).integer(u"corona", 1).string(u"coronatex", u"crate_glow.tga").real(u"coronasize", 12.5f);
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

// A skeletal model: two bones, the second a child of the first, sharing vertex 3 equally. Each
// vertex's position is in the space of the first bone that moves it, and the BP record gives
// vertex 3 in the second bone's space.
constexpr std::string_view arm_text =
    "[VNUM=1.43]\r\n"
    "[SKELETAL]\r\n"
    "[BLENDED]\r\n"
    "[NUMSURFACES=1]\r\n"
    "[NUMVERTICES=4]\r\n"
    "[NUMBLENDVERTS=1]\r\n"
    "[NUMPOLYGONS=2]\r\n"
    "[NUMBONES=2]\r\n"
    "SRF, sleeve, 0, 0, 0, sleeve.dds, 517, 0, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0\r\n"
    "D, 0, -50, 0, 0, 0, 256, 0, 0, 0, 0, 0, 0\r\n"
    "D, 0, 50, 0, 0, 0, 256, 0, 1024, 0, 0, 0, 0\r\n"
    "D, 200, 0, 0, 0, 0, 256, 512, 512, 0, 0, 0, 0\r\n"
    "D, 150, 0, 0, 0, 0, 256, 1024, 512, 0, 0, 0, 0\r\n"
    "BP, -50, 0, 0, 0, 0, 256, 3, 2\r\n"
    "P, 3, 1, 3, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 2, 3, 4, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "K, upper, 0, 0, 2, 0, -50, 0, 200, 50, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, "
    "0, 0, 0, 0, 0, 0, 0, 0, 3, 1, 1024, 2, 1024, 3, 512\r\n"
    "K, lower, 1, 0, 0, -50, 0, 0, 150, 0, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, "
    "0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 512, 4, 1024\r\n"
    "BOX, 0, -1, 0, 4, 1, 0\r\n"
    "N, 0, 0, 0, 4\r\n"
    "CBOX, 0.000, -0.500, 0.000, 3.500, 0.500, 0.000\r\n";

std::span<const std::byte> bytes_of(std::string_view text) { return std::as_bytes(std::span(text)); }
std::string_view as_text(std::span<const std::byte> data) { return {reinterpret_cast<const char*>(data.data()), data.size()}; }

// Drops the last value of every record with this tag, as some mod tools write them.
std::string without_last_value(std::string_view text, std::string_view tag) {
    std::string result;
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size() - 1);
        std::string line(text.substr(start, end + 1 - start));
        start = end + 1;
        if (line.starts_with(std::string(tag) + ",")) line.erase(line.rfind(','), line.find('\r') - line.rfind(','));
        result += line;
    }
    return result;
}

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

// The pyramid model compressed by Python's zlib at level 9, with dynamic Huffman codes and with the
// fixed ones (strategy Z_FIXED), to exercise more of inflate than the stored block above.
constexpr std::string_view pyramid_dynamic_hex =
    "78da9d915d6b83301486ef03f90ff9012e3d49fcd82ebc585b3b069d16b3968d524699c2c63e0ad5fdff25316a6af14648cec979f33e8713"
    "ddefd2ed53cca82f0e18cd66e4f8577f9cce6541eab2aac9cfa928bf31c268af5c729bafee17898cd9a1117649fefca885c00af375922eb5"
    "2a63b0d2265bbf3e64a98cc3d693a549738d91cc571e793f1febf2adfafafcf508b4ab176951541e0958e4dc3ac728ecb756305a7ae48607"
    "d0c66ea932744a70fce37606dcbf24584f8c03038c3b538d0c35208421ec1305eb1a6977c0b80d9dddc768a320d5c6443e18f9fad9575fa1"
    "c37d73988cebd1a6e2dcc4c9b830c34fc67d639e80cfb317f52345b3a11de516a3d4f1dd61b4688c9c06007d060a3ad9caa6880aa63aff03"
    "4f54abbf";
constexpr std::string_view pyramid_fixed_hex =
    "78018b0ef30bf5b535d433318ee5e5d2d757482c2dc9c82f4a4d5128492d2e51c8cd4f49cde1e5e2e58a06aa0a0e0d727374760db6358c85"
    "0884b906857882044ca1024e3eae7e2e20d1605b03a85080bf4fa4bbbf5fb0ad194c8dbf9f2b449a972b38c84d4721b928b12435be383b33"
    "4f47c1008610827a2929c53a0aa686e648b2484c7333040689f072b9e828e81a991ac048380272cd90b80648ea712b3734303241d56188d0"
    "815b039a36232457e170149a0e63b00ea8178d0de10681549b1a1a4109b872135eae00a026a03160d208cdc998dec60805b8761330836ced"
    "20a791abdd084c92addd18ec78b2b59b801593a1ddc93f021891c6106c00738a052f971f923a4b5e2e678842233d530303046da06700a2a0"
    "3c2865ae676c083419004f54abbf";

// A zlib stream given in hex, in the packed container with the size it inflates to.
Bytes packed_stream(std::string_view hex, std::size_t inflated) {
    Bytes file;
    file.u32(0x1337C0D3).u32(1).u32(static_cast<std::uint32_t>(inflated)).u32(0).u32(0);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) file.u8(static_cast<std::uint8_t>(std::stoul(std::string(hex.substr(i, 2)), nullptr, 16)));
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
    // Each test process has its own, so that test runs from several checkouts at once do not
    // remove each other's files.
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("openem4-content-test-" + std::to_string(process_tag()));

    static std::uint32_t process_tag() {
        static const std::uint32_t tag = std::random_device{}();
        return tag;
    }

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
    SECTION("child counts at every depth hold no room for children the file lacks") {
        // Each element claims as many children as the rest of the file could hold. Room for every
        // claim would be about five times the file at each of the 33 depths.
        constexpr std::size_t padding = 1 << 20;
        Bytes file;
        file.text(u"x").u32(1);
        for (int i = 0; i < 34; ++i) file.open(u"e", padding / 16);
        file.data.resize(file.data.size() + padding);
        std::string message;
        const std::size_t peak = peak_heap([&] { message = error_from([&] { content::read_e4p(file.data); }); });
        REQUIRE_THAT(message, ContainsSubstring("nest deeper"));
        REQUIRE(peak < padding);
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

TEST_CASE("A packed model whose data ends early loads without the frame the end falls in") {
    std::string text(pyramid_text);
    text += "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, 256\r\nM, lift1, 30\r\nA, 5, 0, 0, 100, 0, 0, 256\r\nA, 4, 0, 0, 100, 0, 0, 256\r\n";
    Bytes container = packed(text);
    container.data.resize(container.data.size() - 4 - 12);  // The checksum and the end of the last record.
    const content::V3oModel model = content::read_v3o(container.data);
    REQUIRE(model.triangles.size() == 6);
    REQUIRE(model.muscle_frames.size() == 1);
    REQUIRE(model.muscle_frames[0].name == "lift0");

    // Other readers of the container want every byte, and a model cut anywhere else is an error.
    REQUIRE_THROWS_WITH(content::inflate_packed(container.data), ContainsSubstring("header declares"));
    Bytes cut_mesh = packed(pyramid_text);
    cut_mesh.data.resize(cut_mesh.data.size() - 4 - 100);
    REQUIRE_THROWS_WITH(content::read_v3o(cut_mesh.data), ContainsSubstring("outside its animation frames"));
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
    REQUIRE_THROWS_WITH(read(with("[NUMBONES=0]", "[NUMBONES=2]")), ContainsSubstring("NUMBONES=2 but holds 0"));
    REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "K, 1, 2, 3")), ContainsSubstring("K record has 3 values and no weight count"));
    REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "A, 1, 0, 0, 5, 0, 0, 256")), ContainsSubstring("A record before any M record"));
    REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "M, lift0, 1\r\nA, 6, 0, 0, 5, 0, 0, 256")), ContainsSubstring("frame 'lift0' uses vertex 6 of 5"));

    SECTION("vertex animation frames are kept as stored") {
        const content::V3oModel model = read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, 256\r\nM, lift1, 1"));
        REQUIRE(model.triangles.size() == 6);
        REQUIRE(model.muscle_frames.size() == 2);
        REQUIRE(model.muscle_frames[0].name == "lift0");
        REQUIRE(model.muscle_frames[0].value == 30);
        REQUIRE(model.muscle_frames[0].vertices.size() == 1);
        REQUIRE(model.muscle_frames[0].vertices[0].vertex == 4);
        REQUIRE(model.muscle_frames[0].vertices[0].position == std::array{0, 0, 900});
        REQUIRE(model.muscle_frames[1].vertices.empty());
    }
    REQUIRE_THROWS_WITH(read(std::string_view("DDS |\0\0\0", 8)), ContainsSubstring("a DDS image, not a model"));
    REQUIRE_THROWS_WITH(content::read_v3o(packed(std::string_view("DDS |\0\0\0", 8)).data), ContainsSubstring("a packed DDS image, not a model"));
    REQUIRE_THROWS_WITH(read(std::string_view("\x01\x02\x03\x04", 4)), ContainsSubstring("not a packed or text V3O, starts with 01 02 03 04"));
    REQUIRE_THROWS_WITH(read(with("[VNUM=1.", "\xc4\x20\x94\x02\x08\x9f\x2d\x09")), ContainsSubstring("V3O text whose first line holds bytes that are not text"));

    SECTION("vertex records with 11 values leave the last value zero") {
        const content::V3oModel model = read(without_last_value(pyramid_text, "D"));
        REQUIRE(model.vertices.size() == 5);
        REQUIRE(model.vertices[4].position == std::array{0, 0, 731});
        REQUIRE(model.vertices[2].uv == std::array{1024, 1024});
        REQUIRE(model.vertices[3].rest == std::array{0, 0, 0, 0});
        REQUIRE_THROWS_WITH(read(without_last_value(without_last_value(pyramid_text, "D"), "D")),
                            ContainsSubstring("D record has 10 values, expected 11 or 12"));
    }
    SECTION("surface records with 17 values keep their name and texture") {
        const content::V3oModel model = read(without_last_value(pyramid_text, "SRF"));
        REQUIRE(model.surfaces.size() == 1);
        REQUIRE(model.surfaces[0].name == "crate_skin");
        REQUIRE(model.surfaces[0].texture == "crate_skin.dds");
        REQUIRE(model.surfaces[0].fields.size() == 17);
    }
    SECTION("polygon records with 19 values keep their corners and surface number") {
        const content::V3oModel model = read(without_last_value(pyramid_text, "P"));
        REQUIRE(model.triangles.size() == 6);
        REQUIRE(model.triangles[5].vertices == std::array<std::uint32_t, 3>{3, 0, 4});
        REQUIRE(model.triangles[5].rest[4] == 1);
        REQUIRE(model.triangles[5].rest[15] == 0);
        REQUIRE(scene::build_mesh(model).groups.size() == 1);
    }

    SECTION("an animation record with 8 values has a zero before its normal") {
        const content::V3oModel model = read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, 0, 256\r\nA, 4, 0, 0, 900, 0, 0, -256"));
        REQUIRE(model.muscle_frames[0].vertices[0].position == std::array{0, 0, 900});
        REQUIRE(model.muscle_frames[0].vertices[0].normal == std::array{0, 0, 256});
        REQUIRE(model.muscle_frames[0].vertices[1].normal == std::array{0, 0, -256});
        REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 7, 0, 0, 256")),
                            ContainsSubstring("A record with 8 values has 7 where a zero was expected"));
        REQUIRE_THROWS_WITH(read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, 0, 0, 256")),
                            ContainsSubstring("A record has 9 values, expected 7 or 8 or 12"));
    }
    SECTION("an animation record with 12 values has a position and no normal") {
        // After the position, the values repeat the vertex record from its normal's second value.
        const content::V3oModel model = read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 256, 512, 512, 0, 0, 0, 4"));
        REQUIRE(model.muscle_frames[0].vertices[0].vertex == 4);
        REQUIRE(model.muscle_frames[0].vertices[0].position == std::array{0, 0, 900});
        REQUIRE(!model.muscle_frames[0].vertices[0].normal);
    }
    SECTION("an empty integer field reads as zero") {
        const content::V3oModel model = read(with("D, 250, 250, 0, 0, 0, -256, 1024, 1024, 0, 0, 0, 2", "D, 250, 250, , 0, 0, -256, 1024, 1024, 0, 0,,"));
        REQUIRE(model.vertices[2].position == std::array{250, 250, 0});
        REQUIRE(model.vertices[2].rest == std::array{0, 0, 0, 0});
        const content::V3oModel animated = read(with("N, 0, 0, 0, 9", "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, "));
        REQUIRE(animated.muscle_frames[0].vertices[0].normal == std::array{0, 0, 0});
        REQUIRE_THROWS_WITH(read(with("P, 3, 4, 1, 5", "P, 3, 4, , 5")), ContainsSubstring("vertex index 0 is below 1"));
    }
    SECTION("a model may declare no counts") {
        std::string text(pyramid_text);
        for (std::size_t header = text.find("[NUM"); header != std::string::npos; header = text.find("[NUM")) {
            text.erase(header, text.find('\n', header) + 1 - header);
        }
        REQUIRE(text.find("[NUM") == std::string::npos);
        const content::V3oModel model = read(text);
        REQUIRE(model.vertices.size() == 5);
        REQUIRE(model.triangles.size() == 6);
    }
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

TEST_CASE("A skeletal model keeps its bones, weights and blended vertices as stored") {
    const auto read = [](std::string_view text) { return content::read_v3o(bytes_of(text)); };
    const content::V3oModel model = read(arm_text);
    REQUIRE(model.vertices.size() == 4);
    REQUIRE(model.triangles.size() == 2);
    REQUIRE(model.bones.size() == 2);

    const content::V3oBone& upper = model.bones[0];
    REQUIRE(upper.name == "upper");
    REQUIRE(!upper.parent);
    REQUIRE(!upper.next_sibling);
    REQUIRE(upper.first_child == 1u);
    REQUIRE(upper.bounds == std::array{0, -50, 0, 200, 50, 0});
    REQUIRE(upper.matrix[0] == 16384);
    REQUIRE(upper.matrix[15] == 16384);
    REQUIRE(upper.weights.size() == 3);
    REQUIRE(upper.weights[2].vertex == 2);
    REQUIRE(upper.weights[2].weight == 512);

    const content::V3oBone& lower = model.bones[1];
    REQUIRE(lower.parent == 0u);
    REQUIRE(!lower.first_child);
    REQUIRE(lower.weights.size() == 2);
    REQUIRE(lower.weights[1].vertex == 3);
    REQUIRE(lower.weights[1].weight == 1024);

    REQUIRE(model.blends.size() == 1);
    REQUIRE(model.blends[0].vertex == 2);
    REQUIRE(model.blends[0].bone == 1);
    REQUIRE(model.blends[0].position == std::array{-50, 0, 0});
    REQUIRE(model.blends[0].normal == std::array{0, 0, 256});

    // The mesh keeps each vertex in its bone's space until skin places it.
    REQUIRE(scene::build_mesh(model).vertices[3].position[0] == 1.5f);

    const auto with = [](std::string_view from, std::string_view to) {
        std::string text(arm_text);
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    SECTION("a bone without weights may end with a comma") {
        std::string text = with("[NUMBONES=2]", "[NUMBONES=3]");
        text.insert(text.find("BOX"), "K, tip, 2, 0, 0, 0, 0, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, 0, 0, 0, 0, 16384, "
                                      "0, 0, 0, 0, 0, 0, 0, 0, 0,\r\n");
        const content::V3oModel tipped = read(text);
        REQUIRE(tipped.bones.size() == 3);
        REQUIRE(tipped.bones[2].parent == 1u);
        REQUIRE(tipped.bones[2].weights.empty());
    }
    SECTION("the blend count is not checked, as some mod tools declare none") {
        REQUIRE(read(with("[NUMBLENDVERTS=1]", "[NUMBLENDVERTS=0]")).blends.size() == 1);
    }
    SECTION("damaged bones and blends are rejected") {
        REQUIRE_THROWS_WITH(read(with("[NUMBONES=2]", "[NUMBONES=3]")), ContainsSubstring("NUMBONES=3 but holds 2"));
        REQUIRE_THROWS_WITH(read(with("4, 1024\r\n", "4, 1024, 1\r\n")), ContainsSubstring("K record has 40 values, expected 39 for 2 weights"));
        REQUIRE_THROWS_WITH(read(with("4, 1024\r\n", "5, 1024\r\n")), ContainsSubstring("bone 'lower' moves vertex 5 of 4"));
        REQUIRE_THROWS_WITH(read(with("K, lower, 1, 0, 0", "K, lower, 2, 0, 0")), ContainsSubstring("names bone 2 as its parent, which does not come before it"));
        REQUIRE_THROWS_WITH(read(with("K, upper, 0, 0, 2", "K, upper, 0, 0, 3")), ContainsSubstring("bone 'upper' links to bone 3 of 2"));
        REQUIRE_THROWS_WITH(read(with("K, upper, 0, 0, 2", "K, upper, 0, -1, 2")), ContainsSubstring("bone link -1 is below 0"));
        // Links that could loop.
        REQUIRE_THROWS_WITH(read(with("K, upper, 0, 0, 2", "K, upper, 0, 0, 1")),
                            ContainsSubstring("bone 'upper' names bone 1 as its first child, which does not name it as its parent"));
        REQUIRE_THROWS_WITH(read(with("K, lower, 1, 0, 0", "K, lower, 1, 2, 0")),
                            ContainsSubstring("bone 'lower' names bone 2 as its next sibling, which does not follow it under the same parent"));
        REQUIRE_THROWS_WITH(read(with("K, upper, 0, 0, 2", "K, upper, 0, 2, 2")), ContainsSubstring("bone 'upper' names bone 2 as its next sibling"));
        REQUIRE_THROWS_WITH(read(with("256, 3, 2\r\n", "256, 3, 3\r\n")), ContainsSubstring("blend record uses vertex 3 of 4 and bone 3 of 2"));
        REQUIRE_THROWS_WITH(read(with("256, 3, 2\r\n", "256, 0, 2\r\n")), ContainsSubstring("vertex index 0 is below 1"));
    }
}

namespace {
using Matrix = std::array<float, 16>;

// A turn about +Z by a number of quarter turns, then a move, as the rows of a 4x4 matrix.
Matrix quarter_turns(int turns, float x, float y, float z) {
    constexpr float cosines[]{1, 0, -1, 0}, sines[]{0, 1, 0, -1};
    const float c = cosines[turns % 4], s = sines[turns % 4];
    return {c, -s, 0, x, s, c, 0, y, 0, 0, 1, z, 0, 0, 0, 1};
}

// Animations for the two bones of arm_text. The bind pose lifts the upper bone one unit and puts
// the lower bone's origin 2.5 units along it, where both positions of vertex 3 meet. "bend" turns
// each bone a quarter turn about Z over 100 milliseconds.
Bytes arm_vmo(std::uint16_t version = 0x143) {
    struct Animation {
        std::string_view name;
        std::vector<std::uint32_t> times;
        std::vector<std::array<Matrix, 2>> frames;
    };
    const Matrix upper = quarter_turns(0, 0, 0, 1), lower = quarter_turns(0, 2.5f, 0, 0);
    const std::vector<Animation> animations{
        {"BindPose", {1}, {{upper, lower}}},
        {"bend", {100, 1}, {{upper, lower}, {quarter_turns(1, 0, 0, 1), quarter_turns(1, 2.5f, 0, 0)}}},
    };
    Bytes file;
    file.raw("VMOT").u16(version).u16(2).u32(3).u32(2);
    for (const Animation& animation : animations) {
        const std::size_t frames = animation.frames.size();
        file.raw(animation.name).u8(0);
        for (int i = 0; i < 17; ++i) file.u8(0);
        file.u16(static_cast<std::uint16_t>(frames)).u16(2);
        for (std::size_t i = 0; i < 6 * frames; ++i) version == 0x143 ? file.u32(7) : file.u16(7);  // Bounds, not read.
        for (const std::uint32_t time : animation.times) file.u32(time);
        for (std::size_t i = 0; i < 24 * frames; ++i) file.u8(0);
        for (std::size_t bone = 0; bone < 2; ++bone) {
            file.raw(bone == 0 ? "upper" : "lower").u8(0);
            for (const std::array<Matrix, 2>& frame : animation.frames) {
                for (const float value : frame[bone]) file.f32(value);
            }
        }
    }
    return file;
}
}

TEST_CASE("An authored animation file reads back with its bones, frame times and transforms") {
    const std::vector<std::byte> good = arm_vmo().data;
    const content::VmoFile file = content::read_vmo(good);
    REQUIRE(file.bones == std::vector<std::string>{"upper", "lower"});
    REQUIRE(file.animations.size() == 2);
    REQUIRE(file.animations[0].name == "BindPose");
    const content::VmoAnimation* bend = file.animation("bend");
    REQUIRE(bend == &file.animations[1]);
    REQUIRE(!file.animation("walk"));
    REQUIRE(bend->times == std::vector<std::uint32_t>{100, 1});
    // Frame by frame, bone by bone, each as three rows with the move in the last column.
    REQUIRE(bend->transforms.size() == 4);
    REQUIRE(bend->transforms[1] == std::array<float, 12>{1, 0, 0, 2.5f, 0, 1, 0, 0, 0, 0, 1, 0});
    REQUIRE(bend->transforms[2] == std::array<float, 12>{0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1});
    // Version 0x141 stores frame bounds in 16 bits.
    REQUIRE(content::read_vmo(arm_vmo(0x141).data).animations[1].transforms == bend->transforms);

    const auto read = [](std::vector<std::byte> data) { return content::read_vmo(data); };
    const auto at = [&](std::string_view text, std::size_t occurrence) {
        const auto bytes = std::as_bytes(std::span(text));
        auto found = good.begin();
        for (std::size_t i = 0; i <= occurrence; ++i) found = std::search(i == 0 ? good.begin() : found + 1, good.end(), bytes.begin(), bytes.end());
        return static_cast<std::size_t>(found - good.begin());
    };
    const auto changed = [&](std::size_t offset, std::initializer_list<std::uint8_t> bytes) {
        std::vector<std::byte> data = good;
        for (const std::uint8_t byte : bytes) data[offset++] = static_cast<std::byte>(byte);
        return data;
    };
    REQUIRE_THROWS_WITH(read(changed(0, {'V', 'M', 'O', 'X'})), ContainsSubstring("does not start with VMOT"));
    REQUIRE_THROWS_WITH(read(changed(4, {0x42, 0x01})), ContainsSubstring("version 0x142 is not 0x141 or 0x143"));
    REQUIRE_THROWS_WITH(read(changed(8, {4})), ContainsSubstring("VMO declares 4 frames and holds 3"));
    REQUIRE_THROWS_WITH(read(changed(12, {3})), ContainsSubstring("animation 'BindPose' has 2 bones, the file 3"));
    REQUIRE_THROWS_WITH(read(changed(16 + 9 + 17, {0})), ContainsSubstring("animation 'BindPose' has no frames"));
    REQUIRE_THROWS_WITH(read(changed(16 + 9 + 17, {200})), ContainsSubstring("animation 'BindPose' with 200 frames of 2 bones needs"));
    REQUIRE_THROWS_WITH(read(changed(at("lower", 1), {'l', 'o', 'w', 'a'})), ContainsSubstring("animation 'bend' names bone 2 'lowar', the first animation 'lower'"));
    REQUIRE_THROWS_WITH(read(changed(at("upper", 0), {'u', 0x01})), ContainsSubstring("byte 1 in a name"));
    // The last value of the last matrix, then its first value.
    REQUIRE_THROWS_WITH(read(changed(good.size() - 4, {0, 0, 0, 0x40})), ContainsSubstring("bone 'lower' of animation 'bend' has a matrix whose last row is not 0, 0, 0, 1"));
    REQUIRE_THROWS_WITH(read(changed(good.size() - 64, {0, 0, 0xC0, 0x7F})), ContainsSubstring("bone 'lower' of animation 'bend' holds a value that is not finite"));
    std::vector<std::byte> longer = good;
    longer.push_back(std::byte{0});
    REQUIRE_THROWS_WITH(read(longer), ContainsSubstring("1 bytes follow the last animation"));
    REQUIRE_THROWS_WITH(read(std::vector<std::byte>(good.begin(), good.end() - 1)), ContainsSubstring("file ends inside a value"));
}

namespace {
scene::Vec3 vec(const float (&value)[3]) { return {value[0], value[1], value[2]}; }
bool near(scene::Vec3 a, scene::Vec3 b) { return std::abs(a[0] - b[0]) < 1e-4f && std::abs(a[1] - b[1]) < 1e-4f && std::abs(a[2] - b[2]) < 1e-4f; }
}

TEST_CASE("A time falls between the two frames whose milliseconds surround it") {
    const auto is = [](std::vector<std::uint32_t> times, float seconds, std::size_t frame, std::size_t next, float blend, bool repeat = true) {
        const scene::FrameTime time = scene::frame_at(times, seconds, repeat);
        return time.frame == frame && time.next == next && std::abs(time.blend - blend) < 1e-3f;
    };
    REQUIRE(is({100, 50, 1}, 0, 0, 1, 0));
    REQUIRE(is({100, 50, 1}, 0.075f, 0, 1, 0.75f));
    REQUIRE(is({100, 50, 1}, 0.125f, 1, 2, 0.5f));
    // The last frame leads back to the first, and the animation repeats.
    REQUIRE(is({100, 50, 1}, 0.1505f, 2, 0, 0.5f));
    REQUIRE(is({100, 50, 1}, 0.226f, 0, 1, 0.75f));
    REQUIRE(is({100, 50, 1}, -0.076f, 0, 1, 0.75f));
    // A frame without time is passed over, so the pose jumps from it to the next.
    REQUIRE(is({100, 0, 50, 1}, 0.1f, 2, 3, 0));
    REQUIRE(is({1}, 5, 0, 0, 0));
    // An animation that plays once holds its last frame, and its first before it starts.
    REQUIRE(is({100, 50, 1}, 0.125f, 1, 2, 0.5f, false));
    REQUIRE(is({100, 50, 1}, 0.1505f, 2, 2, 0, false));
    REQUIRE(is({100, 50, 1}, 9, 2, 2, 0, false));
    REQUIRE(is({100, 50, 1}, -1, 0, 1, 0, false));
}

TEST_CASE("A skeletal model is posed by its bones and placed by their weights as worked out by hand") {
    std::string text(arm_text);
    // Vertex 4's normal points along the lower bone, so turning the bones turns it.
    text.replace(text.find("D, 150, 0, 0, 0, 0, 256"), 23, "D, 150, 0, 0, 256, 0, 0");
    const content::V3oModel model = content::read_v3o(bytes_of(text));
    const content::VmoFile file = content::read_vmo(arm_vmo().data);
    const content::VmoAnimation* bend = scene::find_skeletal_animation(model, &file, nullptr, "bend");
    REQUIRE(bend == file.animation("bend"));

    std::vector<scene::Vertex> vertices(model.vertices.size());
    const auto pose = [&](float seconds) { scene::skin(vertices, model, scene::pose_bones(model, *bend, seconds, true)); };

    // The first frame is the bind pose. Vertex 3 is (2, 0, 0) in the upper bone and (-0.5, 0, 0) in
    // the lower one, whose origin is 2.5 units along the upper, so both put it at the same point.
    // Vertex 4, 1.5 units along the lower bone, is 4 units along the arm.
    pose(0);
    REQUIRE(near(vec(vertices[0].position), {0, -0.5f, 1}));
    REQUIRE(near(vec(vertices[2].position), {2, 0, 1}));
    REQUIRE(near(vec(vertices[3].position), {4, 0, 1}));
    REQUIRE(near(vec(vertices[3].normal), {1, 0, 0}));

    // At 100 ms both bones have turned a quarter turn about Z, and the lower one turns with the
    // upper. Vertex 4 becomes (0, 1.5, 0) in the lower bone's turn, (2.5, 1.5, 0) after its move,
    // and (-1.5, 2.5, 1) after the upper bone's turn and move. Vertex 3 is the mean of (0, 2, 1)
    // from the upper bone and (0.5, 2.5, 1) from the lower.
    pose(0.1f);
    REQUIRE(near(vec(vertices[0].position), {0.5f, 0, 1}));
    REQUIRE(near(vec(vertices[2].position), {0.25f, 2.25f, 1}));
    REQUIRE(near(vec(vertices[3].position), {-1.5f, 2.5f, 1}));
    REQUIRE(near(vec(vertices[3].normal), {-1, 0, 0}));

    // Halfway each bone has turned an eighth of a turn. Vertex 4 is (3.5607, 1.0607, 0) in the
    // upper bone, so 2.5 and 4.6213 times the square root of a half along X and Y in the model.
    pose(0.05f);
    REQUIRE(near(vec(vertices[0].position), {0.353553f, -0.353553f, 1}));
    REQUIRE(near(vec(vertices[3].position), {1.767767f, 3.267767f, 1}));
    REQUIRE(near(vec(vertices[3].normal), {0, 1, 0}));

    SECTION("the model's own file comes first, then the shared one, then the bind pose") {
        REQUIRE(scene::find_skeletal_animation(model, nullptr, &file, "bend") == bend);
        REQUIRE(scene::find_skeletal_animation(model, &file, nullptr, "walk") == file.animation("BindPose"));
        content::VmoFile other = file;
        other.bones[1] = "forearm";
        REQUIRE(scene::find_skeletal_animation(model, &other, &file, "bend") == bend);
        REQUIRE(!scene::find_skeletal_animation(model, &other, nullptr, "bend"));
        content::VmoFile unbound = file;
        unbound.animations.erase(unbound.animations.begin());
        REQUIRE(scene::find_skeletal_animation(model, &unbound, nullptr, "walk") == &unbound.animations.front());
    }
    SECTION("an animation of other bones is rejected") {
        content::VmoAnimation fewer = *bend;
        fewer.transforms.pop_back();
        REQUIRE_THROWS_WITH(scene::pose_bones(model, fewer, 0, true), ContainsSubstring("animation 'bend' does not move the model's 2 bones"));
    }
}

TEST_CASE("An animation takes over from the pose the last one left, over a quarter of a second") {
    const content::V3oModel model = content::read_v3o(bytes_of(arm_text));
    const content::VmoFile file = content::read_vmo(arm_vmo().data);
    REQUIRE(scene::named_animation(model, nullptr, &file, "Bend") == &file.animations[1]);
    REQUIRE(!scene::named_animation(model, nullptr, &file, "walk"));
    const content::VmoAnimation &bind = file.animations[0], &bend = file.animations[1];
    std::vector<scene::Vertex> vertices(model.vertices.size());
    scene::ClipPlayer player;
    const auto tip = [&] {
        scene::skin(vertices, model, player.pose(model));
        return vec(vertices[3].position);
    };

    // The first animation starts at once. The poses are those worked out by hand above.
    player.play(model, bend, true, 0.05f);
    REQUIRE(near(tip(), {1.767767f, 3.267767f, 1}));
    player.speed = 0.5f;
    player.advance(0.1f);
    REQUIRE(near(tip(), {-1.5f, 2.5f, 1}));

    player = {};
    player.play(model, bind, true);
    REQUIRE(near(tip(), {4, 0, 1}));
    // Played once and past its end, bend holds its last frame.
    player.play(model, bend, false, 0.1f);
    REQUIRE(near(tip(), {4, 0, 1}));
    player.advance(0.125f);
    REQUIRE(near(tip(), {1.767767f, 3.267767f, 1}));
    // Another that starts halfway goes on from there.
    player.play(model, bind, true);
    REQUIRE(near(tip(), {1.767767f, 3.267767f, 1}));
    player.advance(0.25f);
    REQUIRE(near(tip(), {4, 0, 1}));
}

TEST_CASE("A mirrored bone turns between frames and stays mirrored") {
    content::V3oModel model;
    model.bones.emplace_back().name = "flag";
    const content::VmoAnimation wave{.name = "wave", .times = {100, 1}, .transforms = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0}, {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, -1, 0}}};
    REQUIRE(near(scene::pose_bones(model, wave, 0.05f, true)[0].transform_point({1, 0, 1}), {0.707107f, 0.707107f, -1}));
}

TEST_CASE("A vertex animation offsets the vertices each frame lists and blends between frames") {
    std::string text(pyramid_text);
    text.insert(text.find("BOX"),
                "M, lift0, 200\r\n"
                "M, lift1, 100\r\n"
                "A, 5, 0, 0, 400, 0, 256, 0\r\n"
                "M, lift2, 1\r\n"
                "A, 5, 0, 0, 400, 0, 256, 0\r\n"
                "A, 1, 50, 0, 0, 0, 0, 0\r\n"
                "M, tilt0, 50\r\n"
                "A, 2, 0, 0, 900, 0, 0, 256\r\n");
    const content::V3oModel model = content::read_v3o(bytes_of(text));
    scene::Mesh mesh = scene::build_mesh(model);
    const auto play = [&](float seconds, bool repeat = true) { REQUIRE(scene::play_vertex_animation(mesh.vertices, model, "lift", seconds, repeat)); };

    // lift0 lists no vertex, so every vertex is at its base.
    play(0);
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 7.31f}));
    // Halfway to lift1, the apex has risen half of 4 units and its normal turned halfway to +Y.
    play(0.1f);
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 9.31f}));
    REQUIRE(near(vec(mesh.vertices[4].normal), {0, 0.707107f, 0.707107f}));
    // Halfway to lift2, vertex 1 has moved half of its 0.5 units. Its frame normal is zero, so it
    // keeps its base normal.
    play(0.25f);
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 11.31f}));
    REQUIRE(near(vec(mesh.vertices[4].normal), {0, 1, 0}));
    REQUIRE(near(vec(mesh.vertices[0].position), {-2.25f, -2.5f, 0}));
    REQUIRE(near(vec(mesh.vertices[0].normal), {0, 0, -1}));
    // The last frame leads back to the first over its millisecond. Another animation's frames take no part.
    play(0.3005f);
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 9.31f}));
    REQUIRE(near(vec(mesh.vertices[1].position), {2.5f, -2.5f, 0}));
    // Played once, it holds lift2.
    play(0.3005f, false);
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 11.31f}));
    REQUIRE(near(vec(mesh.vertices[0].position), {-2, -2.5f, 0}));

    REQUIRE(!scene::play_vertex_animation(mesh.vertices, model, "lif", 0.1f, true));
    REQUIRE(!scene::play_vertex_animation(mesh.vertices, model, "open", 0.1f, true));
    REQUIRE(near(vec(mesh.vertices[4].position), {0, 0, 11.31f}));
}

TEST_CASE("A moving model's bounds hold every pose it takes") {
    // Rounding can put a pose a hair outside; culling's margin of a unit covers it.
    const auto inside = [](const scene::Box& box, const float (&point)[3]) {
        for (int axis = 0; axis < 3; ++axis) {
            if (point[axis] < box.low[axis] - 1e-3f || point[axis] > box.high[axis] + 1e-3f) return false;
        }
        return true;
    };
    const content::V3oModel arm = content::read_v3o(bytes_of(arm_text));
    content::VmoFile file = content::read_vmo(arm_vmo().data);
    // The upper bone's keys also double lengths. A pose at a key keeps the scale and one between
    // keys loses it; the bounds hold both.
    content::VmoAnimation& bend = *std::ranges::find(file.animations, "bend", &content::VmoAnimation::name);
    for (std::size_t key = 0; key < bend.transforms.size(); key += arm.bones.size()) {
        for (const int i : {0, 1, 2, 4, 5, 6, 8, 9, 10}) bend.transforms[key][i] *= 2;
    }
    for (const content::VmoAnimation& animation : file.animations) {
        INFO(animation.name);
        const scene::Box bounds = scene::skeletal_bounds(arm, scene::skin_weights(arm), animation);
        REQUIRE(bounds.high[0] < 20);
        std::vector<scene::Vertex> vertices(arm.vertices.size());
        for (int step = -50; step <= 400; ++step) {
            scene::skin(vertices, arm, scene::pose_bones(arm, animation, static_cast<float>(step) / 1000, step % 2 == 0));
            for (const scene::Vertex& vertex : vertices) REQUIRE(inside(bounds, vertex.position));
        }
    }

    std::string text(pyramid_text);
    text.insert(text.find("BOX"),
                "M, lift0, 200\r\n"
                "M, lift1, 100\r\n"
                "A, 5, 0, 0, 400, 0, 256, 0\r\n"
                "M, lift2, 1\r\n"
                "A, 5, 0, 0, 400, 0, 256, 0\r\n"
                "A, 1, 50, 0, 0, 0, 0, 0\r\n"
                "M, tilt0, 50\r\n"
                "A, 2, 0, -900, -900, 0, 0, 256\r\n"
                "M, tilt1, 50\r\n");
    const content::V3oModel pyramid = content::read_v3o(bytes_of(text));
    const scene::Box bounds = scene::vertex_animation_bounds(pyramid);
    REQUIRE(bounds.high[2] == Catch::Approx(11.31f));
    REQUIRE(bounds.low[2] == Catch::Approx(-9));
    scene::Mesh mesh = scene::build_mesh(pyramid);
    for (const std::string_view name : {"lift", "tilt"}) {
        for (int step = 0; step <= 400; ++step) {
            REQUIRE(scene::play_vertex_animation(mesh.vertices, pyramid, name, static_cast<float>(step) / 1000, step % 2 == 0));
            for (const scene::Vertex& vertex : mesh.vertices) REQUIRE(inside(bounds, vertex.position));
        }
    }
}

TEST_CASE("A logical name lists every candidate in search order and selects the first that exists") {
    const TemporaryRoot root;
    const std::filesystem::path mod = root.path / "mod", base = root.path / "base";
    const std::array roots{mod, base};
    root.write("mod/Maps/shared.eft", bytes_of("mod copy"));
    root.write("base/Maps/shared.eft", bytes_of("base copy"));
    root.write("base/Maps/base_only.eft", bytes_of("base only"));
    const auto text_of = [](const std::filesystem::path& file) {
        const std::vector<std::byte> data = content::read_file(file);
        return std::string(reinterpret_cast<const char*>(data.data()), data.size());
    };

    SECTION("a file in both roots comes from the first, and both are listed") {
        const content::Lookup lookup = content::trace_logical(roots, "mod:Maps/shared.eft");
        REQUIRE(lookup.candidates.size() == 2);
        REQUIRE(lookup.candidates[0].file == mod / "Maps/shared.eft");
        REQUIRE(lookup.candidates[0].exists);
        REQUIRE(lookup.candidates[1].file == base / "Maps/shared.eft");
        REQUIRE(lookup.candidates[1].exists);
        REQUIRE(lookup.selected == mod / "Maps/shared.eft");
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/shared.eft")) == "mod copy");
    }
    SECTION("a file only in the base is found after the first root misses") {
        const content::Lookup lookup = content::trace_logical(roots, "mod:Maps/base_only.eft");
        REQUIRE(lookup.candidates.size() == 2);
        REQUIRE(lookup.candidates[0].file == mod / "Maps/base_only.eft");
        REQUIRE(!lookup.candidates[0].exists);
        REQUIRE(lookup.candidates[1].file == base / "Maps/base_only.eft");
        REQUIRE(lookup.candidates[1].exists);
        REQUIRE(text_of(lookup.selected) == "base only");
    }
    SECTION("backslashes, a leading slash and doubled slashes name the same candidates") {
        for (const char* logical : {"mod:Maps\\base_only.eft", "mod:/Maps/base_only.eft", "mod:Maps//base_only.eft", "mod:\\Maps\\\\base_only.eft"}) {
            const content::Lookup lookup = content::trace_logical(roots, logical);
            REQUIRE(lookup.candidates.size() == 2);
            REQUIRE(lookup.candidates[0].file == mod / "Maps/base_only.eft");
            REQUIRE(lookup.candidates[1].file == base / "Maps/base_only.eft");
            REQUIRE(text_of(lookup.selected) == "base only");
        }
    }
    SECTION("a base: name is looked for only in the last root") {
        for (const char* logical : {"base:Maps/shared.eft", "base:/Maps/shared.eft"}) {
            const content::Lookup lookup = content::trace_logical(roots, logical);
            REQUIRE(lookup.candidates.size() == 1);
            REQUIRE(lookup.candidates[0].file == base / "Maps/shared.eft");
            REQUIRE(lookup.candidates[0].exists);
            REQUIRE(text_of(lookup.selected) == "base copy");
        }
        root.write("mod/Maps/mod_only.eft", bytes_of("mod only"));
        REQUIRE_THROWS_WITH(content::find_logical(roots, "base:Maps/mod_only.eft"),
                            ContainsSubstring("'base:Maps/mod_only.eft' not found (tried Maps/mod_only.eft in root 1)"));
    }
    SECTION("a directory with the file's name does not hide the next root's file") {
        std::filesystem::create_directories(mod / "Maps/base_only.eft");
        const content::Lookup lookup = content::trace_logical(roots, "mod:Maps/base_only.eft");
        REQUIRE(!lookup.candidates[0].exists);
        REQUIRE(text_of(lookup.selected) == "base only");
    }
    SECTION("a file in no root names every root it tried by its place, never by its path") {
        const content::Lookup lookup = content::trace_logical(roots, "mod:Maps/none.eft");
        REQUIRE(lookup.candidates.size() == 2);
        REQUIRE(!lookup.candidates[0].exists);
        REQUIRE(!lookup.candidates[1].exists);
        REQUIRE((lookup.candidates[0].index == 0 && lookup.candidates[1].index == 1));
        REQUIRE(lookup.selected.empty());
        // The message reaches simulation traces, whose digests must not depend on the machine.
        REQUIRE(error_from([&] { content::find_logical(roots, "mod:Maps\\none.eft"); }) == "'mod:Maps\\none.eft' not found (tried Maps/none.eft in root 0 and root 1)");
        const std::array three{mod, base, root.path / "third"};
        REQUIRE_THAT(error_from([&] { content::find_logical(three, "mod:/Maps//none.eft"); }), ContainsSubstring("(tried Maps/none.eft in root 0, root 1 and root 2)"));
        REQUIRE(error_from([&] { content::find_logical(content::Roots{}, "mod:Maps/none.eft"); }) == "'mod:Maps/none.eft' not found (no content roots)");
    }
    SECTION("names without a supported prefix or that leave a root are rejected") {
        for (const char* logical : {"Maps/shared.eft", "shared.eft", "lang:strings.xml", "C:/Windows/win.ini"}) {
            REQUIRE_THROWS_WITH(content::trace_logical(roots, logical), ContainsSubstring("has no supported prefix"));
        }
        for (const char* logical : {"mod:Maps/../../outside.eft", "mod:..\\outside.eft", "mod:./Maps/shared.eft", "mod:C:/Windows/win.ini",
                                    "base:../outside.eft"}) {
            REQUIRE_THROWS_WITH(content::trace_logical(roots, logical), ContainsSubstring("leaves the content root"));
        }
    }
    SECTION("an absolute path after the prefix is looked for below each root") {
        // The parts of a path from this machine name a file inside the root, never the file itself.
        // Windows puts a drive before the path, which is rejected above for its colon.
        const std::string absolute = "/" + (base / "Maps/base_only.eft").relative_path().generic_string();
        const content::Lookup lookup = content::trace_logical(roots, "mod:" + absolute);
        REQUIRE(lookup.selected.empty());
        for (const content::Candidate& candidate : lookup.candidates) {
            REQUIRE(std::mismatch(candidate.root.begin(), candidate.root.end(), candidate.file.begin(), candidate.file.end()).first == candidate.root.end());
            REQUIRE(candidate.file != base / "Maps/base_only.eft");
        }
    }
    SECTION("prefixes are matched as the content writes them, in lower case") {
        for (const char* logical : {"MOD:Maps/shared.eft", "Mod:Maps/shared.eft", "BASE:Maps/shared.eft", " mod:Maps/shared.eft"}) {
            REQUIRE_THROWS_WITH(content::trace_logical(roots, logical), ContainsSubstring("has no supported prefix"));
        }
    }
    SECTION("a name that is not UTF-8 is rejected on every system") {
        // Windows would throw its own exception turning it into UTF-16; macOS would look for the bytes.
        for (const char* logical : {"mod:Maps/L\xF6sch.eft", "mod:Maps/\xC0\xAE\xC0\xAE/shared.eft", "mod:Maps/\xED\xA0\x80.eft", "mod:Maps/\xF4\x90\x80\x80.eft"}) {
            REQUIRE_THROWS_WITH(content::trace_logical(roots, logical), ContainsSubstring("' is not UTF-8"));
        }
        REQUIRE(content::trace_logical(roots, "mod:Maps/L\xC3\xB6sch.eft").selected.empty());
    }
    SECTION("a name the file system refuses is missing or a content error, never another exception") {
        // macOS refuses a part longer than 255 bytes.
        const std::string long_name = "mod:Maps/" + std::string(300, 'a') + ".eft";
        std::optional<content::Lookup> lookup;
        const std::string message = error_from([&] { lookup = content::trace_logical(roots, long_name); });
        if (lookup) {
            REQUIRE(lookup->selected.empty());
        } else {
            REQUIRE_THAT(message, ContainsSubstring("'" + long_name + "' cannot be looked up"));
        }
    }
}

TEST_CASE("Names that differ only in case are left to the file system, which decides how they meet") {
    const TemporaryRoot root;
    const std::filesystem::path mod = root.path / "mod", base = root.path / "base";
    const std::array roots{mod, base};
    const auto text_of = [](const std::filesystem::path& file) {
        const std::vector<std::byte> data = content::read_file(file);
        return std::string(reinterpret_cast<const char*>(data.data()), data.size());
    };
    root.write("mod/Maps/Mixed.eft", bytes_of("first"));
    root.write("mod/Maps/MIXED.eft", bytes_of("second"));
    root.write("mod/Maps/Shared.eft", bytes_of("mod"));
    root.write("base/Maps/shared.eft", bytes_of("base"));
    const auto entries = static_cast<std::size_t>(std::ranges::distance(std::filesystem::directory_iterator(mod / "Maps"), std::filesystem::directory_iterator()));
    // The resolver does no case folding of its own: a candidate keeps the case the name gave.
    REQUIRE(content::trace_logical(roots, "mod:maps/MIXED.EFT").candidates.at(0).file == mod / "maps/MIXED.EFT");
    if (std::filesystem::exists(mod / "maps/mixed.eft")) {
        // The default volumes of Windows and macOS: the second write replaced the first file's
        // bytes, every spelling selects that one file, and the first root's file wins whatever
        // its case.
        REQUIRE(entries == 2);
        for (const char* logical : {"mod:Maps/Mixed.eft", "mod:Maps/MIXED.eft", "mod:maps/mixed.eft", "base:Maps/MIXED.eft"}) {
            if (std::string_view(logical).starts_with("base:")) {
                REQUIRE(content::trace_logical(roots, logical).selected.empty());
                continue;
            }
            REQUIRE(text_of(content::find_logical(roots, logical)) == "second");
        }
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/shared.eft")) == "mod");
        REQUIRE(text_of(content::find_logical(roots, "mod:MAPS/SHARED.EFT")) == "mod");
    } else {
        // A case-sensitive volume: each spelling selects its own file, another finds none, and a
        // mod's file that differs from Data's in case no longer hides it.
        REQUIRE(entries == 3);
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/Mixed.eft")) == "first");
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/MIXED.eft")) == "second");
        REQUIRE(content::trace_logical(roots, "mod:maps/mixed.eft").selected.empty());
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/shared.eft")) == "base");
        REQUIRE(text_of(content::find_logical(roots, "mod:Maps/Shared.eft")) == "mod");
        REQUIRE(content::trace_logical(roots, "mod:MAPS/SHARED.EFT").selected.empty());
    }
}

TEST_CASE("A name in other case than its file finds it, spelled as on disk, in the first root that holds it") {
    const TemporaryRoot root;
    const std::filesystem::path mod = root.path / "mod", base = root.path / "base";
    const std::array roots{mod, base};
    root.write("mod/Audio/voices/man/command_05.wav", bytes_of("mod"));
    root.write("mod/Maps/Shared.eft", bytes_of("mod"));
    root.write("base/Maps/shared.eft", bytes_of("base"));
    root.write("base/Audio/voices/Mission/ID_01.wav", bytes_of("base"));
    REQUIRE(content::find_any_case(roots, "mod:Audio/Voices/man/COMMAND_05.wav") == "mod:Audio/voices/man/command_05.wav");
    REQUIRE(content::find_any_case(roots, "mod:Audio/voices/man/command_05.wav") == "mod:Audio/voices/man/command_05.wav");
    REQUIRE(content::find_any_case(roots, "mod:audio/VOICES/mission/id_01.wav") == "mod:Audio/voices/Mission/ID_01.wav");
    REQUIRE(content::find_any_case(roots, "mod:maps/SHARED.eft") == "mod:Maps/Shared.eft");
    REQUIRE(content::find_any_case(roots, "base:maps/SHARED.eft") == "base:Maps/shared.eft");
    REQUIRE_FALSE(content::find_any_case(roots, "base:Audio/voices/man/command_05.wav"));
    REQUIRE_FALSE(content::find_any_case(roots, "mod:Audio/voices/man/command_06.wav"));
    REQUIRE_FALSE(content::find_any_case(roots, "mod:Audio/voices/man"));
    REQUIRE_FALSE(content::find_any_case(content::Roots{}, "mod:Maps/shared.eft"));
    REQUIRE_THROWS_WITH(content::find_any_case(roots, "mod:../Maps/shared.eft"), ContainsSubstring("leaves the content root"));
    REQUIRE_THROWS_WITH(content::find_any_case(roots, "Maps/shared.eft"), ContainsSubstring("has no supported prefix"));
}

TEST_CASE("A prototype resolves to its model and texture through logical paths") {
    const TemporaryRoot root;
    root.write("Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("Models/Props/crate.v3o", packed(pyramid_text).data);
    root.write("Models/Props/crate_skin.dds", dds_header(8, 4, "DXT5").data);
    const std::array roots{root.path};

    const content::PrototypeAssets assets = content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p");
    REQUIRE(assets.model_reference == "mod:Models/Props/crate.v3o");
    REQUIRE(assets.model_file == root.path / "Models/Props/crate.v3o");
    REQUIRE(assets.model.triangles.size() == 6);
    REQUIRE(assets.textures.size() == 1);
    REQUIRE(assets.textures[0].file == root.path / "Models/Props/crate_skin.dds");
    REQUIRE(assets.textures[0].dds->width == 8);
    REQUIRE(assets.textures[0].dds->height == 4);
    REQUIRE(assets.textures[0].dds->four_cc == "DXT5");

    SECTION("a texture missing beside the model is taken from basedata") {
        std::filesystem::remove(root.path / "Models/Props/crate_skin.dds");
        root.write("basedata/crate_skin.dds", dds_header(16, 16, "DXT1").data);
        const content::PrototypeAssets moved = content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p");
        REQUIRE(moved.textures[0].file == root.path / "basedata/crate_skin.dds");
        REQUIRE(moved.textures[0].dds->width == 16);
    }
    SECTION("a texture in the packed container is read through it") {
        root.write("Models/Props/crate_skin.dds", packed(as_text(dds_header(16, 32, "DXT3").data)).data);
        const content::PrototypeAssets unpacked = content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p");
        REQUIRE(unpacked.textures[0].dds->width == 16);
        REQUIRE(unpacked.textures[0].dds->height == 32);
        REQUIRE(unpacked.textures[0].dds->four_cc == "DXT3");
    }
    SECTION("a texture name with bytes above 127 is not looked for") {
        std::string text(pyramid_text);
        text.replace(text.find("crate_skin.dds"), 14, "crate_sk\xE4n.dds");
        root.write("Models/Props/crate.v3o", bytes_of(text));
        REQUIRE(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p").textures[0].file.empty());
    }
    SECTION("a texture found nowhere leaves the surface without a file") {
        std::filesystem::remove(root.path / "Models/Props/crate_skin.dds");
        const content::PrototypeAssets bare = content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p");
        REQUIRE(bare.model.triangles.size() == 6);
        REQUIRE(bare.textures.size() == 1);
        REQUIRE(bare.textures[0].file.empty());
        REQUIRE(!bare.textures[0].dds);
    }
    SECTION("a damaged model names the prototype and the model") {
        root.write("Models/Props/crate.v3o", bytes_of("D, 1, 2\r\n"));
        REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Prototypes/Props/crate.e4p: mod:Models/Props/crate.v3o in root 0: V3O line 1"));
    }
    SECTION("a missing model names the prototype and the model") {
        std::filesystem::remove(root.path / "Models/Props/crate.v3o");
        REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Prototypes/Props/crate.e4p: 'mod:Models/Props/crate.v3o' not found (tried "));
    }
    SECTION("a texture that is found but cannot be read names the model, surface and texture") {
        root.write("Models/Props/crate_skin.dds", {});
        REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Prototypes/Props/crate.e4p: mod:Models/Props/crate.v3o surface 'crate_skin' texture 'crate_skin.dds' in root 0: not a DDS header"));
    }
    SECTION("references cannot leave the root") {
        root.write("Prototypes/Props/crate.e4p", crate_prototype(u"mod:Models/../../outside.v3o").data);
        REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"), ContainsSubstring("leaves the content root"));
        REQUIRE_THROWS_AS(content::resolve_logical(root.path, "C:/Windows/win.ini"), Error);
        REQUIRE_THROWS_AS(content::resolve_logical(root.path, "mod:C:/Windows/win.ini"), Error);
    }
    SECTION("the base game's leading slash form resolves") {
        REQUIRE(content::resolve_logical(root.path, "mod:/Emitter/a.xml") == root.path / "Emitter/a.xml");
    }
}

TEST_CASE("A model texture is looked for in the order the original game opened candidates") {
    const TemporaryRoot root;
    const std::filesystem::path mod = root.path / "mod", base = root.path / "base";
    const std::array roots{mod, base};
    root.write("mod/Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("mod/Models/Props/crate.v3o", packed(pyramid_text).data);
    const auto found = [&] { return content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p").textures.at(0).file; };

    // Each copy is removed in turn, so every candidate is shown to come before the next.
    const std::array order{"mod/Models/Props/crate_skin.dds", "base/Models/Props/crate_skin.dds", "mod/crate_skin.dds",
                           "base/crate_skin.dds", "base/basedata/crate_skin.dds"};
    for (const char* copy : order) root.write(copy, dds_header(8, 8, "DXT1").data);
    root.write("mod/basedata/crate_skin.dds", dds_header(8, 8, "DXT1").data);
    for (const char* copy : order) {
        REQUIRE(found() == root.path / copy);
        std::filesystem::remove(root.path / copy);
    }
    // A mod's basedata is not searched.
    REQUIRE(found().empty());
}

TEST_CASE("A file reached through a link must stay inside its content root") {
    const TemporaryRoot root;
    const std::filesystem::path mod = root.path / "mod", outside = root.path / "outside";
    root.write("outside/Maps/secret.eft", bytes_of("outside"));
    root.write("outside/Models/Props/crate_skin.dds", dds_header(8, 8, "DXT1").data);
    root.write("mod/Maps/inside.eft", bytes_of("inside"));
    root.write("mod/Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("mod/Models/Props/crate.v3o", packed(pyramid_text).data);
    std::filesystem::create_directories(mod / "Links");

    // Windows lets only administrators and developer mode create symbolic links.
    std::error_code error;
    std::filesystem::create_symlink(outside / "Maps/secret.eft", mod / "Maps/secret.eft", error);
    if (!error) std::filesystem::create_directory_symlink(outside / "Maps", mod / "Links/Maps", error);
    if (!error) std::filesystem::create_symlink(mod / "Maps/inside.eft", mod / "Links/inside.eft", error);
    if (!error) std::filesystem::create_symlink(outside / "Models/Props/crate_skin.dds", mod / "Models/Props/crate_skin.dds", error);
    if (!error) std::filesystem::create_directory_symlink(mod, root.path / "mod_link", error);
    if (!error) std::filesystem::create_directory_symlink(mod / "Maps", mod / "Links/Inner", error);
    if (!error) std::filesystem::create_symlink(mod / "Links/loop_b.eft", mod / "Links/loop_a.eft", error);
    if (!error) std::filesystem::create_symlink(mod / "Links/loop_a.eft", mod / "Links/loop_b.eft", error);
    if (error) SKIP("cannot create symbolic links here: " << error.message());
    const std::array roots{mod};

    SECTION("a file or directory link that leaves the root is rejected and named, without the path it leads to") {
        REQUIRE(error_from([&] { content::find_logical(roots, "mod:Maps/secret.eft"); }) == "'mod:Maps/secret.eft' links outside root 0");
        REQUIRE(error_from([&] { content::find_logical(roots, "mod:Links/Maps/secret.eft"); }) == "'mod:Links/Maps/secret.eft' links outside root 0");
        // A later root holding the file does not excuse the link: the lookup stops at it.
        root.write("base/Maps/secret.eft", bytes_of("base"));
        const std::array two{mod, root.path / "base"};
        REQUIRE_THROWS_WITH(content::find_logical(two, "mod:Maps/secret.eft"), ContainsSubstring("links outside root 0"));
    }
    SECTION("a file or directory link that stays inside the root is followed") {
        REQUIRE(content::find_logical(roots, "mod:Links/inside.eft") == mod / "Links/inside.eft");
        REQUIRE(content::find_logical(roots, "mod:Links/Inner/inside.eft") == mod / "Links/Inner/inside.eft");
        // A link to a directory is not a file.
        REQUIRE(content::trace_logical(roots, "mod:Links/Inner").selected.empty());
    }
    SECTION("links that loop are a content error naming the file, not a missing file") {
        REQUIRE_THROWS_WITH(content::trace_logical(roots, "mod:Links/loop_a.eft"), ContainsSubstring("'mod:Links/loop_a.eft' cannot be looked up"));
        // Windows does not look below a link to a file, so there the name is only missing.
        const std::string below = "mod:Links/loop_b.eft/inner.eft";
        std::optional<content::Lookup> lookup;
        const std::string message = error_from([&] { lookup = content::trace_logical(roots, below); });
        if (lookup) {
            REQUIRE(lookup->selected.empty());
        } else {
            REQUIRE_THAT(message, ContainsSubstring("'" + below + "' cannot be looked up"));
        }
    }
    SECTION("a root reached through a link holds its own files and no others") {
        const std::array linked{root.path / "mod_link"};
        REQUIRE(content::find_logical(linked, "mod:Maps/inside.eft") == root.path / "mod_link/Maps/inside.eft");
        REQUIRE_THROWS_WITH(content::find_logical(linked, "mod:Maps/secret.eft"), ContainsSubstring("links outside root 0"));
    }
    SECTION("a texture link that leaves the root names the model and the texture") {
        REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"),
                            ContainsSubstring("mod:Prototypes/Props/crate.e4p: mod:Models/Props/crate.v3o surface 'crate_skin' texture 'crate_skin.dds': 'crate_skin.dds' links outside root 0"));
    }
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("The installed ambulance prototype reproduces the recorded model and texture facts") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");

    const std::array<std::filesystem::path, 1> roots{data_directory};
    const content::PrototypeAssets assets = content::load_prototype(roots, "mod:Prototypes/Vehicles/Ambulance/itw.e4p");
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

namespace {
// Appends one placed object. Fields with no known meaning carry values the base game writes,
// and every list holds at least one entry so that skipping them is exercised.
void map_object(Bytes& file, std::uint32_t type, std::uint32_t id, std::u16string_view prototype, std::array<float, 3> position,
                const std::vector<std::uint32_t>& children = {}, const std::vector<std::string_view>& commands = {},
                std::uint32_t behaviour = 1) {
    const auto wide = [&](std::u16string_view text) { file.text(text).u16(0); };
    const auto narrow = [&](std::string_view text) { file.u32(static_cast<std::uint32_t>(text.size())).raw(text).data.push_back(std::byte{0}); };
    const auto real = [&](float value) { file.u32(std::bit_cast<std::uint32_t>(value)); };
    const auto zeros = [&](std::size_t count) { file.data.insert(file.data.end(), count, std::byte{0}); };

    file.u32(type).u32(0x103).u32(type).u32(id);
    wide(u"Unnamed");
    for (const float value : {position[0] - 1, position[1] - 1, position[2], position[0] + 1, position[1] + 1, position[2] + 2}) real(value);
    file.u32(0x118).u32(0);
    wide(u"Props");
    wide(prototype);
    file.u32(0);
    for (const float value : position) real(value);
    for (const float value : {0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}) real(value);
    file.u32(1);
    real(0);
    file.u32(static_cast<std::uint32_t>(children.size()));
    for (const std::uint32_t child : children) file.u32(child);
    file.u32(0);
    narrow("none");
    file.u32(static_cast<std::uint32_t>(commands.size()));
    for (const std::string_view command : commands) narrow(command);
    file.u32(0xFFFFFFFF).u32(1).u32(7).u32(1).u32(2).u32(8).u32(9);
    zeros(1);
    file.u32(0x80).u32(0xFFFFFFFF).data.push_back(std::byte{1});
    // Entries for two fire children: the first burns when the map loads, the second does not.
    file.u32(2).u32(3941).u16(0x101).u32(3942).u16(0);
    zeros(1);
    file.data.push_back(std::byte{1});
    wide(u"Injured");

    if (type == 8) {
        file.u32(0x108);
        real(4035);
        real(5000);
        zeros(1);
        file.data.push_back(std::byte{1});
        wide(u"Car Circle 01");
        wide(u"");
        wide(u"racer1");
        file.u32(0);
        real(1.5f);
    } else if (type == 16) {
        file.u32(0x10C);
        zeros(39);
        file.u32(2);
        zeros(16 + 13);
        wide(u"Person West");
        wide(u"");
        file.u32(0x101).u32(behaviour);
        if (behaviour == 3) {
            zeros(48);
        } else if (behaviour == 4) {
            zeros(16);
        } else {
            zeros(6);
            file.u32(10).raw("InsideHall");
            zeros(10);
        }
    } else {
        file.u32(0x101);
    }
}

// Appends the start shared by the records after the placed objects.
void record_start(Bytes& file, std::uint32_t type, std::uint32_t id, std::u16string_view name, std::uint32_t version) {
    file.u32(0x103).u32(type).u32(id).wide(name);
    for (const float bound : {-1.0f, -2.0f, -3.0f, 1.0f, 2.0f, 3.0f}) file.f32(bound);
    file.u32(version);
}

// The flag byte is followed by three bytes the base game fills with 0xA0 or 0xFF.
void outline(Bytes& file, const std::vector<std::array<float, 3>>& points, bool closed) {
    file.u32(0x102).u32(static_cast<std::uint32_t>(points.size()));
    for (const std::array<float, 3>& point : points) {
        for (const float value : point) file.f32(value);
    }
    file.u8(closed ? 1 : 0).u8(0xA0).u8(0xA0).u8(0xA0);
    for (int i = 0; i < 6; ++i) file.f32(0);
}

const std::vector<std::array<float, 3>> pond = {{-100, 50, -782}, {300, 50, -782}, {-100, 250, -780}};

// Appends every section after the placed objects that the reader parses. Fields with no known
// meaning carry values the base game writes.
void map_sections(Bytes& file) {
    file.u32(1);
    record_start(file, 32, 701, u"Pond", 0x105);
    outline(file, pond, true);
    file.f32(150).f32(100).u32(0).narrow("River2").u8(1).u32(175).u8(0);

    file.u32(1);
    record_start(file, 64, 702, u"No Cars", 0x104);
    file.f32(150).narrow("Road");
    outline(file, {{0, 0, -782}, {40, 0, -782}, {40, 30, -782}, {0, 30, -782}}, true);
    file.u8(0).u8(0).u8(1).narrow("cardust01");

    // A mode, then a lane offset per segment: an open path has one fewer than its points, a closed
    // one also joins its last point to the first.
    file.u32(3);
    record_start(file, 256, 703, u"Person West", 0x105);
    outline(file, {{10, 10, -782}, {20, 10, -782}, {20, 20, -782}}, false);
    file.u32(1).f32(1.6f).f32(1.8f).f32(2).u8(1);
    record_start(file, 256, 704, u"Car Circle 01", 0x105);
    outline(file, {{0, 0, -782}, {500, 0, -782}, {500, 400, -782}}, true);
    file.u32(2).f32(120).f32(125).f32(130).f32(7).u8(1);
    record_start(file, 256, 705, u"Unnamed", 0x105);
    outline(file, {}, false);
    file.u32(3).f32(5).u8(0);

    // A fire object holds two lists of effects.
    file.u32(1);
    record_start(file, 128, 706, u"Oil Fire", 0x104);
    file.f32(40).f32(-60).f32(-700).f32(120).f32(345).narrow("Barrel Oil").u32(0);
    file.u32(1).narrow("burningobject03a");
    for (int i = 0; i < 6; ++i) file.f32(i == 2 ? -54.0f : 0.0f);
    file.u32(2);
    for (const std::string_view emitter : {"burningobject03b", "explosionbig01"}) {
        file.narrow(emitter);
        for (int i = 0; i < 6; ++i) file.f32(0);
    }

    file.u32(0).u32(0);

    file.u32(1);
    record_start(file, 2048, 707, u"target_yard", 0x102);
    file.f32(100).u32(12).wide(u"mobperson");
    outline(file, {{0, 0, -782}, {80, 0, -782}, {80, 60, -782}, {0, 60, -782}}, true);

    // Streets have a lane offset for each pair of consecutive points, closed or not, then the water flag.
    file.u32(2);
    record_start(file, 4096, 708, u"Unnamed", 0x101);
    outline(file, {{0, 0, -782}, {100, 0, -782}, {100, 100, -782}}, false);
    file.f32(200).f32(200).u32(0);
    record_start(file, 4096, 709, u"Hospital Grounds", 0x101);
    outline(file, {{0, 0, -782}, {100, 0, -782}, {100, 100, -782}}, true);
    file.f32(90).f32(95).u32(1);

    file.u32(1);
    record_start(file, 16384, 710, u"Car NW 01", 0x103);
    file.u32(1).f32(60).f32(10).u8(1).u8(1).wide(u"Car Circle 01").wide(u"").f32(0).f32(0).f32(-782).f32(100);
    file.u32(2).wide(u"mod:Prototypes/Props/lamp.e4p").f32(0.5f).wide(u"mod:Prototypes/Props/crate.e4p").f32(1);
    file.f32(6).u32(0);

    // Time of day, an entry for ground vehicles and an exit for air vehicles, then settings and
    // the light texture.
    file.u32(16).u32(38).u32(7).u32(2);
    for (const std::uint32_t exit : {0u, 1u}) {
        file.u32(0x102).u32(exit).u32(exit ? 2 : 0).f32(-6250).f32(exit ? -100.0f : -400.0f).f32(-782).f32(exit ? -1.0f : 1.0f).f32(0).f32(0);
        file.f32(exit ? 0.0f : 2500.0f).u32(500);
    }
    file.f32(0.2f).f32(0.3f).f32(0).f32(0).f32(0).u8(0x96).u8(0xA5).u8(0x8C).narrow("Textures/Timegradients/timegradient_cloudy.tga");

    file.u32(1);
    record_start(file, 32768, 711, u"gras01", 0x102);
    outline(file, {{-200, -200, -781}, {200, -200, -781}, {200, 200, -781}, {-200, 200, -781}}, true);
    file.f32(150).f32(1).u32(0).u32(1).f32(2.4f).narrow("detail_512_grass11.dds").f32(1).u8(0).u32(2);
    for (int vertex = 0; vertex < 6; ++vertex) {
        file.f32(static_cast<float>(vertex)).f32(0).f32(-781).u32(0xFFFFFFFF).f32(0).f32(1).f32(0).f32(0).f32(1);
    }

    file.u32(1);
    record_start(file, 65536, 712, u"Market 02", 0x104);
    // A direction, the position, a size, a byte, the type, the probability, two numbers and the
    // catchment radius. Type 6 is a landing stage.
    file.f32(0).f32(1).f32(0).f32(-4564.5f).f32(-1887.25f).f32(-782).f32(80).u8(1).u32(6).f32(0.7f).f32(10).f32(7).f32(345);

    file.u32(1);
    record_start(file, 131072, 713, u"rain", 0x101);
    outline(file, {{-9000, 9000, -782}, {9000, 9000, -782}, {9000, -9000, -782}, {-9000, -9000, -782}}, true);
    file.wide(u"Rain02.wav");

    // The start view, then two camera locations.
    for (const float value : {-95.0f, 351.0f, 646.0f, 125.0f, 47.0f, 0.0f}) file.f32(value);
    file.u32(2);
    file.narrow("cs0").f32(-1887).f32(1013).f32(1046).f32(44).f32(47.5f).f32(0);
    file.narrow("cs1").f32(-2264).f32(1480).f32(1244).f32(-8.5f).f32(54).f32(0);

    file.u32(2);
    file.narrow("2").u32(2).wide(u"M01_CIVIL05").wide(u"M01_CIVIL06");
    file.narrow("default").u32(1).wide(u"M01_CIVIL01");
    file.narrow("default");

    // A bridge point starts with its version.
    file.u32(1).u32(0x102).u32(0x103).u32(262144).u32(714).wide(u"Unnamed");
    for (int i = 0; i < 6; ++i) file.f32(0);
    file.f32(334).f32(82).f32(100).f32(5140).f32(4297).f32(-464);
    for (const float value : {1, 0, 0, 0, 1, 0, 0, 0, 1}) file.f32(value);
    file.f32(5000).f32(3950).f32(-564).f32(5280).f32(4640).f32(-364).f32(358).f32(444).u8(1).u8(2);

    file.u32(1);
    record_start(file, 524288, 715, u"Taxi 5_2", 0x102);
    for (const float value : {-4018, 1867, -777, -4184, 2055, -777, 0, -1, 0, 1, 0, 0, 0, 0, 1}) file.f32(value);
    outline(file, {{-3900, 1700, -778}, {-3880, 1800, -778}, {-4100, 1850, -778}, {-4120, 1750, -778}}, true);
    file.wide(u"none").u32(1).u8(1);

    // Two points and three point lists, the second empty.
    file.f32(366).f32(128).f32(261).f32(81).u32(3);
    file.u32(2).f32(359).f32(142).f32(338).f32(143).u32(0).u32(1).f32(343).f32(102);
    file.u32(0).u8(0);

    file.u32(1);
    record_start(file, 1048576, 716, u"Unnamed", 0x102);
    file.wide(u"mod:/Textures/Decals/greenzones/gre_a_07.dds").f32(0).f32(128).f32(128).f32(-1753).f32(959).f32(-782);
    file.u32(4).u32(6).u32(2);
    for (int vertex = 0; vertex < 4; ++vertex) {
        file.f32(vertex % 2 ? 64.0f : -64.0f).f32(vertex / 2 ? 64.0f : -64.0f).f32(8).f32(vertex % 2).f32(vertex / 2).f32(0).f32(0).f32(1);
    }
    for (const std::uint16_t index : {0, 1, 3, 0, 3, 2}) file.u16(index);
    for (const float bound : {-64, -64, 8, 64, 64, 8}) file.f32(bound);

    // The scoring table, row by row min, max and factor, then the medal and its score, a value with
    // the bits of 1.0f as m08 holds; settings, a 3 by 2 grid of bytes, two named records, a named
    // place and 16 bytes.
    for (const std::int32_t value : {2, 5, 20, 0, 3, 30, 1, 4, 5, 0, 2, 10, 5, 30, 10, 6, 18, 10, 2500, 9000, 15, 3, 85}) file.u32(static_cast<std::uint32_t>(value));
    file.f32(1);
    file.u8(1).f32(0.4f).f32(0.4f).f32(4.2f).f32(0.4f).u32(1);
    file.u32(3).u32(2).u8(0xFF).u8(0xFF).u8(0xFE).u8(0xFE).u8(1).u8(2);
    file.u32(2).narrow("Unnamed").u8(0).u32(0).u32(0xFFFFFFFE);
    file.narrow("Unnamed").u8(1);
    for (int i = 0; i < 17; ++i) file.f32(1);
    file.u32(0).u32(0);
    for (const float value : {-0.27f, 0.96f, 0.0f, 1.0f, 1.0f, -5666.5f, -3612.75f, -782.0f, 1200.0f}) file.f32(value);
    file.u32(8).u32(8);
    file.u32(1).narrow("base").f32(-11147).f32(-2802).f32(-1077).u32(2);
    file.u32(256).u32(0).u32(68).u32(127);
}

// Replaces the one occurrence of a byte pattern, so that a test can damage a single field.
std::vector<std::byte> replaced(std::vector<std::byte> data, const Bytes& from, const Bytes& to) {
    const auto found = std::ranges::search(data, from.data);
    REQUIRE(!found.empty());
    REQUIRE(std::ranges::search(found.end(), data.end(), from.data.begin(), from.data.end()).empty());
    const auto at = found.begin() - data.begin();
    data.erase(found.begin(), found.end());
    data.insert(data.begin() + at, to.data.begin(), to.data.end());
    return data;
}

// A map with a 3 by 2 height grid, so a transposed read cannot pass, and three placed objects.
Bytes map_file(std::uint32_t revision, std::string_view terrain = "mod:Maps/shared.eft", std::uint32_t third_type = 16, std::uint32_t behaviour = 1) {
    Bytes file;
    file.raw("EM3M").u32(0x103).u32(revision);
    if (revision == 292) file.data.push_back(std::byte{1});
    file.u32(77).u32(3).u32(2);
    for (const std::uint16_t height : {100, 200, 300, 400, 500, 65535}) file.u16(height);
    file.u32(static_cast<std::uint32_t>(terrain.size())).raw(terrain).data.push_back(std::byte{0});
    for (int outline = 0; outline < 2; ++outline) {
        file.u32(0x102).u32(3);
        for (int value = 0; value < 9; ++value) file.u32(0x41200000);
        file.u32(0xFFFFFF01);
        for (int value = 0; value < 6; ++value) file.u32(0x41200000);
    }
    file.u32(3).u32(2);
    file.text(u"mod:Prototypes/Props/crate.e4p").u16(0).text(u"mod:Prototypes/Props/lamp.e4p").u16(0);
    map_object(file, 2, 1247, u"mod:Prototypes/Props/crate.e4p", {10.5f, -20, -782}, {31, 32});
    map_object(file, 8, 15434, u"mod:Prototypes/Props/lamp.e4p", {300, 400, -780});
    map_object(file, third_type, 4145, u"mod:Prototypes/Props/crate.e4p", {-5, 6, 7}, {}, {"EnterCar", "MoveTo"}, behaviour);
    map_sections(file);
    return file;
}

Bytes terrain_file(std::uint32_t columns, std::uint32_t rows) {
    Bytes file;
    file.u32(0).u32(0x101).u32(columns).u32(rows);
    for (std::uint32_t y = 0; y < 16; ++y) {
        for (std::uint32_t x = 0; x < 16; ++x) {
            const std::uint32_t row = (y + 16 * rows - (16 - rows) / 2) % rows;
            const std::uint32_t column = (x + 16 * columns - (16 - columns) / 2) % columns;
            file.u32(row * columns + column);
        }
    }
    file.data.resize(1040 + std::size_t{columns} * rows * 131072);
    return file;
}
}

TEST_CASE("An authored map yields heights, the terrain reference, prototypes and placed objects") {
    for (const std::uint32_t revision : {291u, 292u}) {
        const content::E4mMap map = content::read_e4m(map_file(revision).data);
        REQUIRE(map.revision == revision);
        REQUIRE(map.height_columns == 3);
        REQUIRE(map.height_rows == 2);
        REQUIRE(map.heights == std::vector<std::uint16_t>{100, 200, 300, 400, 500, 65535});
        REQUIRE(map.terrain == "mod:Maps/shared.eft");
        REQUIRE(map.prototypes == std::vector<std::string>{"mod:Prototypes/Props/crate.e4p", "mod:Prototypes/Props/lamp.e4p"});

        // The grid spans 32768 units about the origin, first row at the largest y.
        REQUIRE(map.ground_point(0, 0) == std::array{-16384.0f, 16384.0f, 100.0f / 16 - 2032});
        REQUIRE(map.ground_point(1, 0) == std::array{0.0f, 16384.0f, 200.0f / 16 - 2032});
        REQUIRE(map.ground_point(2, 1) == std::array{16384.0f, -16384.0f, 65535.0f / 16 - 2032});

        REQUIRE(map.objects.size() == 3);
        const content::E4mObject& crate = map.objects[0];
        REQUIRE(crate.type == 2);
        REQUIRE(crate.id == 1247);
        REQUIRE(crate.name == "Unnamed");
        REQUIRE(crate.category == "Props");
        REQUIRE(crate.prototype == "mod:Prototypes/Props/crate.e4p");
        REQUIRE(crate.position == std::array{10.5f, -20.0f, -782.0f});
        REQUIRE(crate.rotation == std::array<float, 9>{0, 1, 0, -1, 0, 0, 0, 0, 1});
        REQUIRE(crate.bounds == std::array{9.5f, -21.0f, -782.0f, 11.5f, -19.0f, -780.0f});
        REQUIRE(crate.animation == "none");
        REQUIRE(crate.children == std::vector<std::uint32_t>{31, 32});
        REQUIRE(crate.commands.empty());
        REQUIRE(crate.path.empty());

        REQUIRE(crate.burning == std::vector<std::int32_t>{3941});

        REQUIRE(map.objects[1].type == 8);
        REQUIRE(map.objects[1].id == 15434);
        REQUIRE(map.objects[1].prototype == "mod:Prototypes/Props/lamp.e4p");
        REQUIRE(map.objects[1].path == "Car Circle 01");
        REQUIRE(map.objects[1].energy == 4035);
        REQUIRE(map.objects[1].max_energy == 5000);
        REQUIRE(crate.energy == 5000);  // Not a vehicle: the default.
        REQUIRE(map.objects[2].type == 16);
        REQUIRE(map.objects[2].position == std::array{-5.0f, 6.0f, 7.0f});
        REQUIRE(map.objects[2].children.empty());
        REQUIRE(map.objects[2].commands == std::vector<std::string>{"EnterCar", "MoveTo"});
        REQUIRE(map.objects[2].path == "Person West");
    }

    SECTION("every truncation is rejected, and so is a byte after the end") {
        std::vector<std::byte> good = map_file(292).data;
        for (std::size_t size = 0; size < good.size(); ++size) {
            REQUIRE_THROWS_AS(content::read_e4m(std::span(good).first(size)), Error);
        }
        good.push_back(std::byte{0});
        REQUIRE_THROWS_WITH(content::read_e4m(good), ContainsSubstring("1 bytes follow the last section"));
    }
    SECTION("the other person behaviour forms are read") {
        for (const std::uint32_t behaviour : {2u, 3u, 4u, 5u}) {
            REQUIRE(content::read_e4m(map_file(291, "mod:Maps/shared.eft", 16, behaviour).data).objects.size() == 3);
        }
    }
    SECTION("unknown object forms name the object") {
        REQUIRE_THROWS_WITH(content::read_e4m(map_file(291, "mod:Maps/shared.eft", 32).data), ContainsSubstring("object 3 of 3: "));
        REQUIRE_THROWS_WITH(content::read_e4m(map_file(291, "mod:Maps/shared.eft", 32).data), ContainsSubstring("object type 32 is not supported"));
        REQUIRE_THROWS_WITH(content::read_e4m(map_file(291, "mod:Maps/shared.eft", 16, 9).data), ContainsSubstring("person behaviour 9 is not supported"));
    }
    SECTION("other revisions and other files are named") {
        REQUIRE_THROWS_WITH(content::read_e4m(map_file(261).data), ContainsSubstring("revision 261 is not supported"));
        REQUIRE_THROWS_WITH(content::read_e4m(bytes_of("DDS and then some")), ContainsSubstring("EM3M"));
    }
    SECTION("a terrain name outside ASCII is rejected") {
        REQUIRE_THROWS_WITH(content::read_e4m(map_file(291, "mod:Maps/stra\xDF" "e.eft").data), ContainsSubstring("encoding"));
    }
    SECTION("a height grid larger than the file is rejected") {
        Bytes file;
        file.raw("EM3M").u32(0x103).u32(291).u32(0).u32(4097).u32(4097).u32(0);
        REQUIRE_THROWS_WITH(content::read_e4m(file.data), ContainsSubstring("height grid"));
    }
}

TEST_CASE("An authored map yields the sections that follow its placed objects") {
    const std::vector<std::byte> good = map_file(292).data;
    const content::E4mMap map = content::read_e4m(good);

    REQUIRE(map.water.size() == 1);
    REQUIRE(map.water[0].id == 701);
    REQUIRE(map.water[0].name == "Pond");
    REQUIRE(map.water[0].points == pond);
    REQUIRE(map.water[0].closed);
    REQUIRE(map.water[0].effect == "River2");

    REQUIRE(map.virtual_objects.size() == 1);
    REQUIRE(map.virtual_objects[0].name == "No Cars");
    REQUIRE(map.virtual_objects[0].terrain == "Road");
    REQUIRE(map.virtual_objects[0].points.size() == 4);
    REQUIRE(map.virtual_objects[0].height == 150);

    REQUIRE(map.paths.size() == 3);
    REQUIRE(map.paths[0].name == "Person West");
    REQUIRE_FALSE(map.paths[0].closed);
    REQUIRE(map.paths[0].mode == content::PathMode::backward);
    REQUIRE(map.paths[0].lane_offsets == std::vector{1.6f, 1.8f});
    REQUIRE(map.paths[0].speed == 2);
    REQUIRE(map.paths[0].delete_at_end);
    REQUIRE(map.paths[1].name == "Car Circle 01");
    REQUIRE(map.paths[1].closed);
    REQUIRE(map.paths[1].points.back() == std::array{500.0f, 400.0f, -782.0f});
    REQUIRE(map.paths[1].mode == content::PathMode::loop);
    REQUIRE(map.paths[1].lane_offsets == std::vector{120.0f, 125.0f, 130.0f});
    REQUIRE(map.paths[1].speed == 7);
    REQUIRE(map.paths[2].points.empty());
    REQUIRE(map.paths[2].mode == content::PathMode::ping_pong);
    REQUIRE(map.paths[2].lane_offsets.empty());
    REQUIRE(map.paths[2].speed == 5);
    REQUIRE_FALSE(map.paths[2].delete_at_end);

    REQUIRE(map.fire_objects.size() == 1);
    REQUIRE(map.fire_objects[0].id == 706);
    REQUIRE(map.fire_objects[0].name == "Oil Fire");
    REQUIRE(map.fire_objects[0].position == std::array{40.0f, -60.0f, -700.0f});
    REQUIRE(map.fire_objects[0].material == "Barrel Oil");
    REQUIRE(map.fire_objects[0].inner_radius == 120);
    REQUIRE(map.fire_objects[0].outer_radius == 345);

    REQUIRE(map.triggers.size() == 1);
    REQUIRE(map.triggers[0].name == "target_yard");
    REQUIRE(map.triggers[0].points[2] == std::array{80.0f, 60.0f, -782.0f});
    REQUIRE(map.triggers[0].closed);

    REQUIRE(map.streets.size() == 2);
    REQUIRE(map.streets[0].id == 708);
    REQUIRE(map.streets[0].points.size() == 3);
    REQUIRE_FALSE(map.streets[0].closed);
    REQUIRE(map.streets[0].lane_offsets == std::vector{200.0f, 200.0f});
    REQUIRE_FALSE(map.streets[0].water);
    REQUIRE(map.streets[1].name == "Hospital Grounds");
    REQUIRE(map.streets[1].closed);
    // A closed street has no lane offset for its closing segment.
    REQUIRE(map.streets[1].lane_offsets == std::vector{90.0f, 95.0f});
    REQUIRE(map.streets[1].water);

    REQUIRE(map.spawn_points.size() == 1);
    REQUIRE(map.spawn_points[0].name == "Car NW 01");
    REQUIRE(map.spawn_points[0].vehicles);
    REQUIRE(map.spawn_points[0].path == "Car Circle 01");
    REQUIRE(map.spawn_points[0].prototypes == std::vector<std::string>{"mod:Prototypes/Props/lamp.e4p", "mod:Prototypes/Props/crate.e4p"});
    REQUIRE(map.spawn_points[0].speed == 6);

    REQUIRE(map.time_of_day == std::array<std::uint32_t, 3>{16, 38, 7});
    REQUIRE(map.entries_and_exits.size() == 2);
    REQUIRE_FALSE(map.entries_and_exits[0].exit);
    REQUIRE(map.entries_and_exits[0].kind == content::VehicleKind::ground);
    REQUIRE(map.entries_and_exits[0].position == std::array{-6250.0f, -400.0f, -782.0f});
    REQUIRE(map.entries_and_exits[0].direction == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(map.entries_and_exits[0].length == 2500);
    REQUIRE(map.entries_and_exits[1].exit);
    REQUIRE(map.entries_and_exits[1].kind == content::VehicleKind::air);
    REQUIRE(map.entries_and_exits[1].direction == std::array{-1.0f, 0.0f, 0.0f});
    REQUIRE(map.entries_and_exits[1].length == 0);
    REQUIRE(map.light_texture == "Textures/Timegradients/timegradient_cloudy.tga");

    REQUIRE(map.detail_polygons.size() == 1);
    REQUIRE(map.detail_polygons[0].name == "gras01");
    REQUIRE(map.detail_polygons[0].texture == "detail_512_grass11.dds");
    REQUIRE(map.detail_polygons[0].points.size() == 4);

    REQUIRE(map.waiting_points.size() == 1);
    REQUIRE(map.waiting_points[0].id == 712);
    REQUIRE(map.waiting_points[0].name == "Market 02");
    REQUIRE(map.waiting_points[0].position == std::array{-4564.5f, -1887.25f, -782.0f});
    REQUIRE(map.waiting_points[0].type == 6);
    REQUIRE(map.waiting_points[0].probability == 0.7f);
    REQUIRE(map.waiting_points[0].catchment_radius == 345);

    REQUIRE(map.ambient_sounds.size() == 1);
    REQUIRE(map.ambient_sounds[0].name == "rain");
    REQUIRE(map.ambient_sounds[0].sound == "Rain02.wav");

    REQUIRE(map.cameras.size() == 2);
    REQUIRE(map.cameras[0].name == "cs0");
    REQUIRE(map.cameras[1].name == "cs1");
    REQUIRE(map.cameras[1].position == std::array{-2264.0f, 1480.0f, 1244.0f});
    REQUIRE((map.cameras[1].yaw == -8.5f && map.cameras[1].pitch == 54 && map.cameras[1].roll == 0));
    REQUIRE(map.start_view.position == std::array{-95.0f, 351.0f, 646.0f});
    REQUIRE((map.start_view.yaw == 125 && map.start_view.pitch == 47 && map.start_view.roll == 0));

    REQUIRE(map.message_groups.size() == 2);
    REQUIRE(map.message_groups[0].name == "2");
    REQUIRE(map.message_groups[0].messages == std::vector<std::string>{"M01_CIVIL05", "M01_CIVIL06"});
    REQUIRE(map.message_groups[1].messages == std::vector<std::string>{"M01_CIVIL01"});
    REQUIRE(map.default_message_group == "default");

    REQUIRE(map.bridge_points.size() == 1);
    REQUIRE(map.bridge_points[0].id == 714);
    REQUIRE(map.bridge_points[0].position == std::array{5140.0f, 4297.0f, -464.0f});

    REQUIRE(map.stopping_points.size() == 1);
    REQUIRE(map.stopping_points[0].name == "Taxi 5_2");
    REQUIRE(map.stopping_points[0].points[2] == std::array{-4100.0f, 1850.0f, -778.0f});
    REQUIRE(map.stopping_points[0].kind == content::StopKind::taxi);
    REQUIRE(map.stopping_points[0].path == "none");

    REQUIRE(map.decals.size() == 1);
    REQUIRE(map.decals[0].id == 716);
    REQUIRE(map.decals[0].texture == "mod:/Textures/Decals/greenzones/gre_a_07.dds");
    REQUIRE(map.decals[0].position == std::array{-1753.0f, 959.0f, -782.0f});

    const content::E4mScoring& scoring = map.scoring;
    const auto row = [](const content::E4mScoreRow& row) { return std::array{row.min, row.max, row.factor}; };
    REQUIRE(row(scoring.injuries) == std::array{2, 5, 20});
    REQUIRE(row(scoring.deaths) == std::array{0, 3, 30});
    REQUIRE(row(scoring.burnt_houses) == std::array{1, 4, 5});
    REQUIRE(row(scoring.burnt_vehicles) == std::array{0, 2, 10});
    REQUIRE(row(scoring.burnt_objects) == std::array{5, 30, 10});
    REQUIRE(row(scoring.minutes) == std::array{6, 18, 10});
    REQUIRE(row(scoring.budget) == std::array{2500, 9000, 15});
    REQUIRE(scoring.medal == 3);
    REQUIRE(scoring.medal_score == 85);

    SECTION("damaged sections name the record") {
        const auto start = [](std::uint32_t type, std::u16string_view name) {
            Bytes bytes;
            bytes.u32(0x103).u32(type).u32(701).wide(name);
            return bytes;
        };
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, start(32, u"Pond"), start(64, u"Pond"))),
                            ContainsSubstring("water body 1 of 1: ") && ContainsSubstring("record type 64, expected 32"));

        Bytes version, newer;
        version.u32(0x105).u32(0x102).u32(3).f32(-100);
        newer.u32(0x106).u32(0x102).u32(3).f32(-100);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, version, newer)), ContainsSubstring("water body version 262 is not supported"));

        Bytes flag, bad_flag;
        flag.f32(-780).u8(1).u8(0xA0);
        bad_flag.f32(-780).u8(2).u8(0xA0);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, flag, bad_flag)), ContainsSubstring("outline closed flag 2 is neither 0 nor 1"));

        Bytes count, huge;
        count.u32(3).u32(0x103).u32(256);
        huge.u32(1'000'000).u32(0x103).u32(256);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, count, huge)), ContainsSubstring("path entries cannot fit"));

        Bytes empty, filled;
        empty.u32(0).u32(0).u32(1).u32(0x103).u32(2048);
        filled.u32(0).u32(4).u32(1).u32(0x103).u32(2048);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, empty, filled)),
                            ContainsSubstring("section 2 after the fire objects holds 4 records, whose layout is unknown"));

        Bytes effects, too_many;
        effects.u32(2).narrow("burningobject03b");
        too_many.u32(100'000).narrow("burningobject03b");
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, effects, too_many)),
                            ContainsSubstring("fire object 1 of 1: ") && ContainsSubstring("100000 fire effect entries cannot fit"));

        Bytes triangles, more_triangles;
        triangles.f32(1).u8(0).u32(2);
        more_triangles.f32(1).u8(0).u32(100'000);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, triangles, more_triangles)),
                            ContainsSubstring("detail polygon 1 of 1: ") && ContainsSubstring("detail triangle entries cannot fit"));

        Bytes entry, other_entry;
        entry.u32(0x102).u32(1).u32(2).f32(-6250);
        other_entry.u32(0x103).u32(1).u32(2).f32(-6250);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, entry, other_entry)),
                            ContainsSubstring("entry or exit point 2 of 2: ") && ContainsSubstring("entry or exit point version 259 is not supported"));

        Bytes kind, other_kind;
        kind.u32(1).u32(2).f32(-6250);
        other_kind.u32(1).u32(3).f32(-6250);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, kind, other_kind)),
                            ContainsSubstring("entry or exit point 2 of 2: ") && ContainsSubstring("vehicle kind 3 is not supported"));

        Bytes mode, forward, unknown_mode;
        mode.u32(1).f32(1.6f).f32(1.8f);
        forward.u32(0).f32(1.6f).f32(1.8f);
        unknown_mode.u32(4).f32(1.6f).f32(1.8f);
        REQUIRE(content::read_e4m(replaced(good, mode, forward)).paths[0].mode == content::PathMode::forward);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, mode, unknown_mode)), ContainsSubstring("path 1 of 3: ") && ContainsSubstring("path mode 4 is not supported"));

        Bytes water, other_water;
        water.f32(90).f32(95).u32(1);
        other_water.f32(90).f32(95).u32(2);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, water, other_water)),
                            ContainsSubstring("street 2 of 2: ") && ContainsSubstring("street water flag 2 is neither 0 nor 1"));

        Bytes spawn, other_spawn;
        spawn.u32(1).f32(60).f32(10);
        other_spawn.u32(2).f32(60).f32(10);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, spawn, other_spawn)),
                            ContainsSubstring("spawn point 1 of 1: ") && ContainsSubstring("spawn point type 2 is not supported"));

        Bytes stop, other_stop;
        stop.wide(u"none").u32(1);
        other_stop.wide(u"none").u32(3);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, stop, other_stop)),
                            ContainsSubstring("stopping point 1 of 1: ") && ContainsSubstring("stopping point kind 3 is not supported"));

        Bytes mesh, other_mesh;
        mesh.u32(4).u32(6).u32(2);
        other_mesh.u32(4).u32(6).u32(3);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, mesh, other_mesh)),
                            ContainsSubstring("decal 1 of 1: ") && ContainsSubstring("3 decal triangles do not match 6 indices"));

        Bytes grid, larger_grid;
        grid.u32(3).u32(2).u8(0xFF);
        larger_grid.u32(3000).u32(2).u8(0xFF);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, grid, larger_grid)), ContainsSubstring("grid of 3000 by 2 bytes is larger than the rest of the file"));

        Bytes record_flag, other_flag;
        record_flag.narrow("Unnamed").u8(1);
        other_flag.narrow("Unnamed").u8(2);
        REQUIRE_THROWS_WITH(content::read_e4m(replaced(good, record_flag, other_flag)),
                            ContainsSubstring("named record 2 of 2: ") && ContainsSubstring("named record flag 2 is neither 0 nor 1"));
    }
}

namespace {
// A fire child as tests write one: name, ID, place, inner and outer radius, material.
struct FireSpec {
    std::string name;
    std::int32_t id;
    std::array<float, 3> at;
    float inner, outer;
    std::string material;
    std::int32_t unlink = 1;
};

// A prototype whose Children element holds fire children, each with a small fire effect, as the
// installed prototypes hold them.
// With real_numbers, the ID and Inhouse values are stored as floats, which the reader accepts.
std::vector<std::byte> fire_prototype(const std::vector<FireSpec>& fires, bool real_numbers = false) {
    Bytes out;
    const auto text = [&](std::string_view value) { out.text(std::u16string(value.begin(), value.end())); };
    const auto open = [&](std::string_view name, std::uint32_t children) {
        out.u32(1);
        text(name);
        out.u32(children);
    };
    const auto real = [&](std::string_view name, float value) {
        text(name);
        out.u32(2).f32(value);
    };
    const auto integer = [&](std::string_view name, std::int32_t value) {
        text(name);
        out.u32(1).u32(static_cast<std::uint32_t>(value));
    };
    const auto string = [&](std::string_view name, std::string_view value) {
        text(name);
        out.u32(4);
        text(value);
    };
    text("mod:Prototypes/fires.e4p");
    out.u32(1);
    open("Prototype", 1);
    open("Children", static_cast<std::uint32_t>(fires.size()));
    for (const FireSpec& fire : fires) {
        open("FireChild", 3);
        open("SmallFire", 0);
        out.u32(3);
        string("Effect", "burningobject01a");
        real("PosZ", 34);
        real("RotX", -92);
        open("LargeFire", 0);
        out.u32(1);
        string("Effect", "burningobject01b");
        open("LargeFire", 0);
        out.u32(1);
        string("Effect", "");
        out.u32(10);
        string("Name", fire.name);
        real("PosX", fire.at[0]);
        real("PosY", fire.at[1]);
        real("PosZ", fire.at[2]);
        real("InnerRadius", fire.inner);
        real("OuterRadius", fire.outer);
        string("Material", fire.material);
        if (real_numbers) {
            real("ID", static_cast<float>(fire.id));
            real("Inhouse", 0);
        } else {
            integer("ID", fire.id);
            integer("Inhouse", 0);
        }
        integer("Unlink", fire.unlink);
    }
    out.u32(0);
    out.u32(0);
    return out.data;
}
}

TEST_CASE("A placed object's fire child entries hold 0 0 or 1 1, and 1 1 burns at load") {
    const Bytes good = map_file(291);
    Bytes entry, half, two;
    entry.u32(3942).u16(0);
    half.u32(3942).u16(0x0001);
    two.u32(3942).u16(0x0202);
    // Each of the three objects holds the same entries, so the whole map is searched object by
    // object: the first object's second entry is damaged.
    std::vector<std::byte> damaged = good.data;
    const auto found = std::ranges::search(damaged, entry.data);
    REQUIRE(!found.empty());
    std::ranges::copy(half.data, found.begin());
    REQUIRE_THROWS_WITH(content::read_e4m(damaged), ContainsSubstring("object 1 of 3: ") && ContainsSubstring("fire child entry 2 holds 1 0, not 0 0 or 1 1"));
    std::ranges::copy(two.data, found.begin());
    REQUIRE_THROWS_WITH(content::read_e4m(damaged), ContainsSubstring("fire child entry 2 holds 2 2"));
    for (const content::E4mObject& object : content::read_e4m(good.data).objects) REQUIRE(object.burning == std::vector<std::int32_t>{3941});
}

namespace {
constexpr std::string_view shrub_material = R"(<material name="Shrub" combustion="900.00" maxtemp="250.00" burntime="120.00" chargetime="30.00" cooling="4.00" heatres="0.00" force="2.00" forceradius="2.00" explode="0" />)";
constexpr std::string_view tank_material = R"(<material name="Tank" combustion="50000.00" maxtemp="40000.00" burntime="1.00" chargetime="0.00" cooling="150.00" heatres="120.00" force="2500.00" forceradius="600.00" explode="1" />)";

// A Specs/materials.xml file holding these materials.
std::vector<std::byte> materials_file(std::string_view materials) {
    const std::string text = "<?xml version=\"1.0\"?>\n<Materials>\n" + std::string(materials) + "</Materials>\n";
    const std::span<const std::byte> bytes = bytes_of(text);
    return std::vector<std::byte>(bytes.begin(), bytes.end());
}
}

TEST_CASE("Materials hold the ten parameters of the editor's material dialog, and anything else is rejected") {
    const auto file = materials_file;
    const std::string shrub(shrub_material);
    const std::string tank(tank_material);
    const std::vector<content::Material> materials = content::read_materials(file(shrub + "\n" + tank + "\n"));
    REQUIRE(materials.size() == 2);
    REQUIRE(materials[0].name == "Shrub");
    REQUIRE(materials[0].combustion == 900);
    REQUIRE(materials[0].max_temperature == 250);
    REQUIRE(materials[0].burn_time == 120);
    REQUIRE(materials[0].charge_time == 30);
    REQUIRE(materials[0].cooling == 4);
    REQUIRE(materials[0].resistance == 0);
    REQUIRE_FALSE(materials[0].explode);
    REQUIRE(materials[1].resistance == 120);
    REQUIRE(materials[1].blast_force == 2500);
    REQUIRE(materials[1].blast_radius == 600);
    REQUIRE(materials[1].explode);

    const auto edited = [&](std::string_view from, std::string_view to) {
        std::string text = shrub;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    const auto changed = [&](std::string_view from, std::string_view to) { return file(edited(from, to)); };
    REQUIRE_THROWS_WITH(content::read_materials(changed("cooling=\"4.00\" ", "")), ContainsSubstring("material 1 has 9 of the 10 attributes"));
    REQUIRE_THROWS_WITH(content::read_materials(changed("cooling", "warmth")), ContainsSubstring("material 1's warmth is not a material parameter"));
    REQUIRE_THROWS_WITH(content::read_materials(changed("\"30.00\"", "\"-1\"")), ContainsSubstring("material 1's chargetime is '-1', not a number from 0"));
    REQUIRE_THROWS_WITH(content::read_materials(changed("\"30.00\"", "\"30s\"")), ContainsSubstring("chargetime is '30s'"));
    REQUIRE_THROWS_WITH(content::read_materials(changed("explode=\"0\"", "explode=\"2\"")), ContainsSubstring("explode is '2', neither 0 nor 1"));
    REQUIRE_THROWS_WITH(content::read_materials(changed("cooling=\"4.00\"", "combustion=\"4.00\"")), ContainsSubstring("material 1 gives combustion twice"));
    REQUIRE_THROWS_WITH(content::read_materials(file(shrub + "\n" + edited("\"Shrub\"", "\"SHRUB\""))), ContainsSubstring("material 2 is named 'SHRUB', as an earlier one is"));
    REQUIRE_THROWS_WITH(content::read_materials(bytes_of("<Stuff></Stuff>")), ContainsSubstring("not <Materials>"));
}

TEST_CASE("A prototype's fire children are read with their material, place and radii") {
    const std::vector<std::byte> data = fire_prototype({{"FireObject", 3941, {1, -2, 48}, 20, 300, "Shrub"}, {"Roof", 7, {0, 0, 420}, 150, 600, "none"}});
    const std::vector<content::FireChild> children = content::fire_children(content::read_e4p(data));
    REQUIRE(children.size() == 2);
    REQUIRE(children[0].id == 3941);
    REQUIRE(children[0].name == "FireObject");
    REQUIRE(children[0].position == std::array{1.0f, -2.0f, 48.0f});
    REQUIRE(children[0].inner_radius == 20);
    REQUIRE(children[0].outer_radius == 300);
    REQUIRE(children[0].material == "Shrub");
    REQUIRE_FALSE(children[0].inhouse);
    REQUIRE(children[1].material == "none");
    REQUIRE_THROWS_WITH(content::fire_children(content::read_e4p(fire_prototype({{"Wide", 1, {0, 0, 0}, 400, 300, "Shrub"}}))),
                        ContainsSubstring("fire child 1 has radii 400.000000 and 300.000000"));
}

TEST_CASE("A fire child's effects are read with their place and size, but not one without a name") {
    const std::vector<std::vector<content::FireEffect>> effects =
        content::fire_effects(content::read_e4p(fire_prototype({{"FireObject", 3941, {1, -2, 48}, 20, 300, "Shrub", 0}, {"Roof", 7, {0, 0, 420}, 150, 600, "none"}})));
    REQUIRE(effects.size() == 2);
    // The first fire's stand that far from it, the second's where they say.
    REQUIRE(effects[0][0].position == std::array{1.0f, -2.0f, 82.0f});
    REQUIRE(effects[1].size() == 2);
    REQUIRE(effects[1][0].effect == "burningobject01a");
    REQUIRE(effects[1][0].position == std::array{0.0f, 0.0f, 34.0f});
    REQUIRE(effects[1][0].yaw == -92);
    REQUIRE_FALSE(effects[1][0].large);
    REQUIRE(effects[1][1].effect == "burningobject01b");
    REQUIRE(effects[1][1].large);
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("Installed materials and mission 01's barrel and heap hold what the T08 notes count") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::array roots{std::filesystem::path(data_directory)};
    const std::vector<content::Material> materials = content::read_materials(content::read_file(content::find_logical(roots, "mod:Specs/materials.xml")));
    REQUIRE(materials.size() == 151);
    REQUIRE(std::ranges::count_if(materials, &content::Material::explode) == 24);
    const auto heap = std::ranges::find(materials, std::string("heapm01"), &content::Material::name);
    REQUIRE(heap != materials.end());
    REQUIRE(heap->combustion == 10000000);
    REQUIRE(heap->max_temperature == 300);
    REQUIRE(heap->burn_time == 180);
    REQUIRE(heap->charge_time == 45);

    const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/m01.e4m")));
    std::size_t burning = 0;
    for (const content::E4mObject& object : map.objects) burning += object.burning.size();
    REQUIRE(burning == 1);
    const auto barrel = std::ranges::find(map.objects, std::string("Barrel"), &content::E4mObject::name);
    REQUIRE(barrel->burning == std::vector<std::int32_t>{3941});
    const std::vector<content::FireChild> fires = content::fire_children(content::read_e4p(content::read_file(content::find_logical(roots, barrel->prototype))));
    REQUIRE(fires.size() == 1);
    REQUIRE(fires[0].id == 3941);
    REQUIRE(fires[0].material == "Barrel2_M01");
    REQUIRE(map.fire_objects.empty());
}

TEST_CASE("A terrain file has its tile grid validated against its size and table") {
    const std::vector<std::byte> good = terrain_file(3, 2).data;
    const std::span<const std::byte> header = std::span(good).first(content::EftLayout::header_bytes);

    const content::EftLayout layout = content::read_eft_layout(header, good.size());
    REQUIRE(layout.columns == 3);
    REQUIRE(layout.rows == 2);
    REQUIRE(layout.tile_offset(0, 0) == 1040);
    REQUIRE(layout.tile_offset(2, 1) == 1040 + 5 * 131072);

    // Three columns sit in columns 6 to 8 of the 16-wide square and two rows in rows 7 and 8,
    // so the map origin is the top left corner of tile (2, 1).
    REQUIRE(layout.tile_bounds(0, 0) == std::array<float, 4>{-4096, 0, -2048, 2048});
    REQUIRE(layout.tile_bounds(2, 1) == std::array<float, 4>{0, -2048, 2048, 0});
    // Mission 01's grid of five by five: objects fit its terrain with the origin at texel
    // (1536, 1536), the top left corner of tile (3, 3).
    const content::EftLayout mission{.columns = 5, .rows = 5};
    REQUIRE(mission.tile_bounds(3, 3) == std::array<float, 4>{0, -2048, 2048, 0});
    REQUIRE(mission.tile_bounds(0, 0) == std::array<float, 4>{-6144, 4096, -4096, 6144});
    REQUIRE(mission.bounds() == std::array<float, 4>{-6144, -4096, 4096, 6144});

    REQUIRE_THROWS_WITH(content::read_eft_layout(header, good.size() - 1), ContainsSubstring("should be 787472 bytes"));
    REQUIRE_THROWS_AS(content::read_eft_layout(header.first(1039), good.size()), Error);

    std::vector<std::byte> changed(header.begin(), header.end());
    changed[16] = std::byte{4};  // First table entry. The centred 3 by 2 layout has tile 3 there.
    REQUIRE_THROWS_WITH(content::read_eft_layout(changed, good.size()), ContainsSubstring("tile table entry is 4, the centred layout has 3"));

    changed = std::vector<std::byte>(header.begin(), header.end());
    changed[8] = std::byte{17};
    REQUIRE_THROWS_WITH(content::read_eft_layout(changed, good.size()), ContainsSubstring("outside 1 to 16"));

    changed = std::vector<std::byte>(header.begin(), header.end());
    changed[4] = std::byte{2};
    REQUIRE_THROWS_WITH(content::read_eft_layout(changed, good.size()), ContainsSubstring("EFT header starts with"));
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it. Read in the
// dialog's order, mission 10's deaths and burnt houses end where its GetSuccessComment's own
// thresholds start, the factors add up to 100 on every mission map, and the medals are those of
// Specs/awards.xml's conditions.
TEST_CASE("Installed mission maps hold a scoring table in the editor dialog's order") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::array roots{std::filesystem::path(data_directory)};
    const auto scoring = [&](std::string_view name) { return content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/" + std::string(name) + ".e4m"))).scoring; };
    const auto row = [](const content::E4mScoreRow& row) { return std::array{row.min, row.max, row.factor}; };
    const content::E4mScoring m01 = scoring("m01");
    REQUIRE(row(m01.injuries) == std::array{2, 6, 25});
    REQUIRE(row(m01.deaths) == std::array{0, 2, 35});
    REQUIRE(row(m01.burnt_houses) == std::array{0, 0, 0});
    REQUIRE(row(m01.burnt_vehicles) == std::array{0, 3, 10});
    REQUIRE(row(m01.burnt_objects) == std::array{3, 40, 15});
    REQUIRE(row(m01.minutes) == std::array{5, 15, 10});
    REQUIRE(row(m01.budget) == std::array{2950, 7500, 5});
    REQUIRE((m01.medal == 0 && m01.medal_score == 0));
    const content::E4mScoring m10 = scoring("m10");
    REQUIRE((m10.deaths.max == 5 && m10.burnt_houses.max == 10));

    // By mission, the medal: 1 rescue, 2 police, 3 fire department, 4 rescue dog, 5 civil
    // protection, 6 final, as awards.xml lists the first five's missions.
    const std::map<std::string, std::int32_t> medals{{"m05", 2}, {"m06", 2}, {"m07", 4}, {"m09", 1}, {"m10", 3}, {"m11", 1}, {"m12", 3},
                                                     {"m13", 5}, {"m14", 1}, {"m16", 3}, {"m17", 5}, {"m18", 2}, {"m20", 6}};
    for (const char* name : {"m01", "m02", "m03", "m04", "m05", "m06", "m07", "m08", "m09", "m10", "m11", "m12", "m13", "m14", "m15", "m16", "m17", "m18", "m19",
                             "m20", "d01", "d02", "d03"}) {
        const content::E4mScoring table = scoring(name);
        const content::E4mScoreRow rows[]{table.injuries, table.deaths, table.burnt_houses, table.burnt_vehicles, table.burnt_objects, table.minutes, table.budget};
        CHECK(std::ranges::fold_left(rows, 0, [](std::int32_t sum, const content::E4mScoreRow& row) { return sum + row.factor; }) == 100);
        const auto medal = medals.find(name);
        CHECK(table.medal == (medal != medals.end() ? medal->second : 0));
        CHECK(table.medal_score == (medal != medals.end() ? 90 : 0));
    }
    const content::E4mScoring tutorial = scoring("tutorial");
    CHECK((tutorial.budget.max == 0 && tutorial.minutes.factor == 0 && tutorial.medal == 0));
}

TEST_CASE("A map finds its terrain across content roots in the order given") {
    const TemporaryRoot root;
    const std::array roots{root.path / "mod", root.path / "base"};
    root.write("mod/Maps/yard.e4m", map_file(292).data);
    root.write("base/Maps/shared.eft", terrain_file(3, 2).data);

    SECTION("a terrain held only by the second root") {
        const content::MapTerrain map = content::load_map_terrain(roots, "mod:Maps/yard.e4m");
        REQUIRE(map.terrain_file == root.path / "base/Maps/shared.eft");
        REQUIRE(map.terrain.columns == 3);
        REQUIRE(map.terrain.rows == 2);
        REQUIRE(map.map.prototypes.size() == 2);
    }
    SECTION("a terrain held by both roots comes from the first") {
        root.write("mod/Maps/shared.eft", terrain_file(1, 1).data);
        const content::MapTerrain map = content::load_map_terrain(roots, "mod:Maps/yard.e4m");
        REQUIRE(map.terrain_file == root.path / "mod/Maps/shared.eft");
        REQUIRE(map.terrain.columns == 1);
    }
    SECTION("a base: terrain comes from the last root even when the first holds it") {
        root.write("mod/Maps/yard.e4m", map_file(292, "base:/Maps/shared.eft").data);
        root.write("mod/Maps/shared.eft", terrain_file(1, 1).data);
        const content::MapTerrain map = content::load_map_terrain(roots, "mod:Maps/yard.e4m");
        REQUIRE(map.terrain_file == root.path / "base/Maps/shared.eft");
        REQUIRE(map.terrain.columns == 3);
    }
    SECTION("a missing terrain names the map and the reference") {
        std::filesystem::remove(root.path / "base/Maps/shared.eft");
        REQUIRE_THROWS_WITH(content::load_map_terrain(roots, "mod:Maps/yard.e4m"),
                            ContainsSubstring("mod:Maps/yard.e4m: 'mod:Maps/shared.eft' not found (tried "));
    }
    SECTION("a damaged terrain names the map and the terrain") {
        root.write("base/Maps/shared.eft", bytes_of("short"));
        REQUIRE_THROWS_WITH(content::load_map_terrain(roots, "mod:Maps/yard.e4m"), ContainsSubstring("mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: EFT is shorter"));
    }
    SECTION("a terrain shorter than its header claims names the map and the terrain") {
        std::vector<std::byte> short_terrain = terrain_file(3, 2).data;
        short_terrain.resize(short_terrain.size() - content::EftLayout::tile_bytes);
        root.write("base/Maps/shared.eft", short_terrain);
        REQUIRE_THROWS_WITH(content::load_map_terrain(roots, "mod:Maps/yard.e4m"),
                            ContainsSubstring("mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: EFT of 3 by 2 tiles should be 787472 bytes, file is 656400"));
    }
}

TEST_CASE("A terrain read again for its tiles must still be the file its map loaded with") {
    const TemporaryRoot root;
    const std::array roots{root.path / "mod", root.path / "base"};
    root.write("mod/Maps/yard.e4m", map_file(292).data);
    const Bytes terrain = terrain_file(3, 2);
    root.write("base/Maps/shared.eft", terrain.data);
    const content::MapTerrain map = content::load_map_terrain(roots, "mod:Maps/yard.e4m");
    REQUIRE(map.terrain_root == 1);
    // The viewer copies every tile out of what this returns, so it must hold each one.
    const std::vector<std::byte> tiles = content::read_terrain_tiles(map, "mod:Maps/yard.e4m");
    REQUIRE(tiles == terrain.data);
    REQUIRE(map.terrain.tile_offset(2, 1) + content::EftLayout::tile_bytes == tiles.size());

    const auto changed = [&](const std::vector<std::byte>& data) {
        root.write("base/Maps/shared.eft", data);
        return error_from([&] { content::read_terrain_tiles(map, "mod:Maps/yard.e4m"); });
    };
    std::vector<std::byte> shorter = terrain.data;
    shorter.resize(shorter.size() - 1);
    REQUIRE(changed(shorter) == "mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: the file no longer holds the 787472 bytes it held when the map loaded");
    REQUIRE(changed({}) == "mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: the file no longer holds the 787472 bytes it held when the map loaded");
    std::vector<std::byte> longer = terrain.data;
    longer.resize(longer.size() + content::EftLayout::tile_bytes);
    REQUIRE_THAT(changed(longer), ContainsSubstring("no longer holds the 787472 bytes"));
    // No more than one byte past the size checked at load is read, not the tile the file gained.
    // Half a tile of room: macOS rounds a block this large up to the next 32 KiB.
    const std::size_t held = peak_heap([&] { error_from([&] { content::read_terrain_tiles(map, "mod:Maps/yard.e4m"); }); });
    REQUIRE(held < terrain.data.size() + content::EftLayout::tile_bytes / 2);
    // Six tiles either way: the same size, another grid.
    REQUIRE(changed(terrain_file(2, 3).data) == "mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: the file's grid is now 2 by 3 tiles, 3 by 2 when the map loaded");
    std::filesystem::remove(root.path / "base/Maps/shared.eft");
    REQUIRE(error_from([&] { content::read_terrain_tiles(map, "mod:Maps/yard.e4m"); }) ==
            "mod:Maps/yard.e4m: mod:Maps/shared.eft in root 1: cannot open shared.eft");
}

TEST_CASE("A failed load names the logical files and their roots, and no path on this machine") {
    const TemporaryRoot root;
    const std::array roots{root.path / "mod", root.path / "base"};
    root.write("mod/Maps/yard.e4m", map_file(292).data);
    root.write("base/Maps/shared.eft", terrain_file(3, 2).data);
    root.write("base/Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("base/Models/Props/crate.v3o", packed(pyramid_text).data);
    // Messages reach simulation traces, whose digests must be the same on every machine.
    const std::string here = root.path.filename().generic_string();
    const auto message = [&](const auto& call) {
        const std::string text = error_from(call);
        CHECK(text.find(here) == std::string::npos);
        return text;
    };

    SECTION("a map whose prototype is missing loads, and loading the prototype names it and the roots tried") {
        const content::MapTerrain map = content::load_map_terrain(roots, "mod:Maps/yard.e4m");
        REQUIRE(map.map.prototypes == std::vector<std::string>{"mod:Prototypes/Props/crate.e4p", "mod:Prototypes/Props/lamp.e4p"});
        // A model whose texture is missing loads, and its surface has no file.
        REQUIRE(content::load_prototype(roots, map.map.prototypes[0]).textures.at(0).file.empty());
        REQUIRE(message([&] { content::load_prototype(roots, map.map.prototypes[1]); }) ==
                "'mod:Prototypes/Props/lamp.e4p' not found (tried Prototypes/Props/lamp.e4p in root 0 and root 1)");
    }
    SECTION("a map whose terrain is missing names the map, the terrain and the roots tried") {
        std::filesystem::remove(root.path / "base/Maps/shared.eft");
        REQUIRE(message([&] { content::load_map_terrain(roots, "mod:Maps/yard.e4m"); }) ==
                "mod:Maps/yard.e4m: 'mod:Maps/shared.eft' not found (tried Maps/shared.eft in root 0 and root 1)");
    }
    SECTION("a missing or damaged map names itself, and once found its root") {
        REQUIRE(message([&] { content::load_map_terrain(roots, "mod:Maps/none.e4m"); }) == "'mod:Maps/none.e4m' not found (tried Maps/none.e4m in root 0 and root 1)");
        const Bytes yard = map_file(292);
        root.write("mod/Maps/yard.e4m", std::span(yard.data).first(100));
        REQUIRE_THAT(message([&] { content::load_map_terrain(roots, "mod:Maps/yard.e4m"); }), StartsWith("mod:Maps/yard.e4m in root 0: E4M offset "));
    }
    SECTION("a prototype whose model is missing names the prototype, the model and the roots tried") {
        std::filesystem::remove(root.path / "base/Models/Props/crate.v3o");
        REQUIRE(message([&] { content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"); }) ==
                "mod:Prototypes/Props/crate.e4p: 'mod:Models/Props/crate.v3o' not found (tried Models/Props/crate.v3o in root 0 and root 1)");
    }
    SECTION("a damaged prototype or model names the file and its root") {
        root.write("base/Models/Props/crate.v3o", bytes_of("D, 1, 2\r\n"));
        REQUIRE_THAT(message([&] { content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"); }),
                     StartsWith("mod:Prototypes/Props/crate.e4p: mod:Models/Props/crate.v3o in root 1: V3O line 1: "));
        root.write("base/Prototypes/Props/crate.e4p", bytes_of("E4P"));
        REQUIRE(message([&] { content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"); }) ==
                "mod:Prototypes/Props/crate.e4p in root 1: E4P offset 0: file ends inside a value");
    }
    SECTION("a texture that cannot be read names the prototype, model, surface, texture and the root it is in") {
        root.write("mod/Models/Props/crate_skin.dds", bytes_of("DDS"));
        REQUIRE(message([&] { content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"); }) ==
                "mod:Prototypes/Props/crate.e4p: mod:Models/Props/crate.v3o surface 'crate_skin' texture 'crate_skin.dds' in root 0: not a DDS header");
    }
    SECTION("a file that cannot be opened is named without its directory") {
        const std::filesystem::path file = root.path / "base/Prototypes/Props/crate.e4p";
        std::filesystem::permissions(file, std::filesystem::perms::none);
        // Windows and an administrator's account can still read it.
        if (!std::ifstream(file)) {
            REQUIRE(message([&] { content::load_prototype(roots, "mod:Prototypes/Props/crate.e4p"); }) ==
                    "mod:Prototypes/Props/crate.e4p in root 1: cannot open crate.e4p");
        }
        std::filesystem::permissions(file, std::filesystem::perms::owner_all);
    }
}

// Needs a lawful installation with Los Angeles Mod v2.1. Set OPENEM4_GAME_DATA to the Data
// directory and OPENEM4_LA_MOD to the mod directory to run it.
TEST_CASE("Installed maps resolve the terrain files recorded in the local installation study") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const std::filesystem::path data = data_directory, mod = mod_directory;

    const std::array base_only{data};
    const content::MapTerrain mission = content::load_map_terrain(base_only, "mod:Maps/m01.e4m");
    REQUIRE(mission.map.revision == 291);
    REQUIRE(mission.map.height_columns == 513);
    REQUIRE(mission.map.height_rows == 513);
    REQUIRE(mission.map.prototypes.size() == 710);
    REQUIRE(mission.map.prototypes.front() == "mod:Prototypes/Houses/Suburb - Apartment/rowhouse01.e4p");
    REQUIRE(mission.map.objects.size() == 982);
    REQUIRE(mission.map.objects.front().type == 2);
    REQUIRE(mission.map.objects.front().id == 1247);
    REQUIRE(mission.map.objects.front().category == "Walls");
    REQUIRE(mission.map.objects.front().prototype == "mod:Prototypes/Objects/Walls/wall03_straight.e4p");
    REQUIRE(mission.map.objects.front().position[2] == -782.0f);
    // The centre of the height grid is the map origin, on mission 01's flat ground.
    REQUIRE(mission.map.ground_point(256, 256) == std::array{0.0f, 0.0f, -782.0f});
    const auto in_table = [&](const content::E4mObject& object) { return std::ranges::find(mission.map.prototypes, object.prototype) != mission.map.prototypes.end(); };
    REQUIRE(std::ranges::count_if(mission.map.objects, in_table) == 982);
    // Names that mission 1's script uses for its triggers, camera locations, rain sound and talk.
    const auto names = [](const auto& records) { return records | std::views::transform([](const auto& record) { return record.name; }) | std::ranges::to<std::vector>(); };
    REQUIRE(names(mission.map.triggers) == std::vector<std::string>{"target_church", "move_plank"});
    REQUIRE(names(mission.map.cameras) == std::vector<std::string>{"cs0", "cs1", "cs2"});
    REQUIRE(mission.map.ambient_sounds.front().name == "rain");
    REQUIRE(names(mission.map.message_groups) == std::vector<std::string>{"2", "default"});
    REQUIRE(mission.map.water.size() == 12);
    REQUIRE(mission.map.decals.size() == 137);
    REQUIRE(mission.map.time_of_day == std::array<std::uint32_t, 3>{16, 38, 7});
    const std::vector<std::string> paths = names(mission.map.paths);
    const auto on_path = [&](const content::E4mObject& object) { return std::ranges::contains(paths, object.path); };
    REQUIRE(std::ranges::count_if(mission.map.objects, on_path) == std::ranges::count_if(mission.map.objects, [](const auto& object) { return !object.path.empty(); }));
    REQUIRE(std::ranges::count_if(mission.map.objects, on_path) > 0);
    REQUIRE(mission.terrain.columns == 5);
    REQUIRE(mission.terrain.rows == 5);

    const std::array with_mod{mod, data};
    const content::MapTerrain freeplay = content::load_map_terrain(with_mod, "mod:Maps/freeplay.e4m");
    REQUIRE(freeplay.map.revision == 292);
    REQUIRE(freeplay.map.terrain == "mod:Maps/lamod_freeplay.eft");
    REQUIRE(freeplay.terrain_file == mod / "Maps/lamod_freeplay.eft");
    REQUIRE(freeplay.map.objects.size() == 5945);

    for (const char* name : {"mod:Maps/lamod01.e4m", "mod:Maps/lamod02.e4m", "mod:Maps/lamod08.e4m"}) {
        const content::MapTerrain campaign = content::load_map_terrain(with_mod, name);
        REQUIRE(campaign.map.terrain == "mod:Maps/campaign.eft");
        REQUIRE(campaign.terrain_file == data / "Maps/campaign.eft");
        REQUIRE(campaign.terrain.columns == 16);
        REQUIRE(campaign.terrain.rows == 16);
    }
}

namespace {
// A prototype with two attached children, in the shape the base game uses for wheels and doors.
Bytes cart_prototype(std::u16string_view door_rotation = u"0.000 1.000 0.000 -1.000 0.000 0.000 0.000 0.000 1.000") {
    Bytes file;
    file.text(u"mod:Prototypes/Props/cart.e4p").u32(1);
    file.open(u"Prototype", 4);
    file.open(u"defanim", 0).u32(1).string(u"name", u"roll");
    file.open(u"animations", 2);
    file.open(u"animation", 0).u32(3).string(u"name", u"roll").integer(u"mode", 1).real(u"speed", 1);
    file.open(u"animation", 0).u32(3).string(u"name", u"open").integer(u"mode", 0).real(u"speed", 1);
    file.u32(0);  // attributes of "animations"
    file.open(u"Wheels", 1);
    file.open(u"Child", 0).u32(6);
    file.string(u"Filename", u"mod:Prototypes/Props/crate.e4p").real(u"PosX", 30.5f).real(u"PosY", -12).integer(u"PosZ", 4);
    file.string(u"Rotation", u"1.000 0.000 0.000 0.000 1.000 0.000 0.000 0.000 1.000").integer(u"Type", 2);
    file.u32(0);  // attributes of "Wheels"
    file.open(u"Doors", 2);
    file.open(u"Child", 1);
    file.open(u"Door", 0).u32(5).real(u"AxisZ", 1).integer(u"OpenAngle", -90).integer(u"Type", 0).integer(u"ActionType", 3).integer(u"GroupId", 1);
    file.u32(5);
    file.string(u"Filename", u"mod:Prototypes/Props/crate.e4p").real(u"PosX", 100).real(u"PosY", -50).real(u"PosZ", 20);
    file.string(u"Rotation", door_rotation);
    file.open(u"Child", 0).u32(1).string(u"Filename", u"");  // An empty slot is skipped.
    file.u32(0);  // attributes of "Doors"
    file.u32(1).string(u"ModelName", u"mod:Models/Props/crate.v3o");
    return file;
}

// An 8 by 8 DXT1 image with its full chain of four mip levels.
Bytes dds_image(std::string_view four_cc = "DXT1") {
    Bytes file;
    file.raw("DDS ").u32(124).u32(0x21007).u32(8).u32(8).u32(0).u32(0).u32(4);
    while (file.data.size() < 76) file.u32(0);
    file.u32(32).u32(0x4).raw(four_cc);
    while (file.data.size() < 128) file.u32(0);
    file.data.resize(128 + 32 + 8 + 8 + 8, std::byte{0x55});
    return file;
}
}

TEST_CASE("A model becomes floating-point vertices with triangles grouped by surface") {
    const scene::Mesh mesh = scene::build_mesh(content::read_v3o(bytes_of(pyramid_text)));
    REQUIRE(mesh.vertices.size() == 5);
    REQUIRE(mesh.vertices[4].position[2] == 7.31f);
    REQUIRE(mesh.vertices[0].position[0] == -2.5f);
    REQUIRE(mesh.vertices[4].normal[2] == 1.0f);
    REQUIRE(mesh.vertices[2].uv[0] == 1.0f);
    REQUIRE(mesh.vertices[4].uv[1] == 0.5f);
    REQUIRE(mesh.indices.size() == 18);
    REQUIRE(mesh.groups.size() == 1);
    REQUIRE(mesh.groups[0].surface == 0);
    REQUIRE(mesh.groups[0].index_count == 18);

    SECTION("two surfaces give two runs in surface order") {
        std::string text(pyramid_text);
        text.replace(text.find("[NUMSURFACES=1]"), 15, "[NUMSURFACES=2]");
        text.replace(text.find("D, -250"), 0, "SRF, lid, 0, 0, 0, lid.dds, 517, 0, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0\r\n");
        // The first triangle in the file moves to the second surface.
        text.replace(text.find("P, 3, 1, 3, 2, 0, 0, 0, 0, 1"), 28, "P, 3, 1, 3, 2, 0, 0, 0, 0, 2");
        const scene::Mesh split = scene::build_mesh(content::read_v3o(bytes_of(text)));
        REQUIRE(split.groups.size() == 2);
        REQUIRE(split.groups[0].surface == 0);
        REQUIRE(split.groups[0].index_count == 15);
        REQUIRE(split.groups[1].surface == 1);
        REQUIRE(split.groups[1].first_index == 15);
        REQUIRE(std::vector<std::uint32_t>(split.indices.end() - 3, split.indices.end()) == std::vector<std::uint32_t>{0, 2, 1});
    }
    SECTION("a triangle naming a missing surface is rejected") {
        std::string text(pyramid_text);
        text.replace(text.find("P, 3, 1, 3, 2, 0, 0, 0, 0, 1"), 28, "P, 3, 1, 3, 2, 0, 0, 0, 0, 2");
        REQUIRE_THROWS_WITH(scene::build_mesh(content::read_v3o(bytes_of(text))), ContainsSubstring("surface 2 of 1"));
    }
}

TEST_CASE("A prototype's children load with the placement the ambulance render confirmed") {
    const TemporaryRoot root;
    root.write("Prototypes/Props/cart.e4p", cart_prototype().data);
    root.write("Prototypes/Props/crate.e4p", crate_prototype().data);
    root.write("Models/Props/crate.v3o", packed(pyramid_text).data);
    root.write("Models/Props/crate_skin.dds", dds_image().data);
    const std::array roots{root.path};

    const content::PrototypeTree tree = content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p");
    REQUIRE(tree.root.model.triangles.size() == 6);
    REQUIRE(tree.root.default_animation == "roll");
    // Mode 0 plays once; other modes and unlisted names repeat.
    REQUIRE(content::plays_once(tree.root.prototype, "open"));
    REQUIRE(!content::plays_once(tree.root.prototype, "roll"));
    REQUIRE(!content::plays_once(tree.root.prototype, "close"));
    REQUIRE(tree.children.size() == 2);
    REQUIRE(tree.children[0].assets.default_animation.empty());
    REQUIRE(tree.children[0].group == "Wheels");
    REQUIRE(tree.children[0].reference == "mod:Prototypes/Props/crate.e4p");
    REQUIRE(tree.children[0].position == std::array{30.5f, -12.0f, 4.0f});
    REQUIRE(tree.children[1].group == "Doors");
    REQUIRE(tree.children[1].assets.model.vertices.size() == 5);
    REQUIRE_FALSE(tree.children[0].door);
    REQUIRE(tree.children[1].door);
    REQUIRE(tree.children[1].door->axis == std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(tree.children[1].door->angle == -90);
    REQUIRE(tree.children[1].door->action == 3);
    REQUIRE(tree.children[1].door->group == 1);

    // The base game's door rotation. A door mesh hangs along -Y from its hinge at the origin.
    // On the ambulance this placement closes both doors flush with the body, so a point 10
    // units along the door lies 10 units behind the hinge on the vehicle's X axis.
    const scene::Mat4 door = scene::placement(tree.children[1].position, tree.children[1].rotation);
    REQUIRE(door.transform_point({0, 0, 0}) == scene::Vec3{100, -50, 20});
    REQUIRE(door.transform_point({0, -10, 0}) == scene::Vec3{90, -50, 20});
    REQUIRE(door.transform_point({2, 0, 5}) == scene::Vec3{100, -52, 25});
    REQUIRE(scene::placement(tree.children[0].position, tree.children[0].rotation).transform_point({1, 2, 3}) == scene::Vec3{31.5f, -10, 7});

    SECTION("a rotation that is not nine numbers names the child") {
        root.write("Prototypes/Props/cart.e4p", cart_prototype(u"1 0 0 0 1 0 0 0").data);
        REQUIRE_THROWS_WITH(content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p"),
                            ContainsSubstring("Doors child mod:Prototypes/Props/crate.e4p has no Rotation of nine numbers"));
        root.write("Prototypes/Props/cart.e4p", cart_prototype(u"1 0 0 0 1 0 0 0 one").data);
        REQUIRE_THROWS_AS(content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p"), Error);
    }
    SECTION("a child that cannot be loaded is reported and the parent still loads") {
        std::filesystem::remove(root.path / "Prototypes/Props/crate.e4p");
        const content::PrototypeTree bare = content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p");
        REQUIRE(bare.root.model.triangles.size() == 6);
        REQUIRE(bare.children.empty());
        REQUIRE(bare.unloaded_children.size() == 2);
        REQUIRE(bare.unloaded_children[0] == "mod:Prototypes/Props/cart.e4p: Wheels child 'mod:Prototypes/Props/crate.e4p' not found (tried Prototypes/Props/crate.e4p in root 0)");
        REQUIRE_THAT(bare.unloaded_children[1], ContainsSubstring("mod:Prototypes/Props/cart.e4p: Doors child "));
    }
    SECTION("a child whose model is missing names the parent, the child and the model") {
        root.write("Prototypes/Props/crate.e4p", crate_prototype(u"mod:Models/Props/lid.v3o").data);
        const content::PrototypeTree bare = content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p");
        REQUIRE(bare.unloaded_children.size() == 2);
        REQUIRE_THAT(bare.unloaded_children[0], ContainsSubstring("mod:Prototypes/Props/cart.e4p: Wheels child mod:Prototypes/Props/crate.e4p: "
                                                                  "'mod:Models/Props/lid.v3o' not found (tried "));
    }
    SECTION("a skeletal model loads with the animation file beside it, if there is one") {
        root.write("Models/Props/crate.v3o", bytes_of(arm_text));
        const content::PrototypeTree bare = content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p");
        REQUIRE(bare.children.size() == 2);
        REQUIRE(!bare.root.animations);
        root.write("Models/Props/crate.vmo", arm_vmo().data);
        const content::PrototypeTree skeletal = content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p");
        REQUIRE(skeletal.unloaded_children.empty());
        REQUIRE(skeletal.root.animations->animations.size() == 2);
        REQUIRE(skeletal.children[1].assets.animations->bones.size() == 2);
        root.write("Models/Props/crate.vmo", bytes_of("VMOT"));
        REQUIRE_THROWS_WITH(content::load_prototype_tree(roots, "mod:Prototypes/Props/cart.e4p"),
                            ContainsSubstring("mod:Prototypes/Props/cart.e4p: mod:Models/Props/crate.vmo in root 0: VMO offset 4: file ends inside a value"));
    }
}

TEST_CASE("A block-compressed image lists the mip levels its file holds") {
    const std::vector<std::byte> good = dds_image().data;
    const content::DdsImage image = content::read_dds(good);
    REQUIRE(image.info.four_cc == "DXT1");
    REQUIRE(image.levels.size() == 4);
    REQUIRE(image.levels[0].offset == 128);
    REQUIRE(image.levels[0].size == 32);
    REQUIRE(image.levels[1].width == 4);
    REQUIRE(image.levels[1].size == 8);
    REQUIRE(image.levels[3].width == 1);
    REQUIRE(image.levels[3].offset + image.levels[3].size == good.size());

    REQUIRE(content::read_dds(std::span(good).first(128 + 32 + 8 + 4)).levels.size() == 2);
    REQUIRE_THROWS_WITH(content::read_dds(std::span(good).first(128 + 31)), ContainsSubstring("ends inside its first level"));
    REQUIRE_THROWS_WITH(content::read_dds(dds_image("ATI2").data), ContainsSubstring("'ATI2' is not supported"));
    Bytes wide_blocks = dds_image("DXT5");
    wide_blocks.data.resize(128 + 64 + 16 + 16 + 16);
    REQUIRE(content::read_dds(wide_blocks.data).levels.size() == 4);
    REQUIRE(content::read_dds(wide_blocks.data).levels[0].size == 64);

    // Mods store some images in the packed container. The viewer reads their levels from the payload.
    const Bytes container = packed(as_text(good));
    REQUIRE(content::is_packed(container.data));
    REQUIRE(!content::is_packed(good));
    const std::vector<std::byte> payload = content::inflate_packed(container.data);
    REQUIRE(payload == good);
    REQUIRE(content::read_dds(payload).levels.size() == 4);
}

TEST_CASE("An uncompressed image reads as red, green, blue and alpha, with or without alpha stored") {
    // Two pixels: blue, green, red and alpha bytes in that order, as the masks say.
    const auto image = [](std::uint32_t bits, std::uint32_t flags, std::uint32_t alpha_mask) {
        Bytes file;
        file.raw("DDS ").u32(124).u32(0x100F).u32(1).u32(2);
        while (file.data.size() < 76) file.u32(0);
        file.u32(32).u32(flags).u32(0).u32(bits).u32(0xFF0000).u32(0xFF00).u32(0xFF).u32(alpha_mask);
        while (file.data.size() < 128) file.u32(0);
        for (const std::uint8_t byte : {10, 20, 30, 40, 50, 60, 70, 80}) {
            if (bits == 32 || byte % 40 != 0) file.u8(byte);
        }
        return file;
    };
    const Bytes with_alpha = image(32, 0x41, 0xFF000000);
    const content::DdsImage read = content::read_dds(with_alpha.data);
    REQUIRE(read.info.four_cc.empty());
    REQUIRE(read.info.pixel_bytes == 4);
    REQUIRE(read.levels.size() == 1);
    REQUIRE(read.levels[0].size == 8);
    REQUIRE(content::read_dds_rgba(with_alpha.data, read, 0) == std::vector<std::uint8_t>{30, 20, 10, 40, 70, 60, 50, 80});
    REQUIRE(content::read_dds_alpha(with_alpha.data, read) == std::vector<std::uint8_t>{40, 80});

    const Bytes opaque = image(24, 0x40, 0);
    const content::DdsImage three = content::read_dds(opaque.data);
    REQUIRE(three.levels[0].size == 6);
    REQUIRE(content::read_dds_rgba(opaque.data, three, 0) == std::vector<std::uint8_t>{30, 20, 10, 255, 70, 60, 50, 255});
    REQUIRE(content::read_dds_alpha(opaque.data, three) == std::vector<std::uint8_t>{255, 255});

    REQUIRE_THROWS_WITH(content::read_dds(std::span(with_alpha.data).first(128 + 7)), ContainsSubstring("ends inside its first level"));
    REQUIRE_THROWS_WITH(content::read_dds(image(16, 0x41, 0xF000).data), ContainsSubstring("of 16 bits is not supported"));
    REQUIRE_THROWS_WITH(content::read_dds(image(32, 0x40, 0).data), ContainsSubstring("of 32 bits is not supported"));
}

namespace {
// A JPEG image written for these tests: 16 by 16 pixels in four blocks of 8 by 8, each of one
// level per component, so that each block holds only its first coefficient, 8 times the level
// less 128. The quantization table is all ones. Its Huffman tables code that coefficient's
// difference category in four bits, the end of a block as 00 and, for progressive scans, a run
// of 4 or more blocks without coefficients as 01. A progressive image sends the first
// coefficients in one scan and then each component's empty rest as one such run.
Bytes jpeg_image(std::size_t components, bool progressive) {
    constexpr std::array<std::array<int, 4>, 3> levels{{{128, 136, 120, 144}, {128, 132, 124, 128}, {128, 124, 132, 128}}};
    Bytes file;
    const auto marker = [&](std::uint8_t code, std::size_t length) { file.u8(0xFF).u8(code).u8(static_cast<std::uint8_t>(length >> 8)).u8(static_cast<std::uint8_t>(length)); };
    file.u8(0xFF).u8(0xD8);
    marker(0xDB, 67);
    file.u8(0).raw(std::string(64, '\x01'));
    marker(progressive ? 0xC2 : 0xC0, 8 + 3 * components);
    file.u8(8).u8(0).u8(16).u8(0).u8(16).u8(static_cast<std::uint8_t>(components));
    for (std::size_t c = 0; c < components; ++c) file.u8(static_cast<std::uint8_t>(c + 1)).u8(0x11).u8(0);
    marker(0xC4, 2 + 17 + 12 + 17 + 2);
    file.u8(0x00);
    for (int length = 1; length <= 16; ++length) file.u8(length == 4 ? 12 : 0);
    for (std::uint8_t category = 0; category < 12; ++category) file.u8(category);
    file.u8(0x10);
    for (int length = 1; length <= 16; ++length) file.u8(length == 2 ? 2 : 0);
    file.u8(0x00).u8(0x20);

    // Entropy-coded bits, most significant first, with a zero after each 0xFF byte.
    std::uint32_t pending = 0;
    int count = 0;
    const auto put = [&](std::uint32_t bits, int length) {
        for (int i = length - 1; i >= 0; --i) {
            pending = pending << 1 | ((bits >> i) & 1);
            if (++count < 8) continue;
            file.u8(static_cast<std::uint8_t>(pending));
            if (pending == 0xFF) file.u8(0);
            pending = 0;
            count = 0;
        }
    };
    const auto finish = [&] {
        while (count != 0) put(1, 1);
    };
    const auto scan = [&](std::size_t first, std::size_t count_of, std::uint8_t start, std::uint8_t end) {
        marker(0xDA, 6 + 2 * count_of);
        file.u8(static_cast<std::uint8_t>(count_of));
        for (std::size_t c = first; c < first + count_of; ++c) file.u8(static_cast<std::uint8_t>(c + 1)).u8(0);
        file.u8(start).u8(end).u8(0);
    };
    std::array<int, 3> previous{};
    scan(0, components, 0, progressive ? 0 : 63);
    for (std::size_t block = 0; block < 4; ++block) {
        for (std::size_t c = 0; c < components; ++c) {
            const int value = 8 * (levels[c][block] - 128), difference = value - previous[c];
            previous[c] = value;
            int category = 0;
            for (int magnitude = difference < 0 ? -difference : difference; magnitude != 0; magnitude >>= 1) ++category;
            put(static_cast<std::uint32_t>(category), 4);
            put(static_cast<std::uint32_t>(difference >= 0 ? difference : difference + (1 << category) - 1), category);
            if (!progressive) put(0, 2);
        }
    }
    finish();
    if (progressive) {
        for (std::size_t c = 0; c < components; ++c) {
            scan(c, 1, 1, 63);
            put(1, 2);
            put(0, 2);
            finish();
        }
    }
    file.u8(0xFF).u8(0xD9);
    return file;
}
}

TEST_CASE("An authored JPEG decodes to the levels it was written with, baseline or progressive") {
    for (const bool progressive : {false, true}) {
        INFO("progressive " << progressive);
        const content::JpegImage grey = content::read_jpeg(jpeg_image(1, progressive).data);
        REQUIRE((grey.width == 16 && grey.height == 16));
        // The first pixel of each block, in block order.
        const auto pixel = [](const content::JpegImage& image, std::size_t block) {
            const std::size_t at = ((block / 2) * 8 * image.width + (block % 2) * 8) * 4;
            return std::array{image.pixels[at], image.pixels[at + 1], image.pixels[at + 2], image.pixels[at + 3]};
        };
        REQUIRE(pixel(grey, 0) == std::array<std::uint8_t, 4>{128, 128, 128, 255});
        REQUIRE(pixel(grey, 1) == std::array<std::uint8_t, 4>{136, 136, 136, 255});
        REQUIRE(pixel(grey, 2) == std::array<std::uint8_t, 4>{120, 120, 120, 255});
        REQUIRE(pixel(grey, 3) == std::array<std::uint8_t, 4>{144, 144, 144, 255});
        const content::JpegImage colour = content::read_jpeg(jpeg_image(3, progressive).data);
        REQUIRE(pixel(colour, 0) == std::array<std::uint8_t, 4>{128, 128, 128, 255});
        REQUIRE(pixel(colour, 1) == std::array<std::uint8_t, 4>{130, 137, 143, 255});
        REQUIRE(pixel(colour, 2) == std::array<std::uint8_t, 4>{126, 119, 113, 255});
    }
}

TEST_CASE("A JPEG may not decode to more than 1,032 times its size") {
    // The same image claiming 16384 by 16384 pixels. stb_image would size its buffers for all of
    // them before reading one, and take the missing data for zeros.
    for (const bool progressive : {false, true}) {
        std::vector<std::byte> claimed = jpeg_image(3, progressive).data;
        const auto sof = std::ranges::search(claimed, std::array{std::byte{0xFF}, std::byte{progressive ? std::uint8_t{0xC2} : std::uint8_t{0xC0}}});
        REQUIRE(!sof.empty());
        const auto at = static_cast<std::size_t>(sof.begin() - claimed.begin());
        // The height and width follow the marker, its length and the sample precision.
        for (const std::size_t offset : {5u, 7u}) {
            claimed[at + offset] = std::byte{0x40};
            claimed[at + offset + 1] = std::byte{0};
        }
        std::string message;
        const std::size_t held = peak_heap([&] { message = error_from([&] { content::read_jpeg(claimed); }); });
        REQUIRE_THAT(message, ContainsSubstring("JPEG of 16384 by 16384 pixels in " + std::to_string(claimed.size()) + " bytes would decode to more than 1,032 times its size"));
        REQUIRE(held < 65536);
    }
}

TEST_CASE("A JPEG image is told by how it starts, and one that does not decode is an error") {
    Bytes file;
    for (const std::uint8_t byte : {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10}) file.u8(byte);
    REQUIRE(content::is_jpeg(file.data));
    REQUIRE(!content::is_jpeg(std::span(file.data).first(2)));
    REQUIRE(!content::is_jpeg(dds_image().data));
    REQUIRE_THROWS_WITH(content::read_jpeg(file.data), ContainsSubstring("JPEG image does not decode"));
}

TEST_CASE("Block-compressed alpha decodes texel by texel") {
    const auto alpha_of = [](const Bytes& file) { return content::read_dds_alpha(file.data, content::read_dds(file.data)); };

    SECTION("DXT1 is transparent only at the fourth entry of a three-colour block") {
        // Two blocks side by side, every texel of the first and two of the second taking entry 3.
        Bytes file = dds_header(8, 4, "DXT1");
        file.u16(0xFFFF).u16(0x0000).u32(0xFFFFFFFF);
        file.u16(0x0000).u16(0xFFFF).u32(0x0000000F);
        std::vector<std::uint8_t> expected(32, 255);
        expected[4] = expected[5] = 0;
        REQUIRE(alpha_of(file) == expected);
    }
    SECTION("DXT3 stores four bits a texel, low bits first") {
        Bytes file = dds_header(4, 4, "DXT3");
        for (const std::uint8_t pair : {0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE}) file.u8(pair);
        file.u32(0).u32(0);
        std::vector<std::uint8_t> expected;
        for (std::uint8_t k = 0; k < 16; ++k) expected.push_back(static_cast<std::uint8_t>(k * 17));
        REQUIRE(alpha_of(file) == expected);
    }
    SECTION("DXT5 interpolates six values between its ends, or four plus 0 and 255") {
        // Texel k of each block takes palette entry k modulo 8.
        Bytes file = dds_header(8, 4, "DXT5");
        for (const std::uint8_t a0 : {255, 40}) {
            file.u8(a0).u8(a0 == 255 ? 0 : 200);
            std::uint64_t indices = 0;
            for (std::uint64_t k = 0; k < 16; ++k) indices |= (k % 8) << (3 * k);
            for (int i = 0; i < 6; ++i) file.u8(static_cast<std::uint8_t>(indices >> (8 * i)));
            file.u32(0).u32(0);
        }
        const std::array<std::uint8_t, 8> six_between{255, 0, 218, 182, 145, 109, 72, 36}, four_between{40, 200, 72, 104, 136, 168, 0, 255};
        const std::vector<std::uint8_t> alpha = alpha_of(file);
        REQUIRE(alpha.size() == 32);
        for (std::size_t k = 0; k < 16; ++k) {
            const std::size_t row = k / 4 * 8, column = k % 4;
            REQUIRE(alpha[row + column] == six_between[k % 8]);
            REQUIRE(alpha[row + 4 + column] == four_between[k % 8]);
        }
    }
    SECTION("an image smaller than its block keeps only its own texels") {
        Bytes file = dds_header(2, 2, "DXT1");
        file.u16(0x0000).u16(0xFFFF).u32(0x00000C00);  // Texel 5, the second of the second row, takes entry 3.
        REQUIRE(alpha_of(file) == std::vector<std::uint8_t>{255, 255, 255, 0});
    }
}

TEST_CASE("A surface's material comes from its SRF values, its texture's alpha and its prototype") {
    // The authored pyramid with its surface record replaced. Values from 517 on are given.
    const auto surface = [](std::string_view values, bool one_fewer = false) {
        std::string text(pyramid_text);
        const std::size_t start = text.find("SRF, "), end = text.find("\r\n", start);
        text.replace(start, end - start, "SRF, skin, 0, 0, 0, skin.dds, 517, " + std::string(values));
        return content::read_v3o(bytes_of(one_fewer ? without_last_value(text, "SRF") : text)).surfaces.at(0);
    };
    const content::V3oSurface plain = surface("0, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0");
    const content::V3oSurface alpha = surface("2, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0");
    const content::E4pFile prototype;
    content::E4pFile reflecting, not_reflecting;
    reflecting.root.attributes.push_back({"AlphaReflection", 1});
    not_reflecting.root.attributes.push_back({"AlphaReflection", 0});
    const scene::TextureAlpha glass{.transparent = 0.3f, .partial = 0.5f}, leaves{.transparent = 0.4f, .partial = 0.05f}, solid{};
    const auto blend = [](const content::V3oSurface& s, const scene::TextureAlpha& t, const content::E4pFile& p) { return scene::surface_material(s, t, p).blend; };

    REQUIRE(blend(plain, glass, prototype) == scene::Blend::opaque);
    REQUIRE(blend(alpha, glass, prototype) == scene::Blend::alpha_blend);
    REQUIRE(blend(alpha, leaves, prototype) == scene::Blend::alpha_test);
    REQUIRE(blend(alpha, solid, prototype) == scene::Blend::opaque);
    REQUIRE(blend(alpha, {.transparent = 0, .partial = 0.125f}, prototype) == scene::Blend::alpha_blend);
    REQUIRE(blend(alpha, {.transparent = 0, .partial = 0.12f}, prototype) == scene::Blend::opaque);
    REQUIRE(blend(alpha, glass, reflecting) == scene::Blend::opaque);
    REQUIRE(blend(alpha, glass, not_reflecting) == scene::Blend::alpha_blend);
    REQUIRE(blend(surface("1, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0"), glass, prototype) == scene::Blend::opaque);
    REQUIRE(blend(surface(", 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0"), glass, prototype) == scene::Blend::opaque);
    // DXT1 texels stored as transparent are cut out whatever the record and prototype say.
    const scene::TextureAlpha clear_dxt1{.transparent = 1, .partial = 0, .one_bit = true}, solid_dxt1{.transparent = 0, .partial = 0, .one_bit = true};
    REQUIRE(blend(plain, clear_dxt1, prototype) == scene::Blend::alpha_test);
    REQUIRE(blend(alpha, clear_dxt1, reflecting) == scene::Blend::alpha_test);
    REQUIRE(blend(alpha, solid_dxt1, prototype) == scene::Blend::opaque);

    REQUIRE(!scene::surface_material(alpha, glass, prototype).two_sided);
    REQUIRE(scene::surface_material(surface("2, 0, 0, , 0, 1, 0, 76, 76, 76, 0, 0"), glass, prototype).two_sided);
    REQUIRE(scene::surface_material(surface("0, 0, 0, , 0, 1, 0, 76, 76, 76, 0, 0"), glass, reflecting).two_sided);
    // Some mod tools write one value fewer; both values keep their places.
    const content::V3oSurface short_record = surface("2, 0, 0, , 0, 1, 0, 76, 76, 76, 0, 0", true);
    REQUIRE(short_record.fields.size() == 17);
    REQUIRE(scene::surface_material(short_record, glass, prototype).blend == scene::Blend::alpha_blend);
    REQUIRE(scene::surface_material(short_record, glass, prototype).two_sided);
}

TEST_CASE("A texture's alpha is measured as the shares cut out and partly transparent") {
    const std::vector<std::uint8_t> alpha{0, 63, 64, 127, 128, 191, 192, 255};
    const scene::TextureAlpha measured = scene::measure_alpha(alpha);
    REQUIRE(measured.transparent == 0.5f);
    REQUIRE(measured.partial == 0.5f);
    REQUIRE(scene::measure_alpha(std::vector<std::uint8_t>(4, 255)).transparent == 0);
    REQUIRE(scene::measure_alpha({}).partial == 0);
}

namespace {
// Three upright squares one behind another along X: a pane at x = 2, a wall at x = 0 and a pane
// at x = -2. All three name the same texture, so only the SRF value tells the wall from the
// panes. The far pane's triangles come first in the file.
constexpr std::string_view panes_text =
    "[VNUM=1.43]\r\n"
    "[NUMSURFACES=3]\r\n"
    "[NUMVERTICES=12]\r\n"
    "[NUMBLENDVERTS=0]\r\n"
    "[NUMPOLYGONS=6]\r\n"
    "[NUMBONES=0]\r\n"
    "SRF, near_pane, 0, 0, 0, glass.dds, 517, 2, 0, 0, , 0, 1, 0, 0, 0, 0, 0, 0\r\n"
    "SRF, wall, 0, 0, 0, glass.dds, 517, 0, 0, 0, , 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "SRF, far_pane, 0, 0, 0, glass.dds, 517, 2, 0, 0, , 0, 1, 0, 0, 0, 0, 0, 0\r\n"
    "D, 200, -100, 0, 256, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "D, 200, 100, 0, 256, 0, 0, 1024, 0, 0, 0, 0, 0\r\n"
    "D, 200, 100, 200, 256, 0, 0, 1024, 1024, 0, 0, 0, 0\r\n"
    "D, 200, -100, 200, 256, 0, 0, 0, 1024, 0, 0, 0, 0\r\n"
    "D, 0, -100, 0, 256, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "D, 0, 100, 0, 256, 0, 0, 1024, 0, 0, 0, 0, 0\r\n"
    "D, 0, 100, 200, 256, 0, 0, 1024, 1024, 0, 0, 0, 0\r\n"
    "D, 0, -100, 200, 256, 0, 0, 0, 1024, 0, 0, 0, 0\r\n"
    "D, -200, -100, 0, 256, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "D, -200, 100, 0, 256, 0, 0, 1024, 0, 0, 0, 0, 0\r\n"
    "D, -200, 100, 200, 256, 0, 0, 1024, 1024, 0, 0, 0, 0\r\n"
    "D, -200, -100, 200, 256, 0, 0, 0, 1024, 0, 0, 0, 0\r\n"
    "P, 3, 9, 10, 11, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 9, 11, 12, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 5, 6, 7, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 5, 7, 8, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 1, 2, 3, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
    "P, 3, 1, 3, 4, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n";
}

TEST_CASE("Blended surfaces draw after opaque ones, from the farthest to the nearest") {
    const content::V3oModel model = content::read_v3o(bytes_of(panes_text));
    const scene::Mesh mesh = scene::build_mesh(model);
    REQUIRE(mesh.groups.size() == 3);
    const scene::TextureAlpha glass{.transparent = 0, .partial = 1};
    std::vector<scene::DrawKey> draws;
    for (const scene::MeshGroup& group : mesh.groups) {
        draws.push_back({.blend = scene::surface_material(model.surfaces[group.surface], glass, {}).blend, .centre = scene::group_centre(mesh, group)});
    }
    REQUIRE(draws[0].blend == scene::Blend::alpha_blend);
    REQUIRE(draws[1].blend == scene::Blend::opaque);
    REQUIRE(draws[2].blend == scene::Blend::alpha_blend);
    REQUIRE(draws[0].centre == scene::Vec3{2, 0, 1});
    REQUIRE(draws[2].centre == scene::Vec3{-2, 0, 1});

    // The wall comes first from either side, then the pane behind it, then the pane in front.
    REQUIRE(scene::draw_order(draws, {10, 0, 1}) == std::vector<std::uint32_t>{1, 2, 0});
    REQUIRE(scene::draw_order(draws, {-10, 0, 1}) == std::vector<std::uint32_t>{1, 0, 2});

    // Opaque and cut-out draws keep the order given, ahead of every blended draw.
    const std::vector<scene::DrawKey> mixed{{.blend = scene::Blend::alpha_blend, .centre = {0, 0, 0}},
                                            {.blend = scene::Blend::alpha_test, .centre = {5, 0, 0}},
                                            {.blend = scene::Blend::alpha_blend, .centre = {9, 0, 0}},
                                            {.blend = scene::Blend::opaque, .centre = {1, 0, 0}}};
    REQUIRE(scene::draw_order(mixed, {10, 0, 0}) == std::vector<std::uint32_t>{1, 3, 0, 2});

    // Additive draws, such as coronas and fire, sort among the blended ones by distance alone.
    std::vector<scene::DrawKey> lit = draws;
    lit.push_back({.blend = scene::Blend::additive, .centre = {0, 0, 1.5f}});
    lit.push_back({.blend = scene::Blend::additive, .centre = {3, 0, 1}});
    REQUIRE(scene::draw_order(lit, {10, 0, 1}) == std::vector<std::uint32_t>{1, 2, 3, 0, 4});
    REQUIRE(scene::draw_order(lit, {-10, 0, 1}) == std::vector<std::uint32_t>{1, 4, 0, 3, 2});
}

namespace {
// A prototype with three lights: a flashing blue light with a corona and a lit lens, a steady
// night light whose only lit polygon sits outside its disabled polydata, and a dark light with a lit
// polygon, given as the arguments say for rejection tests.
Bytes beacon_prototype(std::int32_t third_type = 1, std::u16string_view third_offset = u"0,0,0") {
    Bytes file;
    file.text(u"mod:Prototypes/Props/beacon.e4p").u32(1);
    file.open(u"Prototype", 1);
    file.open(u"lights", 3);
    const auto light = [&](std::uint32_t children, std::int32_t type, std::int32_t vis, float frequency, float offset, std::int32_t corona,
                           std::u16string_view texture, float size, std::u16string_view position, std::int32_t dark = 0) {
        file.open(u"light", children);
        // Points first, as the installed files store them; they place the light map, which is not read.
        file.open(u"points", 1).open(u"point", 0).u32(3).real(u"x", -100).real(u"y", -100).real(u"z", 0).u32(0);
        return [=, &file] {
            file.u32(10).integer(u"darklight", dark).integer(u"lighttype", type).integer(u"lightvis", vis).real(u"flashfreq", frequency).real(u"flashoffs", offset);
            file.integer(u"corona", corona).string(u"coronatex", texture).real(u"coronasize", size).string(u"offset", position).integer(u"billboard", 0);
        };
    };
    const auto lit = [&](std::uint32_t points, std::int32_t colour, float x) {
        file.open(u"litpolygon", points);
        for (std::uint32_t i = 0; i < points; ++i) file.open(u"point", 0).u32(3).real(u"x", x).real(u"y", static_cast<float>(i)).real(u"z", static_cast<float>(i % 2));
        file.u32(3).integer(u"litpolycolor", colour).integer(u"textured", 0).string(u"texture", u"rectangle2.tga");
    };
    const auto blue = light(2, 2, 0, 2.0f, 0.25f, 1, u"glow_a.tga", 30, u"10, -5.5, 120");
    file.open(u"polydata", 1);
    lit(4, static_cast<std::int32_t>(0xFF0A238Cu), 10);
    file.u32(1).integer(u"polygon", 1);
    blue();
    const auto lamp = light(3, 0, 1, 0, 0, 0, u"glow_b.tga", 128, u"0, 0, 300");
    file.open(u"polydata", 1);
    lit(4, -1, 0);
    file.u32(1).integer(u"polygon", 0);
    lit(3, static_cast<std::int32_t>(0xFFFFFF00u), -1);
    lamp();
    const auto third = light(2, third_type, 0, 0, 0, 1, u"glow_b.tga", 8, third_offset, 1);
    lit(4, -1, 0);
    third();
    file.u32(0);  // attributes of "lights"
    file.u32(1).string(u"ModelName", u"mod:Models/Props/crate.v3o");
    return file;
}
}

TEST_CASE("A prototype's lights read back with their type, flashing, corona and lit polygons") {
    const std::vector<content::PrototypeLight> lights = content::read_lights(content::read_e4p(beacon_prototype().data));
    REQUIRE(lights.size() == 3);
    const content::PrototypeLight& blue = lights[0];
    REQUIRE(blue.type == content::LightType::blue);
    REQUIRE(!blue.night_only);
    REQUIRE(blue.flash_frequency == 2.0f);
    REQUIRE(blue.flash_offset == 0.25f);
    REQUIRE(blue.corona);
    REQUIRE(blue.corona_texture == "glow_a.tga");
    REQUIRE(blue.corona_size == 30);
    REQUIRE(blue.position == std::array<float, 3>{10, -5.5f, 120});
    REQUIRE(blue.lit_polygons.size() == 1);
    REQUIRE(blue.lit_polygons[0].colour == 0xFF0A238Cu);
    REQUIRE(blue.lit_polygons[0].points.size() == 4);
    REQUIRE(blue.lit_polygons[0].points[3] == std::array<float, 3>{10, 3, 1});

    const content::PrototypeLight& lamp = lights[1];
    REQUIRE(lamp.type == content::LightType::fixed);
    REQUIRE(lamp.night_only);
    REQUIRE(!lamp.corona);
    REQUIRE(lamp.position == std::array<float, 3>{0, 0, 300});
    // The polydata with polygon 0 is off; the lit polygon beside it is read.
    REQUIRE(lamp.lit_polygons.size() == 1);
    REQUIRE(lamp.lit_polygons[0].colour == 0xFFFFFF00u);
    REQUIRE(lamp.lit_polygons[0].points.size() == 3);
    REQUIRE(lights[2].type == content::LightType::rear);
    REQUIRE(lights[2].position == std::array<float, 3>{0, 0, 0});
    REQUIRE(lights[2].lit_polygons.empty());

    REQUIRE_THROWS_WITH(content::read_lights(content::read_e4p(beacon_prototype(10).data)), ContainsSubstring("light 3 has lighttype 10"));
    REQUIRE_THROWS_WITH(content::read_lights(content::read_e4p(beacon_prototype(1, u"1, 2").data)), ContainsSubstring("light 3 has no offset"));
    REQUIRE_THROWS_WITH(content::read_lights(content::read_e4p(beacon_prototype(1, u"1, 2, 3, 4").data)), ContainsSubstring("light 3 has no offset"));
    REQUIRE_THROWS_WITH(content::read_lights(content::read_e4p(beacon_prototype(1, u"1, x, 3").data)), ContainsSubstring("light 3 has no offset"));

    SECTION("corona textures are found in Textures/Coronas, the mod's first") {
        const TemporaryRoot root;
        root.write("mod/Prototypes/Props/beacon.e4p", beacon_prototype().data);
        root.write("mod/Models/Props/crate.v3o", bytes_of(pyramid_text));
        root.write("mod/Textures/Coronas/glow_a.tga", bytes_of("mod"));
        root.write("data/Textures/Coronas/glow_a.tga", bytes_of("data"));
        root.write("data/Textures/Coronas/glow_b.tga", bytes_of("data"));
        const std::array roots{root.path / "mod", root.path / "data"};
        const content::PrototypeAssets assets = content::load_prototype(roots, "mod:Prototypes/Props/beacon.e4p");
        REQUIRE(assets.lights.size() == 3);
        REQUIRE(assets.lights[0].corona_file == roots[0] / "Textures/Coronas/glow_a.tga");
        // A light without a corona does not look for its texture.
        REQUIRE(assets.lights[1].corona_file.empty());
        REQUIRE(assets.lights[2].corona_file == roots[1] / "Textures/Coronas/glow_b.tga");
    }
}

TEST_CASE("A light is on when switched and, while flashing, for the first half of each period") {
    content::PrototypeLight light{.type = content::LightType::blue, .night_only = false, .flash_frequency = 2, .flash_offset = 0.25f, .corona = true,
                                  .corona_texture = {}, .corona_file = {}, .corona_size = 1, .position = {}, .lit_polygons = {}};
    const scene::LightSwitches off{}, blue{.night = false, .types = 1u << static_cast<unsigned>(content::LightType::blue)};
    REQUIRE(!scene::light_on(light, off, 0));
    // Two flashes a second, a quarter of a period ahead: on from -0.125 s to 0.125 s, then from 0.375 s.
    REQUIRE(scene::light_on(light, blue, 0));
    REQUIRE(scene::light_on(light, blue, 0.124f));
    REQUIRE(!scene::light_on(light, blue, 0.126f));
    REQUIRE(!scene::light_on(light, blue, 0.374f));
    REQUIRE(scene::light_on(light, blue, 0.376f));
    REQUIRE(scene::light_on(light, blue, 100.1f));
    REQUIRE(!scene::light_on(light, blue, 100.2f));

    // Frequencies under 0.01 are steady, whatever the offset.
    light.flash_frequency = 1e-7f;
    light.flash_offset = 0.75f;
    REQUIRE(scene::light_on(light, blue, 1000));

    // A fixed light needs no switch, but a night light needs night.
    light.type = content::LightType::fixed;
    REQUIRE(scene::light_on(light, off, 0));
    light.night_only = true;
    REQUIRE(!scene::light_on(light, off, 0));
    REQUIRE(scene::light_on(light, {.night = true, .types = 0}, 0));
}

TEST_CASE("A billboard faces the camera and a lit polygon becomes a fan of triangles") {
    std::vector<scene::SpriteVertex> out;
    const scene::Colour white{1, 1, 1, 1};
    // A camera looking along +Y: right is +X and up is +Z.
    scene::add_billboard(out, {10, 20, 30}, 4, 0, {1, 0, 0}, {0, 0, 1}, white);
    REQUIRE(out.size() == 6);
    const auto at = [&](std::size_t i) { return scene::Vec3{out[i].position[0], out[i].position[1], out[i].position[2]}; };
    REQUIRE(at(0) == scene::Vec3{8, 20, 28});
    REQUIRE(at(2) == scene::Vec3{12, 20, 32});
    // The texture's first row is at the top.
    REQUIRE((out[0].uv[0] == 0 && out[0].uv[1] == 1));
    REQUIRE((out[2].uv[0] == 1 && out[2].uv[1] == 0));

    // A quarter turn counter-clockwise takes the bottom-left corner to the bottom right.
    out.clear();
    scene::add_billboard(out, {0, 0, 0}, 2, std::numbers::pi_v<float> / 2, {1, 0, 0}, {0, 0, 1}, white, true);
    REQUIRE(std::abs(at(0)[0] - 1) < 1e-6f);
    REQUIRE(std::abs(at(0)[2] + 1) < 1e-6f);
    REQUIRE(out[0].uv[0] == 1);

    out.clear();
    const std::array<scene::Vec3, 5> pentagon{{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0.5f, 2, 0}, {0, 1, 0}}};
    scene::add_polygon(out, pentagon, {0, 0, 1, 1});
    REQUIRE(out.size() == 9);
    REQUIRE(at(6) == scene::Vec3{0, 0, 0});
    REQUIRE(at(8) == scene::Vec3{0, 1, 0});
    REQUIRE(out[8].colour[2] == 1);
}

namespace {
// A 2 by 2 image: red and green on the bottom row, blue and half-transparent white on top, stored
// bottom row first as TGA does by default.
Bytes tga_image(std::uint8_t type = 2, std::uint8_t bits = 32, std::uint8_t descriptor = 0x08) {
    Bytes file;
    file.u8(3).u8(0).u8(type).raw(std::string(9, '\0')).u16(2).u16(2).u8(bits).u8(descriptor).raw("abc");
    const auto pixel = [&](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        file.u8(b).u8(g).u8(r);
        if (bits == 32) file.u8(a);
    };
    if (type == 2) {
        pixel(255, 0, 0, 255), pixel(0, 255, 0, 255), pixel(0, 0, 255, 255), pixel(255, 255, 255, 128);
    } else {
        // A run of two red pixels, then a raw packet of two.
        file.u8(0x81);
        pixel(255, 0, 0, 255);
        file.u8(0x01);
        pixel(0, 0, 255, 255), pixel(255, 255, 255, 128);
    }
    return file;
}
}

TEST_CASE("A TGA image reads as RGBA rows from the top, plain or run-length encoded") {
    const content::TgaImage plain = content::read_tga(tga_image().data);
    REQUIRE(plain.width == 2);
    REQUIRE(plain.height == 2);
    REQUIRE(plain.pixels == std::vector<std::uint8_t>{0, 0, 255, 255, 255, 255, 255, 128, 255, 0, 0, 255, 0, 255, 0, 255});
    // With bit 5 of the descriptor set, the first stored row is the top one.
    const content::TgaImage top_first = content::read_tga(tga_image(2, 32, 0x28).data);
    REQUIRE(std::vector(top_first.pixels.begin(), top_first.pixels.begin() + 4) == std::vector<std::uint8_t>{255, 0, 0, 255});
    const content::TgaImage packed_rows = content::read_tga(tga_image(10).data);
    REQUIRE(packed_rows.pixels == std::vector<std::uint8_t>{0, 0, 255, 255, 255, 255, 255, 128, 255, 0, 0, 255, 255, 0, 0, 255});
    REQUIRE(content::read_tga(tga_image(10, 24).data).pixels[7] == 255);

    REQUIRE_THROWS_WITH(content::read_tga(tga_image(1).data), ContainsSubstring("image type 1"));
    REQUIRE_THROWS_WITH(content::read_tga(tga_image(2, 16).data), ContainsSubstring("16 bits"));
    Bytes long_run = tga_image(10);
    long_run.data[21] = std::byte{0x84};
    REQUIRE_THROWS_WITH(content::read_tga(long_run.data), ContainsSubstring("past the last pixel"));
    const std::vector<std::byte> whole = tga_image().data;
    for (std::size_t size = 0; size < whole.size(); ++size) REQUIRE_THROWS_AS(content::read_tga(std::span(whole).first(size)), Error);

    // 16385 by 1 pixels in run-length packets of 128 the same: the reader rejects the side before
    // it allocates the pixels, as the viewer would after.
    Bytes wide;
    wide.u8(0).u8(0).u8(10).raw(std::string(9, '\0')).u16(16385).u16(1).u8(24).u8(0x20);
    for (int packet = 0; packet < 129; ++packet) wide.u8(0xFF).u8(1).u8(2).u8(3);
    std::string message;
    const std::size_t held = peak_heap([&] { message = error_from([&] { content::read_tga(wide.data); }); });
    REQUIRE(message == "TGA offset 18: image of 16385 by 1 pixels is larger than 16384 a side");
    REQUIRE(held < 4096);
    wide.data[12] = std::byte{0};
    wide.data[13] = std::byte{0x40};
    REQUIRE(content::read_tga(wide.data).width == 16384);
}

namespace {
// Text as UTF-16 with a byte-order mark, the encoding of every installed emitter file.
Bytes utf16(std::string_view text) {
    Bytes file;
    file.raw("\xFF\xFE");
    for (const char c : text) file.u16(static_cast<unsigned char>(c));
    return file;
}

// Three layers: continuous smoke given by curves, prewarmed, moving along +X at 10 units a
// second; a burst of three sparks given by start and end values, rising and falling; a disabled
// layer; and one of haze, which is not drawn.
constexpr std::string_view puffs_text = R"(<?xml version="1.0" ?>
<effect version="0.1">
    <layer>
        <birthrate value="2.000000" />
        <radius x="0.000000" y="0.000000" z="0.000000" />
        <speed start="99.000000" end="0.000000" variation="0.000000" />
        <direction worldspace="0" x="1.000000" y="0.000000" z="0.000000" vx="0.000000" vy="0.000000" vz="0.000000" />
        <gravity x="0.000000" y="0.000000" z="0.000000" />
        <rotation startspeed="0.500000" startvar="0.000000" endspeed="0.000000" endvar="0.000000" randomStart="0" />
        <size start="1.000000" startvariation="0.000000" end="1.000000" endvariation="0.000000" />
        <lifetime time="1.000000" variation="0.000000" />
        <startcolor r="0" g="0" b="0" a="0" />
        <endcolor r="0" g="0" b="0" a="0" />
        <maxparticles count="40" />
        <blending mode="1" />
        <TexName TexName="mod:Emitters/puff.dds" />
        <Type Type="1" />
        <Enabled Enabled="1" />
        <delay time="0.000000" />
        <fullinit />
        <center x="0.000000" y="0.000000" z="5.000000" />
        <colorRed numValues="2" scale="255.000000" v0="1.000000" v1="0.500000" />
        <colorGreen numValues="1" scale="255.000000" v0="1.000000" />
        <colorBlue numValues="1" scale="255.000000" v0="1.000000" />
        <colorAlpha numValues="3" scale="255.000000" v0="0.000000" v1="1.000000" v2="0.000000" />
        <newsize numValues="2" scale="10.000000" v0="0.200000" v1="0.400000" />
        <newspeed numValues="1" scale="10.000000" v0="1.000000" />
        <flipTex u="1" v="0" />
    </layer>
    <layer>
        <birthrate value="10" />
        <radius x="2" y="0" z="0" />
        <speed start="4" end="2" variation="0" />
        <direction x="0" y="0" z="1" vx="0" vy="0" vz="0" />
        <gravity x="0" y="0" z="-10" />
        <size start="3" startvariation="0" end="5" endvariation="0" />
        <lifetime time="1" variation="0" />
        <startcolor r="255" g="128" b="0" a="255" />
        <endcolor r="255" g="0" b="0" a="0" />
        <maxparticles count="3" />
        <blending mode="0" />
        <TexName TexName="base:Emitters/spark.dds" />
        <Type Type="0" />
        <Enabled Enabled="1" />
        <delay time="0.5" />
        <center x="0" y="0" z="0" />
    </layer>
    <layer><Enabled Enabled="0" /></layer>
    <layer><Enabled Enabled="1" /><haze enabled="1" /></layer>
</effect>
)";

// A particle effect prototype, as the base game's chimney smoke is.
Bytes puffs_prototype() {
    Bytes file;
    file.text(u"mod:Prototypes/Objects/puffs.e4p").u32(1);
    file.open(u"Prototype", 0).u32(2).integer(u"isparticle", 1).string(u"ModelName", u"puffs");
    return file;
}
}

TEST_CASE("An XML file reads as nested elements with attributes, in UTF-16 or ASCII") {
    const std::string_view text = "<?xml version=\"1.0\" ?>\r\n<a x=\"1\" y=\"two words\">\r\n\t<b/>\n  <c z = \"\"></c>\n</a>\n";
    for (const Bytes& file : {utf16(text), Bytes{std::vector<std::byte>(bytes_of(text).begin(), bytes_of(text).end())}}) {
        const content::XmlElement root = content::read_xml(file.data);
        REQUIRE(root.name == "a");
        REQUIRE(*root.attribute("y") == "two words");
        REQUIRE(root.attribute("z") == nullptr);
        REQUIRE(root.children.size() == 2);
        REQUIRE(root.children[0].name == "b");
        REQUIRE(*root.children[1].attribute("z") == "");
    }
    const auto error = [](std::string_view text) { return error_from([&] { content::read_xml(utf16(text).data); }); };
    REQUIRE_THAT(error("<a>words</a>"), ContainsSubstring("holds text"));
    REQUIRE_THAT(error("<a></b>"), ContainsSubstring("closed by another name"));
    REQUIRE_THAT(error("<a x=\"1></a>"), ContainsSubstring("not closed"));
    // Comments between elements are skipped, also with text above 127 in them, as the freeplay
    // parameter files' German comments have.
    const content::XmlElement commented = content::read_xml(utf16("<!-- h\xF6her --><a>\n<!-- one --><b/><!-- two --></a><!-- end -->").data);
    REQUIRE(commented.children.size() == 1);
    REQUIRE_THAT(error("<a><!-- open </a>"), ContainsSubstring("comment is not closed"));
    REQUIRE_THAT(error("<a><!DOCTYPE a></a>"), ContainsSubstring("declarations"));
    REQUIRE_THAT(error("<a/><b/>"), ContainsSubstring("follows the root"));
    REQUIRE_THAT(error("<a x=\"&amp;\"/>"), ContainsSubstring("markup"));
    REQUIRE_THAT(error("<a x=\"\xE9\"/>"), ContainsSubstring("not ASCII"));
    REQUIRE_THAT(error("<a>\xE9</a>"), ContainsSubstring("holds text"));
    std::string deep;
    for (int i = 0; i < 17; ++i) deep += "<a>";
    REQUIRE_THAT(error(deep), ContainsSubstring("nest deeper"));
}

namespace {
// Written for these tests in the layout of the installed unit files and specs.
constexpr std::string_view truck_unit_text = R"(<unit id="PUMPER">
	<campaign>
		<missions value = "3 7  12">
			<prototype name="mod:Prototypes/Vehicles/pumper.e4p" />
			<price value="900" /><speed value="80" /><space value="3" /><loadspace value="1" /><hidden value="0" />
			<personnel><unit id="HOSEMAN"><defaultcount value="2" /></unit><unit id="MEDIC" /></personnel>
			<equipment><unit id="HOSE" /><unit id="FIRE AXE" /></equipment>
		</missions>
		<missions value="" />
	</campaign>
	<freeplay>
		<missions value="22"><prototype name="mod:Prototypes/Vehicles/pumper.e4p" /><count value="4" /><sendmode value = "2" /><price value="700" /><hidden value="1" /></missions>
	</freeplay>
</unit>)";
constexpr std::string_view hoseman_unit_text = R"(<unit id="HOSEMAN"><campaign><missions value="3"><prototypes>
		<prototype name="mod:Prototypes/Persons/hoseman_up.e4p" level="1"/><prototype name="mod:Prototypes/Persons/hoseman.e4p" alternative="mod:Prototypes/Persons/hosewoman.e4p" level="0"/>
	</prototypes><price value="40" /><space value="1" /></missions></campaign></unit>)";
constexpr std::string_view campaign_text =
    "<campaign><mission name=\"ONE\" index=\"1\" order=\"0\" budget=\"7500\" map=\"mod:Maps/one.e4m\" script=\"mod:Scripts/one.script\" video=\"base:Video/one.mpg\"/>"
    "<mission index = \"23\" map=\"mod:Maps/two.e4m\" transevac=\"1\" final=\"1\" tutorial=\"1\" hasCampaign = \"1\"/></campaign>";
constexpr std::string_view freeplay_base_text = "<freeplaybase><vehicle prototype=\"mod:a.e4p\" count=\"3\" /></freeplaybase>";
constexpr std::string_view start_budget_text =
    "<freeplayparameters>\n\t<!-- comment -->\n\t<BuyFactor value=\"10.0\"/><StartBudget value=\"75000\"/></freeplayparameters>";
}

TEST_CASE("A unit file reads into the missions each block offers the unit in, its prototype, price, seats and crew") {

    const content::Unit unit = content::read_unit(bytes_of(truck_unit_text));
    REQUIRE(unit.id == "PUMPER");
    REQUIRE(unit.campaign.size() == 2);
    REQUIRE(unit.campaign[0].missions == std::vector<std::uint32_t>{3, 7, 12});
    REQUIRE(unit.campaign[0].prototype == "mod:Prototypes/Vehicles/pumper.e4p");
    REQUIRE(unit.campaign[0].price == 900);
    REQUIRE((unit.campaign[0].space == 3 && unit.campaign[0].loadspace == 1 && !unit.campaign[0].hidden));
    REQUIRE(unit.campaign[0].crew == std::vector<std::pair<std::string, std::int32_t>>{{"HOSEMAN", 2}, {"MEDIC", 0}});
    REQUIRE(unit.campaign[0].equipment == std::vector<std::string>{"HOSE", "FIRE AXE"});
    REQUIRE((!unit.campaign[0].to_target_only && unit.freeplay[0].to_target_only));
    REQUIRE(unit.campaign[1].missions.empty());
    REQUIRE(unit.freeplay.size() == 1);
    REQUIRE((unit.freeplay[0].price == 700 && unit.freeplay[0].hidden));


    const content::Unit person = content::read_unit(bytes_of(hoseman_unit_text));
    REQUIRE(person.campaign[0].prototype == "mod:Prototypes/Persons/hoseman.e4p");
    REQUIRE(person.campaign[0].price == 40);

    const auto error = [](std::string_view text) { return error_from([&] { content::read_unit(bytes_of(text)); }); };
    REQUIRE_THAT(error("<units/>"), ContainsSubstring("expected <unit>"));
    REQUIRE_THAT(error("<unit/>"), ContainsSubstring("<unit> has no id"));
    REQUIRE_THAT(error("<unit id=\"A\"><campaign><missions value=\"1 x\"/></campaign></unit>"), ContainsSubstring("mission 'x' is not a whole number"));
    REQUIRE_THAT(error("<unit id=\"A\"><freeplay><missions value=\"22\"><price value=\"1.5\"/></missions></freeplay></unit>"), ContainsSubstring("price '1.5'"));

    const std::vector<content::CampaignMission> campaign = content::read_campaign(bytes_of(campaign_text));
    REQUIRE(campaign.size() == 2);
    REQUIRE((campaign[0].index == 1 && campaign[0].map == "mod:Maps/one.e4m" && campaign[0].budget == 7500));
    REQUIRE((campaign[1].index == 23 && campaign[1].budget == 0));
    REQUIRE((campaign[0].script == "mod:Scripts/one.script" && campaign[0].order == 0 && !campaign[0].final && !campaign[0].tutorial && !campaign[0].has_campaign));
    REQUIRE((campaign[0].video == "base:Video/one.mpg" && campaign[1].video.empty()));
    REQUIRE((campaign[1].script.empty() && !campaign[1].order && campaign[1].final && campaign[1].tutorial && campaign[1].has_campaign));
    REQUIRE(content::read_freeplay_base(bytes_of(freeplay_base_text)) ==
            std::vector<std::pair<std::string, std::int32_t>>{{"mod:a.e4p", 3}});
    REQUIRE(content::read_start_budget(bytes_of(start_budget_text)) == 75000);
    REQUIRE_THAT(error_from([] { content::read_start_budget(bytes_of("<freeplayparameters/>")); }), ContainsSubstring("has no StartBudget"));

    // A person's entry, a vehicle's, one repeated and a piece of equipment, which has no unit.
    const std::map<std::string, content::Portrait> portraits =
        content::read_portraits(bytes_of("<portraits><portrait prototype=\"mod:P/Medic.e4p\" big=\"fem_up\" unit=\"MEDIC\" text=\"MEDICF\"/>"
                                         "<portrait prototype=\"mod:V/pumper.e4p\" text=\"PUMPER\" unit=\"pumper\"/>"
                                         "<portrait prototype=\"mod:p/medic.e4p\" unit=\"OTHER\" text=\"OTHER\"/>"
                                         "<portrait prototype=\"HOSE\" big=\"mod:UI/hose.dds\" text=\"HOSE\"/></portraits>"));
    REQUIRE(portraits.size() == 3);
    REQUIRE((portraits.at("mod:p/medic.e4p").unit == "MEDIC" && portraits.at("mod:p/medic.e4p").text == "MEDICF" && portraits.at("mod:p/medic.e4p").big == "fem_up"));
    REQUIRE((portraits.at("mod:v/pumper.e4p").unit == "pumper" && portraits.at("mod:v/pumper.e4p").big.empty()));
    REQUIRE(portraits.at("hose").unit.empty());
    REQUIRE_THAT(error_from([] { content::read_portraits(bytes_of("<units/>")); }), ContainsSubstring("expected <portraits>"));
}

TEST_CASE("A freeplay parameter file reads into its numeric values and its events' values, in file order") {
    const content::FreeplayParameters parameters = content::read_freeplay_parameters(bytes_of(R"(<freeplayparameters>
	<MinDurationBetweenEvents value = "30.0" />
	<starttime value="7:30"/>
	<Rating><UpperLimitEasy value = "35.0" /></Rating>
	<CheatPenalityScaling value = ""/>
	<ScoreFall value="250"/>
	<events>
		<!-- written for the tests -->
		<EFPEventFall><Enabled value = "1" /><AverageFrequency value = "0.6" /><SupervisorStart value = "ID_SUPERV_EVENT17" /></EFPEventFall>
		<EFPEarthquake><Enabled value = "0" /><AverageNumberOfBurningHouses value = "2" /></EFPEarthquake>
	</events>
</freeplayparameters>)"));
    REQUIRE(parameters.values == content::NamedValues{{"MinDurationBetweenEvents", 30.0}, {"ScoreFall", 250.0}});
    REQUIRE(parameters.events.size() == 2);
    REQUIRE(parameters.events[0].name == "EFPEventFall");
    REQUIRE(parameters.events[0].values == content::NamedValues{{"Enabled", 1.0}, {"AverageFrequency", 0.6}});
    REQUIRE(parameters.events[1].values == content::NamedValues{{"Enabled", 0.0}, {"AverageNumberOfBurningHouses", 2.0}});
    REQUIRE(content::value_named(parameters.values, "ScoreFall") == 250.0);
    REQUIRE_FALSE(content::value_named(parameters.values, "starttime"));
    REQUIRE_THAT(error_from([] { content::read_freeplay_parameters(bytes_of("<campaign/>")); }), ContainsSubstring("expected <freeplayparameters>"));
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("Data's endless freeplay parameters time and weigh 31 events, and freeplayparameters.xml scores them") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::filesystem::path specs = std::filesystem::path(data_directory) / "Specs";
    const content::FreeplayParameters endless = content::read_freeplay_parameters(content::read_file(specs / "fp_params_endless.xml"));
    REQUIRE(content::value_named(endless.values, "MinDurationBetweenEvents") == 30.0);
    REQUIRE(content::value_named(endless.values, "InitialEventWaitDuration") == 5.0);
    REQUIRE(content::value_named(endless.values, "InitialEventFrequencyBoost") == 100000.0);
    REQUIRE(content::value_named(endless.values, "GlobalEventFrequencyFactor") == 1.0);
    REQUIRE(content::value_named(endless.values, "StartBudget") == 75000.0);
    REQUIRE(content::value_named(endless.values, "MaxBudget") == 160000.0);
    REQUIRE(content::value_named(endless.values, "Earnings") == 30000.0);
    REQUIRE(endless.events.size() == 31);
    REQUIRE(endless.events[0].name == "EFPEventFall");
    REQUIRE(content::value_named(endless.events[0].values, "AverageFrequency") == 0.6);
    REQUIRE(endless.events[7].name == "EFPRandomFire");
    REQUIRE(content::value_named(endless.events[7].values, "AverageFrequency") == 5.0);
    REQUIRE(endless.events[8].name == "EFPEventCigarette");
    REQUIRE(content::value_named(endless.events[8].values, "MaxDropDistance") == 10.0);
    REQUIRE(endless.events.back().name == "EFPEarthquake");
    REQUIRE(content::value_named(endless.events.back().values, "AverageNumberOfBurningHouses") == 2.0);
    REQUIRE(content::value_named(endless.events.back().values, "AverageNumberOfInjuredPersons") == 5.0);
    const content::FreeplayParameters base = content::read_freeplay_parameters(content::read_file(specs / "freeplayparameters.xml"));
    REQUIRE(content::value_named(base.values, "ScoreFall") == 250.0);
    REQUIRE(content::value_named(base.values, "ScoreRandomFireNoHouses") == 500.0);
    REQUIRE(content::value_named(base.values, "ScoreEarthquake") == 15000.0);
    REQUIRE(base.events.size() == 45);
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory, and OPENEM4_LA_MOD to
// the Los Angeles Mod's, to run it.
TEST_CASE("The installed unit files and campaign spec read, and LA Mod prices its own units") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const auto count = [](const std::filesystem::path& root) {
        std::map<std::string, std::size_t> kinds;
        std::map<std::string, content::Unit> units;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "Units")) {
            if (entry.path().filename() != "unit.xml") continue;
            const content::Unit unit = content::read_unit(content::read_file(entry.path()));
            ++kinds[std::filesystem::relative(entry.path(), root / "Units").begin()->string()];
            units.emplace(entry.path().parent_path().filename().string(), unit);
        }
        return std::pair(kinds, units);
    };
    const auto [data_kinds, data_units] = count(data_directory);
    REQUIRE(data_kinds == std::map<std::string, std::size_t>{{"Equipment", 8}, {"Personnel", 13}, {"Vehicles", 29}});
    const content::UnitOffer& rtw = data_units.at("020RTW").campaign.at(0);
    REQUIRE(rtw.price == 500);
    REQUIRE(rtw.crew == std::vector<std::pair<std::string, std::int32_t>>{{"DOCTOR", 1}, {"PARAMEDICS", 1}});
    REQUIRE(data_units.at("020RTW").freeplay.at(0).missions.back() == 22);
    const auto [la_kinds, la_units] = count(mod_directory);
    REQUIRE(la_kinds == std::map<std::string, std::size_t>{{"Personnel", 44}, {"Vehicles", 96}});
    // LA Mod empties the base game's units at their paths and adds its own; the manual's prices are these.
    REQUIRE(la_units.at("010NEF").campaign.at(0).missions.empty());
    REQUIRE(la_units.at("070ambulance01").campaign.at(0).price == 600);
    REQUIRE(la_units.at("110fireengine1").campaign.at(0).price == 2000);

    const std::vector<content::CampaignMission> campaign = content::read_campaign(content::read_file(std::filesystem::path(data_directory) / "Specs" / "campaign.xml"));
    REQUIRE(campaign.size() == 24);
    REQUIRE((campaign[0].index == 1 && campaign[0].map == "mod:Maps/m01.e4m" && campaign[0].budget == 7500));
    REQUIRE((campaign[0].order == 0 && campaign[0].script == "mod:Scripts/Game/Mission/1.script" && !campaign[0].has_campaign));
    REQUIRE((campaign[1].index == 2 && campaign[1].order == 1 && campaign[1].has_campaign));
    REQUIRE((campaign[19].index == 20 && campaign[19].final && campaign[20].tutorial && campaign[20].order == 99999));
    REQUIRE(content::read_start_budget(content::read_file(std::filesystem::path(data_directory) / "Specs" / "fp_params_endless.xml")) == 75000);
    REQUIRE(content::read_freeplay_base(content::read_file(std::filesystem::path(data_directory) / "Specs" / "freeplaybase.xml")).size() == 25);
    const auto portraits = [](const std::filesystem::path& root) { return content::read_portraits(content::read_file(root / "Specs" / "portraits.xml")); };
    REQUIRE(portraits(data_directory).at("mod:prototypes/vehicles/ambulance/rtw.e4p").unit == "RTW");
    REQUIRE(portraits(mod_directory).at("mod:prototypes/vehicles/02 la fire department/battalion_chief_vehicle.e4p").unit == "BCV");
}

TEST_CASE("An emitter file reads into layers, from curves or from start and end values") {
    const content::Effect effect = content::read_effect(utf16(puffs_text).data);
    REQUIRE(effect.layers.size() == 2);
    const content::EffectLayer& smoke = effect.layers[0];
    REQUIRE(!smoke.burst);
    REQUIRE(!smoke.additive);
    REQUIRE(smoke.birth_rate == 2);
    REQUIRE(smoke.max_particles == 40);
    REQUIRE(smoke.prewarm);
    REQUIRE(!smoke.world_space);
    REQUIRE(smoke.centre == std::array<float, 3>{0, 0, 5});
    // The curves win over the start and end values they repeat.
    REQUIRE(smoke.speed.values == std::vector<float>{10});
    REQUIRE(smoke.size.values == std::vector<float>{2, 4});
    REQUIRE(smoke.red.values == std::vector<float>{1, 0.5f});
    REQUIRE(smoke.alpha.values == std::vector<float>{0, 1, 0});
    REQUIRE(smoke.rotation_speed == 0.5f);
    REQUIRE(smoke.flip_u);
    REQUIRE(smoke.texture == "mod:Emitters/puff.dds");

    const content::EffectLayer& sparks = effect.layers[1];
    REQUIRE(sparks.burst);
    REQUIRE(sparks.additive);
    REQUIRE(sparks.delay == 0.5f);
    REQUIRE(!sparks.prewarm);
    REQUIRE(sparks.speed.values == std::vector<float>{4, 2});
    REQUIRE(sparks.size.values == std::vector<float>{3, 5});
    REQUIRE(sparks.green.values == std::vector<float>{128.0f / 255, 0});
    REQUIRE(sparks.gravity == std::array<float, 3>{0, 0, -10});
    REQUIRE(!sparks.flip_u);

    const auto error = [](std::string_view from, std::string_view to) {
        std::string text(puffs_text);
        text.replace(text.find(from), from.size(), to);
        return error_from([&] { content::read_effect(utf16(text).data); });
    };
    REQUIRE_THAT(error("<birthrate value=\"2.000000\" />", ""), ContainsSubstring("layer 1 has no birthrate"));
    REQUIRE_THAT(error("count=\"3\"", "count=\"20000\""), ContainsSubstring("layer 2 has maxparticles count outside"));
    REQUIRE_THAT(error("numValues=\"3\"", "numValues=\"0\""), ContainsSubstring("colorAlpha numValues outside"));
    REQUIRE_THAT(error("<Type Type=\"0\" />", "<Type Type=\"2\" />"), ContainsSubstring("Type Type neither 0 nor 1"));
    REQUIRE_THAT(error("time=\"1\" variation", "time=\"-1\" variation"), ContainsSubstring("negative lifetime time"));
    REQUIRE_THROWS_WITH(content::read_effect(utf16("<emitter/>").data), ContainsSubstring("not an effect"));

    REQUIRE(content::effect_logical("funnelsmoke04") == "mod:Emitters/funnelsmoke04.xml");
    REQUIRE(content::effect_logical("mod:/Emitters/explosioncar01.xml") == "mod:/Emitters/explosioncar01.xml");
}

TEST_CASE("A curve is read between its evenly spread values and integrated exactly") {
    const content::EffectCurve curve{{0, 10, 10}};
    REQUIRE(curve.at(0.25f) == 5);
    REQUIRE(curve.at(0.75f) == 10);
    REQUIRE(curve.at(2) == 10);
    REQUIRE(curve.integral(0.25f) == 0.625f);
    REQUIRE(curve.integral(1) == 7.5f);
    REQUIRE(content::EffectCurve{{4}}.integral(0.5f) == 2);
    REQUIRE(content::EffectCurve{}.at(0.5f) == 0);
}

TEST_CASE("A layer's particles at a time follow from the time and seed alone") {
    const content::Effect effect = content::read_effect(utf16(puffs_text).data);
    const content::EffectLayer& smoke = effect.layers[0];

    // Prewarmed, two a second for a second: at 0 the particles born half a second ago and now.
    std::vector<scene::Particle> particles = scene::particles_at(smoke, scene::Mat4{}, 0, 7);
    REQUIRE(particles.size() == 2);
    REQUIRE(particles[0].position == scene::Vec3{5, 0, 5});
    REQUIRE(particles[0].size == 3);
    REQUIRE(particles[0].colour == scene::Colour{0.75f, 1, 1, 1});
    REQUIRE(particles[0].angle == 0.25f);
    REQUIRE(particles[1].position == scene::Vec3{0, 0, 5});
    REQUIRE(particles[1].size == 2);
    REQUIRE(scene::particles_at(smoke, scene::Mat4{}, 10.25f, 7).size() == 2);

    // The effect's placement turns and moves the particles: its +X is the world's +Y.
    const scene::Mat4 turned = scene::placement({100, 0, 0}, {0, -1, 0, 1, 0, 0, 0, 0, 1});
    REQUIRE(scene::particles_at(smoke, turned, 0, 7)[0].position == scene::Vec3{100, 5, 5});
    content::EffectLayer world = smoke;
    world.world_space = true;
    REQUIRE(scene::particles_at(world, turned, 0, 7)[0].position == scene::Vec3{105, 0, 5});

    // A continuous layer holds max_particles: a hundred a second for a second become five.
    content::EffectLayer crowded = smoke;
    crowded.birth_rate = 100;
    crowded.max_particles = 5;
    crowded.prewarm = false;
    REQUIRE(scene::particles_at(crowded, scene::Mat4{}, 10, 7).size() == 5);

    // A burst starts after its delay and stops after max_particles.
    const content::EffectLayer& sparks = effect.layers[1];
    REQUIRE(scene::particles_at(sparks, scene::Mat4{}, 0.4f, 7).empty());
    REQUIRE(scene::particles_at(sparks, scene::Mat4{}, 0.5f, 7).size() == 1);
    particles = scene::particles_at(sparks, scene::Mat4{}, 1.0f, 7);
    REQUIRE(particles.size() == 3);
    // Half a second at a speed falling from 4 to 2 covers 1.75; gravity pulls back 1.25.
    REQUIRE(std::abs(particles[0].position[2] - 0.5f) < 1e-5f);
    REQUIRE(std::abs(particles[0].position[0]) <= 2);
    REQUIRE(scene::particles_at(sparks, scene::Mat4{}, 1.55f, 7).size() == 2);
    REQUIRE(scene::particles_at(sparks, scene::Mat4{}, 100, 7).empty());

    // The same time and seed give the same particles; another seed starts them elsewhere.
    const auto xs = [&](std::uint32_t seed) {
        std::vector<float> result;
        for (const scene::Particle& particle : scene::particles_at(sparks, scene::Mat4{}, 1.0f, seed)) result.push_back(particle.position[0]);
        return result;
    };
    REQUIRE(xs(7) == xs(7));
    REQUIRE(xs(7) != xs(8));
}

TEST_CASE("A particle prototype loads the effect its ModelName names, as a map object or a child") {
    const TemporaryRoot root;
    root.write("mod/Prototypes/Objects/puffs.e4p", puffs_prototype().data);
    root.write("data/Emitters/puffs.xml", utf16(puffs_text).data);
    root.write("mod/Emitters/puff.dds", dds_image("DXT5").data);
    const std::array roots{root.path / "mod", root.path / "data"};
    const content::PrototypeAssets assets = content::load_prototype(roots, "mod:Prototypes/Objects/puffs.e4p");
    REQUIRE(assets.effect);
    REQUIRE(assets.effect->layers.size() == 2);
    REQUIRE(assets.effect_textures.size() == 2);
    REQUIRE(assets.effect_textures[0].file == roots[0] / "Emitters/puff.dds");
    REQUIRE(assets.effect_textures[0].dds->four_cc == "DXT5");
    // base: names look in the last root only, which lacks this one.
    REQUIRE(assets.effect_textures[1].file.empty());
    REQUIRE(assets.model.surfaces.empty());

    // A child that is a particle prototype loads with its parent.
    Bytes chimney;
    chimney.text(u"mod:Prototypes/Props/chimney.e4p").u32(1);
    chimney.open(u"Prototype", 1).open(u"Children", 1).open(u"Child", 0).u32(5).string(u"Filename", u"mod:Prototypes/Objects/puffs.e4p");
    chimney.real(u"PosX", 0).real(u"PosY", 0).real(u"PosZ", 300).string(u"Rotation", u"1 0 0 0 1 0 0 0 1");
    chimney.u32(0);  // attributes of "Children"
    chimney.u32(1).string(u"ModelName", u"mod:Models/Props/crate.v3o");
    root.write("mod/Prototypes/Props/chimney.e4p", chimney.data);
    root.write("mod/Models/Props/crate.v3o", bytes_of(pyramid_text));
    const content::PrototypeTree tree = content::load_prototype_tree(roots, "mod:Prototypes/Props/chimney.e4p");
    REQUIRE(tree.unloaded_children.empty());
    REQUIRE(tree.children.size() == 1);
    REQUIRE(tree.children[0].assets.effect);
    REQUIRE(tree.children[0].position == std::array<float, 3>{0, 0, 300});

    root.write("data/Emitters/puffs.xml", bytes_of("<effect><layer><Enabled Enabled=\"1\" /></layer></effect>"));
    REQUIRE_THROWS_WITH(content::load_prototype(roots, "mod:Prototypes/Objects/puffs.e4p"),
                        ContainsSubstring("mod:Prototypes/Objects/puffs.e4p: mod:Emitters/puffs.xml in root 1: layer 1 has no Type"));
}

namespace {
// Two terrains, spaced as the installed file is, with a space before one equals sign.
constexpr std::string_view terrain_rules_text =
    "<terrains>\r\n"
    "\t<terrain name=\"Shallow Ford\">\r\n"
    "\t\t<car value=\"0.0\" />\r\n"
    "\t\t<boat value =\"1.0\" />\r\n"
    "\t\t<track value=\"0.3\" />\t\t\r\n"
    "\t</terrain>\r\n"
    "\t\r\n"
    "\t<terrain name=\"Open\">\r\n"
    "\t\t<anything value=\"1.0\" />\r\n"
    "\t\t<traffic value=\"0.5\" />\r\n"
    "\t</terrain>\r\n"
    "</terrains>\r\n";
}

TEST_CASE("Terrain rules rate mover classes, and a prototype's TerrainClass selects its class") {
    const std::vector<content::TerrainRule> rules = content::read_terrain_rules(utf16(terrain_rules_text).data);
    const auto factor = [](const content::TerrainRule& rule, content::MoverClass mover) { return rule.factors[static_cast<std::size_t>(mover)]; };
    REQUIRE(rules.size() == 2);
    REQUIRE(rules[0].name == "Shallow Ford");
    REQUIRE(factor(rules[0], content::MoverClass::car) == 0.0f);
    REQUIRE(factor(rules[0], content::MoverClass::boat) == 1.0f);
    REQUIRE(factor(rules[0], content::MoverClass::track) == 0.3f);
    REQUIRE_FALSE(factor(rules[0], content::MoverClass::truck));
    REQUIRE(rules[1].name == "Open");
    REQUIRE(factor(rules[1], content::MoverClass::anything) == 1.0f);
    REQUIRE(factor(rules[1], content::MoverClass::traffic) == 0.5f);
    REQUIRE(std::ranges::count_if(rules[1].factors, [](const std::optional<float>& value) { return value.has_value(); }) == 2);

    const auto error = [](std::string_view text) { return error_from([&] { content::read_terrain_rules(utf16(text).data); }); };
    REQUIRE_THAT(error("<terrain name=\"Road\"/>"), ContainsSubstring("expected <terrains>"));
    REQUIRE_THAT(error("<terrains><rule name=\"Road\"/></terrains>"), ContainsSubstring("terrain 1 is a <rule> element"));
    REQUIRE_THAT(error("<terrains><terrain/></terrains>"), ContainsSubstring("terrain 1 has no name"));
    REQUIRE_THAT(error("<terrains><terrain name=\"Road\"/><terrain name=\"Road\"/></terrains>"), ContainsSubstring("terrain 'Road' is listed twice"));
    REQUIRE_THAT(error("<terrains><terrain name=\"Road\"><hovercraft value=\"1.0\"/></terrain></terrains>"), ContainsSubstring("rates an unknown class 'hovercraft'"));
    REQUIRE_THAT(error("<terrains><terrain name=\"Road\"><car value=\"1\"/><car value=\"1\"/></terrain></terrains>"), ContainsSubstring("rates car twice"));
    for (const std::string_view value : {"1.5", "-1", "fast", ""}) {
        REQUIRE_THAT(error("<terrains><terrain name=\"Road\"><car value=\"" + std::string(value) + "\"/></terrain></terrains>"),
                     ContainsSubstring("terrain 'Road' has no value from 0 to 1 for car"));
    }

    // A prototype carrying only a TerrainClass, as the base game's prototypes all carry one.
    const auto prototype = [](std::int32_t terrain_class) {
        Bytes file;
        file.text(u"mod:Prototypes/Vehicles/Water Craft/barge.e4p").u32(1);
        file.open(u"Prototype", 0).u32(1).integer(u"TerrainClass", terrain_class);
        return content::read_e4p(file.data);
    };
    REQUIRE(content::mover_class(prototype(0)) == content::MoverClass::anything);
    REQUIRE(content::mover_class(prototype(6)) == content::MoverClass::ship);
    REQUIRE(content::mover_class(prototype(10)) == content::MoverClass::squad);
    REQUIRE(content::mover_class(prototype(15)) == content::MoverClass::traffic);
    REQUIRE_THROWS_WITH(content::mover_class(prototype(16)), ContainsSubstring("mod:Prototypes/Vehicles/Water Craft/barge.e4p has TerrainClass 16, not 0 to 15"));
    REQUIRE_THROWS_WITH(content::mover_class(prototype(-1)), ContainsSubstring("has TerrainClass -1, not 0 to 15"));
    Bytes none;
    none.text(u"mod:Prototypes/Props/crate.e4p").u32(1);
    none.open(u"Prototype", 0).u32(0);
    REQUIRE_THROWS_WITH(content::mover_class(content::read_e4p(none.data)), ContainsSubstring("mod:Prototypes/Props/crate.e4p has no integer TerrainClass"));
}

namespace {
// A kiosk whose physics object has two bodies: the first holds a box turned a quarter about z, a
// floor slab, a sphere and a capsule, the second a cube and is moved and turned. Its router
// entries name each geom, the floor with collision 0, and then the entry given, if any.
// With real_numbers, geom classes and the entries' body, geom and collision values are stored as
// floats, which the reader accepts.
Bytes kiosk_prototype(std::optional<std::array<std::int32_t, 3>> extra = {}, std::int32_t third_class = 2, bool sized = true, bool elsewhere = false,
                      bool real_numbers = false) {
    Bytes file;
    const auto whole = [&](std::u16string_view name, std::int32_t value) -> Bytes& {
        return real_numbers ? file.real(name, static_cast<float>(value)) : file.integer(name, value);
    };
    file.text(u"mod:Prototypes/Props/kiosk.e4p").u32(1);
    file.open(u"Prototype", 2);
    file.open(u"PhysicsObject", 2);
    const auto geom = [&](std::int32_t kind, std::array<float, 3> at, float roll, std::initializer_list<std::pair<std::u16string_view, float>> sizes) {
        file.open(u"Geom", 0).u32(static_cast<std::uint32_t>(7 + sizes.size()));
        whole(u"class", kind).real(u"x", at[0]).real(u"y", at[1]).real(u"z", at[2]).real(u"Yaw", 0).real(u"Pitch", 0).real(u"Roll", roll);
        for (const auto& [name, value] : sizes) file.real(name, value);
    };
    const auto body = [&](std::uint32_t geoms, std::array<float, 3> at, std::array<float, 9> rows) {
        file.open(u"RigidBody", geoms);
        return [=, &file] {
            file.u32(12).real(u"x", at[0]).real(u"y", at[1]).real(u"z", at[2]);
            for (std::size_t i = 0; i < 9; ++i) file.real(u"R" + std::u16string(1, static_cast<char16_t>(u'0' + i)), rows[i]);
        };
    };
    const auto first = body(4, {0, 0, 0}, {1, 0, 0, 0, 1, 0, 0, 0, 1});
    if (sized) geom(1, {100, 0, 0}, std::numbers::pi_v<float> / 2, {{u"width", 200.0f}, {u"height", 40.0f}, {u"length", 100.0f}});
    else geom(1, {100, 0, 0}, std::numbers::pi_v<float> / 2, {{u"height", 40.0f}, {u"length", 100.0f}});
    geom(1, {0, 0, -45}, 0, {{u"width", 400.0f}, {u"height", 400.0f}, {u"length", 10.0f}});
    geom(third_class, {0, 100, 0}, 0, {{u"radius", 30.0f}});
    geom(3, {-100, 0, 0}, 0, {{u"radius", 10.0f}, {u"length", 80.0f}});
    first();
    const auto second = body(1, {500, 0, 0}, {0, -1, 0, 1, 0, 0, 0, 0, 1});
    geom(1, {100, 0, 0}, 0, {{u"width", 20.0f}, {u"height", 20.0f}, {u"length", 20.0f}});
    second();
    file.u32(elsewhere ? 4 : 3).real(u"modelTransX", 10).real(u"modelTransY", -20).real(u"modelTransZ", 50);
    if (elsewhere) file.string(u"FileRef", u"mod:Prototypes/Persons/PersonPhysics.e4p");
    const std::vector<std::array<std::int32_t, 3>> entries = [&] {
        std::vector<std::array<std::int32_t, 3>> made{{0, 0, 1}, {0, 1, 0}, {0, 2, 1}, {0, 3, 1}, {1, 0, 1}};
        if (extra) made.push_back(*extra);
        return made;
    }();
    file.open(u"RouterCollisions", static_cast<std::uint32_t>(entries.size()));
    for (const auto& [body_index, geom_index, collision] : entries) {
        file.open(u"Collision", 0).u32(3);
        whole(u"body", body_index);
        whole(u"geom", geom_index);
        whole(u"collision", collision);
    }
    file.u32(0);
    file.u32(0);
    return file;
}
}

TEST_CASE("A prototype's router collisions give the boxes of the physics geoms they name, placed in model space") {
    const std::vector<content::RouterBox> boxes = content::router_boxes(content::read_e4p(kiosk_prototype().data));
    // The floor slab's entry has collision 0.
    REQUIRE(boxes.size() == 4);
    using Catch::Approx;
    const auto near = [](const std::array<float, 3>& a, std::array<float, 3> b) { return a[0] == Approx(b[0]).margin(1e-4) && a[1] == Approx(b[1]).margin(1e-4) && a[2] == Approx(b[2]).margin(1e-4); };
    // Geom position plus modelTrans; width, height and length along x, y and z, halved.
    REQUIRE(near(boxes[0].centre, {110, -20, 50}));
    REQUIRE(boxes[0].half == std::array<float, 3>{100, 20, 50});
    // A quarter turn of Roll about z takes the box's x axis onto the model's y axis.
    const std::array<float, 9>& turn = boxes[0].rotation;
    REQUIRE(near({turn[0], turn[3], turn[6]}, {0, 1, 0}));
    REQUIRE(near({turn[1], turn[4], turn[7]}, {-1, 0, 0}));
    REQUIRE(near({turn[2], turn[5], turn[8]}, {0, 0, 1}));
    // The sphere and the capsule as the boxes around them, the capsule along z, its length from cap to cap.
    REQUIRE(near(boxes[1].centre, {10, 80, 50}));
    REQUIRE(boxes[1].half == std::array<float, 3>{30, 30, 30});
    REQUIRE(near(boxes[2].centre, {-90, -20, 50}));
    REQUIRE(boxes[2].half == std::array<float, 3>{10, 10, 40});
    // The second body moves its cube to (500, 0, 0) and turns it a quarter, rows applied to columns.
    REQUIRE(near(boxes[3].centre, {510, 80, 50}));
    REQUIRE(near({boxes[3].rotation[0], boxes[3].rotation[1], boxes[3].rotation[3]}, {0, -1, 1}));

    // Physics kept in another file, as persons' is, gives none; so does a prototype without physics.
    REQUIRE(content::router_boxes(content::read_e4p(kiosk_prototype({}, 2, true, true).data)).empty());
    REQUIRE(content::router_boxes(content::read_e4p(crate_prototype().data)).empty());

    const auto error = [](const Bytes& file) { return error_from([&] { content::router_boxes(content::read_e4p(file.data)); }); };
    REQUIRE(error(kiosk_prototype(std::array<std::int32_t, 3>{2, 0, 1})) == "mod:Prototypes/Props/kiosk.e4p: router collision 6 names body 2 of 2");
    REQUIRE(error(kiosk_prototype(std::array<std::int32_t, 3>{0, 4, 1})) == "mod:Prototypes/Props/kiosk.e4p: router collision 6 names geom 4 of 4 in body 0");
    // An entry with collision 0 is not looked at.
    REQUIRE(error(kiosk_prototype(std::array<std::int32_t, 3>{0, 4, 0})).empty());
    REQUIRE(error(kiosk_prototype({}, 5)) == "mod:Prototypes/Props/kiosk.e4p: router collision 3's geom has class 5, not 1 to 4");
    REQUIRE(error(kiosk_prototype({}, 2, false)) == "mod:Prototypes/Props/kiosk.e4p: router collision 1's geom has no number width");
}

TEST_CASE("Indices, classes and IDs stored as floats must be whole numbers in range before they are used") {
    // The installed prototypes store them as integers, and the readers also take floats. NaN fails
    // every comparison, so a range check alone let it through to index the list of bodies.
    const auto patched = [](std::vector<std::byte> data, std::u16string_view name, float from, float to) {
        Bytes was, now;
        was.text(name).u32(2).f32(from);
        now.text(name).u32(2).f32(to);
        const auto last = std::ranges::find_end(data, was.data);
        REQUIRE(!last.empty());
        std::ranges::copy(now.data, last.begin());
        return data;
    };
    const auto router = [](const std::vector<std::byte>& data) { return error_from([&] { content::router_boxes(content::read_e4p(data)); }); };
    const std::vector<std::byte> kiosk = kiosk_prototype(std::array<std::int32_t, 3>{1, 0, 1}, 2, true, false, true).data;
    REQUIRE(content::router_boxes(content::read_e4p(kiosk)).size() == 5);
    const std::string entry = "mod:Prototypes/Props/kiosk.e4p: router collision 6 names ";
    REQUIRE(router(patched(kiosk, u"body", 1, std::numeric_limits<float>::quiet_NaN())) == entry + "body NaN of 2");
    REQUIRE(router(patched(kiosk, u"body", 1, -std::numeric_limits<float>::quiet_NaN())) == entry + "body NaN of 2");
    REQUIRE(router(patched(kiosk, u"body", 1, 0.5f)) == entry + "body 0.5 of 2");
    REQUIRE(router(patched(kiosk, u"body", 1, 1e30f)) == entry + "body 1.0000000150474662e+30 of 2");
    REQUIRE(router(patched(kiosk, u"body", 1, -std::numeric_limits<float>::infinity())) == entry + "body minus infinity of 2");
    REQUIRE(router(patched(kiosk, u"geom", 0, std::numeric_limits<float>::quiet_NaN())) == entry + "geom NaN of 1 in body 1");
    const std::vector<std::byte> unclassed = patched(kiosk, u"class", 2, std::numeric_limits<float>::quiet_NaN());
    REQUIRE(router(unclassed) == "mod:Prototypes/Props/kiosk.e4p: router collision 3's geom has class NaN, not 1 to 4");
    REQUIRE(error_from([&] { content::physics_boxes(content::read_e4p(unclassed)); }) == "mod:Prototypes/Props/kiosk.e4p: body 0 geom 2 has class NaN, not 1 to 4");
    REQUIRE(router(patched(kiosk, u"class", 2, 2.5f)) == "mod:Prototypes/Props/kiosk.e4p: router collision 3's geom has class 2.5, not 1 to 4");

    const std::vector<std::byte> fires = fire_prototype({{"FireObject", 3941, {1, -2, 48}, 20, 300, "Shrub"}}, true);
    REQUIRE(content::fire_children(content::read_e4p(fires)).at(0).id == 3941);
    const auto fire = [&](float id) { return error_from([&] { content::fire_children(content::read_e4p(patched(fires, u"ID", 3941, id))); }); };
    REQUIRE(fire(std::numeric_limits<float>::quiet_NaN()) == "mod:Prototypes/fires.e4p: fire child 1 has ID NaN, not a whole number of 32 bits");
    REQUIRE(fire(1e10f) == "mod:Prototypes/fires.e4p: fire child 1 has ID 10000000000, not a whole number of 32 bits");
    REQUIRE(fire(39.5f) == "mod:Prototypes/fires.e4p: fire child 1 has ID 39.5, not a whole number of 32 bits");
    REQUIRE(fire(-2147483648.0f).empty());
}

TEST_CASE("A prototype's physics boxes are every geom of every body, router collision set or not") {
    const content::E4pFile kiosk = content::read_e4p(kiosk_prototype().data);
    const std::vector<content::RouterBox> boxes = content::physics_boxes(kiosk);
    const std::vector<content::RouterBox> routed = content::router_boxes(kiosk);
    // The four geoms of the first body, the floor slab among them, then the second body's cube,
    // each placed as the router entry naming it places it.
    REQUIRE(boxes.size() == 5);
    REQUIRE(boxes[1].centre == std::array<float, 3>{10, -20, 5});
    REQUIRE(boxes[1].half == std::array<float, 3>{200, 200, 5});
    const auto same = [](const content::RouterBox& a, const content::RouterBox& b) { return a.centre == b.centre && a.rotation == b.rotation && a.half == b.half; };
    REQUIRE(same(boxes[0], routed[0]));
    REQUIRE(same(boxes[2], routed[1]));
    REQUIRE(same(boxes[3], routed[2]));
    REQUIRE(same(boxes[4], routed[3]));

    REQUIRE(content::physics_boxes(content::read_e4p(kiosk_prototype({}, 2, true, true).data)).empty());
    REQUIRE(content::physics_boxes(content::read_e4p(crate_prototype().data)).empty());
    REQUIRE(error_from([] { content::physics_boxes(content::read_e4p(kiosk_prototype({}, 5).data)); }) ==
            "mod:Prototypes/Props/kiosk.e4p: body 0 geom 2 has class 5, not 1 to 4");
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("The installed prototypes' router boxes, placed as the maps place their objects, fill the maps' stored bounds") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::filesystem::path data = data_directory;
    const std::array<std::filesystem::path, 1> roots{data};

    std::size_t prototypes = 0, with_boxes = 0, boxes = 0, with_physics = 0, physics = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(data / "Prototypes")) {
        if (entry.path().extension() != ".e4p") continue;
        const std::vector<std::byte> bytes = content::read_file(entry.path());
        if (bytes.size() > 1 && bytes[0] == std::byte{0xFF}) continue;  // The two XML physics files.
        const content::E4pFile prototype = content::read_e4p(bytes);
        const std::vector<content::RouterBox> read = content::router_boxes(prototype);
        ++prototypes;
        with_boxes += !read.empty();
        boxes += read.size();
        const std::size_t geoms = content::physics_boxes(prototype).size();
        with_physics += geoms > 0;
        physics += geoms;
    }
    REQUIRE(prototypes == 4293);
    REQUIRE(with_boxes == 2335);
    REQUIRE(boxes == 4872);
    REQUIRE(with_physics == 2669);
    REQUIRE(physics == 5269);

    // A placed object's boxes, turned by its rotation's rows and moved to its position, against the
    // bounds the map stores for it, in x and y. With the object's rotation transposed 14,019
    // match, and with the boxes not moved by modelTrans 13,372 (T08).
    std::map<std::string, std::vector<content::RouterBox>> by_prototype;
    std::size_t placed = 0, matched = 0;
    for (const auto& entry : std::filesystem::directory_iterator(data / "Maps")) {
        if (entry.path().extension() != ".e4m") continue;
        const content::E4mMap map = content::read_e4m(content::read_file(entry.path()));
        for (const content::E4mObject& object : map.objects) {
            if (object.type != 2 && object.type != 4 && object.type != 8192) continue;
            auto [found, added] = by_prototype.try_emplace(object.prototype);
            if (added) {
                try {
                    found->second = content::router_boxes(content::read_e4p(content::read_file(content::find_logical(roots, object.prototype))));
                } catch (const Error&) {
                }
            }
            if (found->second.empty()) continue;
            std::array<float, 4> extent{1e30f, 1e30f, -1e30f, -1e30f};
            for (const content::RouterBox& box : found->second) {
                for (int corner = 0; corner < 8; ++corner) {
                    std::array<float, 3> model = box.centre;
                    for (std::size_t axis = 0; axis < 3; ++axis) {
                        const float along = (corner >> axis & 1 ? 1.0f : -1.0f) * box.half[axis];
                        for (std::size_t row = 0; row < 3; ++row) model[row] += box.rotation[row * 3 + axis] * along;
                    }
                    for (std::size_t row = 0; row < 2; ++row) {
                        float world = object.position[row];
                        for (std::size_t k = 0; k < 3; ++k) world += object.rotation[row * 3 + k] * model[k];
                        extent[row] = std::min(extent[row], world);
                        extent[row + 2] = std::max(extent[row + 2], world);
                    }
                }
            }
            ++placed;
            matched += std::abs(extent[0] - object.bounds[0]) < 1 && std::abs(extent[1] - object.bounds[1]) < 1 && std::abs(extent[2] - object.bounds[3]) < 1 &&
                       std::abs(extent[3] - object.bounds[4]) < 1;
        }
    }
    REQUIRE(placed == 52076);
    REQUIRE(matched == 32909);
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("The installed maps and terrain rules hold the navigation records counted in T08") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::filesystem::path data = data_directory;

    const std::vector<content::TerrainRule> rules = content::read_terrain_rules(content::read_file(data / "Specs/terrain.xml"));
    REQUIRE(rules.size() == 28);
    const auto rated = [&](content::MoverClass mover) {
        return std::ranges::count_if(rules, [&](const content::TerrainRule& rule) { return rule.factors[static_cast<std::size_t>(mover)].has_value(); });
    };
    REQUIRE(rated(content::MoverClass::anything) == 5);
    REQUIRE(rated(content::MoverClass::diver) == 27);
    REQUIRE(rated(content::MoverClass::car) == 28);
    REQUIRE(rated(content::MoverClass::traffic) == 28);
    const content::E4pFile itw = content::read_e4p(content::read_file(data / "Prototypes/Vehicles/Ambulance/itw.e4p"));
    REQUIRE(content::mover_class(itw) == content::MoverClass::truck);

    // Data's 28 maps; default.e4m lies in a directory of its own and is not read.
    std::size_t maps = 0, streets = 0, water_streets = 0, closed_paths = 0, vehicle_spawns = 0, person_spawns = 0, entries = 0, entries_driving_in = 0;
    // Ground entries numbered for one vehicle type, and the numbers used: the TaskType values of
    // Data's vehicles, ground vehicles but for 22, the RHC. Every other entry and every exit is
    // numbered 500 but one exit whose number was never written.
    std::size_t typed_entries = 0, typed_exits = 0;
    std::set<std::uint32_t> entry_types;
    std::array<std::size_t, 4> modes{};
    std::array<std::size_t, 3> kinds{}, stops{};
    std::array<std::size_t, 9> waiting_types{};
    for (const auto& entry : std::filesystem::directory_iterator(data / "Maps")) {
        if (entry.path().extension() != ".e4m") continue;
        const content::E4mMap map = content::read_e4m(content::read_file(entry.path()));
        ++maps;
        streets += map.streets.size();
        water_streets += static_cast<std::size_t>(std::ranges::count(map.streets, true, &content::E4mStreet::water));
        for (const content::E4mPath& path : map.paths) {
            ++modes[static_cast<std::size_t>(path.mode)];
            closed_paths += path.closed;
        }
        for (const content::E4mSpawnPoint& spawn : map.spawn_points) ++(spawn.vehicles ? vehicle_spawns : person_spawns);
        for (const content::E4mEntryExit& point : map.entries_and_exits) {
            ++kinds[static_cast<std::size_t>(point.kind)];
            if (!point.exit) {
                ++entries;
                entries_driving_in += point.length > 0;
                if (point.kind == content::VehicleKind::ground && point.vehicle_type != 500) {
                    ++typed_entries;
                    entry_types.insert(point.vehicle_type);
                }
            } else if (point.vehicle_type != 500) {
                ++typed_exits;
            }
        }
        for (const content::E4mWaitingPoint& point : map.waiting_points) ++waiting_types.at(point.type);
        for (const content::E4mStoppingPoint& point : map.stopping_points) ++stops[static_cast<std::size_t>(point.kind)];
    }
    REQUIRE(maps == 28);
    REQUIRE(streets == 395);
    REQUIRE(water_streets == 16);
    REQUIRE(modes == std::array<std::size_t, 4>{406, 10, 31, 138});
    REQUIRE(closed_paths == modes[static_cast<std::size_t>(content::PathMode::loop)]);
    REQUIRE(vehicle_spawns == 63);
    REQUIRE(person_spawns == 153);
    REQUIRE(kinds == std::array<std::size_t, 3>{138, 10, 46});
    REQUIRE(entries == 140);
    REQUIRE(entries_driving_in == 138);
    REQUIRE(typed_entries == 90);
    REQUIRE(entry_types == std::set<std::uint32_t>{1, 2, 3, 4, 5, 6, 7, 8, 11, 13, 14, 15, 17, 18, 19, 20, 21, 22, 23, 24, 101, 200, 300});
    REQUIRE(typed_exits == 1);
    REQUIRE(waiting_types == std::array<std::size_t, 9>{306, 0, 0, 0, 0, 72, 20, 9, 10});
    REQUIRE(stops == std::array<std::size_t, 3>{15, 5, 3});
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it.
TEST_CASE("The installed ambulance loads with four wheels and two animated doors") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::array<std::filesystem::path, 1> roots{data_directory};

    const content::PrototypeTree tree = content::load_prototype_tree(roots, "mod:Prototypes/Vehicles/Ambulance/itw.e4p");
    REQUIRE(tree.children.size() == 6);
    for (std::size_t i = 0; i < 4; ++i) {
        REQUIRE(tree.children[i].group == "Wheels");
        REQUIRE(tree.children[i].reference == "mod:Prototypes/Vehicles/Ambulance/itw_wheel01.e4p");
        REQUIRE(tree.children[i].assets.model.muscle_frames.empty());
    }
    for (std::size_t i = 4; i < 6; ++i) {
        REQUIRE(tree.children[i].group == "Doors");
        REQUIRE(tree.children[i].rotation == std::array<float, 9>{0, 1, 0, -1, 0, 0, 0, 0, 1});
        REQUIRE(!tree.children[i].assets.model.muscle_frames.empty());
    }
    REQUIRE(tree.children[4].assets.model.muscle_frames.size() == 2);
    REQUIRE(tree.children[4].assets.model.muscle_frames[0].name == "open0");
    REQUIRE(tree.children[4].assets.model.muscle_frames[1].name == "close0");
    REQUIRE(scene::build_mesh(tree.root.model).groups.size() == 1);
}

TEST_CASE("A terrain tile becomes a mesh over the height samples it covers") {
    // A 17 by 17 grid has one cell per tile. Height 32512 is z 0, and one sample is raised by 100.
    content::E4mMap map{};
    map.height_columns = map.height_rows = 17;
    map.heights.assign(17 * 17, 32512);
    map.heights[7 * 17 + 8] = 32512 + 1600;
    const content::EftLayout layout{.columns = 2, .rows = 1};

    // Two columns sit in columns 7 and 8 of the 16-wide square and the single row in row 7.
    const scene::Mesh mesh = scene::build_terrain_tile(map, layout, 0, 0);
    REQUIRE(layout.tile_bounds(0, 0) == std::array<float, 4>{-2048, 0, 0, 2048});
    REQUIRE(mesh.vertices.size() == 4);
    const auto position = [&](std::size_t index) { return scene::Vec3{mesh.vertices[index].position[0], mesh.vertices[index].position[1], mesh.vertices[index].position[2]}; };
    REQUIRE(position(0) == scene::Vec3{-2048, 2048, 0});
    REQUIRE(position(1) == scene::Vec3{0, 2048, 100});
    REQUIRE(position(2) == scene::Vec3{-2048, 0, 0});
    REQUIRE(position(3) == scene::Vec3{0, 0, 0});

    // The texture's first row lies along the largest y.
    REQUIRE(mesh.vertices[0].uv[0] == 0);
    REQUIRE(mesh.vertices[0].uv[1] == 0);
    REQUIRE(mesh.vertices[1].uv[0] == 1);
    REQUIRE(mesh.vertices[2].uv[1] == 1);

    // Both triangles face up.
    REQUIRE(mesh.indices == std::vector<std::uint32_t>{0, 2, 3, 0, 3, 1});
    for (std::size_t first = 0; first < mesh.indices.size(); first += 3) {
        const scene::Vec3 a = position(mesh.indices[first]), b = position(mesh.indices[first + 1]), c = position(mesh.indices[first + 2]);
        REQUIRE(scene::cross(scene::Vec3{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, scene::Vec3{c[0] - a[0], c[1] - a[1], c[2] - a[2]})[2] > 0);
    }
    for (const scene::Vertex& vertex : mesh.vertices) REQUIRE(vertex.normal[2] > 0.9f);

    SECTION("a grid of three by two tiles lies over the heights each tile covers") {
        // Every sample has its own height, so a vertex's z names the sample: row * 17 + column.
        for (std::uint16_t sample = 0; sample < 17 * 17; ++sample) map.heights[sample] = static_cast<std::uint16_t>(32512 + 16 * sample);
        const content::EftLayout grid{.columns = 3, .rows = 2};
        const auto corner = [&](std::uint32_t column, std::uint32_t row, std::size_t index) {
            const scene::Vertex vertex = scene::build_terrain_tile(map, grid, column, row).vertices[index];
            return scene::Vec3{vertex.position[0], vertex.position[1], vertex.position[2]};
        };
        // Columns 6 to 8 and rows 7 and 8 of the 16 by 16 square. Vertex 0 is a tile's corner at its
        // smallest x and largest y, vertex 3 the opposite corner.
        REQUIRE(grid.tile_bounds(0, 0) == std::array<float, 4>{-4096, 0, -2048, 2048});
        REQUIRE(corner(0, 0, 0) == scene::Vec3{-4096, 2048, 7 * 17 + 6});
        REQUIRE(corner(0, 0, 3) == scene::Vec3{-2048, 0, 8 * 17 + 7});
        REQUIRE(grid.tile_bounds(2, 1) == std::array<float, 4>{0, -2048, 2048, 0});
        REQUIRE(corner(2, 1, 0) == scene::Vec3{0, 0, 8 * 17 + 8});
        REQUIRE(corner(2, 1, 3) == scene::Vec3{2048, -2048, 9 * 17 + 9});
    }
    SECTION("a height grid that does not divide into tiles is rejected") {
        map.height_columns = 18;
        map.heights.assign(18 * 17, 32512);
        REQUIRE_THROWS_WITH(scene::build_terrain_tile(map, layout, 0, 0), ContainsSubstring("does not divide into 16 tiles"));
    }
}

TEST_CASE("Every reader returns or rejects each truncated or altered fixture within a bounded heap") {
    // A packed container may declare up to 1032 bytes for each compressed byte.
    constexpr std::size_t text_heap = 64, packed_heap = 1100;

    SECTION("E4P, and each reader of what a prototype holds") {
        // Each reader runs on the tree, whichever of the others rejects it.
        const auto prototype = [](std::span<const std::byte> data) {
            const content::E4pFile file = content::read_e4p(data);
            const auto each = [](const auto& read) {
                try {
                    read();
                } catch (const Error&) {
                }
            };
            each([&] { content::read_lights(file); });
            each([&] { content::fire_children(file); });
            each([&] { content::router_boxes(file); });
            each([&] { content::physics_boxes(file); });
            each([&] { content::mover_class(file); });
            each([&] { content::child_placements(file, "mod:Prototypes/swept.e4p"); });
            content::plays_once(file, "open");
        };
        Bytes moving;
        moving.text(u"mod:Prototypes/Vehicles/barge.e4p").u32(1).open(u"Prototype", 0).u32(1).integer(u"TerrainClass", 6);
        const std::vector<FireSpec> fires{{"FireObject", 3941, {1, -2, 48}, 20, 300, "Shrub"}, {"Roof", 7, {0, 0, 420}, 150, 600, "none"}};
        for (const Bytes& fixture : {crate_prototype(), cart_prototype(), beacon_prototype(), puffs_prototype(), kiosk_prototype(),
                                     kiosk_prototype({}, 2, true, false, true), Bytes{fire_prototype(fires)}, Bytes{fire_prototype(fires, true)}, moving}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), prototype) == "");
        }
    }
    SECTION("XML, in UTF-16 and in ASCII") {
        constexpr std::string_view text = "<?xml version=\"1.0\" ?>\r\n<!-- h\xF6her -->\r\n<a x=\"1\" y=\"two words\">\r\n\t<b/>\n  <c z = \"\"><d><e f=\"g\"/></d></c>\n</a>\n";
        for (const Bytes& fixture : {utf16(text), Bytes{std::vector<std::byte>(bytes_of(text).begin(), bytes_of(text).end())}}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), [](std::span<const std::byte> data) { content::read_xml(data); }) == "");
        }
    }
    SECTION("Unit files, the campaign, the freeplay base, a start budget and materials") {
        const auto unit = [](std::span<const std::byte> data) { content::read_unit(data); };
        for (const std::string_view text : {truck_unit_text, hoseman_unit_text}) REQUIRE(sweep(bytes_of(text), heap_for(bytes_of(text), text_heap), unit) == "");
        REQUIRE(sweep(bytes_of(campaign_text), heap_for(bytes_of(campaign_text), text_heap), [](std::span<const std::byte> data) { content::read_campaign(data); }) == "");
        REQUIRE(sweep(bytes_of(freeplay_base_text), heap_for(bytes_of(freeplay_base_text), text_heap), [](std::span<const std::byte> data) { content::read_freeplay_base(data); }) == "");
        REQUIRE(sweep(bytes_of(start_budget_text), heap_for(bytes_of(start_budget_text), text_heap), [](std::span<const std::byte> data) { content::read_start_budget(data); }) == "");
        const std::vector<std::byte> materials = materials_file(std::string(shrub_material) + "\n" + std::string(tank_material) + "\n");
        REQUIRE(sweep(materials, heap_for(materials, text_heap), [](std::span<const std::byte> data) { content::read_materials(data); }) == "");
    }
    SECTION("Emitter XML") {
        const Bytes fixture = utf16(puffs_text);
        REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), [](std::span<const std::byte> data) { content::read_effect(data); }) == "");
    }
    SECTION("Terrain rules XML") {
        const Bytes fixture = utf16(terrain_rules_text);
        REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), [](std::span<const std::byte> data) { content::read_terrain_rules(data); }) == "");
    }
    SECTION("TGA, plain and run-length encoded") {
        // A pixel takes 4 bytes of RGBA, and a run-length packet of 4 bytes can cover 128 of them.
        for (const Bytes& fixture : {tga_image(), tga_image(10), tga_image(10, 24)}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, 4 * 128), [](std::span<const std::byte> data) { content::read_tga(data); }) == "");
        }
    }
    SECTION("V3O, plain and packed, and the meshes built from it") {
        const auto model = [](std::span<const std::byte> data) { scene::build_mesh(content::read_v3o(data)); };
        std::string animated(pyramid_text);
        animated.replace(animated.find("N, 0, 0, 0, 9"), 13, "M, lift0, 30\r\nA, 5, 0, 0, 900, 0, 0, 256\r\nA, 4, 0, 0, 900, 0, 0, 0, -256");
        for (const std::string_view text : {pyramid_text, arm_text, std::string_view(animated)}) {
            REQUIRE(sweep(bytes_of(text), heap_for(bytes_of(text), text_heap), model) == "");
            const Bytes container = packed(text);
            REQUIRE(sweep(container.data, heap_for(container.data, packed_heap), model) == "");
        }
    }
    SECTION("Packed models compressed with dynamic and fixed Huffman codes") {
        // Inflated whole, as images are, and as a model that may end early.
        const auto model = [](std::span<const std::byte> data) {
            try {
                content::inflate_packed(data);
            } catch (const Error&) {
            }
            scene::build_mesh(content::read_v3o(data));
        };
        for (const std::string_view hex : {pyramid_dynamic_hex, pyramid_fixed_hex}) {
            const Bytes container = packed_stream(hex, pyramid_text.size());
            REQUIRE(content::read_v3o(container.data).triangles.size() == 6);
            REQUIRE(sweep(container.data, heap_for(container.data, packed_heap), model) == "");
        }
    }
    SECTION("VMO") {
        for (const Bytes& fixture : {arm_vmo(), arm_vmo(0x141)}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), [](std::span<const std::byte> data) { content::read_vmo(data); }) == "");
        }
    }
    SECTION("E4M") {
        // Every object type, and each behaviour form a person's record takes.
        for (const Bytes& fixture : {map_file(292), map_file(291, "mod:Maps/shared.eft", 16, 3), map_file(292, "base:/Maps/shared.eft", 16, 4),
                                     map_file(291, "mod:Maps/shared.eft", 4), map_file(292, "mod:Maps/shared.eft", 8192)}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), [](std::span<const std::byte> data) { content::read_e4m(data); }) == "");
        }
    }
    SECTION("EFT layout") {
        const std::vector<std::byte> file = terrain_file(3, 2).data;
        const std::span<const std::byte> header = std::span(file).first(content::EftLayout::header_bytes);
        REQUIRE(sweep(header, heap_for(header, text_heap), [&](std::span<const std::byte> data) { content::read_eft_layout(data, file.size()); }) == "");
    }
    SECTION("JPEG, baseline and progressive, grey and in colour") {
        // stb_image allocates through operator new, so the counter sees its buffers. A file may
        // decode to 1,032 times its size, and stb_image holds about 13 bytes a pixel at most
        // while it decodes a progressive image of three components, a fourth of that per byte
        // decoded, beside its own state of about 20 KiB.
        for (const std::size_t components : {1u, 3u}) {
            for (const bool progressive : {false, true}) {
                const Bytes fixture = jpeg_image(components, progressive);
                REQUIRE(sweep(fixture.data, 65536 + 3400 * fixture.data.size(), [](std::span<const std::byte> data) { content::read_jpeg(data); }) == "");
            }
        }
    }
    SECTION("DDS, plain and packed") {
        // The viewer copies every level the reader lists, so each must lie inside the image.
        // Alpha and uncompressed levels are decoded too.
        const auto image = [](std::span<const std::byte> data) {
            std::vector<std::byte> bytes(data.begin(), data.end());
            if (content::is_packed(bytes)) bytes = content::inflate_packed(bytes);
            const content::DdsImage read = content::read_dds(bytes);
            for (std::size_t i = 0; i < read.levels.size(); ++i) {
                if (read.levels[i].offset + read.levels[i].size > bytes.size()) throw std::out_of_range("a DDS level lies outside the image");
                if (read.info.pixel_bytes != 0) content::read_dds_rgba(bytes, read, i);
            }
            content::read_dds_alpha(bytes, read);
        };
        Bytes wide_blocks = dds_image("DXT5");
        wide_blocks.data.resize(128 + 64 + 16 + 16 + 16);
        Bytes three = dds_image("DXT3");
        three.data.resize(128 + 64 + 16 + 16 + 16);
        // 4 by 4 pixels of blue, green, red and alpha, with three levels.
        Bytes pixels;
        pixels.raw("DDS ").u32(124).u32(0x2100F).u32(4).u32(4).u32(16).u32(0).u32(3);
        while (pixels.data.size() < 76) pixels.u32(0);
        pixels.u32(32).u32(0x41).u32(0).u32(32).u32(0xFF0000).u32(0xFF00).u32(0xFF).u32(0xFF000000);
        while (pixels.data.size() < 128) pixels.u32(0);
        for (std::size_t i = 0; i < 4 * (16 + 4 + 1); ++i) pixels.u8(static_cast<std::uint8_t>(i * 7));
        Bytes opaque = pixels;
        opaque.data[80] = std::byte{0x40};
        opaque.data[88] = std::byte{24};
        opaque.data.resize(128 + 3 * (16 + 4 + 1));
        REQUIRE((content::read_dds(pixels.data).levels.size() == 3 && content::read_dds(pixels.data).info.pixel_bytes == 4));
        REQUIRE((content::read_dds(opaque.data).levels.size() == 3 && content::read_dds(opaque.data).info.pixel_bytes == 3));
        for (const Bytes& fixture : {dds_image(), wide_blocks, three, pixels, opaque}) {
            REQUIRE(sweep(fixture.data, heap_for(fixture.data, text_heap), image) == "");
            const Bytes container = packed(as_text(fixture.data));
            REQUIRE(sweep(container.data, heap_for(container.data, packed_heap), image) == "");
        }
    }
}

TEST_CASE("Every tile of every terrain layout the reader accepts builds within its height grid") {
    for (const std::uint32_t side : {17u, 33u}) {
        content::E4mMap map{};
        map.height_columns = map.height_rows = side;
        map.heights.assign(std::size_t{side} * side, 32512);
        const std::size_t cells = (side - 1) / 16;
        for (std::uint32_t columns = 1; columns <= 16; ++columns) {
            for (std::uint32_t rows = 1; rows <= 16; ++rows) {
                const content::EftLayout layout{.columns = columns, .rows = rows};
                for (std::uint32_t row = 0; row < rows; ++row) {
                    for (std::uint32_t column = 0; column < columns; ++column) {
                        const scene::Mesh mesh = scene::build_terrain_tile(map, layout, column, row);
                        if (mesh.vertices.size() != (cells + 1) * (cells + 1) || std::ranges::max(mesh.indices) >= mesh.vertices.size()) {
                            FAIL("tile " << column << ", " << row << " of " << columns << " by " << rows << " over " << side << " samples");
                        }
                    }
                }
            }
        }
    }
}
