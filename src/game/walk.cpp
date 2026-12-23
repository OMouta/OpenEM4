#include "game/walk.hpp"
#include <DetourAlloc.h>
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>
#include <RecastAlloc.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace game {
namespace {
// Recast's axes are the map's x, then up, then the map's -y: a quarter turn, so that ground
// counter-clockwise seen from above faces up in both.
void to_recast(Vec3 point, float* out) {
    out[0] = point[0];
    out[1] = point[2];
    out[2] = -point[1];
}
Vec3 from_recast(const float* point) { return {point[0], -point[2], point[1]}; }

// How far a route's ends may move onto the mesh: across, and up or down (chosen without
// evidence, probe 25).
constexpr float snap_across = 200, snap_up = 400;
// Search bounds. A route through more polygons than this, or a search through more nodes, fails.
constexpr int max_polygons = 16384, max_corners = 4096, max_nodes = 65535;

// An obstacle's footprint as Recast marks it: the hull of its corners seen from above, grown by
// half a cell each way so that every cell it overlaps has its centre inside, in Recast's x and z.
struct Footprint {
    std::vector<float> outline;  // x, y and z per point; y is not read.
    std::array<float, 4> box{};  // Least x and z, then greatest, in Recast's axes.
    float bottom = 0, top = 0;   // In map z.
};

// The convex hull of points in x and y, counter-clockwise from the least point (Andrew's
// monotone chain). Equal points are kept once.
std::vector<std::array<double, 2>> hull(std::vector<std::array<double, 2>> points) {
    std::ranges::sort(points);
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3) return points;
    const auto turn = [](const std::array<double, 2>& o, const std::array<double, 2>& a, const std::array<double, 2>& b) {
        const double first = (a[0] - o[0]) * (b[1] - o[1]);
        const double second = (a[1] - o[1]) * (b[0] - o[0]);
        return first - second;
    };
    std::vector<std::array<double, 2>> out(points.size() * 2);
    std::size_t k = 0;
    for (const auto& point : points) {
        while (k >= 2 && turn(out[k - 2], out[k - 1], point) <= 0) --k;
        out[k++] = point;
    }
    for (std::size_t i = points.size() - 1, lower = k + 1; i-- > 0;) {
        while (k >= lower && turn(out[k - 2], out[k - 1], points[i]) <= 0) --k;
        out[k++] = points[i];
    }
    out.resize(k - 1);
    return out;
}

Footprint footprint(const std::array<Vec3, 8>& corners, float cell) {
    std::vector<std::array<double, 2>> points;
    Footprint made;
    made.bottom = std::numeric_limits<float>::max();
    made.top = std::numeric_limits<float>::lowest();
    const double half = cell / 2.0;
    for (const Vec3& corner : corners) {
        for (const double dx : {-half, half}) {
            for (const double dy : {-half, half}) points.push_back({corner[0] + dx, corner[1] + dy});
        }
        made.bottom = std::min(made.bottom, corner[2]);
        made.top = std::max(made.top, corner[2]);
    }
    made.box = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    for (const auto& point : hull(std::move(points))) {
        const float x = static_cast<float>(point[0]), z = static_cast<float>(-point[1]);
        made.outline.insert(made.outline.end(), {x, 0, z});
        made.box = {std::min(made.box[0], x), std::min(made.box[1], z), std::max(made.box[2], x), std::max(made.box[3], z)};
    }
    return made;
}

// Recast's working data for one tile, freed when it is done.
struct Working {
    rcHeightfield* field = nullptr;
    rcCompactHeightfield* compact = nullptr;
    rcContourSet* contours = nullptr;
    rcPolyMesh* polygons = nullptr;
    Working() = default;
    Working(const Working&) = delete;
    Working& operator=(const Working&) = delete;
    ~Working() {
        rcFreeHeightField(field);
        rcFreeCompactHeightfield(compact);
        rcFreeContourSet(contours);
        rcFreePolyMesh(polygons);
    }
};

// A tile as Detour takes it, with the areas each of its area numbers stands for.
struct Tile {
    std::unique_ptr<unsigned char, void (*)(void*)> data{nullptr, dtFree};
    int size = 0;
    std::vector<std::vector<std::uint32_t>> covers;
    std::size_t polygons = 0;
};

