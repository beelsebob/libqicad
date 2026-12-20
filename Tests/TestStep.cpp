/// @file
/// Boards exported as STEP, and STEP files read.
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
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/EmbeddedData.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Step.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;
using qicad::geo::BRep2d;
namespace step = qicad::detail::step;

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

    // --- reading instances back -------------------------------------------------------
    //
    // Scanned by hand: std::regex took longer to look through a file than the
    // library did to write it.

    /// Calls `with(id, parameters)` for every instance `#id=KEYWORD(parameters);`.
    template <typename With>
    void eachInstance(std::string_view file, std::string_view keyword, With with) {
        const std::string opening = "=" + std::string(keyword) + "(";
        for (std::size_t at = file.find(opening); at != std::string_view::npos; at = file.find(opening, at + opening.size())) {
            std::size_t id = at;
            while (id > 0 && file[id - 1] >= '0' && file[id - 1] <= '9') {
                --id;
            }
            if (id == at || id == 0 || file[id - 1] != '#') {
                continue;
            }
            const std::size_t start = at + opening.size();
            bool quoted = false;
            std::size_t end = start;
            while (end < file.size() && (quoted || file[end] != ';')) {
                quoted = quoted != (file[end] == '\'');
                ++end;
            }
            if (end < file.size() && end > start && file[end - 1] == ')') {
                with(file.substr(id, at - id), file.substr(start, end - 1 - start));
            }
        }
    }

    /// What lies between the commas of `parameters` outside its strings and
    /// parentheses.
    std::vector<std::string_view> fieldsOf(std::string_view parameters) {
        std::vector<std::string_view> out;
        bool quoted = false;
        int depth = 0;
        std::size_t start = 0;
        for (std::size_t at = 0; at < parameters.size(); ++at) {
            const char c = parameters[at];
            if (c == '\'') {
                quoted = !quoted;
            } else if (!quoted && c == '(') {
                ++depth;
            } else if (!quoted && c == ')') {
                --depth;
            } else if (!quoted && depth == 0 && c == ',') {
                out.push_back(parameters.substr(start, at - start));
                start = at + 1;
            }
        }
        out.push_back(parameters.substr(start));
        return out;
    }

    /// `field` without the character at each end: a string's quotes or a
    /// list's parentheses.
    std::string_view within(std::string_view field) { return field.size() < 2 ? std::string_view() : field.substr(1, field.size() - 2); }

    /// The number of the instance `field` refers to, `#12`; or empty.
    std::string_view referenceIn(std::string_view field) { return field.starts_with('#') ? field.substr(1) : std::string_view(); }

    double realIn(std::string_view field) { return std::stod(std::string(field)); }

    /// Each unnamed CARTESIAN_POINT in three dimensions, by its number.
    std::map<std::string_view, std::array<double, 3>> pointsOf(std::string_view file) {
        std::map<std::string_view, std::array<double, 3>> out;
        eachInstance(file, "CARTESIAN_POINT", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() != 2 || fields[0] != "''") {
                return;
            }
            const auto at = fieldsOf(within(fields[1]));
            if (at.size() == 3) {
                out[id] = {realIn(at[0]), realIn(at[1]), realIn(at[2])};
            }
        });
        return out;
    }

    /// The number of the point each AXIS2_PLACEMENT_3D is at, by its number.
    std::map<std::string_view, std::string_view> placementsOf(std::string_view file) {
        std::map<std::string_view, std::string_view> out;
        eachInstance(file, "AXIS2_PLACEMENT_3D", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() > 2 && fields[0] == "''") {
                out[id] = referenceIn(fields[1]);
            }
        });
        return out;
    }

    /// Whether every EDGE_CURVE is used by exactly two ORIENTED_EDGEs, once
    /// each way: the shells are closed and consistently oriented.
    bool closedShells(const std::string& file) {
        std::map<std::string_view, std::pair<int, int>> uses;
        eachInstance(file, "EDGE_CURVE", [&](std::string_view id, std::string_view) { uses[id] = {0, 0}; });
        eachInstance(file, "ORIENTED_EDGE", [&](std::string_view, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() == 5) {
                auto& [forward, backward] = uses[referenceIn(fields[3])];
                (fields[4] == ".T." ? forward : backward) += 1;
            }
        });
        return !uses.empty() && std::ranges::all_of(uses, [](const auto& use) { return use.second == std::pair{1, 1}; });
    }

    /// The least and greatest of each coordinate of every CARTESIAN_POINT.
    struct Extent {
        std::array<double, 3> low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        std::array<double, 3> high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    };

    Extent extentOf(const std::string& file) {
        Extent out;
        for (const auto& [id, at] : pointsOf(file)) {
            for (std::size_t i = 0; i < 3; ++i) {
                out.low[i] = std::min(out.low[i], at[i]);
                out.high[i] = std::max(out.high[i], at[i]);
            }
        }
        return out;
    }

    bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

    /// The file's uncertainty, as Step.cpp declares it.
    constexpr double uncertainty = 1e-6;

    /// Each VERTEX_POINT of the file, by its number, where it is.
    std::map<std::string, std::array<double, 3>> verticesOf(const std::string& file) {
        const auto points = pointsOf(file);
        std::map<std::string, std::array<double, 3>> out;
        eachInstance(file, "VERTEX_POINT", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() == 2) {
                const auto point = points.find(referenceIn(fields[1]));
                out[std::string(id)] = point == points.end() ? std::array<double, 3>{} : point->second;
            }
        });
        return out;
    }

    /// The least distance between the two vertices of an EDGE_CURVE that has
    /// two, or the greatest double when none has.
    double shortestEdge(const std::string& file) {
        auto vertices = verticesOf(file);
        double out = std::numeric_limits<double>::max();
        eachInstance(file, "EDGE_CURVE", [&](std::string_view, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() < 3 || fields[1] == fields[2]) {
                return;
            }
            const auto& a = vertices[std::string(referenceIn(fields[1]))];
            const auto& b = vertices[std::string(referenceIn(fields[2]))];
            out = std::min(out, std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
        });
        return out;
    }

    /// How many edges the longest EDGE_LOOP of the file has.
    std::size_t longestLoop(const std::string& file) {
        std::size_t out = 0;
        eachInstance(file, "EDGE_LOOP", [&](std::string_view, std::string_view parameters) {
            out = std::max(out, static_cast<std::size_t>(std::ranges::count(parameters, '#')));
        });
        return out;
    }

    /// A CIRCLE of the file: its centre and radius.
    struct CircleAt {
        std::array<double, 3> centre{};
        double radius = 0.0;
    };

    std::vector<CircleAt> circlesOf(const std::string& file) {
        const auto points = pointsOf(file);
        const auto placements = placementsOf(file);
        std::vector<CircleAt> out;
        eachInstance(file, "CIRCLE", [&](std::string_view, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() == 3) {
                out.push_back({points.at(placements.at(referenceIn(fields[1]))), realIn(fields[2])});
            }
        });
        return out;
    }

    /// The heights, in order, of the circles of `radius` on the axis through (`x`, `y`).
    std::vector<double> levelsOf(const std::vector<CircleAt>& circles, double x, double y, double radius) {
        std::vector<double> out;
        for (const CircleAt& c : circles) {
            if (near(c.centre[0], x) && near(c.centre[1], y) && near(c.radius, radius)) {
                out.push_back(c.centre[2]);
            }
        }
        std::ranges::sort(out);
        out.erase(std::unique(out.begin(), out.end(), near), out.end());
        return out;
    }

    bool levelsAre(const std::vector<double>& levels, const std::vector<double>& expected) {
        return levels.size() == expected.size() && std::ranges::equal(levels, expected, near);
    }

    bool includes(const std::vector<double>& levels, std::initializer_list<double> wanted) {
        return std::ranges::all_of(wanted, [&](double level) { return std::ranges::any_of(levels, [&](double z) { return near(z, level); }); });
    }

    /// A two-layer board 40 × 20 mm, 1.5 mm of core between 0.05 mm foils, a
    /// red front mask: a track, a via, and a footprint with an SMD pad and a
    /// plated through-hole pad.
    qicad::Board stepBoard() {
        auto parsed = qicad::Board::parse(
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
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::board::StepOptions stepOptions() {
        qicad::board::StepOptions options;
        options.name = "board";
        options.creationDate = std::chrono::system_clock::time_point{};
        return options;
    }

    qicad::board::StepOptions everything() {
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
    part.solids.push_back({BRep2d{{BRep2d::Loop{{qicad::geo::Line2d{{0, 0}, {2, 0}}, qicad::geo::Line2d{{2, 0}, {2, 1}},
                                                  qicad::geo::Line2d{{2, 1}, {0, 1}}, qicad::geo::Line2d{{0, 1}, {0, 0}}}}}},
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
    using namespace qicad::geo;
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

TEST_CASE("step writer: no edge is shorter than the file's uncertainty") {
    using namespace qicad::geo;
    // A circle closed by a line shorter than the uncertainty: a cylinder in
    // two halves, as a whole circle is, its radius kept.
    const Arc2d nearlyRound{{0, 0}, 1, Angled::radians(0), Angled::radians(2 * std::numbers::pi - 3e-7)};
    step::Model model;
    step::Part part;
    part.name = "round";
    part.solids.push_back({BRep2d{{BRep2d::Loop{{nearlyRound, Line2d{nearlyRound.endPoint(), nearlyRound.startPoint()}}}}}, 0.0, 1.0});
    model.parts.push_back(part);
    std::string file = step::write(model);
    CHECK_EQ(count(file, "=VERTEX_POINT("), std::size_t{4});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{4});
    CHECK_EQ(count(file, "=CYLINDRICAL_SURFACE("), std::size_t{2});
    CHECK(levelsAre(levelsOf(circlesOf(file), 0, 0, 1), {0, 1}));
    CHECK_EQ(circlesOf(file).size(), std::size_t{4});
    CHECK(shortestEdge(file) >= uncertainty);
    CHECK(closedShells(file));

    // Two half circles 54 nm apart, joined at each end by a sliver the
    // plane booleans might leave: two vertices, halfway across each sliver.
    const Arc2d upper{{0, 0}, 3, Angled::degrees(0), Angled::degrees(180)};
    const Arc2d lower{{0, -5.4e-8}, 3, Angled::degrees(180), Angled::degrees(180)};
    model.parts.front().solids = {{BRep2d{{BRep2d::Loop{{upper, Line2d{upper.endPoint(), lower.startPoint()}, lower,
                                                          Line2d{lower.endPoint(), upper.startPoint()}}}}},
                                   0.0, 1.0}};
    file = step::write(model);
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{4});
    CHECK_EQ(count(file, "=CYLINDRICAL_SURFACE("), std::size_t{2});
    CHECK(shortestEdge(file) >= uncertainty);
    CHECK(closedShells(file));
    auto vertices = verticesOf(file);
    CHECK_EQ(vertices.size(), std::size_t{4});
    CHECK(std::ranges::all_of(vertices, [](const auto& v) { return near(std::abs(v.second[0]), 3.0) && std::abs(v.second[1] + 2.7e-8) < 1e-12; }));

    // A line and an arc either side of a sliver: their vertex the arc's end,
    // the line moved to it.
    const Arc2d arc{{0, 0}, 1, Angled::degrees(0), Angled::degrees(90)};
    model.parts.front().solids = {{BRep2d{{BRep2d::Loop{{arc, Line2d{arc.endPoint(), {4e-7, 1}}, Line2d{{4e-7, 1}, {0, 0}}, Line2d{{0, 0}, {1, 0}}}}}},
                                   0.0, 1.0}};
    file = step::write(model);
    CHECK(shortestEdge(file) >= uncertainty);
    CHECK(closedShells(file));
    vertices = verticesOf(file);
    CHECK_EQ(vertices.size(), std::size_t{6});
    CHECK(std::ranges::any_of(vertices, [&](const auto& v) { return v.second[0] == arc.endPoint().x() && v.second[1] == arc.endPoint().y(); }));
    CHECK(!has(file, "CARTESIAN_POINT('',(4.E-07,1.,"));

    // A speck of a loop is no solid.
    model.parts.front().solids = {{BRep2d{{BRep2d::Loop{{Line2d{{0, 0}, {5e-7, 0}}, Line2d{{5e-7, 0}, {0, 5e-7}}, Line2d{{0, 5e-7}, {0, 0}}}}}}, 0.0, 1.0}};
    CHECK_EQ(count(step::write(model), "=MANIFOLD_SOLID_BREP("), std::size_t{0});
}

namespace {

    /// The rectangle from (`x0`, `y0`) to (`x1`, `y1`), turning anticlockwise.
    BRep2d rectangle(double x0, double y0, double x1, double y1) {
        using qicad::geo::Line2d;
        return BRep2d{{BRep2d::Loop{{Line2d{{x0, y0}, {x1, y0}}, Line2d{{x1, y0}, {x1, y1}}, Line2d{{x1, y1}, {x0, y1}}, Line2d{{x0, y1}, {x0, y0}}}}}};
    }

    /// A model of one part, `prisms` fused.
    std::string fusedFile(const std::vector<step::Prism>& prisms) {
        step::Model model;
        step::Part part;
        part.name = "fused";
        part.fused = true;
        part.solids = prisms;
        model.parts.push_back(part);
        return step::write(model);
    }

}  // namespace

TEST_CASE("step writer: fused, prisms sharing area are one solid") {
    // One on another the same shape: one box.
    std::string file = fusedFile({{rectangle(0, 0, 2, 1), 0.0, 1.0}, {rectangle(0, 0, 2, 1), 1.0, 3.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{6});
    CHECK_EQ(count(file, "=VERTEX_POINT("), std::size_t{8});
    CHECK_EQ(count(file, "=EDGE_CURVE("), std::size_t{12});
    CHECK(closedShells(file));
    CHECK(near(extentOf(file).low[2], 0.0));
    CHECK(near(extentOf(file).high[2], 3.0));

    // Side by side over the same heights: one box.
    file = fusedFile({{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 0, 2, 1), 0.0, 1.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{6});
    CHECK(closedShells(file));

    // Overlapping one above the other: the uncovered parts of the top of the
    // one and the bottom of the other faces of their own.
    file = fusedFile({{rectangle(0, 0, 2, 1), 0.0, 1.0}, {rectangle(1, 0, 3, 1), 1.0, 2.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{12});
    CHECK(closedShells(file));

    // Side by side at overlapping heights.
    file = fusedFile({{rectangle(0, 0, 1, 1), 0.0, 2.0}, {rectangle(1, 0, 2, 1), 1.0, 3.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK(closedShells(file));

    // A ring under a plate, as a barrel meets the cap of a stacked via: they
    // share the ring's area.
    using qicad::geo::Circle2d;
    const BRep2d ring{{Circle2d{{0, 0}, 0.5}.brep().loops.front(), Circle2d{{0, 0}, 0.4}.brep().loops.front().reversed()}};
    file = fusedFile({{ring, 0.0, 1.0}, {rectangle(-1, -1, 1, 1), 1.0, 1.1}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK(closedShells(file));
}

TEST_CASE("step writer: fused, prisms meeting only along an edge stay apart") {
    std::string file = fusedFile({{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 0, 2, 1), 1.0, 2.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{2});
    CHECK(closedShells(file));
    // Joined elsewhere they are one solid, the edge two, one for each side.
    file = fusedFile({{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(0, 1, 3, 2), 0.0, 2.0}, {rectangle(1, 0, 3, 1), 1.0, 2.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK(closedShells(file));
}

TEST_CASE("step writer: fused, prisms touching at a point or a line are one solid only where joined elsewhere") {
    using namespace qicad::geo;
    // A manifold solid cannot hold two pieces that meet only where they have
    // no area in common: each edge of its shell bounds two faces, and its
    // faces hang together.  So these are two solids each; joined elsewhere,
    // one, the edges and vertices where they touch each one for each side.
    const step::Prism left{Circle2d{{0, 0}, 1}.brep(), 0.0, 1.0};
    const step::Prism right{Circle2d{{2, 0}, 1}.brep(), 0.0, 1.0};
    const step::Prism bridge{rectangle(0, -0.5, 2, 2), 1.0, 2.0};
    const std::vector<std::pair<std::vector<step::Prism>, std::vector<step::Prism>>> cases = {
        // Round track ends side by side, tangent: they touch along a line.
        {{left, right}, {left, right, bridge}},
        // Two boxes corner to corner at the same heights: along a line.
        {{{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 1, 2, 2), 0.0, 1.0}},
         {{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 1, 2, 2), 0.0, 1.0}, {rectangle(0, 0, 2, 2), 1.0, 2.0}}},
        // One box on another at a corner alone: at a point.
        {{{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 1, 2, 2), 1.0, 2.0}},
         {{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 1, 2, 2), 1.0, 2.0}, {rectangle(0, 1, 1, 3), 0.0, 3.0}}},
        // A disc in a plate's hole, touching its edge: along a line.
        {{{BRep2d{{rectangle(-3, -3, 3, 3).loops.front(), Circle2d{{0, 0}, 2}.brep().loops.front().reversed()}}, 0.0, 1.0},
          {Circle2d{{1, 0}, 1}.brep(), 0.0, 1.0}},
         {{BRep2d{{rectangle(-3, -3, 3, 3).loops.front(), Circle2d{{0, 0}, 2}.brep().loops.front().reversed()}}, 0.0, 1.0},
          {Circle2d{{1, 0}, 1}.brep(), 0.0, 1.0},
          {rectangle(-3, -3, 3, 3), 1.0, 1.5}}},
    };
    for (const auto& [alone, joined] : cases) {
        std::string file = fusedFile(alone);
        CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{2});
        CHECK(closedShells(file));
        file = fusedFile(joined);
        CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
        CHECK(closedShells(file));
    }
}

TEST_CASE("step writer: fused, what is narrower than the uncertainty is no part of the shell") {
    using namespace qicad::geo;
    // Copper a nanometre from copper, as a pad over a zone's clearance
    // leaves it: the booleans keep slits, spikes and knots that thin, whose
    // two sides become one where their points are made one vertex.  Each is
    // taken out of the faces and sides alike, so each piece is one solid.
    const auto polygon = [](std::vector<Point2d> points) {
        BRep2d::Loop loop;
        for (std::size_t k = 0; k < points.size(); ++k) {
            loop.edges.push_back(Line2d{points[k], points[(k + 1) % points.size()]});
        }
        return BRep2d{{loop}};
    };
    const step::Prism plate{rectangle(0, 0, 10, 10), 0.0, 1.0};
    const std::vector<std::vector<step::Prism>> cases = {
        // Boxes half a nanometre apart on a plate: the face up round them
        // has a wall that thin between them.
        {plate, {rectangle(2, 2, 5, 5), 1.0, 2.0}, {rectangle(5 + 5e-7, 2, 8, 5), 1.0, 2.0}},
        // Three boxes, two half a nanometre apart: a slit into their union.
        {plate, {rectangle(2, 2, 5, 5), 1.0, 2.0}, {rectangle(5 + 5e-7, 2, 8, 5), 1.0, 2.0}, {rectangle(2, 5, 8, 7), 1.0, 2.0}},
        // A plate's outline out 10 nm from its edge and back.
        {{polygon({{0, 0}, {5, 0}, {5, -1e-5}, {5 + 1e-7, 0}, {10, 0}, {10, 10}, {0, 10}}), 0.0, 1.0}, {rectangle(2, 2, 8, 8), 1.0, 2.0}},
        // A plate's outline back on itself by 3 nm and across, on the
        // nanometre grid, its corners a nanometre or so from each other's
        // edges, with a box on it.
        {{polygon({{0, 12}, {5.000003, 13.000002}, {5, 13.000002}, {5.000003, 13.000001}, {10, 12}, {10, 20}, {0, 20}}), 0.0, 1.0},
         {rectangle(2, 14, 8, 18), 1.0, 2.0}},
    };
    for (const auto& prisms : cases) {
        const std::string file = fusedFile(prisms);
        CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
        CHECK(closedShells(file));
        CHECK(shortestEdge(file) >= uncertainty);
    }
}

TEST_CASE("step writer: fused, circles, ellipses and Béziers stay exact") {
    using namespace qicad::geo;
    // A disc on a wider one: the cylinders' halves, and a ring between them.
    std::string file = fusedFile({{Circle2d{{0, 0}, 2}.brep(), 0.0, 1.0}, {Circle2d{{0, 0}, 1}.brep(), 1.0, 2.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{7});
    CHECK_EQ(count(file, "=CIRCLE("), std::size_t{8});
    CHECK_EQ(count(file, "=CYLINDRICAL_SURFACE("), std::size_t{4});
    CHECK(closedShells(file));
    // Half an ellipse and a Bézier, each on itself: one side face each,
    // the curves only top and bottom and where the side sweeps from.
    const EllipseArc2d half{{20, 0}, {4, 2}, Angled::degrees(0), Angled::degrees(0), Angled::degrees(180)};
    const BRep2d ellipse{{BRep2d::Loop{{half, Line2d{half.endPoint(), half.startPoint()}}}}};
    const Bezier<2, double> curve{{30, 0}, {30, 5}, {35, 5}, {35, 0}};
    const BRep2d bezier{{BRep2d::Loop{{curve, Line2d{{35, 0}, {30, 0}}}}}};
    file = fusedFile({{ellipse, 0.0, 1.0}, {ellipse, 1.0, 2.0}, {bezier, 0.0, 0.5}, {bezier, 0.5, 2.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{2});
    CHECK_EQ(count(file, "=ELLIPSE("), std::size_t{3});
    CHECK_EQ(count(file, "=B_SPLINE_CURVE_WITH_KNOTS('',3,"), std::size_t{3});
    CHECK_EQ(count(file, "=SURFACE_OF_LINEAR_EXTRUSION("), std::size_t{2});
    CHECK(closedShells(file));
}

TEST_CASE("step writer: fused, no edge is shorter than the file's uncertainty") {
    // Two boxes overlapping, the one's far side 0.7 nm past the other's:
    // where it turns back to meet the other's side, the union has an edge
    // that short, whose ends are made one vertex, leaving seven corners, not
    // eight.
    std::string file = fusedFile({{rectangle(0, 0, 10, 10), 0.0, 1.0}, {rectangle(5, 5, 15, 10 + 7e-7), 0.0, 1.0}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=VERTEX_POINT("), std::size_t{14});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{9});
    CHECK(shortestEdge(file) >= uncertainty);
    CHECK(closedShells(file));

    // Tops 0.5 nm apart are one height: one box, with no slab that thin.
    file = fusedFile({{rectangle(0, 0, 1, 1), 0.0, 1.0}, {rectangle(1, 0, 2, 1), 0.0, 1.0 + 5e-7}});
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
    CHECK_EQ(count(file, "=ADVANCED_FACE("), std::size_t{6});
    CHECK(shortestEdge(file) >= uncertainty);
    CHECK(closedShells(file));
}

TEST_CASE("step writer: fused, a corner beside the end of the next edge does not cut it") {
    using namespace qicad::geo;
    // An outline that steps down 1.9 nm and runs on 8 nm, as zone fills on
    // the nanometre grid do: the corner at the top of the step is within a
    // point's reach of the edge at its foot, but beside that edge's end, not
    // along it.  The booleans leave the foot of such a step a hair either
    // side of the corner as the last bits fall, here 0.1 nm, the two feet
    // one vertex.  On a slab whose edge reached past the corner, it was once
    // cut there, the sliver of it so cut off and the step taken out as a
    // crack, and the slab's sides no longer met those of the slab on it.
    const auto polygon = [](std::vector<Point2d> points) {
        BRep2d::Loop loop;
        for (std::size_t k = 0; k < points.size(); ++k) {
            loop.edges.push_back(Line2d{points[k], points[(k + 1) % points.size()]});
        }
        return BRep2d{{loop}};
    };
    // The corner at (0, 0), the step from it down to (x, -1.9 nm), and the
    // edge on 8 nm to the left; or the same mirrored, the edge first and the
    // step up from its end.
    const auto outline = [&](bool mirrored, double x) {
        return mirrored ? polygon({{10, -3}, {8e-6, -1.9e-6}, {x, -1.9e-6}, {0, 0}, {-10, 3}, {-10, -10}, {10, -10}})
                        : polygon({{10, 3}, {0, 0}, {x, -1.9e-6}, {-8e-6, -1.9e-6}, {-10, -3}, {-10, -10}, {10, -10}});
    };
    // The edge reaching under the corner on one slab and stopping short of
    // it on the other, each way round: one prism, its seven corners and the
    // step kept, top and bottom.
    for (const bool mirrored : {false, true}) {
        for (const double x : {-1e-7, 1e-7}) {
            const std::string file = fusedFile({{outline(mirrored, x), 0.0, 1.0}, {outline(mirrored, -x), 1.0, 2.0}});
            CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{1});
            CHECK_EQ(count(file, "=VERTEX_POINT("), std::size_t{14});
            CHECK(closedShells(file));
            CHECK(shortestEdge(file) >= uncertainty);
        }
    }
}

TEST_CASE("step writer: appearance and material") {
    step::Model model;
    step::Part part;
    part.name = "core";
    part.solids.push_back({qicad::geo::Circle2d{{0, 0}, 1}.brep(), 0.0, 1.0});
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

namespace {
    std::size_t solidsIn(const std::string& file, const std::string& name);
}  // namespace

TEST_CASE("board step: lines that do not close leave the board its shape") {
    const auto boardWith = [](const std::string& body) {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n" + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    };
    const std::string outline =
        "(gr_poly (pts (xy 0 0) (xy 20 0) (xy 20 10) (xy 10 15) (xy 0 10)) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n";
    // One that overhangs the edge, so the box round them all is not the board's.
    const std::string connector =
        "(footprint \"L:J\" (layer \"F.Cu\") (at 18 5) (fp_line (start -4.5 0) (end 4.5 0) (stroke (width 0.05) (type solid)) (layer \"Edge.Cuts\")))\n";
    const qicad::Environment environment;
    const auto wanted = boardWith(outline).stepData(environment, nullptr, stepOptions());
    const auto made = boardWith(outline + connector).stepData(environment, nullptr, stepOptions());
    REQUIRE_OK(wanted);
    REQUIRE_OK(made);
    CHECK(text(*made) == text(*wanted));
    CHECK(near(extentOf(text(*made)).high[0], 20));
    CHECK(closedShells(text(*made)));
}

TEST_CASE("board step: by default the dielectric alone, board y turned up") {
    const qicad::Board board = stepBoard();
    qicad::Environment environment;
    const auto data = board.stepData(environment, nullptr, stepOptions());
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK(has(file, "PRODUCT('Dielectric F.Cu \\X2\\2013\\X0\\ B.Cu',"));
    CHECK(has(file, "PRODUCT('PCB',"));
    CHECK(!has(file, "PRODUCT('GND',"));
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
    const qicad::Board board = stepBoard();
    qicad::Environment environment;
    auto options = everything();
    const auto data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK(has(file, "PRODUCT('Dielectric F.Cu \\X2\\2013\\X0\\ B.Cu',"));
    // Each net's copper, the via's barrel with it; each pad's finish, the
    // through-hole pad's on both sides; and the SMD pad's paste.
    const std::string component = "PCB/Components/unreferenced component/";
    for (const std::string name : {"PCB/Nets/GND/Copper", "PCB/Nets/VCC/Copper", "PCB/F.Mask/F.Mask", "PCB/B.Mask/B.Mask", "PCB/Nets/GND/Finish"}) {
        CHECK(solidsIn(file, name) > 0);
    }
    CHECK_EQ(solidsIn(file, component + "Finish/Pin 1"), std::size_t{1});
    CHECK_EQ(solidsIn(file, component + "Finish/Pin 2"), std::size_t{2});
    CHECK_EQ(solidsIn(file, component + "Paste/Pin 1"), std::size_t{1});
    CHECK(has(file, "PRODUCT('Copper 1','Copper 1',"));
    CHECK(closedShells(file));
    // Copper 0.05 above the core, the pads 0.005 more, the finish and the solder.
    const Extent extent = extentOf(file);
    CHECK(near(extent.high[2], 1.5 + 0.05 + 0.005 + 0.005 + 0.12));
    CHECK(near(extent.low[2], -0.05 - 0.02));
    // Unfused, the same nets in more pieces, as large.
    options.fuseShapes = false;
    const auto apart = board.stepData(environment, nullptr, options);
    REQUIRE_OK(apart);
    CHECK(solidsIn(text(*apart), "PCB/Nets/GND/Copper") > solidsIn(file, "PCB/Nets/GND/Copper"));
    CHECK(has(text(*apart), "PRODUCT('VCC',"));
    CHECK(closedShells(text(*apart)));
    const Extent unfused = extentOf(text(*apart));
    CHECK(std::ranges::equal(unfused.low, extent.low, near) && std::ranges::equal(unfused.high, extent.high, near));
    // The red stackup mask, in this library's red.
    CHECK(has(file, std::format("COLOUR_RGB('',{},{},{})", step::real(170.0 / 255.0), step::real(30.0 / 255.0), step::real(30.0 / 255.0))));
    CHECK(has(file, "MATERIAL_DESIGNATION('Copper',"));
    CHECK(has(file, "MATERIAL_DESIGNATION('Solder mask',"));
}

TEST_CASE("board step: through-hole solder as a washer on each pad's far side") {
    auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "Step" / "throughHole.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment;
    auto options = everything();
    options.components = false;
    options.solderThroughHole = true;
    const auto data = board->stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK(closedShells(file));
    // Each plated pad of a through-hole footprint, whatever stands in it,
    // and those of a surface-mount one sharing no number with its
    // surface-mount pads; not its thermal via, nor a mounting hole's pad.
    for (const std::string pin : {"J1/Solder/Pin 1", "J1/Solder/Pin 2", "J2/Solder/Pin 1", "J2/Solder/Pin 2", "J3/Solder/Pin 1", "J4/Solder/Pin 1",
                                  "J5/Solder/Pin 1", "J6/Solder/Pin 1"}) {
        CHECK_EQ(solidsIn(file, "PCB/Components/" + pin), std::size_t{1});
    }
    for (const std::string pin : {"U1/Solder/Pin 1", "J6/Solder/Pin 2", "H1/Solder/Pin 1"}) {
        CHECK_EQ(solidsIn(file, "PCB/Components/" + pin), std::size_t{0});
    }
    // On the back for the front's components, as thick as the stencil, and
    // on the front for the back's.
    const Extent extent = extentOf(file);
    CHECK(near(extent.low[2], -0.035 - 0.005 - 0.005 - 0.12));
    CHECK(near(extent.high[2], 1.545 + 0.005 + 0.005 + 0.12));
    // Without it, none.
    options.solderThroughHole = false;
    const auto without = board->stepData(environment, nullptr, options);
    REQUIRE_OK(without);
    CHECK_EQ(solidsIn(text(*without), "PCB/Components/J1/Solder/Pin 1"), std::size_t{0});
}

namespace {

    /// How many solids the part `name` has.
    /// The bodies (each one solid) at `path` in the assembly, the folders'
    /// names and the body's from below the root (`PCB/Nets/GND/Copper`), the
    /// body's name with or without a number after it.
    std::size_t solidsIn(const std::string& file, const std::string& path) {
        std::map<std::string_view, std::string> names;  // product -> name
        std::map<std::string_view, std::string_view> formations;  // formation -> product
        std::map<std::string_view, std::string_view> definitions;  // definition -> product
        std::map<std::string_view, std::string_view> parents;  // definition -> its folder's
        std::set<std::string, std::less<>> shapes;  // names of the solids
        eachInstance(file, "PRODUCT", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() > 1) {
                names[id] = within(fields[1]);
            }
        });
        eachInstance(file, "PRODUCT_DEFINITION_FORMATION", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() == 3) {
                formations[id] = referenceIn(fields[2]);
            }
        });
        eachInstance(file, "PRODUCT_DEFINITION", [&](std::string_view id, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() > 3 && fields[0] == "'design'") {
                definitions[id] = formations[referenceIn(fields[2])];
            }
        });
        eachInstance(file, "NEXT_ASSEMBLY_USAGE_OCCURRENCE", [&](std::string_view, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() > 4) {
                parents[referenceIn(fields[4])] = referenceIn(fields[3]);
            }
        });
        eachInstance(file, "ADVANCED_BREP_SHAPE_REPRESENTATION", [&](std::string_view, std::string_view parameters) {
            shapes.emplace(within(fieldsOf(parameters).front()));
        });
        std::size_t out = 0;
        for (const auto& [id, made] : definitions) {
            if (!shapes.contains(names[made]) || !parents.contains(id)) {
                continue;
            }
            const std::string at = names[made];
            // Without " 12" at its end, if it has it.
            std::string plain = at;
            const std::size_t digits = at.find_last_not_of("0123456789");
            if (digits != std::string::npos && digits + 1 < at.size() && at[digits] == ' ') {
                plain.resize(digits);
            }
            std::string folders;
            for (std::string_view up = parents[id]; parents.contains(up); up = parents[up]) {
                folders = names[definitions[up]] + "/" + folders;
            }
            if (folders + at == path || folders + plain == path) {
                ++out;
            }
        }
        return out;
    }

    /// A two-layer board 30 × 20 mm: an F.Cu track through a via to a B.Cu
    /// track; a track on its own; an SMD pad with a track from it; and a
    /// plated pad; and `extra`.
    qicad::Board joinedBoard(const std::string& extra = "") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
            "  (net 0 \"\") (net 1 \"A\") (net 2 \"B\")\n"
            "  (gr_rect (start 0 0) (end 30 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "  (segment (start 5 10) (end 10 10) (width 0.3) (layer \"F.Cu\") (net \"A\"))\n"
            "  (via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
            "  (segment (start 10 10) (end 10 15) (width 0.3) (layer \"B.Cu\") (net \"A\"))\n"
            "  (segment (start 12 3) (end 18 3) (width 0.3) (layer \"F.Cu\") (net \"B\"))\n"
            "  (segment (start 20 10) (end 20 15) (width 0.3) (layer \"F.Cu\") (net \"A\"))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
            "    (pad \"1\" smd rect (at 0 0) (size 1 2) (layers \"F.Cu\" \"F.Mask\") (net \"A\"))\n"
            "    (pad \"2\" thru_hole circle (at 3 0) (size 1.5 1.5) (drill 0.8) (layers \"*.Cu\" \"*.Mask\") (net \"B\")))\n  " +
            extra + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

}  // namespace

TEST_CASE("board step: each connected piece of copper is one solid") {
    qicad::Environment environment;
    auto options = everything();
    options.boardBody = false;
    auto data = joinedBoard().stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    std::string file = text(*data);
    CHECK(closedShells(file));
    // On A, the tracks, via lands and barrel, and the raised SMD pad and its
    // track; on B, the track alone, and the plated pad's lands and barrel.
    CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{2});
    CHECK_EQ(solidsIn(file, "PCB/Nets/B/Copper"), std::size_t{2});
    CHECK(has(file, "PRODUCT('Copper 1','Copper 1',"));
    // The mask over the copper and down to the board beside it is one solid
    // on each side.
    CHECK_EQ(solidsIn(file, "PCB/F.Mask/F.Mask"), std::size_t{1});
    CHECK_EQ(solidsIn(file, "PCB/B.Mask/B.Mask"), std::size_t{1});
    const Extent extent = extentOf(file);

    // Copper of another net is apart from it even where it touches.
    data = joinedBoard("(segment (start 5 8) (end 5 12) (width 0.3) (layer \"F.Cu\") (net \"B\"))").stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK_EQ(solidsIn(text(*data), "PCB/Nets/A/Copper"), std::size_t{2});
    CHECK_EQ(solidsIn(text(*data), "PCB/Nets/B/Copper"), std::size_t{3});
    CHECK(closedShells(text(*data)));

    // Without the via's barrel, the two sides of it are apart.
    options.cutViasInBody = false;
    data = joinedBoard().stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK_EQ(solidsIn(text(*data), "PCB/Nets/A/Copper"), std::size_t{3});
    CHECK(closedShells(text(*data)));

    // Unfused, the same extent in more pieces.
    options.cutViasInBody = true;
    options.fuseShapes = false;
    data = joinedBoard().stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    file = text(*data);
    CHECK(closedShells(file));
    CHECK(solidsIn(file, "PCB/Nets/A/Copper") + solidsIn(file, "PCB/Nets/B/Copper") > 4);
    CHECK(solidsIn(file, "PCB/F.Mask/F.Mask") > 1);
    const Extent apart = extentOf(file);
    CHECK(std::ranges::equal(apart.low, extent.low, near) && std::ranges::equal(apart.high, extent.high, near));
}

namespace {

    /// A four-layer board 30 × 20 mm, each inner foil sunk into 0.1 mm of
    /// prepreg on a 1.2 mm core: B.Cu from z = -0.035 to 0, In2.Cu 0.065 to
    /// 0.1, In1.Cu 1.3 to 1.335, F.Cu 1.4 to 1.435; and `items`.
    qicad::Board layeredBoard(const std::string& items) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user)\n"
            "    (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.1))\n"
            "      (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 2\" (type \"core\") (thickness 1.2))\n"
            "      (layer \"In2.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 3\" (type \"prepreg\") (thickness 0.1))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n"
            "  (net 0 \"\") (net 1 \"A\") (net 2 \"B\")\n"
            "  (gr_rect (start 0 0) (end 30 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n  " +
            items + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The copper of every layer, pads and barrels, without the body.
    qicad::board::StepOptions copperOnly() {
        auto options = stepOptions();
        options.boardBody = false;
        options.tracks = options.pads = options.zones = options.innerCopper = true;
        options.cutViasInBody = true;
        return options;
    }

}  // namespace

TEST_CASE("board step: copper on every layer is one solid through its barrels, a slot's too") {
    // A track on each layer from a through via, and a plated slot.
    const qicad::Board board = layeredBoard(
        "(segment (start 2 2) (end 6 2) (width 0.3) (layer \"F.Cu\") (net \"A\"))\n"
        "  (via (at 6 2) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
        "  (segment (start 6 2) (end 6 6) (width 0.3) (layer \"In1.Cu\") (net \"A\"))\n"
        "  (segment (start 6 2) (end 10 2) (width 0.3) (layer \"In2.Cu\") (net \"A\"))\n"
        "  (segment (start 6 2) (end 6 1) (width 0.3) (layer \"B.Cu\") (net \"A\"))\n"
        "  (footprint \"L:S\" (layer \"F.Cu\") (at 15 10)\n"
        "    (pad \"1\" thru_hole oval (at 0 0) (size 1.2 2) (drill oval 0.6 1.2) (layers \"*.Cu\" \"*.Mask\") (net \"A\")))");
    qicad::Environment environment;
    auto options = copperOnly();
    for (const bool raised : {true, false}) {
        options.extraPadThickness = raised;
        auto data = board.stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        std::string file = text(*data);
        CHECK(closedShells(file));
        // The four layers' tracks and lands and the barrel; the slot's lands
        // and barrel.
        CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{2});
        // The slot's barrel: the bore at each end, through the foils from
        // B.Cu's back face to F.Cu's front.
        CHECK(includes(levelsOf(circlesOf(file), 15, -9.7, 0.3), {-0.035, 1.435}));

        // Without the via's barrel, each layer's copper is apart.
        options.cutViasInBody = false;
        data = board.stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        file = text(*data);
        CHECK(closedShells(file));
        CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{5});
        options.cutViasInBody = true;
    }
}

TEST_CASE("board step: stacked vias meet at a solid land, one solid") {
    // A microvia from F.Cu to In1.Cu on a buried via to In2.Cu, on a
    // microvia to B.Cu: each drilled narrower than the one it meets, its
    // barrel inside the other's hole.
    const std::string stack =
        "(via micro (at 10 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"In1.Cu\") (net \"A\"))\n"
        "  (via buried (at 10 10) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"In2.Cu\") (net \"A\"))\n"
        "  (via micro (at 10 10) (size 0.3) (drill 0.1) (layers \"In2.Cu\" \"B.Cu\") (net \"A\"))\n";
    qicad::Environment environment;
    const auto exported = [&](const std::string& items, bool fused, bool filled) {
        auto options = copperOnly();
        options.fuseShapes = fused;
        options.fillAllVias = filled;
        const auto data = layeredBoard(items).stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = data ? text(*data) : std::string();
        CHECK(closedShells(file));
        return file;
    };
    std::string file = exported(stack, true, false);
    CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{1});

    // Where they meet, the land is not cut: each barrel ends at its face.
    file = exported(stack, false, false);
    std::vector<CircleAt> circles = circlesOf(file);
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.175), {0.1, 1.3}));
    // The microvias' barrels, and their holes in the outer lands.
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.075), {-0.035, 0.0, 0.065, 1.335, 1.4, 1.435}));
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.3), {0.065, 0.1, 1.3, 1.335}));

    // Filled, each bore's fill ends at the land as its barrel does, and the
    // outer foils are plated over the microvias.
    file = exported(stack, true, true);
    CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{1});
    CHECK_EQ(solidsIn(file, "PCB/Nets/A/Via Fill"), std::size_t{3});
    circles = circlesOf(file);
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.05), {0.0, 0.065, 1.335, 1.4}));
    CHECK(includes(levelsOf(circles, 10, -10, 0.15), {0.1, 1.3}));
    CHECK(!includes(levelsOf(circles, 10, -10, 0.15), {0.065}));
    CHECK(!includes(levelsOf(circles, 10, -10, 0.15), {1.335}));

    // Staggered, their holes apart, they meet through the land, holes and all.
    const std::string staggered = "(via micro (at 10 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"In1.Cu\") (net \"A\"))\n"
                                  "  (via buried (at 10.4 10) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"In2.Cu\") (net \"A\"))";
    CHECK_EQ(solidsIn(exported(staggered, true, false), "PCB/Nets/A/Copper"), std::size_t{1});
    CHECK(levelsAre(levelsOf(circlesOf(exported(staggered, false, false)), 10.4, -10, 0.175), {0.065, 0.1, 1.3, 1.335}));

    // Vias of different nets are not capped: the one stands in the other's hole.
    const std::string apart = "(via micro (at 10 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"In1.Cu\") (net \"B\"))\n"
                              "  (via buried (at 10 10) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"In2.Cu\") (net \"A\"))";
    file = exported(apart, true, false);
    CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{1});
    CHECK_EQ(solidsIn(file, "PCB/Nets/B/Copper"), std::size_t{1});
    CHECK(levelsAre(levelsOf(circlesOf(exported(apart, false, false)), 10, -10, 0.175), {0.065, 0.1, 1.3, 1.335}));
}

