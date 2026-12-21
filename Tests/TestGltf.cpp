/// @file
/// Boards exported as glTF, and the triangulation it needs.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/Gltf.hpp"
#include "Detail/ImageMean.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Icosphere.hpp"
#include "Detail/ModelMaterials.hpp"
#include "Detail/SolderJoints.hpp"
#include "Detail/SolderReflow.hpp"
#include "Detail/Step.hpp"
#include "Detail/StepEvaluation.hpp"
#include "Detail/StepGeometry.hpp"
#include "Detail/StepMeshing.hpp"
#include "Detail/StepSource.hpp"
#include "Detail/SurfaceTextures.hpp"
#include "Detail/Triangulation.hpp"
#include "Detail/Unicode.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

using nlohmann::json;
using qicad::Point2d;

namespace {

    // --- triangulation ------------------------------------------------------------

    double twiceArea(const Point2d& a, const Point2d& b, const Point2d& c) {
        return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
    }

    double loopArea(const std::vector<Point2d>& loop) {
        double twice = 0.0;
        for (std::size_t i = 0; i < loop.size(); ++i) {
            twice += loop[i].x() * loop[(i + 1) % loop.size()].y() - loop[(i + 1) % loop.size()].x() * loop[i].y();
        }
        return twice / 2.0;
    }

    /// Checks that `loops` triangulate into triangles turning the right way,
    /// as many as they should be, covering the region's area exactly, by the
    /// sweep (not falling back on the constrained Delaunay triangulation).
    void checkTriangulation(const std::vector<std::vector<Point2d>>& loops, std::size_t expected) {
        std::vector<Point2d> points;
        double area = 0.0;
        for (const auto& loop : loops) {
            points.insert(points.end(), loop.begin(), loop.end());
            area += loopArea(loop);
        }
        const std::size_t fallbacks = qicad::detail::triangulationFallbacks();
        const auto triangles = qicad::detail::triangulated(loops);
        CHECK_EQ(qicad::detail::triangulationFallbacks(), fallbacks);
        CHECK_EQ(triangles.size(), expected);
        double covered = 0.0;
        bool turning = true;
        for (const auto& [a, b, c] : triangles) {
            REQUIRE(a < points.size() && b < points.size() && c < points.size());
            const double twice = twiceArea(points[a], points[b], points[c]);
            turning = turning && twice >= 0.0;
            covered += twice / 2.0;
        }
        CHECK(turning);
        CHECK(std::abs(covered - area) < 1e-9 * std::max(1.0, area));
    }

    /// The loops round a region of unit cells on a grid (`filled[i][j]` for
    /// the cell from (i, j) to (i + 1, j + 1)), every grid point along them a
    /// corner, the region on their left.  Where two cells meet only at a
    /// corner, the loops there touch: kept `apart` (each turning left there,
    /// round its own cell) or passing through (turning right, so that one
    /// loop may meet itself).
    std::vector<std::vector<std::array<int, 2>>> cellLoops(const std::vector<std::vector<bool>>& filled, bool apart) {
        const auto inside = [&](int i, int j) {
            return i >= 0 && j >= 0 && i < static_cast<int>(filled.size()) && j < static_cast<int>(filled[0].size()) && filled[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
        };
        std::multimap<std::array<int, 2>, std::array<int, 2>> sides;
        for (int i = 0; i < static_cast<int>(filled.size()); ++i) {
            for (int j = 0; j < static_cast<int>(filled[0].size()); ++j) {
                if (!inside(i, j)) {
                    continue;
                }
                if (!inside(i, j - 1)) {
                    sides.insert({{i, j}, {i + 1, j}});
                }
                if (!inside(i + 1, j)) {
                    sides.insert({{i + 1, j}, {i + 1, j + 1}});
                }
                if (!inside(i, j + 1)) {
                    sides.insert({{i + 1, j + 1}, {i, j + 1}});
                }
                if (!inside(i - 1, j)) {
                    sides.insert({{i, j + 1}, {i, j}});
                }
            }
        }
        std::vector<std::vector<std::array<int, 2>>> loops;
        while (!sides.empty()) {
            auto [start, to] = *sides.begin();
            sides.erase(sides.begin());
            std::array<int, 2> from = start;
            std::vector<std::array<int, 2>>& loop = loops.emplace_back(std::vector{start});
            while (to != start) {
                auto [first, last] = sides.equal_range(to);
                auto pick = first;
                for (auto side = first; side != last; ++side) {
                    const int turn = (to[0] - from[0]) * (side->second[1] - to[1]) - (to[1] - from[1]) * (side->second[0] - to[0]);
                    if (apart ? turn > 0 : turn < 0) {
                        pick = side;
                    }
                }
                from = to;
                to = pick->second;
                sides.erase(pick);
                loop.push_back(from);
            }
        }
        return loops;
    }

    /// Whether `loops` triangulate into triangles covering their region
    /// once: their areas adding up to its area, and their areas' sizes too
    /// (so that none overlap), with none turned over (but by rounding) and,
    /// unless `flatAllowed` (where corners are a rounding error from a line),
    /// none flat.
    bool covers(const std::vector<std::vector<Point2d>>& loops, bool flatAllowed = false) {
        std::vector<Point2d> points;
        double area = 0.0;
        for (const auto& loop : loops) {
            points.insert(points.end(), loop.begin(), loop.end());
            area += loopArea(loop);
        }
        double covered = 0.0;
        double sizes = 0.0;
        bool turning = true;
        for (const auto& [a, b, c] : qicad::detail::triangulated(loops)) {
            REQUIRE(a < points.size() && b < points.size() && c < points.size());
            const Point2d& p = points[a];
            const Point2d& q = points[b];
            const Point2d& r = points[c];
            const double twice = twiceArea(p, q, r);
            const double longest = std::max({(q - p).dot(q - p), (r - q).dot(r - q), (p - r).dot(p - r)});
            turning = turning && twice >= -1e-12 * longest && (flatAllowed || twice != 0.0);
            covered += twice / 2.0;
            sizes += std::abs(twice) / 2.0;
        }
        const double tolerance = 1e-9 * std::max(1.0, area);
        return turning && std::abs(covered - area) < tolerance && std::abs(sizes - area) < tolerance;
    }

    /// Whether `loops` triangulate into a face that joins up: each side of a
    /// loop run along once, the way the loop runs, and every other side of a
    /// triangle once each way.  (A triangle facing the wrong way, however
    /// thin, leaves a mesh made of it open.)
    bool joinsUp(const std::vector<std::vector<Point2d>>& loops) {
        std::map<std::pair<std::uint32_t, std::uint32_t>, int> runs;
        for (const auto& corners : qicad::detail::triangulated(loops)) {
            for (std::size_t k = 0; k < 3; ++k) {
                ++runs[{corners[k], corners[(k + 1) % 3]}];
            }
        }
        std::uint32_t first = 0;
        for (const auto& loop : loops) {
            const auto count = static_cast<std::uint32_t>(loop.size());
            for (std::uint32_t k = 0; k < count; ++k) {
                --runs[{first + k, first + (k + 1) % count}];
            }
            first += count;
        }
        return std::ranges::all_of(runs, [&](const auto& run) {
            const auto back = runs.find({run.first.second, run.first.first});
            return run.second == (back == runs.end() ? 0 : back->second);
        });
    }

    /// Checks that the region `outline` bounds joins up as joinsUp() says at
    /// every whole degree, by the origin and 100 mm off, each side divided in
    /// `parts`, its points as worked out and to the nanometre.
    void joinsUpTurned(const std::vector<std::vector<Point2d>>& outline, int parts) {
        std::string missed;
        int count = 0;
        for (int degrees = 0; degrees < 360; ++degrees) {
            const double c = std::cos(degrees * std::numbers::pi / 180.0);
            const double s = std::sin(degrees * std::numbers::pi / 180.0);
            for (const double off : {0.0, 100.0}) {
                for (const bool rounded : {false, true}) {
                    std::vector<std::vector<Point2d>> loops;
                    for (const auto& loop : outline) {
                        std::vector<Point2d>& out = loops.emplace_back();
                        for (std::size_t i = 0; i < loop.size(); ++i) {
                            const auto turned = [&](const Point2d& p) { return Point2d{c * p.x() - s * p.y() + off, s * p.x() + c * p.y() + off}; };
                            const Point2d a = turned(loop[i]);
                            const Point2d b = turned(loop[(i + 1) % loop.size()]);
                            for (int k = 0; k < parts; ++k) {
                                const double t = static_cast<double>(k) / parts;
                                Point2d p{a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t};
                                if (rounded) {
                                    p = Point2d{std::round(p.x() * 1e6) / 1e6, std::round(p.y() * 1e6) / 1e6};
                                }
                                out.push_back(p);
                            }
                        }
                    }
                    if (!joinsUp(loops) && ++count <= 10) {
                        missed += std::format(" {}{}{}", degrees, off > 0.0 ? " off" : "", rounded ? " rounded" : "");
                    }
                }
            }
        }
        if (!missed.empty()) {
            test::fail(__FILE__, __LINE__, std::format("sides in {} parts: {} open, first at (degrees){}", parts, count, missed));
        }
    }

    // --- reading a glTF file ----------------------------------------------------------

    std::uint32_t little(const std::vector<std::uint8_t>& data, std::size_t at) {
        return static_cast<std::uint32_t>(data[at]) | static_cast<std::uint32_t>(data[at + 1]) << 8 | static_cast<std::uint32_t>(data[at + 2]) << 16 |
               static_cast<std::uint32_t>(data[at + 3]) << 24;
    }

    struct Asset {
        json document;
        std::vector<std::uint8_t> buffer;
    };

    /// A binary glTF file's JSON and buffer, checking its container as it goes.
    std::optional<Asset> readGlb(const std::vector<std::uint8_t>& data) {
        REQUIRE(data.size() >= 20);
        CHECK_EQ(little(data, 0), 0x46546C67u);
        CHECK_EQ(little(data, 4), 2u);
        CHECK_EQ(static_cast<std::size_t>(little(data, 8)), data.size());
        const std::size_t jsonLength = little(data, 12);
        CHECK_EQ(little(data, 16), 0x4E4F534Au);
        CHECK_EQ(jsonLength % 4, std::size_t{0});
        REQUIRE(20 + jsonLength <= data.size());
        Asset out;
        out.document = json::parse(std::string(data.begin() + 20, data.begin() + 20 + static_cast<std::ptrdiff_t>(jsonLength)));
        std::size_t at = 20 + jsonLength;
        if (at < data.size()) {
            REQUIRE(at + 8 <= data.size());
            const std::size_t length = little(data, at);
            CHECK_EQ(little(data, at + 4), 0x004E4942u);
            CHECK_EQ(length % 4, std::size_t{0});
            REQUIRE(at + 8 + length == data.size());
            out.buffer.assign(data.begin() + static_cast<std::ptrdiff_t>(at + 8), data.end());
        }
        return out;
    }

    template <typename T>
    std::vector<T> accessorValues(const Asset& asset, std::size_t accessor) {
        const json& a = asset.document["accessors"][accessor];
        const json& view = asset.document["bufferViews"][a["bufferView"].get<std::size_t>()];
        const std::size_t components = a["type"] == "VEC3" ? 3 : a["type"] == "VEC2" ? 2 : 1;
        const std::size_t count = a["count"].get<std::size_t>() * components;
        const std::size_t offset = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
        REQUIRE(offset + count * 4 <= asset.buffer.size());
        REQUIRE(count * 4 <= view["byteLength"].get<std::size_t>());
        std::vector<T> out(count);
        std::memcpy(out.data(), asset.buffer.data() + offset, count * 4);
        return out;
    }

    /// The node at `path` of names from the scene's root node, if any.
    const json* nodeAt(const json& document, const std::vector<std::string>& path) {
        std::size_t at = document["scenes"][0]["nodes"][0].get<std::size_t>();
        for (const std::string& name : path) {
            const json& node = document["nodes"][at];
            std::optional<std::size_t> next;
            for (const auto& child : node.value("children", json::array())) {
                if (document["nodes"][child.get<std::size_t>()]["name"] == name) {
                    next = child.get<std::size_t>();
                }
            }
            if (!next) {
                return nullptr;
            }
            at = *next;
        }
        return &document["nodes"][at];
    }

    struct MeshCheck {
        double volume = 0.0;
        std::size_t triangles = 0;
    };

    /// The volume a node's mesh encloses (by the divergence theorem, so
    /// positive only if its triangles face out), checking its accessors.
    MeshCheck meshOf(const Asset& asset, const json& node) {
        MeshCheck out;
        REQUIRE(node.contains("mesh"));
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        CHECK_EQ(primitive["mode"].get<int>(), 4);
        const std::size_t positionAccessor = primitive["attributes"]["POSITION"].get<std::size_t>();
        const auto positions = accessorValues<float>(asset, positionAccessor);
        const auto normals = accessorValues<float>(asset, primitive["attributes"]["NORMAL"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
        CHECK_EQ(positions.size(), normals.size());
        CHECK_EQ(indices.size() % 3, std::size_t{0});
        // The bounds the accessor states are the points'.
        const json& accessor = asset.document["accessors"][positionAccessor];
        for (std::size_t axis = 0; axis < 3; ++axis) {
            float low = positions[axis];
            float high = positions[axis];
            for (std::size_t i = axis; i < positions.size(); i += 3) {
                low = std::min(low, positions[i]);
                high = std::max(high, positions[i]);
            }
            CHECK_EQ(accessor["min"][axis].get<float>(), low);
            CHECK_EQ(accessor["max"][axis].get<float>(), high);
        }
        bool unit = true;
        for (std::size_t i = 0; i < normals.size(); i += 3) {
            unit = unit && std::abs(std::hypot(normals[i], normals[i + 1], normals[i + 2]) - 1.0) < 1e-5;
        }
        CHECK(unit);
        const std::size_t count = positions.size() / 3;
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            REQUIRE(indices[t] < count && indices[t + 1] < count && indices[t + 2] < count);
            const auto point = [&](std::uint32_t i) { return std::array<double, 3>{positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]}; };
            const auto a = point(indices[t]);
            const auto b = point(indices[t + 1]);
            const auto c = point(indices[t + 2]);
            out.volume += (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6.0;
        }
        out.triangles = indices.size() / 3;
        return out;
    }

    qicad::Board gltfBoard(const std::string& extra = "") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n"
            "  (net 0 \"\") (net 1 \"A\")\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "  (footprint \"L:H\" (layer \"F.Cu\") (at 30 10)\n"
            "    (property \"Reference\" \"H1\" (at 0 -3) (layer \"F.Fab\"))\n"
            "    (pad \"\" np_thru_hole circle (at 0 0) (size 3 3) (drill 3) (layers \"*.Cu\" \"*.Mask\")))\n"
            "  (segment (start 5 5) (end 15 5) (width 1) (layer \"F.Cu\") (net \"A\"))\n  " +
            extra + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::board::GltfOptions gltfOptions() {
        qicad::board::GltfOptions options;
        auto& model = options.model;
        model.tracks = model.pads = model.zones = model.innerCopper = true;
        model.silkscreen = model.solderMask = model.copperFinish = model.solder = true;
        model.cutViasInBody = true;
        model.name = "test";
        return options;
    }

}  // namespace

TEST_CASE("triangulation: polygons with holes, combs and spirals") {
    // A square: two triangles.
    checkTriangulation({{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}, 2);
    // A square with a square hole: eight.
    checkTriangulation({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{3, 3}, {3, 7}, {7, 7}, {7, 3}}}, 8);
    // A comb, teeth down from its bottom and up from its top, so that the
    // sweep has to split and merge.
    std::vector<Point2d> comb{{0, 0}};
    for (int k = 0; k < 20; ++k) {
        if (k % 2) {
            comb.insert(comb.end(), {{2.0 * k + 0.5, 0}, {2.0 * k + 0.5, -3}, {2.0 * k + 1, -3}, {2.0 * k + 1, 0}});
        }
    }
    comb.insert(comb.end(), {{40, 0}, {40, 1}});
    for (int k = 19; k >= 0; --k) {
        if (k % 2 == 0) {
            comb.insert(comb.end(), {{2.0 * k + 1, 1}, {2.0 * k + 1, 4}, {2.0 * k + 0.5, 4}, {2.0 * k + 0.5, 1}});
        }
    }
    comb.push_back({0, 1});
    checkTriangulation({comb}, comb.size() - 2);
    // Points on a line, and a level edge at the top and bottom.
    checkTriangulation({{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {3, 1}, {2, 1}, {1, 1}, {0, 1}}}, 6);
    // Many round holes in a plate, each flattened (a ground pour).
    std::vector<std::vector<Point2d>> plate{{{0, 0}, {100, 0}, {100, 50}, {0, 50}}};
    std::size_t corners = 4;
    for (int i = 0; i < 20; ++i) {
        for (int j = 0; j < 10; ++j) {
            std::vector<Point2d> hole;
            for (int k = 0; k < 24; ++k) {
                const double angle = -2.0 * std::numbers::pi * k / 24.0;
                hole.push_back({5.0 * i + 2.5 + std::cos(angle), 5.0 * j + 2.5 + std::sin(angle)});
            }
            corners += hole.size();
            plate.push_back(std::move(hole));
        }
    }
    checkTriangulation(plate, corners + 2 * (plate.size() - 1) - 2);
    // A spiral, monotone nowhere.
    std::vector<Point2d> spiral;
    for (int k = 0; k <= 200; ++k) {
        const double angle = 0.1 * k;
        spiral.push_back({(1.0 + 0.2 * angle) * std::cos(angle), (1.0 + 0.2 * angle) * std::sin(angle)});
    }
    for (int k = 200; k >= 0; --k) {
        const double angle = 0.1 * k;
        spiral.push_back({(1.5 + 0.2 * angle) * std::cos(angle), (1.5 + 0.2 * angle) * std::sin(angle)});
    }
    std::ranges::reverse(spiral);
    if (loopArea(spiral) < 0.0) {
        std::ranges::reverse(spiral);
    }
    checkTriangulation({spiral}, spiral.size() - 2);
}

TEST_CASE("triangulation: corners a rounding error off a level") {
    // A plate with a square hole, every grid point along their sides a
    // corner, three corners a rounding error above or below their rows.  The
    // sweep's diagonals then pass a rounding error from corners, and finding
    // each piece's next side round a corner by angles lost the difference:
    // the pieces overlapped.
    const double overOne = std::nextafter(1.0, 2.0);
    const double overTwo = std::nextafter(2.0, 3.0);
    const double underTwo = std::nextafter(2.0, 1.0);
    checkTriangulation({{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {4, 1}, {4, overTwo}, {4, 3}, {3, 3}, {2, 3}, {1, 3}, {0, 3}, {0, underTwo}, {0, 1}},
                        {{2, overOne}, {2, 2}, {3, 2}, {3, 1}}},
                       18);
}

TEST_CASE("triangulation: a hole of no area running out from another's corner, and back to a unit in the last place from where it turned") {
    // Cut down from a ground pour GEOS composited (in nanometres): a thin
    // hole that runs back to a unit in the last place from its first corner
    // and then out along a spike and back; a hole of three corners from one
    // of its corners out about 18,000 units and back, its far two corners a
    // unit in the last place apart; and a small hole elsewhere.  The sweep's
    // triangles covered 0.03% less than the region, and the constrained
    // Delaunay triangulation it fell back on was no better.
    const Point2d first(631897.44294938724, 475695.74457193242);
    const Point2d shared(632395.33388392068, 472803.59555157501);
    const Point2d far(635511.82000000007, 454700.54999999987);
    checkTriangulation({{{600000, 440000}, {740000, 440000}, {740000, 530000}, {600000, 530000}},
                        {first, shared, {631856.45999999996, 475698.96999999991}, {std::nextafter(first.x(), 0.0), first.y()}, {624397.68000000005, 519260.36999999994}},
                        {shared, far, {far.x(), std::nextafter(far.y(), 1e6)}},
                        {{710945.66982822027, 468312.04017177981}, {711124.65212156135, 468464.90549156244}, {711325.34425039077, 468587.88978628255}}},
                       12);
}

TEST_CASE("triangulation: loops touching at points, on sides and along sides") {
    // Two squares touching at a corner, as two loops and as one loop through
    // the corner twice.
    checkTriangulation({{{0, 0}, {1, 0}, {1, 1}, {0, 1}}, {{1, 1}, {2, 1}, {2, 2}, {1, 2}}}, 4);
    checkTriangulation({{{0, 0}, {1, 0}, {1, 1}, {2, 1}, {2, 2}, {1, 2}, {1, 1}, {0, 1}}}, 4);
    checkTriangulation({{{1, 1}, {0, 1}, {0, 0}, {1, 0}, {1, 1}, {2, 1}, {2, 2}, {1, 2}}}, 4);
    // Two squares side by side, as two loops: one rectangle with a corner
    // half way along each long side.
    checkTriangulation({{{0, 0}, {1, 0}, {1, 1}, {0, 1}}, {{1, 0}, {2, 0}, {2, 1}, {1, 1}}}, 4);
    // A hole touching the outline at one of its corners.
    checkTriangulation({{{0, 0}, {4, 0}, {4, 4}, {0, 4}}, {{0, 0}, {1, 2}, {2, 1}}}, 5);
    // Two holes touching at a corner, and a row of them each touching the next.
    checkTriangulation({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{2, 2}, {2, 5}, {5, 5}, {5, 2}}, {{5, 5}, {5, 8}, {8, 8}, {8, 5}}}, 12);
    {
        std::vector<std::vector<Point2d>> row{{{0, 0}, {12, 0}, {12, 4}, {0, 4}}};
        for (int k = 0; k < 5; ++k) {
            const double x = 2.0 * k;
            row.push_back({{x + 1, 2}, {x + 2, 3}, {x + 3, 2}, {x + 2, 1}});
        }
        checkTriangulation(row, 24);
    }
    // A hole's corner half way along the outline's side.
    checkTriangulation({{{0, 0}, {4, 0}, {4, 4}, {0, 4}}, {{2, 0}, {1, 1}, {3, 1}}}, 6);
    // A hole along the whole of the outline's side, and along part of two.
    checkTriangulation({{{0, 0}, {4, 0}, {4, 4}, {0, 4}}, {{0, 0}, {1, 1}, {4, 0}}}, 3);
    checkTriangulation({{{0, 0}, {4, 0}, {4, 4}, {0, 4}}, {{0, 0}, {0, 2}, {2, 2}, {2, 0}}}, 4);
    // Two holes along the whole of a side of each, and along part of it.
    checkTriangulation({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{2, 2}, {2, 5}, {5, 5}, {5, 2}}, {{5, 2}, {5, 5}, {8, 5}, {8, 2}}}, 10);
    checkTriangulation({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{2, 2}, {2, 5}, {5, 5}, {5, 2}}, {{5, 3}, {5, 6}, {8, 6}, {8, 3}}}, 12);
    // Holes touching the outline and one another all at once, turned so
    // that nothing is level.
    {
        const double angle = 0.3;
        const auto turned = [&](std::vector<Point2d> loop) {
            for (Point2d& p : loop) {
                p = Point2d(std::cos(angle) * p.x() - std::sin(angle) * p.y(), std::sin(angle) * p.x() + std::cos(angle) * p.y());
            }
            return loop;
        };
        checkTriangulation({turned({{0, 0}, {10, 0}, {10, 10}, {0, 10}}), turned({{0, 0}, {2, 5}, {5, 5}, {5, 2}}), turned({{5, 5}, {5, 9}, {8, 8}, {8, 5}})}, 10);
    }
}

TEST_CASE("triangulation: random regions with holes, touching loops, shared sides and levels, and collinear corners") {
    // Regions of random cells on a grid: holes, loops touching at a corner
    // (apart or one loop through it twice), many corners level with one
    // another and many on straight sides.  Each as it is, with its rows a
    // rounding error or two apart (the same point always the same), turned
    // through an angle, and with the corners on straight sides left out (so
    // that corners of one loop may lie on another's sides).  And in half the
    // trials the cells in two colours, each colour's loops traced on their
    // own, so that loops share sides, whole or in part.  All by the sweep,
    // not falling back on the constrained Delaunay triangulation.
    std::mt19937 random(7);
    std::string missed;
    const std::size_t fallbacks = qicad::detail::triangulationFallbacks();
    for (int trial = 0; trial < 1600; ++trial) {
        const int width = 3 + static_cast<int>(random() % 10);
        const int height = 3 + static_cast<int>(random() % 10);
        const auto fill = 30 + random() % 60;
        std::vector<std::vector<bool>> filled(static_cast<std::size_t>(width), std::vector<bool>(static_cast<std::size_t>(height)));
        for (auto& column : filled) {
            for (auto&& cell : column) {
                cell = random() % 100 < fill;
            }
        }
        const bool apart = random() % 2 == 0;
        const int form = trial % 4;
        const double angle = static_cast<double>(random() % 6283) / 1000.0;
        const double scale = 1.0 + 0.37 * static_cast<double>(random() % 300);
        auto traced = cellLoops(filled, apart);
        if (random() % 2 == 0) {
            auto other = filled;
            for (std::size_t i = 0; i < filled.size(); ++i) {
                for (std::size_t j = 0; j < filled[i].size(); ++j) {
                    const bool first = random() % 2 == 0;
                    other[i][j] = filled[i][j] && !first;
                    filled[i][j] = filled[i][j] && first;
                }
            }
            traced = cellLoops(filled, apart);
            for (auto& loop : cellLoops(other, apart)) {
                traced.push_back(std::move(loop));
            }
        }
        std::vector<std::vector<Point2d>> loops;
        for (const auto& cells : traced) {
            std::vector<Point2d>& loop = loops.emplace_back();
            for (std::size_t k = 0; k < cells.size(); ++k) {
                const auto [i, j] = cells[k];
                const auto& before = cells[(k + cells.size() - 1) % cells.size()];
                const auto& after = cells[(k + 1) % cells.size()];
                if (form == 3 && (before[0] == after[0] || before[1] == after[1])) {
                    continue;
                }
                if (form == 2) {
                    loop.emplace_back(std::cos(angle) * i - std::sin(angle) * j, std::sin(angle) * i + std::cos(angle) * j);
                    continue;
                }
                double y = scale * j - 114.0;
                if (form == 1) {
                    const int steps = static_cast<int>(static_cast<unsigned>(i * 7919 + j * 104729 + trial) % 5) - 2;
                    for (int step = 0; step < std::abs(steps); ++step) {
                        y = std::nextafter(y, steps > 0 ? 1e9 : -1e9);
                    }
                }
                loop.emplace_back(scale * i + 100.0, y);
            }
        }
        if (!covers(loops, form == 1)) {
            missed += std::format(" {}", trial);
        }
    }
    if (!missed.empty()) {
        test::fail(__FILE__, __LINE__, "the triangles miss the region, overlap, or are flat, in trials" + missed);
    }
    CHECK_EQ(qicad::detail::triangulationFallbacks(), fallbacks);
}