struct Grid {
    int columns = 0, rows = 0;
    std::array<float, 3> origin{};  // Recast's least corner.
    float size = 0;                 // Of a tile, in map units.
};

std::runtime_error failed(const char* step, int tile_x, int tile_z) {
    return std::runtime_error(std::string(step) + " failed for tile (" + std::to_string(tile_x) + ", " + std::to_string(tile_z) + ")");
}

// Turns a tile's polygons into the form Detour takes.
void store(Tile& tile, rcPolyMesh& mesh, const Agent& agent, int tile_x, int tile_z) {
    for (int i = 0; i < mesh.npolys; ++i) mesh.flags[i] = 1;
    dtNavMeshCreateParams params;
    std::memset(&params, 0, sizeof params);
    params.verts = mesh.verts;
    params.vertCount = mesh.nverts;
    params.polys = mesh.polys;
    params.polyAreas = mesh.areas;
    params.polyFlags = mesh.flags;
    params.polyCount = mesh.npolys;
    params.nvp = mesh.nvp;
    params.walkableHeight = agent.height;
    params.walkableRadius = agent.radius;
    params.walkableClimb = agent.climb;
    params.tileX = tile_x;
    params.tileY = tile_z;
    rcVcopy(params.bmin, mesh.bmin);
    rcVcopy(params.bmax, mesh.bmax);
    params.cs = agent.cell;
    params.ch = agent.cell_height;
    params.buildBvTree = true;
    unsigned char* data = nullptr;
    if (!dtCreateNavMeshData(&params, &data, &tile.size)) throw failed("dtCreateNavMeshData", tile_x, tile_z);
    tile.data.reset(data);
    tile.polygons = static_cast<std::size_t>(mesh.npolys);
}

