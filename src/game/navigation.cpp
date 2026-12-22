#include "game/navigation.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <queue>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace game {
namespace {
// How far a street's end may lie from another street, in x and y, and how far apart in height two
// streets may be, to join. Chosen from the installed maps (T08): with crossings joined, 50 units
// make one network of the land streets in each of the 49 maps that have them, and of 1,382
// crossings 1,347 differ in height by 50 units or less and 33 by 200 to 500, overpasses.
constexpr double join_distance = 50;
constexpr double join_height = 100;
// How far below an area's lowest outline point it still applies (probe 20).
constexpr float area_below = 100;

// Each product is its own statement, so that Clang cannot fuse it into a sum (world.cpp).
double length_of(Vec3 a, Vec3 b) {
    double sum = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const double d = static_cast<double>(b[i]) - a[i];
        const double square = d * d;
        sum += square;
    }
    return std::sqrt(sum);
}

Vec3 lerp(Vec3 a, Vec3 b, double t) {
    Vec3 out{};
    for (std::size_t i = 0; i < 3; ++i) {
        const double step = (static_cast<double>(b[i]) - a[i]) * t;
        out[i] = static_cast<float>(a[i] + step);
    }
    return out;
}

// The point of segment a-b nearest p in x and y, as the fraction of the way from a, and the
// squared distance to it.
struct Nearest {
    double t = 0;
    double distance2 = 0;
};

Nearest nearest(Vec3 p, Vec3 a, Vec3 b) {
    const double dx = static_cast<double>(b[0]) - a[0];
    const double dy = static_cast<double>(b[1]) - a[1];
    const double px = static_cast<double>(p[0]) - a[0];
    const double py = static_cast<double>(p[1]) - a[1];
    const double dxx = dx * dx;
    const double dyy = dy * dy;
    const double length2 = dxx + dyy;
    double t = 0;
    if (length2 > 0) {
        const double along_x = px * dx;
        const double along_y = py * dy;
        t = std::clamp((along_x + along_y) / length2, 0.0, 1.0);
    }
    const double tx = dx * t;
    const double ty = dy * t;
    const double ex = tx - px;
    const double ey = ty - py;
    const double exx = ex * ex;
    const double eyy = ey * ey;
    return {t, exx + eyy};
}

// Where segments a-b and c-d cross in x and y, strictly inside both, as fractions of each.
bool crossing(Vec3 a, Vec3 b, Vec3 c, Vec3 d, double& t, double& u) {
    const double r0 = static_cast<double>(b[0]) - a[0];
    const double r1 = static_cast<double>(b[1]) - a[1];
    const double s0 = static_cast<double>(d[0]) - c[0];
    const double s1 = static_cast<double>(d[1]) - c[1];
    const double rs0 = r0 * s1;
    const double rs1 = r1 * s0;
    const double denominator = rs0 - rs1;
    if (denominator == 0) return false;
    const double q0 = static_cast<double>(c[0]) - a[0];
    const double q1 = static_cast<double>(c[1]) - a[1];
    const double qs0 = q0 * s1;
    const double qs1 = q1 * s0;
    const double qr0 = q0 * r1;
    const double qr1 = q1 * r0;
    t = (qs0 - qs1) / denominator;
    u = (qr0 - qr1) / denominator;
    return t > 0 && t < 1 && u > 0 && u < 1;
}

// A point moved sideways in x and y: to the right of the direction from a to b by offset.
Vec3 right_of(Vec3 point, Vec3 a, Vec3 b, float offset) {
    const double dx = static_cast<double>(b[0]) - a[0];
    const double dy = static_cast<double>(b[1]) - a[1];
    const double dxx = dx * dx;
    const double dyy = dy * dy;
    const double length = std::sqrt(dxx + dyy);
    if (length == 0) return point;
    const double nx = dy / length * offset;
    const double ny = -dx / length * offset;
    return {static_cast<float>(point[0] + nx), static_cast<float>(point[1] + ny), point[2]};
}