TEST_CASE("board step: a via ending at a foil sunk into a dielectric it does not span is cut through the foil") {
    // In1.Cu is sunk into the prepreg above it and In2.Cu into the one below;
    // a buried via between them, its holes through both foils, spans neither.
    qicad::Environment environment;
    const auto bodies = [&](const std::string& items, bool fused, bool filled) {
        auto options = copperOnly();
        options.boardBody = true;
        options.fuseShapes = fused;
        options.fillAllVias = filled;
        const auto data = layeredBoard(items).stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = data ? text(*data) : std::string();
        CHECK(closedShells(file));
        return std::array<std::size_t, 2>{solidsIn(file, "PCB/Dielectric F.Cu \\X2\\2013\\X0\\ In1.Cu"),
                                          solidsIn(file, "PCB/Dielectric In2.Cu \\X2\\2013\\X0\\ B.Cu")};
    };
    const std::string buried = "(via buried (at 10.4 10) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"In2.Cu\") (net \"A\"))";
    // Unfused, each prepreg is a slab beside its foil and one above or below
    // it, with no plug of prepreg left in the via's hole within the foil (a
    // third solid, overlapping the barrel).
    CHECK(bodies(buried, false, false) == (std::array<std::size_t, 2>{2, 2}));
    CHECK(bodies(buried, false, true) == (std::array<std::size_t, 2>{2, 2}));
    // As it is staggered from a microvia, their holes apart.
    const std::string staggered = "(via micro (at 10 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"In1.Cu\") (net \"A\"))\n  " + buried;
    CHECK(bodies(staggered, false, false) == (std::array<std::size_t, 2>{2, 2}));
    // Stacked on it, capped there: the cap's copper is cut out as the foil's is.
    const std::string stacked = "(via micro (at 10.4 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"In1.Cu\") (net \"A\"))\n  " + buried;
    CHECK(bodies(stacked, false, false) == (std::array<std::size_t, 2>{2, 2}));
    CHECK(bodies(buried, true, false) == (std::array<std::size_t, 2>{1, 1}));
    // Without cutting vias in the body, the prepreg is whole round it.
    auto options = copperOnly();
    options.boardBody = true;
    options.fuseShapes = false;
    options.cutViasInBody = false;
    const auto data = layeredBoard(buried).stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(closedShells(text(*data)));
}