Tile build_tile(const WalkInput& input, const Agent& agent, const Grid& grid, const std::vector<Footprint>& footprints, int tile_x, int tile_z) {
    const auto fail = [&](const char* step) { return failed(step, tile_x, tile_z); };
    rcContext context(false);
    const int radius = static_cast<int>(std::ceil(agent.radius / agent.cell));
    const int height = static_cast<int>(std::ceil(agent.height / agent.cell_height));
    const int climb = static_cast<int>(std::floor(agent.climb / agent.cell_height));
    const int border = radius + 3;
    const float pad = static_cast<float>(border) * agent.cell;
    float least[3]{grid.origin[0] + static_cast<float>(tile_x) * grid.size - pad, 0, grid.origin[2] + static_cast<float>(tile_z) * grid.size - pad};
    float most[3]{grid.origin[0] + static_cast<float>(tile_x + 1) * grid.size + pad, 0, grid.origin[2] + static_cast<float>(tile_z + 1) * grid.size + pad};

    // The ground: two triangles for each cell of the height grid the tile's square touches, or
    // one flat square at z 0 without a grid.
    std::vector<float> vertices;
    std::vector<int> triangles;
    const Heights& heights = *input.heights;
    if (heights.values.empty()) {
        for (const auto& [x, z] : {std::pair{least[0], least[2]}, std::pair{most[0], least[2]}, std::pair{most[0], most[2]}, std::pair{least[0], most[2]}}) {
            vertices.insert(vertices.end(), {x, 0, z});
        }
        triangles = {0, 3, 2, 0, 2, 1};
    } else {
        const auto index = [](float coordinate, std::uint32_t count) { return static_cast<double>(coordinate + 16384) / 32768 * (count - 1); };
        const auto clamp = [](double value, std::uint32_t count) { return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(count - 1))); };
        const int first_column = clamp(std::floor(index(least[0], heights.columns)), heights.columns);
        const int last_column = clamp(std::ceil(index(most[0], heights.columns)), heights.columns);
        // Rows run from the largest y, which is Recast's least z.
        const int first_row = clamp(std::floor(index(least[2], heights.rows)), heights.rows);
        const int last_row = clamp(std::ceil(index(most[2], heights.rows)), heights.rows);
        const int across = last_column - first_column + 1;
        for (int row = first_row; row <= last_row; ++row) {
            for (int column = first_column; column <= last_column; ++column) {
                constexpr float side = 32768;
                const Vec3 point{-side / 2 + side * static_cast<float>(column) / static_cast<float>(heights.columns - 1),
                                 side / 2 - side * static_cast<float>(row) / static_cast<float>(heights.rows - 1),
                                 static_cast<float>(heights.values[static_cast<std::size_t>(row) * heights.columns + static_cast<std::size_t>(column)]) / 16 - 2032};
                float at[3];
                to_recast(point, at);
                vertices.insert(vertices.end(), at, at + 3);
            }
        }
        for (int row = 0; row + first_row < last_row; ++row) {
            for (int column = 0; column + first_column < last_column; ++column) {
                // The cell's corners: top left (smaller row) and so on, counter-clockwise from above.
                const int top_left = row * across + column, top_right = top_left + 1, bottom_left = top_left + across, bottom_right = bottom_left + 1;
                triangles.insert(triangles.end(), {bottom_left, bottom_right, top_right, bottom_left, top_right, top_left});
            }
        }
    }
    Tile tile;
    if (triangles.empty()) return tile;
    least[1] = std::numeric_limits<float>::max();
    most[1] = std::numeric_limits<float>::lowest();
    for (std::size_t i = 1; i < vertices.size(); i += 3) {
        least[1] = std::min(least[1], vertices[i] - 1);
        most[1] = std::max(most[1], vertices[i] + 1);
    }

    // Flat ground that nothing closes and no area marks becomes the one square Recast would make of
    // it, less the mover's radius at the ground's edge: most of a map's tiles beyond its middle.
    const bool flat = most[1] - least[1] <= 2;
    const bool clear = std::ranges::none_of(footprints, [&](const Footprint& obstacle) {
        return obstacle.box[0] <= most[0] && obstacle.box[2] >= least[0] && obstacle.box[1] <= most[2] && obstacle.box[3] >= least[2];
    }) && (!input.areas || std::ranges::none_of(*input.areas, [&](const Area& area) {
        return area.box[0] <= most[0] && area.box[2] >= least[0] && -area.box[3] <= most[2] && -area.box[1] >= least[2];
    }));
    Working work;
    if (flat && clear) {
        const auto side = [&](int index, float low, float high) {
            if (heights.values.empty()) return std::pair{0, agent.tile};
            const float begins = low + static_cast<float>(index) * grid.size;
            const int ends = static_cast<int>(std::ceil((high - begins) / agent.cell)) - radius - 1;
            return std::pair{index == 0 ? radius + 1 : 0, std::min(agent.tile, ends)};
        };
        const auto [x0, x1] = side(tile_x, input.extent[0], input.extent[2]);
        const auto [z0, z1] = side(tile_z, -input.extent[3], -input.extent[1]);
        if (x0 >= x1 || z0 >= z1) return tile;
        work.polygons = rcAllocPolyMesh();
        if (!work.polygons) throw fail("rcAllocPolyMesh");
        rcPolyMesh& mesh = *work.polygons;
        const auto room = [&]<typename T>(T*& into, std::size_t count) {
            into = static_cast<T*>(rcAlloc(count * sizeof(T), RC_ALLOC_PERM));
            if (!into) throw fail("rcAlloc");
        };
        room(mesh.verts, 4 * 3);
        room(mesh.polys, 2 * DT_VERTS_PER_POLYGON);
        room(mesh.areas, 1);
        room(mesh.flags, 1);
        mesh.nverts = 4;
        mesh.npolys = 1;
        mesh.nvp = DT_VERTS_PER_POLYGON;
        std::ranges::copy(std::array{least[0] + pad, least[1], least[2] + pad}, mesh.bmin);
        std::ranges::copy(std::array{most[0] - pad, most[1] + static_cast<float>(height) * agent.cell_height, most[2] - pad}, mesh.bmax);
        const std::array<std::array<int, 2>, 4> corners{{{x0, z1}, {x1, z1}, {x1, z0}, {x0, z0}}};
        const std::array<bool, 4> joins{z1 == agent.tile, x1 == agent.tile, z0 == 0, x0 == 0};
        std::fill_n(mesh.polys, 2 * DT_VERTS_PER_POLYGON, static_cast<unsigned short>(RC_MESH_NULL_IDX));
        for (std::size_t i = 0; i < 4; ++i) {
            mesh.verts[i * 3] = static_cast<unsigned short>(corners[i][0]);
            mesh.verts[i * 3 + 1] = 1;
            mesh.verts[i * 3 + 2] = static_cast<unsigned short>(corners[i][1]);
            mesh.polys[i] = static_cast<unsigned short>(i);
            // Recast's mark of an edge on the tile's side: its low x, high z, high x and low z as 0 to 3.
            if (joins[i]) mesh.polys[DT_VERTS_PER_POLYGON + i] = static_cast<unsigned short>(0x8000 | ((i + 1) % 4));
        }
        mesh.areas[0] = 1;
        tile.covers = {{}};
        store(tile, mesh, agent, tile_x, tile_z);
        return tile;
    }

    const int cells = agent.tile + 2 * border;
    work.field = rcAllocHeightfield();
    if (!work.field || !rcCreateHeightfield(&context, *work.field, cells, cells, least, most, agent.cell, agent.cell_height)) throw fail("rcCreateHeightfield");
    const int vertex_count = static_cast<int>(vertices.size() / 3), triangle_count = static_cast<int>(triangles.size() / 3);
    std::vector<unsigned char> walkable(static_cast<std::size_t>(triangle_count), RC_NULL_AREA);
    rcMarkWalkableTriangles(&context, agent.slope, vertices.data(), vertex_count, triangles.data(), triangle_count, walkable.data());
    if (!rcRasterizeTriangles(&context, vertices.data(), vertex_count, triangles.data(), walkable.data(), triangle_count, *work.field, climb)) throw fail("rcRasterizeTriangles");
    rcFilterLowHangingWalkableObstacles(&context, climb, *work.field);
    rcFilterLedgeSpans(&context, height, climb, *work.field);
    rcFilterWalkableLowHeightSpans(&context, height, *work.field);
    work.compact = rcAllocCompactHeightfield();
    if (!work.compact || !rcBuildCompactHeightfield(&context, height, climb, *work.field, *work.compact)) throw fail("rcBuildCompactHeightfield");
    rcCompactHeightfield& compact = *work.compact;

    // Obstacles close the ground under them up to a mover's height below their lowest corner, so
    // that a mover passes under one only with room to stand; then the ground shrinks by the
    // mover's radius away from them and from the edges.
    for (const Footprint& obstacle : footprints) {
        if (obstacle.box[0] > most[0] || obstacle.box[2] < least[0] || obstacle.box[1] > most[2] || obstacle.box[3] < least[2]) continue;
        rcMarkConvexPolyArea(&context, obstacle.outline.data(), static_cast<int>(obstacle.outline.size() / 3), obstacle.bottom - agent.height, obstacle.top, RC_NULL_AREA, compact);
    }
    if (!rcErodeWalkableArea(&context, radius, compact)) throw fail("rcErodeWalkableArea");

    // Each walkable cell gets the number of the set of areas covering it, so that polygons do not
    // straddle an area's edge and a query can rate them.
    std::vector<std::uint32_t> near;
    if (input.areas) {
        for (std::uint32_t i = 0; i < input.areas->size(); ++i) {
            const Area& area = (*input.areas)[i];
            if (area.box[0] > most[0] || area.box[2] < least[0] || -area.box[3] > most[2] || -area.box[1] < least[2]) continue;
            near.push_back(i);
        }
    }
    std::vector<std::uint32_t> here;
    for (int z = 0; z < compact.height; ++z) {
        for (int x = 0; x < compact.width; ++x) {
            const rcCompactCell& cell = compact.cells[x + z * compact.width];
            for (unsigned int i = cell.index; i < cell.index + cell.count; ++i) {
                if (compact.areas[i] == RC_NULL_AREA) continue;
                const float centre[3]{compact.bmin[0] + (static_cast<float>(x) + 0.5f) * compact.cs, compact.bmin[1] + static_cast<float>(compact.spans[i].y) * compact.ch,
                                      compact.bmin[2] + (static_cast<float>(z) + 0.5f) * compact.cs};
                const Vec3 point = from_recast(centre);
                here.clear();
                for (const std::uint32_t area : near) {
                    if (covers((*input.areas)[area], point)) here.push_back(area);
                }
                auto found = std::ranges::find(tile.covers, here);
                if (found == tile.covers.end()) {
                    if (tile.covers.size() == RC_WALKABLE_AREA) {
                        throw std::runtime_error("tile (" + std::to_string(tile_x) + ", " + std::to_string(tile_z) + ") has more than 63 sets of covering areas");
                    }
                    tile.covers.push_back(here);
                    found = tile.covers.end() - 1;
                }
                compact.areas[i] = static_cast<unsigned char>(found - tile.covers.begin() + 1);
            }
        }
    }

    // Region minimum and merge sizes and the contour error are Recast's demo values; long edges
    // are not split.
    if (!rcBuildDistanceField(&context, compact)) throw fail("rcBuildDistanceField");
    if (!rcBuildRegions(&context, compact, border, 8 * 8, 20 * 20)) throw fail("rcBuildRegions");
    work.contours = rcAllocContourSet();
    if (!work.contours || !rcBuildContours(&context, compact, 1.3f, 0, *work.contours)) throw fail("rcBuildContours");
    if (work.contours->nconts == 0) return tile;
    work.polygons = rcAllocPolyMesh();
    if (!work.polygons || !rcBuildPolyMesh(&context, *work.contours, DT_VERTS_PER_POLYGON, *work.polygons)) throw fail("rcBuildPolyMesh");
    rcPolyMesh& mesh = *work.polygons;
    if (mesh.npolys == 0) return tile;
    store(tile, mesh, agent, tile_x, tile_z);
    return tile;
}