// Where the lanes of two segments that meet at a point cross, given the nearest point of each lane
// to it. Where the segments run nearly in one line, or back, so that the lanes cross far off or
// nowhere, halfway between the two (chosen).
Vec3 lanes_cross(Vec3 at, Vec3 in, Vec3 out) {
    const double ax = static_cast<double>(in[0]) - at[0], ay = static_cast<double>(in[1]) - at[1];
    const double bx = static_cast<double>(out[0]) - at[0], by = static_cast<double>(out[1]) - at[1];
    const double axx = ax * ax, ayy = ay * ay, bxx = bx * bx, byy = by * by;
    const double a2 = axx + ayy, b2 = bxx + byy;
    const double axby = ax * by, aybx = ay * bx;
    const double turned = axby - aybx;
    if (std::abs(turned) <= 0.05 * std::sqrt(a2) * std::sqrt(b2) || a2 == 0 || b2 == 0) {
        return {static_cast<float>(at[0] + (ax + bx) / 2), static_cast<float>(at[1] + (ay + by) / 2), at[2]};
    }
    const double xa = a2 * by, xb = b2 * ay, ya = b2 * ax, yb = a2 * bx;
    return {static_cast<float>(at[0] + (xa - xb) / turned), static_cast<float>(at[1] + (ya - yb) / turned), at[2]};
}

// Union-find over network nodes. A joined end takes the position of the point it joins.
struct Joins {
    std::vector<std::uint32_t> parent;
    std::uint32_t find(std::uint32_t node) {
        while (parent[node] != node) node = parent[node] = parent[parent[node]];
        return node;
    }
};
}

bool inside(const std::vector<std::array<float, 2>>& outline, Vec3 point) {
    const double x = point[0], y = point[1];
    bool in = false;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const bool above_i = outline[i][1] > point[1], above_j = outline[j][1] > point[1];
        if (above_i == above_j) continue;
        // The edge from its lower end to its upper end, and the point strictly to its left:
        // (upper - lower) x (point - lower) > 0. Each product is its own statement so that Clang
        // cannot fuse it with the comparison into one rounding.
        const std::array<float, 2>& lower = above_i ? outline[j] : outline[i];
        const std::array<float, 2>& upper = above_i ? outline[i] : outline[j];
        const double across = (static_cast<double>(upper[0]) - lower[0]) * (y - lower[1]);
        const double along = (static_cast<double>(upper[1]) - lower[1]) * (x - lower[0]);
        if (across > along) in = !in;
    }
    return in;
}

float ground_height(const Heights& heights, float x, float y) {
    if (heights.values.empty()) return 0;
    const std::uint32_t columns = heights.columns, rows = heights.rows;
    // As content::E4mMap::ground_point: 32768 units centred on the origin, first row at the largest y.
    const auto clamp = [](double value, std::uint32_t count) { return std::clamp(value, 0.0, static_cast<double>(count - 1)); };
    const double column = clamp((static_cast<double>(x) + 16384) / 32768 * (columns - 1), columns);
    const double row = clamp((16384 - static_cast<double>(y)) / 32768 * (rows - 1), rows);
    const auto c0 = static_cast<std::uint32_t>(column), r0 = static_cast<std::uint32_t>(row);
    const std::uint32_t c1 = std::min(c0 + 1, columns - 1), r1 = std::min(r0 + 1, rows - 1);
    const auto z = [&](std::uint32_t c, std::uint32_t r) { return static_cast<double>(heights.values[std::size_t{r} * columns + c]) / 16 - 2032; };
    const double fc = column - c0, fr = row - r0;
    // Each product is its own statement, so that Clang cannot fuse it with the sum (world.cpp).
    const double top_rise = (z(c1, r0) - z(c0, r0)) * fc;
    const double top = z(c0, r0) + top_rise;
    const double bottom_rise = (z(c1, r1) - z(c0, r1)) * fc;
    const double bottom = z(c0, r1) + bottom_rise;
    const double rise = (bottom - top) * fr;
    return static_cast<float>(top + rise);
}

bool covers(const Area& area, Vec3 point) {
    if (point[0] < area.box[0] || point[1] < area.box[1] || point[0] > area.box[2] || point[1] > area.box[3]) return false;
    if (point[2] < area.bottom || point[2] > area.top) return false;
    return inside(area.outline, point);
}

NearestSegment nearest_segment(const std::vector<Vec3>& points, bool closed, Vec3 point) {
    NearestSegment best{std::numeric_limits<double>::infinity(), 0};
    const std::size_t segments = closed ? points.size() : points.size() - 1;
    for (std::size_t k = 0; k < segments; ++k) {
        const std::uint32_t end = static_cast<std::uint32_t>((k + 1) % points.size());
        const Nearest found = nearest(point, points[k], points[end]);
        if (found.distance2 < best.distance2) best = {found.distance2, !closed && k == 0 && found.t == 0 ? 0 : end};
    }
    return best;
}