TEST_CASE("board step: what a backdrill leaves of a barrel is one solid with the copper it reaches") {
    // A through via backdrilled from F.Cu through In1.Cu, with a track from it
    // on each layer: its stub joins the In2.Cu and B.Cu tracks; the F.Cu
    // track and land and the In1.Cu track and land, the barrel gone between,
    // are each a solid of their own.
    const qicad::Board board = layeredBoard(
        "(via (at 10 10) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"F.Cu\" \"In1.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"A\"))\n"
        "  (segment (start 10 10) (end 14 10) (width 0.3) (layer \"F.Cu\") (net \"A\"))\n"
        "  (segment (start 10 10) (end 10 14) (width 0.3) (layer \"In1.Cu\") (net \"A\"))\n"
        "  (segment (start 10 10) (end 6 10) (width 0.3) (layer \"In2.Cu\") (net \"A\"))\n"
        "  (segment (start 10 10) (end 10 6) (width 0.3) (layer \"B.Cu\") (net \"A\"))");
    qicad::Environment environment;
    auto options = copperOnly();
    for (const bool filled : {false, true}) {
        options.fillAllVias = filled;
        const auto data = board.stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = text(*data);
        CHECK(closedShells(file));
        CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{3});
        // The stub: up from B.Cu's back face (filled, from under its cap) to
        // 0.001 short of In1.Cu's.
        CHECK(includes(levelsOf(circlesOf(file), 10, -10, 0.15), {filled ? 0.0 : -0.035, 1.299}));
    }
}

TEST_CASE("board step: unfused, round ends touching a ring leave no edge shorter than the uncertainty") {
    // Two B.Cu arcs make a ring whose round ends touch its edges, side on,
    // with a via where they meet on the right, and a track out to x = 30,
    // which makes the plane booleans' tolerance (in proportion to the
    // layer's extent) one at which they leave slivers 54 nm long where the
    // via's land crosses the ring, in the copper and the mask over it.
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"A\") (net 2 \"B\")\n"
        "  (gr_rect (start 0 0) (end 30 30) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
        "  (arc (start 10 20) (mid 13 23) (end 16 20) (width 0.35) (layer \"B.Cu\") (net \"A\"))\n"
        "  (arc (start 10 20) (mid 13 17) (end 16 20) (width 0.35) (layer \"B.Cu\") (net \"B\"))\n"
        "  (segment (start 25 28) (end 30 28) (width 0.3) (layer \"B.Cu\") (net \"B\"))\n"
        "  (via (at 16 20) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"A\")))\n");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    auto options = everything();
    options.boardBody = false;
    options.fuseShapes = false;
    const auto data = parsed->stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK(closedShells(file));
    CHECK(shortestEdge(file) >= uncertainty);
    // B's arc and track, each a body.
    CHECK(solidsIn(file, "PCB/Nets/B/Copper") >= 2);
}

TEST_CASE("board step: the paste printed past the layer's openings by the stylesheet's margin") {
    // The 1 by 2 pad at (20, 10), its paste from the copper's face at 1.55
    // (its top face's vertices, the rest of the board lying lower).
    const qicad::Board board = stepBoard();
    auto options = stepOptions();
    options.solder = true;
    qicad::Environment environment;
    const auto paste = [&]() {
        const auto data = board.stepData(environment, nullptr, options);
        Extent out;
        if (!data) {
            test::fail(__FILE__, __LINE__, data.error().message);
            return out;
        }
        for (const auto& [number, at] : verticesOf(text(*data))) {
            if (at[2] > 1.55 + 1e-6) {
                for (std::size_t i = 0; i < 3; ++i) {
                    out.low[i] = std::min(out.low[i], at[i]);
                    out.high[i] = std::max(out.high[i], at[i]);
                }
            }
        }
        return out;
    };
    // By default as the layer has it, 0.12 thick.
    Extent extent = paste();
    CHECK(near(extent.low[0], 19.5));
    CHECK(near(extent.high[0], 20.5));
    CHECK(near(extent.low[1], -11.0));
    CHECK(near(extent.high[1], -9.0));
    CHECK(near(extent.high[2], 1.55 + 0.12));
    // Past it all round, and short of it.
    environment.stylesheet.edit().materials.pasteMargin = 0.07;
    extent = paste();
    CHECK(near(extent.low[0], 19.43));
    CHECK(near(extent.high[0], 20.57));
    CHECK(near(extent.low[1], -11.07));
    CHECK(near(extent.high[1], -8.93));
    environment.stylesheet.edit().materials.pasteMargin = -0.1;
    extent = paste();
    CHECK(near(extent.low[0], 19.6));
    CHECK(near(extent.high[1], -9.1));
}

TEST_CASE("board step: the stylesheet sets the mask's thickness") {
    const qicad::Board board = stepBoard();
    auto options = stepOptions();
    options.solderMask = true;
    qicad::Environment environment;
    auto data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.02));
    environment.stylesheet.edit().materials.maskFront.thickness = 0.05;
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.05));
    CHECK(closedShells(text(*data)));
    environment.stylesheet.edit().materials.maskFront.thickness = 0.0;
    CHECK(board.stepData(environment, nullptr, options).error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board step: the stackup sets the mask's thickness, unless the stylesheet does") {
    const auto boardWith = [](const std::string& setup) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n" +
            setup +
            "  (net 0 \"\")\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\")))\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    };
    auto options = stepOptions();
    options.solderMask = true;
    qicad::Environment environment;

    // The stackup's own thicknesses, a zero one passed over.
    const qicad::Board stacked = boardWith(
        "  (setup (stackup (layer \"F.Mask\" (type \"Top Solder Mask\") (thickness 0.03))\n"
        "      (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
        "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
        "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05))\n"
        "      (layer \"B.Mask\" (type \"Bottom Solder Mask\") (thickness 0))))\n");
    auto data = stacked.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.03));
    CHECK(near(extentOf(text(*data)).low[2], -0.05 - 0.02));
    CHECK(closedShells(text(*data)));

    // The stylesheet's, on the side it gives.
    environment.stylesheet.edit().materials.maskFront.thickness = 0.05;
    data = stacked.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.55 + 0.05));
    CHECK(near(extentOf(text(*data)).low[2], -0.05 - 0.02));

    // With no stackup stored, 0.02 mm, not the 0.01 mm the stand-in stackup's masks are
    // (which still come out of the 1.6 mm board's dielectric).  z = 0 is the dielectric's
    // back face, so the front copper's face is 1.6 less both masks and the back foil.
    environment.stylesheet.edit().materials.maskFront.thickness.reset();
    data = boardWith("").stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(near(extentOf(text(*data)).high[2], 1.6 - 2 * 0.01 - 0.035 + 0.02));
    CHECK(near(extentOf(text(*data)).low[2], -0.035 - 0.02));
}