TEST_CASE("triangulation: a turned region's triangles join up where its straight sides are divided") {
    const std::vector<Point2d> board{{0, 0}, {50, 0}, {50, 30}, {0, 30}};
    for (const int parts : {2, 3, 4, 5, 8}) {
        joinsUpTurned({board}, parts);
        joinsUpTurned({{{0, 0}, {50, 0}, {50, 10}, {20, 10}, {20, 30}, {0, 30}}}, parts);
        joinsUpTurned({{{0, 0}, {20, 0}, {20, 5}, {30, 5}, {30, 0}, {50, 0}, {50, 30}, {0, 30}}}, parts);
        joinsUpTurned({board, {{10, 10}, {10, 20}, {40, 20}, {40, 10}}}, parts);
    }
}

TEST_CASE("board gltf: a binary file of meshes as the STEP model has them") {
    const qicad::Board board = gltfBoard();
    qicad::Environment environment;
    auto options = gltfOptions();
    auto data = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(data);
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;
    CHECK_EQ(document["asset"]["version"].get<std::string>(), std::string("2.0"));
    // The root turns millimetres, z up, into metres, y up.
    const json& root = document["nodes"][document["scenes"][0]["nodes"][0].get<std::size_t>()];
    CHECK_EQ(root["name"].get<std::string>(), std::string("test"));
    CHECK(root["matrix"] == json::parse("[0.001,0,0,0,0,0,-0.001,0,0,0.001,0,0,0,0,0,1]"));

    // The board: 40 by 20 by 1.5, less the 3 mm hole; divided within 0.001 of
    // the circle, the hole a polygon inside it.
    const json* body = nodeAt(document, {"PCB", "Dielectric F.Cu – B.Cu"});
    REQUIRE(body != nullptr);
    MeshCheck mesh = meshOf(*asset, *body);
    const double exact = (800.0 - std::numbers::pi * 2.25) * 1.5;
    CHECK(mesh.volume > exact - 1e-3);
    CHECK(mesh.volume < exact + 3.0 * std::numbers::pi * 0.001 * 1.5 + 1e-3);
    CHECK_EQ(body->value("extras", json::object())["material"].get<std::string>(), std::string("FR-4"));
    CHECK(std::abs(body->value("extras", json::object())["density"].get<double>() - 1.85) < 1e-12);

    // The track's copper in its net's folder: a stadium 0.035 thick.
    const json* copper = nodeAt(document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    mesh = meshOf(*asset, *copper);
    const double stadium = (10.0 + std::numbers::pi * 0.25) * 0.035;
    CHECK(std::abs(mesh.volume - stadium) < 1e-3);

    // The stylesheet's materials: copper metallic as its defaults say, its
    // roughness in its surface's image (strayed about its own: tested
    // below), its colour linear; the mask see-through, so blended.
    const qicad::BoardMaterials defaults;
    const auto& copperLook = std::get<qicad::PbrAppearance>(defaults.copper.appearance);
    const json& copperMaterial = document["materials"][document["meshes"][(*copper)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK_EQ(copperMaterial["name"].get<std::string>(), std::string("Copper"));
    CHECK(std::abs(copperMaterial["pbrMetallicRoughness"]["metallicFactor"].get<double>() - std::get<double>(copperLook.metallic)) < 1e-12);
    CHECK_EQ(copperMaterial["pbrMetallicRoughness"]["roughnessFactor"].get<double>(), 1.0);
    CHECK(copperMaterial["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));
    CHECK(copperMaterial.contains("normalTexture"));
    CHECK(std::abs(copperMaterial["pbrMetallicRoughness"]["baseColorFactor"][0].get<double>() - qicad::detail::srgbToLinear(184.0 / 255.0)) < 1e-6);
    CHECK(!copperMaterial.contains("alphaMode"));
    const json* mask = nodeAt(document, {"PCB", "F.Mask", "F.Mask"});
    REQUIRE(mask != nullptr);
    const json& maskMaterial = document["materials"][document["meshes"][(*mask)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK_EQ(maskMaterial["alphaMode"].get<std::string>(), std::string("BLEND"));
    CHECK(std::abs(maskMaterial["pbrMetallicRoughness"]["baseColorFactor"][3].get<double>() - 0.9) < 1e-6);
    CHECK(meshOf(*asset, *mask).volume > 0.0);

    // Unfused, the same copper.
    options.model.fuseShapes = false;
    data = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    copper = nodeAt(asset->document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    CHECK(std::abs(meshOf(*asset, *copper).volume - stadium) < 1e-3);

    // A coarser division, fewer triangles.
    options.model.fuseShapes = true;
    const std::size_t fine = mesh.triangles;
    options.maxError = 0.05;
    data = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    copper = nodeAt(asset->document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    CHECK(meshOf(*asset, *copper).triangles < fine);
}

TEST_CASE("gltf image cache: an image kept is found again, for its key alone") {
    namespace fs = std::filesystem;
    const fs::path cache = fs::temp_directory_path() / "qicad_gltf_image_cache" / "made";
    fs::remove_all(cache.parent_path());
    CHECK(!qicad::detail::gltf::cachedImage(cache, "a").has_value());
    // Kept in a directory made for it, and found again by its key only.
    REQUIRE(qicad::detail::gltf::keepImage(cache, "a", std::string("first\0image", 11)));
    CHECK(qicad::detail::gltf::cachedImage(cache, "a") == std::optional<std::string>(std::string("first\0image", 11)));
    CHECK(!qicad::detail::gltf::cachedImage(cache, "b").has_value());
    // Kept again, replaced.
    REQUIRE(qicad::detail::gltf::keepImage(cache, "a", "second"));
    CHECK(qicad::detail::gltf::cachedImage(cache, "a") == std::optional<std::string>("second"));
    // An image whose key file names another key (as one kept by another
    // version would) is not found.
    std::size_t keys = 0;
    for (const auto& entry : fs::directory_iterator(cache)) {
        if (entry.path().extension() == ".key") {
            ++keys;
            std::ofstream(entry.path(), std::ios::binary) << "0\na";
        }
    }
    CHECK_EQ(keys, std::size_t{1});
    CHECK(!qicad::detail::gltf::cachedImage(cache, "a").has_value());
    fs::remove_all(cache.parent_path());
}

TEST_CASE("board gltf: the images made from a surface kept in the image cache") {
    namespace fs = std::filesystem;
    const fs::path cache = fs::temp_directory_path() / "qicad_gltf_board_image_cache";
    fs::remove_all(cache);
    const qicad::Board board = gltfBoard();
    qicad::Environment environment;
    // A copper surface of its own, so that no image of it is made earlier in
    // this process (and so kept only in memory).
    REQUIRE(environment.stylesheet->materials.copper.surface.has_value());
    environment.stylesheet.edit().materials.copper.surface->featureSize = 0.0437;
    auto options = gltfOptions();
    options.imageCache = cache;
    const auto data = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(data);
    const auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    // The copper's roughness and normal images, each kept with its key,
    // each the very bytes of one of the file's images.
    std::set<std::string> embedded;
    for (const json& image : asset->document["images"]) {
        const json& view = asset->document["bufferViews"][image["bufferView"].get<std::size_t>()];
        const auto* start = reinterpret_cast<const char*>(asset->buffer.data() + view["byteOffset"].get<std::size_t>());
        embedded.emplace(start, view["byteLength"].get<std::size_t>());
    }
    std::size_t images = 0;
    for (const auto& entry : fs::directory_iterator(cache)) {
        if (entry.path().extension() != ".png") {
            continue;
        }
        ++images;
        CHECK(fs::exists(fs::path(entry.path()).replace_extension(".key")));
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(embedded.contains(bytes));
    }
    CHECK(images >= 2);
    fs::remove_all(cache);
}

TEST_CASE("board gltf: stylesheet materials, a via, JSON, and bad settings") {
    const qicad::Board board = gltfBoard("(via (at 10 12) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))");
    qicad::Environment environment;
    // A stylesheet's own copper colour, and a Phong mask.
    auto& copper = std::get<qicad::PbrAppearance>(environment.stylesheet.edit().materials.copper.appearance);
    copper.albedo = qicad::Color4f(255, 0, 0, 1.0f);
    copper.roughness = 0.7;
    qicad::PhongAppearance phong;
    phong.diffuse = qicad::Color4f(0, 0, 255, 1.0f);
    phong.specularPower = 30.0;
    environment.stylesheet.edit().materials.maskFront.appearance = phong;
    environment.stylesheet.edit().materials.maskFront.stackupColour = false;
    // Smooth, so that each value is its factor.
    environment.stylesheet.edit().materials.copper.surface.reset();
    environment.stylesheet.edit().materials.maskFront.surface.reset();
    auto options = gltfOptions();
    options.binary = false;
    auto data = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(data);
    // JSON, its buffer in it as base64.
    const json document = json::parse(std::string(data->begin(), data->end()));
    const std::string uri = document["buffers"][0]["uri"].get<std::string>();
    const std::string prefix = "data:application/octet-stream;base64,";
    REQUIRE(uri.starts_with(prefix));
    const auto decoded = qicad::detail::decodeBase64(std::string_view(uri).substr(prefix.size()));
    REQUIRE(decoded.has_value());
    CHECK_EQ(decoded->size(), document["buffers"][0]["byteLength"].get<std::size_t>());
    Asset asset{document, std::vector<std::uint8_t>(decoded->begin(), decoded->end())};

    const json* net = nodeAt(document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(net != nullptr);
    const json& material = document["materials"][document["meshes"][(*net)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK(material["pbrMetallicRoughness"]["baseColorFactor"] == json::parse("[1,0,0,1]"));
    CHECK(std::abs(material["pbrMetallicRoughness"]["roughnessFactor"].get<double>() - 0.7) < 1e-12);
    // The via's copper joins the track's net: its barrel and lands one mesh, closed.
    CHECK(meshOf(asset, *net).volume > (10.0 + std::numbers::pi * 0.25) * 0.035);
    const json* mask = nodeAt(document, {"PCB", "F.Mask", "F.Mask"});
    REQUIRE(mask != nullptr);
    const json& maskMaterial = document["materials"][document["meshes"][(*mask)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK(maskMaterial["pbrMetallicRoughness"]["baseColorFactor"] == json::parse("[0,0,1,1]"));
    CHECK_EQ(maskMaterial["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 0.0);
    CHECK(std::abs(maskMaterial["pbrMetallicRoughness"]["roughnessFactor"].get<double>() - std::pow(2.0 / 32.0, 0.25)) < 1e-12);

    // Every part's mesh encloses volume, its triangles facing out.
    bool outward = true;
    for (const json& node : document["nodes"]) {
        if (node.contains("mesh")) {
            outward = outward && meshOf(asset, node).volume > 0.0;
        }
    }
    CHECK(outward);

    options.maxError = 0.0;
    CHECK(!board.gltfData(environment, nullptr, options).has_value());
}

namespace {

    /// The asset of `board` exported with `options`.
    Asset gltfAsset(const qicad::Board& board, const qicad::board::GltfOptions& options) {
        qicad::Environment environment;
        auto data = board.gltfData(environment, nullptr, options);
        if (!data) {
            test::fail(__FILE__, __LINE__, "the export fails: " + data.error().message);
            return {};
        }
        auto asset = readGlb(*data);
        if (!asset) {
            test::fail(__FILE__, __LINE__, "the file does not read");
            return {};
        }
        return std::move(*asset);
    }

    /// Whether `node`'s mesh has points with slanting normals, and each such
    /// point lies on the cone of half angle 45° round the axis through (`x`,
    /// `y`) with its point at height `apex`, widening up (or with `down`,
    /// down), with that cone's normal, pointing in toward its axis.
    bool coneNormals(const Asset& asset, const json& node, double x, double y, double apex, bool down) {
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto normals = accessorValues<float>(asset, primitive["attributes"]["NORMAL"].get<std::size_t>());
        std::size_t found = 0;
        bool all = true;
        for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
            if (!(std::abs(normals[i + 2]) > 0.1 && std::abs(normals[i + 2]) < 0.9)) {
                continue;
            }
            ++found;
            const double dx = positions[i] - x;
            const double dy = positions[i + 1] - y;
            const double r = std::hypot(dx, dy);
            const double z = positions[i + 2];
            // The positions are floats, good to about 2e-6 at 20 mm.
            const double half = std::sqrt(0.5);
            all = all && r > 1e-3 && std::abs(z - (down ? apex - r : apex + r)) < 1e-5 && std::abs(normals[i] + half * dx / r) < 1e-4 &&
                  std::abs(normals[i + 1] + half * dy / r) < 1e-4 && std::abs(normals[i + 2] - (down ? -half : half)) < 1e-5;
        }
        return found > 0 && all;
    }

    /// Of `node`'s mesh round the axis through (`x`, `y`), on a cone of half
    /// angle `semiAngle` widening up: how many triangles lie on it, whether
    /// each faces into the hole (its corners' normals and its winding both),
    /// and how wide it is at its top and at what height.
    struct ConeMesh {
        std::size_t triangles = 0;
        bool facing = true;
        double topRadius = 0.0;
        double top = -1e9;
    };

    ConeMesh coneMesh(const Asset& asset, const json& node, double x, double y, double semiAngle) {
        ConeMesh out;
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto normals = accessorValues<float>(asset, primitive["attributes"]["NORMAL"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
        const double sine = std::sin(semiAngle);
        const double cosine = std::cos(semiAngle);
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            const auto at = [&](std::size_t k, std::size_t axis) { return static_cast<double>(positions[3 * indices[t + k] + axis]); };
            const double u[3] = {at(1, 0) - at(0, 0), at(1, 1) - at(0, 1), at(1, 2) - at(0, 2)};
            const double v[3] = {at(2, 0) - at(0, 0), at(2, 1) - at(0, 1), at(2, 2) - at(0, 2)};
            const double n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const double length = std::hypot(n[0], n[1], n[2]);
            if (!(length > 0.0) || !(std::abs(n[2] / length - sine) < 0.05)) {
                continue;
            }
            const double cx = (at(0, 0) + at(1, 0) + at(2, 0)) / 3.0 - x;
            const double cy = (at(0, 1) + at(1, 1) + at(2, 1)) / 3.0 - y;
            const double r = std::hypot(cx, cy);
            if (r > 10.0 || r < 1e-6) {
                continue;
            }
            // Pointing in toward the axis: into the hole, out of the solid.
            if (std::abs(n[0] / length + cosine * cx / r) > 0.05 || std::abs(n[1] / length + cosine * cy / r) > 0.05) {
                continue;
            }
            ++out.triangles;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t i = 3 * indices[t + k];
                const double dx = at(k, 0) - x;
                const double dy = at(k, 1) - y;
                const double rk = std::hypot(dx, dy);
                out.facing = out.facing && std::abs(normals[i] + cosine * dx / rk) < 1e-3 && std::abs(normals[i + 1] + cosine * dy / rk) < 1e-3 &&
                             std::abs(normals[i + 2] - sine) < 1e-3;
                if (at(k, 2) > out.top + 1e-9 || (std::abs(at(k, 2) - out.top) <= 1e-9 && rk > out.topRadius)) {
                    out.top = at(k, 2);
                    out.topRadius = rk;
                }
            }
        }
        return out;
    }

}  // namespace

TEST_CASE("board gltf: countersinks cut as the STEP file cuts them, on their cones") {
    auto options = gltfOptions();
    options.maxError = 1e-4;
    // A via at (20, 10), (20, -10) in the model: the core from 0 to 1.5, the
    // copper 0.035 either side; the body's hole round its plating, 0.175.
    const auto board = [](const std::string& machining) {
        return gltfBoard("(via (at 20 10) (size 0.6) (drill 0.3) " + machining + " (layers \"F.Cu\" \"B.Cu\") (net \"A\"))");
    };
    const std::vector<std::string> body = {"PCB", "Dielectric F.Cu – B.Cu"};
    const double hole = 0.15 + options.model.platingThickness;
    const auto frustum = [](double h, double big, double small) { return std::numbers::pi * h / 3.0 * (big * big + big * small + small * small); };
    for (const bool fused : {true, false}) {
        options.model.fuseShapes = fused;
        const Asset plain = gltfAsset(board(""), options);
        const json* plainBody = nodeAt(plain.document, body);
        REQUIRE(plainBody != nullptr);
        const double uncut = meshOf(plain, *plainBody).volume;

        // From the front, 0.8 across, 90°, 0.2 deep: to 1.335, 0.2 round there,
        // and 0.365 round where it enters the core, beyond the hole.
        Asset asset = gltfAsset(board("(front_post_machining countersink (size 0.8) (depth 0.2) (angle 90))"), options);
        const json* cut = nodeAt(asset.document, body);
        REQUIRE(cut != nullptr);
        double volume = meshOf(asset, *cut).volume;
        double taken = frustum(0.165, 0.365, 0.2) - std::numbers::pi * hole * hole * 0.165;
        CHECK(volume > 0.0);
        CHECK(std::abs(uncut - volume - taken) < 1e-5);
        CHECK(coneNormals(asset, *cut, 20.0, -10.0, 1.135, false));

        // From the back, with no depth: to its point at 0.365, through the
        // core from 0, where it is 0.365 round, up to where it meets the hole.
        asset = gltfAsset(board("(back_post_machining countersink (size 0.8) (angle 90))"), options);
        cut = nodeAt(asset.document, body);
        REQUIRE(cut != nullptr);
        volume = meshOf(asset, *cut).volume;
        const double meets = 0.365 - hole;
        taken = frustum(meets, 0.365, hole) - std::numbers::pi * hole * hole * meets;
        CHECK(volume > 0.0);
        CHECK(std::abs(uncut - volume - taken) < 1e-5);
        CHECK(coneNormals(asset, *cut, 20.0, -10.0, 0.365, true));

        // Filled, the fill (0.15 round) comes to the cone's point: below the
        // cone, nothing; above it, up to the fill's top.  Its round side,
        // divided within 1e-4, takes some 7e-5 from it.
        options.model.fillAllVias = true;
        asset = gltfAsset(board("(back_post_machining countersink (size 0.8) (angle 90))"), options);
        const json* fill = nodeAt(asset.document, {"PCB", "Nets", "A", "Via Fill"});
        REQUIRE(fill != nullptr);
        const json& accessor = asset.document["accessors"][asset.document["meshes"][(*fill)["mesh"].get<std::size_t>()]["primitives"][0]["attributes"]["POSITION"].get<std::size_t>()];
        const double fillTop = accessor["max"][2].get<double>();
        const double expected = std::numbers::pi * 0.0225 * (fillTop - 0.365) + 2.0 * std::numbers::pi * 0.15 * 0.15 * 0.15 / 3.0;
        CHECK(std::abs(meshOf(asset, *fill).volume - expected) < 1.5e-4);
        CHECK(std::abs(accessor["min"][2].get<double>() - (0.365 - 0.15)) < 1e-6);
        bool outward = true;
        for (const json& node : asset.document["nodes"]) {
            if (node.contains("mesh")) {
                outward = outward && meshOf(asset, node).volume > 0.0;
            }
        }
        CHECK(outward);
        options.model.fillAllVias = false;
    }
}

TEST_CASE("board gltf: the countersinks fixture's meshes are closed") {
    // Tests/Data/Step/countersinks.kicad_pcb, fused and not, its vias open
    // and filled: every part's mesh has each edge (its corners welded where
    // they are the same point) used once each way, and what faces up covers
    // as much of the plane as what faces down.
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "countersinks.kicad_pcb");
    REQUIRE_OK(board);
    auto options = gltfOptions();
    options.model.components = false;
    for (const bool fused : {true, false}) {
        for (const bool filled : {true, false}) {
            options.model.fuseShapes = fused;
            options.model.fillAllVias = filled;
            const Asset asset = gltfAsset(*board, options);
            std::size_t meshes = 0;
            for (const json& node : asset.document["nodes"]) {
                if (!node.contains("mesh")) {
                    continue;
                }
                ++meshes;
                const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
                const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
                const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
                using Corner = std::array<float, 3>;
                const auto corner = [&](std::uint32_t i) { return Corner{positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]}; };
                std::map<std::pair<Corner, Corner>, int> edges;
                double up = 0.0;
                double down = 0.0;
                for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                    const std::array<Corner, 3> c{corner(indices[t]), corner(indices[t + 1]), corner(indices[t + 2])};
                    const double area = ((double(c[1][0]) - c[0][0]) * (double(c[2][1]) - c[0][1]) - (double(c[2][0]) - c[0][0]) * (double(c[1][1]) - c[0][1])) / 2.0;
                    (area > 0.0 ? up : down) += std::abs(area);
                    for (std::size_t k = 0; k < 3; ++k) {
                        if (c[k] != c[(k + 1) % 3]) {
                            ++edges[{c[k], c[(k + 1) % 3]}];
                        }
                    }
                }
                std::size_t unmatched = 0;
                for (const auto& [edge, count] : edges) {
                    const auto back = edges.find({edge.second, edge.first});
                    unmatched += back == edges.end() || back->second != count ? 1U : 0U;
                }
                const std::string name = node.value("name", std::string());
                if (unmatched != 0 || !(std::abs(up - down) <= 1e-9 * up)) {
                    test::fail(__FILE__, __LINE__, std::format("{} (fused {}, filled {}): {} edges unmatched, up {} down {}", name, fused, filled, unmatched, up, down));
                }
            }
            CHECK(meshes > 5);
        }
    }
}

TEST_CASE("board gltf: an 82° countersink opens its hole at the board's face") {
    // A hole 3.2 across, countersunk 4.5 across at 82° from the front: the
    // core's top at 1.5, F.Cu's face 0.035 above.  Its triangles on the cone
    // face into the hole, and the core's widest is where the cone crosses
    // the core's top: 2.25 less 0.035 tan 41°.
    const qicad::Board board = gltfBoard("(footprint \"L:S\" (layer \"F.Cu\") (at 20 10) (pad \"\" np_thru_hole circle (at 0 0) (size 3.2 3.2) (drill 3.2) "
                                         "(front_post_machining countersink (size 4.5) (angle 82)) (layers \"*.Cu\" \"*.Mask\")))");
    const double semiAngle = 41.0 * std::numbers::pi / 180.0;
    auto options = gltfOptions();
    options.maxError = 1e-4;
    for (const bool fused : {true, false}) {
        options.model.fuseShapes = fused;
        const Asset asset = gltfAsset(board, options);
        const json* body = nodeAt(asset.document, {"PCB", "Dielectric F.Cu – B.Cu"});
        REQUIRE(body != nullptr);
        CHECK(meshOf(asset, *body).volume > 0.0);
        const ConeMesh cone = coneMesh(asset, *body, 20.0, -10.0, semiAngle);
        CHECK(cone.triangles > 0);
        CHECK(cone.facing);
        CHECK(std::abs(cone.top - 1.5) < 1e-5);
        CHECK(std::abs(cone.topRadius - (2.25 - 0.035 * std::tan(semiAngle))) < 1e-4);
    }
}

TEST_CASE("board gltf: two countersinks cut from the same side of the board") {
    // Two vias by the board's bottom edge, 4 apart: each cone notches the
    // core's side there, the one from the back, the other from the front.
    // Apart, together they take what each takes alone.
    const std::string back = "(via (at 20 19.65) (size 0.6) (drill 0.3) (back_post_machining countersink (size 0.8) (angle 90)) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))";
    const std::string front = "(via (at 24 19.65) (size 0.6) (drill 0.3) (front_post_machining countersink (size 0.8) (angle 90)) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))";
    const std::string plainBack = "(via (at 20 19.65) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))";
    const std::string plainFront = "(via (at 24 19.65) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))";
    auto options = gltfOptions();
    options.maxError = 1e-4;
    for (const bool fused : {true, false}) {
        options.model.fuseShapes = fused;
        const auto volumeOf = [&](const std::string& vias) {
            const qicad::Board board = gltfBoard(vias);
            qicad::Environment environment;
            std::vector<qicad::board::StepWarning> warnings;
            auto data = board.gltfData(environment, nullptr, options, &warnings);
            REQUIRE_OK(data);
            for (const auto& warning : warnings) {
                CHECK(warning.message().find("countersink") == std::string::npos);
            }
            const Asset asset = gltfAsset(board, options);
            const json* body = nodeAt(asset.document, {"PCB", "Dielectric F.Cu – B.Cu"});
            REQUIRE(body != nullptr);
            return meshOf(asset, *body).volume;
        };
        const double none = volumeOf(plainBack + " " + plainFront);
        const double both = volumeOf(back + " " + front);
        const double backOnly = volumeOf(back + " " + plainFront);
        const double frontOnly = volumeOf(plainBack + " " + front);
        CHECK(none - backOnly > 1e-3);
        CHECK(none - frontOnly > 1e-3);
        // (Unfused, the board with no countersink has its holes divided apart
        // from the body, some 1e-5 mm³ from the cut boards' within 1e-4.)
        CHECK(std::abs((none - both) - (none - backOnly) - (none - frontOnly)) < (fused ? 1e-7 : 3e-5));
    }
}

TEST_CASE("board gltf: a countersink it cannot cut is listed") {
    // Two vias whose cones overlap: the second is left uncut in the body.
    const qicad::Board board = gltfBoard("(via (at 20 10) (size 0.6) (drill 0.3) (front_post_machining countersink (size 1.2) (depth 0.3) (angle 90)) "
                                         "(layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
                                         "  (via (at 20.8 10) (size 0.6) (drill 0.3) (front_post_machining countersink (size 1.2) (depth 0.3) (angle 90)) "
                                         "(layers \"F.Cu\" \"B.Cu\") (net \"A\"))");
    qicad::Environment environment;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(environment, nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    bool listed = false;
    for (const auto& warning : warnings) {
        listed = listed || warning.message().find("countersink of the via at (20.8, 10) is left uncut") != std::string::npos;
    }
    CHECK(listed);
}

// --- footprints' STEP models ------------------------------------------------------

namespace {

    namespace step = qicad::detail::step;
    using qicad::Vector3d;

    const std::filesystem::path stepModels = std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "Models";

    std::string fileText(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream out;
        out << in.rdbuf();
        return out.str();
    }

    /// A body of a fixture meshed: whether every side of a triangle is
    /// another's the other way (welding points at the same place), the volume
    /// it encloses, and its triangles.
    struct Meshed {
        step::Triangles triangles;
        bool closed = true;
        double volume = 0.0;
    };

    Meshed meshedBody(const step::Geometry& geometry, std::size_t body, double maxError, std::vector<std::string>* problems = nullptr,
                      std::size_t* swept = nullptr) {
        step::Mesher mesher(geometry, maxError);
        Meshed out;
        out.triangles = mesher.body(body);
        if (problems) {
            *problems = mesher.problems();
        }
        if (swept) {
            *swept = mesher.sweptFaces();
        }
        std::map<std::array<double, 3>, std::size_t> welded;
        std::vector<std::size_t> id;
        for (const Vector3d& p : out.triangles.positions) {
            id.push_back(welded.try_emplace({p.x(), p.y(), p.z()}, welded.size()).first->second);
        }
        std::map<std::pair<std::size_t, std::size_t>, int> sides;
        for (const auto& t : out.triangles.triangles) {
            for (std::size_t k = 0; k < 3; ++k) {
                ++sides[{id[t[k]], id[t[(k + 1) % 3]]}];
            }
            const Vector3d& a = out.triangles.positions[t[0]];
            const Vector3d& b = out.triangles.positions[t[1]];
            const Vector3d& c = out.triangles.positions[t[2]];
            out.volume += a.dot(b.cross(c)) / 6.0;
        }
        for (const auto& [side, count] : sides) {
            const auto back = sides.find({side.second, side.first});
            out.closed = out.closed && back != sides.end() && back->second == count;
        }
        return out;
    }

    step::Geometry fixtureGeometry(const std::string& name) {
        const auto source = step::Source::parse(fileText(stepModels / name));
        if (!source) {
            test::fail(__FILE__, __LINE__, name + " does not parse: " + source.error().message);
            return {};
        }
        return step::geometryOf(*source);
    }

    /// The largest distance from the surface `off` gives of any corner, and of
    /// any triangle's centre or side's midpoint.
    template <typename Off>
    std::pair<double, double> deviations(const step::Triangles& triangles, Off off) {
        double corners = 0.0;
        double between = 0.0;
        for (const Vector3d& p : triangles.positions) {
            corners = std::max(corners, std::abs(off(p)));
        }
        for (const auto& t : triangles.triangles) {
            const Vector3d& a = triangles.positions[t[0]];
            const Vector3d& b = triangles.positions[t[1]];
            const Vector3d& c = triangles.positions[t[2]];
            for (const Vector3d& q : {(a + b + c) / 3.0, (a + b) / 2.0, (b + c) / 2.0, (c + a) / 2.0}) {
                between = std::max(between, std::abs(off(q)));
            }
        }
        return {corners, between};
    }

    /// The world bounds (glTF's metres) of the meshes beneath node `at`
    /// (with `above` the transform of the nodes above it).
    void boundsOf(const Asset& asset, std::size_t at, const std::array<double, 16>& above, std::array<double, 3>& low, std::array<double, 3>& high) {
        const json& node = asset.document["nodes"][at];
        std::array<double, 16> local{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (node.contains("matrix")) {
            for (std::size_t i = 0; i < 16; ++i) {
                local[i] = node["matrix"][i].get<double>();
            }
        }
        std::array<double, 16> m{};
        for (std::size_t c = 0; c < 4; ++c) {
            for (std::size_t r = 0; r < 4; ++r) {
                for (std::size_t k = 0; k < 4; ++k) {
                    m[c * 4 + r] += above[k * 4 + r] * local[c * 4 + k];
                }
            }
        }
        if (node.contains("mesh")) {
            for (const json& primitive : asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"]) {
                const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
                for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
                    for (std::size_t r = 0; r < 3; ++r) {
                        const double v = m[r] * positions[i] + m[4 + r] * positions[i + 1] + m[8 + r] * positions[i + 2] + m[12 + r];
                        low[r] = std::min(low[r], v);
                        high[r] = std::max(high[r], v);
                    }
                }
            }
        }
        for (const auto& child : node.value("children", json::array())) {
            boundsOf(asset, child.get<std::size_t>(), m, low, high);
        }
    }

    std::size_t nodeIndex(const json& document, const json* node) {
        for (std::size_t i = 0; i < document["nodes"].size(); ++i) {
            if (&document["nodes"][i] == node) {
                return i;
            }
        }
        return document["nodes"].size();
    }

    /// The transform of the nodes above node `target` (and its own when
    /// `including`), found from the scene's root.
    bool transformTo(const json& document, std::size_t at, std::size_t target, const std::array<double, 16>& above, std::array<double, 16>& out) {
        if (at == target) {
            out = above;
            return true;
        }
        const json& node = document["nodes"][at];
        std::array<double, 16> local{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (node.contains("matrix")) {
            for (std::size_t i = 0; i < 16; ++i) {
                local[i] = node["matrix"][i].get<double>();
            }
        }
        std::array<double, 16> m{};
        for (std::size_t c = 0; c < 4; ++c) {
            for (std::size_t r = 0; r < 4; ++r) {
                for (std::size_t k = 0; k < 4; ++k) {
                    m[c * 4 + r] += above[k * 4 + r] * local[c * 4 + k];
                }
            }
        }
        for (const auto& child : node.value("children", json::array())) {
            if (transformTo(document, child.get<std::size_t>(), target, m, out)) {
                return true;
            }
        }
        return false;
    }

    /// The world bounds (in the board's millimetres, z up) of what node
    /// `node` holds.
    std::pair<std::array<double, 3>, std::array<double, 3>> boardBounds(const Asset& asset, const json* node) {
        const std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::array<double, 16> above = identity;
        const std::size_t root = asset.document["scenes"][0]["nodes"][0].get<std::size_t>();
        REQUIRE(transformTo(asset.document, root, nodeIndex(asset.document, node), identity, above));
        std::array<double, 3> low{1e300, 1e300, 1e300};
        std::array<double, 3> high{-1e300, -1e300, -1e300};
        boundsOf(asset, nodeIndex(asset.document, node), above, low, high);
        // glTF's metres, y up, back to millimetres, z up.
        return {{low[0] * 1000.0, -high[2] * 1000.0, low[1] * 1000.0}, {high[0] * 1000.0, -low[2] * 1000.0, high[1] * 1000.0}};
    }

    std::string stepModelFootprint(const std::string& reference, const std::string& at, const std::string& rest, const std::string& layer = "F.Cu") {
        return "  (footprint \"L:F\" (layer \"" + layer + "\") (at " + at + ")\n    (property \"Reference\" \"" + reference +
               "\" (at 0 0) (layer \"F.Fab\"))\n    " + rest + ")\n";
    }

    qicad::Board stepModelBoard(const std::string& footprints) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05))))\n"
            "  (gr_rect (start 0 0) (end 60 40) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n" +
            footprints + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::Environment stepModelEnvironment() {
        qicad::Environment environment;
        environment.useProcessEnvironment = false;
        environment.environmentVariables["FIXTURES"] = stepModels.generic_string();
        return environment;
    }

    const json* materialNamed(const json& document, const std::string& name) {
        for (const json& material : document["materials"]) {
            if (material["name"] == name) {
                return &material;
            }
        }
        return nullptr;
    }

}  // namespace

TEST_CASE("step meshing: closed solids of known volume, each triangle within the error") {
    const double pi = std::numbers::pi;
    struct Fixture {
        std::string name;
        double volume;
        double area;
        bool curved;
    };
    // Each volume exact, each area (for how far the volume may be out) at least
    // the solid's.
    const std::vector<Fixture> fixtures{
        {"box.step", 10.0 * 20.0 * 5.0, 700.0, false},
        {"inch_box.step", 25.4 * 12.7 * 6.35, 1130.0, false},
        {"cylinder.step", pi * 4.0 * 5.0, 2.0 * pi * 2.0 * 5.0 + 2.0 * pi * 4.0, true},
        {"cone.step", pi * 9.0 * 4.0 / 3.0, pi * 3.0 * 5.0 + pi * 9.0, true},
        {"sphere.step", 4.0 / 3.0 * pi * 27.0, 4.0 * pi * 9.0, true},
        // Radius 2, cut flat at z = -1.2 and z = 1.6.
        {"ball.step", pi * ((4.0 * 1.6 - 1.6 * 1.6 * 1.6 / 3.0) - (4.0 * -1.2 + 1.2 * 1.2 * 1.2 / 3.0)), 2.0 * pi * 2.0 * 2.8 + pi * (1.6 * 1.6 + 1.2 * 1.2),
         true},
        // cone.step with no seam: the side's loop only its base, winding round
        // the surface, the face a cap cut open up to the apex.
        {"seamless_cone.step", pi * 9.0 * 4.0 / 3.0, pi * 3.0 * 5.0 + pi * 9.0, true},
        {"torus.step", 2.0 * pi * pi * 5.0 * 1.0, 4.0 * pi * pi * 5.0 * 1.0, true},
        // A degree-2 Bézier patch over 10 × 10 mm: its mean height is its
        // control points' (5, 6, 5 / 6, 9, 6 / 5, 6, 5).
        {"bspline.step", 100.0 * 53.0 / 9.0, 450.0, true},
    };
    for (const Fixture& fixture : fixtures) {
        const step::Geometry geometry = fixtureGeometry(fixture.name);
        CHECK(geometry.problems.empty());
        REQUIRE(geometry.bodies.size() == std::size_t{1});
        std::size_t coarse = 0;
        for (const double maxError : {0.05, 0.01}) {
            std::vector<std::string> problems;
            const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
            CHECK(problems.empty());
            CHECK(meshed.closed);
            CHECK(std::ranges::all_of(meshed.triangles.positions, [](const Vector3d& p) { return std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z()); }));
            CHECK(meshed.volume > 0.0);
            CHECK(std::abs(meshed.volume - fixture.volume) <= maxError * fixture.area);
            if (!fixture.curved) {
                CHECK(std::abs(meshed.volume - fixture.volume) < 1e-9 * fixture.volume);
            }
            if (maxError == 0.05) {
                coarse = meshed.triangles.triangles.size();
            } else if (fixture.curved) {
                // Finer for a smaller error.
                CHECK(meshed.triangles.triangles.size() > coarse);
            }
            // Corners on the surface, and nothing between them further from it
            // than the error.
            const auto check = [&](auto off) {
                const auto [corners, between] = deviations(meshed.triangles, off);
                CHECK(corners < 1e-9);
                CHECK(between <= maxError * 1.0001);
            };
            if (fixture.name == "sphere.step") {
                check([](const Vector3d& p) { return p.magnitude() - 3.0; });
            } else if (fixture.name == "ball.step") {
                check([](const Vector3d& p) { return p.z() > -1.2 + 1e-9 && p.z() < 1.6 - 1e-9 ? p.magnitude() - 2.0 : 0.0; });
            } else if (fixture.name == "torus.step") {
                check([](const Vector3d& p) { return std::hypot(std::hypot(p.x(), p.y()) - 5.0, p.z()) - 1.0; });
            } else if (fixture.name == "cylinder.step") {
                // The side's points; the ends are flat.
                check([](const Vector3d& p) { return p.z() > 1e-9 && p.z() < 5.0 - 1e-9 ? std::hypot(p.x(), p.y()) - 2.0 : 0.0; });
            } else if (fixture.name == "cone.step" || fixture.name == "seamless_cone.step") {
                // How far inside the cone's side (in its half plane) a point off the base is.
                check([](const Vector3d& p) { return p.z() > 1e-9 ? (std::hypot(p.x(), p.y()) * 4.0 + p.z() * 3.0 - 12.0) / 5.0 : 0.0; });
            }
        }
    }
}

namespace {

    /// A tube along z, 6 mm long, its inside a cylinder of radius 2 and its
    /// outside `outside` (on which `at(θ, z)` is the point at polar angle θ),
    /// with a window cut through its wall from z = 2 to z = 4 and from θ = 1 to
    /// θ = 2.2: each curved face whole round (on a seam at θ = 0), with a hole.
    step::Geometry windowedTube(const step::Surface& outside, const std::function<Vector3d(double, double)>& at,
                                const std::function<step::Curve(double)>& round) {
        using step::Geometry;
        Geometry g;
        const auto vertex = [&](const Vector3d& p) {
            g.vertices.push_back(p);
            return g.vertices.size() - 1;
        };
        const auto edge = [&](std::size_t a, std::size_t b, step::Curve curve) {
            g.curves.push_back(std::move(curve));
            g.edges.push_back({a, b, g.curves.size() - 1, true});
            return g.edges.size() - 1;
        };
        const auto line = [&](std::size_t a, std::size_t b) {
            const Vector3d from = g.vertices[a];
            return edge(a, b, step::curve::Line{from, (g.vertices[b] - from) / (g.vertices[b] - from).magnitude()});
        };
        const auto circle = [](double z, double r) {
            step::curve::Circle c;
            c.frame.origin = Vector3d(0.0, 0.0, z);
            c.radius = r;
            return step::Curve(c);
        };
        const auto inner = [](double t, double z) { return Vector3d(2.0 * std::cos(t), 2.0 * std::sin(t), z); };
        const double t1 = 1.0;
        const double t2 = 2.2;
        const std::size_t o0 = vertex(at(0.0, 0.0));
        const std::size_t o6 = vertex(at(0.0, 6.0));
        const std::size_t i0 = vertex(inner(0.0, 0.0));
        const std::size_t i6 = vertex(inner(0.0, 6.0));
        const std::size_t oa2 = vertex(at(t1, 2.0));
        const std::size_t ob2 = vertex(at(t2, 2.0));
        const std::size_t oa4 = vertex(at(t1, 4.0));
        const std::size_t ob4 = vertex(at(t2, 4.0));
        const std::size_t ia2 = vertex(inner(t1, 2.0));
        const std::size_t ib2 = vertex(inner(t2, 2.0));
        const std::size_t ia4 = vertex(inner(t1, 4.0));
        const std::size_t ib4 = vertex(inner(t2, 4.0));
        const std::size_t outerBottom = edge(o0, o0, round(0.0));
        const std::size_t outerTop = edge(o6, o6, round(6.0));
        const std::size_t outerSeam = line(o0, o6);
        const std::size_t innerBottom = edge(i0, i0, circle(0.0, 2.0));
        const std::size_t innerTop = edge(i6, i6, circle(6.0, 2.0));
        const std::size_t innerSeam = line(i0, i6);
        const std::size_t outerLow = edge(oa2, ob2, round(2.0));
        const std::size_t outerHigh = edge(oa4, ob4, round(4.0));
        const std::size_t outerFirst = line(oa2, oa4);
        const std::size_t outerSecond = line(ob2, ob4);
        const std::size_t innerLow = edge(ia2, ib2, circle(2.0, 2.0));
        const std::size_t innerHigh = edge(ia4, ib4, circle(4.0, 2.0));
        const std::size_t innerFirst = line(ia2, ia4);
        const std::size_t innerSecond = line(ib2, ib4);
        const std::size_t lowFirst = line(ia2, oa2);
        const std::size_t lowSecond = line(ib2, ob2);
        const std::size_t highFirst = line(ia4, oa4);
        const std::size_t highSecond = line(ib4, ob4);
        const auto plane = [&](const Vector3d& origin, const Vector3d& z, const Vector3d& x) {
            step::surface::Plane p;
            p.frame.origin = origin;
            p.frame.z = z;
            p.frame.x = x;
            p.frame.y = z.cross(x);
            g.surfaces.emplace_back(p);
            return g.surfaces.size() - 1;
        };
        const auto face = [&](std::size_t surface, bool sameSense, std::vector<std::vector<Geometry::Use>> loops) {
            g.faces.push_back({g.faces.size() + 1, surface, std::move(loops), sameSense, std::nullopt, {}});
        };
        g.surfaces.push_back(outside);
        face(g.surfaces.size() - 1, true,
             {{{outerBottom, true}, {outerSeam, true}, {outerTop, false}, {outerSeam, false}},
              {{outerFirst, true}, {outerHigh, true}, {outerSecond, false}, {outerLow, false}}});
        g.surfaces.emplace_back(step::surface::Cylinder{{}, 2.0});
        face(g.surfaces.size() - 1, false,
             {{{innerSeam, true}, {innerTop, true}, {innerSeam, false}, {innerBottom, false}},
              {{innerLow, true}, {innerSecond, true}, {innerHigh, false}, {innerFirst, false}}});
        face(plane({0.0, 0.0, 0.0}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}), true, {{{outerBottom, false}}, {{innerBottom, true}}});
        face(plane({0.0, 0.0, 6.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}), true, {{{outerTop, true}}, {{innerTop, false}}});
        face(plane({0.0, 0.0, 2.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}), true, {{{lowFirst, true}, {outerLow, true}, {lowSecond, false}, {innerLow, false}}});
        face(plane({0.0, 0.0, 4.0}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}), true,
             {{{innerHigh, true}, {highSecond, true}, {outerHigh, false}, {highFirst, false}}});
        face(plane({0.0, 0.0, 0.0}, {-std::sin(t1), std::cos(t1), 0.0}, {std::cos(t1), std::sin(t1), 0.0}), true,
             {{{innerFirst, true}, {highFirst, true}, {outerFirst, false}, {lowFirst, false}}});
        face(plane({0.0, 0.0, 0.0}, {std::sin(t2), -std::cos(t2), 0.0}, {std::cos(t2), std::sin(t2), 0.0}), true,
             {{{lowSecond, true}, {outerSecond, true}, {highSecond, false}, {innerSecond, false}}});
        Geometry::Body body;
        body.id = 1;
        Geometry::Shell shell;
        for (std::size_t f = 0; f < g.faces.size(); ++f) {
            shell.faces.push_back(f);
        }
        body.shells.push_back(shell);
        g.bodies.push_back(body);
        return g;
    }

}  // namespace

TEST_CASE("step meshing: a lattice's lines across a span gone wrong throw, rather than run on") {
    step::Lattice lattice;
    lattice.lines = {0.0, 1.0, 2.0};
    lattice.period = 3.0;
    lattice.tolerance = 1e-9;
    CHECK((lattice.between(0.5, 7.5) == std::vector<double>{1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0}));
    CHECK((lattice.between(7.5, 0.5) == std::vector<double>{7.0, 6.0, 5.0, 4.0, 3.0, 2.0, 1.0}));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (const auto& [a, b] : std::vector<std::pair<double, double>>{{0.0, 1e103}, {-1e20, 0.0}, {0.0, inf}, {-inf, 0.0}, {nan, 1.0}, {1.0, nan}}) {
        bool threw = false;
        try {
            (void)lattice.between(a, b);
        } catch (const step::Lattice::Runaway&) {
            threw = true;
        }
        CHECK(threw);
    }
    // Without a period, a span of any length has only the lines there are.
    lattice.period.reset();
    CHECK((lattice.between(-1e103, 1e103) == std::vector<double>{0.0, 1.0, 2.0}));
    CHECK((lattice.between(-inf, inf) == std::vector<double>{0.0, 1.0, 2.0}));
}

TEST_CASE("step meshing: faces bending one way swept between lines across them") {
    const double pi = std::numbers::pi;
    const double t1 = 1.0;
    const double t2 = 2.2;
    // How far a point lies from the planes the tube's flat faces are on.
    const auto offFlat = [&](const Vector3d& p) {
        double off = std::abs(p.z());
        for (const double z : {2.0, 4.0, 6.0}) {
            off = std::min(off, std::abs(p.z() - z));
        }
        for (const double t : {t1, t2}) {
            off = std::min(off, std::abs(p.y() * std::cos(t) - p.x() * std::sin(t)));
        }
        return off;
    };
    const auto offInner = [](const Vector3d& p) { return std::abs(std::hypot(p.x(), p.y()) - 2.0); };
    struct Fixture {
        std::string name;
        step::Geometry geometry;
        double volume;
        std::function<double(const Vector3d&)> offOuter;
    };
    const double slope = 1.0 / 6.0;
    step::surface::Cone cone;
    cone.radius = 3.0;
    cone.semiAngle = std::atan(slope);
    const auto coneRadius = [=](double z) { return 3.0 + z * slope; };
    step::curve::Ellipse ellipse;
    ellipse.major = 4.0;
    ellipse.minor = 3.0;
    // The ellipse's point at polar angle θ, and its own parameter there.
    const auto ellipseAt = [](double t, double z) {
        const double r = 12.0 / std::hypot(3.0 * std::cos(t), 4.0 * std::sin(t));
        return Vector3d(r * std::cos(t), r * std::sin(t), z);
    };
    const auto ellipseParameter = [](double t) { return std::atan2(4.0 * std::sin(t), 3.0 * std::cos(t)); };
    std::vector<Fixture> fixtures;
    fixtures.push_back({"cylinder",
                        windowedTube(step::surface::Cylinder{{}, 3.0}, [](double t, double z) { return Vector3d(3.0 * std::cos(t), 3.0 * std::sin(t), z); },
                                     [](double z) {
                                         step::curve::Circle c;
                                         c.frame.origin = Vector3d(0.0, 0.0, z);
                                         c.radius = 3.0;
                                         return step::Curve(c);
                                     }),
                        // Less the window: 1.2 rad of the ring between radii 2 and 3, 2 mm high.
                        pi * (9.0 - 4.0) * 6.0 - 0.6 * (9.0 - 4.0) * 2.0, [](const Vector3d& p) { return std::abs(std::hypot(p.x(), p.y()) - 3.0); }});
    fixtures.push_back({"cone",
                        windowedTube(
                            cone, [&](double t, double z) { return Vector3d(coneRadius(z) * std::cos(t), coneRadius(z) * std::sin(t), z); },
                            [&](double z) {
                                step::curve::Circle c;
                                c.frame.origin = Vector3d(0.0, 0.0, z);
                                c.radius = coneRadius(z);
                                return step::Curve(c);
                            }),
                        // Radius 3 to 4 over 6 mm (∫πr² dz = 2π(4³ − 3³)), less the bore,
                        // less the window (0.6 ∫ r² − 4 dz from z = 2 to 4).
                        2.0 * pi * (64.0 - 27.0) - pi * 4.0 * 6.0 - 0.6 * (2.0 * (std::pow(11.0 / 3.0, 3) - std::pow(10.0 / 3.0, 3)) - 8.0),
                        [&](const Vector3d& p) { return std::abs(std::hypot(p.x(), p.y()) - coneRadius(p.z())) / std::sqrt(1.0 + slope * slope); }});
    fixtures.push_back({"extrusion",
                        windowedTube(step::surface::Extrusion{ellipse, {0.0, 0.0, 1.0}}, ellipseAt,
                                     [&](double z) {
                                         step::curve::Ellipse e = ellipse;
                                         e.frame.origin = Vector3d(0.0, 0.0, z);
                                         return step::Curve(e);
                                     }),
                        // An elliptic sector's area is ab/2 times the span of the
                        // ellipse's own parameter.
                        pi * 12.0 * 6.0 - pi * 4.0 * 6.0 - 2.0 * (6.0 * (ellipseParameter(t2) - ellipseParameter(t1)) - 2.0 * (t2 - t1)),
                        [](const Vector3d& p) {
                            // To first order: the ellipse's equation over its gradient.
                            const double f = p.x() * p.x() / 16.0 + p.y() * p.y() / 9.0 - 1.0;
                            return std::abs(f) / std::hypot(p.x() / 8.0, p.y() / 4.5);
                        }});
    for (const Fixture& fixture : fixtures) {
        std::size_t coarse = 0;
        for (const double maxError : {0.05, 0.01, 0.001}) {
            std::vector<std::string> problems;
            std::size_t swept = 0;
            const Meshed meshed = meshedBody(fixture.geometry, 0, maxError, &problems, &swept);
            CHECK(problems.empty());
            // Inside and out, each with its hole.
            if (swept != 2) {
                test::fail(__FILE__, __LINE__, std::format("{}: {} faces swept at {}", fixture.name, swept, maxError));
            }
            CHECK(meshed.closed);
            CHECK(std::abs(meshed.volume - fixture.volume) <= maxError * 300.0);
            if (maxError < 0.05) {
                CHECK(meshed.triangles.triangles.size() > coarse);
            }
            coarse = meshed.triangles.triangles.size();
            const auto [corners, between] =
                deviations(meshed.triangles, [&](const Vector3d& p) { return std::min({offFlat(p), offInner(p), fixture.offOuter(p)}); });
            CHECK(corners < 1e-9);
            CHECK(between <= maxError * 1.0001);
        }
    }
}

TEST_CASE("step evaluation: the parameter of a point on a spline that turns back on itself") {
    // A cubic Bézier curve 9 mm out along x and back 0.3 mm above: each point
    // of one leg near points of the other far from it along the curve.
    const step::Curve curve =
        step::curve::Spline{3, {Vector3d(0.0, 0.0, 0.0), Vector3d(12.0, 0.0, 0.0), Vector3d(12.0, 0.3, 0.0), Vector3d(0.0, 0.3, 0.0)}, {}, {0, 0, 0, 0, 1, 1, 1, 1}};
    double worst = 0.0;
    for (int i = 0; i <= 200; ++i) {
        const Vector3d p = step::evaluate(curve, i / 200.0).point;
        worst = std::max(worst, (step::evaluate(curve, step::parameterOf(curve, p)).point - p).magnitude());
    }
    CHECK(worst < 1e-9);
}

namespace {

    /// Whether each loop of each face follows on: each edge, the way the loop
    /// takes it, ending where the next starts.
    bool loopsFollowOn(const step::Geometry& geometry) {
        for (const step::Geometry::Face& face : geometry.faces) {
            for (const std::vector<step::Geometry::Use>& loop : face.loops) {
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    const step::Geometry::Use& here = loop[i];
                    const step::Geometry::Use& next = loop[(i + 1) % loop.size()];
                    const std::size_t end = here.forward ? geometry.edges[here.edge].end : geometry.edges[here.edge].start;
                    const std::size_t start = next.forward ? geometry.edges[next.edge].start : geometry.edges[next.edge].end;
                    if ((geometry.vertices[end] - geometry.vertices[start]).magnitude() > 1e-9) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    /// How far a point off the flat ends of a cylinder about z, from z = 0 to
    /// `height`, is from its side of radius `radius`.
    double offCylinderSide(const Vector3d& p, double radius, double height) {
        return p.z() > 1e-9 && p.z() < height - 1e-9 ? std::hypot(p.x(), p.y()) - radius : 0.0;
    }

}  // namespace

TEST_CASE("step meshing: an edge whose file has its start and end the wrong way round") {
    // A cylinder of radius 2 and height 5 whose base is two half circles, one
    // of them from the end of its circle to its start as the file has it: the
    // edge turned, both loops it is in follow on, and it is the half circle
    // they need.
    const step::Geometry geometry = fixtureGeometry("turned_edge.step");
    CHECK(geometry.problems.empty());
    CHECK(loopsFollowOn(geometry));
    const double pi = std::numbers::pi;
    for (const double maxError : {0.05, 0.01}) {
        std::vector<std::string> problems;
        const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
        CHECK(problems.empty());
        CHECK(meshed.closed);
        CHECK(std::abs(meshed.volume - pi * 4.0 * 5.0) <= maxError * (2.0 * pi * 2.0 * 5.0 + 2.0 * pi * 4.0));
        const auto [corners, between] = deviations(meshed.triangles, [](const Vector3d& p) { return offCylinderSide(p, 2.0, 5.0); });
        CHECK(corners < 1e-9);
        CHECK(between <= maxError * 1.0001);
    }
}

TEST_CASE("step meshing: two edges along one line, and a face between them of no width") {
    // A cylinder of radius 2 and height 5 whose side is two faces, on
    // cylinders turned from each other, either side of a ring of no width at
    // z = 2.5 between two circles: each its own vertex at the same point,
    // turning the other way.  The two take the same points, and the ring no
    // triangles.
    const step::Geometry geometry = fixtureGeometry("twin_edges.step");
    CHECK(geometry.problems.empty());
    const double pi = std::numbers::pi;
    for (const double maxError : {0.05, 0.01}) {
        std::vector<std::string> problems;
        const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
        CHECK(problems.empty());
        CHECK(meshed.closed);
        CHECK(std::abs(meshed.volume - pi * 4.0 * 5.0) <= maxError * (2.0 * pi * 2.0 * 5.0 + 2.0 * pi * 4.0));
        const auto [corners, between] = deviations(meshed.triangles, [](const Vector3d& p) { return offCylinderSide(p, 2.0, 5.0); });
        CHECK(corners < 1e-9);
        CHECK(between <= maxError * 1.0001);
    }
}

TEST_CASE("step meshing: a flat face whose outline crosses itself") {
    // A prism 1 high on a square 4 wide, each side of its outline running on
    // 0.2 past the next and back across the corner: round the square once,
    // and round each corner's small triangle the other way, so that its
    // volume counted with those signs is 16 less four triangles of 0.02.
    const step::Geometry geometry = fixtureGeometry("crossed_loops.step");
    CHECK(geometry.problems.empty());
    for (const double maxError : {0.05, 0.01}) {
        std::vector<std::string> problems;
        const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
        CHECK(problems.empty());
        CHECK(meshed.closed);
        CHECK(std::abs(meshed.volume - (16.0 - 4.0 * 0.02)) < 1e-9 * 16.0);
    }
}

TEST_CASE("step meshing: a sliver of face between two curves for one line") {
    // A quarter of a disc 1 in radius, 1 high, whose curved side's top edge is
    // a cubic Bézier curve along the quarter circle (at most 0.00027 outside
    // it), the top a plane up to the circle, and a sliver of plane between
    // the two.  The curve's edge and the circle's take the same points.
    const step::Geometry geometry = fixtureGeometry("sliver.step");
    CHECK(geometry.problems.empty());
    const double pi = std::numbers::pi;
    for (const double maxError : {0.05, 0.01}) {
        std::vector<std::string> problems;
        const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
        CHECK(problems.empty());
        CHECK(meshed.closed);
        CHECK(std::abs(meshed.volume - pi / 4.0) <= maxError * (pi / 2.0 + pi / 2.0 + 2.0));
        // The curved side's points (off the flat sides) within the error of
        // it, give or take how far the curve strays from the circle.
        const auto [corners, between] = deviations(
            meshed.triangles, [](const Vector3d& p) { return p.x() > 1e-9 && p.y() > 1e-9 ? offCylinderSide(p, 1.0, 1.0) : 0.0; });
        CHECK(corners < 3e-4);
        CHECK(between <= maxError * 1.0001 + 3e-4);
    }
}

TEST_CASE("step meshing: no edge's points all but one where its spline all but stops") {
    // A box 1 wide and 1 high whose top meets its front along a straight
    // quintic B-spline, from 4e-9 of its parameter before one of its knots:
    // the spline's points between there and the knot all but one.
    const step::Geometry geometry = fixtureGeometry("straight_spline.step");
    CHECK(geometry.problems.empty());
    double low = 1e300;
    double high = -1e300;
    for (const Vector3d& v : geometry.vertices) {
        low = std::min(low, v.x());
        high = std::max(high, v.x());
    }
    for (const double maxError : {0.05, 0.01}) {
        std::vector<std::string> problems;
        const Meshed meshed = meshedBody(geometry, 0, maxError, &problems);
        CHECK(problems.empty());
        CHECK(meshed.closed);
        CHECK(std::abs(meshed.volume - (high - low)) < 1e-9);
        std::vector<double> along;
        for (const Vector3d& p : meshed.triangles.positions) {
            if (std::abs(p.y()) < 1e-12 && std::abs(p.z() - 1.0) < 1e-12) {
                along.push_back(p.x());
            }
        }
        std::ranges::sort(along);
        along.erase(std::unique(along.begin(), along.end()), along.end());
        double nearest = 1e300;
        for (std::size_t i = 1; i < along.size(); ++i) {
            nearest = std::min(nearest, along[i] - along[i - 1]);
        }
        CHECK(along.size() > std::size_t{2});
        CHECK(nearest >= maxError / 100.0);
    }
}

TEST_CASE("step meshing: icospheres") {
    for (const int n : {1, 2, 3, 7}) {
        const qicad::detail::Icosphere& ball = qicad::detail::icosphere(n);
        CHECK(ball.frequency == n);
        CHECK(ball.points.size() == static_cast<std::size_t>(10 * n * n + 2));
        CHECK(ball.triangles.size() == static_cast<std::size_t>(20 * n * n));
        std::map<std::pair<std::uint32_t, std::uint32_t>, int> sides;
        double deviation = 0.0;
        double longest = 0.0;
        for (const auto& [a, b, c] : ball.triangles) {
            const Vector3d& p = ball.points[a];
            const Vector3d& q = ball.points[b];
            const Vector3d& r = ball.points[c];
            const Vector3d normal = (q - p).cross(r - p);
            // Counter-clockwise seen from outside.
            CHECK(normal.dot(p + q + r) > 0.0);
            deviation = std::max(deviation, 1.0 - normal.dot(p) / normal.magnitude());
            longest = std::max({longest, (q - p).magnitude(), (r - q).magnitude(), (p - r).magnitude()});
            ++sides[{a, b}];
            ++sides[{b, c}];
            ++sides[{c, a}];
        }
        // Closed: each side taken once each way.
        for (const auto& [side, count] : sides) {
            CHECK(count == 1);
            CHECK(sides.contains({side.second, side.first}));
        }
        for (const Vector3d& point : ball.points) {
            CHECK(std::abs(point.magnitude() - 1.0) < 1e-12);
        }
        CHECK(std::abs(deviation - ball.deviation) < 1e-12);
        CHECK(std::abs(longest - ball.longestSide) < 1e-12);
    }
    // The coarsest within the error, and no coarser.
    for (const auto& [radius, maxError] : {std::pair{3.0, 0.01}, std::pair{0.25, 0.001}, std::pair{40.0, 0.001}}) {
        const qicad::detail::Icosphere& ball = qicad::detail::icosphereWithin(radius, maxError);
        CHECK(ball.deviation * radius <= maxError);
        CHECK(qicad::detail::icosphere(ball.frequency - 1).deviation * radius > maxError);
    }
    // A sphere no bigger than the error: the icosahedron.
    CHECK(qicad::detail::icosphereWithin(0.001, 0.01).frequency == 1);
}

TEST_CASE("step meshing: spheres from icospheres") {
    // A whole sphere is the icosphere for its radius and error.
    const step::Geometry sphere = fixtureGeometry("sphere.step");
    const Meshed whole = meshedBody(sphere, 0, 0.01);
    const qicad::detail::Icosphere& wholeBall = qicad::detail::icosphereWithin(3.0, 0.01);
    CHECK(whole.triangles.triangles.size() == wholeBall.triangles.size());
    double smallest = 1e300;
    double largest = 0.0;
    for (const auto& [a, b, c] : whole.triangles.triangles) {
        const Vector3d& p = whole.triangles.positions[a];
        const double area = (whole.triangles.positions[b] - p).cross(whole.triangles.positions[c] - p).magnitude() / 2.0;
        smallest = std::min(smallest, area);
        largest = std::max(largest, area);
    }
    // About one size everywhere, poles and all.
    CHECK(largest < 2.0 * smallest);

    // Part of one: the icosphere's own points away from the cuts, with the
    // way out of the sphere at every point of it.
    const step::Geometry cut = fixtureGeometry("ball.step");
    const Meshed band = meshedBody(cut, 0, 0.01);
    const qicad::detail::Icosphere& ball = qicad::detail::icosphereWithin(2.0, 0.01);
    const double clear = 2.0 * ball.longestSide;
    std::size_t inner = 0;
    for (std::size_t i = 0; i < band.triangles.positions.size(); ++i) {
        const Vector3d& p = band.triangles.positions[i];
        if (p.z() > -1.2 + 1e-9 && p.z() < 1.6 - 1e-9) {
            CHECK((band.triangles.normals[i] - p / 2.0).magnitude() < 1e-9);
        }
        if (p.z() < -1.2 + clear || p.z() > 1.6 - clear) {
            continue;
        }
        ++inner;
        const bool onBall = std::ranges::any_of(ball.points, [&](const Vector3d& u) { return (u * 2.0 - p).magnitude() < 1e-9; });
        CHECK(onBall);
    }
    CHECK(inner > std::size_t{100});
}

TEST_CASE("step meshing: an assembly's placements, names and colours") {
    const step::Geometry geometry = fixtureGeometry("assembly.step");
    CHECK(geometry.problems.empty());
    REQUIRE(geometry.roots.size() == std::size_t{1});
    const auto& top = geometry.shapes[geometry.roots.front()];
    CHECK_EQ(top.name, "assembly");
    REQUIRE(top.children.size() == std::size_t{3});
    CHECK_EQ(top.children[0].name, "block 1");
    CHECK_EQ(top.children[1].name, "block 2");
    CHECK_EQ(top.children[0].shape, top.children[1].shape);
    // The second block turned a quarter turn about z: its x along y.
    const qicad::Matrix4x4d& turned = top.children[1].placement;
    CHECK(std::abs(turned[0, 1] - 1.0) < 1e-12);
    CHECK(std::abs(turned[3, 0]) < 1e-12);
    CHECK(std::abs(turned[3, 1] - 10.0) < 1e-12);
    CHECK(std::abs(turned[3, 2] - 2.0) < 1e-12);
    REQUIRE(geometry.bodies.size() == std::size_t{2});
    const auto& block = geometry.bodies[0];
    REQUIRE(block.colour.has_value());
    CHECK(std::abs(block.colour->rgb.blue - 0.8) < 1e-12);
    std::size_t red = 0;
    for (const auto& shell : block.shells) {
        for (const std::size_t face : shell.faces) {
            red += geometry.faces[face].colour && geometry.faces[face].colour->rgb.red == 1.0 ? 1U : 0U;
        }
    }
    CHECK_EQ(red, std::size_t{1});
    REQUIRE(geometry.bodies[1].colour.has_value());
    CHECK(std::abs(geometry.bodies[1].colour->transparency - 0.6) < 1e-12);
}

TEST_CASE("step meshing: names decoded to UTF-8, whatever the file holds") {
    // Bytes not in UTF-8 sequences become ISO 8859-1; valid UTF-8 stays.
    using qicad::detail::validUtf8;
    CHECK_EQ(validUtf8("plain"), std::string("plain"));
    CHECK_EQ(validUtf8("caf\xC3\xA9 \xF0\x9F\x98\x80"), std::string("caf\xC3\xA9 \xF0\x9F\x98\x80"));
    CHECK_EQ(validUtf8("\xCA\xE4\xC8\xEB" "1"), std::string("\xC3\x8A\xC3\xA4\xC3\x88\xC3\xAB" "1"));
    CHECK_EQ(validUtf8("\xC3"), std::string("\xC3\x83"));              // cut short
    CHECK_EQ(validUtf8("\xC0\xAF"), std::string("\xC3\x80\xC2\xAF"));  // overlong
    CHECK_EQ(validUtf8("\xED\xA0\x80"), std::string("\xC3\xAD\xC2\xA0\xC2\x80"));  // a surrogate

    // The assembly fixture renamed with each of the format's escapes, and
    // with raw bytes some files hold: UTF-8, and GBK.
    std::string text = fileText(stepModels / "assembly.step");
    const auto rename = [&](const std::string& from, const std::string& to) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    };
    rename("PRODUCT('assembly','assembly'", R"(PRODUCT('caf\X\E9 \S\a','caf\X\E9 \S\a')");
    rename("NEXT_ASSEMBLY_USAGE_OCCURRENCE('block 1','block 1'", R"(NEXT_ASSEMBLY_USAGE_OCCURRENCE('\X2\04220432\X0\ \X2\D83DDE00\X0\','\X2\04220432\X0\ \X2\D83DDE00\X0\')");
    rename("NEXT_ASSEMBLY_USAGE_OCCURRENCE('block 2','block 2'", "NEXT_ASSEMBLY_USAGE_OCCURRENCE('\xCA\xE4\xC8\xEB" "2','\xCA\xE4\xC8\xEB" "2'");
    rename("NEXT_ASSEMBLY_USAGE_OCCURRENCE('lens','lens'", "NEXT_ASSEMBLY_USAGE_OCCURRENCE('lens \xC3\xA9','lens \xC3\xA9'");
    rename("MANIFOLD_SOLID_BREP('block'", R"(MANIFOLD_SOLID_BREP('\X4\0001F600\X0\''s \\ \PA\x')");
    const auto source = step::Source::parse(text);
    REQUIRE_OK(source);
    const step::Geometry geometry = step::geometryOf(*source);
    REQUIRE(geometry.roots.size() == std::size_t{1});
    const auto& top = geometry.shapes[geometry.roots.front()];
    CHECK_EQ(top.name, std::string("caf\xC3\xA9 \xC3\xA1"));
    REQUIRE(top.children.size() == std::size_t{3});
    CHECK_EQ(top.children[0].name, std::string("\xD0\xA2\xD0\xB2 \xF0\x9F\x98\x80"));
    CHECK_EQ(top.children[1].name, std::string("\xC3\x8A\xC3\xA4\xC3\x88\xC3\xAB" "2"));
    CHECK_EQ(top.children[2].name, std::string("lens \xC3\xA9"));
    REQUIRE(!geometry.bodies.empty());
    CHECK_EQ(geometry.bodies[0].name, std::string("\xF0\x9F\x98\x80's \\ x"));

    // In a glTF export: valid UTF-8 JSON (as readGlb() parses it), the names in it.
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "qicad_gltf_names";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    std::ofstream(directory / "named.step", std::ios::binary) << text;
    const auto board = stepModelBoard(stepModelFootprint("R1", "20 10", "(attr smd) (model \"" + (directory / "named.step").generic_string() + "\")"));
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(stepModelEnvironment(), nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    std::set<std::string> names;
    for (const json& node : asset->document["nodes"]) {
        names.insert(node.value("name", std::string()));
    }
    CHECK(names.contains("\xC3\x8A\xC3\xA4\xC3\x88\xC3\xAB" "2"));
    CHECK(names.contains("\xD0\xA2\xD0\xB2 \xF0\x9F\x98\x80"));
    std::filesystem::remove_all(directory);
}

TEST_CASE("board gltf: footprints' STEP models meshed once, placed, and coloured") {
    const auto board = stepModelBoard(stepModelFootprint("R1", "20 10", "(attr smd) (model \"${FIXTURES}/box.step\")") +
                                      stepModelFootprint("R2", "40 10", "(attr smd) (model \"${FIXTURES}/box.step\" (offset (xyz 1 2 3)))") +
                                      stepModelFootprint("U1", "10 30 90", "(attr smd) (model \"${FIXTURES}/assembly.step\")") +
                                      stepModelFootprint("R3", "50 30", "(attr smd) (model \"${FIXTURES}/inch_box.step\")", "B.Cu") +
                                      stepModelFootprint("R4", "30 30", "(attr smd) (model \"${FIXTURES}/cylinder.step\" (scale (xyz 2 2 2)))"));
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.01;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    const auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;

    // Each in its footprint's folder, named for its file.
    const json* r1 = nodeAt(document, {"PCB", "Components", "R1", "box"});
    const json* r2 = nodeAt(document, {"PCB", "Components", "R2", "box"});
    REQUIRE(r1 != nullptr);
    REQUIRE(r2 != nullptr);
    // One mesh for the box, wherever it is.
    REQUIRE(r1->contains("mesh"));
    CHECK_EQ((*r1)["mesh"], (*r2)["mesh"]);
    // On the board's top face (1.6 mm up), y turned up as in the STEP file.
    const auto near = [](const std::array<double, 3>& a, const std::array<double, 3>& b, double within = 1e-4) {
        return std::abs(a[0] - b[0]) < within && std::abs(a[1] - b[1]) < within && std::abs(a[2] - b[2]) < within;
    };
    auto [low, high] = boardBounds(*asset, r1);
    CHECK(near(low, {20.0, -10.0, 1.6}));
    CHECK(near(high, {30.0, 10.0, 6.6}));
    std::tie(low, high) = boardBounds(*asset, r2);
    CHECK(near(low, {41.0, -8.0, 4.6}));
    CHECK(near(high, {51.0, 12.0, 9.6}));
    // Inches as millimetres; on the back, turned over about x, 0.05 mm below
    // the copper's outer face (-0.05), as in the STEP file.
    const json* r3 = nodeAt(document, {"PCB", "Components", "R3", "inch_box"});
    REQUIRE(r3 != nullptr);
    std::tie(low, high) = boardBounds(*asset, r3);
    CHECK(near(low, {50.0, -42.7, -6.45}));
    CHECK(near(high, {75.4, -30.0, -0.1}));
    // Twice as large (its round side within the error of its circle), and
    // meshed twice as finely so as to stay within the error.
    const json* r4 = nodeAt(document, {"PCB", "Components", "R4", "cylinder"});
    REQUIRE(r4 != nullptr);
    std::tie(low, high) = boardBounds(*asset, r4);
    CHECK(near(low, {26.0, -34.0, 1.6}, options.maxError));
    CHECK(near(high, {34.0, -26.0, 11.6}, options.maxError));
    const MeshCheck cylinder = meshOf(*asset, *r4);
    CHECK(std::abs(cylinder.volume - std::numbers::pi * 4.0 * 5.0) <= options.maxError / 2.0 * 90.0);

    // The assembly's products beneath it, the blocks sharing a mesh, turned
    // with the footprint.
    const json* u1 = nodeAt(document, {"PCB", "Components", "U1", "assembly"});
    REQUIRE(u1 != nullptr);
    const json* block1 = nodeAt(document, {"PCB", "Components", "U1", "assembly", "block 1"});
    const json* block2 = nodeAt(document, {"PCB", "Components", "U1", "assembly", "block 2"});
    const json* lens = nodeAt(document, {"PCB", "Components", "U1", "assembly", "lens"});
    REQUIRE(block1 != nullptr);
    REQUIRE(block2 != nullptr);
    REQUIRE(lens != nullptr);
    CHECK_EQ((*block1)["mesh"], (*block2)["mesh"]);
    // Block 1 is 2 × 3 × 1 mm at (10, 0, 0) in the assembly; the footprint
    // turns it a quarter turn about z at (10, -30).
    std::tie(low, high) = boardBounds(*asset, block1);
    CHECK(near(low, {7.0, -20.0, 1.6}));
    CHECK(near(high, {10.0, -18.0, 2.6}));

    // Materials from the file's colours: the blocks blue with a red top, the
    // lens clear; the boxes, unstyled, grey.
    const json* blue = materialNamed(document, "#1A33CC");
    const json* redTop = materialNamed(document, "#FF0000");
    const json* clear = materialNamed(document, "#E6E6E6 (60% transparent)");
    const json* grey = materialNamed(document, "unstyled");
    REQUIRE(blue != nullptr);
    REQUIRE(redTop != nullptr);
    REQUIRE(clear != nullptr);
    REQUIRE(grey != nullptr);
    CHECK(std::abs((*blue)["pbrMetallicRoughness"]["baseColorFactor"][2].get<double>() - qicad::detail::srgbToLinear(0.8)) < 1e-9);
    CHECK(std::abs((*clear)["pbrMetallicRoughness"]["baseColorFactor"][3].get<double>() - 0.4) < 1e-9);
    CHECK_EQ((*clear)["alphaMode"], "BLEND");
    CHECK(!blue->contains("alphaMode"));
    CHECK(std::abs((*grey)["pbrMetallicRoughness"]["baseColorFactor"][0].get<double>() - qicad::detail::srgbToLinear(0.5)) < 1e-9);
    const json& blockMesh = document["meshes"][(*block1)["mesh"].get<std::size_t>()];
    REQUIRE(blockMesh["primitives"].size() == std::size_t{2});
    std::size_t redTriangles = 0;
    for (const json& primitive : blockMesh["primitives"]) {
        if (&document["materials"][primitive["material"].get<std::size_t>()] == redTop) {
            redTriangles = document["accessors"][primitive["indices"].get<std::size_t>()]["count"].get<std::size_t>() / 3;
        }
    }
    CHECK_EQ(redTriangles, std::size_t{2});

    // Without components, no models.
    options.model.components = false;
    data = board.gltfData(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(data);
    const auto bare = readGlb(*data);
    REQUIRE(bare.has_value());
    CHECK(nodeAt(bare->document, {"PCB", "Components", "R1", "box"}) == nullptr);
    CHECK(materialNamed(bare->document, "unstyled") == nullptr);
}

namespace {

    /// The lowest and highest z of a node's mesh (in the model's frame).
    std::pair<double, double> heightsOf(const Asset& asset, const json& node) {
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const json& accessor = asset.document["accessors"][primitive["attributes"]["POSITION"].get<std::size_t>()];
        return {accessor["min"][2].get<double>(), accessor["max"][2].get<double>()};
    }

    /// Whether every side of a node's triangles is matched by one turning
    /// the other way: the mesh closed, its triangles facing one way.
    bool closedMesh(const Asset& asset, const json& node) {
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
        // Points by place, as the meshes repeat them for their normals.
        std::map<std::array<float, 3>, std::size_t> ids;
        const auto id = [&](std::uint32_t i) {
            return ids.try_emplace({positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]}, ids.size()).first->second;
        };
        std::map<std::pair<std::size_t, std::size_t>, int> sides;
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            const std::array<std::size_t, 3> c{id(indices[t]), id(indices[t + 1]), id(indices[t + 2])};
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t a = c[k];
                const std::size_t b = c[(k + 1) % 3];
                sides[{std::min(a, b), std::max(a, b)}] += a < b ? 1 : -1;
            }
        }
        return std::ranges::all_of(sides, [](const auto& side) { return side.second == 0; });
    }

    /// How far a node's mesh, seen from above, is from covering as much as it
    /// does seen from below, against all its triangles cover: as a closed mesh
    /// does (zero but for rounding), whose faces each cover their region once.
    /// Unlike closedMesh(), this sees triangles that overlap in a face.
    double unevenCover(const Asset& asset, const json& node) {
        const json& primitive = asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
        double covered = 0.0;
        double sizes = 0.0;
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            const auto at = [&](std::size_t k, std::size_t axis) { return static_cast<double>(positions[3 * indices[t + k] + axis]); };
            const double twice = (at(1, 0) - at(0, 0)) * (at(2, 1) - at(0, 1)) - (at(1, 1) - at(0, 1)) * (at(2, 0) - at(0, 0));
            covered += twice;
            sizes += std::abs(twice);
        }
        return sizes > 0.0 ? std::abs(covered) / sizes : 0.0;
    }

}  // namespace

TEST_CASE("board gltf: each flat face of the board's meshes covers its region once") {
    // Tests/Data/Step/stackedVias.kicad_pcb, whose front mask's underside
    // came out with triangles overlapping (corners a rounding error from
    // level with others).
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "stackedVias.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment;
    const std::size_t fallbacks = qicad::detail::triangulationFallbacks();
    auto data = board->gltfData(environment, nullptr, gltfOptions());
    REQUIRE_OK(data);
    // Its front mask has holes touching at a corner, which the sweep takes.
    CHECK_EQ(qicad::detail::triangulationFallbacks(), fallbacks);
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* pcb = nodeAt(asset->document, {"PCB"});
    REQUIRE(pcb != nullptr);
    std::size_t meshes = 0;
    std::string uneven;
    std::vector<const json*> pending{pcb};
    while (!pending.empty()) {
        const json& node = *pending.back();
        pending.pop_back();
        for (const auto& child : node.value("children", json::array())) {
            pending.push_back(&asset->document["nodes"][child.get<std::size_t>()]);
        }
        if (node.contains("mesh")) {
            ++meshes;
            if (unevenCover(*asset, node) > 1e-6) {
                uneven += " " + node.value("name", std::string("?"));
            }
        }
    }
    CHECK(meshes > 10);
    if (!uneven.empty()) {
        test::fail(__FILE__, __LINE__, "meshes covering more from one side than the other:" + uneven);
    }
}

TEST_CASE("board gltf: solder paste melted onto its pads and up the terminations standing on them") {
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "solder.kicad_pcb");
    REQUIRE_OK(board);
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.01;
    // The paste printed as the layer has it, for volumes known from its
    // openings' areas; the default stencil.
    qicad::Environment environment = stepModelEnvironment();
    environment.stylesheet.edit().materials.pasteMargin = 0.0;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(environment, nullptr, options, &warnings);
    REQUIRE_OK(data);
    // Paste that would bridge two nets, paste on no metal, and paste a pin
    // stands in: each left as printed, and told of.
    std::vector<std::string> told;
    for (const auto& warning : warnings) {
        if (!warning.problem.ends_with("has no 3D model")) {
            told.push_back(warning.message());
        }
    }
    std::ranges::sort(told);
    REQUIRE(told.size() == std::size_t{3});
    CHECK_EQ(told[0], std::string("J1: the solder on pad 1 is left as printed: a pin stands in its hole"));
    CHECK_EQ(told[1], std::string("U1: solder paste joins the metal of pad 1 and pad 2: melted, it would bridge A and B; it is left as printed"));
    CHECK_EQ(told[2], std::string("solder paste lies on no exposed metal, so is left as printed"));
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;

    // The copper's faces are 1.545 and -0.035 high; the pads 0.005 thicker
    // than the rest of it, the finish 0.005 on them; the terminations (0.4 ×
    // 0.8 × 0.2) 0.05 off the copper.
    const double paste = 0.12 * 0.51;
    const double front = 1.545 + 0.005 + 0.005;
    const double back = -0.035 - 0.005 - 0.005;
    for (const std::string reference : {"R1", "R2"}) {
        for (const std::string pin : {"Pin 1", "Pin 2"}) {
            const json* solder = nodeAt(document, {"PCB", "Components", reference, "Paste", pin});
            REQUIRE(solder != nullptr);
            // All of the paste's metal: the film beneath the termination and
            // the fillet round it, closed.
            const MeshCheck mesh = meshOf(*asset, *solder);
            CHECK(std::abs(mesh.volume - 0.8 * 0.9 * paste) < 2e-5);
            CHECK(closedMesh(*asset, *solder));
            // Up the termination nearly to its top, on the back as on the
            // front (the fillets sit, each pulled onto its pad).
            const auto [low, high] = heightsOf(*asset, *solder);
            if (reference == "R1") {
                CHECK(std::abs(low - front) < 1e-5);
                CHECK(high > front + 0.15);
                CHECK(high < 1.545 + 0.25 + 1e-5);
            } else {
                CHECK(std::abs(high - back) < 1e-5);
                CHECK(low < back - 0.15);
                CHECK(low > -0.035 - 0.25 - 1e-5);
            }
        }
    }

    // A lone round pad: its spherical cap, as gravity hardly changes it.
    const json* dome = nodeAt(document, {"PCB", "Components", "TP1", "Paste", "Pin 1"});
    REQUIRE(dome != nullptr);
    const double volume = std::numbers::pi * 0.25 * paste;
    CHECK(std::abs(meshOf(*asset, *dome).volume - volume) < 2e-5);
    CHECK(closedMesh(*asset, *dome));
    const double cap = qicad::detail::reflow::capHeight(0.5, volume);
    CHECK(std::abs(heightsOf(*asset, *dome).second - front - cap) < 0.005);

    // Window-paned paste melts into one deposit on its pad.
    const json* paned = nodeAt(document, {"PCB", "Components", "Q1", "Paste", "Pin 1"});
    REQUIRE(paned != nullptr);
    CHECK(std::abs(meshOf(*asset, *paned).volume - 4.0 * 0.64 * paste) < 5e-5);
    CHECK(closedMesh(*asset, *paned));

    // What is left as printed is the paste's prism, as thick as the stencil.
    const json* printed = nodeAt(document, {"PCB", "Components", "J1", "Paste", "Pin 1"});
    REQUIRE(printed != nullptr);
    const auto [bottom, top] = heightsOf(*asset, *printed);
    CHECK(std::abs(bottom - front) < 1e-5);
    CHECK(std::abs(top - bottom - 0.12) < 1e-5);

    // Half as much metal in the paste, half as much solder.
    qicad::Environment leaner = environment;
    leaner.stylesheet.edit().materials.reflow.metalFraction = 0.255;
    data = board->gltfData(leaner, nullptr, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* lean = nodeAt(asset->document, {"PCB", "Components", "R1", "Paste", "Pin 1"});
    REQUIRE(lean != nullptr);
    CHECK(std::abs(meshOf(*asset, *lean).volume - 0.8 * 0.9 * paste / 2.0) < 2e-5);

    // Unmelted, all of it as printed, and nothing to tell but the
    // footprints naming no model; printed past the openings by a
    // stylesheet's margin.
    options.meltSolder = false;
    warnings.clear();
    qicad::Environment overprinting = stepModelEnvironment();
    overprinting.stylesheet.edit().materials.pasteMargin = 0.07;
    data = board->gltfData(overprinting, nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(std::ranges::all_of(warnings, [](const auto& w) { return w.problem.ends_with("has no 3D model"); }));
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* prism = nodeAt(asset->document, {"PCB", "Components", "R1", "Paste", "Pin 1"});
    REQUIRE(prism != nullptr);
    // Printed 0.07 past its 0.8 by 0.9 opening, its corners rounded, as
    // thick as the 0.12 stencil: to within the corners' arcs' division into
    // chords.
    const double overprinted = (0.8 + 0.14) * (0.9 + 0.14) - (4.0 - std::numbers::pi) * 0.07 * 0.07;
    CHECK(std::abs(meshOf(*asset, *prism).volume - overprinted * 0.12) < 0.12 * 2.0 * std::numbers::pi * 0.07 * options.maxError);

    // The solder's tolerance must be positive.
    options.meltSolder = true;
    options.solderMaxError = 0.0;
    CHECK(!board->gltfData(stepModelEnvironment(), nullptr, options).has_value());
}

TEST_CASE("solder reflow: a through-hole fillet's volume is a quarter circle's spandrel swept round the pin") {
    using qicad::detail::reflow::filletVolume;
    constexpr double pi = std::numbers::pi;
    // Round a round pin of radius r in a ring w wide: Pappus's theorem with
    // the spandrel's area and centroid worked out afresh.
    const double r = 0.3;
    const double w = 0.55;
    const double area = w * w - pi * w * w / 4.0;
    const double square = w * w * w / 2.0;  // the square's moment about the pin's side
    const double quarter = pi * w * w / 4.0 * (w - 4.0 * w / (3.0 * pi));
    const double centroid = (square - quarter) / area;
    const double expected = 2.0 * pi * (r + centroid) * area;
    CHECK(std::abs(filletVolume(pi * ((r + w) * (r + w) - r * r), 2.0 * pi * (r + w), 2.0 * pi * r) - expected) < 1e-12);
    // With no pin, the ring is the pad's radius wide, swept round its middle.
    CHECK(std::abs(filletVolume(pi * w * w, 2.0 * pi * w, 0.0) - 2.0 * pi * centroid * area) < 1e-12);
    CHECK_EQ(filletVolume(0.0, 1.0, 1.0), 0.0);
}

TEST_CASE("board gltf: through-hole solder fills each barrel and climbs the pin poking through") {
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "throughHole.kicad_pcb");
    REQUIRE_OK(board);
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.002;
    options.model.solderThroughHole = true;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    // The pin that stops inside its hole is told of; the rest melt.
    std::vector<std::string> told;
    for (const auto& warning : warnings) {
        if (!warning.problem.ends_with("has no 3D model")) {
            told.push_back(warning.message());
        }
    }
    REQUIRE(told.size() == std::size_t{1});
    CHECK_EQ(told[0], std::string("J4: the solder on pad 1 is left as printed: its pin ends inside its hole"));
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;
    const auto pointsOf = [&](const json& node) {
        const json& primitive = document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(*asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        std::vector<qicad::Vector3d> out;
        for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
            out.emplace_back(positions[i], positions[i + 1], positions[i + 2]);
        }
        return out;
    };
    using qicad::detail::reflow::filletVolume;
    constexpr double pi = std::numbers::pi;
    // The solder stands on the finish on the pads (copper 1.545 and -0.035
    // high, the pads 0.005 thicker, the finish 0.005), and fills the barrel
    // between the two.  Volumes are to 1%, the circles being divided to
    // within the tolerances (TestSolderReflow.cpp checks them exactly).
    const double front = 1.545 + 0.005 + 0.005;
    const double back = -0.035 - 0.005 - 0.005;
    const double depth = front - back;

    // Round pins 0.6 across in holes 1 across, through round pads 1.7 across
    // from the front: the barrel's gap round the pin and a fillet on the back.
    const double roundFillet = filletVolume(pi * (0.85 * 0.85 - 0.3 * 0.3), 2.0 * pi * 0.85, 2.0 * pi * 0.3);
    const double roundBarrel = pi * (0.5 * 0.5 - 0.3 * 0.3) * depth;
    // J6's the same pin, its footprint marked surface-mount.
    for (const auto& [reference, pin, x] : {std::tuple{"J1", "Pin 1", 3.73}, std::tuple{"J1", "Pin 2", 6.27}, std::tuple{"J6", "Pin 1", 18.0}}) {
        const json* solder = nodeAt(document, {"PCB", "Components", reference, "Solder", pin});
        REQUIRE(solder != nullptr);
        // Closed: the solver's bottom once came out with a sliver turned
        // the wrong way where three points of the pad's edge lay on a line.
        CHECK(closedMesh(*asset, *solder));
        CHECK(std::abs(meshOf(*asset, *solder).volume - (roundFillet + roundBarrel)) < 0.01);
        const auto [low, high] = heightsOf(*asset, *solder);
        CHECK(std::abs(high - front) < 1e-4);
        // Down the pin, though no further than the ring is wide.
        CHECK(low < back - 0.2);
        CHECK(low > back - 0.55);
        // Its lowest points on the pin; and it meets the pad at its edge.
        const qicad::Point2d axis(x, reference == std::string("J6") ? -13.0 : -5.0);
        double lowest = 0.0;
        double reach = 0.0;
        for (const qicad::Vector3d& p : pointsOf(*solder)) {
            const double from = (qicad::Point2d(p.x(), p.y()) - axis).magnitude();
            if (p.z() < low + 1e-5) {
                lowest = from;
            }
            if (std::abs(p.z() - back) < 1e-5) {
                reach = std::max(reach, from);
            }
        }
        CHECK(std::abs(lowest - 0.3) < 0.005);
        CHECK(std::abs(reach - 0.85) < 0.005);
    }

    // Square pins 0.64 across from the back, through a square pad and an
    // oval one: the fillets on the front.
    const double squareFillet = filletVolume(1.7 * 1.7 - 0.64 * 0.64, 4.0 * 1.7, 4.0 * 0.64);
    const double squareBarrel = (pi * 0.25 - 0.64 * 0.64) * depth;
    for (const std::string pin : {"Pin 1", "Pin 2"}) {
        const json* solder = nodeAt(document, {"PCB", "Components", "J2", "Solder", pin});
        REQUIRE(solder != nullptr);
        CHECK(closedMesh(*asset, *solder));
        const auto [low, high] = heightsOf(*asset, *solder);
        CHECK(std::abs(low - back) < 1e-4);
        CHECK(high > front + 0.2);
        CHECK(high < front + 0.6);
        if (pin == "Pin 1") {
            CHECK(std::abs(meshOf(*asset, *solder).volume - (squareFillet + squareBarrel)) < 0.01);
        }
    }

    // No pin: the barrel filled, and the rest a dome over the pad, near
    // enough a spherical cap.
    const json* empty = nodeAt(document, {"PCB", "Components", "J3", "Solder", "Pin 1"});
    REQUIRE(empty != nullptr);
    CHECK(closedMesh(*asset, *empty));
    const double dome = filletVolume(pi * 0.85 * 0.85, 2.0 * pi * 0.85, 0.0);
    CHECK(std::abs(meshOf(*asset, *empty).volume - (dome + pi * 0.25 * depth)) < 0.01);
    const auto [domeLow, domeHigh] = heightsOf(*asset, *empty);
    CHECK(std::abs(domeHigh - front) < 1e-4);
    CHECK(std::abs(back - domeLow - qicad::detail::reflow::capHeight(0.85, dome)) < 0.005);

    // Left as printed: the washer, as thick as the stencil, on the pad's ring.
    const json* washer = nodeAt(document, {"PCB", "Components", "J4", "Solder", "Pin 1"});
    REQUIRE(washer != nullptr);
    const auto [washerLow, washerHigh] = heightsOf(*asset, *washer);
    CHECK(std::abs(washerHigh - back) < 1e-5);
    CHECK(std::abs(washerHigh - washerLow - 0.12) < 1e-5);
    const double ring = pi * (0.85 * 0.85 - 0.525 * 0.525);
    CHECK(std::abs(meshOf(*asset, *washer).volume - ring * 0.12) < 0.002);

    // Paste printed on the far side adds its solder to the joint, and goes:
    // printed as the paste layer has it, the pad round the hole.
    const json* pasted = nodeAt(document, {"PCB", "Components", "J5", "Solder", "Pin 1"});
    REQUIRE(pasted != nullptr);
    CHECK(closedMesh(*asset, *pasted));
    const double printedRing = pi * (0.85 * 0.85 - 0.525 * 0.525);
    CHECK(std::abs(meshOf(*asset, *pasted).volume - (roundFillet + roundBarrel + printedRing * 0.12 * 0.51)) < 0.01);
    const json* paste = nodeAt(document, {"PCB", "Components", "J5", "Paste", "Pin 1"});
    CHECK((paste == nullptr || !paste->contains("mesh")));

    // A surface-mount footprint's plated hole sharing a surface-mount pad's
    // number (a thermal via) gets none, nor does a mounting hole's pad.
    CHECK(nodeAt(document, {"PCB", "Components", "U1", "Solder"}) == nullptr);
    CHECK(nodeAt(document, {"PCB", "Components", "J6", "Solder", "Pin 2"}) == nullptr);
    CHECK(nodeAt(document, {"PCB", "Components", "H1", "Solder"}) == nullptr);

    // Unmelted, each through-hole pad's washer, and nothing told.
    options.meltSolder = false;
    warnings.clear();
    data = board->gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(std::ranges::all_of(warnings, [](const auto& w) { return w.problem.ends_with("has no 3D model"); }));
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* printed = nodeAt(asset->document, {"PCB", "Components", "J1", "Solder", "Pin 1"});
    REQUIRE(printed != nullptr);
    CHECK(std::abs(meshOf(*asset, *printed).volume - ring * 0.12) < 0.002);

    // Without the option, no through-hole solder, and the far side's paste
    // on J5 is left as printed with its pin in its hole, as before.
    options.meltSolder = true;
    options.model.solderThroughHole = false;
    warnings.clear();
    data = board->gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    told.clear();
    for (const auto& warning : warnings) {
        if (!warning.problem.ends_with("has no 3D model")) {
            told.push_back(warning.message());
        }
    }
    REQUIRE(told.size() == std::size_t{1});
    CHECK_EQ(told[0], std::string("J5: the solder on pad 1 is left as printed: a pin stands in its hole"));
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    for (const std::string reference : {"J1", "J2", "J3", "J4", "J5", "J6"}) {
        CHECK(nodeAt(asset->document, {"PCB", "Components", reference, "Solder"}) == nullptr);
    }
}

TEST_CASE("model materials: guessed from the library's colours") {
    using qicad::detail::estimatedMaterial;
    const auto rgb = [](int red, int green, int blue) { return qicad::detail::step::Rgb{red / 255.0, green / 255.0, blue / 255.0}; };
    // Tinned leads, as the library's files write the colour.
    auto material = estimatedMaterial(qicad::detail::step::Rgb{0.824000000954, 0.819999992847, 0.78100001812}, 0.0);
    CHECK_EQ(material.name, "tin");
    CHECK_EQ(material.metallic, 1.0);
    material = estimatedMaterial(rgb(219, 188, 126), 0.0);
    CHECK_EQ(material.name, "gold");
    CHECK_EQ(material.metallic, 1.0);
    CHECK(material.roughness < 0.5);
    CHECK_EQ(estimatedMaterial(rgb(179, 69, 21), 0.0).name, "copper");
    CHECK_EQ(estimatedMaterial(rgb(109, 109, 109), 0.0).name, "steel");
    // The library's colours keep their own colour.
    CHECK(!estimatedMaterial(rgb(109, 109, 109), 0.0).colour);
    // A maker's model's sheet-steel shell, as its file writes the colour,
    // and its gold contacts: each shown in its metal's own colour.
    material = estimatedMaterial(qicad::detail::step::Rgb{0.7921568627450980005, 0.8196078431372548767, 0.9333333333333333481}, 0.0);
    CHECK_EQ(material.name, "steel");
    REQUIRE(material.colour.has_value());
    CHECK(material.colour->red == material.colour->green && material.colour->green == material.colour->blue);
    material = estimatedMaterial(qicad::detail::step::Rgb{1.0, 0.8117647058823529438, 0.5019607843137254832}, 0.0);
    CHECK_EQ(material.name, "gold");
    REQUIRE(material.colour.has_value());
    CHECK(std::abs(material.colour->red - 219.0 / 255.0) < 1e-12);
    // A maker's module's pads, in both shades its file writes them, and its
    // castellations' plating: gold.
    for (const auto& [red, green, blue] : {std::tuple{212, 176, 56}, std::tuple{211, 175, 56}, std::tuple{165, 132, 0}}) {
        material = estimatedMaterial(rgb(red, green, blue), 0.0);
        CHECK_EQ(material.name, "gold");
        CHECK(material.colour.has_value());
    }
    material = estimatedMaterial(rgb(38, 37, 37), 0.0);
    CHECK_EQ(material.name, "epoxy");
    CHECK_EQ(material.metallic, 0.0);
    // Moulded bodies, and other plastic, rough and stippled; metals with a
    // subtle grain; clear plastic smooth.
    CHECK_EQ(material.roughness, 0.75);
    REQUIRE(material.surface.has_value());
    CHECK_EQ(material.surface->featureSize, 0.025);
    CHECK_EQ(material.surface->bumpHeight, 0.0005);
    CHECK_EQ(estimatedMaterial(rgb(255, 0, 0), 0.0).roughness, 0.7);
    CHECK(estimatedMaterial(rgb(255, 0, 0), 0.0).surface == material.surface);
    CHECK(estimatedMaterial(rgb(210, 209, 199), 0.0).surface.has_value());
    CHECK(estimatedMaterial(rgb(210, 209, 199), 0.0).surface->bumpHeight < material.surface->bumpHeight);
    CHECK(!estimatedMaterial(rgb(230, 230, 230), 0.6).surface.has_value());
    CHECK_EQ(estimatedMaterial(rgb(97, 69, 55), 0.0).name, "ceramic");
    // Within 2/255 a channel, and no further.
    for (const int step : {-2, 2}) {
        CHECK_EQ(estimatedMaterial(rgb(210 + step, 209, 199), 0.0).name, "tin");
        CHECK_EQ(estimatedMaterial(rgb(210, 209 + step, 199), 0.0).name, "tin");
        CHECK_EQ(estimatedMaterial(rgb(210, 209, 199 + step), 0.0).name, "tin");
    }
    CHECK_EQ(estimatedMaterial(rgb(212, 211, 197), 0.0).name, "tin");
    // As a file gives it, to six places, a little over 2/255 away.
    CHECK_EQ(estimatedMaterial({0.831373, 0.827451, 0.772549}, 0.0).name, "tin");
    CHECK_EQ(estimatedMaterial(rgb(213, 209, 199), 0.0).name, "plastic");
    // Any other colour plastic, clear when light comes through, even in a
    // metal's colour.
    material = estimatedMaterial(rgb(255, 0, 0), 0.0);
    CHECK_EQ(material.name, "plastic");
    CHECK_EQ(material.metallic, 0.0);
    material = estimatedMaterial(rgb(210, 209, 199), 0.6);
    CHECK_EQ(material.name, "clear plastic");
    CHECK_EQ(material.metallic, 0.0);
}

TEST_CASE("model materials: greys up to a mid grey are moulding shown near black, but for two cans' greys") {
    using qicad::detail::estimatedMaterial;
    using Rgb = qicad::detail::step::Rgb;
    const auto rgb = [](int red, int green, int blue) { return Rgb{red / 255.0, green / 255.0, blue / 255.0}; };
    const auto nearBlack = [](const qicad::detail::EstimatedMaterial& material) {
        return material.colour && std::abs(material.colour->red - 38.0 / 255.0) < 1e-12 && std::abs(material.colour->green - 37.0 / 255.0) < 1e-12 &&
               std::abs(material.colour->blue - 37.0 / 255.0) < 1e-12;
    };
    // A maker's MOSFET drawn mid grey: moulding, shown in the library's near
    // black, as rough and stippled as the library's.
    auto material = estimatedMaterial(Rgb{0.43529412150383, 0.43529412150383, 0.43529412150383}, 0.0);
    CHECK_EQ(material.name, "epoxy");
    CHECK(nearBlack(material));
    CHECK(material.surface == estimatedMaterial(rgb(38, 37, 37), 0.0).surface);
    CHECK_EQ(material.roughness, estimatedMaterial(rgb(38, 37, 37), 0.0).roughness);
    // So every grey from the table's darkest moulding up to it, its
    // channels within 8 of each other: makers' QFNs, an inductor's ferrite,
    // a connector's blue-grey.
    for (const Rgb& grey : {rgb(21, 21, 21), rgb(31, 31, 31), rgb(64, 64, 64), rgb(64, 67, 72), rgb(111, 111, 111)}) {
        CHECK_EQ(estimatedMaterial(grey, 0.0).name, "epoxy");
        CHECK(nearBlack(estimatedMaterial(grey, 0.0)));
    }
    // Darker, lighter or more coloured, plastic; clear, clear plastic.
    CHECK_EQ(estimatedMaterial(rgb(20, 20, 20), 0.0).name, "plastic");
    CHECK_EQ(estimatedMaterial(rgb(112, 112, 112), 0.0).name, "plastic");
    CHECK_EQ(estimatedMaterial(rgb(64, 64, 73), 0.0).name, "plastic");
    CHECK_EQ(estimatedMaterial(rgb(64, 64, 64), 0.5).name, "clear plastic");
    // The table's own greys in that range as they were: its steel cans, and
    // its mouldings in their own near black.
    CHECK_EQ(estimatedMaterial(rgb(109, 109, 109), 0.0).name, "steel");
    CHECK_EQ(estimatedMaterial(rgb(76, 76, 76), 0.0).name, "steel");
    CHECK_EQ(estimatedMaterial(rgb(21, 22, 24), 0.0).name, "epoxy");
    CHECK(!estimatedMaterial(rgb(21, 22, 24), 0.0).colour);
    // The library's TO cans' and round crystals' greys steel, in their own
    // colour, matched exactly: a step away is moulding.
    material = estimatedMaterial(Rgb{0.40000000596, 0.40000000596, 0.40000000596}, 0.0);
    CHECK_EQ(material.name, "steel");
    CHECK(!material.colour);
    CHECK_EQ(estimatedMaterial(Rgb{0.247058823705, 0.247058823705, 0.247058823705}, 0.0).name, "steel");
    CHECK_EQ(estimatedMaterial(rgb(103, 103, 103), 0.0).name, "epoxy");
    CHECK_EQ(estimatedMaterial(Rgb{0.2509803921568627416, 0.2509803921568627416, 0.2509803921568627416}, 0.0).name, "epoxy");
}

TEST_CASE("model materials: thin, folded bodies of a light colour no table knows are sheet metal") {
    using qicad::detail::BodyShape;
    using qicad::detail::sheetMetal;
    const auto rgb = [](int red, int green, int blue) { return qicad::detail::step::Rgb{red / 255.0, green / 255.0, blue / 255.0}; };
    const auto white = rgb(255, 255, 255);
    // A module's white shield: walls 0.2 mm thick, its box 2.3 mm deep at
    // the least.
    const BodyShape shield{1.0, 0.2, 2.3};
    CHECK(sheetMetal(white, 0.0, shield));
    // A light grey and a cream likewise: no channel under 170, and the
    // channels within 45 of each other.
    CHECK(sheetMetal(rgb(199, 199, 204), 0.0, shield));
    CHECK(sheetMetal(rgb(228, 227, 207), 0.0, shield));
    CHECK(sheetMetal(rgb(170, 170, 215), 0.0, shield));
    // Darker, more coloured, letting light through, or a colour the table
    // knows (nickel): not.
    CHECK(!sheetMetal(rgb(169, 169, 169), 0.0, shield));
    CHECK(!sheetMetal(rgb(170, 170, 216), 0.0, shield));
    CHECK(!sheetMetal(rgb(255, 239, 35), 0.0, shield));
    CHECK(!sheetMetal(white, 0.5, shield));
    CHECK(!sheetMetal(rgb(204, 204, 204), 0.0, shield));
    // Walls 0.4 mm thick at most: a moulding's are thicker.
    CHECK(sheetMetal(white, 0.0, {1.0, 0.4, 2.3}));
    CHECK(!sheetMetal(white, 0.0, {1.0, 0.41, 2.3}));
    CHECK(!sheetMetal(white, 0.0, {1.0, 0.0, 2.3}));
    // At least 90% of it the colour.
    CHECK(sheetMetal(white, 0.0, {0.9, 0.2, 2.3}));
    CHECK(!sheetMetal(white, 0.0, {0.89, 0.2, 2.3}));
    // Folded, its box 3.15 walls deep each way: a flat plate's thickness
    // says nothing of what it is, and a small solid cube is three walls deep.
    CHECK(sheetMetal(white, 0.0, {1.0, 0.2, 0.64}));
    CHECK(!sheetMetal(white, 0.0, {1.0, 0.2, 0.62}));
    CHECK(!sheetMetal(white, 0.0, {1.0, 1.0 / 3.0, 1.0}));
    // Metallic, a little rough, grained as the metals are, in the model's
    // own colour.
    const auto material = qicad::detail::sheetMetalMaterial();
    CHECK_EQ(material.name, "sheet metal");
    CHECK_EQ(material.metallic, 1.0);
    CHECK_EQ(material.roughness, 0.35);
    CHECK(!material.colour);
    CHECK(material.surface == qicad::detail::estimatedMaterial(rgb(210, 209, 199), 0.0).surface);
}

TEST_CASE("board gltf: footprints' models' materials estimated from their colours") {
    // The assembly with its blue blocks in the library's tin.
    std::ifstream in(stepModels / "assembly.step", std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    std::string step = text.str();
    const std::string blue = "COLOUR_RGB('',0.1,0.2,0.8)";
    REQUIRE(step.find(blue) != std::string::npos);
    step.replace(step.find(blue), blue.size(), "COLOUR_RGB('',0.824,0.82,0.781)");
    const std::filesystem::path tinned = std::filesystem::temp_directory_path() / "qicad_gltf_tinned_assembly.step";
    {
        std::ofstream out(tinned, std::ios::binary);
        out << step;
    }
    // And in a maker's grey-blue for steel.
    step = text.str();
    step.replace(step.find(blue), blue.size(), "COLOUR_RGB('',0.7921568627450980005,0.8196078431372548767,0.9333333333333333481)");
    const std::filesystem::path steeled = std::filesystem::temp_directory_path() / "qicad_gltf_steeled_assembly.step";
    {
        std::ofstream out(steeled, std::ios::binary);
        out << step;
    }
    const auto board = stepModelBoard(stepModelFootprint("R1", "20 10", "(attr smd) (model \"${FIXTURES}/box.step\")") +
                                      stepModelFootprint("U1", "10 30", std::format("(attr smd) (model \"{}\")", tinned.generic_string())) +
                                      stepModelFootprint("U2", "30 30", std::format("(attr smd) (model \"{}\")", steeled.generic_string())));
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.01;
    options.estimateMaterials = true;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());

    // Metallic tin, named for it and the colour; the red top and clear lens
    // plastic; the unstyled box as it was.
    const json* tin = materialNamed(asset->document, "tin (#D2D1C7)");
    const json* red = materialNamed(asset->document, "plastic (#FF0000)");
    const json* lens = materialNamed(asset->document, "clear plastic (#E6E6E6 (60% transparent))");
    const json* grey = materialNamed(asset->document, "unstyled");
    REQUIRE(tin != nullptr);
    REQUIRE(red != nullptr);
    REQUIRE(lens != nullptr);
    REQUIRE(grey != nullptr);
    CHECK_EQ((*tin)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 1.0);
    // Its roughness, 0.3, in its grain's image.
    CHECK_EQ((*tin)["pbrMetallicRoughness"]["roughnessFactor"].get<double>(), 1.0);
    CHECK((*tin)["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));
    CHECK(std::abs((*tin)["pbrMetallicRoughness"]["baseColorFactor"][0].get<double>() - qicad::detail::srgbToLinear(0.824)) < 1e-9);
    CHECK_EQ((*red)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 0.0);
    // Opaque plastic stippled, its roughness and bumps in images; clear
    // plastic and an unstyled face smooth.
    CHECK((*red)["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));
    CHECK(red->contains("normalTexture"));
    CHECK(!(*lens)["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));
    CHECK(!lens->contains("normalTexture"));
    CHECK(!grey->contains("normalTexture"));
    CHECK_EQ((*lens)["alphaMode"], "BLEND");
    CHECK((*lens)["pbrMetallicRoughness"]["roughnessFactor"].get<double>() < 0.5);
    CHECK_EQ((*grey)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 0.0);
    CHECK_EQ((*grey)["pbrMetallicRoughness"]["roughnessFactor"].get<double>(), 0.5);
    // The maker's grey-blue steel, named for the file's colour, shown a
    // neutral grey.
    const json* steel = materialNamed(asset->document, "steel (#CAD1EE)");
    REQUIRE(steel != nullptr);
    CHECK_EQ((*steel)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 1.0);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::abs((*steel)["pbrMetallicRoughness"]["baseColorFactor"][c].get<double>() - qicad::detail::srgbToLinear(210.0 / 255.0)) < 1e-9);
    }

    // Unasked, the colour alone.
    options.estimateMaterials = false;
    data = board.gltfData(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    CHECK(materialNamed(asset->document, "tin (#D2D1C7)") == nullptr);
    const json* plain = materialNamed(asset->document, "#D2D1C7");
    REQUIRE(plain != nullptr);
    CHECK_EQ((*plain)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 0.0);
    CHECK(!plain->contains("normalTexture"));
    const json* tinted = materialNamed(asset->document, "#CAD1EE");
    REQUIRE(tinted != nullptr);
    CHECK(std::abs((*tinted)["pbrMetallicRoughness"]["baseColorFactor"][2].get<double>() - qicad::detail::srgbToLinear(238.0 / 255.0)) < 1e-9);
    std::filesystem::remove(tinned);
    std::filesystem::remove(steeled);
}

namespace {

    /// The region inside the polygon through `points`, anticlockwise.
    qicad::geo::BRep2d polygon(const std::vector<qicad::Point2d>& points) {
        qicad::geo::BRep2d::Loop loop;
        for (std::size_t i = 0; i < points.size(); ++i) {
            loop.edges.emplace_back(qicad::geo::Line2d{points[i], points[(i + 1) % points.size()]});
        }
        return qicad::geo::BRep2d{{loop}};
    }

    /// The names of the materials of the meshes at and beneath `node`.
    std::set<std::string> materialsBeneath(const json& document, const json& node) {
        std::set<std::string> out;
        if (node.contains("mesh")) {
            for (const json& primitive : document["meshes"][node["mesh"].get<std::size_t>()]["primitives"]) {
                out.insert(document["materials"][primitive["material"].get<std::size_t>()]["name"].get<std::string>());
            }
        }
        for (const json& child : node.value("children", json::array())) {
            out.merge(materialsBeneath(document, document["nodes"][child.get<std::size_t>()]));
        }
        return out;
    }

}  // namespace

TEST_CASE("board gltf: a model's thin folded bodies of a light colour no table knows are sheet metal, all its faces of the colour, and wettable") {
    namespace step = qicad::detail::step;
    const auto part = [](const std::string& name, const qicad::geo::BRep2d& region, double bottom, double top, const step::Rgb& colour) {
        step::Part out;
        out.name = name;
        out.solids = {step::Prism{region, bottom, top}};
        out.appearance.colour = colour;
        return out;
    };
    const auto box = [](double x0, double y0, double x1, double y1) { return polygon({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}); };
    // Three walls `wall` thick round 3 by 2, open to +y, centred on (0, `y`).
    const auto fence = [](double wall, double y) {
        return polygon({{-1.5, y - 1.0},
                        {1.5, y - 1.0},
                        {1.5, y + 1.0},
                        {1.5 - wall, y + 1.0},
                        {1.5 - wall, y - 1.0 + wall},
                        {-1.5 + wall, y - 1.0 + wall},
                        {-1.5 + wall, y + 1.0},
                        {-1.5, y + 1.0}});
    };
    const auto rgb = [](int red, int green, int blue) { return step::Rgb{red / 255.0, green / 255.0, blue / 255.0}; };
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "qicad_gltf_sheet_metal";
    std::filesystem::create_directories(scratch);
    const auto write = [&](const std::string& name, const std::vector<step::Part>& parts) {
        step::Model model;
        model.parts = parts;
        std::ofstream(scratch / name, std::ios::binary) << step::write(model);
        return (scratch / name).generic_string();
    };
    // A shield standing on the pad, its walls 0.2 mm thick, in white, and a
    // solid lid beside it in the same white; a housing's walls 0.6 mm thick
    // in cream; a flat label 0.2 mm thick in light grey; and a tinned lead
    // away from the pad, so the file has a metal colour.  The same with the
    // shield in a dark blue; and a solid block in the shield's white.
    const auto others = std::vector<step::Part>{part("lid", box(-6.0, -1.0, -5.0, 0.0), 0.0, 1.0, rgb(255, 255, 255)),
                                                part("housing", fence(0.6, 5.0), 0.0, 1.0, rgb(228, 227, 207)),
                                                part("label", box(-1.5, 8.0, 1.5, 10.0), 0.0, 0.2, rgb(220, 220, 220)),
                                                part("lead", box(4.0, -0.25, 4.5, 0.25), 0.0, 0.5, rgb(210, 209, 199))};
    std::vector<step::Part> parts = others;
    parts.push_back(part("shield", fence(0.2, 0.0), 0.0, 1.0, rgb(255, 255, 255)));
    const std::string shielded = write("shielded.step", parts);
    parts.back().appearance.colour = rgb(48, 48, 128);
    const std::string dull = write("dull.step", parts);
    const std::string block = write("block.step", {part("block", box(0.0, 0.0, 2.0, 2.0), 0.0, 2.0, rgb(255, 255, 255))});
    const auto footprint = [](const std::string& reference, const std::string& at, const std::string& model) {
        return "  (footprint \"Test:Shielded\" (layer \"F.Cu\") (at " + at + ")\n    (property \"Reference\" \"" + reference +
               "\" (at 0 0) (layer \"F.Fab\"))\n    (attr smd)\n"
               "    (pad \"1\" smd rect (at 0 0) (size 4 3) (layers \"F.Cu\" \"F.Paste\" \"F.Mask\") (net \"A\"))\n    (model \"" +
               model + "\"))\n";
    };
    auto board = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (generator \"libqicad test\")\n"
        "  (general (thickness 1.6))\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (13 \"F.Paste\" user) (15 \"B.Paste\" user)\n"
        "    (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
        "  (setup (stackup (layer \"F.Mask\" (type \"Top Solder Mask\") (thickness 0.01))\n"
        "      (layer \"F.Cu\" (type \"copper\") (thickness 0.035)) (layer \"dielectric 1\" (type \"core\") (thickness 1.51))\n"
        "      (layer \"B.Cu\" (type \"copper\") (thickness 0.035)) (layer \"B.Mask\" (type \"Bottom Solder Mask\") (thickness 0.01))))\n"
        "  (net 0 \"\") (net 1 \"A\")\n"
        "  (gr_rect (start 0 0) (end 60 40) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n" +
        footprint("U1", "15 15", shielded) + footprint("U2", "15 30", dull) +
        "  (footprint \"Test:Block\" (layer \"F.Cu\") (at 45 20)\n    (property \"Reference\" \"U3\" (at 0 0) (layer \"F.Fab\"))\n"
        "    (attr smd)\n    (model \"" +
        block + "\")))\n");
    REQUIRE_OK(board);
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.01;
    options.estimateMaterials = true;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(stepModelEnvironment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;

    // The shield sheet metal, metallic and grained in its own white, and
    // with it the lid of its colour; the housing, the label and the block
    // elsewhere plastic.
    const json* sheet = materialNamed(document, "sheet metal (#FFFFFF)");
    REQUIRE(sheet != nullptr);
    CHECK_EQ((*sheet)["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 1.0);
    CHECK((*sheet)["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));
    CHECK_EQ((*sheet)["pbrMetallicRoughness"]["baseColorFactor"][0].get<double>(), 1.0);
    const json* shieldedNode = nodeAt(document, {"PCB", "Components", "U1", "shielded"});
    const json* dullNode = nodeAt(document, {"PCB", "Components", "U2", "dull"});
    const json* blockNode = nodeAt(document, {"PCB", "Components", "U3", "block"});
    REQUIRE(shieldedNode != nullptr);
    REQUIRE(dullNode != nullptr);
    REQUIRE(blockNode != nullptr);
    const std::set<std::string> shieldedLooks{"sheet metal (#FFFFFF)", "plastic (#E4E3CF)", "plastic (#DCDCDC)", "tin (#D2D1C7)"};
    const std::set<std::string> dullLooks{"plastic (#FFFFFF)", "plastic (#303080)", "plastic (#E4E3CF)", "plastic (#DCDCDC)", "tin (#D2D1C7)"};
    const std::set<std::string> blockLooks{"plastic (#FFFFFF)"};
    CHECK(materialsBeneath(document, *shieldedNode) == shieldedLooks);
    CHECK(materialsBeneath(document, *dullNode) == dullLooks);
    CHECK(materialsBeneath(document, *blockNode) == blockLooks);

    // The solder climbs the shield's walls standing in it, though the file
    // has a metal colour of its own; the dull shield it does not wet, and
    // lies flat round it.
    const double front = 1.545 + 0.005 + 0.005;
    const json* climbing = nodeAt(document, {"PCB", "Components", "U1", "Paste", "Pin 1"});
    const json* flat = nodeAt(document, {"PCB", "Components", "U2", "Paste", "Pin 1"});
    REQUIRE(climbing != nullptr);
    REQUIRE(flat != nullptr);
    const double climbed = heightsOf(*asset, *climbing).second - front;
    const double lying = heightsOf(*asset, *flat).second - front;
    CHECK(climbed > 0.5);
    CHECK(lying < 0.2);

    // Unasked, the colours alone.
    options.estimateMaterials = false;
    data = board->gltfData(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    std::size_t whites = 0;
    for (const json& material : asset->document["materials"]) {
        whites += material["name"] == "#FFFFFF" ? 1U : 0U;
        CHECK(!material["name"].get<std::string>().starts_with("sheet metal"));
    }
    CHECK_EQ(whites, std::size_t{1});
    std::filesystem::remove_all(scratch);
}

TEST_CASE("board gltf: what a model's file holds that cannot be meshed is left out, and listed once") {
    // The box with its top on a surface this library does not follow.
    const std::string text = fileText(stepModels / "box.step");
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "qicad_gltf_models";
    std::filesystem::create_directories(scratch);
    {
        // The second face's plane a surface of a kind no file has.
        std::string changed = text;
        std::size_t at = changed.find("PLANE('',");
        at = changed.find("PLANE('',", at + 1);
        REQUIRE(at != std::string::npos);
        changed.replace(at, 5, "OFFSET_SURFACE_UNKNOWN");
        std::ofstream(scratch / "odd.step", std::ios::binary) << changed;
    }
    const auto board = stepModelBoard(stepModelFootprint("R1", "20 10", "(attr smd) (model \"" + (scratch / "odd.step").generic_string() + "\")") +
                                      stepModelFootprint("R2", "40 10", "(attr smd) (model \"" + (scratch / "odd.step").generic_string() + "\")"));
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(stepModelEnvironment(), nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    REQUIRE(warnings.size() == std::size_t{1});
    CHECK_EQ(warnings[0].reference, "R1");
    CHECK_EQ(warnings[0].model, (scratch / "odd.step").generic_string());
    CHECK(std::abs(warnings[0].position.x() - 20.0) < 1e-9);
    CHECK(warnings[0].message().find("R1: the 3D model ") == 0);
    // The rest of the box is still there.
    const auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* r1 = nodeAt(asset->document, {"PCB", "Components", "R1", "odd"});
    REQUIRE(r1 != nullptr);
    CHECK(meshOf(*asset, *r1).triangles == 10);
    // Its file says it is closed; without that face it is not.
    const auto scene = board.scene3d(stepModelEnvironment(), nullptr, gltfOptions());
    REQUIRE_OK(scene);
    REQUIRE(scene->components.size() == std::size_t{2});
    REQUIRE(!scene->components[0].parts.empty());
    CHECK(!scene->meshes[scene->components[0].parts[0].mesh].closed);
    std::filesystem::remove_all(scratch);
}

TEST_CASE("board gltf: the finish covers vias whose lands overlap") {
    // No mask: all the copper is exposed.  Net A two vias whose lands overlap;
    // net B a via whose land overlaps a pad; net C a via on a track's end.
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n"
        "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
        "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
        "      (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n"
        "  (net 0 \"\") (net 1 \"A\") (net 2 \"B\") (net 3 \"C\")\n"
        "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
        "  (via (at 10 10) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
        "  (via (at 10.6 10) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
        "  (via (at 21 10) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"B\"))\n"
        "  (segment (start 25 10) (end 30 10) (width 0.3) (layer \"F.Cu\") (net \"C\"))\n"
        "  (via (at 30 10) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"C\"))\n"
        "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
        "    (property \"Reference\" \"U1\" (at 0 -3) (layer \"F.Fab\"))\n"
        "    (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"B\"))))\n");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    const double t = 0.01;
    environment.stylesheet.edit().materials.copperSurface.thickness = t;
    auto options = gltfOptions();
    const double pi = std::numbers::pi;
    const double land = pi * 0.16;
    // The finish opens to the drill less its plating, the drill being the
    // finished hole.
    const double radius = 0.2 + options.model.platingThickness;
    const double hole = pi * radius * radius;
    // Two circles of radius r, d apart, share a lens.  The holes, 0.6 apart,
    // do not meet.
    const auto lens = [](double r, double d) { return 2.0 * r * r * std::acos(d / (2.0 * r)) - d / 2.0 * std::sqrt(4.0 * r * r - d * d); };
    const double twoVias = 2.0 * land - lens(0.4, 0.6) - 2.0 * hole;
    // The track to the land's edge, its far end's half-disc, then the land.
    double track = 0.0;
    const int steps = 20000;
    for (int i = 0; i < steps; ++i) {
        const double y = -0.15 + 0.3 * (i + 0.5) / steps;
        track += (5.0 - std::sqrt(0.16 - y * y)) * 0.3 / steps;
    }
    track += pi * 0.0225 / 2.0;
    const std::vector<std::pair<std::vector<std::string>, double>> expected{
        // Each net's finish is a part on each side, F.Cu's then B.Cu's.
        {{"PCB", "Nets", "A", "Finish"}, twoVias},
        {{"PCB", "Nets", "A", "Finish"}, twoVias},
        // The via's land beyond the pad on F.Cu, all of it on B.Cu.
        {{"PCB", "Nets", "B", "Finish"}, (land - hole) / 2.0},
        {{"PCB", "Nets", "B", "Finish"}, land - hole},
        {{"PCB", "Components", "U1", "Finish", "Pin 1"}, 4.0 - hole / 2.0},
        {{"PCB", "Nets", "C", "Finish"}, track + land - hole},
        {{"PCB", "Nets", "C", "Finish"}, land - hole},
    };
    for (const bool fused : {true, false}) {
        options.model.fuseShapes = fused;
        auto data = parsed->gltfData(environment, nullptr, options);
        REQUIRE_OK(data);
        auto asset = readGlb(*data);
        REQUIRE(asset.has_value());
        // The parts of each name in order, F.Cu's first.
        std::map<std::vector<std::string>, std::vector<double>> areas;
        for (const auto& [path, area] : expected) {
            if (areas.contains(path)) {
                continue;
            }
            const json* parent = nodeAt(asset->document, std::vector<std::string>(path.begin(), path.end() - 1));
            REQUIRE(parent != nullptr);
            for (const auto& child : parent->value("children", json::array())) {
                const json& node = asset->document["nodes"][child.get<std::size_t>()];
                if (node["name"] == path.back()) {
                    areas[path].push_back(meshOf(*asset, node).volume / t);
                }
            }
        }
        std::map<std::vector<std::string>, std::size_t> seen;
        for (const auto& [path, area] : expected) {
            const std::size_t i = seen[path]++;
            REQUIRE(i < areas[path].size());
            // Within what tessellating to maxError takes from the circles.
            CHECK(std::abs(areas[path][i] - area) < 0.01 * area);
        }
        for (const auto& [path, found] : areas) {
            CHECK_EQ(found.size(), seen[path]);
        }
    }
}

TEST_CASE("board gltf: copper meeting the board edge is meshed as closed volumes, fused or not") {
    // Tests/Data/Step/edgeLands.kicad_pcb, as the STEP test has it.
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "edgeLands.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment;
    auto options = gltfOptions();
    for (const bool fused : {true, false}) {
        options.model.fuseShapes = fused;
        auto data = board->gltfData(environment, nullptr, options);
        REQUIRE_OK(data);
        auto asset = readGlb(*data);
        REQUIRE(asset.has_value());
        std::size_t meshes = 0;
        bool closed = true;
        bool outward = true;
        for (const json& node : asset->document["nodes"]) {
            if (node.contains("mesh")) {
                ++meshes;
                closed = closed && closedMesh(*asset, node);
                outward = outward && meshOf(*asset, node).volume > 0.0;
            }
        }
        CHECK(meshes > 10);
        CHECK(closed);
        CHECK(outward);
    }
}

namespace {

    /// An image of `width` by `height` pixels, each `pixel(x, y)`'s RGBA.
    template <typename Pixel>
    qicad::detail::Rgba8 imageOf(std::uint32_t width, std::uint32_t height, const Pixel& pixel) {
        qicad::detail::Rgba8 out;
        out.width = width;
        out.height = height;
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::array<std::uint8_t, 4> p = pixel(x, y);
                out.pixels.insert(out.pixels.end(), p.begin(), p.end());
            }
        }
        return out;
    }

    void writeImage(const std::filesystem::path& path, const qicad::detail::Rgba8& image) {
        const auto png = qicad::detail::pngOf(image);
        REQUIRE_OK(png);
        std::ofstream(path, std::ios::binary) << *png;
    }

    /// The image `texture` of `asset` stands for, decoded, its MIME type checked.
    qicad::detail::Rgba8 textureImage(const Asset& asset, std::size_t texture, const std::filesystem::path& scratch) {
        const json& t = asset.document["textures"][texture];
        CHECK_EQ(t["sampler"].get<std::size_t>(), std::size_t{0});
        const json& image = asset.document["images"][t["source"].get<std::size_t>()];
        CHECK_EQ(image["mimeType"].get<std::string>(), std::string("image/png"));
        const json& view = asset.document["bufferViews"][image["bufferView"].get<std::size_t>()];
        CHECK(!view.contains("target"));
        const std::size_t offset = view["byteOffset"].get<std::size_t>();
        const std::size_t length = view["byteLength"].get<std::size_t>();
        REQUIRE(offset + length <= asset.buffer.size());
        std::ofstream(scratch, std::ios::binary).write(reinterpret_cast<const char*>(asset.buffer.data() + offset), static_cast<std::streamsize>(length));
        auto decoded = qicad::detail::decodedImage(scratch);
        REQUIRE_OK(decoded);
        return *decoded;
    }

    const json& materialOfNode(const json& document, const json& node) {
        return document["materials"][document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    }

}  // namespace

TEST_CASE("board gltf: a material's images mapped onto its parts") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_gltf_textures";
    fs::remove_all(directory);
    fs::create_directories(directory);
    // A 2x2 albedo; roughness and metallic of the same size, two by one;
    // heights (in 1/255 mm) rising across and down; a specular colour.
    writeImage(directory / "albedo.png", imageOf(2, 2, [](std::uint32_t x, std::uint32_t y) {
                   return std::array<std::uint8_t, 4>{static_cast<std::uint8_t>(x * 255), static_cast<std::uint8_t>(y * 255), 40, 255};
               }));
    writeImage(directory / "rough.png", imageOf(2, 1, [](std::uint32_t x, std::uint32_t) {
                   const auto v = static_cast<std::uint8_t>(60 + x * 100);
                   return std::array<std::uint8_t, 4>{v, v, v, 255};
               }));
    writeImage(directory / "metal.png", imageOf(2, 1, [](std::uint32_t x, std::uint32_t) {
                   const auto v = static_cast<std::uint8_t>(200 - x * 150);
                   return std::array<std::uint8_t, 4>{v, 0, 0, 255};
               }));
    const auto heightAt = [](std::uint32_t x, std::uint32_t y) { return static_cast<std::uint8_t>(40 * x + 10 * y); };
    writeImage(directory / "height.png", imageOf(4, 4, [&](std::uint32_t x, std::uint32_t y) {
                   const std::uint8_t v = heightAt(x, y);
                   return std::array<std::uint8_t, 4>{v, v, v, 255};
               }));
    writeImage(directory / "specular.png", imageOf(1, 1, [](std::uint32_t, std::uint32_t) { return std::array<std::uint8_t, 4>{90, 90, 90, 255}; }));

    qicad::Environment environment;
    qicad::PbrAppearance substrate;
    substrate.albedo = qicad::TextureMap{directory / "albedo.png"};
    substrate.roughness = qicad::TextureMap{directory / "rough.png"};
    substrate.metallic = qicad::TextureMap{directory / "metal.png"};
    substrate.height = qicad::TextureMap{directory / "height.png"};
    environment.stylesheet.edit().materials.substrate.appearance = substrate;
    environment.stylesheet.edit().materials.substrate.textureSize = 5.0;
    qicad::PhongAppearance mask;
    mask.diffuse = qicad::Color4f(0, 120, 0, 1.0f);
    mask.specular = qicad::TextureMap{directory / "specular.png"};
    environment.stylesheet.edit().materials.maskFront.appearance = mask;
    environment.stylesheet.edit().materials.maskFront.stackupColour = false;
    environment.stylesheet.edit().materials.copper.surface.reset();

    const qicad::Board board = gltfBoard();
    auto plain = gltfOptions();
    plain.model.components = false;  // H1 names no model
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.gltfData(environment, nullptr, plain, &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    auto read = readGlb(*data);
    REQUIRE(read.has_value());
    const Asset& asset = *read;
    const json& document = asset.document;
    REQUIRE(document.contains("images"));
    REQUIRE(document["samplers"].size() == 1);
    CHECK(document["samplers"][0] == json::parse(R"({"magFilter":9729,"minFilter":9987,"wrapS":10497,"wrapT":10497})"));

    const json* body = nodeAt(document, {"PCB", "Dielectric F.Cu – B.Cu"});
    REQUIRE(body != nullptr);
    const json& material = materialOfNode(document, *body);
    const json& pbr = material["pbrMetallicRoughness"];
    CHECK(pbr["baseColorFactor"] == json::parse("[1,1,1,1]"));
    CHECK_EQ(pbr["metallicFactor"].get<double>(), 1.0);
    CHECK_EQ(pbr["roughnessFactor"].get<double>(), 1.0);

    // The albedo as it was.
    const auto albedo = textureImage(asset, pbr["baseColorTexture"]["index"].get<std::size_t>(), directory / "out.png");
    CHECK(albedo.width == 2 && albedo.height == 2);
    CHECK(albedo.pixels == imageOf(2, 2, [](std::uint32_t x, std::uint32_t y) {
                               return std::array<std::uint8_t, 4>{static_cast<std::uint8_t>(x * 255), static_cast<std::uint8_t>(y * 255), 40, 255};
                           }).pixels);
    // Roughness green, metallic blue, red unused.
    const auto mr = textureImage(asset, pbr["metallicRoughnessTexture"]["index"].get<std::size_t>(), directory / "out.png");
    REQUIRE(mr.width == 2 && mr.height == 1);
    for (std::uint32_t x = 0; x < 2; ++x) {
        CHECK_EQ(int(mr.at(x, 0, 1)), int(60 + x * 100));
        CHECK_EQ(int(mr.at(x, 0, 2)), int(200 - x * 150));
    }
    // The heights' slopes: millimetres over the 1.25 mm between pixels (5 mm
    // across four), x across, y up the image.
    const auto normal = textureImage(asset, material["normalTexture"]["index"].get<std::size_t>(), directory / "out.png");
    REQUIRE(normal.width == 4 && normal.height == 4);
    bool slopes = true;
    for (std::uint32_t y = 1; y < 3; ++y) {
        for (std::uint32_t x = 1; x < 3; ++x) {
            const double across = (heightAt(x + 1, y) - heightAt(x - 1, y)) / 255.0 / 2.5;
            const double down = (heightAt(x, y + 1) - heightAt(x, y - 1)) / 255.0 / 2.5;
            const double length = std::hypot(across, down, 1.0);
            const std::array<double, 3> n{-across / length, down / length, 1.0 / length};
            for (std::size_t c = 0; c < 3; ++c) {
                slopes = slopes && std::abs(normal.at(x, y, c) - (n[c] * 0.5 + 0.5) * 255.0) <= 0.51;
            }
        }
    }
    CHECK(slopes);
    CHECK(normal.at(1, 1, 0) < 128);  // rising across: leaning back
    CHECK(normal.at(1, 1, 1) > 128);  // rising down the image: leaning up it

    // Its coordinates: a face seen from above, x across and y up the image,
    // a side along its length and up its height, each 5 mm to one copy.
    const json& primitive = document["meshes"][(*body)["mesh"].get<std::size_t>()]["primitives"][0];
    REQUIRE(primitive["attributes"].contains("TEXCOORD_0"));
    const auto uvs = accessorValues<float>(asset, primitive["attributes"]["TEXCOORD_0"].get<std::size_t>());
    const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
    const auto normals = accessorValues<float>(asset, primitive["attributes"]["NORMAL"].get<std::size_t>());
    REQUIRE(uvs.size() / 2 == positions.size() / 3);
    bool flats = true;
    bool sides = true;
    double longest = 0.0;
    for (std::size_t i = 0; i < uvs.size() / 2; ++i) {
        if (std::abs(normals[i * 3 + 2]) > 0.999f) {
            flats = flats && std::abs(uvs[i * 2] - positions[i * 3] / 5.0) < 1e-5 && std::abs(uvs[i * 2 + 1] + positions[i * 3 + 1] / 5.0) < 1e-5;
        } else if (std::abs(normals[i * 3 + 2]) < 1e-6f) {
            sides = sides && std::abs(uvs[i * 2 + 1] + positions[i * 3 + 2] / 5.0) < 1e-5 && uvs[i * 2] >= -1e-6f;
            longest = std::max(longest, static_cast<double>(uvs[i * 2]));
        }
    }
    CHECK(flats);
    CHECK(sides);
    // Round the board's 120 mm edge.
    CHECK(std::abs(longest - 24.0) < 1e-4);

    // Parts without images or a surface have no coordinates.
    const json* copper = nodeAt(document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    CHECK(!document["meshes"][(*copper)["mesh"].get<std::size_t>()]["primitives"][0]["attributes"].contains("TEXCOORD_0"));

    // A Phong specular image is KHR_materials_specular's colour.
    const json* maskNode = nodeAt(document, {"PCB", "F.Mask", "F.Mask"});
    REQUIRE(maskNode != nullptr);
    const json& maskMaterial = materialOfNode(document, *maskNode);
    REQUIRE(maskMaterial.contains("extensions"));
    const auto specular =
        textureImage(asset, maskMaterial["extensions"]["KHR_materials_specular"]["specularColorTexture"]["index"].get<std::size_t>(), directory / "out.png");
    CHECK_EQ(int(specular.at(0, 0, 0)), 90);
    CHECK(document["extensionsUsed"] == json::parse(R"(["KHR_materials_specular"])"));
    CHECK(!maskMaterial["pbrMetallicRoughness"].contains("baseColorTexture"));

    // JSON: the images in its buffer the same way.
    auto options = gltfOptions();
    options.binary = false;
    auto text = board.gltfData(environment, nullptr, options);
    REQUIRE_OK(text);
    const json jsonDocument = json::parse(std::string(text->begin(), text->end()));
    CHECK_EQ(jsonDocument["images"].size(), document["images"].size());

    // A height image that cannot be read: listed, and no normal texture.
    substrate.height = qicad::TextureMap{directory / "missing.png"};
    environment.stylesheet.edit().materials.substrate.appearance = substrate;
    warnings.clear();
    data = board.gltfData(environment, nullptr, plain, &warnings);
    REQUIRE_OK(data);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0].message().starts_with("an image is left unmapped: "));
    read = readGlb(*data);
    REQUIRE(read.has_value());
    const json* again = nodeAt(read->document, {"PCB", "Dielectric F.Cu – B.Cu"});
    REQUIRE(again != nullptr);
    CHECK(!materialOfNode(read->document, *again).contains("normalTexture"));
    fs::remove_all(directory);
}

TEST_CASE("board gltf: solder climbs each side of a lead as high as its metal rises there") {
    // U1, a module's metal at one pin (castellation.step): a land 0.035
    // thick reaching 0.85 in from the module's edge, notched by a half-hole
    // 0.275 across whose plating rises 0.87, the edge across the pad's
    // middle.  R1, a termination 0.2 high whose model has no top
    // (openTermination.step), as where a lead's model runs into its body.
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "leads.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment = stepModelEnvironment();
    environment.stylesheet.edit().materials.pasteMargin = 0.0;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(environment, nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* solder = nodeAt(asset->document, {"PCB", "Components", "U1", "Paste", "Pin 1"});
    REQUIRE(solder != nullptr);
    CHECK(closedMesh(*asset, *solder));
    CHECK(std::abs(meshOf(*asset, *solder).volume - 1.1 * 0.9 * 0.12 * 0.51) < 2e-5);
    const auto [low, high] = heightsOf(*asset, *solder);
    // The land stands 0.04 off the pad (the model's stand-off less the
    // finish), so its top is 0.075 up; the plating's, 0.91.
    const double land = low + 0.075;
    CHECK(high > low + 0.3);
    CHECK(high < low + 0.91 + 1e-5);
    const json& primitive = asset->document["meshes"][(*solder)["mesh"].get<std::size_t>()]["primitives"][0];
    const auto positions = accessorValues<float>(*asset, primitive["attributes"]["POSITION"].get<std::size_t>());
    const qicad::Point2d hole(5.0, -5.0);
    std::size_t inHole = 0;
    std::size_t onEdge = 0;
    for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
        const qicad::Point2d p(positions[i], positions[i + 1]);
        const double z = positions[i + 2];
        const double across = std::abs(p.y() - hole.y());
        // Into the half-hole, above the land, up its plating.
        if (p.x() < hole.x() - 0.01 && (p - hole).magnitude() < 0.276 && z > land + 0.1) {
            ++inHole;
        }
        // On the module's edge beside the half-hole, no higher than the land.
        if (std::abs(p.x() - hole.x()) < 1e-4 && across > 0.3 && across < 0.39) {
            CHECK(z < land + 1e-4);
            ++onEdge;
        }
    }
    CHECK(inHole > 10);
    CHECK(onEdge > 4);

    // Up the open termination's sides to their top, 0.24 off the pad, and
    // no further: not to where the search for metal stops.
    const json* open = nodeAt(asset->document, {"PCB", "Components", "R1", "Paste", "Pin 1"});
    REQUIRE(open != nullptr);
    CHECK(closedMesh(*asset, *open));
    CHECK(std::abs(meshOf(*asset, *open).volume - 0.8 * 0.9 * 0.12 * 0.51) < 2e-5);
    const auto [openLow, openHigh] = heightsOf(*asset, *open);
    CHECK(openHigh > openLow + 0.2);
    CHECK(openHigh < openLow + 0.24 + 1e-4);
}

TEST_CASE("board gltf: vias in a pad filled and capped, or drawing its solder down their barrels") {
    // Two exposed pads 2 across with paste all over: U1's with four vias
    // 0.3 across, U2's with one 0.2 across (Data/Step/viasInPads.kicad_pcb).
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "viasInPads.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment = stepModelEnvironment();
    environment.stylesheet.edit().materials.pasteMargin = 0.0;
    constexpr double pi = std::numbers::pi;
    const double paste = 0.12 * 0.51;
    // The pads' faces: the copper 1.545 and -0.035 high, the pads 0.005
    // thicker, the finish 0.005 on them.
    const double face = 1.545 + 0.005 + 0.005;
    const auto toldOf = [](const std::vector<qicad::board::StepWarning>& warnings) {
        std::vector<std::string> told;
        for (const auto& warning : warnings) {
            if (!warning.problem.ends_with("has no 3D model")) {
                told.push_back(warning.message());
            }
        }
        return told;
    };

    // Filled, as fill_all_vias has every via: plated over, the paste and
    // its solder running on over them.
    qicad::board::GltfOptions options = gltfOptions();
    options.model.fillAllVias = true;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(environment, nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK(toldOf(warnings).empty());
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    CHECK(nodeAt(asset->document, {"PCB", "Nets", "GND", "Via Fill"}) != nullptr);
    for (const std::string reference : {"U1", "U2"}) {
        const json* solder = nodeAt(asset->document, {"PCB", "Components", reference, "Paste", "Pin 1"});
        REQUIRE(solder != nullptr);
        CHECK(closedMesh(*asset, *solder));
        CHECK(std::abs(meshOf(*asset, *solder).volume - 4.0 * paste) < 2e-5);
        CHECK(std::abs(heightsOf(*asset, *solder).first - face) < 1e-5);
    }

    // Open: the paste printed round the holes (the plating's included),
    // and each barrel drawing its solder down from the pad.
    options.model.fillAllVias = false;
    warnings.clear();
    data = board->gltfData(environment, nullptr, options, &warnings);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const double plating = options.model.platingThickness;
    // U1's four barrels, 1.59 deep, would hold more than the pad has: all
    // of it runs down them, as deep in each, and it is told of.
    const double four = (4.0 - 4.0 * pi * std::pow(0.15 + plating, 2.0)) * paste;
    const std::vector<std::string> told = toldOf(warnings);
    REQUIRE(told.size() == std::size_t{1});
    CHECK(told[0].starts_with("U1: the solder on pad 1 runs down its 4 open vias, which would hold 0.450 mm³: they draw "));
    CHECK(told[0].ends_with(", starving its joint"));
    const json* drained = nodeAt(asset->document, {"PCB", "Components", "U1", "Paste", "Pin 1"});
    REQUIRE(drained != nullptr);
    CHECK(closedMesh(*asset, *drained));
    // Within the circles' division.
    CHECK(std::abs(meshOf(*asset, *drained).volume - four) < 0.02 * four);
    const auto [drainedLow, drainedHigh] = heightsOf(*asset, *drained);
    CHECK(std::abs(drainedLow - (face - four / (4.0 * pi * 0.15 * 0.15))) < 1e-4);
    CHECK(drainedHigh < face + 1e-5);
    // U2's barrel, filled to the copper's far face, the rest left on the pad.
    const double one = (4.0 - pi * std::pow(0.1 + plating, 2.0)) * paste;
    const json* kept = nodeAt(asset->document, {"PCB", "Components", "U2", "Paste", "Pin 1"});
    REQUIRE(kept != nullptr);
    CHECK(closedMesh(*asset, *kept));
    CHECK(std::abs(meshOf(*asset, *kept).volume - one) < 0.02 * one);
    const auto [keptLow, keptHigh] = heightsOf(*asset, *kept);
    CHECK(std::abs(keptLow - -0.035) < 1e-5);
    CHECK(keptHigh > face + 0.05);
    CHECK(nodeAt(asset->document, {"PCB", "Nets", "GND", "Via Fill"}) == nullptr);
}

TEST_CASE("board gltf: a lead lying across its pad leaves the pad's ends one liquid") {
    // C1 in Data/Step/leads.kicad_pcb: a termination 0.4 by 0.8 (box.step)
    // across a pad 0.3 by 1.6, overhanging its sides, the pad bare at both
    // ends: two pieces, once left as printed ("its lead divides it").
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "leads.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment = stepModelEnvironment();
    environment.stylesheet.edit().materials.pasteMargin = 0.0;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(environment, nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json* solder = nodeAt(asset->document, {"PCB", "Components", "C1", "Paste", "Pin 1"});
    REQUIRE(solder != nullptr);
    CHECK(closedMesh(*asset, *solder));
    const double volume = 0.3 * 1.6 * 0.12 * 0.51;
    CHECK(std::abs(meshOf(*asset, *solder).volume - volume) < 2e-5);
    // The film beneath the termination, 0.04 thick over 0.3 by 0.8; the
    // rest settling at one pressure, here (the ends alike) half at each
    // end: each end's volume the
    // integral of its height over the pad, its triangles' upward cover by
    // their mean height (the surface a height field, its sides upright).
    const auto [face, high] = heightsOf(*asset, *solder);
    CHECK(high > face + 0.15);
    const json& primitive = asset->document["meshes"][(*solder)["mesh"].get<std::size_t>()]["primitives"][0];
    const auto positions = accessorValues<float>(*asset, primitive["attributes"]["POSITION"].get<std::size_t>());
    const auto indices = accessorValues<std::uint32_t>(*asset, primitive["indices"].get<std::size_t>());
    // The pad from y = -4.8 to -3.2 in the model's frame, the termination
    // across its middle 0.8.
    std::array<double, 3> held{0.0, 0.0, 0.0};
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        std::array<qicad::Vector3d, 3> c;
        for (std::size_t k = 0; k < 3; ++k) {
            const std::size_t v = 3 * indices[t + k];
            c[k] = qicad::Vector3d(positions[v], positions[v + 1], positions[v + 2]);
        }
        const double cover = ((c[1].x() - c[0].x()) * (c[2].y() - c[0].y()) - (c[2].x() - c[0].x()) * (c[1].y() - c[0].y())) / 2.0;
        const double y = (c[0].y() + c[1].y() + c[2].y()) / 3.0;
        const double z = (c[0].z() + c[1].z() + c[2].z()) / 3.0 - face;
        held[y < -4.4 ? 0 : y > -3.6 ? 2 : 1] += cover * z;
    }
    const double film = 0.3 * 0.8 * 0.04;
    CHECK(std::abs(held[1] - film) < 1e-5);
    CHECK(std::abs(held[0] - (volume - film) / 2.0) < 2e-5);
    CHECK(std::abs(held[2] - (volume - film) / 2.0) < 2e-5);
}

TEST_CASE("board gltf: solder climbs every piece of metal standing on its pad, and tells of one little of which lies over it") {
    // Data/Step/pieces.kicad_pcb, its models a box in tin (tinnedBox.step):
    // U1, two lands 0.4 by 0.8 on one pad 2 by 1; Y2, a land on its pad and
    // a case 1 by 2 raised 0.03 off the board, overhanging the pad's corner
    // by 0.1 by 0.1, as a crystal's lid beyond its base; Y3, the same case
    // raised 0.3, too high to be a lead.
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "pieces.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment = stepModelEnvironment();
    environment.stylesheet.edit().materials.pasteMargin = 0.0;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board->gltfData(environment, nullptr, gltfOptions(), &warnings);
    REQUIRE_OK(data);
    REQUIRE(warnings.size() == std::size_t{1});
    CHECK_EQ(warnings[0].message(), "Y2: the solder on pad 1 touches a piece of metal under 1% of whose face toward the board lies over the pad: it may not "
                                    "be metal, it may be a short, or the pad may be the wrong shape");
    auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    // The heights at which a line straight up through (x, y) on the board
    // crosses a node's mesh, lowest first.
    const auto crossings = [&](const json& node, double x, double y) {
        const json& primitive = asset->document["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0];
        const auto positions = accessorValues<float>(*asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(*asset, primitive["indices"].get<std::size_t>());
        std::vector<double> heights;
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            std::array<qicad::Vector3d, 3> c;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t v = 3 * indices[t + k];
                c[k] = qicad::Vector3d(positions[v], positions[v + 1], positions[v + 2]);
            }
            const double d = (c[1].x() - c[0].x()) * (c[2].y() - c[0].y()) - (c[2].x() - c[0].x()) * (c[1].y() - c[0].y());
            if (std::abs(d) < 1e-12) {
                continue;
            }
            const auto weight = [&](const qicad::Vector3d& a, const qicad::Vector3d& b) {
                return ((b.x() - a.x()) * (-y - a.y()) - (b.y() - a.y()) * (x - a.x())) / d;
            };
            const double u = weight(c[1], c[2]);
            const double v = weight(c[2], c[0]);
            const double w = 1.0 - u - v;
            if (u >= 0.0 && v >= 0.0 && w >= 0.0) {
                heights.push_back(u * c[0].z() + v * c[1].z() + w * c[2].z());
            }
        }
        std::ranges::sort(heights);
        return heights;
    };
    // Each pad's joint closed, all of its paste's solder in it.
    std::map<std::string, const json*> solder;
    for (const auto& [reference, area] : {std::pair{"U1", 2.0}, std::pair{"Y2", 1.0}, std::pair{"Y3", 1.0}}) {
        solder[reference] = nodeAt(asset->document, {"PCB", "Components", reference, "Paste", "Pin 1"});
        REQUIRE(solder[reference] != nullptr);
        CHECK(closedMesh(*asset, *solder[reference]));
        CHECK(std::abs(meshOf(*asset, *solder[reference]).volume - area * 0.12 * 0.51) < 2e-5);
    }
    const double face = heightsOf(*asset, *solder["U1"]).first;
    // U1: a film 0.04 thick beneath each land, and up each land's sides to
    // its top (0.2 tall), the two alike.
    for (const double x : {2.5, 3.5}) {
        const auto heights = crossings(*solder["U1"], x, 5.0);
        REQUIRE(heights.size() == std::size_t{2});
        CHECK(std::abs(heights[1] - face - 0.04) < 1e-5);
    }
    const json& primitive = asset->document["meshes"][(*solder["U1"])["mesh"].get<std::size_t>()]["primitives"][0];
    const auto positions = accessorValues<float>(*asset, primitive["attributes"]["POSITION"].get<std::size_t>());
    std::array<double, 2> highest{face, face};
    for (std::size_t v = 0; v + 2 < positions.size(); v += 3) {
        double& side = highest[positions[v] < 3.0 ? 0 : 1];
        side = std::max(side, static_cast<double>(positions[v + 2]));
    }
    CHECK(highest[0] > face + 0.2);
    CHECK(std::abs(highest[0] - highest[1]) < 0.005);
    // Y2: the case taken as a lead, a film beneath its corner up to it, 0.07
    // above the pad; Y3: its case not, the free surface beneath where it
    // would be, pinned near the pad's corner.
    auto heights = crossings(*solder["Y2"], 8.45, 4.55);
    REQUIRE(heights.size() == std::size_t{2});
    CHECK(std::abs(heights[1] - face - 0.07) < 1e-5);
    heights = crossings(*solder["Y3"], 13.45, 4.55);
    REQUIRE(heights.size() == std::size_t{2});
    CHECK(heights[1] < face + 0.03);
}

namespace {

    /// The mean and standard deviation of channel `c` of `image`.
    std::pair<double, double> channelStatistics(const qicad::detail::Rgba8& image, std::size_t c) {
        double sum = 0.0;
        double squares = 0.0;
        const std::size_t count = static_cast<std::size_t>(image.width) * image.height;
        for (std::size_t i = 0; i < count; ++i) {
            const double v = image.pixels[i * 4 + c];
            sum += v;
            squares += v * v;
        }
        const double mean = sum / static_cast<double>(count);
        return {mean, std::sqrt(std::max(0.0, squares / static_cast<double>(count) - mean * mean))};
    }

    /// Whether each triangle of `primitive` is mapped as one view of it sees
    /// it: none of its sides longer in the image than on the part (its units
    /// `scale` millimetres) over `size`, as no flat projection makes one.
    bool mappedFlat(const Asset& asset, const json& primitive, double scale, double size) {
        const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
        const auto uvs = accessorValues<float>(asset, primitive["attributes"]["TEXCOORD_0"].get<std::size_t>());
        const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
        if (uvs.size() / 2 != positions.size() / 3) {
            return false;
        }
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = indices[t + k];
                const std::uint32_t b = indices[t + (k + 1) % 3];
                const double side = std::hypot(positions[a * 3] - positions[b * 3], positions[a * 3 + 1] - positions[b * 3 + 1],
                                               positions[a * 3 + 2] - positions[b * 3 + 2]) *
                                    scale / size;
                const double mapped = std::hypot(uvs[a * 2] - uvs[b * 2], uvs[a * 2 + 1] - uvs[b * 2 + 1]);
                if (std::isnan(mapped) || mapped > side * (1.0 + 1e-4) + 1e-5) {
                    return false;
                }
            }
        }
        return true;
    }

}  // namespace

TEST_CASE("surface textures: noise and a weave, tiling, as high and as varied as asked, the same each time") {
    using qicad::detail::Field;
    using qicad::detail::Surface;
    const Surface grain{Surface::Pattern::Noise, 0.03, 0.0003, 0.04};
    // As many features as are nearest the size over their own, a power of
    // two from 2 to 64 (32 for a weave), eight points each (sixteen).
    CHECK_EQ(qicad::detail::surfaceCells(grain, 0.96), 32u);
    CHECK_EQ(qicad::detail::surfaceCells(grain, 100.0), 64u);
    CHECK_EQ(qicad::detail::surfaceCells(grain, 0.01), 2u);
    const Surface weave{Surface::Pattern::Weave, 0.5, 0.003, 0.05};
    CHECK_EQ(qicad::detail::surfaceCells(weave, 8.0), 16u);
    CHECK_EQ(qicad::detail::surfaceCells(weave, 100.0), 32u);

    const auto statistics = [](const Field& field) {
        double sum = 0.0;
        double squares = 0.0;
        for (const double v : field.values) {
            sum += v;
            squares += v * v;
        }
        const double mean = sum / static_cast<double>(field.values.size());
        return std::pair{mean, std::sqrt(squares / static_cast<double>(field.values.size()) - mean * mean)};
    };
    // The largest step between neighbours inside a field, and across its
    // seams: a tile's seams no rougher than its inside.
    const auto seamless = [](const Field& field) {
        double inside = 0.0;
        double seams = 0.0;
        for (std::uint32_t y = 0; y < field.height; ++y) {
            for (std::uint32_t x = 0; x < field.width; ++x) {
                const double across = std::abs(field.at(x + 1, y) - field.at(x, y));
                const double down = std::abs(field.at(x, y + 1) - field.at(x, y));
                (x + 1 == field.width ? seams : inside) = std::max(x + 1 == field.width ? seams : inside, across);
                (y + 1 == field.height ? seams : inside) = std::max(y + 1 == field.height ? seams : inside, down);
            }
        }
        return seams <= inside * 1.0001;
    };

    const Field heights = qicad::detail::surfaceHeights(grain, 0.96);
    CHECK(heights.width == 256 && heights.height == 256);
    auto [mean, deviation] = statistics(heights);
    CHECK(std::abs(mean) < 1e-15);
    CHECK(std::abs(deviation - 0.0003) < 1e-12);
    CHECK(seamless(heights));
    CHECK(qicad::detail::surfaceHeights(grain, 0.96).values == heights.values);
    // Sampled between its points, as an image is, wrapping round.
    CHECK(std::abs(heights.sample(0.5 / 256.0, 0.5 / 256.0) - heights.at(0, 0)) < 1e-15);
    CHECK(std::abs(heights.sample(1.0 + 0.5 / 256.0, -1.0 + 0.5 / 256.0) - heights.at(0, 0)) < 1e-15);
    CHECK(std::abs(heights.sample(0.0, 0.5 / 256.0) - (heights.at(0, 0) + heights.at(255, 0)) / 2.0) < 1e-15);

    // The roughness another pattern than the bumps.
    const Field roughness = qicad::detail::surfaceRoughness(grain, 0.96);
    std::tie(mean, deviation) = statistics(roughness);
    CHECK(std::abs(mean) < 1e-15);
    CHECK(std::abs(deviation - 0.04) < 1e-12);
    CHECK(seamless(roughness));
    double together = 0.0;
    for (std::size_t i = 0; i < heights.values.size(); ++i) {
        together += heights.values[i] * roughness.values[i];
    }
    CHECK(std::abs(together / static_cast<double>(heights.values.size()) / (0.0003 * 0.04)) < 0.2);

    // The weave repeats every two yarns, over and under: 32 points of the 256.
    const Field cloth = qicad::detail::surfaceHeights(weave, 8.0);
    CHECK(cloth.width == 256 && cloth.height == 256);
    std::tie(mean, deviation) = statistics(cloth);
    CHECK(std::abs(deviation - 0.003) < 1e-12);
    CHECK(seamless(cloth));
    double repeated = 0.0;
    for (std::uint32_t y = 0; y < cloth.height; ++y) {
        for (std::uint32_t x = 0; x < cloth.width; ++x) {
            repeated += cloth.at(x, y) * cloth.at(x + 32, y + 32);
        }
    }
    CHECK(repeated / static_cast<double>(cloth.values.size()) / (0.003 * 0.003) > 0.9);
}

TEST_CASE("board gltf: the default materials' surfaces as images: roughness strayed about their own, and bumps") {
    const qicad::Board board = gltfBoard();
    auto options = gltfOptions();
    options.model.components = false;
    auto data = board.gltfData(qicad::Environment{}, nullptr, options);
    REQUIRE_OK(data);
    auto read = readGlb(*data);
    REQUIRE(read.has_value());
    const Asset& asset = *read;
    const json& document = asset.document;
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "qicad_gltf_surfaces.png";

    // Copper's roughness, 0.25, strayed ±0.04 in patches 0.03 mm across: 32
    // of them, eight pixels each, to each 0.96 mm copy; its metallic its
    // factor's.
    const json* copper = nodeAt(document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    const json& material = materialOfNode(document, *copper);
    const json& pbr = material["pbrMetallicRoughness"];
    CHECK_EQ(pbr["roughnessFactor"].get<double>(), 1.0);
    CHECK_EQ(pbr["metallicFactor"].get<double>(), 1.0);
    const auto mr = textureImage(asset, pbr["metallicRoughnessTexture"]["index"].get<std::size_t>(), scratch);
    REQUIRE(mr.width == 256 && mr.height == 256);
    const auto [roughness, strayed] = channelStatistics(mr, 1);
    CHECK(std::abs(roughness - 0.25 * 255.0) < 1.0);
    CHECK(std::abs(strayed - 0.04 * 255.0) < 1.0);
    const auto [metallic, unvaried] = channelStatistics(mr, 2);
    CHECK_EQ(metallic, 255.0);
    CHECK_EQ(unvaried, 0.0);
    // Its bumps, 0.3 µm high: normals leaning a little, every way.
    const auto bumps = textureImage(asset, material["normalTexture"]["index"].get<std::size_t>(), scratch);
    REQUIRE(bumps.width == 256 && bumps.height == 256);
    for (const std::size_t c : {std::size_t{0}, std::size_t{1}}) {
        const auto [lean, spread] = channelStatistics(bumps, c);
        CHECK(std::abs(lean - 127.5) < 1.5);
        CHECK(spread > 0.5);
        CHECK(spread < 10.0);
    }
    CHECK(channelStatistics(bumps, 2).first > 250.0);

    // The dielectric's glass cloth: yarns 0.5 apart, 16 to each 8 mm copy,
    // 16 pixels each.
    const json* body = nodeAt(document, {"PCB", "Dielectric F.Cu – B.Cu"});
    REQUIRE(body != nullptr);
    const auto cloth = textureImage(asset, materialOfNode(document, *body)["normalTexture"]["index"].get<std::size_t>(), scratch);
    CHECK(cloth.width == 256 && cloth.height == 256);

    // Every part's mesh maps them.
    for (const json& mesh : document["meshes"]) {
        for (const json& primitive : mesh["primitives"]) {
            CHECK(primitive["attributes"].contains("TEXCOORD_0"));
        }
    }

    // Made the same in a second export.
    data = board.gltfData(qicad::Environment{}, nullptr, options);
    REQUIRE_OK(data);
    read = readGlb(*data);
    REQUIRE(read.has_value());
    const json* again = nodeAt(read->document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(again != nullptr);
    const auto same = textureImage(*read, materialOfNode(read->document, *again)["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"].get<std::size_t>(), scratch);
    CHECK(same.pixels == mr.pixels);

    // A surface of null: none.
    qicad::Environment smooth;
    smooth.stylesheet.edit().materials.copper.surface.reset();
    data = board.gltfData(smooth, nullptr, options);
    REQUIRE_OK(data);
    read = readGlb(*data);
    REQUIRE(read.has_value());
    const json* plain = nodeAt(read->document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(plain != nullptr);
    CHECK(!materialOfNode(read->document, *plain).contains("normalTexture"));
    CHECK_EQ(materialOfNode(read->document, *plain)["pbrMetallicRoughness"]["roughnessFactor"].get<double>(), 0.25);
    CHECK(!read->document["meshes"][(*plain)["mesh"].get<std::size_t>()]["primitives"][0]["attributes"].contains("TEXCOORD_0"));
    std::filesystem::remove(scratch);
}

TEST_CASE("board gltf: molten solder and models' faces mapped a triangle at a time, models' metal grained") {
    // Data/Step/pieces.kicad_pcb: solder melted onto pads round boxes in tin
    // (tinnedBox.step, scaled 0.04 and 0.1).
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "pieces.kicad_pcb");
    REQUIRE_OK(board);
    auto options = gltfOptions();
    options.estimateMaterials = true;
    auto data = board->gltfData(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(data);
    auto read = readGlb(*data);
    REQUIRE(read.has_value());
    const Asset& asset = *read;
    const json& document = asset.document;

    // The solder's surface: each triangle as one view of it sees it, 3.2 mm
    // to a copy, so that none has an image stretched across it.
    const json* solder = nodeAt(document, {"PCB", "Components", "U1", "Paste", "Pin 1"});
    REQUIRE(solder != nullptr);
    const json& primitive = document["meshes"][(*solder)["mesh"].get<std::size_t>()]["primitives"][0];
    REQUIRE(primitive["attributes"].contains("TEXCOORD_0"));
    CHECK(mappedFlat(asset, primitive, 1.0, 3.2));

    // The tin: its roughness, 0.3, strayed ±0.04, 1.6 mm to a copy, each
    // triangle mapped as one view sees it (the larger scale, 0.1, bounding
    // both).
    const json* tin = materialNamed(document, "tin (#D2D1C7)");
    REQUIRE(tin != nullptr);
    const std::size_t tinIndex = static_cast<std::size_t>(tin - &document["materials"][0]);
    std::size_t mapped = 0;
    for (const json& mesh : document["meshes"]) {
        for (const json& part : mesh["primitives"]) {
            if (part["material"].get<std::size_t>() == tinIndex) {
                REQUIRE(part["attributes"].contains("TEXCOORD_0"));
                CHECK(mappedFlat(asset, part, 0.1, 1.6));
                ++mapped;
            }
        }
    }
    CHECK(mapped >= 2);
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "qicad_gltf_grain.png";
    const auto mr = textureImage(asset, (*tin)["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"].get<std::size_t>(), scratch);
    const auto [roughness, strayed] = channelStatistics(mr, 1);
    CHECK(std::abs(roughness - 0.3 * 255.0) < 1.0);
    CHECK(std::abs(strayed - 0.04 * 255.0) < 1.0);
    CHECK(tin->contains("normalTexture"));
    std::filesystem::remove(scratch);
}

namespace {

    using Corners = std::array<std::array<double, 3>, 3>;

    /// The triangles of the meshes beneath glTF node `at` (with `above` the
    /// transform of the nodes above it), in glTF's metres, y up, in the
    /// order the nodes, primitives and indices hold them.
    void trianglesOf(const Asset& asset, std::size_t at, const std::array<double, 16>& above, std::vector<Corners>& out) {
        const json& node = asset.document["nodes"][at];
        std::array<double, 16> local{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (node.contains("matrix")) {
            for (std::size_t i = 0; i < 16; ++i) {
                local[i] = node["matrix"][i].get<double>();
            }
        }
        std::array<double, 16> m{};
        for (std::size_t c = 0; c < 4; ++c) {
            for (std::size_t r = 0; r < 4; ++r) {
                for (std::size_t k = 0; k < 4; ++k) {
                    m[c * 4 + r] += above[k * 4 + r] * local[c * 4 + k];
                }
            }
        }
        if (node.contains("mesh")) {
            for (const json& primitive : asset.document["meshes"][node["mesh"].get<std::size_t>()]["primitives"]) {
                const auto positions = accessorValues<float>(asset, primitive["attributes"]["POSITION"].get<std::size_t>());
                const auto indices = accessorValues<std::uint32_t>(asset, primitive["indices"].get<std::size_t>());
                for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                    Corners corners{};
                    for (std::size_t c = 0; c < 3; ++c) {
                        const std::size_t i = 3 * static_cast<std::size_t>(indices[t + c]);
                        for (std::size_t r = 0; r < 3; ++r) {
                            corners[c][r] = m[r] * positions[i] + m[4 + r] * positions[i + 1] + m[8 + r] * positions[i + 2] + m[12 + r];
                        }
                    }
                    out.push_back(corners);
                }
            }
        }
        for (const auto& child : node.value("children", json::array())) {
            trianglesOf(asset, child.get<std::size_t>(), m, out);
        }
    }

    /// The triangles beneath `node`, in the board's millimetres, z up.
    std::vector<Corners> boardTriangles(const Asset& asset, const json* node) {
        const std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::array<double, 16> above = identity;
        const std::size_t root = asset.document["scenes"][0]["nodes"][0].get<std::size_t>();
        REQUIRE(transformTo(asset.document, root, nodeIndex(asset.document, node), identity, above));
        std::vector<Corners> out;
        trianglesOf(asset, nodeIndex(asset.document, node), above, out);
        for (Corners& corners : out) {
            for (auto& p : corners) {
                p = {p[0] * 1000.0, -p[2] * 1000.0, p[1] * 1000.0};
            }
        }
        return out;
    }

    /// How far apart the corners of two lists of triangles are at most, in
    /// order; infinite when the lists differ in length.
    double furthestApart(const std::vector<Corners>& a, const std::vector<qicad::board::PlacedTriangle>& b) {
        if (a.size() != b.size()) {
            return std::numeric_limits<double>::infinity();
        }
        double out = 0.0;
        for (std::size_t t = 0; t < a.size(); ++t) {
            const std::array<const qicad::Point3f*, 3> corners{&b[t].a, &b[t].b, &b[t].c};
            for (std::size_t c = 0; c < 3; ++c) {
                for (std::size_t r = 0; r < 3; ++r) {
                    out = std::max(out, std::abs(a[t][c][r] - static_cast<double>((*corners[c])[r])));
                }
            }
        }
        return out;
    }

    /// The number of edges of a mesh's triangles (corners taken by where
    /// they are) not met once each way.
    std::size_t unmatchedEdges(const qicad::board::SceneMesh& mesh) {
        using Corner = std::array<float, 3>;
        const auto corner = [&](std::uint32_t i) { return Corner{mesh.positions[i][0], mesh.positions[i][1], mesh.positions[i][2]}; };
        std::map<std::pair<Corner, Corner>, int> edges;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const std::array<Corner, 3> c{corner(mesh.indices[t]), corner(mesh.indices[t + 1]), corner(mesh.indices[t + 2])};
            for (std::size_t k = 0; k < 3; ++k) {
                if (c[k] != c[(k + 1) % 3]) {
                    ++edges[{c[k], c[(k + 1) % 3]}];
                }
            }
        }
        std::size_t unmatched = 0;
        for (const auto& [edge, count] : edges) {
            const auto back = edges.find({edge.second, edge.first});
            unmatched += back == edges.end() || back->second != count ? 1U : 0U;
        }
        return unmatched;
    }

}  // namespace

TEST_CASE("board scene3d: the glTF file's scene, with the board's planes and each model's footprint and side") {
    const auto board = stepModelBoard(stepModelFootprint("R1", "20 10", "(attr smd) (model \"${FIXTURES}/box.step\")") +
                                      stepModelFootprint("R2", "40 10", "(attr smd) (model \"${FIXTURES}/box.step\" (offset (xyz 1 2 3)))") +
                                      stepModelFootprint("U1", "10 30 90", "(attr smd) (model \"${FIXTURES}/assembly.step\")") +
                                      stepModelFootprint("R3", "50 30", "(attr smd) (model \"${FIXTURES}/inch_box.step\")", "B.Cu") +
                                      stepModelFootprint("R4", "30 30", "(attr smd) (model \"${FIXTURES}/cylinder.step\" (scale (xyz 2 2 2)))") +
                                      // A reference repeated: told apart by footprint.
                                      stepModelFootprint("R1", "50 10", "(attr smd) (model \"${FIXTURES}/box.step\")"));
    qicad::board::GltfOptions options = gltfOptions();
    options.maxError = 0.01;
    std::vector<qicad::board::StepWarning> sceneWarnings;
    std::vector<qicad::board::StepWarning> fileWarnings;
    const auto scene = board.scene3d(stepModelEnvironment(), nullptr, options, &sceneWarnings);
    REQUIRE_OK(scene);
    auto data = board.gltfData(stepModelEnvironment(), nullptr, options, &fileWarnings);
    REQUIRE_OK(data);
    CHECK(sceneWarnings.empty());
    CHECK(sceneWarnings == fileWarnings);
    const auto asset = readGlb(*data);
    REQUIRE(asset.has_value());
    const json& document = asset->document;

    // The same meshes and materials, named alike.
    CHECK_EQ(scene->name, "test");
    REQUIRE(scene->meshes.size() == document["meshes"].size());
    REQUIRE(scene->materials.size() == document["materials"].size());
    for (std::size_t m = 0; m < scene->meshes.size(); ++m) {
        CHECK_EQ(scene->meshes[m].name, document["meshes"][m]["name"].get<std::string>());
        CHECK_EQ(scene->meshes[m].primitives.size(), document["meshes"][m]["primitives"].size());
        CHECK_EQ(scene->meshes[m].normals.size(), scene->meshes[m].positions.size());
    }
    for (std::size_t m = 0; m < scene->materials.size(); ++m) {
        CHECK_EQ(scene->materials[m].name, document["materials"][m]["name"].get<std::string>());
    }
    // Colours in sRGB, 0 to 255, as Color4f has them; the file's linear.
    const auto material = [&](const std::string& name) -> const qicad::board::SceneMaterial* {
        for (const auto& each : scene->materials) {
            if (each.name == name) {
                return &each;
            }
        }
        return nullptr;
    };
    const auto* blue = material("#1A33CC");
    const auto* clear = material("#E6E6E6 (60% transparent)");
    REQUIRE(blue != nullptr);
    REQUIRE(clear != nullptr);
    CHECK(std::abs(blue->baseColour[2] - 204.0f) < 1e-3f);
    CHECK(std::abs(clear->baseColour[3] - 0.4f) < 1e-6f);
    CHECK(!blue->physicalMaterial.has_value());

    // The frame: the user origin (0, 0); the copper's outer faces either
    // side of the 1.5 mm core with its 0.05 mm foils; models standing
    // 0.05 mm off them.
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    CHECK(near(scene->frame.origin.x(), 0.0) && near(scene->frame.origin.y(), 0.0));
    CHECK(near(scene->frame.backCopperOuterZ, -0.05));
    CHECK(near(scene->frame.frontCopperOuterZ, 1.55));
    CHECK(near(scene->frame.frontMountZ, 1.6));
    CHECK(near(scene->frame.backMountZ, -0.1));
    CHECK(near(scene->frame.boardThickness, 1.6));

    // Each model placed, with its footprint and side; its triangles the
    // file's beneath its footprint's folder.
    REQUIRE(scene->components.size() == std::size_t{6});
    std::set<std::uint64_t> footprints;
    std::map<std::string, std::size_t> perReference;
    for (const auto& component : scene->components) {
        footprints.insert(component.footprint.value);
        const qicad::board::Item* item = board.find(component.footprint);
        REQUIRE(item != nullptr);
        const auto* footprint = qicad::getIf<qicad::board::FootprintInstanceItem>(item);
        REQUIRE(footprint != nullptr);
        CHECK_EQ(component.side, footprint->layer() == "B.Cu" ? qicad::BoardSide::Back : qicad::BoardSide::Front);
        CHECK(component.modelPath.starts_with("${FIXTURES}/"));
        CHECK(std::filesystem::is_regular_file(component.resolvedPath));
        CHECK_EQ(component.resolvedPath.filename(), std::filesystem::path(component.modelPath.substr(component.modelPath.rfind('/') + 1)));
        CHECK(!component.parts.empty());
        std::vector<qicad::board::PlacedTriangle> triangles;
        qicad::board::forEachTriangle(*scene, component, [&](const qicad::board::PlacedTriangle& t) { triangles.push_back(t); });
        // Standing on the mounting plane of its side, or above it by its offset.
        double low = 1e300;
        double high = -1e300;
        for (const auto& t : triangles) {
            for (const auto* p : {&t.a, &t.b, &t.c}) {
                low = std::min(low, static_cast<double>((*p)[2]));
                high = std::max(high, static_cast<double>((*p)[2]));
            }
        }
        if (component.side == qicad::BoardSide::Front) {
            CHECK(low >= scene->frame.frontMountZ - 1e-4);
        } else {
            CHECK(high <= scene->frame.backMountZ + 1e-4);
        }
        // The repeated R1's are the file's second and first R1 nodes alike:
        // compare each with the one of its folder whose triangles match.
        const std::size_t seen = perReference[component.reference]++;
        std::vector<const json*> folders;
        const json* components = nodeAt(document, {"PCB", "Components"});
        REQUIRE(components != nullptr);
        for (const auto& child : (*components)["children"]) {
            if (document["nodes"][child.get<std::size_t>()]["name"] == component.reference) {
                folders.push_back(&document["nodes"][child.get<std::size_t>()]);
            }
        }
        REQUIRE(!folders.empty());
        // Every instance in that folder, in the order the scene lists them.
        std::vector<Corners> all = boardTriangles(*asset, folders.front());
        const std::size_t count = triangles.size();
        REQUIRE(all.size() >= count * (seen + 1));
        const std::vector<Corners> mine(all.begin() + static_cast<std::ptrdiff_t>(count * seen), all.begin() + static_cast<std::ptrdiff_t>(count * (seen + 1)));
        const double apart = furthestApart(mine, triangles);
        if (!(apart < 1e-4)) {
            test::fail(__FILE__, __LINE__, std::format("{} (#{}): the scene's triangles are {} mm from the file's", component.reference, seen + 1, apart));
        }
    }
    CHECK_EQ(footprints.size(), std::size_t{6});
    CHECK_EQ(perReference["R1"], std::size_t{2});
    // The boxes share one mesh.
    std::set<std::uint32_t> boxMeshes;
    for (const auto& component : scene->components) {
        if (component.modelPath.ends_with("/box.step")) {
            boxMeshes.insert(component.parts.front().mesh);
        }
    }
    CHECK_EQ(boxMeshes.size(), std::size_t{1});
    // The assembly's closed blocks are closed meshes; its placement the
    // file's frame to the scene's.
    for (const auto& component : scene->components) {
        if (component.reference == "U1") {
            CHECK_EQ(component.parts.size(), std::size_t{3});
            for (const auto& part : component.parts) {
                if (part.name.starts_with("block")) {
                    CHECK(scene->meshes[part.mesh].closed);
                    CHECK_EQ(unmatchedEdges(scene->meshes[part.mesh]), std::size_t{0});
                }
            }
            const qicad::Point3d origin = qicad::geo::transformPoint(component.placement, qicad::Point3d(0.0, 0.0, 0.0));
            CHECK(std::abs(origin.x() - 10.0) < 1e-9 && std::abs(origin.y() + 30.0) < 1e-9 && std::abs(origin.z() - 1.6) < 1e-9);
        }
    }
}

TEST_CASE("board scene3d: the board's parts, their folders, nets and materials, closed, as the file has them") {
    const auto board = gltfBoard();
    auto options = gltfOptions();
    options.model.fuseShapes = false;
    options.model.origin = qicad::board::StepOptions::Origin::User;
    options.model.userOrigin = qicad::Point2d(10.0, 5.0);
    const auto scene = board.scene3d(qicad::Environment{}, nullptr, options);
    REQUIRE_OK(scene);
    auto data = board.gltfData(qicad::Environment{}, nullptr, options);
    REQUIRE_OK(data);
    const auto asset = readGlb(*data);
    REQUIRE(asset.has_value());

    CHECK(std::abs(scene->frame.origin.x() - 10.0) < 1e-12 && std::abs(scene->frame.origin.y() - 5.0) < 1e-12);
    CHECK(std::abs(scene->frame.boardThickness - 1.57) < 1e-9);
    CHECK(scene->components.empty());
    REQUIRE(!scene->boardParts.empty());
    bool onNet = false;
    bool withMaterial = false;
    for (const auto& part : scene->boardParts) {
        // Where the file has it, with the same triangles.
        std::vector<std::string> path;
        for (std::size_t at = 0, slash = 0; slash != std::string::npos; at = slash + 1) {
            slash = part.folder.find('/', at);
            path.push_back(part.folder.substr(at, slash == std::string::npos ? std::string::npos : slash - at));
        }
        path.push_back(part.name);
        const json* node = nodeAt(asset->document, path);
        REQUIRE(node != nullptr);
        std::vector<qicad::board::PlacedTriangle> triangles;
        qicad::board::forEachTriangle(*scene, part, [&](const qicad::board::PlacedTriangle& t) { triangles.push_back(t); });
        const double apart = furthestApart(boardTriangles(*asset, node), triangles);
        if (!(apart < 1e-4)) {
            test::fail(__FILE__, __LINE__, std::format("{}/{}: the scene's triangles are {} mm from the file's", part.folder, part.name, apart));
        }
        // Its net from its folder.
        if (part.folder == "PCB/Nets/A") {
            REQUIRE(part.net.has_value());
            CHECK_EQ(part.net->name, "A");
            onNet = true;
        } else {
            CHECK(!part.net.has_value());
        }
        // Closed, with no solder melted.
        REQUIRE(part.meshes.size() == std::size_t{1});
        const auto& mesh = scene->meshes[part.meshes.front().mesh];
        CHECK(mesh.closed);
        if (mesh.closed && unmatchedEdges(mesh) != 0) {
            test::fail(__FILE__, __LINE__, std::format("{}/{}: {} edges unmatched", part.folder, part.name, unmatchedEdges(mesh)));
        }
        // Its material's physical material, the node's extras.
        if (part.physicalMaterial) {
            withMaterial = true;
            for (const auto& primitive : mesh.primitives) {
                CHECK(scene->materials[primitive.material].physicalMaterial == part.physicalMaterial);
            }
            CHECK_EQ((*node)["extras"]["material"].get<std::string>(), *part.physicalMaterial);
        }
    }
    CHECK(onNet);
    CHECK(withMaterial);

    // The whole scene's triangles: the parts', then the components'.
    std::size_t total = 0;
    qicad::board::forEachTriangle(*scene, [&](const qicad::board::PlacedTriangle&) { ++total; });
    std::size_t expected = 0;
    for (const auto& mesh : scene->meshes) {
        expected += mesh.indices.size() / 3;
    }
    CHECK_EQ(total, expected);

    // Bad settings fail as for the file.
    auto bad = options;
    bad.maxError = 0.0;
    const auto failed = board.scene3d(qicad::Environment{}, nullptr, bad);
    REQUIRE(!failed.has_value());
    CHECK_EQ(failed.error().code, qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board scene3d: only the components, placed and meshed as alongside the board, in the same frame") {
    // Copper on both sides, crossing, and a through-hole pad, so that the
    // board's own parts have work to do.
    const std::string copper = "  (segment (start 5 5) (end 55 35) (width 0.5) (layer \"F.Cu\"))\n"
                               "  (segment (start 5 35) (end 55 5) (width 0.5) (layer \"F.Cu\"))\n"
                               "  (segment (start 5 20) (end 55 20) (width 0.5) (layer \"B.Cu\"))\n";
    const auto board = stepModelBoard(
        copper + stepModelFootprint("R1", "20 10", "(attr smd) (model \"${FIXTURES}/box.step\")") +
        stepModelFootprint("U1", "10 30 90", "(attr through_hole) (pad \"1\" thru_hole circle (at 0 0) (size 1.5 1.5) (drill 0.8) (layers \"*.Cu\"))"
                                             " (model \"${FIXTURES}/assembly.step\")") +
        stepModelFootprint("R3", "50 30", "(attr smd) (model \"${FIXTURES}/inch_box.step\")", "B.Cu"));
    // As QiCadRenderKit asks: the components and nothing of the board.
    qicad::board::GltfOptions only;
    only.model.boardBody = false;
    only.model.componentFilter = {"R1", "U1", "R3"};
    only.model.origin = qicad::board::StepOptions::Origin::User;
    only.model.userOrigin = qicad::Point2d(5.0, 7.0);
    only.maxError = 0.01;
    only.meltSolder = false;
    // The same, with all of the board too.
    qicad::board::GltfOptions all = gltfOptions();
    all.model.componentFilter = only.model.componentFilter;
    all.model.origin = only.model.origin;
    all.model.userOrigin = only.model.userOrigin;
    all.maxError = only.maxError;
    all.meltSolder = false;

    std::vector<qicad::board::StepWarning> onlyWarnings;
    std::vector<qicad::board::StepWarning> allWarnings;
    const auto alone = board.scene3d(stepModelEnvironment(), nullptr, only, &onlyWarnings);
    REQUIRE_OK(alone);
    const auto whole = board.scene3d(stepModelEnvironment(), nullptr, all, &allWarnings);
    REQUIRE_OK(whole);
    CHECK(onlyWarnings.empty());
    CHECK(alone->boardParts.empty());
    CHECK(!whole->boardParts.empty());

    // The same frame.
    CHECK(alone->frame.origin == whole->frame.origin);
    CHECK_EQ(alone->frame.frontCopperOuterZ, whole->frame.frontCopperOuterZ);
    CHECK_EQ(alone->frame.backCopperOuterZ, whole->frame.backCopperOuterZ);
    CHECK_EQ(alone->frame.frontMountZ, whole->frame.frontMountZ);
    CHECK_EQ(alone->frame.backMountZ, whole->frame.backMountZ);
    CHECK_EQ(alone->frame.boardThickness, whole->frame.boardThickness);
    CHECK(std::abs(alone->frame.boardThickness - 1.6) < 1e-9);

    // The same components, placed alike, their parts meshed alike.
    REQUIRE(alone->components.size() == 3);
    REQUIRE(alone->components.size() == whole->components.size());
    for (std::size_t c = 0; c < alone->components.size(); ++c) {
        const auto& mine = alone->components[c];
        const auto& theirs = whole->components[c];
        CHECK_EQ(mine.reference, theirs.reference);
        CHECK_EQ(mine.modelPath, theirs.modelPath);
        CHECK(mine.side == theirs.side);
        CHECK(mine.placement == theirs.placement);
        REQUIRE(!mine.parts.empty());
        REQUIRE(mine.parts.size() == theirs.parts.size());
        for (std::size_t p = 0; p < mine.parts.size(); ++p) {
            CHECK(mine.parts[p].transform == theirs.parts[p].transform);
            const auto& a = alone->meshes[mine.parts[p].mesh];
            const auto& b = whole->meshes[theirs.parts[p].mesh];
            CHECK(!a.indices.empty());
            CHECK_EQ(a.indices.size(), b.indices.size());
            CHECK_EQ(a.positions.size(), b.positions.size());
            CHECK(a.positions == b.positions);
        }
    }
}

TEST_CASE("board scene3d: molten solder is closed, and materials estimated from a model's colours are named") {
    const auto read = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "solder.kicad_pcb");
    REQUIRE_OK(read);
    auto options = gltfOptions();
    options.maxError = 0.01;
    options.estimateMaterials = true;
    const auto scene = read->scene3d(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(scene);
    std::size_t solder = 0;
    for (const auto& part : scene->boardParts) {
        const auto& mesh = scene->meshes[part.meshes.front().mesh];
        CHECK(mesh.closed);
        CHECK_EQ(unmatchedEdges(mesh), std::size_t{0});
        solder += part.folder.ends_with("/Paste") ? 1U : 0U;
    }
    CHECK(solder > 0);

    const auto board = stepModelBoard(stepModelFootprint("U1", "10 30", "(attr smd) (model \"${FIXTURES}/assembly.step\")"));
    const auto estimated = board.scene3d(stepModelEnvironment(), nullptr, options);
    REQUIRE_OK(estimated);
    std::size_t named = 0;
    for (const auto& component : estimated->components) {
        for (const auto& part : component.parts) {
            for (const auto& primitive : estimated->meshes[part.mesh].primitives) {
                const auto& material = estimated->materials[primitive.material];
                REQUIRE(material.physicalMaterial.has_value());
                CHECK(material.name.starts_with(*material.physicalMaterial + " ("));
                ++named;
            }
        }
    }
    CHECK(named > 0);
}