void split(const std::vector<Area>& areas, Vec3 a, Vec3 b, std::vector<Piece>& pieces, std::vector<std::uint32_t>& covered) {
    const double length = length_of(a, b);
    std::vector<double> cuts{0, 1};
    const float low_x = std::min(a[0], b[0]), high_x = std::max(a[0], b[0]), low_y = std::min(a[1], b[1]), high_y = std::max(a[1], b[1]);
    std::vector<std::uint32_t> near;
    for (std::uint32_t i = 0; i < areas.size(); ++i) {
        const Area& area = areas[i];
        if (high_x < area.box[0] || high_y < area.box[1] || low_x > area.box[2] || low_y > area.box[3]) continue;
        near.push_back(i);
        const std::vector<std::array<float, 2>>& outline = area.outline;
        for (std::size_t k = 0, j = outline.size() - 1; k < outline.size(); j = k++) {
            double t = 0, u = 0;
            if (crossing(a, b, Vec3{outline[j][0], outline[j][1], 0}, Vec3{outline[k][0], outline[k][1], 0}, t, u)) cuts.push_back(t);
        }
    }
    std::ranges::sort(cuts);
    std::vector<std::uint32_t> previous;
    bool first = true;
    for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
        if (cuts[k + 1] <= cuts[k]) continue;
        const Vec3 middle = lerp(a, b, (cuts[k] + cuts[k + 1]) / 2);
        std::vector<std::uint32_t> here;
        for (const std::uint32_t i : near) {
            if (covers(areas[i], middle)) here.push_back(i);
        }
        const double part = (cuts[k + 1] - cuts[k]) * length;
        if (!first && here == previous) {
            pieces.back().length += part;
            continue;
        }
        pieces.push_back({part, static_cast<std::uint32_t>(covered.size()), static_cast<std::uint32_t>(here.size())});
        covered.insert(covered.end(), here.begin(), here.end());
        previous = std::move(here);
        first = false;
    }
    if (first) pieces.push_back({0, static_cast<std::uint32_t>(covered.size()), 0});
}

std::int32_t find_terrain(const std::vector<content::TerrainRule>& rules, std::string_view name) {
    const auto same = [](std::string_view x, std::string_view y) {
        return std::ranges::equal(x, y, [](char p, char q) { return std::tolower(static_cast<unsigned char>(p)) == std::tolower(static_cast<unsigned char>(q)); });
    };
    for (std::size_t i = 0; i < rules.size(); ++i) {
        if (same(rules[i].name, name)) return static_cast<std::int32_t>(i);
    }
    return -1;
}

float area_factor(const Navigation& navigation, const std::vector<std::int32_t>& terrains, content::MoverClass mover, std::uint32_t area) {
    const std::int32_t terrain = terrains[area];
    if (terrain < 0) return 1;
    const std::optional<float>& value = navigation.rules[static_cast<std::size_t>(terrain)].factors[static_cast<std::size_t>(mover)];
    return value ? *value : 1;
}

float factor_at(const Navigation& navigation, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 point) {
    float factor = 1;
    for (std::uint32_t i = 0; i < navigation.areas.size(); ++i) {
        if (covers(navigation.areas[i], point)) factor = std::min(factor, area_factor(navigation, terrains, mover, i));
    }
    return factor;
}