namespace {

    /// A four-layer board 30 × 20 mm: B.Cu from -0.035 to 0, prepreg to 0.2
    /// with In2.Cu sunk into its top (0.165 to 0.2), core to 1.2, prepreg to
    /// 1.4 with In1.Cu sunk into its bottom (1.2 to 1.235), F.Cu to 1.435.
    /// `via` at (10, 10), by default a filled, tented through via backdrilled
    /// 0.5 mm from F.Cu to In2.Cu; a plated pad at (20, 10), drill 0.8,
    /// backdrilled 1 mm from B.Cu to In1.Cu with a 1.2 mm tertiary drill of
    /// F.Cu alone; and `extra`.
    qicad::Board backdrilledBoard(const std::string& via = "(via (at 10 10) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"F.Cu\" \"In2.Cu\")) "
                                                           "(layers \"F.Cu\" \"B.Cu\") (tenting (front yes) (back yes)) (filling yes) (net \"GND\"))",
                                  const std::string& extra = "") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user)\n"
            "    (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.2))\n"
            "      (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 2\" (type \"core\") (thickness 1))\n"
            "      (layer \"In2.Cu\" (type \"copper\") (thickness 0.035))\n"
            "      (layer \"dielectric 3\" (type \"prepreg\") (thickness 0.2))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n"
            "  (gr_rect (start 0 0) (end 30 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n  " +
            via +
            "\n"
            "  (footprint \"L:J\" (layer \"F.Cu\") (at 20 10)\n"
            "    (pad \"1\" thru_hole circle (at 0 0) (size 1.6 1.6) (drill 0.8) (backdrill (size 1) (layers \"B.Cu\" \"In1.Cu\"))\n"
            "      (tertiary_drill (size 1.2) (layers \"F.Cu\" \"F.Cu\")) (layers \"*.Cu\" \"*.Mask\") (net \"GND\")))\n  " +
            extra + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }


}  // namespace

TEST_CASE("board step: backdrills cut the body through their named foils") {
    const qicad::Board board = backdrilledBoard();
    qicad::Environment environment;
    auto options = stepOptions();
    options.cutViasInBody = true;
    // Unfused, each slab of the body a solid of its own, edged where it ends.
    options.fuseShapes = false;
    auto data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    std::string file = text(*data);
    CHECK(closedShells(file));
    std::vector<CircleAt> circles = circlesOf(file);
    // The via's hole, widened by the plating, up to 0.001 short of In2.Cu's
    // back face; the backdrill from there out through the front.  Each
    // dielectric is split where any backdrill's cylinder ends in it.
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.175), {0.0, 0.164}));
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.25), {0.164, 0.2, 1.2, 1.236, 1.399, 1.4}));
    // The pad's backdrill from the back to 0.001 past In1.Cu's front face, its
    // plated hole above; its tertiary drill through F.Cu and 0.001 beyond.
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.5), {0.0, 0.164, 0.2, 1.2, 1.236}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.425), {1.236, 1.399}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.6), {1.399, 1.4}));

    // Without cutViasInBody a via's hole leaves the body whole, its backdrill not.
    options.cutViasInBody = false;
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    file = text(*data);
    CHECK(closedShells(file));
    circles = circlesOf(file);
    CHECK(levelsOf(circles, 10, -10, 0.175).empty());
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.25), {0.164, 0.2, 1.2, 1.236, 1.399, 1.4}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.5), {0.0, 0.164, 0.2, 1.2, 1.236}));

    // Between two inner layers, named in either order, the cut is inside the board.
    options.cutViasInBody = true;
    const std::string inner = "(via (at 10 10) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"In2.Cu\" \"In1.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))";
    data = backdrilledBoard(inner).stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    circles = circlesOf(text(*data));
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.175), {0.0, 0.164, 1.236, 1.399, 1.4}));
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.25), {0.164, 0.2, 1.2, 1.236}));

    // A footprint's scale moves the pad, not the size of its backdrill.
    const std::string scaled = "(footprint \"L:S\" (layer \"F.Cu\") (transform (translate 5 5) (rotate 0) (scale 2 2))\n"
                               "    (pad \"1\" thru_hole circle (at 1 0) (size 1 1) (drill 0.4) (backdrill (size 1.2) (layers \"F.Cu\" \"In1.Cu\")) "
                               "(layers \"*.Cu\") (net \"GND\")))";
    data = backdrilledBoard(inner, scaled).stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    circles = circlesOf(text(*data));
    CHECK(includes(levelsOf(circles, 7, -5, 0.6), {1.199, 1.4}));
    CHECK(levelsOf(circles, 7, -5, 1.2).empty());

    // Fused, each dielectric is one solid, a hole's side one face from where
    // it starts to where it changes, whatever other holes do between.
    options.fuseShapes = true;
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    file = text(*data);
    CHECK(closedShells(file));
    CHECK_EQ(count(file, "=MANIFOLD_SOLID_BREP("), std::size_t{3});
    circles = circlesOf(file);
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.175), {0.0, 0.164}));
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.25), {0.164, 0.2, 1.2, 1.4}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.5), {0.0, 0.2, 1.2, 1.236}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.425), {1.236, 1.399}));
}

TEST_CASE("board step: backdrills take away copper, plating and fill") {
    const qicad::Board board = backdrilledBoard();
    qicad::Environment environment;
    auto options = everything();
    auto data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    std::string file = text(*data);
    for (const char* name : {"PCB/Nets/GND/Copper", "PCB/Nets/GND/Via Fill", "PCB/F.Mask/F.Mask", "PCB/B.Mask/B.Mask"}) {
        CHECK(solidsIn(file, name) > 0);
    }
    CHECK(closedShells(file));
    std::vector<CircleAt> circles = circlesOf(file);
    // The via: its bore's fill and its barrel's inside from under B.Cu's cap
    // to 0.001 short of In2.Cu's, nothing of them above; its plated hole as high.
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.15), {0.0, 0.164}));
    CHECK(near(levelsOf(circles, 10, -10, 0.175).back(), 0.164));
    // The backdrill from there up, through the copper of In2.Cu, In1.Cu and
    // F.Cu, the front mask tenting the via opened over it.
    std::vector<double> backdrill = levelsOf(circles, 10, -10, 0.25);
    REQUIRE(!backdrill.empty());
    CHECK(near(backdrill.front(), 0.164));
    CHECK(near(backdrill.back(), 1.435 + 0.02));
    CHECK(includes(backdrill, {0.165, 0.2, 1.2, 1.235, 1.4, 1.435}));
    // The via's lands are rings round it on every layer.
    CHECK(includes(levelsOf(circles, 10, -10, 0.3), {-0.035, 0.0, 0.165, 0.2, 1.2, 1.235, 1.4, 1.435}));

    // The pad: its barrel between its backdrill and its tertiary drill alone.
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.4), {1.236, 1.399}));
    CHECK(levelsAre(levelsOf(circles, 20, -10, 0.425), {1.236, 1.399}));
    const std::vector<double> back = levelsOf(circles, 20, -10, 0.5);
    REQUIRE(!back.empty());
    CHECK(near(back.back(), 1.236));
    CHECK(back.front() < -0.035);
    const std::vector<double> front = levelsOf(circles, 20, -10, 0.6);
    REQUIRE(!front.empty());
    CHECK(near(front.front(), 1.399));
    CHECK(front.back() > 1.435);

    // fillAllVias fills the via's bore and keeps its copper whole, but its
    // backdrill still cuts the copper, barrel and fill.
    options.fillAllVias = true;
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    file = text(*data);
    CHECK(closedShells(file));
    circles = circlesOf(file);
    CHECK(levelsAre(levelsOf(circles, 10, -10, 0.15), {0.0, 0.164}));
    backdrill = levelsOf(circles, 10, -10, 0.25);
    CHECK(includes(backdrill, {0.164, 0.165, 0.2, 1.2, 1.235, 1.4, 1.435, 1.455}));

    // Between two inner layers, neither face is opened.
    data = backdrilledBoard("(via (at 10 10) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"In1.Cu\" \"In2.Cu\")) (layers \"F.Cu\" \"B.Cu\") "
                            "(tenting (front yes) (back yes)) (net \"GND\"))")
               .stepData(environment, nullptr, everything());
    REQUIRE_OK(data);
    circles = circlesOf(text(*data));
    CHECK(near(levelsOf(circles, 10, -10, 0.25).back(), 1.236));
}

TEST_CASE("board step: a backdrill knocks out track copper only on its host's layers") {
    // A blind via from F.Cu to In1.Cu, backdrilled to In2.Cu: its cylinder
    // reaches In2.Cu, but a track there is no layer of the via's.
    const std::string blind = "(via blind (at 10 10) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"F.Cu\" \"In2.Cu\")) "
                              "(layers \"F.Cu\" \"In1.Cu\") (net \"GND\"))";
    auto options = stepOptions();
    options.boardBody = false;
    options.tracks = options.pads = options.innerCopper = true;
    qicad::Environment environment;
    auto data = backdrilledBoard(blind, "(segment (start 8 10) (end 12 10) (width 1) (layer \"In2.Cu\") (net \"GND\"))").stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    std::string file = text(*data);
    CHECK(closedShells(file));
    // The via's lands are cut on F.Cu and In1.Cu, the track on In2.Cu not.
    CHECK(levelsAre(levelsOf(circlesOf(file), 10, -10, 0.25), {1.2, 1.235, 1.4, 1.435}));

    // A pad there is cut, whatever its net.
    data = backdrilledBoard(blind, "(footprint \"L:P\" (layer \"F.Cu\") (at 10 10) (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"In2.Cu\")))")
               .stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    file = text(*data);
    CHECK(closedShells(file));
    CHECK(levelsAre(levelsOf(circlesOf(file), 10, -10, 0.25), {0.165, 0.2, 1.2, 1.235, 1.4, 1.435}));
}

TEST_CASE("board step: a Bézier pad's mask and finish keep the edges of its outline") {
    // A custom pad of a disc and a Bézier stroke, the sides of the stroke
    // exact offsets of the curve.  The finish is the copper where the mask
    // opens, and the mask opening is the pad's own outline, so the two share
    // every edge, which the plane booleans must not cut where they run
    // together: once, with the sides fitted with Béziers whose polylines met
    // at every corner, the finish's outline was some 1,400 pieces, and raised
    // pads, cut from it again, made it 22,000.
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"B\")\n"
        "  (gr_rect (start 0 0) (end 40 30) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
        "  (footprint \"L:Q\" (layer \"F.Cu\") (at 20 16)\n"
        "    (pad \"3\" smd custom (at -6 6) (size 1 1) (layers \"F.Cu\" \"F.Mask\") (net \"B\")\n"
        "      (primitives (gr_circle (center 0 0) (end 1.2 0) (width 0.2) (fill yes))\n"
        "        (gr_curve (pts (xy 0 0) (xy 2 2) (xy 3 -2) (xy 4 0)) (width 0.3))))))\n");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    // The edges of the pad's outline.
    std::size_t outline = 0;
    std::size_t offsets = 0;
    for (const auto& item : parsed->items()) {
        const auto copper = parsed->copperShape(item, "F.Cu", environment);
        REQUIRE_OK(copper);
        for (const auto& loop : copper->loops) {
            outline = std::max(outline, loop.edges.size());
            offsets += static_cast<std::size_t>(std::ranges::count_if(loop.edges, [](const auto& e) { return std::holds_alternative<qicad::geo::OffsetCurve2d>(e); }));
        }
    }
    REQUIRE(offsets >= 2);
    for (const bool raised : {true, false}) {
        for (const bool fused : {true, false}) {
            auto options = everything();
            options.boardBody = false;
            options.extraPadThickness = raised;
            options.fuseShapes = fused;
            const auto data = parsed->stepData(environment, nullptr, options);
            REQUIRE_OK(data);
            const std::string file = text(*data);
            const std::string variant = std::string(raised ? "raised" : "flat") + (fused ? ", fused" : ", apart");
            const auto expect = [&](bool holds, const std::string& what, int line) {
                if (!holds) {
                    test::fail(__FILE__, line, variant + ": " + what);
                }
            };
            expect(closedShells(file), "the shells are not closed", __LINE__);
            expect(has(file, "OFFSET_CURVE_3D("), "the stroke's sides are not offset curves", __LINE__);
            const std::size_t longest = longestLoop(file);
            expect(longest == outline, "the longest loop has " + std::to_string(longest) + " edges, the outline " + std::to_string(outline), __LINE__);
            expect(shortestEdge(file) >= uncertainty, "an edge is shorter than the uncertainty", __LINE__);
            if (fused) {
                // Each one solid, built whole.
                CHECK_EQ(solidsIn(file, "PCB/Nets/B/Copper"), std::size_t{1});
                CHECK_EQ(solidsIn(file, "PCB/F.Mask/F.Mask"), std::size_t{1});
                CHECK_EQ(solidsIn(file, "PCB/Components/unreferenced component/Finish/Pin 3"), std::size_t{1});
            }
        }
    }
}