// Rates polygons by the areas covering them: closed to the mover means not passed, a factor
// below 1 means slower, except for areas the mover stands in.
class TerrainFilter : public dtQueryFilter {
public:
    TerrainFilter(const Navigation& navigation, const WalkMesh& mesh, const std::vector<std::int32_t>& terrains, content::MoverClass mover, std::vector<std::uint32_t> ignored, bool closing)
        : navigation_(navigation), mesh_(mesh), terrains_(terrains), mover_(mover), ignored_(std::move(ignored)), closing_(closing) {}

    // The least factor of the areas covering a polygon, those the mover stands in left out.
    float factor(dtPolyRef ref, const dtPoly* poly) const {
        const std::vector<std::uint32_t>& areas = mesh_.covers[mesh_.mesh->decodePolyIdTile(ref)][poly->getArea() - 1u];
        float least = 1;
        for (const std::uint32_t area : areas) {
            if (std::ranges::find(ignored_, area) == ignored_.end()) least = std::min(least, area_factor(navigation_, terrains_, mover_, area));
        }
        return least;
    }

    bool passFilter(const dtPolyRef ref, const dtMeshTile*, const dtPoly* poly) const override { return !closing_ || factor(ref, poly) > 0; }

    float getCost(const float* from, const float* to, const dtPolyRef, const dtMeshTile*, const dtPoly*, const dtPolyRef ref, const dtMeshTile*, const dtPoly* poly, const dtPolyRef,
                  const dtMeshTile*, const dtPoly*) const override {
        const float length = dtVdist(from, to);
        const float rate = factor(ref, poly);
        return rate > 0 ? length / rate : length;
    }

private:
    const Navigation& navigation_;
    const WalkMesh& mesh_;
    const std::vector<std::int32_t>& terrains_;
    content::MoverClass mover_;
    std::vector<std::uint32_t> ignored_;
    bool closing_;
};

