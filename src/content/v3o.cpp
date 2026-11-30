#include "content/v3o.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <string_view>
#include <zlib.h>

namespace content {
namespace {
// The largest base-game model inflates to 5 MiB.
constexpr std::size_t max_text_size = 64 * 1024 * 1024;
constexpr std::size_t packed_header_size = 20;
constexpr std::array packed_signature{std::byte{0xD3}, std::byte{0xC0}, std::byte{0x37}, std::byte{0x13}};

std::uint32_t u32_at(std::span<const std::byte> data, std::size_t offset) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data[offset + i]) << (8 * i);
    return value;
}

// Packed layout: signature, 4 bytes, inflated size, 8 bytes, then one zlib stream to end of file.
std::string inflate_packed(std::span<const std::byte> data) {
    if (data.size() < packed_header_size) throw Error("packed V3O is shorter than its header");
    const std::size_t declared = u32_at(data, 8);
    const std::size_t compressed = data.size() - packed_header_size;
    // Deflate cannot expand by more than about 1032 to 1.
    if (declared > max_text_size || declared / 1032 > compressed) {
        throw Error("packed V3O declares " + std::to_string(declared) + " bytes from " +
                    std::to_string(compressed) + " compressed bytes");
    }

    std::string text(declared, '\0');
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.data() + packed_header_size));
    stream.avail_in = static_cast<uInt>(compressed);
    stream.next_out = reinterpret_cast<Bytef*>(text.data());
    stream.avail_out = static_cast<uInt>(declared);
    if (inflateInit(&stream) != Z_OK) throw Error("zlib failed to initialise");
    const int status = inflate(&stream, Z_FINISH);
    const std::size_t produced = stream.total_out;
    const std::size_t unread = stream.avail_in;
    const std::string damage = stream.msg ? stream.msg : "";
    inflateEnd(&stream);

    // 130 base-game models and most of LA Mod's stop without the final deflate block and
    // checksum. zlib reports those as Z_BUF_ERROR, so the declared size decides completeness.
    if (status != Z_STREAM_END && status != Z_BUF_ERROR) throw Error("packed V3O stream is damaged: " + damage);
    if (produced != declared) {
        throw Error("packed V3O inflated to " + std::to_string(produced) + " bytes, header declares " +
                    std::to_string(declared));
    }
    if (unread != 0) {
        throw Error(std::to_string(unread) + " compressed bytes remain after the declared " +
                    std::to_string(declared) + " of packed V3O text");
    }
    return text;
}

std::string_view trim(std::string_view text) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    return text;
}

class Parser {
public:
    explicit Parser(std::string_view text) : rest_(text) {}