TEST_CASE("board step: offset sides are written over the stretch of their curve they run along") {
    using qicad::Vector2d;
    // Strokes whose sides cross themselves: along a Bézier looping round
    // across itself, and along arcs round the tight ends of ellipses, where
    // the inner sides fold and are trimmed where they cross back.  Over the
    // whole curve, a side ending there would end where its offset passes
    // twice, and a reader finding the end's place on the curve could take
    // the other pass, as FreeCAD did, leaving the solid's side a wire that
    // crosses itself.  So each is offset from the stretch it runs along: a
    // Bézier cut there exactly, an ellipse trimmed there by its parameter,
    // its first semi-axis its longer, as readers may take it, even when
    // the board gives the longer as its minor radius.
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260508)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
        "  (gr_rect (start 0 0) (end 60 40) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
        "  (gr_curve (pts (xy 5 12) (xy 25 20) (xy 5 20) (xy 20 12)) (stroke (width 0.6) (type solid)) (layer \"F.Cu\"))\n"
        "  (gr_ellipse_arc (center 35 10) (major_radius 6) (minor_radius 1.5) (rotation_angle -10) (start_angle 300) (end_angle 60)\n"
        "    (stroke (width 1.2) (type solid)) (layer \"F.Cu\"))\n"
        "  (gr_ellipse_arc (center 45 28) (major_radius 1.5) (minor_radius 6) (rotation_angle 20) (start_angle 30) (end_angle 150)\n"
        "    (stroke (width 1.2) (type solid)) (layer \"F.Cu\")))\n");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    for (const bool fused : {false, true}) {
        auto options = everything();
        options.boardBody = false;
        options.fuseShapes = fused;
        const auto data = parsed->stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = text(*data);
        CHECK(closedShells(file));
        CHECK(shortestEdge(file) >= uncertainty);
        std::map<std::string, std::string> kinds;
        const std::regex entity(R"(#(\d+)=([A-Z_0-9]+)\()");
        for (auto it = std::sregex_iterator(file.begin(), file.end(), entity); it != std::sregex_iterator(); ++it) {
            kinds[(*it)[1].str()] = (*it)[2].str();
        }
        // Each offset from a Bézier's stretch or a trimmed ellipse, never a whole one.
        std::set<std::string> bases;
        const std::regex offset(R"(OFFSET_CURVE_3D\('',#(\d+),)");
        for (auto it = std::sregex_iterator(file.begin(), file.end(), offset); it != std::sregex_iterator(); ++it) {
            bases.insert(kinds[(*it)[1].str()]);
        }
        CHECK((bases == std::set<std::string>{"B_SPLINE_CURVE_WITH_KNOTS", "TRIMMED_CURVE"}));
        // Trimmed by parameter, less than a turn and the first before the last.
        const std::regex trimmed(R"(TRIMMED_CURVE\('',#\d+,\(PARAMETER_VALUE\(([^)]+)\)\),\(PARAMETER_VALUE\(([^)]+)\)\),\.T\.,\.PARAMETER\.\))");
        std::size_t trims = 0;
        for (auto it = std::sregex_iterator(file.begin(), file.end(), trimmed); it != std::sregex_iterator(); ++it, ++trims) {
            const double first = std::stod((*it)[1].str());
            const double last = std::stod((*it)[2].str());
            CHECK(first < last);
            CHECK(last - first <= 2 * std::numbers::pi);
        }
        CHECK(trims > 0);
        CHECK_EQ(trims, count(file, "TRIMMED_CURVE("));
        // Every ellipse's first semi-axis its longer.
        const std::regex ellipse(R"(ELLIPSE\('',#\d+,([^,]+),([^)]+)\))");
        std::size_t ellipses = 0;
        for (auto it = std::sregex_iterator(file.begin(), file.end(), ellipse); it != std::sregex_iterator(); ++it, ++ellipses) {
            CHECK(std::stod((*it)[1].str()) >= std::stod((*it)[2].str()));
        }
        CHECK(ellipses > 0);
        // Each offset's ends are its edge's vertices: the offset at the ends
        // of its basis, its distance toward the axis up turned to the way
        // the basis runs (left of it, seen from above), as FreeCAD reads it.
        std::map<std::size_t, std::string> instances;
        {
            const std::regex instance(R"(#(\d+)=([^;]*);)");
            for (auto it = std::sregex_iterator(file.begin(), file.end(), instance); it != std::sregex_iterator(); ++it) {
                instances[std::stoul((*it)[1].str())] = (*it)[2].str();
            }
        }
        const auto references = [](const std::string& text) {
            std::vector<std::size_t> out;
            const std::regex reference(R"(#(\d+))");
            for (auto it = std::sregex_iterator(text.begin(), text.end(), reference); it != std::sregex_iterator(); ++it) {
                out.push_back(std::stoul((*it)[1].str()));
            }
            return out;
        };
        // A CARTESIAN_POINT's or a DIRECTION's x and y.
        const auto planar = [&](std::size_t id) {
            std::smatch m;
            const std::string& text = instances[id];
            if (!std::regex_search(text, m, std::regex(R"(\('',\(([^,]+),([^,]+),([^)]+)\)\))"))) {
                test::fail(__FILE__, __LINE__, "#" + std::to_string(id) + " is not a point or a direction");
                return Vector2d{};
            }
            return Vector2d{std::stod(m[1].str()), std::stod(m[2].str())};
        };
        std::size_t offsets = 0;
        for (const auto& [id, text] : instances) {
            if (!text.starts_with("EDGE_CURVE(")) {
                continue;
            }
            const std::vector<std::size_t> ends = references(text);
            const std::string& curve = instances[ends[2]];
            std::smatch m;
            if (!std::regex_search(curve, m, std::regex(R"(^OFFSET_CURVE_3D\('',#(\d+),([^,]+),)"))) {
                continue;
            }
            ++offsets;
            const double distance = std::stod(m[2].str());
            const std::string& basis = instances[std::stoul(m[1].str())];
            // The basis's point and way at its first and last parameters.
            std::array<std::pair<Vector2d, Vector2d>, 2> at;
            if (basis.starts_with("B_SPLINE_CURVE_WITH_KNOTS(")) {
                const std::vector<std::size_t> points = references(basis);
                REQUIRE(points.size() == 4);
                const Vector2d p[] = {planar(points[0]), planar(points[1]), planar(points[2]), planar(points[3])};
                at = {std::pair{p[0], p[1] - p[0]}, std::pair{p[3], p[3] - p[2]}};
            } else {
                REQUIRE(std::regex_search(basis, m, std::regex(R"(^TRIMMED_CURVE\('',#(\d+),\(PARAMETER_VALUE\(([^)]+)\)\),\(PARAMETER_VALUE\(([^)]+)\)\))")));
                const double first = std::stod(m[2].str());
                const double last = std::stod(m[3].str());
                const std::string& conic = instances[std::stoul(m[1].str())];
                double a = 0.0;
                double b = 0.0;
                if (std::regex_search(conic, m, std::regex(R"(^ELLIPSE\('',#\d+,([^,]+),([^)]+)\))"))) {
                    a = std::stod(m[1].str());
                    b = std::stod(m[2].str());
                } else {
                    REQUIRE(std::regex_search(conic, m, std::regex(R"(^CIRCLE\('',#\d+,([^)]+)\))")));
                    a = b = std::stod(m[1].str());
                }
                const std::vector<std::size_t> placement = references(instances[references(conic)[0]]);
                const Vector2d centre = planar(placement[0]);
                const Vector2d x = planar(placement[2]);
                const Vector2d y{-x.y(), x.x()};
                const auto onConic = [&](double angle) {
                    return std::pair{centre + x * (a * std::cos(angle)) + y * (b * std::sin(angle)), x * (-a * std::sin(angle)) + y * (b * std::cos(angle))};
                };
                at = {onConic(first), onConic(last)};
            }
            const auto offsetAt = [&](const std::pair<Vector2d, Vector2d>& place) {
                const Vector2d way = place.second * (1.0 / place.second.magnitude());
                return place.first + Vector2d{-way.y(), way.x()} * distance;
            };
            const bool forward = text.ends_with(".T.)");
            const Vector2d start = planar(references(instances[ends[0]])[0]);
            const Vector2d end = planar(references(instances[ends[1]])[0]);
            CHECK((offsetAt(at[forward ? 0 : 1]) - start).magnitude() < 1e-9);
            CHECK((offsetAt(at[forward ? 1 : 0]) - end).magnitude() < 1e-9);
        }
        CHECK(offsets > 0);
    }
}

TEST_CASE("board step: an offset never runs from where its Bézier stops") {
    using qicad::Vector2d;
    // Corners drawn with a handle on one side only: a Bézier with its first
    // control point on its start, and one with its second on its end.  Its
    // tangent vanishes there, so an offset's normal there is undefined and
    // FreeCAD dropped the solid; a 10 nm line stands in for the offset's
    // end instead, and no offset's basis has a control point on its end.
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260508)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
        "  (gr_rect (start 0 0) (end 40 30) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
        "  (gr_curve (pts (xy 5 5) (xy 5 5) (xy 8 12) (xy 14 10)) (stroke (width 0.3) (type solid)) (layer \"F.Cu\"))\n"
        "  (gr_curve (pts (xy 20 20) (xy 26 22) (xy 29 15) (xy 29 15)) (stroke (width 0.3) (type solid)) (layer \"F.Cu\")))\n");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    for (const bool fused : {false, true}) {
        auto options = everything();
        options.boardBody = false;
        options.fuseShapes = fused;
        const auto data = parsed->stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = text(*data);
        CHECK(closedShells(file));
        CHECK(shortestEdge(file) >= uncertainty);
        std::map<std::size_t, std::string> instances;
        const std::regex instance(R"(#(\d+)=([^;]*);)");
        for (auto it = std::sregex_iterator(file.begin(), file.end(), instance); it != std::sregex_iterator(); ++it) {
            instances[std::stoul((*it)[1].str())] = (*it)[2].str();
        }
        const auto planar = [&](const std::string& id) {
            std::smatch m;
            REQUIRE(std::regex_search(instances[std::stoul(id)], m, std::regex(R"(\('',\(([^,]+),([^,]+),([^)]+)\)\))")));
            return Vector2d{std::stod(m[1].str()), std::stod(m[2].str())};
        };
        std::size_t offsets = 0;
        for (const auto& [id, entity] : instances) {
            std::smatch m;
            if (!std::regex_search(entity, m, std::regex(R"(^OFFSET_CURVE_3D\('',#(\d+),)"))) {
                continue;
            }
            const std::string& basis = instances[std::stoul(m[1].str())];
            if (!std::regex_search(basis, m, std::regex(R"(^B_SPLINE_CURVE_WITH_KNOTS\('',3,\(#(\d+),#(\d+),#(\d+),#(\d+)\))"))) {
                continue;
            }
            ++offsets;
            CHECK(planar(m[1].str()) != planar(m[2].str()));
            CHECK(planar(m[3].str()) != planar(m[4].str()));
        }
        CHECK(offsets > 0);
    }
}

TEST_CASE("board step: the net filter and origins") {
    const qicad::Board board = stepBoard();
    qicad::Environment environment;
    auto options = stepOptions();
    options.tracks = true;
    options.fuseShapes = false;
    options.netFilter = {"V?C"};
    auto data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    // The VCC track alone on F.Cu: no via land, so no circles there.
    std::string file = text(*data);
    CHECK(has(file, "PRODUCT('VCC',"));
    CHECK(!has(file, "PRODUCT('GND"));
    options.netFilter = {"vcc"};
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    CHECK(!has(text(*data), "PRODUCT('VCC',"));

    options = stepOptions();
    options.userOrigin = qicad::Point2d(10, 5);
    data = board.stepData(environment, nullptr, options);
    REQUIRE_OK(data);
    const Extent extent = extentOf(text(*data));
    CHECK(near(extent.low[0], -10.0));
    CHECK(near(extent.high[1], 5.0));
}

TEST_CASE("board step: compressed") {
    const qicad::Board board = stepBoard();
    auto options = stepOptions();
    options.compressed = true;
    const auto data = board.stepData(qicad::Environment{}, nullptr, options);
    REQUIRE_OK(data);
    REQUIRE(data->size() > 2);
    CHECK((*data)[0] == 0x1f);
    CHECK((*data)[1] == 0x8b);
}

TEST_CASE("board step: an albedo texture is taken as its mean colour") {
    const fs::path directory = fs::temp_directory_path() / "qicad_step_texture";
    fs::remove_all(directory);
    fs::create_directories(directory);
    writePng(directory / "albedo.png", {{255, 0, 0}, {0, 0, 255}});
    auto parsed = qicad::Stylesheet::parse(std::format(R"({{"version": 2, "3d": {{"substrate": {{"albedo": "{}"}}}}}})",
                                                       (directory / "albedo.png").generic_string()));
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    environment.stylesheet = std::move(*parsed);
    const auto data = qicad::Board(stepBoard()).stepData(environment, nullptr, stepOptions());
    REQUIRE_OK(data);
    // Half red and half blue, averaged in linear light.
    const double half = 1.055 * std::pow(0.5, 1.0 / 2.4) - 0.055;
    CHECK(has(text(*data), std::format("COLOUR_RGB('',{},0.,{})", step::real(half), step::real(half))));

    qicad::PbrAppearance missing;
    missing.albedo = qicad::TextureMap{directory / "missing.png"};
    environment.stylesheet.edit().materials.substrate.appearance = missing;
    CHECK(!qicad::Board(stepBoard()).stepData(environment, nullptr, stepOptions()));
    fs::remove_all(directory);
}

TEST_CASE("board step: exportStep names the product after the file") {
    const fs::path directory = fs::temp_directory_path() / "qicad_step_export";
    fs::remove_all(directory);
    fs::create_directories(directory);
    auto options = stepOptions();
    options.name.reset();
    REQUIRE_OK(stepBoard().exportStep(directory / "widget.step", qicad::Environment{}, nullptr, options));
    std::ifstream in(directory / "widget.step", std::ios::binary);
    const std::string file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    in.close();
    CHECK(has(file, "PRODUCT('widget','widget'"));
    fs::remove_all(directory);
}

// --- footprints' models ---------------------------------------------------------------------

namespace {

    const std::string millimetres = "#12=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
    const std::string inches =
        "#12=(CONVERSION_BASED_UNIT('INCH',#17)LENGTH_UNIT()NAMED_UNIT(#19));\n"
        "#17=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(25.4),#18);\n"
        "#18=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n"
        "#19=DIMENSIONAL_EXPONENTS(1.,0.,0.,0.,0.,0.,0.);\n";

    /// A STEP file written by hand: a tetrahedron with corners at the origin
    /// and one unit along each axis, red, in `units`.
    std::string tetrahedron(const std::string& units = millimetres) {
        return "ISO-10303-21;\n"
               "HEADER;\n"
               "/* a tetrahedron, by hand */\n"
               "FILE_DESCRIPTION(('tetrahedron'),'2;1');\n"
               "FILE_NAME('tetra.step','2026-01-01T00:00:00',(''),(''),'hand','hand','');\n"
               "FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));\n"
               "ENDSEC;\n"
               "DATA;\n"
               "#1=APPLICATION_CONTEXT('automotive design');\n"
               "#2=APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000,#1);\n"
               "#3=PRODUCT_CONTEXT('',#1,'mechanical');\n"
               "#4=PRODUCT_DEFINITION_CONTEXT('part definition',#1,'design');\n"
               "#5 = PRODUCT ( 'TETRA' , 'Tetra''s /* not a comment */ #4' ,\n"
               "  '' , ( #3 ) ) ;\n"
               "#6=PRODUCT_DEFINITION_FORMATION('','',#5); /* a comment between instances */\n"
               "#7=PRODUCT_DEFINITION('design','',#6,#4);\n"
               "#8=PRODUCT_DEFINITION_SHAPE('','',#7);\n"
               "#9=SHAPE_DEFINITION_REPRESENTATION(#8,#10);\n"
               "#10=ADVANCED_BREP_SHAPE_REPRESENTATION('tetra',(#20,#11),#15);\n"
               "#11=AXIS2_PLACEMENT_3D('',#30,#40,#41);\n" +
               units +
               "#13=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));\n"
               "#14=(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT());\n"
               "#15=(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#16))\n"
               "  GLOBAL_UNIT_ASSIGNED_CONTEXT((#12,#13,#14))REPRESENTATION_CONTEXT('',''));\n"
               "#16=UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-07),#12,'distance_accuracy_value','');\n"
               "#20=MANIFOLD_SOLID_BREP('',#21);\n"
               "#21=CLOSED_SHELL('',(#100,#110,#120,#130));\n"
               "#30=CARTESIAN_POINT('',(0.,0.,0.));\n"
               "#31=CARTESIAN_POINT('',(1.,0.,0.));\n"
               "#32=CARTESIAN_POINT('',(0.,1.,0.));\n"
               "#33=CARTESIAN_POINT('',(0.,0.,1.));\n"
               "#34=VERTEX_POINT('',#30);\n"
               "#35=VERTEX_POINT('',#31);\n"
               "#36=VERTEX_POINT('',#32);\n"
               "#37=VERTEX_POINT('',#33);\n"
               "#40=DIRECTION('',(0.,0.,1.));\n"
               "#41=DIRECTION('',(1.,0.,0.));\n"
               "#42=DIRECTION('',(0.,1.,0.));\n"
               "#43=DIRECTION('',(-1.,1.,0.));\n"
               "#44=DIRECTION('',(-1.,0.,1.));\n"
               "#45=DIRECTION('',(0.,-1.,1.));\n"
               "#46=DIRECTION('',(0.,0.,-1.));\n"
               "#47=DIRECTION('',(0.,-1.,0.));\n"
               "#48=DIRECTION('',(-1.,0.,0.));\n"
               "#49=DIRECTION('',(1.,1.,1.));\n"
               "#50=DIRECTION('',(1.,-1.,0.));\n"
               // The edges AB, AC, AD, BC, BD and CD.
               "#60=VECTOR('',#41,1.);\n#61=LINE('',#30,#60);\n#62=EDGE_CURVE('',#34,#35,#61,.T.);\n"
               "#63=VECTOR('',#42,1.);\n#64=LINE('',#30,#63);\n#65=EDGE_CURVE('',#34,#36,#64,.T.);\n"
               "#66=VECTOR('',#40,1.);\n#67=LINE('',#30,#66);\n#68=EDGE_CURVE('',#34,#37,#67,.T.);\n"
               "#69=VECTOR('',#43,1.4142135623730951);\n#70=LINE('',#31,#69);\n#71=EDGE_CURVE('',#35,#36,#70,.T.);\n"
               "#72=VECTOR('',#44,1.4142135623730951);\n#73=LINE('',#31,#72);\n#74=EDGE_CURVE('',#35,#37,#73,.T.);\n"
               "#75=VECTOR('',#45,1.4142135623730951);\n#76=LINE('',#32,#75);\n#77=EDGE_CURVE('',#36,#37,#76,.T.);\n"
               // The faces, each loop anticlockwise seen from outside: ACB, ABD, ADC and BCD.
               "#100=ADVANCED_FACE('',(#101),#105,.T.);\n#101=FACE_OUTER_BOUND('',#102,.T.);\n#102=EDGE_LOOP('',(#103,#104,#106));\n"
               "#103=ORIENTED_EDGE('',*,*,#65,.T.);\n#104=ORIENTED_EDGE('',*,*,#71,.F.);\n#106=ORIENTED_EDGE('',*,*,#62,.F.);\n"
               "#105=PLANE('',#107);\n#107=AXIS2_PLACEMENT_3D('',#30,#46,#41);\n"
               "#110=ADVANCED_FACE('',(#111),#115,.T.);\n#111=FACE_OUTER_BOUND('',#112,.T.);\n#112=EDGE_LOOP('',(#113,#114,#116));\n"
               "#113=ORIENTED_EDGE('',*,*,#62,.T.);\n#114=ORIENTED_EDGE('',*,*,#74,.T.);\n#116=ORIENTED_EDGE('',*,*,#68,.F.);\n"
               "#115=PLANE('',#117);\n#117=AXIS2_PLACEMENT_3D('',#30,#47,#41);\n"
               "#120=ADVANCED_FACE('',(#121),#125,.T.);\n#121=FACE_OUTER_BOUND('',#122,.T.);\n#122=EDGE_LOOP('',(#123,#124,#126));\n"
               "#123=ORIENTED_EDGE('',*,*,#68,.T.);\n#124=ORIENTED_EDGE('',*,*,#77,.F.);\n#126=ORIENTED_EDGE('',*,*,#65,.F.);\n"
               "#125=PLANE('',#127);\n#127=AXIS2_PLACEMENT_3D('',#30,#48,#42);\n"
               "#130=ADVANCED_FACE('',(#131),#135,.T.);\n#131=FACE_OUTER_BOUND('',#132,.T.);\n#132=EDGE_LOOP('',(#133,#134,#136));\n"
               "#133=ORIENTED_EDGE('',*,*,#71,.T.);\n#134=ORIENTED_EDGE('',*,*,#77,.T.);\n#136=ORIENTED_EDGE('',*,*,#74,.F.);\n"
               "#135=PLANE('',#137);\n#137=AXIS2_PLACEMENT_3D('',#31,#49,#50);\n"
               // Red.
               "#200=COLOUR_RGB('',0.8,0.1,0.1);\n#201=FILL_AREA_STYLE_COLOUR('',#200);\n#202=FILL_AREA_STYLE('',(#201));\n"
               "#203=SURFACE_STYLE_FILL_AREA(#202);\n#204=SURFACE_SIDE_STYLE('',(#203));\n#205=SURFACE_STYLE_USAGE(.BOTH.,#204);\n"
               "#206=PRESENTATION_STYLE_ASSIGNMENT((#205));\n#207=STYLED_ITEM('color',(#206),#20);\n"
               "#208=MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(#207),#15);\n"
               "ENDSEC;\n"
               "END-ISO-10303-21;\n";
    }

