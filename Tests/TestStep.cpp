#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "Detail/Step.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;
using kicad::geo::BRep2d;
namespace step = kicad::detail::step;

namespace {

    bool has(const std::string& haystack, const std::string& needle) { return haystack.find(needle) != std::string::npos; }

    std::size_t count(const std::string& haystack, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    }

    std::string text(const std::vector<std::uint8_t>& data) { return {data.begin(), data.end()}; }

    /// Whether every EDGE_CURVE is used by exactly two ORIENTED_EDGEs, once
    /// each way: the shells are closed and consistently oriented.
    bool closedShells(const std::string& file) {
        static const std::regex edgeCurve(R"(#(\d+)=EDGE_CURVE\()");
        static const std::regex oriented(R"(=ORIENTED_EDGE\('',\*,\*,#(\d+),\.(T|F)\.\))");
        std::map<std::string, std::pair<int, int>> uses;
        for (auto it = std::sregex_iterator(file.begin(), file.end(), edgeCurve); it != std::sregex_iterator(); ++it) {
            uses[(*it)[1].str()] = {0, 0};
        }
        for (auto it = std::sregex_iterator(file.begin(), file.end(), oriented); it != std::sregex_iterator(); ++it) {
            auto& [forward, backward] = uses[(*it)[1].str()];
            ((*it)[2].str() == "T" ? forward : backward) += 1;
        }
        return !uses.empty() && std::ranges::all_of(uses, [](const auto& use) { return use.second == std::pair{1, 1}; });
    }

    /// The least and greatest of each coordinate of every CARTESIAN_POINT.
    struct Extent {
        std::array<double, 3> low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        std::array<double, 3> high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    };

    Extent extentOf(const std::string& file) {
        static const std::regex point(R"(CARTESIAN_POINT\('',\(([^,]+),([^,]+),([^)]+)\)\))");
        Extent out;
        for (auto it = std::sregex_iterator(file.begin(), file.end(), point); it != std::sregex_iterator(); ++it) {
            for (std::size_t i = 0; i < 3; ++i) {
                const double v = std::stod((*it)[i + 1].str());
                out.low[i] = std::min(out.low[i], v);
                out.high[i] = std::max(out.high[i], v);
            }
        }
        return out;
    }

    bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