struct Query {
    dtNavMeshQuery* query = dtAllocNavMeshQuery();
    Query() = default;
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    ~Query() { dtFreeNavMeshQuery(query); }
};

double length_of(Vec3 a, Vec3 b) {
    double sum = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const double d = static_cast<double>(b[i]) - a[i];
        const double square = d * d;
        sum += square;
    }
    return std::sqrt(sum);
}
}

std::array<float, 4> walk_extent(const content::E4mMap& map) {
    if (map.objects.empty() && map.triggers.empty() && map.paths.empty() && map.streets.empty() && map.virtual_objects.empty()) return {};
    constexpr float edge = 16384;
    return {-edge, -edge, edge, edge};
}

std::array<Vec3, 8> place_box(const content::RouterBox& box, const content::E4mObject& object) {
    std::array<Vec3, 8> corners{};
    for (std::size_t corner = 0; corner < 8; ++corner) {
        std::array<double, 3> model{box.centre[0], box.centre[1], box.centre[2]};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double along = ((corner >> axis) & 1 ? 1.0 : -1.0) * box.half[axis];
            for (std::size_t row = 0; row < 3; ++row) {
                const double product = box.rotation[row * 3 + axis] * along;
                model[row] += product;
            }
        }
        for (std::size_t row = 0; row < 3; ++row) {
            double world = object.position[row];
            for (std::size_t k = 0; k < 3; ++k) {
                const double product = object.rotation[row * 3 + k] * model[k];
                world += product;
            }
            corners[corner][row] = static_cast<float>(world);
        }
    }
    return corners;
}