Network build_network(const std::vector<content::E4mStreet>& streets, bool water, const std::vector<Area>& areas) {
    struct Segment {
        std::uint32_t street = 0, index = 0;  // The street and its point the segment starts at.
        std::uint32_t a = 0, b = 0;           // Nodes.
        float offset = 0;
        std::vector<std::pair<double, std::uint32_t>> cuts;  // Nodes along it, by fraction of the way.
    };
    Network network;
    std::vector<Segment> segments;
    std::vector<std::array<std::uint32_t, 2>> ends;  // The first and last node of each street taken.
    std::vector<std::array<std::uint32_t, 2>> end_segments;
    for (std::uint32_t s = 0; s < streets.size(); ++s) {
        const content::E4mStreet& street = streets[s];
        // The one closed street among the installed maps has no lane offset for its closing
        // segment, so a closed street is driven as an open one (chosen without evidence).
        if (street.water != water || street.points.size() < 2) continue;
        const auto first_node = static_cast<std::uint32_t>(network.nodes.size());
        network.nodes.insert(network.nodes.end(), street.points.begin(), street.points.end());
        const auto first_segment = static_cast<std::uint32_t>(segments.size());
        for (std::uint32_t i = 0; i + 1 < street.points.size(); ++i) {
            segments.push_back({s, i, first_node + i, first_node + i + 1, street.lane_offsets[i], {}});
        }
        ends.push_back({first_node, static_cast<std::uint32_t>(network.nodes.size() - 1)});
        end_segments.push_back({first_segment, static_cast<std::uint32_t>(segments.size() - 1)});
    }
    Joins joins{std::vector<std::uint32_t>(network.nodes.size())};
    std::iota(joins.parent.begin(), joins.parent.end(), 0u);
    const auto node_at = [&](Segment& segment, double t) {
        if (t <= 0) return segment.a;
        if (t >= 1) return segment.b;
        network.nodes.push_back(lerp(network.nodes[segment.a], network.nodes[segment.b], t));
        joins.parent.push_back(static_cast<std::uint32_t>(network.nodes.size() - 1));
        const auto node = static_cast<std::uint32_t>(network.nodes.size() - 1);
        segment.cuts.emplace_back(t, node);
        return node;
    };

    // Ends that lie near another street join it at the nearest point. A street's own two segments
    // nearest the end are left out, so that a street cannot join itself at its end.
    for (std::size_t e = 0; e < ends.size(); ++e) {
        for (int side = 0; side < 2; ++side) {
            const std::uint32_t end = ends[e][side];
            const Vec3 point = network.nodes[end];
            const std::uint32_t own = end_segments[e][side];
            std::size_t best = segments.size();
            Nearest found{0, join_distance * join_distance};
            for (std::size_t k = 0; k < segments.size(); ++k) {
                const Segment& segment = segments[k];
                if (segment.street == segments[own].street && (k + 1 >= own && k <= own + 1)) continue;
                const Nearest candidate = nearest(point, network.nodes[segment.a], network.nodes[segment.b]);
                if (candidate.distance2 > found.distance2 || (candidate.distance2 == found.distance2 && best < segments.size())) continue;
                const float z = lerp(network.nodes[segment.a], network.nodes[segment.b], candidate.t)[2];
                if (std::abs(static_cast<double>(z) - point[2]) > join_height) continue;
                best = k;
                found = candidate;
            }
            if (best == segments.size()) continue;
            const std::uint32_t target = node_at(segments[best], found.t);
            joins.parent[joins.find(end)] = joins.find(target);
        }
    }
    // Streets that cross join there, unless one passes over the other.
    for (std::size_t i = 0; i < segments.size(); ++i) {
        for (std::size_t j = i + 1; j < segments.size(); ++j) {
            if (segments[i].street == segments[j].street) continue;
            const Vec3 a = network.nodes[segments[i].a], b = network.nodes[segments[i].b];
            const Vec3 c = network.nodes[segments[j].a], d = network.nodes[segments[j].b];
            if (std::max(a[0], b[0]) < std::min(c[0], d[0]) || std::max(c[0], d[0]) < std::min(a[0], b[0]) || std::max(a[1], b[1]) < std::min(c[1], d[1]) ||
                std::max(c[1], d[1]) < std::min(a[1], b[1])) {
                continue;
            }
            double t = 0, u = 0;
            if (!crossing(a, b, c, d, t, u)) continue;
            if (std::abs(static_cast<double>(lerp(a, b, t)[2]) - lerp(c, d, u)[2]) > join_height) continue;
            const std::uint32_t node = node_at(segments[i], t);
            segments[j].cuts.emplace_back(u, node);
        }
    }

    // Stretches between consecutive nodes along each segment, each with a lane either way.
    std::vector<std::uint32_t> degree(network.nodes.size());
    for (Segment& segment : segments) {
        std::ranges::stable_sort(segment.cuts, {}, &std::pair<double, std::uint32_t>::first);
        std::vector<std::uint32_t> along{joins.find(segment.a)};
        for (const auto& cut : segment.cuts) along.push_back(joins.find(cut.second));
        along.push_back(joins.find(segment.b));
        const Vec3 a = network.nodes[segment.a], b = network.nodes[segment.b];
        for (std::size_t k = 0; k + 1 < along.size(); ++k) {
            const std::uint32_t u = along[k], v = along[k + 1];
            if (u == v) continue;
            const Vec3 p = network.nodes[u], q = network.nodes[v];
            const auto index = static_cast<std::uint32_t>(network.lanes.size());
            Lane forward{u, v, index + 1, {right_of(p, a, b, segment.offset), right_of(q, a, b, segment.offset), 0, 0, 0}, 0, 0};
            Lane back{v, u, index, {right_of(q, b, a, segment.offset), right_of(p, b, a, segment.offset), 0, 0, 0}, 0, 0};
            network.lanes.push_back(forward);
            network.lanes.push_back(back);
            ++degree[u];
            ++degree[v];
        }
    }
    const auto measure = [&](Stretch& stretch) {
        stretch.length = length_of(stretch.start, stretch.end);
        stretch.first = static_cast<std::uint32_t>(network.pieces.size());
        split(areas, stretch.start, stretch.end, network.pieces, network.covers);
        stretch.count = static_cast<std::uint32_t>(network.pieces.size()) - stretch.first;
    };
    for (Lane& lane : network.lanes) measure(lane.stretch);
    // Lanes leaving each node, in lane order.
    std::vector<std::vector<std::uint32_t>> leaving(network.nodes.size());
    for (std::uint32_t l = 0; l < network.lanes.size(); ++l) leaving[network.lanes[l].from].push_back(l);
    // Any turn at a node, but back along the same stretch only where the street ends without
    // joining another, a dead end (chosen without evidence, probe 18).
    for (Lane& lane : network.lanes) {
        lane.first_turn = static_cast<std::uint32_t>(network.turns.size());
        for (const std::uint32_t next : leaving[lane.to]) {
            if (next == lane.reverse && degree[lane.to] > 1) continue;
            Turn turn{next, {lane.stretch.end, network.lanes[next].stretch.start, 0, 0, 0}};
            measure(turn.stretch);
            network.turns.push_back(turn);
        }
        lane.turns = static_cast<std::uint32_t>(network.turns.size()) - lane.first_turn;
    }
    for (std::uint32_t n = 0; n < network.nodes.size(); ++n) network.nodes[n] = network.nodes[joins.find(n)];
    return network;
}