    /// A two-layer board 40 × 20 mm, 1.5 mm of core between 0.05 mm foils, a
    /// red front mask: a track, a via, and a footprint with an SMD pad and a
    /// plated through-hole pad.
    kicad::Board stepBoard() {
        auto parsed = kicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (13 \"F.Paste\" user)\n"
            "    (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Mask\" (type \"Top Solder Mask\") (color \"Red\"))\n"
            "      (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05)))\n"
            "    (pad_to_mask_clearance 0.05))\n"
            "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "  (segment (start 5 5) (end 15 5) (width 0.25) (layer \"F.Cu\") (net \"VCC\"))\n"
            "  (via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
            "    (pad \"1\" smd rect (at 0 0) (size 1 2) (layers \"F.Cu\" \"F.Paste\" \"F.Mask\") (net \"GND\"))\n"
            "    (pad \"2\" thru_hole circle (at 3 0) (size 1.5 1.5) (drill 0.8) (layers \"*.Cu\" \"*.Mask\") (net \"GND\"))))\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return kicad::Board{};
        }
        return std::move(*parsed);
    }

    kicad::board::StepOptions stepOptions() {
        kicad::board::StepOptions options;
        options.name = "board";
        options.creationDate = std::chrono::system_clock::time_point{};
        return options;
    }

    kicad::board::StepOptions everything() {
        auto options = stepOptions();
        options.tracks = options.pads = options.zones = options.innerCopper = true;
        options.silkscreen = options.solderMask = options.copperFinish = options.solder = true;
        options.cutViasInBody = true;
        return options;
    }

    // --- a PNG, written by hand: stored (uncompressed) deflate blocks -------------

    std::uint32_t crc32(const std::string& data) {
        std::uint32_t crc = 0xFFFFFFFFu;
        for (const char c : data) {
            crc ^= static_cast<unsigned char>(c);
            for (int k = 0; k < 8; ++k) {
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
        }
        return ~crc;
    }

    std::string bigEndian(std::uint32_t v) {
        return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)};
    }

    std::string chunk(const std::string& type, const std::string& data) {
        return bigEndian(static_cast<std::uint32_t>(data.size())) + type + data + bigEndian(crc32(type + data));
    }

    /// An 8-bit RGB PNG of one row of `pixels`, declaring no colour space.
    void writePng(const fs::path& path, const std::vector<std::array<std::uint8_t, 3>>& pixels) {
        std::string raw(1, '\0');  // filter: none
        for (const auto& p : pixels) {
            raw += {static_cast<char>(p[0]), static_cast<char>(p[1]), static_cast<char>(p[2])};
        }
        std::uint32_t a = 1;
        std::uint32_t b = 0;
        for (const char c : raw) {
            a = (a + static_cast<unsigned char>(c)) % 65521u;
            b = (b + a) % 65521u;
        }
        const auto size = static_cast<std::uint16_t>(raw.size());
        std::string deflate = "\x78\x01";
        deflate += '\x01';
        deflate += {static_cast<char>(size & 0xFF), static_cast<char>(size >> 8), static_cast<char>(~size & 0xFF), static_cast<char>((~size >> 8) & 0xFF)};
        deflate += raw + bigEndian((b << 16) | a);
        const std::string header = bigEndian(static_cast<std::uint32_t>(pixels.size())) + bigEndian(1) + std::string("\x08\x02\x00\x00\x00", 5);
        std::ofstream out(path, std::ios::binary);
        out << std::string("\x89PNG\r\n\x1a\n", 8) << chunk("IHDR", header) << chunk("IDAT", deflate) << chunk("IEND", "");
    }

}  // namespace

// --- the writer -------------------------------------------------------------------------

TEST_CASE("step writer: reals always have a decimal point") {
    CHECK_EQ(step::real(1.0), std::string("1."));
    CHECK_EQ(step::real(0.5), std::string("0.5"));
    CHECK_EQ(step::real(-2.25), std::string("-2.25"));
    CHECK_EQ(step::real(1e-7), std::string("1.E-07"));
    CHECK_EQ(step::real(-0.0), std::string("0."));
    CHECK_EQ(step::real(1e21), std::string("1.E+21"));
}

TEST_CASE("step writer: strings are quoted and encoded") {
    CHECK_EQ(step::string("F.Cu"), std::string("'F.Cu'"));
    CHECK_EQ(step::string("it's a\\b"), std::string("'it''s a\\\\b'"));
    CHECK_EQ(step::string("5 \xC2\xB5m"), std::string("'5 \\X2\\00B5\\X0\\m'"));
    CHECK_EQ(step::string("\xF0\x9F\x99\x82"), std::string("'\\X2\\D83DDE42\\X0\\'"));
}

TEST_CASE("step writer: a square prism is a closed shell of six planar faces") {
    step::Model model;
    model.name = "box";
    step::Part part;
    part.name = "block";
    part.solids.push_back({BRep2d{{BRep2d::Loop{{kicad::geo::Line2d{{0, 0}, {2, 0}}, kicad::geo::Line2d{{2, 0}, {2, 1}},
                                                  kicad::geo::Line2d{{2, 1}, {0, 1}}, kicad::geo::Line2d{{0, 1}, {0, 0}}}}}},
                           0.0, 3.0});
    model.parts.push_back(part);
    const std::string file = step::write(model);
    CHECK(file.starts_with("ISO-10303-21;\nHEADER;\n"));
    CHECK(has(file, "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF { 1 0 10303 442 1 1 4 }'));"));
    CHECK(file.ends_with("ENDSEC;\nEND-ISO-10303-21;\n"));
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{6});
    CHECK_EQ(count(file, "=PLANE("), std::size_t{6});
    CHECK_EQ(count(file, "=VERTEX_POINT("), std::size_t{8});
    CHECK_EQ(count(file, "=EDGE_CURVE("), std::size_t{12});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK(closedShells(file));
    CHECK(has(file, "PRODUCT('block','block'"));
    CHECK(has(file, "=NEXT_ASSEMBLY_USAGE_OCCURRENCE("));
}