WalkMesh build_walk_mesh(const WalkInput& input, const Agent& agent, jobs::Scheduler& jobs) {
    WalkMesh result;
    result.agent = agent;
    result.mesh = {dtAllocNavMesh(), dtFreeNavMesh};
    if (!result.mesh) throw std::runtime_error("dtAllocNavMesh failed");
    Grid grid;
    grid.size = static_cast<float>(agent.tile) * agent.cell;
    const auto count = [&](float low, float high) { return std::max(1, static_cast<int>(std::ceil((high - low) / grid.size))); };
    grid.columns = count(input.extent[0], input.extent[2]);
    grid.rows = count(input.extent[1], input.extent[3]);
    // Recast's least x and z: the map's least x and greatest y.
    grid.origin = {input.extent[0], 0, -input.extent[3]};
    dtNavMeshParams params{};
    rcVcopy(params.orig, grid.origin.data());
    params.tileWidth = grid.size;
    params.tileHeight = grid.size;
    params.maxTiles = grid.columns * grid.rows;
    params.maxPolys = 1 << DT_POLY_BITS;
    if (dtStatusFailed(result.mesh->init(&params))) throw std::runtime_error("dtNavMesh::init failed for " + std::to_string(params.maxTiles) + " tiles");
    result.covers.resize(static_cast<std::size_t>(params.maxTiles));

    std::vector<Footprint> footprints;
    footprints.reserve(input.obstacles.size());
    for (const auto& corners : input.obstacles) footprints.push_back(footprint(corners, agent.cell));

    std::vector<Tile> tiles(static_cast<std::size_t>(params.maxTiles));
    jobs::parallel_for(jobs, tiles.size(), [&](std::size_t i) {
        const int x = static_cast<int>(i % static_cast<std::size_t>(grid.columns)), z = static_cast<int>(i / static_cast<std::size_t>(grid.columns));
        tiles[i] = build_tile(input, agent, grid, footprints, x, z);
    });
    for (Tile& tile : tiles) {
        if (!tile.data) continue;
        dtTileRef added = 0;
        if (dtStatusFailed(result.mesh->addTile(tile.data.get(), tile.size, DT_TILE_FREE_DATA, 0, &added))) throw std::runtime_error("dtNavMesh::addTile failed");
        tile.data.release();
        result.covers[result.mesh->decodePolyIdTile(added)] = std::move(tile.covers);
        ++result.tiles;
        result.polygons += tile.polygons;
        result.bytes += static_cast<std::size_t>(tile.size);
    }
    return result;
}

std::optional<Vec3> nearest_walkable(const Heights& heights, const WalkMesh& mesh, Vec3 point, float across, float up) {
    Query held;
    dtNavMeshQuery& query = *held.query;
    if (dtStatusFailed(query.init(mesh.mesh.get(), 512))) throw std::runtime_error("dtNavMeshQuery::init failed");
    const dtQueryFilter filter;
    float at[3], on[3];
    to_recast(point, at);
    const float reach[3]{across, up, across};
    dtPolyRef found = 0;
    query.findNearestPoly(at, reach, &filter, &found, on);
    if (!found) return std::nullopt;
    Vec3 result = from_recast(on);
    // Detour goes by the bounds of polygons, which reach farther than the polygons.
    if (std::abs(result[0] - point[0]) > across || std::abs(result[1] - point[1]) > across) return std::nullopt;
    result[2] = ground_height(heights, result[0], result[1]);
    return result;
}

namespace {
// The areas closed to a mover that it stands in, which do not hold it, as on the streets.
std::vector<std::uint32_t> standing_in(const Navigation& navigation, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from) {
    std::vector<std::uint32_t> ignored;
    for (std::uint32_t i = 0; i < navigation.areas.size(); ++i) {
        if (covers(navigation.areas[i], from) && area_factor(navigation, terrains, mover, i) == 0) ignored.push_back(i);
    }
    return ignored;
}
}