    V3oModel parse() {
        while (!rest_.empty()) {
            const std::size_t end = rest_.find('\n');
            const std::string_view line = trim(rest_.substr(0, end));
            rest_.remove_prefix(end == std::string_view::npos ? rest_.size() : end + 1);
            ++line_;
            if (line.empty() || line.starts_with("//")) continue;
            if (line.front() == '[') {
                header(line);
            } else {
                record(line);
            }
        }
        check_count(surfaces_, model_.surfaces.size(), "NUMSURFACES");
        check_count(vertices_, model_.vertices.size(), "NUMVERTICES");
        check_count(polygons_, model_.triangles.size(), "NUMPOLYGONS");
        // NUMBLENDVERTS is not checked: 132 mod models declare 0 and hold blend records.
        check_count(bones_, model_.bones.size(), "NUMBONES");
        for (std::size_t i = 0; i < model_.bones.size(); ++i) {
            const V3oBone& bone = model_.bones[i];
            // Every installed model lists a parent before its children, so the links cannot loop.
            if (bone.parent && *bone.parent >= i) {
                throw Error("V3O bone '" + bone.name + "' names bone " + std::to_string(*bone.parent + 1) + " as its parent, which does not come before it");
            }
            for (const std::optional<std::uint32_t>& other : {bone.next_sibling, bone.first_child}) {
                if (other && *other >= model_.bones.size()) {
                    throw Error("V3O bone '" + bone.name + "' links to bone " + std::to_string(*other + 1) + " of " + std::to_string(model_.bones.size()));
                }
            }
            for (const V3oBone::Weight& weight : bone.weights) {
                if (weight.vertex >= model_.vertices.size()) {
                    throw Error("V3O bone '" + bone.name + "' moves vertex " + std::to_string(weight.vertex + 1) + " of " + std::to_string(model_.vertices.size()));
                }
            }
        }
        for (const V3oBlend& blend : model_.blends) {
            if (blend.vertex >= model_.vertices.size() || blend.bone >= model_.bones.size()) {
                throw Error("V3O blend record uses vertex " + std::to_string(blend.vertex + 1) + " of " + std::to_string(model_.vertices.size()) +
                            " and bone " + std::to_string(blend.bone + 1) + " of " + std::to_string(model_.bones.size()));
            }
        }
        // NUMMUSCLEFRAMES is not checked: mods often declare a count their frames do not match.
        for (const V3oMuscleFrame& frame : model_.muscle_frames) {
            for (const V3oMuscleFrame::Vertex& vertex : frame.vertices) {
                if (vertex.vertex >= model_.vertices.size()) {
                    throw Error("V3O animation frame '" + frame.name + "' uses vertex " + std::to_string(vertex.vertex + 1) +
                                " of " + std::to_string(model_.vertices.size()));
                }
            }
        }
        for (const V3oTriangle& triangle : model_.triangles) {
            for (const std::uint32_t index : triangle.vertices) {
                if (index >= model_.vertices.size()) {
                    throw Error("V3O polygon uses vertex " + std::to_string(index + 1) + " of " +
                                std::to_string(model_.vertices.size()));
                }
            }
        }
        return std::move(model_);
    }

private:
    [[noreturn]] void fail(const std::string& what) const {
        throw Error("V3O line " + std::to_string(line_) + ": " + what);
    }