TEST_CASE("step writer: circles, ellipses and Béziers stay exact") {
    using namespace kicad::geo;
    step::Model model;
    step::Part part;
    part.name = "curves";
    // A disc with a round hole: two circles, each in two halves.
    BRep2d disc = Circle2d{{0, 0}, 5}.brep();
    disc.loops.push_back(Circle2d{{0, 0}, 1}.brep().loops.front().reversed());
    part.solids.push_back({disc, 0.0, 1.0});
    // Half an ellipse closed by its diameter.
    const EllipseArc2d half{{20, 0}, {4, 2}, Angled::degrees(0), Angled::degrees(0), Angled::degrees(180)};
    part.solids.push_back({BRep2d{{BRep2d::Loop{{half, Line2d{half.endPoint(), half.startPoint()}}}}}, 0.0, 1.0});
    // A Bézier closed by a line.
    const Bezier<2, double> curve{{30, 0}, {30, 5}, {35, 5}, {35, 0}};
    part.solids.push_back({BRep2d{{BRep2d::Loop{{curve, Line2d{{35, 0}, {30, 0}}}}}}, 0.0, 1.0});
    model.parts.push_back(part);
    const std::string file = step::write(model);
    CHECK_EQ(count(file, "=CIRCLE("), std::size_t{8});
    CHECK_EQ(count(file, "=CYLINDRICAL_SURFACE("), std::size_t{4});
    CHECK_EQ(count(file, "=ELLIPSE("), std::size_t{2});
    CHECK_EQ(count(file, "=B_SPLINE_CURVE_WITH_KNOTS('',3,"), std::size_t{2});
    CHECK_EQ(count(file, "=SURFACE_OF_LINEAR_EXTRUSION("), std::size_t{2});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{3});
    CHECK(closedShells(file));
}

TEST_CASE("step writer: appearance and material") {
    step::Model model;
    step::Part part;
    part.name = "core";
    part.solids.push_back({kicad::geo::Circle2d{{0, 0}, 1}.brep(), 0.0, 1.0});
    part.appearance.colour = {0.5, 0.25, 1.0};
    part.appearance.transparency = 0.1;
    part.material = "Nan Ya NP-140F";
    part.density = 1.85;
    model.parts.push_back(part);
    const std::string file = step::write(model);
    CHECK(has(file, "COLOUR_RGB('',0.5,0.25,1.)"));
    CHECK(has(file, "SURFACE_STYLE_TRANSPARENT(0.1)"));
    CHECK(has(file, "STYLED_ITEM('color',"));
    CHECK(has(file, "MATERIAL_DESIGNATION('Nan Ya NP-140F',"));
    CHECK(has(file, "PROPERTY_DEFINITION('material property','density',"));
    CHECK(has(file, "MEASURE_REPRESENTATION_ITEM('density measure',POSITIVE_RATIO_MEASURE(1.85),"));
    CHECK(has(file, "SI_UNIT($,.GRAM.)"));
    CHECK(has(file, "SI_UNIT(.CENTI.,.METRE.)"));
}

// --- the board ----------------------------------------------------------------------------

TEST_CASE("board step: by default the dielectric alone, board y turned up") {
    const kicad::Board board = stepBoard();
    kicad::Environment environment;
    const auto data = board.stepData(environment, stepOptions());
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK(has(file, "PRODUCT('dielectric 1',"));
    CHECK(!has(file, "PRODUCT('F.Cu',"));
    CHECK(has(file, "MATERIAL_DESIGNATION('FR-4',"));
    CHECK(has(file, "FILE_NAME('board','1970-01-01T00:00:00',"));
    CHECK(closedShells(file));
    const Extent extent = extentOf(file);
    CHECK(near(extent.low[0], 0.0));
    CHECK(near(extent.high[0], 40.0));
    CHECK(near(extent.low[1], -20.0));
    CHECK(near(extent.high[1], 0.0));
    CHECK(near(extent.low[2], 0.0));
    CHECK(near(extent.high[2], 1.5));
    // The pad's hole, widened by the plating, is cut exactly.
    CHECK(has(file, "CYLINDRICAL_SURFACE('',"));
    CHECK(has(file, std::format(",{})", step::real(0.4 + 0.025))));
}