    std::string littleEndian(std::uint32_t v, int bytes) {
        std::string out;
        for (int k = 0; k < bytes; ++k) {
            out += static_cast<char>((v >> (8 * k)) & 0xFF);
        }
        return out;
    }

    /// `bytes` gzipped in stored (uncompressed) deflate blocks.
    std::string gzipStored(const std::string& bytes) {
        std::string out("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff", 10);
        std::size_t at = 0;
        do {
            const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(bytes.size() - at, 65535));
            out += static_cast<char>(at + n == bytes.size() ? 1 : 0);
            out += littleEndian(n, 2) + littleEndian(~n & 0xFFFF, 2);
            out.append(bytes, at, n);
            at += n;
        } while (at < bytes.size());
        return out + littleEndian(crc32(bytes), 4) + littleEndian(static_cast<std::uint32_t>(bytes.size()), 4);
    }

    /// `bytes` as one Zstandard frame of raw (stored) blocks, its size recorded.
    std::string zstdStored(const std::string& bytes) {
        std::string out("\x28\xB5\x2F\xFD\xA0", 5);  // single segment, a four-byte content size
        out += littleEndian(static_cast<std::uint32_t>(bytes.size()), 4);
        std::size_t at = 0;
        do {
            const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(bytes.size() - at, 1 << 17));
            out += littleEndian((at + n == bytes.size() ? 1u : 0u) | (n << 3), 3);
            out.append(bytes, at, n);
            at += n;
        } while (at < bytes.size());
        return out;
    }

    /// `(embedded_files ...)` holding `bytes` as `name`.
    std::string embeddedFiles(const std::string& name, const std::string& bytes) {
        const std::string frame = zstdStored(bytes);
        const std::vector<unsigned char> raw(bytes.begin(), bytes.end());
        const std::vector<unsigned char> compressed(frame.begin(), frame.end());
        return std::format("(embedded_files (file (name \"{}\") (type model) (data | {} |) (checksum \"{}\")))", name,
                           qicad::detail::encodeBase64(compressed), qicad::detail::embeddedChecksum(raw));
    }

    /// A footprint `reference` at `at` on `layer` with `rest` (attributes, models, ...).
    std::string modelFootprint(const std::string& reference, const std::string& at, const std::string& rest, const std::string& layer = "F.Cu") {
        return std::format("  (footprint \"L:F\" (layer \"{}\") (at {})\n    (property \"Reference\" \"{}\" (at 0 0) (layer \"F.SilkS\"))\n    {})\n", layer,
                           at, reference, rest);
    }

    /// stepBoard()'s stackup and outline with `footprints`.
    qicad::Board modelBoard(const std::string& footprints, const std::string& extra = "") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05))))\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n" +
            footprints + extra + ")\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// A scratch directory, removed afterwards.
    struct Scratch {
        fs::path directory;
        explicit Scratch(const std::string& name) : directory(fs::absolute(fs::temp_directory_path() / ("qicad_step_" + name)).lexically_normal()) {
            fs::remove_all(directory);
            fs::create_directories(directory);
        }
        ~Scratch() { fs::remove_all(directory); }
        Scratch(const Scratch&) = delete;
        Scratch& operator=(const Scratch&) = delete;

        void write(const fs::path& name, const std::string& contents) const {
            fs::create_directories((directory / name).parent_path());
            std::ofstream(directory / name, std::ios::binary) << contents;
        }

        /// An environment whose project lies here, without the process environment.
        qicad::Environment environment() const {
            qicad::Environment out;
            out.projectPath = directory / "p.kicad_pro";
            out.useProcessEnvironment = false;
            return out;
        }
    };

    std::string unquoted(std::string_view text) {
        std::string out;
        for (std::size_t i = 1; i + 1 < text.size(); ++i) {
            out += text[i];
            if (text[i] == '\'') {
                ++i;
            }
        }
        return out;
    }

    /// Where a component is placed: its origin and its z and x axes.
    struct Placed {
        std::array<double, 3> at{};
        std::array<double, 3> axis{};
        std::array<double, 3> reference{};
    };

    /// Where each named component of `file` (not a board part) is placed,
    /// read back by following its occurrence to the placement in the
    /// assembly's representation.
    std::multimap<std::string, Placed> placedComponents(const std::string& file) {
        std::multimap<std::string, Placed> out;
        auto source = step::Source::parse(file);
        if (!source) {
            test::fail(__FILE__, __LINE__, "the file does not read back: " + source.error().message);
            return out;
        }
        const auto recordsOf = [&](std::size_t id) {
            auto parts = step::records(source->entities()[*source->indexOf(id)].text);
            return parts ? std::move(*parts) : std::vector<step::Record>{};
        };
        const auto triple = [&](std::size_t id, std::size_t list) {
            std::array<double, 3> v{};
            const auto parts = recordsOf(id);
            for (std::size_t k = 0; k < 3; ++k) {
                v[k] = std::stod(std::string(parts.front().parameters[list].items[k].text));
            }
            return v;
        };
        std::map<std::size_t, std::string> occurrences;
        std::map<std::size_t, std::size_t> shapes;  // occurrence -> its shape
        std::map<std::size_t, std::size_t> relationships;  // shape -> relationship
        for (const auto& entity : source->entities()) {
            const auto type = step::typeOf(entity.text);
            if (type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE" && recordsOf(entity.id).front().parameters[5].text != "$") {
                occurrences[entity.id] = unquoted(recordsOf(entity.id).front().parameters[5].text);
            } else if (type == "PRODUCT_DEFINITION_SHAPE") {
                shapes[recordsOf(entity.id).front().parameters[2].reference] = entity.id;
            } else if (type == "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION") {
                const auto parts = recordsOf(entity.id);
                relationships[parts.front().parameters[1].reference] = parts.front().parameters[0].reference;
            }
        }
        for (const auto& [occurrence, name] : occurrences) {
            if (name.empty()) {
                continue;
            }
            std::size_t transformation = 0;
            for (const auto& record : recordsOf(relationships[shapes[occurrence]])) {
                if (record.name == "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") {
                    transformation = record.parameters[0].reference;
                }
            }
            const std::size_t target = recordsOf(transformation).front().parameters[3].reference;
            const auto placement = recordsOf(target).front().parameters;
            out.emplace(name, Placed{triple(placement[1].reference, 1), triple(placement[2].reference, 1), triple(placement[3].reference, 1)});
        }
        return out;
    }

    bool near(const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return std::abs(a[0] - b[0]) < 1e-9 && std::abs(a[1] - b[1]) < 1e-9 && std::abs(a[2] - b[2]) < 1e-9;
    }

    std::set<std::string> namesOf(const std::multimap<std::string, Placed>& placed) {
        std::set<std::string> out;
        for (const auto& [name, where] : placed) {
            out.insert(name);
        }
        return out;
    }

    bool warned(const std::vector<qicad::board::StepWarning>& warnings, const std::string& text) {
        return std::ranges::any_of(warnings, [&](const qicad::board::StepWarning& w) { return has(w.message(), text); });
    }

}  // namespace