Navigation build_navigation(const content::E4mMap& map, std::vector<content::TerrainRule> rules) {
    Navigation navigation;
    navigation.rules = std::move(rules);
    navigation.heights = {map.height_columns, map.height_rows, map.heights};
    for (const content::E4mVirtualObject& object : map.virtual_objects) {
        if (object.points.size() < 3) continue;
        Area area{object.id, object.name, {}, std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(),
                  {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()}};
        for (const auto& point : object.points) {
            area.outline.push_back({point[0], point[1]});
            area.bottom = std::min(area.bottom, point[2]);
            area.top = std::max(area.top, point[2]);
            area.box = {std::min(area.box[0], point[0]), std::min(area.box[1], point[1]), std::max(area.box[2], point[0]), std::max(area.box[3], point[1])};
        }
        area.bottom -= area_below;
        area.top += object.height;
        navigation.areas.push_back(std::move(area));
        navigation.terrains.push_back(find_terrain(navigation.rules, object.terrain));
    }
    navigation.land = build_network(map.streets, false, navigation.areas);
    navigation.water = build_network(map.streets, true, navigation.areas);

    for (const content::E4mPath& path : map.paths) {
        if (path.points.size() < 2) continue;
        PathLine line{path.id, path.name, path.mode, path.speed, path.delete_at_end, path.points, {}};
        const std::vector<Vec3>& points = path.points;
        const std::size_t count = points.size();
        // The segment that leaves point k ends at the next one; the last point of an open path has
        // none, nor has its first one that comes to it.
        const auto lane_point = [&](std::size_t k, bool reversed) {
            const std::size_t after = (k + 1) % count, before = (k + count - 1) % count;
            const Vec3 at = points[k];
            const bool leaves = path.closed || k + 1 < count, comes = path.closed || k > 0;
            const Vec3 out = right_of(at, reversed ? points[after] : at, reversed ? at : points[after], leaves ? path.lane_offsets[k] : 0);
            const Vec3 in = right_of(at, reversed ? at : points[before], reversed ? points[before] : at, comes ? path.lane_offsets[before] : 0);
            if (!leaves) return in;
            return comes ? lanes_cross(at, in, out) : out;
        };
        for (std::size_t k = 0; k < count; ++k) line.lane[0].push_back(lane_point(k, false));
        for (std::size_t k = count; k-- > 0;) line.lane[1].push_back(lane_point(k, true));
        navigation.paths.push_back(std::move(line));
    }
    return navigation;
}