    std::int32_t integer(std::string_view text) const {
        // Some mod tools write nothing for a zero. Where such a field can be checked against the
        // vertex it belongs to, as in an animated normal, the value is zero.
        if (text.empty()) return 0;
        std::int32_t value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size()) {
            fail("'" + std::string(text) + "' is not a 32-bit integer");
        }
        return value;
    }

    // Tools write their own bracketed lines, such as a credit. Only key=value lines carry data.
    void header(std::string_view line) {
        const std::size_t equals = line.find('=');
        if (line.back() != ']' || equals == std::string_view::npos) return;
        const std::string_view key = line.substr(1, equals - 1);
        const std::string_view value = line.substr(equals + 1, line.size() - equals - 2);
        if (key == "VNUM") {
            model_.version = value;
        } else if (key == "NUMSURFACES") {
            surfaces_ = integer(value);
        } else if (key == "NUMVERTICES") {
            vertices_ = integer(value);
        } else if (key == "NUMPOLYGONS") {
            polygons_ = integer(value);
        } else if (key == "NUMBONES") {
            bones_ = integer(value);
        }
    }

    // A one-based vertex or bone number, returned zero-based.
    std::uint32_t number(std::string_view text, const char* what) const {
        const std::int32_t value = integer(text);
        if (value < 1) fail(std::string(what) + " index " + std::to_string(value) + " is below 1");
        return static_cast<std::uint32_t>(value - 1);
    }

    // A one-based bone number where 0 means none, returned zero-based.
    std::optional<std::uint32_t> link(std::string_view text) const {
        const std::int32_t value = integer(text);
        if (value < 0) fail("bone link " + std::to_string(value) + " is below 0");
        if (value == 0) return std::nullopt;
        return static_cast<std::uint32_t>(value - 1);
    }

    void record(std::string_view line) {
        std::vector<std::string_view> fields;
        for (std::size_t start = 0; start <= line.size();) {
            const std::size_t comma = std::min(line.find(',', start), line.size());
            fields.push_back(trim(line.substr(start, comma - start)));
            start = comma + 1;
        }
        const std::string_view tag = fields.front();
        const std::size_t values = fields.size() - 1;
        const auto expect = [&](std::initializer_list<std::size_t> counts) {
            if (std::ranges::find(counts, values) != counts.end()) return;
            std::string allowed;
            for (const std::size_t count : counts) allowed += (allowed.empty() ? "" : " or ") + std::to_string(count);
            fail(std::string(tag) + " record has " + std::to_string(values) + " values, expected " + allowed);
        };

        if (tag == "D") {
            // Some mod tools write 11 values. The three after the texture coordinates are zero in
            // every installed record of that kind, as the first three of four are in all others.
            expect({11, 12});
            V3oVertex vertex{};
            for (std::size_t i = 0; i < 3; ++i) vertex.position[i] = integer(fields[1 + i]);
            for (std::size_t i = 0; i < 3; ++i) vertex.normal[i] = integer(fields[4 + i]);
            for (std::size_t i = 0; i < 2; ++i) vertex.uv[i] = integer(fields[7 + i]);
            for (std::size_t i = 0; i < values - 8; ++i) vertex.rest[i] = integer(fields[9 + i]);
            model_.vertices.push_back(vertex);
        } else if (tag == "P") {
            // One mod model, copied into four mods, writes 19 values. Its surface numbers sit in
            // the usual place and every other value after the corners is zero.
            expect({19, 20});
            if (integer(fields[1]) != 3) fail("polygon with " + std::string(fields[1]) + " vertices, only triangles are supported");
            V3oTriangle triangle{};
            for (std::size_t i = 0; i < 3; ++i) {
                const std::int32_t index = integer(fields[2 + i]);
                if (index < 1) fail("vertex index " + std::to_string(index) + " is below 1");
                triangle.vertices[i] = static_cast<std::uint32_t>(index - 1);
            }
            for (std::size_t i = 0; i < values - 4; ++i) triangle.rest[i] = integer(fields[5 + i]);
            model_.triangles.push_back(triangle);
        } else if (tag == "SRF") {
            // 24 mod models write one value fewer. Name and texture sit in the same place.
            expect({17, 18});
            V3oSurface surface;
            surface.name = fields[1];
            surface.texture = fields[5];
            surface.fields.assign(fields.begin() + 1, fields.end());
            model_.surfaces.push_back(std::move(surface));
        } else if (tag == "BOX") {
            expect({6});
            std::array<std::int32_t, 6> box;
            for (std::size_t i = 0; i < 6; ++i) box[i] = integer(fields[1 + i]);
            model_.box = box;
        } else if (tag == "N" || tag == "CBOX") {
            // Present in every base model. Meaning not established, so not decoded.
        } else if (tag == "M") {
            expect({2});
            model_.muscle_frames.push_back({.name = std::string(fields[1]), .value = integer(fields[2]), .vertices = {}});
        } else if (tag == "A") {
            // One mod door writes a zero between position and normal for every tenth vertex. The
            // three values after it match the vertex's own normal. Four LA Mod vehicles write 12
            // values: after the position come eight that repeat the vertex record from its
            // normal's second value, or 256 and then the vertex record from its third.
            expect({7, 8, 12});
            if (values == 8 && integer(fields[5]) != 0) fail("A record with 8 values has " + std::string(fields[5]) + " where a zero was expected");
            if (model_.muscle_frames.empty()) fail("A record before any M record");
            V3oMuscleFrame::Vertex vertex;
            const std::int32_t index = integer(fields[1]);
            if (index < 1) fail("vertex index " + std::to_string(index) + " is below 1");
            vertex.vertex = static_cast<std::uint32_t>(index - 1);
            for (std::size_t i = 0; i < 3; ++i) vertex.position[i] = integer(fields[2 + i]);
            if (values != 12) {
                vertex.normal.emplace();
                for (std::size_t i = 0; i < 3; ++i) (*vertex.normal)[i] = integer(fields[values - 2 + i]);
            }
            model_.muscle_frames.back().vertices.push_back(vertex);
        } else if (tag == "BP") {
            expect({8});
            V3oBlend blend{};
            for (std::size_t i = 0; i < 3; ++i) blend.position[i] = integer(fields[1 + i]);
            for (std::size_t i = 0; i < 3; ++i) blend.normal[i] = integer(fields[4 + i]);
            blend.vertex = number(fields[7], "vertex");
            blend.bone = number(fields[8], "bone");
            model_.blends.push_back(blend);
        } else if (tag == "K") {
            // A name, three bone links, bounds, a matrix and eight values, then a count of vertex and
            // weight pairs. 132 mod models end a bone that has no pairs with a comma.
            const std::int32_t weights = values >= 35 ? integer(fields[35]) : -1;
            if (weights < 0) fail("K record has " + std::to_string(values) + " values and no weight count");
            const std::size_t expected = 35 + 2 * static_cast<std::size_t>(weights);
            if (values != expected && !(values == expected + 1 && fields.back().empty())) {
                fail("K record has " + std::to_string(values) + " values, expected " + std::to_string(expected) + " for " +
                     std::to_string(weights) + " weights");
            }
            V3oBone bone{};
            bone.name = fields[1];
            bone.parent = link(fields[2]);
            bone.next_sibling = link(fields[3]);
            bone.first_child = link(fields[4]);
            for (std::size_t i = 0; i < 6; ++i) bone.bounds[i] = integer(fields[5 + i]);
            for (std::size_t i = 0; i < 16; ++i) bone.matrix[i] = integer(fields[11 + i]);
            for (std::size_t i = 0; i < 8; ++i) bone.rest[i] = integer(fields[27 + i]);
            bone.weights.reserve(static_cast<std::size_t>(weights));
            for (std::size_t i = 0; i < static_cast<std::size_t>(weights); ++i) {
                bone.weights.push_back({.vertex = number(fields[36 + 2 * i], "vertex"), .weight = integer(fields[37 + 2 * i])});
            }
            model_.bones.push_back(std::move(bone));
        } else {
            fail("unknown record '" + std::string(tag.substr(0, 24)) + "'");
        }
    }

    void check_count(std::optional<std::int32_t> declared, std::size_t found, const char* key) const {
        if (declared && (*declared < 0 || static_cast<std::size_t>(*declared) != found)) {
            throw Error("V3O declares " + std::string(key) + "=" + std::to_string(*declared) + " but holds " +
                        std::to_string(found));
        }
    }

    std::string_view rest_;
    std::size_t line_ = 0;
    V3oModel model_;
    std::optional<std::int32_t> surfaces_, vertices_, polygons_, bones_;
};
}