TEST_CASE("step source: instances, comments, strings and complex instances") {
    const auto source = step::Source::parse(tetrahedron());
    REQUIRE_OK(source);
    CHECK(source->entities().size() == 96);
    const auto product = source->indexOf(5);
    REQUIRE(product.has_value());
    // Spaces between tokens and comments go; strings stay as written.
    CHECK(source->entities()[*product].text == "PRODUCT('TETRA','Tetra''s /* not a comment */ #4','',(#3))");
    CHECK(source->entities()[*product].references.size() == 1);
    REQUIRE(source->roots().size() == 1);
    CHECK(source->roots()[0].definition == 7);
    CHECK(source->roots()[0].representation == 10);
    REQUIRE(source->contexts().size() == 1);
    CHECK(source->contexts()[0].context == 15);
    CHECK(source->contexts()[0].lengthUnit == 12);
    CHECK(source->contexts()[0].millimetres == 1.0);

    const auto inch = step::Source::parse(tetrahedron(inches));
    REQUIRE_OK(inch);
    REQUIRE(inch->contexts().size() == 1);
    CHECK(inch->contexts()[0].millimetres == 25.4);

    const auto parts = step::records("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))");
    REQUIRE_OK(parts);
    REQUIRE(parts->size() == 3);
    CHECK(parts->at(2).name == "SI_UNIT");
    CHECK(parts->at(2).parameters[0].text == ".MILLI.");

    const std::string header = "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n";
    CHECK(step::Source::parse("hello").error().message == "not an ISO 10303-21 file");
    CHECK(step::Source::parse(header + "#1=FOO(#2);\nENDSEC;\nEND-ISO-10303-21;\n").error().code == qicad::ErrorCode::InvalidSyntax);
    CHECK(step::Source::parse(header + "#1=FOO('a);\n").error().code == qicad::ErrorCode::InvalidSyntax);
    CHECK(step::Source::parse(header + "#1=FOO(1);\n#1=FOO(2);\nENDSEC;\n").error().code == qicad::ErrorCode::InvalidSyntax);
    CHECK(step::Source::parse(header + "#1=FOO(1);\nENDSEC;\nEND-ISO-10303-21;\n").error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("board step: a model is copied once and placed at each footprint") {
    const Scratch scratch("models_placed");
    scratch.write("tetra.step", tetrahedron());
    const auto board = modelBoard(
        modelFootprint("R1", "20 10", "(attr smd) (model \"tetra.step\" (offset (xyz 1 2 3)))") +
        modelFootprint("R2", "30 10 90", "(attr smd) (model \"tetra.step\" (rotate (xyz 0 0 90)))") +
        modelFootprint("R3", "10 5", "(attr smd) (model \"tetra.step\" (offset (xyz 1 2 3)))", "B.Cu"));
    std::vector<qicad::board::StepWarning> warnings;
    const auto data = board.stepData(scratch.environment(), nullptr, stepOptions(), &warnings);
    REQUIRE_OK(data);
    CHECK(warnings.empty());
    const std::string file = text(*data);
    // One copy, its colour and units with it, every reference defined, its
    // own protocol definition left out.
    CHECK(count(file, "PRODUCT('TETRA','Tetra''s /* not a comment */ #4'") == 1);
    CHECK(has(file, "COLOUR_RGB('',0.8,0.1,0.1)"));
    CHECK(count(file, "APPLICATION_PROTOCOL_DEFINITION(") == 1);
    CHECK(closedShells(file));
    const auto readBack = step::Source::parse(file);
    REQUIRE_OK(readBack);
    CHECK(readBack->roots().size() == 1);
    // The PCB folder, the dielectric in it, Components, a folder for each of
    // the three footprints, and its model in it.
    CHECK(count(file, "NEXT_ASSEMBLY_USAGE_OCCURRENCE(") == 9);
    CHECK(count(file, "','tetra','',") == 3);
    CHECK(has(file, ",'R1','',"));

    const auto placed = placedComponents(file);
    REQUIRE(placed.size() == 3);
    // On the front 0.05 mm above the copper's outer face (1.55), the offset on top.
    const Placed& r1 = placed.find("R1")->second;
    CHECK(near(r1.at, {21.0, -8.0, 1.6 + 3.0}));
    CHECK(near(r1.axis, {0.0, 0.0, 1.0}));
    CHECK(near(r1.reference, {1.0, 0.0, 0.0}));
    // The model turned back by -90° about z, the footprint by +90°.
    const Placed& r2 = placed.find("R2")->second;
    CHECK(near(r2.at, {30.0, -10.0, 1.6}));
    CHECK(near(r2.reference, {1.0, 0.0, 0.0}));
    // On the back, turned over about x below the copper (-0.05), the offset turned with it.
    const Placed& r3 = placed.find("R3")->second;
    CHECK(near(r3.at, {11.0, -7.0, -0.1 - 3.0}));
    CHECK(near(r3.axis, {0.0, 0.0, -1.0}));
    CHECK(near(r3.reference, {1.0, 0.0, 0.0}));
}

TEST_CASE("board step: a model turns about x, then y, then z, each by the negative of its angle") {
    const Scratch scratch("models_turned");
    scratch.write("tetra.step", tetrahedron());
    const auto board = modelBoard(modelFootprint("R1", "20 10", "(model \"tetra.step\" (rotate (xyz 90 0 90)))") +
                                  modelFootprint("R2", "20 10", "(model \"tetra.step\" (rotate (xyz 0 90 0)))"));
    const auto data = board.stepData(scratch.environment(), nullptr, stepOptions());
    REQUIRE_OK(data);
    const auto placed = placedComponents(text(*data));
    REQUIRE(placed.size() == 2);
    // z to y about x, then to x about z; x to -y about z.
    CHECK(near(placed.find("R1")->second.axis, {1.0, 0.0, 0.0}));
    CHECK(near(placed.find("R1")->second.reference, {0.0, -1.0, 0.0}));
    // -90° about y: z to -x, x to z.
    CHECK(near(placed.find("R2")->second.axis, {-1.0, 0.0, 0.0}));
    CHECK(near(placed.find("R2")->second.reference, {0.0, 0.0, 1.0}));
}

TEST_CASE("board step: which footprints' models are exported") {
    const Scratch scratch("models_selected");
    scratch.write("tetra.step", tetrahedron());
    const std::string model = "(model \"tetra.step\")";
    const auto board = modelBoard(modelFootprint("R1", "5 5", "(attr smd) " + model) +
                                  modelFootprint("R2", "10 5", "(attr through_hole dnp) " + model) +
                                  modelFootprint("R3", "15 5", model) +
                                  modelFootprint("R4", "20 5", "(attr smd) " + model + " (variant (name \"Lite\") (dnp yes))") +
                                  modelFootprint("R5", "25 5", "(attr smd) (model \"tetra.step\" (hide yes)) (model \"\")") +
                                  modelFootprint("R6", "30 5", "(attr smd board_only exclude_from_bom) " + model));
    const auto exported = [&](const qicad::board::StepOptions& options) {
        const auto data = board.stepData(scratch.environment(), nullptr, options);
        REQUIRE_OK(data);
        return namesOf(placedComponents(text(*data)));
    };
    using Names = std::set<std::string>;
    CHECK((exported(stepOptions()) == Names{"R1", "R2", "R3", "R4", "R6"}));
    auto options = stepOptions();
    options.includeDnp = false;
    CHECK((exported(options) == Names{"R1", "R3", "R4", "R6"}));
    options.variant = "Lite";
    CHECK((exported(options) == Names{"R1", "R3", "R6"}));
    options = stepOptions();
    options.includeUnspecified = false;
    CHECK((exported(options) == Names{"R1", "R2", "R4", "R6"}));
    options = stepOptions();
    options.componentFilter = {"R1", "R?"};
    CHECK(exported(options).size() == 5);
    options.componentFilter = {"R1", "*3"};
    CHECK((exported(options) == Names{"R1", "R3"}));
    options = stepOptions();
    options.boardOnly = true;
    CHECK(exported(options).empty());
    options = stepOptions();
    options.components = false;
    CHECK(exported(options).empty());
}

TEST_CASE("board step: a footprint with no 3D model is listed") {
    const Scratch scratch("models_missing");
    scratch.write("tetra.step", tetrahedron());
    const std::string model = "(model \"tetra.step\")";
    const auto board = modelBoard(modelFootprint("R1", "5 5", "(attr smd) " + model) + modelFootprint("R2", "10 5", "(attr smd)") +
                                  modelFootprint("R3", "15 5", "(attr smd) (model \"tetra.step\" (hide yes))") +
                                  modelFootprint("R4", "20 5", "(attr smd dnp)") + modelFootprint("R5", "25 5", "(attr smd) (model \"\")") +
                                  modelFootprint("R6", "30 5", ""));
    std::vector<qicad::board::StepWarning> warnings;
    REQUIRE_OK(board.stepData(scratch.environment(), nullptr, stepOptions(), &warnings));
    // R2 and R5 name none; R3's is hidden by choice; R4 (DNP) and R6
    // (neither SMD nor through-hole) are exported, and named none.
    std::set<std::string> listed;
    for (const auto& w : warnings) {
        CHECK(w.model.empty());
        CHECK_EQ(w.message(), w.reference + ": the footprint L:F has no 3D model");
        listed.insert(w.reference);
    }
    CHECK((listed == std::set<std::string>{"R2", "R4", "R5", "R6"}));
    // Only those the options select.
    auto options = stepOptions();
    options.includeDnp = false;
    options.includeUnspecified = false;
    warnings.clear();
    REQUIRE_OK(board.stepData(scratch.environment(), nullptr, options, &warnings));
    listed.clear();
    for (const auto& w : warnings) {
        listed.insert(w.reference);
    }
    CHECK((listed == std::set<std::string>{"R2", "R5"}));
    CHECK(warnings.front().position == qicad::Point2d(10.0, 5.0));
    // None without footprints' models.
    options.components = false;
    warnings.clear();
    REQUIRE_OK(board.stepData(scratch.environment(), nullptr, options, &warnings));
    CHECK(warnings.empty());
}

TEST_CASE("board step: where models are found") {
    const Scratch scratch("models_found");
    scratch.write("sub/tetra.step", tetrahedron());
    scratch.write("models/kicad/tetra.step", tetrahedron());
    scratch.write("L.pretty/shapes/tetra.step", tetrahedron());
    scratch.write("fp-lib-table", "(fp_lib_table (version 7) (lib (name \"L\")(type \"KiCad\")(uri \"${KIPRJMOD}/L.pretty\")(options \"\")(descr \"\")))\n");
    const auto board = modelBoard(modelFootprint("R1", "5 5", "(model \"${KICAD10_3DMODEL_DIR}/tetra.step\")") +
                                  modelFootprint("R2", "10 5", "(model \"${KICAD6_3DMODEL_DIR}/tetra.step\")") +
                                  modelFootprint("R3", "15 5", "(model \"${KIPRJMOD}/sub/tetra.step\")") +
                                  modelFootprint("R4", "20 5", "(model \"sub/tetra.step\")") +
                                  modelFootprint("R5", "25 5", "(model \"tetra.step\")") +
                                  modelFootprint("R6", "30 5", "(model \"shapes/tetra.step\")") +
                                  modelFootprint("R7", "35 5", "(model \"${NOWHERE}/missing.step\")") +
                                  modelFootprint("R8", "35 15", "(model \"${NOWHERE}/missing.step\")"));
    qicad::Environment environment = scratch.environment();
    environment.environmentVariables["KICAD10_3DMODEL_DIR"] = (scratch.directory / "models/kicad").generic_string();
    qicad::libraryTable::ResolveOptions resolving;
    resolving.variables["KIPRJMOD"] = scratch.directory.generic_string();
    auto libraries = qicad::FootprintLibraries::open(std::nullopt, scratch.directory / "fp-lib-table", resolving);
    REQUIRE_OK(libraries);
    environment.footprintLibraries = libraries->value;
    std::vector<qicad::board::StepWarning> warnings;
    const auto data = board.stepData(environment, nullptr, stepOptions(), &warnings);
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK((namesOf(placedComponents(file)) == std::set<std::string>{"R1", "R2", "R3", "R4", "R5", "R6"}));
    // R3 and R4 name the same file; the others' are copies of it in other places.
    CHECK(count(file, "PRODUCT('TETRA'") == 3);
    // A warning for each footprint whose model fails, with where it is.
    REQUIRE(warnings.size() == 2);
    CHECK(has(warnings[0].message(), "R7: the 3D model ${NOWHERE}/missing.step was not found (${NOWHERE} has no value)"));
    CHECK(warnings[0].reference == "R7");
    CHECK(near(warnings[0].position.x(), 35.0));
    CHECK(near(warnings[0].position.y(), 5.0));
    CHECK(warnings[0].model == "${NOWHERE}/missing.step");
    CHECK(warnings[1].reference == "R8");
    CHECK(near(warnings[1].position.y(), 15.0));

    // Without its library, R6's model is not found.
    environment.footprintLibraries.reset();
    warnings.clear();
    REQUIRE_OK(board.stepData(environment, nullptr, stepOptions(), &warnings));
    CHECK(warned(warnings, "R6: the 3D model shapes/tetra.step was not found"));
}

TEST_CASE("board step: models found in installed 3D model libraries") {
    const Scratch scratch("models_installed");
    scratch.write("installed/Shapes.3dshapes/tetra.step", tetrahedron());
    scratch.write("installed/Shapes.3dshapes/stand.step", tetrahedron());
    scratch.write("installed/Shapes.3dshapes/stand.wrl", "#VRML V2.0 utf8\n");
    scratch.write("models/Shapes.3dshapes/tetra.step", tetrahedron());
    const auto board = modelBoard(modelFootprint("R1", "5 5", "(model \"${KICAD10_3DMODEL_DIR}/Shapes.3dshapes/tetra.step\")") +
                                  modelFootprint("R2", "10 5", "(model \"${KICAD10_3DMODEL_DIR}/Shapes.3dshapes/stand.wrl\")") +
                                  modelFootprint("R3", "15 5", "(model \"${KICAD10_3DMODEL_DIR}/Other.3dshapes/tetra.step\")") +
                                  modelFootprint("R4", "20 5", "(model \"${KICAD10_3DMODEL_DIR}/tetra.step\")"));
    qicad::Environment environment = scratch.environment();
    std::vector<qicad::board::StepWarning> warnings;
    auto options = stepOptions();
    options.substituteModels = true;

    // Without installed libraries, and with KICAD10_3DMODEL_DIR unset, none is found.
    REQUIRE_OK(board.stepData(environment, nullptr, options, &warnings));
    CHECK(warnings.size() == 4);

    // With them, a model is found by the library its directory names; a VRML
    // one gives way to the STEP file beside it.
    environment.installedLibraries = std::make_shared<const qicad::LibraryManager>(std::vector<fs::path>{scratch.directory / "installed"});
    warnings.clear();
    auto data = board.stepData(environment, nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK((namesOf(placedComponents(text(*data))) == std::set<std::string>{"R1", "R2"}));
    REQUIRE(warnings.size() == 2);
    CHECK(warned(warnings, "R3: the 3D model ${KICAD10_3DMODEL_DIR}/Other.3dshapes/tetra.step was not found"));
    CHECK(warned(warnings, "R4: the 3D model ${KICAD10_3DMODEL_DIR}/tetra.step was not found"));

}

TEST_CASE("board step: VRML stand-ins, gzipped, embedded and IGES models") {
    const Scratch scratch("models_kinds");
    scratch.write("cube.wrl", "#VRML V2.0 utf8\n");
    scratch.write("cube.step", tetrahedron());
    scratch.write("lone.wrl", "#VRML V2.0 utf8\n");
    scratch.write("zipped.stpz", gzipStored(tetrahedron(inches)));
    scratch.write("part.igs", "IGES\n");
    scratch.write("bad.step", "not a STEP file\n");
    const auto board = modelBoard(
        modelFootprint("R1", "5 5", "(model \"cube.wrl\" (scale (xyz 0.3937 0.3937 0.3937)))") +
            modelFootprint("R2", "10 5", "(model \"zipped.stpz\")") + modelFootprint("R3", "15 5", "(model \"part.igs\")") +
            modelFootprint("R4", "20 5", "(model \"kicad-embed://inside.step\") " + embeddedFiles("inside.step", tetrahedron())) +
            modelFootprint("R5", "25 5", "(model \"kicad-embed://Board.step\")") + modelFootprint("R6", "30 5", "(model \"kicad-embed://other.step\")") +
            modelFootprint("R7", "35 5", "(model \"lone.wrl\")") + modelFootprint("R8", "35 15", "(model \"bad.step\")") +
            modelFootprint("R9", "30 15", "(model \"kicad-embed://mesh.wrl\") " + embeddedFiles("mesh.step", tetrahedron())),
        embeddedFiles("Board.step", tetrahedron()));
    auto options = stepOptions();
    options.substituteModels = false;
    std::vector<qicad::board::StepWarning> warnings;
    auto data = board.stepData(scratch.environment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK((namesOf(placedComponents(text(*data))) == std::set<std::string>{"R2", "R4", "R5"}));
    CHECK(has(text(*data), "CONVERSION_BASED_UNIT('INCH'"));
    CHECK(warned(warnings, "R1: the 3D model cube.wrl is a VRML file, which has no mechanical geometry"));
    CHECK(warned(warnings, "R3: the 3D model part.igs is an IGES file"));
    CHECK(warned(warnings, "R6: the 3D model kicad-embed://other.step is embedded in neither the footprint nor the board"));
    CHECK(warned(warnings, "R8: the 3D model bad.step cannot be read as a STEP file: not an ISO 10303-21 file"));
    CHECK(warned(warnings, "R9: the 3D model kicad-embed://mesh.wrl is embedded in neither"));

    // A stand-in takes the VRML model's place, at unit scale.
    options.substituteModels = true;
    warnings.clear();
    data = board.stepData(scratch.environment(), nullptr, options, &warnings);
    REQUIRE_OK(data);
    CHECK((namesOf(placedComponents(text(*data))) == std::set<std::string>{"R1", "R2", "R4", "R5"}));
    CHECK(!has(text(*data), "'scaled length'"));
    CHECK(warned(warnings, "R7: the 3D model lone.wrl is a VRML file and no STEP file with its basename was found"));
}

TEST_CASE("board step: an embedded VRML model's stand-in is the embedded file of its basename") {
    const Scratch scratch("models_embedded_vrml");
    // The footprint's VRML file gives way to the board's STEP file, whatever the extension's case.
    const std::string mesh = "#VRML V2.0 utf8\n";
    const auto withStandIn = modelBoard(modelFootprint("R1", "5 5", "(model \"kicad-embed://mesh.wrl\") " + embeddedFiles("mesh.wrl", mesh)),
                                        embeddedFiles("mesh.STEP", tetrahedron()));
    auto options = stepOptions();
    options.substituteModels = true;
    auto data = withStandIn.stepData(scratch.environment(), nullptr, options);
    REQUIRE_OK(data);
    CHECK((namesOf(placedComponents(text(*data))) == std::set<std::string>{"R1"}));
    // `step.gz` is a compound extension: embedded, it never matches.
    const auto compound = modelBoard(modelFootprint("R1", "5 5", "(model \"kicad-embed://mesh.wrl\") " + embeddedFiles("mesh.wrl", mesh)),
                                     embeddedFiles("mesh.step.gz", gzipStored(tetrahedron())));
    data = compound.stepData(scratch.environment(), nullptr, options);
    REQUIRE_OK(data);
    CHECK(placedComponents(text(*data)).empty());
}

TEST_CASE("board step: a uniform scale is a scaled length unit; an uneven one is refused") {
    const Scratch scratch("models_scaled");
    scratch.write("tetra.step", tetrahedron());
    scratch.write("inch.step", tetrahedron(inches));
    const auto board = modelBoard(modelFootprint("R1", "5 5", "(model \"tetra.step\" (scale (xyz 1 1 1)))") +
                                  modelFootprint("R2", "10 5", "(model \"tetra.step\" (scale (xyz 2 2 2)))") +
                                  modelFootprint("R3", "15 5", "(model \"tetra.step\" (scale (xyz 2 2 2)))") +
                                  modelFootprint("R4", "20 5", "(model \"inch.step\" (scale (xyz 2 2 2)))") +
                                  modelFootprint("R5", "25 5", "(model \"inch.step\" (scale (xyz 1 2 1)))") +
                                  modelFootprint("R6", "30 5", "(model \"inch.step\" (scale (xyz -1 -1 -1)))"));
    std::vector<qicad::board::StepWarning> warnings;
    const auto data = board.stepData(scratch.environment(), nullptr, stepOptions(), &warnings);
    REQUIRE_OK(data);
    const std::string file = text(*data);
    CHECK((namesOf(placedComponents(file)) == std::set<std::string>{"R1", "R2", "R3", "R4"}));
    // The plain copy, the doubled one (for R2 and R3) and the doubled inch one.
    CHECK(count(file, "PRODUCT('TETRA'") == 3);
    CHECK(count(file, "'scaled length'") == 2);
    CHECK(has(file, "LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(2.),"));
    CHECK(has(file, "LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(50.8),"));
    CHECK(has(file, "CONVERSION_BASED_UNIT('INCH'"));
    CHECK(warned(warnings, "R5: the 3D model inch.step is scaled unevenly"));
    CHECK(warned(warnings, "R6: the 3D model inch.step has a scale of -1, which is not positive"));
    REQUIRE_OK(step::Source::parse(file));
}

TEST_CASE("board step: a filled via is capped: the copper, finish and paste run on over it") {
    // A via in an SMD pad with paste: filled, it is plated over at both outer
    // foils, its barrel and fill stopping under them, and the finish and paste
    // on the pad have no hole; open, it cuts them all.
    const auto board = [](const std::string& filling) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (13 \"F.Paste\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05))))\n"
            "  (net 0 \"\") (net 1 \"A\")\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "  (via (at 20 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + filling + "(net \"A\"))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
            "    (property \"Reference\" \"U1\" (at 0 -3) (layer \"F.Fab\"))\n"
            "    (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\" \"F.Paste\" \"F.Mask\") (net \"A\"))))\n");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    };
    qicad::Environment environment;
    auto options = everything();
    options.boardBody = false;
    for (const bool fused : {true, false}) {
        options.fuseShapes = fused;
        auto data = board("(filling yes) ").stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        std::string file = text(*data);
        CHECK(closedShells(file));
        CHECK_EQ(solidsIn(file, "PCB/Components/U1/Finish/Pin 1"), std::size_t{1});
        CHECK_EQ(solidsIn(file, "PCB/Components/U1/Paste/Pin 1"), std::size_t{1});
        CHECK(solidsIn(file, "PCB/Nets/A/Via Fill") > 0);
        // The bore's circles end under each foil: nothing of the hole above
        // F.Cu's inner face (1.5) or below B.Cu's (0).
        std::vector<double> bore = levelsOf(circlesOf(file), 20, -10, 0.15);
        REQUIRE(!bore.empty());
        CHECK(near(bore.front(), 0.0));
        CHECK(near(bore.back(), 1.5));

        // Open, the hole goes through the copper, the finish and the paste.
        data = board("").stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        file = text(*data);
        CHECK(closedShells(file));
        bore = levelsOf(circlesOf(file), 20, -10, 0.15 + 0.025);
        REQUIRE(!bore.empty());
        CHECK(bore.back() > 1.55);
        CHECK(bore.front() < 0.0);
    }
}

TEST_CASE("board step: a copper finish is the layers it is made of") {
    // An SMD pad with paste, no mask, its finish named by the stackup.
    const auto board = [](const std::string& finish) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (13 \"F.Paste\" user) (25 \"Edge.Cuts\" user))\n"
            "  (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.05))\n"
            "      (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
            "      (layer \"B.Cu\" (type \"copper\") (thickness 0.05))" +
            (finish.empty() ? std::string() : " (copper_finish \"" + finish + "\")") +
            "))\n"
            "  (net 0 \"\") (net 1 \"A\")\n"
            "  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.05) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
            "    (property \"Reference\" \"U1\" (at 0 -3) (layer \"F.Fab\"))\n"
            "    (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\" \"F.Paste\") (net \"A\"))))\n");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    };
    qicad::Environment environment;
    auto options = everything();
    options.boardBody = false;
    options.extraPadThickness = false;
    const std::string pin = "PCB/Components/U1/Finish/Pin 1";
    const auto exported = [&](const std::string& finish) {
        const auto data = board(finish).stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = data ? text(*data) : std::string();
        CHECK(closedShells(file));
        return file;
    };

    // ENIG: nickel under gold, each a body of its own material; the paste on
    // top of them both.
    std::string file = exported("ENIG");
    CHECK_EQ(solidsIn(file, pin + " (Nickel)"), std::size_t{1});
    CHECK_EQ(solidsIn(file, pin + " (Gold)"), std::size_t{1});
    CHECK_EQ(solidsIn(file, pin), std::size_t{0});
    CHECK(has(file, "MATERIAL_DESIGNATION('Nickel',"));
    CHECK(has(file, "MATERIAL_DESIGNATION('Gold',"));
    CHECK(near(extentOf(file).high[2], 1.55 + 0.005 + 0.00008 + 0.12));

    // ENEPIG adds palladium between them.
    file = exported("ENEPIG");
    CHECK_EQ(solidsIn(file, pin + " (Palladium)"), std::size_t{1});
    CHECK(near(extentOf(file).high[2], 1.55 + 0.005 + 0.0002 + 0.00005 + 0.12));

    // HASL is one layer of solder, named for what it is.
    file = exported("HAL lead-free");
    CHECK_EQ(solidsIn(file, pin + " (Lead-free solder)"), std::size_t{1});
    CHECK(near(extentOf(file).high[2], 1.55 + 0.01 + 0.12));

    // None: no finish, the paste on the copper.
    file = exported("None");
    CHECK(!has(file, "Pin 1 ("));
    CHECK_EQ(solidsIn(file, pin), std::size_t{0});
    CHECK(near(extentOf(file).high[2], 1.55 + 0.12));

    // A finish this library does not know, or none named: the stylesheet's one
    // layer, named for it.
    file = exported("Unobtainium");
    CHECK_EQ(solidsIn(file, pin), std::size_t{1});
    CHECK(has(file, "MATERIAL_DESIGNATION('Unobtainium',"));
    CHECK(near(extentOf(file).high[2], 1.55 + 0.005 + 0.12));
    CHECK_EQ(solidsIn(exported(""), pin), std::size_t{1});

    // A stylesheet that sets the finish has it as its one layer, whatever the
    // stackup names.
    environment.stylesheet.edit().materials.copperSurface.thickness = 0.002;
    file = exported("ENIG");
    CHECK_EQ(solidsIn(file, pin), std::size_t{1});
    CHECK(near(extentOf(file).high[2], 1.55 + 0.002 + 0.12));
}

TEST_CASE("board step: counterbores cut the body, copper and surfaces from their face") {
    qicad::Environment environment;
    auto options = everything();
    options.fuseShapes = false;
    options.fillAllVias = false;
    const auto exported = [&](const std::string& machining) {
        const std::string via = "(via (at 10 10) (size 0.6) (drill 0.3) " + machining + " (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))";
        auto data = backdrilledBoard(via).stepData(environment, nullptr, options);
        REQUIRE_OK(data);
        const std::string file = data ? text(*data) : std::string();
        CHECK(closedShells(file));
        return circlesOf(file);
    };

    // 0.3 deep from the front: through F.Cu (at 0), In1.Cu (0.2525 in, as
    // the DRC measures it) and on into the core, flat at 1.435 - 0.3; past the
    // front face as a backdrill runs past an outer foil.
    std::vector<CircleAt> circles = exported("(front_post_machining counterbore (size 0.8) (depth 0.3))");
    std::vector<double> bore = levelsOf(circles, 10, -10, 0.4);
    REQUIRE(!bore.empty());
    CHECK(near(bore.front(), 1.135));
    CHECK(bore.back() > 1.435);
    CHECK(includes(bore, {1.135, 1.2, 1.4}));
    // The via's lands on F.Cu and In1.Cu are gone; In2.Cu's and B.Cu's stay.
    const std::vector<double> lands = levelsOf(circles, 10, -10, 0.3);
    CHECK(includes(lands, {-0.035, 0.0, 0.165, 0.2}));
    CHECK(!includes(lands, {1.235}));
    CHECK(!includes(lands, {1.435}));

    // 0.1 deep from the back reaches B.Cu alone.
    circles = exported("(back_post_machining counterbore (size 0.8) (depth 0.1))");
    bore = levelsOf(circles, 10, -10, 0.4);
    REQUIRE(!bore.empty());
    CHECK(near(bore.back(), 0.065));
    CHECK(bore.front() < -0.035);
    CHECK(includes(levelsOf(circles, 10, -10, 0.3), {0.165, 0.2, 1.4, 1.435}));
    CHECK(!includes(levelsOf(circles, 10, -10, 0.3), {-0.035}));

    // With no depth it cuts nothing.
    CHECK(levelsOf(exported("(front_post_machining counterbore (size 0.8))"), 10, -10, 0.4).empty());

    // Fused, the same.
    options.fuseShapes = true;
    circles = exported("(front_post_machining counterbore (size 0.8) (depth 0.3))");
    CHECK(near(levelsOf(circles, 10, -10, 0.4).front(), 1.135));
}

namespace {

    /// Each CONICAL_SURFACE of the file: where its axis passes through its
    /// placement, its radius there and its half angle in radians.
    struct ConeAt {
        std::array<double, 3> at{};
        double radius = 0.0;
        double semiAngle = 0.0;
    };

    std::vector<ConeAt> conesOf(const std::string& file) {
        const auto points = pointsOf(file);
        const auto placements = placementsOf(file);
        std::vector<ConeAt> out;
        eachInstance(file, "CONICAL_SURFACE", [&](std::string_view, std::string_view parameters) {
            const auto fields = fieldsOf(parameters);
            if (fields.size() == 4) {
                out.push_back({points.at(placements.at(referenceIn(fields[1]))), realIn(fields[2]), realIn(fields[3])});
            }
        });
        return out;
    }

    /// Whether every cone is on the axis through (`x`, `y`), of half angle
    /// `semiAngle`, and its apex (where it narrows to nothing) at `apex`.
    bool conesAre(const std::vector<ConeAt>& cones, double x, double y, double semiAngle, double apex) {
        return !cones.empty() && std::ranges::all_of(cones, [&](const ConeAt& c) {
            const double tip = c.at[2] + (c.at[2] > apex ? -1.0 : 1.0) * c.radius / std::tan(c.semiAngle);
            return near(c.at[0], x) && near(c.at[1], y) && near(c.semiAngle, semiAngle) && near(tip, apex);
        });
    }

}  // namespace

TEST_CASE("board step: countersinks cut cones from their face") {
    qicad::Environment environment;
    auto options = everything();
    options.fillAllVias = false;
    options.components = false;  // the footprints name no models
    struct Exported {
        std::string file;
        std::vector<CircleAt> circles;
        std::vector<ConeAt> cones;
        std::vector<qicad::board::StepWarning> warnings;
    };
    const auto exported = [&](const std::string& machining, const std::string& extra = "") {
        const std::string via = "(via (at 10 10) (size 0.6) (drill 0.3) " + machining + " (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))";
        Exported out;
        auto data = backdrilledBoard(via, extra).stepData(environment, nullptr, options, &out.warnings);
        REQUIRE_OK(data);
        out.file = data ? text(*data) : std::string();
        CHECK(closedShells(out.file));
        CHECK(shortestEdge(out.file) >= uncertainty);
        out.circles = circlesOf(out.file);
        out.cones = conesOf(out.file);
        return out;
    };
    const double quarter = std::numbers::pi / 4.0;

    for (const bool fuse : {false, true}) {
        options.fuseShapes = fuse;

        // 90 degrees, 0.8 across at the front copper's face (1.435), 0.2 deep:
        // through F.Cu (at 0) but not In1.Cu (0.2525 in, as the DRC measures
        // it), so flat at 1.235, In1.Cu's face; past the face as a cylinder.
        Exported sink = exported("(front_post_machining countersink (size 0.8) (depth 0.2) (angle 90))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 10, -10, quarter, 1.035));
        // Its section at each face it crosses, and where it stops.
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.4), {1.435}));
        CHECK(levelsOf(sink.circles, 10, -10, 0.4).back() > 1.435);
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.365), {1.4}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.2), {1.235}));
        // F.Cu's land is gone; In1.Cu's, In2.Cu's and B.Cu's stay.
        const std::vector<double> lands = levelsOf(sink.circles, 10, -10, 0.3);
        CHECK(includes(lands, {-0.035, 0.0, 0.165, 0.2, 1.2, 1.235}));
        CHECK(!includes(lands, {1.4}));
        CHECK(!includes(lands, {1.435}));
        // The hole's wall (its plating 0.175 round) under F.Cu is gone, down to In1.Cu.
        CHECK(!includes(levelsOf(sink.circles, 10, -10, 0.175), {1.4}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.175), {1.2, 1.235}));

        // 0.25 deep would reach into In1.Cu's foil (0.2 to 0.235 in, in the
        // model), which the DRC says it does not reach: flat at its face.
        sink = exported("(front_post_machining countersink (size 0.8) (depth 0.25) (angle 90))");
        CHECK(conesAre(sink.cones, 10, -10, quarter, 1.035));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.2), {1.235}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.3), {1.2, 1.235}));

        // With no depth, to its point, 0.4 in: through In1.Cu, its land's
        // opening tapered from 0.2 at its face to the plating (0.175 round) at
        // 1.21; the plating, to the hole (0.15 round) at 1.185.
        sink = exported("(front_post_machining countersink (size 0.8) (angle 90))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 10, -10, quarter, 1.035));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.2), {1.235}));
        // (Fused, the land and plating are one, with no wall between.)
        CHECK(fuse || includes(levelsOf(sink.circles, 10, -10, 0.175), {1.21}));
        CHECK(!includes(levelsOf(sink.circles, 10, -10, 0.175), {1.235}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.15), {1.185}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.3), {0.165, 0.2, 1.2, 1.235}));

        // From the back, 120 degrees, 0.9 across, 0.1 deep: through B.Cu, and
        // flat in the dielectric above it, at 0.065.
        const double third = std::numbers::pi / 3.0;
        const double slope = std::tan(third);
        sink = exported("(back_post_machining countersink (size 0.9) (depth 0.1) (angle 120))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 10, -10, third, -0.035 + 0.45 / slope));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.45), {-0.035}));
        CHECK(levelsOf(sink.circles, 10, -10, 0.45).front() < -0.035);
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.45 - 0.035 * slope), {0.0}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.45 - 0.1 * slope), {0.065}));
        CHECK(!includes(levelsOf(sink.circles, 10, -10, 0.3), {-0.035}));
        CHECK(includes(levelsOf(sink.circles, 10, -10, 0.3), {0.165, 0.2, 1.2, 1.235, 1.4, 1.435}));

        // Both at once, and pointed into a filled via's fill.
        options.fillAllVias = true;
        sink = exported("(front_post_machining countersink (size 0.8) (angle 90)) (back_post_machining countersink (size 0.8) (angle 90))");
        options.fillAllVias = false;
        CHECK(sink.warnings.empty());
        std::vector<ConeAt> front;
        std::vector<ConeAt> back;
        for (const ConeAt& cone : sink.cones) {
            (cone.at[2] > 0.7 ? front : back).push_back(cone);
        }
        CHECK(conesAre(front, 10, -10, quarter, 1.035));
        CHECK(conesAre(back, 10, -10, quarter, 0.365));

        // With no angle, a counterbore; with a half turn or more, nothing.
        sink = exported("(front_post_machining countersink (size 0.8) (depth 0.2))");
        CHECK(sink.cones.empty());
        CHECK(near(levelsOf(sink.circles, 10, -10, 0.4).front(), 1.235));
        sink = exported("(front_post_machining countersink (size 0.8) (depth 0.2) (angle 180))");
        CHECK(sink.cones.empty());
        CHECK(levelsOf(sink.circles, 10, -10, 0.4).empty());

        // On a square pad, across its corners: a hyperbola up each side.
        sink = exported("", "(footprint \"L:K\" (layer \"F.Cu\") (at 5 5) (pad \"1\" thru_hole rect (at 0 0) (size 0.9 0.9) (drill 0.4) "
                            "(front_post_machining countersink (size 1.2) (depth 0.2) (angle 90)) (layers \"*.Cu\" \"*.Mask\") (net \"GND\")))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 5, -5, quarter, 0.835));
        CHECK(has(sink.file, "HYPERBOLA("));

        // On an oval pad, its flat bottom (0.4 round) touching the pad's straight
        // sides, and meeting its round ends, about another centre, along B-splines
        // whose pieces meet smoothly (double knots).
        sink = exported("", "(footprint \"L:K\" (layer \"F.Cu\") (at 5 5) (pad \"1\" thru_hole oval (at 0 0) (size 1.6 0.8) (drill 0.4) "
                            "(front_post_machining countersink (size 1.2) (depth 0.2) (angle 90)) (layers \"*.Cu\" \"*.Mask\") (net \"GND\")))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 5, -5, quarter, 0.835));
        CHECK(includes(levelsOf(sink.circles, 5, -5, 0.4), {1.235}));
        CHECK(has(sink.file, "B_SPLINE_CURVE_WITH_KNOTS('',3,"));
        CHECK(has(sink.file, ".UNSPECIFIED.,.F.,.F.,(4,2,"));

        // Across the board's edge: a hyperbola up the edge.
        sink = exported("", "(via (at 0.35 12) (size 0.6) (drill 0.3) (front_post_machining countersink (size 0.8) (depth 0.3) (angle 90)) "
                            "(layers \"F.Cu\" \"B.Cu\") (net \"GND\"))");
        CHECK(sink.warnings.empty());
        CHECK(conesAre(sink.cones, 0.35, -12, quarter, 1.035));
        CHECK(has(sink.file, "HYPERBOLA("));

        // Two along the board's edge, apart: the first, from the back, cuts
        // through the bottom layers' sides there and notches the core's; the
        // second, from the front, notches the core's side again, beside it.
        sink = exported("", "(via (at 8 19.6) (size 0.6) (drill 0.3) (back_post_machining countersink (size 2) (angle 90)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\")) "
                            "(via (at 12 19.6) (size 0.6) (drill 0.3) (front_post_machining countersink (size 2) (angle 90)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))");
        CHECK(sink.warnings.empty());
        std::vector<ConeAt> fromFront;
        std::vector<ConeAt> fromBack;
        for (const ConeAt& cone : sink.cones) {
            (near(cone.at[0], 12.0) ? fromFront : fromBack).push_back(cone);
        }
        CHECK(conesAre(fromFront, 12, -19.6, quarter, 0.435));
        CHECK(conesAre(fromBack, 8, -19.6, quarter, 0.965));
        CHECK(has(sink.file, "HYPERBOLA("));

        // Two that overlap: the second is left uncut where the first was cut, and said so.
        sink = exported("(front_post_machining countersink (size 0.8) (depth 0.2) (angle 90))",
                        "(footprint \"L:K\" (layer \"F.Cu\") (at 5 5) (property \"Reference\" \"J7\")"
                        " (pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (front_post_machining countersink (size 0.8) (depth 0.2) (angle 90))"
                        " (layers \"*.Cu\" \"*.Mask\") (net \"GND\"))"
                        " (pad \"2\" thru_hole circle (at 0.5 0) (size 0.6 0.6) (drill 0.3) (front_post_machining countersink (size 0.8) (depth 0.2) (angle 90))"
                        " (layers \"*.Cu\" \"*.Mask\") (net \"GND\")))");
        REQUIRE(sink.warnings.size() == 1);
        CHECK_EQ(sink.warnings.front().message(), std::string("J7: the front countersink of pad 2 at (5.5, 5) is left uncut in a solid this library cannot cut it from"));
        CHECK(near(sink.warnings.front().position.x(), 5.5));
        CHECK(sink.warnings.front().model.empty());
    }
}