bool walks_straight(const Navigation& navigation, const WalkMesh& mesh, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to) {
    const std::vector<std::uint32_t> ignored = standing_in(navigation, terrains, mover, from);
    const TerrainFilter filter(navigation, mesh, terrains, mover, ignored, true);
    Query held;
    dtNavMeshQuery& query = *held.query;
    if (dtStatusFailed(query.init(mesh.mesh.get(), 512))) throw std::runtime_error("dtNavMeshQuery::init failed");
    float start[3], end[3], start_on[3];
    to_recast(from, start);
    to_recast(to, end);
    const float reach[3]{1, snap_up, 1};
    dtPolyRef first = 0;
    query.findNearestPoly(start, reach, &filter, &first, start_on);
    if (!first) return false;
    dtRaycastHit hit{};
    if (dtStatusFailed(query.raycast(first, start_on, end, &filter, 0, &hit))) return false;
    // Detour leaves it at the greatest float when it met no edge.
    return hit.t > 1;
}

WalkRoute walk(const Navigation& navigation, const WalkMesh& mesh, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to) {
    WalkRoute route;
    const std::vector<std::uint32_t> ignored = standing_in(navigation, terrains, mover, from);
    const TerrainFilter open(navigation, mesh, terrains, mover, ignored, false);
    const TerrainFilter closing(navigation, mesh, terrains, mover, ignored, true);
    Query held;
    dtNavMeshQuery& query = *held.query;
    if (dtStatusFailed(query.init(mesh.mesh.get(), max_nodes))) throw std::runtime_error("dtNavMeshQuery::init failed");
    float start[3], end[3], start_on[3], end_on[3];
    to_recast(from, start);
    to_recast(to, end);
    const float reach[3]{snap_across, snap_up, snap_across};
    dtPolyRef first = 0, last = 0;
    query.findNearestPoly(start, reach, &open, &first, start_on);
    query.findNearestPoly(end, reach, &open, &last, end_on);
    if (!first) {
        route.failure = "the start is not on walkable ground";
        route.start_off = true;
        return route;
    }
    if (!last) {
        route.failure = "the target is not on walkable ground";
        route.end_off = true;
        return route;
    }
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    mesh.mesh->getTileAndPolyByRefUnsafe(last, &tile, &poly);
    if (closing.factor(last, poly) == 0) {
        route.failure = "the target lies in an area its class may not enter";
        return route;
    }

    std::vector<dtPolyRef> path(max_polygons);
    int polygons = 0;
    const auto search = [&](const TerrainFilter& filter) {
        const dtStatus status = query.findPath(first, last, start_on, end_on, &filter, path.data(), &polygons, max_polygons);
        return !dtStatusFailed(status) && polygons > 0 && path[static_cast<std::size_t>(polygons) - 1] == last ? 0 : status;
    };
    if (const dtStatus status = search(closing); status != 0) {
        if (dtStatusDetail(status, DT_OUT_OF_NODES)) route.failure = "the search ran out of nodes";
        else if (dtStatusDetail(status, DT_BUFFER_TOO_SMALL)) route.failure = "the way passes more than 16384 polygons";
        else if (search(open) == 0) route.failure = "every way over the ground crosses an area its class may not enter";
        else route.failure = "no way over the ground joins the start to the target";
        return route;
    }
    std::vector<float> corners(static_cast<std::size_t>(max_corners) * 3);
    int corner_count = 0;
    if (dtStatusFailed(query.findStraightPath(start, end, path.data(), polygons, corners.data(), nullptr, nullptr, &corner_count, max_corners)) || corner_count == 0) {
        route.failure = "the way could not be pulled tight";
        return route;
    }
    Vec3 previous = from;
    for (int i = 0; i < corner_count; ++i) {
        Vec3 point = from_recast(&corners[static_cast<std::size_t>(i) * 3]);
        const bool target = i == corner_count - 1 && point[0] == to[0] && point[1] == to[1];
        point[2] = target ? to[2] : ground_height(navigation.heights, point[0], point[1]);
        if (point == previous) continue;
        route.length += length_of(previous, point);
        route.via.push_back(point);
        previous = point;
    }
    if (route.via.empty()) route.via.push_back(to);
    return route;
}
}