TEST_CASE("board step: every part, with thickness") {
    const kicad::Board board = stepBoard();
    kicad::Environment environment;
    const auto data = board.stepData(environment, everything());
    REQUIRE_OK(data);
    const std::string file = text(*data);
    for (const char* name : {"dielectric 1", "F.Cu", "B.Cu", "Plating", "F.Mask", "B.Mask", "F.Finish", "F.Paste"}) {
        CHECK(has(file, std::format("PRODUCT('{}',", name)));
    }
    CHECK(closedShells(file));
    // Copper 0.05 above the core, the pads 0.005 more, the finish and the solder.
    const Extent extent = extentOf(file);
    CHECK(near(extent.high[2], 1.5 + 0.05 + 0.005 + 0.005 + 0.12));
    CHECK(near(extent.low[2], -0.05 - 0.02));
    // The red stackup mask, in this library's red.
    CHECK(has(file, std::format("COLOUR_RGB('',{},{},{})", step::real(170.0 / 255.0), step::real(30.0 / 255.0), step::real(30.0 / 255.0))));
    CHECK(has(file, "MATERIAL_DESIGNATION('Copper',"));
    CHECK(has(file, "MATERIAL_DESIGNATION('Solder mask',"));
}

TEST_CASE("board step: the stylesheet sets the mask's thickness") {
    const kicad::Board board = stepBoard();
    auto options = stepOptions();
    options.solderMask = true;
    kicad::Environment environment;
    auto data = board.stepData(environment, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.02));
    environment.stylesheet.materials.maskFront.thickness = 0.05;
    data = board.stepData(environment, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.05));
    CHECK(closedShells(text(*data)));
    environment.stylesheet.materials.maskFront.thickness = 0.0;
    CHECK(board.stepData(environment, options).error().code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board step: the net filter and origins") {
    const kicad::Board board = stepBoard();
    kicad::Environment environment;
    auto options = stepOptions();
    options.tracks = true;
    options.netFilter = {"V?C"};
    auto data = board.stepData(environment, options);
    REQUIRE_OK(data);
    // The VCC track alone on F.Cu: no via land, so no circles there.
    std::string file = text(*data);
    CHECK(has(file, "PRODUCT('F.Cu',"));
    CHECK(!has(file, "PRODUCT('B.Cu',"));
    options.netFilter = {"vcc"};
    data = board.stepData(environment, options);
    REQUIRE_OK(data);
    CHECK(!has(text(*data), "PRODUCT('F.Cu',"));

    options = stepOptions();
    options.userOrigin = kicad::Point2d(10, 5);
    data = board.stepData(environment, options);
    REQUIRE_OK(data);
    const Extent extent = extentOf(text(*data));
    CHECK(near(extent.low[0], -10.0));
    CHECK(near(extent.high[1], 5.0));
}

TEST_CASE("board step: compressed") {
    const kicad::Board board = stepBoard();
    auto options = stepOptions();
    options.compressed = true;
    const auto data = board.stepData(kicad::Environment{}, options);
    REQUIRE_OK(data);
    REQUIRE(data->size() > 2);
    CHECK((*data)[0] == 0x1f);
    CHECK((*data)[1] == 0x8b);
}

TEST_CASE("board step: an albedo texture is taken as its mean colour") {
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_step_texture";
    fs::remove_all(directory);
    fs::create_directories(directory);
    writePng(directory / "albedo.png", {{255, 0, 0}, {0, 0, 255}});
    auto parsed = kicad::Stylesheet::parse(std::format(R"({{"version": 2, "3d": {{"substrate": {{"albedo": "{}"}}}}}})",
                                                       (directory / "albedo.png").generic_string()));
    REQUIRE_OK(parsed);
    kicad::Environment environment;
    environment.stylesheet = std::move(*parsed);
    const auto data = kicad::Board(stepBoard()).stepData(environment, stepOptions());
    REQUIRE_OK(data);
    // Half red and half blue, averaged in linear light.
    const double half = 1.055 * std::pow(0.5, 1.0 / 2.4) - 0.055;
    CHECK(has(text(*data), std::format("COLOUR_RGB('',{},0.,{})", step::real(half), step::real(half))));

    kicad::PbrAppearance missing;
    missing.albedo = kicad::TextureMap{directory / "missing.png"};
    environment.stylesheet.materials.substrate.appearance = missing;
    CHECK(!kicad::Board(stepBoard()).stepData(environment, stepOptions()));
    fs::remove_all(directory);
}

TEST_CASE("board step: exportStep names the product after the file") {
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_step_export";
    fs::remove_all(directory);
    fs::create_directories(directory);
    auto options = stepOptions();
    options.name.reset();
    REQUIRE_OK(stepBoard().exportStep(directory / "widget.step", kicad::Environment{}, options));
    std::ifstream in(directory / "widget.step", std::ios::binary);
    const std::string file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(has(file, "PRODUCT('widget','widget'"));
    fs::remove_all(directory);
}
