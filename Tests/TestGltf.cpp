#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/ImageMean.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Triangulation.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

using nlohmann::json;
using kicad::Point2d;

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
    /// as many as they should be, covering the region's area exactly.
    void checkTriangulation(const std::vector<std::vector<Point2d>>& loops, std::size_t expected) {
        std::vector<Point2d> points;
        double area = 0.0;
        for (const auto& loop : loops) {
            points.insert(points.end(), loop.begin(), loop.end());
            area += loopArea(loop);
        }
        const auto triangles = kicad::detail::triangulated(loops);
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
        const std::size_t components = a["type"] == "VEC3" ? 3 : 1;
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

    kicad::Board gltfBoard(const std::string& extra = "") {
        auto parsed = kicad::Board::parse(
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
            return kicad::Board{};
        }
        return std::move(*parsed);
    }

    kicad::board::GltfOptions gltfOptions() {
        kicad::board::GltfOptions options;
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

TEST_CASE("board gltf: a binary file of meshes as the STEP model has them") {
    const kicad::Board board = gltfBoard();
    kicad::Environment environment;
    auto options = gltfOptions();
    auto data = board.gltfData(environment, options);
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

    // The stylesheet's materials: copper metallic and rough as its defaults
    // say, its colour linear; the mask see-through, so blended.
    const kicad::BoardMaterials defaults;
    const auto& copperLook = std::get<kicad::PbrAppearance>(defaults.copper.appearance);
    const json& copperMaterial = document["materials"][document["meshes"][(*copper)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK_EQ(copperMaterial["name"].get<std::string>(), std::string("Copper"));
    CHECK(std::abs(copperMaterial["pbrMetallicRoughness"]["metallicFactor"].get<double>() - std::get<double>(copperLook.metallic)) < 1e-12);
    CHECK(std::abs(copperMaterial["pbrMetallicRoughness"]["roughnessFactor"].get<double>() - std::get<double>(copperLook.roughness)) < 1e-12);
    CHECK(std::abs(copperMaterial["pbrMetallicRoughness"]["baseColorFactor"][0].get<double>() - kicad::detail::srgbToLinear(184.0 / 255.0)) < 1e-6);
    CHECK(!copperMaterial.contains("alphaMode"));
    const json* mask = nodeAt(document, {"PCB", "F.Mask", "F.Mask"});
    REQUIRE(mask != nullptr);
    const json& maskMaterial = document["materials"][document["meshes"][(*mask)["mesh"].get<std::size_t>()]["primitives"][0]["material"].get<std::size_t>()];
    CHECK_EQ(maskMaterial["alphaMode"].get<std::string>(), std::string("BLEND"));
    CHECK(std::abs(maskMaterial["pbrMetallicRoughness"]["baseColorFactor"][3].get<double>() - 0.9) < 1e-6);
    CHECK(meshOf(*asset, *mask).volume > 0.0);

    // Unfused, the same copper.
    options.model.fuseShapes = false;
    data = board.gltfData(environment, options);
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
    data = board.gltfData(environment, options);
    REQUIRE_OK(data);
    asset = readGlb(*data);
    REQUIRE(asset.has_value());
    copper = nodeAt(asset->document, {"PCB", "Nets", "A", "Copper"});
    REQUIRE(copper != nullptr);
    CHECK(meshOf(*asset, *copper).triangles < fine);
}

TEST_CASE("board gltf: stylesheet materials, a via, JSON, and bad settings") {
    const kicad::Board board = gltfBoard("(via (at 10 12) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))");
    kicad::Environment environment;
    // A stylesheet's own copper colour, and a Phong mask.
    auto& copper = std::get<kicad::PbrAppearance>(environment.stylesheet.materials.copper.appearance);
    copper.albedo = kicad::Color4f(255, 0, 0, 1.0f);
    copper.roughness = 0.7;
    kicad::PhongAppearance phong;
    phong.diffuse = kicad::Color4f(0, 0, 255, 1.0f);
    phong.specularPower = 30.0;
    environment.stylesheet.materials.maskFront.appearance = phong;
    environment.stylesheet.materials.maskFront.stackupColour = false;
    auto options = gltfOptions();
    options.binary = false;
    auto data = board.gltfData(environment, options);
    REQUIRE_OK(data);
    // JSON, its buffer in it as base64.
    const json document = json::parse(std::string(data->begin(), data->end()));
    const std::string uri = document["buffers"][0]["uri"].get<std::string>();
    const std::string prefix = "data:application/octet-stream;base64,";
    REQUIRE(uri.starts_with(prefix));
    const auto decoded = kicad::detail::decodeBase64(std::string_view(uri).substr(prefix.size()));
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
    CHECK(!board.gltfData(environment, options).has_value());
}