TEST_CASE("board step: the finish covers vias whose lands overlap") {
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
    auto options = everything();
    options.boardBody = false;
    for (const bool filled : {false, true}) {
        options.fillAllVias = filled;
        for (const bool fused : {true, false}) {
            options.fuseShapes = fused;
            const auto data = parsed->stepData(environment, nullptr, options);
            REQUIRE_OK(data);
            const std::string file = data ? text(*data) : std::string();
            CHECK(closedShells(file));
            // A body on each side for each net, one on the pad.
            for (const std::string net : {"A", "B", "C"}) {
                CHECK_EQ(solidsIn(file, "PCB/Nets/" + net + "/Finish"), std::size_t{2});
            }
            CHECK_EQ(solidsIn(file, "PCB/Components/U1/Finish/Pin 1"), std::size_t{1});
        }
    }
}

TEST_CASE("board step: copper meeting the board edge is clipped to closed solids, fused or not") {
    // Tests/Data/Step/edgeLands.kicad_pcb: pads tangent to the edge, inside
    // and out, over it, castellated half-holes, a via on it, and round
    // lands tangent to and crossing an arc of the edge.
    auto board = qicad::Board::read(fs::path(QICAD_TEST_DATA_DIR) / "Step" / "edgeLands.kicad_pcb");
    REQUIRE_OK(board);
    qicad::Environment environment;
    auto options = everything();
    for (const bool raised : {true, false}) {
        options.extraPadThickness = raised;
        for (const bool fused : {true, false}) {
            options.fuseShapes = fused;
            const auto data = board->stepData(environment, nullptr, options);
            REQUIRE_OK(data);
            const std::string file = data ? text(*data) : std::string();
            CHECK(closedShells(file));
            CHECK(shortestEdge(file) >= uncertainty);
            // Nothing beyond the outline: x 0 to 30, y -15 to 0 (y turned up).
            const Extent extent = extentOf(file);
            CHECK(extent.low[0] > -1e-9);
            CHECK(extent.high[0] < 30.0 + 1e-9);
            CHECK(extent.low[1] > -15.0 - 1e-9);
            CHECK(extent.high[1] < 1e-9);
            // Net A: the pad tangent inside and the one over the right edge;
            // the one tangent outside is gone.
            CHECK_EQ(solidsIn(file, "PCB/Nets/A/Copper"), std::size_t{2});
            // Net D: the land tangent to the arc and the one crossing it.
            CHECK_EQ(solidsIn(file, "PCB/Nets/D/Copper"), std::size_t{2});
        }
    }
}