StreetRoute route_streets(const Navigation& navigation, const Network& network, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to,
                          const GroundTest* ground) {
    constexpr double never = std::numeric_limits<double>::infinity();
    constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
    StreetRoute result;
    // Areas closed to the mover that it stands in do not hold it: it may drive out of them.
    std::vector<std::uint32_t> ignored;
    for (std::uint32_t i = 0; i < navigation.areas.size(); ++i) {
        if (covers(navigation.areas[i], from) && area_factor(navigation, terrains, mover, i) == 0) ignored.push_back(i);
    }
    bool blocked = false;
    // The time to drive from begin to end along pieces, in units of length at full speed, or
    // never if a part of it is closed to the mover.
    const auto cost = [&](const std::vector<Piece>& pieces, const std::vector<std::uint32_t>& covered, std::uint32_t first, std::uint32_t count, double begin, double end) {
        double total = 0, at = 0;
        for (std::uint32_t k = first; k < first + count; ++k) {
            const Piece& piece = pieces[k];
            const double low = std::max(at, begin), high = std::min(at + piece.length, end);
            at += piece.length;
            if (high <= low) continue;
            float factor = 1;
            for (std::uint32_t c = piece.first; c < piece.first + piece.count; ++c) {
                if (std::ranges::find(ignored, covered[c]) == ignored.end()) factor = std::min(factor, area_factor(navigation, terrains, mover, covered[c]));
            }
            if (factor == 0) {
                blocked = true;
                return never;
            }
            total += (high - low) / factor;
        }
        return total;
    };
    const auto along = [&](const Stretch& stretch, double begin, double end) { return cost(network.pieces, network.covers, stretch.first, stretch.count, begin, end); };
    const auto leg = [&](Vec3 a, Vec3 b) {
        std::vector<Piece> pieces;
        std::vector<std::uint32_t> covered;
        split(navigation.areas, a, b, pieces, covered);
        return cost(pieces, covered, 0, static_cast<std::uint32_t>(pieces.size()), 0, never);
    };
    // Where a lane of a stretch meets the perpendicular through a point's nearest point on it.
    const auto fraction = [&](std::uint32_t lane, std::uint32_t stretch, double t) { return lane == stretch ? t : 1 - t; };
    const auto point_on = [&](std::uint32_t lane, double u) { return lerp(network.lanes[lane].stretch.start, network.lanes[lane].stretch.end, u); };
    // The stretch nearest a point in x and y that a straight line reaches, to or from one of its
    // lanes, without crossing an area closed to the mover, the first of equals, and the fraction
    // of the way along it from its first node (chosen without evidence, probe 18). Without one
    // the mover cannot join the streets.
    const auto reachable_stretch = [&](Vec3 point, bool leaving) -> std::optional<std::pair<std::uint32_t, double>> {
        std::vector<std::pair<Nearest, std::uint32_t>> stretches;
        for (std::uint32_t l = 0; l < network.lanes.size(); l += 2) stretches.emplace_back(nearest(point, network.nodes[network.lanes[l].from], network.nodes[network.lanes[l].to]), l);
        std::ranges::sort(stretches, [](const auto& a, const auto& b) { return std::pair(a.first.distance2, a.second) < std::pair(b.first.distance2, b.second); });
        std::optional<std::pair<std::uint32_t, double>> straight;
        int tries = 0;
        for (const auto& [found, stretch] : stretches) {
            for (const std::uint32_t lane : {stretch, stretch + 1}) {
                const Vec3 on = point_on(lane, fraction(lane, stretch, found.t));
                if ((leaving ? leg(point, on) : leg(on, point)) == never) continue;
                if (!straight) straight = std::pair{stretch, found.t};
                if (!ground) return straight;
                if (leaving ? (*ground)(point, on) : (*ground)(on, point)) return std::pair{stretch, found.t};
                ++tries;
                break;
            }
            if (tries == ground_tries) break;
        }
        return straight;
    };

    const auto joined = reachable_stretch(from, true);
    const auto left = reachable_stretch(to, false);
    if (!joined || !left) {
        result.failure = "every way along the streets crosses an area its class may not enter";
        return result;
    }
    const auto [entry, entry_t] = *joined;
    const auto [exit, exit_t] = *left;
    std::vector<double> lane_cost(network.lanes.size());
    for (std::size_t l = 0; l < network.lanes.size(); ++l) lane_cost[l] = along(network.lanes[l].stretch, 0, never);
    // The time to reach the end of each lane, and the lane it was reached from; none for a lane
    // entered from the start.
    std::vector<double> distance(network.lanes.size(), never);
    std::vector<std::uint32_t> source(network.lanes.size(), none);
    std::vector<bool> done(network.lanes.size());
    using Item = std::pair<double, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    double best = never;
    std::uint32_t best_lane = none;    // The lane the route leaves the street from,
    std::uint32_t best_source = none;  // the lane it turns into it from,
    bool direct = false;               // or none: from the entry lane straight to the exit on it.
    for (const std::uint32_t lane : {entry, entry + 1}) {
        const Stretch& stretch = network.lanes[lane].stretch;
        const double u = fraction(lane, entry, entry_t);
        const double start = leg(from, point_on(lane, u));
        if (start == never) continue;
        const double rest = along(stretch, u * stretch.length, never);
        if (start + rest < distance[lane]) {
            distance[lane] = start + rest;
            queue.emplace(distance[lane], lane);
        }
        if (lane != exit && lane != exit + 1) continue;
        const double v = fraction(lane, exit, exit_t);
        if (v < u) continue;
        const double through = along(stretch, u * stretch.length, v * stretch.length);
        const double off = leg(point_on(lane, v), to);
        if (start + through + off < best) {
            best = start + through + off;
            best_lane = lane;
            direct = true;
        }
    }
    std::array<double, 2> leave{never, never};  // From the start of each exit lane to the target.
    for (const std::uint32_t lane : {exit, exit + 1}) {
        const double v = fraction(lane, exit, exit_t);
        const double on = along(network.lanes[lane].stretch, 0, v * network.lanes[lane].stretch.length);
        if (on == never) continue;
        const double off = leg(point_on(lane, v), to);
        if (off != never) leave[lane - exit] = on + off;
    }
    while (!queue.empty()) {
        const auto [at, lane] = queue.top();
        queue.pop();
        if (done[lane] || at > distance[lane]) continue;
        if (at >= best) break;
        done[lane] = true;
        const Lane& here = network.lanes[lane];
        for (std::uint32_t t = here.first_turn; t < here.first_turn + here.turns; ++t) {
            const Turn& turn = network.turns[t];
            const double turning = along(turn.stretch, 0, never);
            if (turning == never) continue;
            if ((turn.to == exit || turn.to == exit + 1) && leave[turn.to - exit] != never && at + turning + leave[turn.to - exit] < best) {
                best = at + turning + leave[turn.to - exit];
                best_lane = turn.to;
                best_source = lane;
                direct = false;
            }
            if (lane_cost[turn.to] == never || done[turn.to]) continue;
            const double reached = at + turning + lane_cost[turn.to];
            if (reached < distance[turn.to]) {
                distance[turn.to] = reached;
                source[turn.to] = lane;
                queue.emplace(reached, turn.to);
            }
        }
    }
    if (best_lane == none) {
        result.failure = blocked ? "every way along the streets crosses an area its class may not enter" : "no street joins the start to the target";
        return result;
    }

    // The lanes driven, from the entry lane to the exit lane. The first was entered from the start.
    std::vector<std::uint32_t> lanes{best_lane};
    if (!direct) {
        for (std::uint32_t lane = best_source; lane != none; lane = source[lane]) lanes.push_back(lane);
        std::ranges::reverse(lanes);
    }
    std::vector<Vec3> via{point_on(lanes.front(), fraction(lanes.front(), entry, entry_t))};
    for (std::size_t k = 0; k + 1 < lanes.size(); ++k) {
        via.push_back(network.lanes[lanes[k]].stretch.end);
        via.push_back(network.lanes[lanes[k + 1]].stretch.start);
    }
    via.push_back(point_on(lanes.back(), fraction(lanes.back(), exit, exit_t)));
    via.push_back(to);
    result.onto = length_of(from, via.front());
    Vec3 last = from;
    for (const Vec3& point : via) {
        if (point == last) continue;
        result.length += length_of(last, point);
        result.via.push_back(point);
        last = point;
    }
    if (result.via.empty()) result.via.push_back(to);
    return result;
}
}