V3oModel read_v3o(std::span<const std::byte> data) {
    // Mods ship DDS images under this extension, some of them in the packed container.
    constexpr std::string_view dds_signature = "DDS ";
    if (data.size() >= packed_signature.size() && std::equal(packed_signature.begin(), packed_signature.end(), data.begin())) {
        const std::string text = inflate_packed(data);
        if (text.starts_with(dds_signature)) throw Error("a packed DDS image, not a model");
        return Parser(text).parse();
    }
    if (data.size() > max_text_size) throw Error("V3O text exceeds " + std::to_string(max_text_size) + " bytes");
    const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
    if (text.starts_with(dds_signature)) throw Error("a DDS image, not a model");

    const std::span<const std::byte> head = data.first(std::min<std::size_t>(data.size(), 256));
    const auto binary = [](std::byte b) { return std::to_integer<unsigned>(b) < 9; };
    if (data.empty() || std::ranges::any_of(head, binary)) {
        // One mod model has eight such bytes in place of "[VNUM=1." and is text after them.
        const auto newline = std::ranges::find(head, std::byte{'\n'});
        if (newline != head.end() && std::none_of(newline, head.end(), binary)) throw Error("V3O text whose first line holds bytes that are not text");
        std::string bytes;
        for (const std::byte b : head.first(std::min<std::size_t>(head.size(), 4))) {
            char hex[4];
            std::snprintf(hex, sizeof hex, " %02x", std::to_integer<unsigned>(b));
            bytes += hex;
        }
        throw Error("not a packed or text V3O, starts with" + (bytes.empty() ? std::string(" nothing") : bytes));
    }
    return Parser(text).parse();
}
}
