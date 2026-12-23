/// @file
/// Schematics drawn.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "NumberedSheets.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Stylesheet.hpp"
#include "QiCad/Symbol.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Vector2d;

    /// A 30 by 60 pixel PNG that records no resolution.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAB4AAAA8CAAAAABUP1VDAAAAF0lEQVR4nGNgGAWjYBSMglEwCkYBOQAAB0QAARjup/oAAAAASUVORK5CYII=";

    bool near(const Vector2d& a, const Vector2d& b) {
        return (a - b).magnitude() < 1e-9;
    }

    /// Where `image`'s matrix takes `corner` of its unit square.
    Vector2d corner(const qicad::detail::DrawnPage::Image& image, const Vector2d& corner) {
        return qicad::geo::transformPoint(image.matrix, corner);
    }

    /// A schematic of format `version` caching a two-unit part `L:Gate` (with
    /// common artwork, a De Morgan body for unit 1, and an alternate on pin 1)
    /// and `L:Nand`, which extends it by its local name, placing `placed`, on
    /// `paper`.
    qicad::Schematic gates(const std::string& placed, const std::string& version = "20261130", const std::string& paper = "A4") {
        const std::string pin = "(effects (font (size 1.27 1.27)))";
        const std::string text = "(kicad_sch (version " + version + ") (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"" + paper + "\")"
            "(lib_symbols"
            " (symbol \"L:Gate\" (pin_names (offset 0.5)) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
            "  (symbol \"Gate_0_0\" (circle (center 0 0) (radius 1) (stroke (width 0) (type default)) (fill (type none))))"
            "  (symbol \"Gate_1_1\" (rectangle (start 0 0) (end 1 1) (stroke (width 0) (type default)) (fill (type none)))"
            "   (pin input line (at 0 0 0) (length 2) (name \"~\" " + pin + ") (number \"1\" " + pin + ") (alternate \"CLK\" input clock)))"
            "  (symbol \"Gate_1_2\" (polyline (pts (xy 0 0) (xy 1 0)) (stroke (width 0) (type default)) (fill (type none))))"
            "  (symbol \"Gate_2_1\" (pin output line (at 0 0 0) (length 2) (name \"Y\" " + pin + ") (number \"2\" " + pin + "))))"
            " (symbol \"L:Nand\" (extends \"Gate\") (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)))"
            + placed + ")";
        auto parsed = qicad::Schematic::parse(text);
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    std::string placedGate(const std::string& id, const std::string& more) {
        return "(symbol (lib_id \"" + id + "\") (at 10 20 90) " + more +
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"a0000000-0000-4000-8000-000000000002\"))";
    }

    const qicad::schematic::SymbolInstanceItem& firstSymbol(const qicad::Schematic& schematic) {
        for (const auto& item : schematic.items()) {
            if (const auto* symbol = qicad::getIf<qicad::schematic::SymbolInstanceItem>(&item)) {
                return *symbol;
            }
        }
        throw std::logic_error("no placed symbol");
    }

}  // namespace

TEST_CASE("schematic drawing: a placed symbol draws its unit's and style's bodies") {
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (pin \"1\" (uuid \"a0000000-0000-4000-8000-000000000003\") (alternate \"CLK\"))"));
    const auto resolved = qicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/a0000000-0000-4000-8000-000000000001");
    REQUIRE(resolved.has_value());
    CHECK(resolved->unit == 1);
    CHECK(resolved->bodyStyle == 1);
    // The common circle and unit 1's rectangle; not the De Morgan polyline.
    REQUIRE(resolved->items.size() == 2);
    CHECK(qicad::getIf<qicad::schematic::ShapeItemPtr>(resolved->items[0]) != nullptr);
    REQUIRE(resolved->pins.size() == 1);
    const auto& pin = resolved->pins[0];
    REQUIRE(pin.placed != nullptr);
    REQUIRE(pin.alternate != nullptr);
    CHECK(pin.name == "CLK");
    CHECK(pin.number == "1");
    CHECK(pin.style == qicad::schematic::PinGraphicStyle::Clock);
    REQUIRE(resolved->pinNames != nullptr);
    CHECK(resolved->pinNames->offset == 0.5);
}

TEST_CASE("schematic drawing: a symbol's unit and style are selected per sheet use") {
    const std::string instances = "(instances (project \"p\" (path \"/a0000000-0000-4000-8000-000000000001/b\" (reference \"U1\") (unit 2))))";
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 2) " + instances));
    const auto& symbol = firstSymbol(schematic);
    const auto here = qicad::detail::resolveSymbol(schematic, symbol, "/a0000000-0000-4000-8000-000000000001");
    REQUIRE(here.has_value());
    CHECK(here->unit == 1);
    REQUIRE(here->items.size() == 2);  // common circle, De Morgan polyline
    CHECK(here->pins.empty());
    const auto there = qicad::detail::resolveSymbol(schematic, symbol, "/a0000000-0000-4000-8000-000000000001/b");
    REQUIRE(there.has_value());
    CHECK(there->unit == 2);
    CHECK(there->items.size() == 1);  // unit 2 has no De Morgan body
    CHECK(there->pins.empty());
}

TEST_CASE("schematic drawing: an explicit unit or body style 0 selects all of them") {
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 0)"));
    const auto resolved = qicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/");
    REQUIRE(resolved.has_value());
    CHECK(resolved->bodyStyle == 0);
    CHECK(resolved->items.size() == 3);  // common circle, normal rectangle, De Morgan polyline
    CHECK(resolved->pins.size() == 1);
    const auto all = gates(placedGate("L:Gate", "(unit 0) (body_style 1)"));
    const auto every = qicad::detail::resolveSymbol(all, firstSymbol(all), "/");
    REQUIRE(every.has_value());
    CHECK(every->items.size() == 2);  // common circle, unit 1's rectangle
    CHECK(every->pins.size() == 2);   // unit 1's and unit 2's
}

TEST_CASE("schematic drawing: a cached derived symbol is not linked to its parent") {
    const auto schematic = gates(placedGate("L:Nand", "(unit 1) (body_style 1)"));
    const auto resolved = qicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/");
    REQUIRE(resolved.has_value());
    CHECK(resolved->definition->libraryId() == "L:Nand");
    CHECK(resolved->artwork->libraryId() == "L:Nand");
    CHECK(resolved->items.empty());
    CHECK(resolved->pins.empty());
    CHECK(resolved->pinNames == nullptr);
}

TEST_CASE("schematic drawing: unresolved symbols, alternates and old tildes") {
    const auto missing = gates(placedGate("L:Other", "(unit 1) (body_style 1)"));
    const auto failed = qicad::detail::resolveSymbol(missing, firstSymbol(missing), "/");
    REQUIRE(!failed.has_value());
    CHECK(failed.error().code == qicad::ErrorCode::InvalidValue);

    const auto old = gates(placedGate("L:Gate", "(unit 1) (convert 1) (pin \"1\" (uuid \"a0000000-0000-4000-8000-000000000003\") (alternate \"NONE\"))"), "20231120");
    const auto resolved = qicad::detail::resolveSymbol(old, firstSymbol(old), "/");
    REQUIRE(resolved.has_value());
    REQUIRE(resolved->pins.size() == 1);
    CHECK(resolved->pins[0].alternate == nullptr);
    CHECK(resolved->pins[0].name.empty());
    CHECK(resolved->pins[0].style == qicad::schematic::PinGraphicStyle::Line);

    const auto current = gates(placedGate("L:Gate", "(unit 1) (body_style 1)"));
    const auto literal = qicad::detail::resolveSymbol(current, firstSymbol(current), "/");
    REQUIRE(literal.has_value());
    CHECK(literal->pins[0].name == "~");
}

TEST_CASE("schematic drawing: library coordinates are mirrored, turned and moved") {
    // (at 10 20 90): a positive 90 degrees takes schematic (x, y) to (y, -x).
    const auto plain = gates(placedGate("L:Gate", "(unit 1) (body_style 1)"));
    const auto a = qicad::detail::resolveSymbol(plain, firstSymbol(plain), "/");
    REQUIRE(a.has_value());
    // Library (1, 0) is schematic (1, 0), turned to (0, -1).
    CHECK(near(qicad::geo::transformPoint(a->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 19.0)));
    // Library (0, 1) is schematic (0, -1), turned to (-1, 0).
    CHECK(near(qicad::geo::transformPoint(a->matrix, Vector2d(0.0, 1.0)), Vector2d(9.0, 20.0)));

    const auto mirrored = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (mirror x)"));
    const auto b = qicad::detail::resolveSymbol(mirrored, firstSymbol(mirrored), "/");
    REQUIRE(b.has_value());
    // Mirror x, after the turn, negates page y about the anchor: library
    // (1, 0), turned to (0, -1), becomes (0, 1); (0, 1), turned to (-1, 0),
    // stays.
    CHECK(near(qicad::geo::transformPoint(b->matrix, Vector2d(0.0, 1.0)), Vector2d(9.0, 20.0)));
    CHECK(near(qicad::geo::transformPoint(b->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 21.0)));

    const auto both = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (mirror y)"));
    const auto c = qicad::detail::resolveSymbol(both, firstSymbol(both), "/");
    REQUIRE(c.has_value());
    // Mirror y, after the turn, negates page x: library (1, 0), turned to
    // (0, -1), stays; (0, 1), turned to (-1, 0), becomes (1, 0).
    CHECK(near(qicad::geo::transformPoint(c->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 19.0)));
    CHECK(near(qicad::geo::transformPoint(c->matrix, Vector2d(0.0, 1.0)), Vector2d(11.0, 20.0)));
}

TEST_CASE("schematic drawing: images fill their bounding box") {
    qicad::schematic::ImageItem image(qicad::geo::RigidTransform{{10.0, 10.0}});
    image.scale = 0.5;
    image.data = {png.substr(0, 40), png.substr(40)};
    qicad::detail::ImageSet images;
    const auto placed = qicad::detail::drawImage(image, images);
    REQUIRE(placed.has_value());
    REQUIRE(images.images().size() == 1);
    CHECK(images.images()[0].pixels.width == 30);
    CHECK(images.images()[0].pixels.height == 60);
    CHECK(images.images()[0].format == qicad::detail::ImageFormat::Png);
    // 30 by 60 pixels at 300 to the inch, halved: 1.27 by 2.54 mm, its
    // top-left pixel at the unit square's origin.
    CHECK(near(corner(*placed, Vector2d(0, 0)), Vector2d(10.0 - 0.635, 10.0 - 1.27)));
    CHECK(near(corner(*placed, Vector2d(1, 1)), Vector2d(10.0 + 0.635, 10.0 + 1.27)));
    const auto box = image.boundingBox(qicad::Environment{});
    REQUIRE(box.has_value());
    CHECK(near(corner(*placed, Vector2d(0, 0)), box->min()));
    CHECK(near(corner(*placed, Vector2d(1, 1)), box->max()));
}

TEST_CASE("schematic drawing: images with the same data are decoded once") {
    qicad::detail::ImageSet images;
    qicad::schematic::ImageItem first;
    first.data = {png};
    qicad::schematic::ImageItem second(qicad::geo::RigidTransform{{50.0, 0.0}});
    second.data = {png.substr(0, 10), png.substr(10)};
    const auto a = qicad::detail::drawImage(first, images);
    const auto b = qicad::detail::drawImage(second, images);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    CHECK(a->image == 0);
    CHECK(b->image == 0);
    CHECK(images.images().size() == 1);
    // Unscaled, 2.54 by 5.08 mm.
    CHECK(near(corner(*b, Vector2d(1, 1)), Vector2d(51.27, 2.54)));
    CHECK(images.take().size() == 1);
    CHECK(images.images().empty());
}

TEST_CASE("schematic drawing: images that cannot be decoded fail") {
    qicad::detail::ImageSet images;
    qicad::schematic::ImageItem image;
    image.data = {"not base64!"};
    CHECK(!qicad::detail::drawImage(image, images));
    image.data = {"AAAA"};
    const auto bad = qicad::detail::drawImage(image, images);
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
    CHECK(images.images().empty());
}

namespace {

    using Bytes = std::vector<unsigned char>;

    void le(Bytes& out, std::uint32_t value, int count) {
        for (int i = 0; i < count; ++i) {
            out.push_back(static_cast<unsigned char>(value >> (8 * i)));
        }
    }

    /// A BMP with a `headerSize` header (12 for OS/2's core header), then
    /// `extra` (bit masks, a palette), then `pixels`.
    Bytes bmp(std::uint32_t headerSize, std::int32_t width, std::int32_t height, std::uint16_t bits, std::uint32_t compression, const Bytes& extra,
              const Bytes& pixels, std::uint32_t perMetre = 0) {
        Bytes header;
        if (headerSize == 12) {
            le(header, 12, 4);
            le(header, static_cast<std::uint32_t>(width), 2);
            le(header, static_cast<std::uint32_t>(height), 2);
            le(header, 1, 2);
            le(header, bits, 2);
        } else {
            le(header, headerSize, 4);
            le(header, static_cast<std::uint32_t>(width), 4);
            le(header, static_cast<std::uint32_t>(height), 4);
            le(header, 1, 2);
            le(header, bits, 2);
            le(header, compression, 4);
            le(header, static_cast<std::uint32_t>(pixels.size()), 4);
            le(header, perMetre, 4);
            le(header, perMetre, 4);
            le(header, 0, 4);
            le(header, 0, 4);
            header.resize(headerSize, 0);
        }
        Bytes out{'B', 'M'};
        const auto offset = static_cast<std::uint32_t>(14 + header.size() + extra.size());
        le(out, offset + static_cast<std::uint32_t>(pixels.size()), 4);
        le(out, 0, 4);
        le(out, offset, 4);
        out.insert(out.end(), header.begin(), header.end());
        out.insert(out.end(), extra.begin(), extra.end());
        out.insert(out.end(), pixels.begin(), pixels.end());
        return out;
    }

    /// The pixel at (x, y), top-left first.
    std::array<unsigned char, 4> at(const qicad::detail::DecodedImage& image, std::uint32_t x, std::uint32_t y) {
        const std::size_t i = (static_cast<std::size_t>(y) * image.width + x) * 4;
        return {image.rgba[i], image.rgba[i + 1], image.rgba[i + 2], image.rgba[i + 3]};
    }

    using Pixel = std::array<unsigned char, 4>;
    constexpr Pixel red{255, 0, 0, 255};
    constexpr Pixel green{0, 255, 0, 255};
    constexpr Pixel blue{0, 0, 255, 255};
    constexpr Pixel white{255, 255, 255, 255};

    /// A palette of red, green, blue and white, four bytes an entry (three for a core header).
    Bytes palette(bool core = false) {
        Bytes out;
        for (const Pixel& p : {red, green, blue, white}) {
            out.insert(out.end(), {p[2], p[1], p[0]});
            if (!core) {
                out.push_back(0);
            }
        }
        return out;
    }

    qicad::detail::DecodedImage decoded(const Bytes& bytes) {
        const auto image = qicad::detail::decodePixels(bytes, true);
        REQUIRE(image.has_value());
        return *image;
    }

}  // namespace

TEST_CASE("schematic drawing: BMP pixels") {
    // 24 bit, 2 by 2, bottom row first, each row padded to 8 bytes: blue
    // white below red green.
    const Bytes rows24{255, 0, 0, 255, 255, 255, 0, 0, 0, 0, 255, 0, 255, 0, 0, 0};
    auto image = decoded(bmp(40, 2, 2, 24, 0, {}, rows24));
    CHECK(image.width == 2);
    CHECK(image.height == 2);
    CHECK(at(image, 0, 0) == red);
    CHECK(at(image, 1, 0) == green);
    CHECK(at(image, 0, 1) == blue);
    CHECK(at(image, 1, 1) == white);
    // Without `bmp`, or as a format check, a BMP isn't read.
    CHECK(!qicad::detail::decodePixels(bmp(40, 2, 2, 24, 0, {}, rows24)));
    CHECK(!qicad::detail::decodeImage(bmp(40, 2, 2, 24, 0, {}, rows24)));
    // A negative height runs top down; an OS/2 core header the same as 40 bytes.
    image = decoded(bmp(40, 2, -2, 24, 0, {}, rows24));
    CHECK(at(image, 0, 0) == blue);
    CHECK(at(image, 0, 1) == red);
    CHECK(at(decoded(bmp(12, 2, 2, 24, 0, {}, rows24)), 1, 0) == green);
    // A V5 header is longer, and read the same.
    CHECK(at(decoded(bmp(124, 2, 2, 24, 0, {}, rows24)), 1, 1) == white);

    // Palettes: 1 bit (3 wide, padded), 4 bit and 8 bit.
    image = decoded(bmp(40, 3, 1, 1, 0, palette(), {0b01000000, 0, 0, 0}));
    CHECK(at(image, 0, 0) == red);
    CHECK(at(image, 1, 0) == green);
    CHECK(at(image, 2, 0) == red);
    image = decoded(bmp(40, 3, 1, 4, 0, palette(), {0x23, 0x10, 0, 0}));
    CHECK(at(image, 0, 0) == blue);
    CHECK(at(image, 1, 0) == white);
    CHECK(at(image, 2, 0) == green);
    image = decoded(bmp(12, 2, 1, 8, 0, palette(true), {3, 2, 0, 0}));
    CHECK(at(image, 0, 0) == white);
    CHECK(at(image, 1, 0) == blue);

    // Run-length encoded: 8 bit, a run of 3 then a literal of 3 (padded),
    // end of line, then a move right of 2 and a run of 1; 4 bit alternates
    // the run's two nibbles.
    image = decoded(bmp(40, 6, 2, 8, 1, palette(), {3, 1, 0, 3, 2, 3, 0, 0, 0, 0, 0, 2, 2, 0, 1, 3, 0, 1}));
    CHECK(at(image, 0, 1) == green);
    CHECK(at(image, 2, 1) == green);
    CHECK(at(image, 3, 1) == blue);
    CHECK(at(image, 4, 1) == white);
    CHECK(at(image, 5, 1) == red);
    CHECK(at(image, 2, 0) == white);
    CHECK(at(image, 0, 0)[3] == 0);  // never reached, so see-through
    image = decoded(bmp(40, 4, 1, 4, 2, palette(), {4, 0x12, 0, 1}));
    CHECK(at(image, 0, 0) == green);
    CHECK(at(image, 1, 0) == blue);
    CHECK(at(image, 2, 0) == green);

    // 16 bit at 5-5-5, and with 5-6-5 masks after the header.
    image = decoded(bmp(40, 2, 1, 16, 0, {}, {0x00, 0x7C, 0x1F, 0x00}));
    CHECK(at(image, 0, 0) == red);
    CHECK(at(image, 1, 0) == blue);
    Bytes masks565;
    le(masks565, 0xF800, 4);
    le(masks565, 0x07E0, 4);
    le(masks565, 0x001F, 4);
    image = decoded(bmp(40, 2, 1, 16, 3, masks565, {0xE0, 0x07, 0xFF, 0xFF}));
    CHECK(at(image, 0, 0) == green);
    CHECK(at(image, 1, 0) == white);

    // 32 bit: plain is opaque whatever its fourth byte; an alpha mask
    // (in a V4 header) gives alpha.
    image = decoded(bmp(40, 1, 1, 32, 0, {}, {0, 0, 255, 7}));
    CHECK(at(image, 0, 0) == red);
    Bytes v4;
    le(v4, 0x00FF0000, 4);
    le(v4, 0x0000FF00, 4);
    le(v4, 0x000000FF, 4);
    le(v4, 0xFF000000, 4);
    Bytes withMasks = bmp(108, 1, 1, 32, 3, {}, {0, 255, 0, 128});
    std::copy(v4.begin(), v4.end(), withMasks.begin() + 14 + 40);
    CHECK((at(decoded(withMasks), 0, 0) == Pixel{0, 255, 0, 128}));

    // Truncated or unsupported files aren't read.
    CHECK(!qicad::detail::decodePixels(bmp(40, 2, 2, 24, 0, {}, {255, 0, 0}), true));
    CHECK(!qicad::detail::decodePixels(bmp(40, 2, 2, 24, 4, {}, rows24), true));
    CHECK(!qicad::detail::decodePixels(Bytes{'B', 'M', 0, 0}, true));
}

TEST_CASE("schematic drawing: BMP images") {
    // 2 by 2 at 3780 pixels a metre: 96 to the inch.
    const Bytes bytes = bmp(40, 2, 2, 24, 0, {}, {255, 0, 0, 255, 255, 255, 0, 0, 0, 0, 255, 0, 255, 0, 0, 0}, 3780);
    qicad::schematic::ImageItem image;
    image.data = {qicad::detail::encodeBase64(bytes)};
    qicad::detail::ImageSet images;
    const auto placed = qicad::detail::drawImage(image, images);
    REQUIRE(placed.has_value());
    CHECK(images.images()[0].format == qicad::detail::ImageFormat::Bmp);
    CHECK(images.images()[0].pixelsPerInch == 96);
    CHECK(near(corner(*placed, Vector2d(1, 1)), Vector2d(25.4 / 96.0, 25.4 / 96.0)));
    const auto box = image.boundingBox(qicad::Environment{});
    REQUIRE(box.has_value());
    CHECK(near(corner(*placed, Vector2d(1, 1)), box->max()));
    // A worksheet bitmap must still be a PNG.
    CHECK(!qicad::detail::ImageSet{}.add(bytes));

    // An SVG embeds it as a PNG of the same pixels.
    qicad::detail::Drawing drawing;
    drawing.images = images.take();
    qicad::detail::DrawnPage page;
    page.width = 100.0;
    page.height = 100.0;
    page.mapping = {1.0, Vector2d(0.0), 100.0};
    page.operations = {*placed};
    drawing.pages.push_back(page);
    const auto svg = qicad::detail::drawingSvg(drawing, 0);
    const std::string text(svg.begin(), svg.end());
    const std::string marker = "href=\"data:image/png;base64,";
    const auto start = text.find(marker);
    REQUIRE(start != std::string::npos);
    const auto end = text.find('"', start + marker.size());
    const auto embedded = qicad::detail::decodeBase64(text.substr(start + marker.size(), end - start - marker.size()));
    REQUIRE(embedded.has_value());
    const auto round = qicad::detail::decodePixels(*embedded);
    REQUIRE(round.has_value());
    CHECK(round->rgba == drawing.images[0].pixels.rgba);
    // A core header records no resolution, so its box is at 300 to the inch.
    qicad::schematic::ImageItem core;
    core.data = {qicad::detail::encodeBase64(bmp(12, 3, 1, 24, 0, {}, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}))};
    const auto coreBox = core.boundingBox(qicad::Environment{});
    REQUIRE(coreBox.has_value());
    CHECK(std::abs(coreBox->max().x() - 1.5 * 25.4 / 300.0) < 1e-9);
}

namespace {

    using qicad::detail::DrawnPage;

    constexpr const char* rootPath = "/a0000000-0000-4000-8000-000000000001";

    /// The gates schematic placing `L:Gate` as U7 (dnp as `dnp` says) with a
    /// wire, a junction, a label pointing left and a no-connect.
    qicad::Schematic page(const std::string& dnp) {
        const std::string effects = "(effects (font (size 1.27 1.27)))";
        return gates(
            "(wire (pts (xy 0 0) (xy 5 0)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000010\"))"
            "(junction (at 5 0) (diameter 0) (color 0 0 0 0) (uuid \"a0000000-0000-4000-8000-000000000011\"))"
            "(label \"NET\" (at 5 0 180) (effects (font (size 1.27 1.27)) (justify right bottom))"
            " (uuid \"a0000000-0000-4000-8000-000000000012\"))"
            "(no_connect (at 30 30) (uuid \"a0000000-0000-4000-8000-000000000013\"))"
            "(symbol (lib_id \"L:Gate\") (at 10 20 90) (unit 1) (body_style 1)"
            " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp " + dnp + ")"
            " (uuid \"a0000000-0000-4000-8000-000000000002\")"
            " (property \"Reference\" \"U?\" (at 10 15 0) " + effects + ")"
            " (property \"Value\" \"SECRET\" (at 10 25 0) (effects (font (size 1.27 1.27)) (hide yes)))"
            " (instances (project \"p\" (path \"" + rootPath + "\" (reference \"U7\") (unit 1)))))");
    }

    std::vector<DrawnPage::Operation> drawn(const qicad::Schematic& schematic, qicad::Environment environment = {}) {
        environment = environment.forSchematic(schematic, "root.kicad_sch");
        const auto pages = qicad::detail::schematicPages(schematic, environment);
        REQUIRE(pages.size() == 1);
        qicad::detail::ImageSet images;
        auto operations = qicad::detail::drawSchematicItems(pages, 0, environment, images);
        REQUIRE(operations.has_value());
        return std::move(*operations);
    }

    /// The index of the first SetColour of `colour`, or the size when none.
    std::size_t firstColour(const std::vector<DrawnPage::Operation>& operations, const qicad::Color4f& colour) {
        for (std::size_t i = 0; i < operations.size(); ++i) {
            if (const auto* set = std::get_if<DrawnPage::SetColour>(&operations[i]); set != nullptr && set->color == colour) {
                return i;
            }
        }
        return operations.size();
    }

    /// The first stroke drawn in `colour` whose shape ends at `end`, or null.
    const DrawnPage::Stroke* strokeIn(const std::vector<DrawnPage::Operation>& operations, const qicad::Color4f& colour, const Vector2d& end) {
        std::optional<qicad::Color4f> current;
        for (const auto& operation : operations) {
            if (const auto* set = std::get_if<DrawnPage::SetColour>(&operation)) {
                current = set->color;
            } else if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation); stroke != nullptr && current == colour) {
                const auto box = std::get<qicad::geo::BRep2d>(stroke->shape).boundingBox();
                if ((box.max() - end).magnitude() < 1e-9) {
                    return stroke;
                }
            }
        }
        return nullptr;
    }

    /// The searchable text operation showing `text`, or null.
    const DrawnPage::Text* shown(const std::vector<DrawnPage::Operation>& operations, const std::string& text) {
        for (const auto& operation : operations) {
            if (const auto* line = std::get_if<DrawnPage::Text>(&operation); line != nullptr && line->text == text) {
                return line;
            }
        }
        return nullptr;
    }

}  // namespace

TEST_CASE("schematic drawing: a page's items in their passes and styles") {
    const auto schematic = page("no");
    const auto operations = drawn(schematic);
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;

    // The wire at its style's width, as it stores none.
    const auto* wire = strokeIn(operations, styles.wire.color, Vector2d(5.0, 0.0));
    REQUIRE(wire != nullptr);
    CHECK(wire->width == styles.wire.strokeWidth);

    // The symbol, then wires, then no-connects, then labels standing on wires; junctions last.
    const auto body = firstColour(operations, styles.bodyOutline.color);
    const auto label = firstColour(operations, styles.localLabel.color);
    const auto wires = firstColour(operations, styles.wire.color);
    const auto flag = firstColour(operations, styles.noConnectFlag.color);
    CHECK(body < wires);
    CHECK(wires < flag);
    CHECK(flag < label);
    CHECK(label < operations.size());
    REQUIRE(operations.size() >= 2);
    CHECK(std::get<DrawnPage::SetColour>(operations[operations.size() - 2]).color == styles.junction.color);
    CHECK(std::holds_alternative<DrawnPage::Fill>(operations.back()));
    // A junction of diameter 0 is six times the Default wire width (6 mil) across.
    const auto dot = std::get<DrawnPage::Fill>(operations.back()).shape.boundingBox();
    CHECK(std::abs(dot.size().x() - 6.0 * 6.0 * 0.0254) < 1e-9);

    // The reference shows this use's, the hidden value nothing.
    CHECK(shown(operations, "U7A") != nullptr);  // L:Gate has two units
    CHECK(shown(operations, "U?") == nullptr);
    CHECK(shown(operations, "SECRET") == nullptr);
    CHECK(shown(operations, "1") != nullptr);  // the pin number

    // The no-connect cross: two strokes in its style.
    CHECK(firstColour(operations, styles.noConnectFlag.color) < operations.size());
}

TEST_CASE("schematic drawing: text pointing left still reads left to right") {
    const auto operations = drawn(page("no"));
    const auto* label = shown(operations, "NET");
    REQUIRE(label != nullptr);
    const Vector2d start = qicad::geo::transformPoint(label->matrix, Vector2d(0.0, 0.8));
    const Vector2d end = qicad::geo::transformPoint(label->matrix, Vector2d(1.0, 0.8));
    CHECK(end.x() > start.x());    // reads left to right
    CHECK(end.x() <= 5.0 + 1e-9);  // and lies left of its anchor, the way it points
    CHECK(start.y() < 0.0);        // above its wire
}

TEST_CASE("schematic drawing: name escapes in labels, and a global label framed round its text") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto schematic = gates("(global_label \"~{A{slash}B}\" (shape output) (at 40 40 0) " + effects +
                                 " (uuid \"a0000000-0000-4000-8000-000000000020\"))");
    const auto operations = drawn(schematic);
    CHECK(shown(operations, "A/B") != nullptr);
    CHECK(shown(operations, "{slash}") == nullptr);
    // The frame is one closed outline, from the anchor to just past the
    // text, pointed at its far end.
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    const auto first = firstColour(operations, styles.globalLabel.color);
    REQUIRE(first + 1 < operations.size());
    const auto& frame = std::get<DrawnPage::Stroke>(operations[first + 1]);
    const auto box = std::get<qicad::geo::BRep2d>(frame.shape).boundingBox();
    CHECK(std::abs(box.min().x() - 40.0) < 1e-9);
    CHECK(box.max().x() > 41.0);
    CHECK(box.max().x() < 50.0);
}

TEST_CASE("schematic drawing: hierarchical and global labels lying along a wire stand on it") {
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    const auto wire = [](const std::string& from, const std::string& to) {
        return "(wire (pts (xy " + from + ") (xy " + to + ")) (stroke (width 0.2) (type default)) (uuid \"a0000000-0000-4000-8000-000000000031\"))";
    };
    struct Shown {
        qicad::geo::Box2d frame;
        Vector2d textStart, textEnd;
        std::size_t edges;
    };
    const auto label = [&](const std::string& kind, const std::string& shape, int angle, const std::string& wires) {
        const auto schematic = gates("(" + kind + " \"NET\" (shape " + shape + ") (at 40 40 " + std::to_string(angle) +
                                     ") (effects (font (size 1.27 1.27)) (justify left bottom)) (uuid \"a0000000-0000-4000-8000-000000000030\"))" + wires);
        const auto operations = drawn(schematic);
        const auto colour = kind == "global_label" ? styles.globalLabel.color : styles.hierarchicalLabel.color;
        const auto first = firstColour(operations, colour);
        REQUIRE(first + 1 < operations.size());
        const auto& frame = std::get<qicad::geo::BRep2d>(std::get<DrawnPage::Stroke>(operations[first + 1]).shape);
        const auto* text = shown(operations, "NET");
        REQUIRE(text != nullptr);
        return Shown{frame.boundingBox(), qicad::geo::transformPoint(text->matrix, Vector2d(0.0, 0.0)),
                     qicad::geo::transformPoint(text->matrix, Vector2d(1.0, 1.0)), frame.loops.front().edges.size()};
    };
    const auto close = [](double a, double b) { return std::abs(a - b) < 1e-6; };

    for (const std::string kind : {"hierarchical_label", "global_label"}) {
        const double pen = kind == "global_label" ? styles.globalLabel.strokeWidth : styles.hierarchicalLabel.strokeWidth;
        const double lift = (0.2 + pen) / 2.0;
        for (const std::string shape : {"input", "output", "bidirectional", "passive"}) {
            const auto plain = label(kind, shape, 0, "");
            // Along a wire through it, or at its end reading back along it:
            // all above the wire, its lowest point touching the wire's edge.
            for (const auto& [angle, wires] : {std::pair{0, wire("30 40", "60 40")}, std::pair{180, wire("30 40", "60 40")},
                                               std::pair{0, wire("40 40", "60 40")}, std::pair{180, wire("40 40", "20 40")}}) {
                const auto along = label(kind, shape, angle, wires);
                CHECK(close(along.frame.max().y(), 40.0 - lift));
                CHECK(along.frame.min().x() < 40.0);
                CHECK(along.frame.max().x() > 40.0);
                CHECK(std::max(along.textStart.y(), along.textEnd.y()) < 40.0);
            }
            // Left of a vertical wire.
            for (const int angle : {90, 270}) {
                const auto along = label(kind, shape, angle, wire("40 20", "40 60"));
                CHECK(close(along.frame.max().x(), 40.0 - lift));
                CHECK(along.frame.min().y() < 40.0);
                CHECK(along.frame.max().y() > 40.0);
            }
            // Reading away from a wire's end, across it, or beside it: as ever.
            for (const auto& wires : {wire("40 40", "20 40"), wire("40 20", "40 60"), wire("30 41", "60 41"), wire("45 40", "60 40")}) {
                const auto other = label(kind, shape, 0, wires);
                CHECK(near(other.frame.min(), plain.frame.min()));
                CHECK(near(other.frame.max(), plain.frame.max()));
            }
        }
    }
    // A hierarchical label's flag is centred over its anchor, its text past it.
    const auto flag = label("hierarchical_label", "input", 0, wire("30 40", "60 40"));
    CHECK(close(flag.frame.min().x(), 40.0 - 0.635));
    CHECK(close(flag.frame.max().x(), 40.0 + 0.635));
    CHECK(flag.textStart.x() > flag.frame.max().x());
    // A global label's frame gains a pointer, and still encloses its text.
    const auto frame = label("global_label", "input", 180, wire("30 40", "60 40"));
    CHECK(frame.edges == 8);
    CHECK(frame.textStart.x() > frame.frame.min().x());
    CHECK(frame.textEnd.x() < frame.frame.max().x());
}

TEST_CASE("schematic drawing: a global label standing on a wire points at it from where its text is justified") {
    // Where the anchor lies along the text as read: 0 its start, 1 its end.
    const auto anchorAlong = [](int angle, const std::string& shape, const std::string& justify) {
        const auto operations = drawn(gates("(global_label \"NETWORK\" (shape " + shape + ") (at 40 40 " + std::to_string(angle) +
                                            ") (effects (font (size 1.27 1.27))" + justify + ") (uuid \"a0000000-0000-4000-8000-000000000030\"))"
                                            "(wire (pts (xy 20 40) (xy 60 40)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000031\"))"
                                            "(wire (pts (xy 40 20) (xy 40 60)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000032\"))"));
        const auto* text = shown(operations, "NETWORK");
        REQUIRE(text != nullptr);
        const Vector2d start = qicad::geo::transformPoint(text->matrix, Vector2d(0.0, 0.0));
        const Vector2d along = qicad::geo::transformPoint(text->matrix, Vector2d(1.0, 0.0)) - start;
        const Vector2d anchor = Vector2d(40.0, 40.0) - start;
        return (anchor.x() * along.x() + anchor.y() * along.y()) / (along.x() * along.x() + along.y() * along.y());
    };
    for (const int angle : {0, 90, 180, 270}) {
        for (const std::string shape : {"input", "output", "bidirectional", "passive"}) {
            CHECK(std::abs(anchorAlong(angle, shape, " (justify left)")) < 0.1);
            CHECK(std::abs(anchorAlong(angle, shape, " (justify right)") - 1.0) < 0.1);
            CHECK(std::abs(anchorAlong(angle, shape, "") - 0.5) < 0.2);
        }
    }
}

TEST_CASE("schematic drawing: a global label is on the side of its wire that its text is justified to") {
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    struct Placed {
        qicad::geo::Box2d frame;
        std::size_t edges;
        double text;
    };
    // Across a wire 0.2 wide through (40, 40), level at angle 0 and upright at 90: 1 is y or x.
    const auto placed = [&](int angle, const std::string& justify) {
        const auto operations = drawn(gates("(global_label \"NET\" (shape input) (at 40 40 " + std::to_string(angle) + ") (effects (font (size 1.27 1.27))" +
                                            justify + ") (uuid \"a0000000-0000-4000-8000-000000000030\"))(wire (pts " +
                                            (angle == 0 ? "(xy 20 40) (xy 60 40)" : "(xy 40 20) (xy 40 60)") +
                                            ") (stroke (width 0.2) (type default)) (uuid \"a0000000-0000-4000-8000-000000000031\"))"));
        const auto first = firstColour(operations, styles.globalLabel.color);
        REQUIRE(first + 1 < operations.size());
        const auto& frame = std::get<qicad::geo::BRep2d>(std::get<DrawnPage::Stroke>(operations[first + 1]).shape);
        const auto* text = shown(operations, "NET");
        REQUIRE(text != nullptr);
        const Vector2d middle = qicad::geo::transformPoint(text->matrix, Vector2d(0.5, 0.5));
        return Placed{frame.boundingBox(), frame.loops.front().edges.size(), angle == 0 ? middle.y() : middle.x()};
    };
    const double lift = (0.2 + styles.globalLabel.strokeWidth) / 2.0;
    for (const int angle : {0, 90}) {
        const auto low = [&](const Placed& p) { return angle == 0 ? p.frame.min().y() : p.frame.min().x(); };
        const auto high = [&](const Placed& p) { return angle == 0 ? p.frame.max().y() : p.frame.max().x(); };
        // Above, over and below; or left of, over and right of an upright wire, however justified vertically.
        const auto above = placed(angle, angle == 0 ? " (justify left bottom)" : " (justify left top)");
        const auto over = placed(angle, angle == 0 ? " (justify left)" : " (justify bottom)");
        const auto below = placed(angle, angle == 0 ? " (justify left top)" : " (justify right bottom)");
        CHECK(std::abs(high(above) - (40.0 - lift)) < 1e-6);
        CHECK(std::abs(low(below) - (40.0 + lift)) < 1e-6);
        CHECK(std::abs(low(over) + high(over) - 80.0) < 1e-6);
        CHECK(above.edges == 8);
        CHECK(below.edges == 8);
        CHECK(over.edges == 5);
        // The text goes with its frame, where it was within it.
        const auto within = [&](const Placed& p, double nearEdge) { return p.text - nearEdge; };
        CHECK(std::abs(within(above, low(above)) - within(over, low(over))) < 1e-6);
        CHECK(std::abs(within(below, high(below)) - within(over, high(over))) < 1e-6);
    }
}

TEST_CASE("schematic drawing: a hierarchical label is on the side of its wire that its text is justified to") {
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    struct Placed {
        qicad::geo::Box2d flag, text;
    };
    const auto placed = [&](int angle, const std::string& justify) {
        const auto operations = drawn(gates("(hierarchical_label \"NET\" (shape input) (at 40 40 " + std::to_string(angle) + ") (effects (font (size 1.27 1.27))" + justify +
                                            ") (uuid \"a0000000-0000-4000-8000-000000000030\"))(wire (pts " +
                                            (angle % 180 == 0 ? "(xy 20 40) (xy 60 40)" : "(xy 40 20) (xy 40 60)") +
                                            ") (stroke (width 0.2) (type default)) (uuid \"a0000000-0000-4000-8000-000000000031\"))"));
        const auto first = firstColour(operations, styles.hierarchicalLabel.color);
        REQUIRE(first + 1 < operations.size());
        const auto* text = shown(operations, "NET");
        REQUIRE(text != nullptr);
        const Vector2d a = qicad::geo::transformPoint(text->matrix, Vector2d(0.0, 0.0)), b = qicad::geo::transformPoint(text->matrix, Vector2d(1.0, 1.0));
        return Placed{std::get<qicad::geo::BRep2d>(std::get<DrawnPage::Stroke>(operations[first + 1]).shape).boundingBox(),
                      {Vector2d(std::min(a.x(), b.x()), std::min(a.y(), b.y())), Vector2d(std::max(a.x(), b.x()), std::max(a.y(), b.y()))}};
    };
    const double lift = (0.2 + styles.hierarchicalLabel.strokeWidth) / 2.0;
    const auto close = [](double a, double b) { return std::abs(a - b) < 1e-6; };

    const auto above = placed(0, " (justify left bottom)"), over = placed(0, " (justify left)"), below = placed(0, " (justify left top)");
    CHECK(close(above.flag.max().y(), 40.0 - lift));
    CHECK(close(below.flag.min().y(), 40.0 + lift));
    CHECK((above.text.min().y() + above.text.max().y()) / 2.0 < 40.0 - lift);
    CHECK((below.text.min().y() + below.text.max().y()) / 2.0 > 40.0 + lift);
    // Over the wire it points along it, from its anchor.
    CHECK(close(over.flag.min().x(), 40.0));
    CHECK(close(over.flag.min().y() + over.flag.max().y(), 80.0));
    CHECK(over.text.min().y() < 40.0);
    CHECK(over.text.max().y() > 40.0);
    for (const auto* label : {&above, &over, &below}) {
        CHECK(label->text.min().x() > label->flag.max().x());
    }
    // Justified right, it extends left.
    CHECK(placed(180, " (justify right bottom)").text.max().x() < 40.0);
    CHECK(placed(0, " (justify right top)").text.max().x() < 40.0);

    // Upright: left of the wire and up, right of it and down, or over it.
    for (const int angle : {90, 270}) {
        const auto left = placed(angle, " (justify left)"), middle = placed(angle, ""), right = placed(angle, " (justify right)");
        CHECK(close(left.flag.max().x(), 40.0 - lift));
        CHECK(left.text.max().y() < left.flag.min().y());
        CHECK(close(right.flag.min().x(), 40.0 + lift));
        CHECK(right.text.min().y() > right.flag.max().y());
        CHECK(close(middle.flag.min().x() + middle.flag.max().x(), 80.0));
    }
}

TEST_CASE("schematic drawing: a local label is on the side of its wire that its text is justified to") {
    // The box of its text about its anchor, on a wire or on none.
    const auto placed = [](int angle, const std::string& justify, bool wire = true) {
        const std::string wires = "(wire (pts (xy 20 40) (xy 60 40)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000031\"))"
                                  "(wire (pts (xy 40 20) (xy 40 60)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000032\"))";
        const auto operations = drawn(gates("(label \"NET\" (at 40 40 " + std::to_string(angle) + ") (effects (font (size 1.27 1.27))" + justify +
                                            ") (uuid \"a0000000-0000-4000-8000-000000000030\"))" + (wire ? wires : "")));
        const auto* text = shown(operations, "NET");
        REQUIRE(text != nullptr);
        const Vector2d a = qicad::geo::transformPoint(text->matrix, Vector2d(0.0, 0.0)) - Vector2d(40.0, 40.0);
        const Vector2d b = qicad::geo::transformPoint(text->matrix, Vector2d(1.0, 1.0)) - Vector2d(40.0, 40.0);
        return qicad::geo::Box2d{Vector2d(std::min(a.x(), b.x()), std::min(a.y(), b.y())), Vector2d(std::max(a.x(), b.x()), std::max(a.y(), b.y()))};
    };
    const auto middle = [](const qicad::geo::Box2d& box) { return (box.min() + box.max()) * 0.5; };
    for (const int angle : {0, 180}) {
        CHECK(middle(placed(angle, " (justify left bottom)")).y() < -0.5);
        CHECK(std::abs(middle(placed(angle, " (justify left)")).y()) < 0.3);
        CHECK(middle(placed(angle, " (justify left top)")).y() > 0.5);
        CHECK(placed(angle, " (justify left bottom)").min().x() > -0.2);
        CHECK(placed(angle, " (justify right bottom)").max().x() < 0.2);
        CHECK(std::abs(middle(placed(angle, " (justify bottom)")).x()) < 0.2);
        // On no wire it is above its anchor, however justified.
        CHECK(middle(placed(angle, " (justify left top)", false)).y() < -0.5);
    }
    for (const int angle : {90, 270}) {
        const auto left = placed(angle, " (justify left top)"), over = placed(angle, " (justify top)"), right = placed(angle, " (justify right top)");
        CHECK(middle(left).x() < -0.5);
        CHECK(left.max().y() < 0.2);
        CHECK(std::abs(middle(over).x()) < 0.3);
        CHECK(std::abs(middle(over).y()) < 0.2);
        CHECK(middle(right).x() > 0.5);
        CHECK(right.min().y() > -0.2);
    }
}

TEST_CASE("schematic drawing: labels lying along a symbol's pin stand on it as on a wire") {
    // L:Gate's pin 1, turned a quarter, runs up from (10, 20) to (10, 18).
    const auto placed = [](const std::string& kind, int angle, const std::string& justify) {
        const std::string label = "(" + kind + " \"NET\"" + (kind == "label" ? "" : " (shape input)") + " (at 10 20 " + std::to_string(angle) +
                                  ") (effects (font (size 1.27 1.27)) (justify " + justify + ")) (uuid \"a0000000-0000-4000-8000-000000000030\"))";
        const auto operations = drawn(gates(placedGate("L:Gate", "(unit 1) (body_style 1)") + label));
        const auto* text = shown(operations, "NET");
        REQUIRE(text != nullptr);
        return qicad::geo::transformPoint(text->matrix, Vector2d(0.5, 0.5)) - Vector2d(10.0, 20.0);
    };
    for (const std::string kind : {"label", "global_label", "hierarchical_label"}) {
        // Reading up over the pin: left of it, or right of it and down.
        CHECK(placed(kind, 90, "left").x() < -0.5);
        CHECK(placed(kind, 90, "right").x() > 0.5);
        CHECK(placed(kind, 90, "right").y() > 0.5);
    }
    // Reading away from its end, on no line: as ever.
    CHECK(std::abs(placed("global_label", 270, "right").x()) < 0.3);
    CHECK(std::abs(placed("hierarchical_label", 270, "right").x()) < 0.3);
}

TEST_CASE("schematic drawing: labels standing on wires cover the wires and labels above them") {
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    const auto label = [](const std::string& name, int y) {
        return "(global_label \"" + name + "\" (shape input) (at 40 " + std::to_string(y) +
               " 0) (effects (font (size 1.27 1.27))) (uuid \"a0000000-0000-4000-8000-0000000000" + std::to_string(y) + "\"))" +
               "(wire (pts (xy 30 " + std::to_string(y) + ") (xy 60 " + std::to_string(y) +
               ")) (stroke (width 0) (type default)) (uuid \"b0000000-0000-4000-8000-0000000000" + std::to_string(y) + "\"))";
    };
    // The lower comes first in the document.
    const auto operations = drawn(gates(label("LOWER", 42) + label("UPPER", 40)));
    std::vector<std::string> order;
    std::vector<std::size_t> backings;
    std::size_t lastWire = 0;
    std::optional<qicad::Color4f> current;
    for (std::size_t i = 0; i < operations.size(); ++i) {
        if (const auto* set = std::get_if<DrawnPage::SetColour>(&operations[i])) {
            current = set->color;
        } else if (const auto* text = std::get_if<DrawnPage::Text>(&operations[i])) {
            if (text->text == "LOWER" || text->text == "UPPER") {
                order.push_back(text->text);
            }
        } else if (std::holds_alternative<DrawnPage::Stroke>(operations[i]) && current == styles.wire.color) {
            lastWire = i;
        } else if (std::holds_alternative<DrawnPage::Fill>(operations[i]) && current && std::abs(current->a() - 0.6f) < 1e-6f) {
            CHECK(current->r() == styles.background.color.r());
            backings.push_back(i);
        }
    }
    CHECK((order == std::vector<std::string>{"UPPER", "LOWER"}));
    REQUIRE(backings.size() == 2);
    CHECK(lastWire < backings.front());
}

TEST_CASE("schematic drawing: a DNP symbol is dimmed and crossed") {
    const auto operations = drawn(page("yes"));
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    // Its outline is desaturated (HSL lightness) and mixed equally with the background.
    CHECK(firstColour(operations, styles.bodyOutline.color) == operations.size());
    const qicad::Color4f c = styles.bodyOutline.color;
    const qicad::Color4f bg = styles.background.color;
    const float lightness = (std::max({c.r(), c.g(), c.b()}) + std::min({c.r(), c.g(), c.b()})) / 2.0f;
    const qicad::Color4f dimmed((lightness + bg.r()) / 2.0f, (lightness + bg.g()) / 2.0f, (lightness + bg.b()) / 2.0f, c.a());
    CHECK(firstColour(operations, dimmed) < operations.size());
    // The cross is part of the symbol: two 18 mil strokes in the DNP style,
    // before the labels drawn after symbols.
    const auto cross = firstColour(operations, styles.dnp.color);
    REQUIRE(cross + 2 < operations.size());
    CHECK(cross < firstColour(operations, styles.localLabel.color));
    CHECK(std::abs(std::get<DrawnPage::Stroke>(operations[cross + 1]).width - 18 * 0.0254) < 1e-12);
    CHECK(std::holds_alternative<DrawnPage::Stroke>(operations[cross + 2]));
}

TEST_CASE("schematic drawing: the drawing transform maps every item") {
    qicad::Environment environment;
    environment.stylesheet.edit().schematic.drawing.transform = qicad::geo::scaleMatrix(Vector2d(2.0, 2.0));
    const auto operations = drawn(page("no"), environment);
    const auto* wire = strokeIn(operations, qicad::Stylesheet().schematic.wire.color, Vector2d(10.0, 0.0));
    REQUIRE(wire != nullptr);
    CHECK(std::abs(wire->width - 2.0 * qicad::Stylesheet().schematic.wire.strokeWidth) < 1e-12);
}

namespace {

    namespace fs = std::filesystem;

    /// A sheet symbol named `name`, with uuid `uuid`, placing `file` as page `page`.
    std::string placedSheet(const std::string& uuid, const std::string& name, const std::string& file, const std::string& page, const std::string& pins = "") {
        const std::string effects = "(effects (font (size 1.27 1.27)))";
        return "(sheet (at 50 50) (size 20 10) (uuid \"" + uuid + "\")" + pins +
               " (property \"Sheetname\" \"" + name + "\" (at 50 49 0) " + effects + ")"
               " (property \"Sheetfile\" \"" + file + "\" (at 50 61 0) " + effects + ")"
               " (instances (project \"p\" (path \"" + rootPath + "\" (page \"" + page + "\")))))";
    }

    /// A directory holding `child.kicad_sch` (A3, a gate that is U1 in the
    /// root's sheet S1 and U2 in S2, and text showing its page values), and a
    /// root (A4, page 1) placing it as S1 (page 2) and S2 (page 3).
    struct Hierarchy {
        fs::path directory = fs::temp_directory_path() / "qicad_schematic_pages_test";
        qicad::Schematic root;
        qicad::Environment environment;

        explicit Hierarchy(const std::string& more = "", const std::string& childMore = "", const std::string& pins = "") {
            fs::remove_all(directory);
            fs::create_directories(directory);
            const std::string effects = "(effects (font (size 1.27 1.27)))";
            const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
            const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";
            auto child = gates("(text \"page ${#} of ${##} in ${SHEETNAME}\" (at 0 40 0) " + effects +
                                   " (uuid \"c0000000-0000-4000-8000-000000000001\"))"
                                   "(symbol (lib_id \"L:Gate\") (at 10 20 0) (unit 1) (body_style 1)"
                                   " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)"
                                   " (uuid \"c0000000-0000-4000-8000-000000000002\")"
                                   " (property \"Reference\" \"U?\" (at 10 15 0) " +
                                   effects +
                                   ")"
                                   " (instances (project \"p\" (path \"" +
                                   s1 +
                                   "\" (reference \"U1\") (unit 1))"
                                   " (path \"" +
                                   s2 + "\" (reference \"U2\") (unit 1)))))" + childMore,
                               "20261130", "A3");
            REQUIRE_OK(child.write(directory / "child.kicad_sch"));
            root = gates(placedSheet("b0000000-0000-4000-8000-000000000001", "S1", "child.kicad_sch", "2", pins) +
                         placedSheet("b0000000-0000-4000-8000-000000000002", "S2", "child.kicad_sch", "3", pins) + more +
                         "(sheet_instances (path \"/\" (page \"1\")))");
            environment.projectPath = directory / "p.kicad_pro";
            environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
        }
        ~Hierarchy() { fs::remove_all(directory); }
    };

}  // namespace

TEST_CASE("schematic drawing: a page for each use of a sheet, in hierarchy order") {
    Hierarchy hierarchy;
    const auto drawing = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    REQUIRE(drawing->pages.size() == 3);
    const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
    const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";
    CHECK(drawing->pages[0].name == rootPath);
    CHECK(drawing->pages[1].name == s1);
    CHECK(drawing->pages[2].name == s2);
    CHECK(drawing->pages[0].title == "/");
    CHECK(drawing->pages[1].title == "/S1/");
    CHECK(drawing->pages[2].title == "/S2/");

    // Each page its own document's paper: the root A4, the sheets A3, landscape.
    constexpr double points = 72.0 / 25.4;
    CHECK(std::abs(drawing->pages[0].width - 297.0 * points) < 1e-6);
    CHECK(std::abs(drawing->pages[0].height - 210.0 * points) < 1e-6);
    CHECK(std::abs(drawing->pages[1].width - 420.0 * points) < 1e-6);
    CHECK(std::abs(drawing->pages[1].height - 297.0 * points) < 1e-6);
    CHECK(drawing->pages[1].mapping.scale == points);

    // Each use shows its own page values and references.
    CHECK(shown(drawing->pages[1].operations, "page 2 of 3 in S1") != nullptr);
    CHECK(shown(drawing->pages[2].operations, "page 3 of 3 in S2") != nullptr);
    CHECK(shown(drawing->pages[1].operations, "U1A") != nullptr);
    CHECK(shown(drawing->pages[1].operations, "U2A") == nullptr);
    CHECK(shown(drawing->pages[2].operations, "U2A") != nullptr);
    CHECK(shown(drawing->pages[2].operations, "U1A") == nullptr);
    CHECK(drawing->background == hierarchy.environment.stylesheet->schematic.background.color);
}

TEST_CASE("schematic drawing: a sheet's pages follow it, those of one number as it is written") {
    const test::NumberedSheets sheets("drawing");
    const auto drawing = qicad::detail::drawSchematic(sheets.root, sheets.environment);
    REQUIRE(drawing.has_value());
    std::vector<std::string> titles;
    for (const auto& page : drawing->pages) {
        titles.push_back(page.title);
    }
    // B, page 03, is before A, page 3, though below it on the root; N follows B, though its number is the lowest.
    CHECK((titles == std::vector<std::string>{"/", "/B/", "/B/N/", "/A/"}));
    // A reference is still looked for by page number, as ERC and netlists do.
    CHECK(shown(drawing->pages[0].operations, "R9 is on N") != nullptr);
}

TEST_CASE("schematic drawing: page numbers are repaired, and count across the whole hierarchy") {
    // With A's page number, or none, B has the first one free: 2.
    for (const char* page : {"3", ""}) {
        test::NumberedSheets sheets("drawing", page);
        const std::string effects = "(effects (font (size 1.27 1.27)))";
        const auto global = qicad::Schematic::parse(
            "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-00000000000f\")"
            " (paper \"A4\") (global_label \"G\" (shape input) (at 90 20 0) " +
            effects + " (uuid \"e0000000-0000-4000-8000-00000000000f\") (property \"Intersheetrefs\"" + " \"${INTERSHEET_REFS}\" (at 100 20 0) " + effects +
            ")) (text \"page ${#}\" (at 90 30 0) " + effects + " (uuid \"e0000000-0000-4000-8000-00000000000e\")))");
        REQUIRE_OK(global);
        const auto added = [&](qicad::Schematic& schematic) {
            REQUIRE_OK(schematic.transaction("Add", [&](auto& m) {
                for (const auto& item : global->items()) {
                    m.addItem(item);
                }
            }));
        };
        added(sheets.root);
        for (const char* file : {"a.kicad_sch", "b.kicad_sch", "n.kicad_sch"}) {
            auto child = qicad::Schematic::read(sheets.directory / file);
            REQUIRE_OK(child);
            added(*child);
            REQUIRE_OK(child->write(sheets.directory / file));
        }
        const auto worksheet = qicad::Worksheet::parse(
            "(kicad_wks (version 20231118) (generator test) (setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15)"
            " (left_margin 10) (right_margin 10) (top_margin 10) (bottom_margin 10))"
            " (tbtext \"the first\" (name \"\") (pos 50 20) (option page1only)) (tbtext \"another\" (name \"\") (pos 50 20) (option notonpage1)))");
        REQUIRE_OK(worksheet);
        sheets.environment.stylesheet.edit().worksheet = worksheet->content();

        const auto drawing = qicad::detail::drawSchematic(sheets.root, sheets.environment);
        REQUIRE(drawing.has_value());
        REQUIRE(drawing->pages.size() == 4);
        const std::vector<std::pair<std::string, std::string>> expected{{"/", "page 5"}, {"/B/", "page 2"}, {"/B/N/", "page 1"}, {"/A/", "page 3"}};
        for (std::size_t at = 0; at < expected.size(); ++at) {
            const auto& drawn = drawing->pages[at];
            CHECK(drawn.title == expected[at].first);
            CHECK(shown(drawn.operations, expected[at].second) != nullptr);
            // By page number, though the pages are not.
            CHECK(shown(drawn.operations, "[1,2,3,5]") != nullptr);
            // N, page 1, is the first page, though it is plotted third.
            CHECK((shown(drawn.operations, "the first") != nullptr) == (at == 2));
            CHECK((shown(drawn.operations, "another") != nullptr) == (at != 2));
        }
        CHECK(drawing->outline[0].title == "Root (Page 5)");
    }
}

TEST_CASE("schematic drawing: sheet symbols link to their pages, and the outline nests sheets and symbols") {
    Hierarchy hierarchy;
    const auto drawing = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
    const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";

    // Each sheet symbol's box, on the root, leads to its own use's page.
    const auto& links = drawing->pages[0].annotations;
    REQUIRE(links.size() == 2);
    const auto* first = std::get_if<qicad::detail::DrawnPage::PageLink>(&links[0]);
    const auto* second = std::get_if<qicad::detail::DrawnPage::PageLink>(&links[1]);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->page == s1);
    CHECK(second->page == s2);
    CHECK(first->box.min() == qicad::Vector2d(50, 50));
    CHECK(first->box.max() == qicad::Vector2d(70, 60));
    CHECK(drawing->pages[1].annotations.empty());

    // Pages titled by sheet name and page, the root `Root`, its sheets under
    // it, each with its own use's symbol zoomed to.
    REQUIRE(drawing->outline.size() == 1);
    const auto& root = drawing->outline[0];
    CHECK(root.title == "Root (Page 1)");
    CHECK(root.page == 0);
    CHECK(!root.box);
    REQUIRE(root.children.size() >= 2);
    CHECK(root.children[0].title == "S1 (Page 2)");
    CHECK(root.children[0].page == 1);
    CHECK(root.children[1].title == "S2 (Page 3)");
    CHECK(root.children[1].page == 2);
    // Each page's symbols in a group leading to the page, each to its box.
    REQUIRE(!root.children[0].children.empty());
    const auto& symbols = root.children[0].children[0];
    CHECK(symbols.title == "Symbols");
    CHECK(!symbols.box);
    REQUIRE(symbols.children.size() == 1);
    CHECK(symbols.children[0].title.starts_with("U1"));
    CHECK(symbols.children[0].page == 1);
    REQUIRE(symbols.children[0].box.has_value());
    REQUIRE(!root.children[1].children.empty());
    REQUIRE(!root.children[1].children[0].children.empty());
    CHECK(root.children[1].children[0].children[0].title.starts_with("U2"));

    const auto pdf = hierarchy.root.pdfData(hierarchy.environment);
    REQUIRE(pdf.has_value());
    const std::string text(pdf->begin(), pdf->end());
    CHECK(text.find("/Subtype /Link /Rect [") != std::string::npos);
    CHECK(text.find("/Dest (" + s1 + ") >>") != std::string::npos);
    CHECK(text.find("/Title (S1 \\(Page 2\\))") != std::string::npos);
    CHECK(text.find("/Outlines") != std::string::npos);
}

TEST_CASE("schematic drawing: hierarchical labels lead to the parent page, sheet pins to their sheet's page") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto uuid = [](int n) { return " (uuid \"d0000000-0000-4000-8000-00000000000" + std::to_string(n) + "\"))"; };
    // On the child: local labels A, B; a global G; hierarchical labels H and C.
    const std::string child = "(label \"A\" (at 100 100 0) " + effects + uuid(1) + "(label \"B\" (at 200 100 0) " + effects + uuid(3) +
                              "(global_label \"G\" (shape input) (at 100 150 0) " + effects + uuid(4) +
                              "(hierarchical_label \"H\" (shape input) (at 100 200 0) " + effects + uuid(5) +
                              "(hierarchical_label \"C\" (shape input) (at 100 250 0) " + effects + uuid(8);
    // On the root: a global G, and a pin H on each sheet.
    const std::string pins = " (pin \"H\" input (at 50 55 180) " + effects + " (uuid \"d0000000-0000-4000-8000-000000000006\"))";
    Hierarchy hierarchy("(global_label \"G\" (shape input) (at 20 20 0) " + effects + uuid(7), child, pins);
    const auto drawing = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
    const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";
    using Link = qicad::detail::DrawnPage::PageLink;
    const auto links = [&](std::size_t page) {
        std::vector<Link> out;
        for (const auto& a : drawing->pages[page].annotations) {
            if (const auto* l = std::get_if<Link>(&a)) {
                out.push_back(*l);
            }
        }
        return out;
    };
    const auto near = [](const qicad::geo::Box2d& box, double x, double y) { return box.min().x() <= x && x <= box.max().x() && box.min().y() <= y + 2 && y - 2 <= box.max().y(); };

    // S1's page: each hierarchical label leads to the root page; nothing else leads anywhere.
    const auto onS1 = links(1);
    REQUIRE(onS1.size() == 2);
    CHECK(onS1[0].page == drawing->pages[0].name);
    CHECK(onS1[1].page == drawing->pages[0].name);
    CHECK(near(onS1[0].box, 101, 200));

    // The root: the two sheets, then each sheet's pin, each to its own use's page.
    const auto onRoot = links(0);
    REQUIRE(onRoot.size() == 4);
    CHECK(onRoot[0].page == s1);
    CHECK(onRoot[1].page == s2);
    CHECK(onRoot[2].page == s1);
    CHECK(onRoot[3].page == s2);
    CHECK(near(onRoot[2].box, 51, 55));

    // The child's outline: its hierarchical labels, sorted, before its symbols.
    const auto& page = drawing->outline[0].children[0];
    REQUIRE(page.children.size() == 2);
    CHECK(page.children[0].title == "Hierarchical Labels");
    REQUIRE(page.children[0].children.size() == 2);
    CHECK(page.children[0].children[0].title == "C");
    CHECK(page.children[0].children[1].title == "H");
    CHECK(page.children[1].title == "Symbols");
}

TEST_CASE("schematic drawing: a sheet that cannot be read fails the drawing") {
    Hierarchy hierarchy(placedSheet("b0000000-0000-4000-8000-000000000003", "Gone", "missing.kicad_sch", "4"));
    CHECK(!qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment).has_value());
}

TEST_CASE("schematic drawing: pdfData writes a page for each use, named by its instance path") {
    Hierarchy hierarchy;
    const auto pdf = hierarchy.root.pdfData(hierarchy.environment);
    REQUIRE(pdf.has_value());
    const std::string text(pdf->begin(), pdf->end());
    CHECK(text.starts_with("%PDF-1.4\n"));
    CHECK(text.find("/Count 3") != std::string::npos);
    CHECK(text.find("/Dests") != std::string::npos);

    Hierarchy broken(placedSheet("b0000000-0000-4000-8000-000000000003", "Gone", "missing.kicad_sch", "4"));
    CHECK(!broken.root.pdfData(broken.environment).has_value());
}

TEST_CASE("schematic drawing: a symbol's background fills lie under its common artwork") {
    // The text is in common unit 0, before unit 1's filled box in the file.
    const std::string text =
        "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\")"
        "(lib_symbols (symbol \"L:Box\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
        " (symbol \"Box_0_1\" (text \"LABEL\" (at 0 0 0) (effects (font (size 1 1)))))"
        " (symbol \"Box_1_1\" (rectangle (start -5 5) (end 5 -5) (stroke (width 0) (type default)) (fill (type background))))))"
        "(symbol (lib_id \"L:Box\") (at 50 50 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)"
        " (uuid \"a0000000-0000-4000-8000-000000000002\")))";
    const auto schematic = qicad::Schematic::parse(text);
    REQUIRE(schematic.has_value());
    const auto operations = drawn(*schematic);
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    REQUIRE(styles.bodyFill.color != styles.bodyOutline.color);
    const auto fill = firstColour(operations, styles.bodyFill.color);
    std::size_t label = operations.size();
    for (std::size_t i = 0; i < operations.size(); ++i) {
        if (const auto* t = std::get_if<DrawnPage::Text>(&operations[i]); t != nullptr && t->text == "LABEL") {
            label = i;
            break;
        }
    }
    REQUIRE(fill < operations.size());
    REQUIRE(label < operations.size());
    CHECK(fill < label);
}

namespace {

    std::string wireBetween(double x0, double y0, double x1, double y1, const std::string& type, int id) {
        return "(wire (pts (xy " + std::to_string(x0) + " " + std::to_string(y0) + ") (xy " + std::to_string(x1) + " " + std::to_string(y1) +
               ")) (stroke (width 0) (type " + type + ")) (uuid \"b0000000-0000-4000-8000-0000000000" + std::to_string(10 + id) + "\"))";
    }

    qicad::Project hopProject(std::int64_t choice) {
        qicad::project::Content content;
        content.schematicSettings.emplace();
        content.schematicSettings->drawing.emplace();
        content.schematicSettings->drawing->hopOverSizeChoice = choice;
        return qicad::Project{std::move(content)};
    }

    /// Every edge stroked in `operations`.
    std::vector<qicad::geo::BRep2d::Edge> strokedEdges(const std::vector<DrawnPage::Operation>& operations) {
        std::vector<qicad::geo::BRep2d::Edge> edges;
        for (const auto& operation : operations) {
            if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation)) {
                if (const auto* shape = std::get_if<qicad::geo::BRep2d>(&stroke->shape)) {
                    for (const auto& loop : shape->loops) {
                        edges.insert(edges.end(), loop.edges.begin(), loop.edges.end());
                    }
                }
            }
        }
        return edges;
    }

    std::vector<qicad::geo::Arc2d> arcs(const std::vector<qicad::geo::BRep2d::Edge>& edges) {
        std::vector<qicad::geo::Arc2d> out;
        for (const auto& edge : edges) {
            if (const auto* arc = std::get_if<qicad::geo::Arc2d>(&edge)) {
                out.push_back(*arc);
            }
        }
        return out;
    }

}  // namespace

TEST_CASE("schematic drawing: a horizontal wire hops a vertical one, bulging up") {
    // A horizontal wire drawn right to left, crossing a vertical one at (5, 0).
    const auto schematic = gates(wireBetween(10, 0, 0, 0, "default", 0) + wireBetween(5, -5, 5, 5, "default", 1));
    const qicad::Project project = hopProject(3);  // medium: 6 x 6 mil
    qicad::Environment environment;
    environment.project = &project;
    const auto found = arcs(strokedEdges(drawn(schematic, environment)));
    REQUIRE(found.size() == 1);
    const double radius = 6.0 * 6.0 * 0.0254;
    CHECK(std::abs(found[0].radius - radius) < 1e-12);
    CHECK(near(found[0].center, Vector2d(5.0, 0.0)));
    // From C - R u to C + R u (u is -x), through C + R(sin 0, -cos 0): up.
    CHECK(near(found[0].startPoint(), Vector2d(5.0 + radius, 0.0)));
    CHECK(near(found[0].endPoint(), Vector2d(5.0 - radius, 0.0)));
    CHECK(near(found[0].midPoint(), Vector2d(5.0, -radius)));
}

TEST_CASE("schematic drawing: no hop without a size, when turned off, or at a T or shared end") {
    const auto crossing = gates(wireBetween(0, 0, 10, 0, "default", 0) + wireBetween(5, -5, 5, 5, "default", 1));
    const qicad::Project none = hopProject(0);
    const qicad::Project bad = hopProject(9);
    const qicad::Project large = hopProject(4);
    qicad::Environment environment;
    CHECK(arcs(strokedEdges(drawn(crossing, environment))).empty());
    environment.project = &none;
    CHECK(arcs(strokedEdges(drawn(crossing, environment))).empty());
    environment.project = &bad;
    CHECK(arcs(strokedEdges(drawn(crossing, environment))).empty());
    environment.project = &large;
    CHECK(arcs(strokedEdges(drawn(crossing, environment))).size() == 1);
    environment.stylesheet.edit().schematic.drawing.hopOvers = false;
    CHECK(arcs(strokedEdges(drawn(crossing, environment))).empty());
    environment.stylesheet.edit().schematic.drawing.hopOvers = true;

    const auto tee = gates(wireBetween(0, 0, 10, 0, "default", 0) + wireBetween(5, 0, 5, 5, "default", 1) + wireBetween(10, 0, 10, 5, "default", 2));
    CHECK(arcs(strokedEdges(drawn(tee, environment))).empty());
}

TEST_CASE("schematic drawing: of crossing diagonals the one rising to the right hops") {
    // (0, 10) to (10, 0) rises to the right (dy/dx < 0 with y down).
    const auto schematic = gates(wireBetween(0, 0, 10, 10, "default", 0) + wireBetween(0, 10, 10, 0, "default", 1));
    const qicad::Project project = hopProject(2);
    qicad::Environment environment;
    environment.project = &project;
    const auto found = arcs(strokedEdges(drawn(schematic, environment)));
    REQUIRE(found.size() == 1);
    const double radius = 4.0 * 6.0 * 0.0254;
    const Vector2d u = Vector2d(1.0, -1.0) / std::sqrt(2.0);
    CHECK(near(found[0].startPoint(), Vector2d(5.0, 5.0) - u * radius));
    CHECK(near(found[0].endPoint(), Vector2d(5.0, 5.0) + u * radius));
    // t = 135 degrees reduced to [0, pi): the bulge is to (sin t, -cos t).
    const double t = 3.0 * std::numbers::pi / 4.0;
    CHECK(near(found[0].midPoint(), Vector2d(5.0, 5.0) + Vector2d(std::sin(t), -std::cos(t)) * radius));
}

TEST_CASE("schematic drawing: a dashed wire's bridges are solid, its pieces dashed afresh") {
    const auto schematic = gates(wireBetween(0, 0, 20, 0, "dash", 0) + wireBetween(5, -5, 5, 5, "default", 1) + wireBetween(5.1, -5, 5.1, 5, "default", 2));
    const qicad::Project project = hopProject(5);  // overlapping bridges, kept whole
    qicad::Environment environment;
    environment.project = &project;
    const auto operations = drawn(schematic, environment);
    std::size_t dashedLines = 0;
    std::size_t solidArcs = 0;
    for (const auto& operation : operations) {
        if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation)) {
            const auto& loops = std::get<qicad::geo::BRep2d>(stroke->shape).loops;
            if (loops.size() == 1 && loops[0].edges.size() == 1) {
                if (std::holds_alternative<qicad::geo::Arc2d>(loops[0].edges[0])) {
                    solidArcs += stroke->style.dashes.empty() ? 1U : 0U;
                } else if (!stroke->style.dashes.empty()) {
                    ++dashedLines;
                }
            }
        }
    }
    CHECK(solidArcs == 2);
    CHECK(dashedLines == 3);
}

TEST_CASE("schematic drawing: dashes and pin decorations as the documents size them") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto schematic = gates("(polyline (pts (xy 0 50) (xy 10 50)) (stroke (width 0.2) (type dash_dot)) (fill (type none))"
                                 " (uuid \"a0000000-0000-4000-8000-000000000030\"))");
    const auto operations = drawn(schematic);
    const DrawnPage::Stroke* dashed = nullptr;
    for (const auto& operation : operations) {
        if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation); stroke != nullptr && !stroke->style.dashes.empty()) {
            dashed = stroke;
        }
    }
    REQUIRE(dashed != nullptr);
    // Dash 0.2 * (12 - 1), gap 0.2 * (3 + 1), dot a fifth of the width.
    REQUIRE(dashed->style.dashes.size() == 4U);
    CHECK(std::abs(dashed->style.dashes[0] - 2.2) < 1e-12);
    CHECK(std::abs(dashed->style.dashes[1] - 0.8) < 1e-12);
    CHECK(std::abs(dashed->style.dashes[2] - 0.04) < 1e-12);

    // An inverted pin: its circle of radius half the number size, touching
    // the body end, and its line from the circle's far side.
    const auto inverted = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\")"
        "(lib_symbols (symbol \"L:Inv\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
        " (symbol \"Inv_1_1\" (pin input inverted (at 0 0 0) (length 5) (name \"\" " +
        effects + ") (number \"1\" " + effects +
        ")))))"
        "(symbol (lib_id \"L:Inv\") (at 100 100 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)"
        " (uuid \"a0000000-0000-4000-8000-000000000002\")))");
    REQUIRE(inverted.has_value());
    const auto pinOperations = drawn(*inverted);
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    std::optional<qicad::Color4f> current;
    std::vector<qicad::geo::Box2d> boxes;
    for (const auto& operation : pinOperations) {
        if (const auto* set = std::get_if<DrawnPage::SetColour>(&operation)) {
            current = set->color;
        } else if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation); stroke != nullptr && current == styles.pin.color) {
            boxes.push_back(std::get<qicad::geo::BRep2d>(stroke->shape).boundingBox());
        }
    }
    REQUIRE(boxes.size() == 2U);
    // The anchor at x 100, the body end at x 105; the circle spans 103.73 to 105.
    CHECK(std::abs(boxes[0].min().x() - 100.0) < 1e-9);
    CHECK(std::abs(boxes[0].max().x() - (105.0 - 1.27)) < 1e-9);
    CHECK(std::abs(boxes[1].min().x() - (105.0 - 1.27)) < 1e-6);
    CHECK(std::abs(boxes[1].max().x() - 105.0) < 1e-6);
}

TEST_CASE("schematic drawing: the worksheet and intersheet references") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto global = [&](int n) {
        return "(global_label \"G\" (shape input) (at 20 20 0) " + effects + " (uuid \"e0000000-0000-4000-8000-00000000000" + std::to_string(n) +
               "\") (property \"Intersheetrefs\" \"${INTERSHEET_REFS}\" (at 40 20 0) " + effects + "))";
    };
    Hierarchy hierarchy(global(1) + global(2), global(3));
    const auto drawing = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    const auto texts = [&](std::size_t page) {
        std::vector<std::string> out;
        for (const auto& operation : drawing->pages[page].operations) {
            if (const auto* line = std::get_if<DrawnPage::Text>(&operation)) {
                out.push_back(line->text);
            }
        }
        return out;
    };
    const auto has = [](const std::vector<std::string>& list, const std::string& text) { return std::ranges::find(list, text) != list.end(); };
    // Every page with a G, each once, by its stored page number.
    CHECK(has(texts(0), "[1,2,3]"));
    CHECK(has(texts(2), "[1,2,3]"));
    // The built-in worksheet, its variables the page's.
    CHECK(has(texts(0), "Id: 1/3"));
    CHECK(has(texts(1), "Id: 2/3"));
    CHECK(has(texts(1), "Sheet: /S1/"));
    CHECK(has(texts(1), "Size: A3"));
    CHECK(has(texts(0), "A"));  // the coordinate band
    // Turned off by the stylesheet.
    hierarchy.environment.stylesheet.edit().schematic.drawing.worksheet = false;
    const auto bare = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(bare.has_value());
    for (const auto& operation : bare->pages[0].operations) {
        if (const auto* line = std::get_if<DrawnPage::Text>(&operation)) {
            CHECK(!line->text.starts_with("Id: "));
        }
    }
}

TEST_CASE("schematic drawing: directive stems and sheet-pin flags point as documented") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    // A directive label at angle 0 has its stem upward.
    const auto directive = gates("(directive_label \"D\" (length 2.54) (shape round) (at 40 40 0) " + effects +
                                 " (uuid \"a0000000-0000-4000-8000-000000000040\"))");
    const auto operations = drawn(directive);
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    const auto* stem = strokeIn(operations, styles.directiveLabel.color, Vector2d(40.0, 40.0));
    REQUIRE(stem != nullptr);
    const auto box = std::get<qicad::geo::BRep2d>(stem->shape).boundingBox();
    CHECK(std::abs(box.min().y() - (40.0 - (2.54 - 0.508))) < 1e-9);
    CHECK(std::abs(box.min().x() - 40.0) < 1e-9);

    // A sheet pin facing left (180) on the sheet's left edge: its flag lies
    // inside the sheet, from the edge inward one text height.
    const auto sheet = gates(placedSheet("b0000000-0000-4000-8000-000000000009", "S", "child.kicad_sch", "2",
                                         " (pin \"P\" passive (at 50 55 180) " + effects + " (uuid \"d0000000-0000-4000-8000-000000000009\"))"));
    const auto sheetOperations = drawn(sheet);
    std::optional<qicad::Color4f> current;
    std::optional<qicad::geo::Box2d> flag;
    for (const auto& operation : sheetOperations) {
        if (const auto* set = std::get_if<DrawnPage::SetColour>(&operation)) {
            current = set->color;
        } else if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation); stroke != nullptr && current == styles.sheetPin.color && !flag) {
            flag = std::get<qicad::geo::BRep2d>(stroke->shape).boundingBox();
        }
    }
    REQUIRE(flag.has_value());
    CHECK(std::abs(flag->min().x() - 50.0) < 1e-9);
    CHECK(std::abs(flag->max().x() - 51.27) < 1e-9);
}

namespace {

    /// Whether anything in `operations` is drawn in `colour`.
    bool drawsIn(const std::vector<DrawnPage::Operation>& operations, const qicad::Color4f& colour) {
        std::optional<qicad::Color4f> current;
        for (const auto& operation : operations) {
            if (const auto* set = std::get_if<DrawnPage::SetColour>(&operation)) {
                current = set->color;
            } else if (current == colour &&
                       (std::holds_alternative<DrawnPage::Stroke>(operation) || std::holds_alternative<DrawnPage::Fill>(operation))) {
                return true;
            }
        }
        return false;
    }

    /// An environment whose stylesheet asks for KiCad's showing hidden labels.
    qicad::Environment visibleHiddenLabels() {
        qicad::Environment environment;
        environment.stylesheet.edit().schematic.drawing.kicadQuirks = {qicad::schematic::KiCadQuirk::VisibleHiddenLabels};
        return environment;
    }

}  // namespace

TEST_CASE("schematic drawing: a hidden label draws nothing, unless KiCad's quirk shows it whole") {
    const std::string hidden = "(effects (font (size 1.27 1.27)) (hide yes))";
    const auto field = [](const std::string& text, double y) {
        return " (property \"Note\" \"" + text + "\" (at 40 " + std::to_string(y) + " 0) (effects (font (size 1.27 1.27))))";
    };
    const auto uuid = [](int n) { return " (uuid \"a0000000-0000-4000-8000-00000000005" + std::to_string(n) + "\")"; };
    const auto schematic = gates("(label \"LOCAL\" (at 20 20 0) " + hidden + uuid(1) + field("LOCAL_NOTE", 22) + ")" +
                                 "(global_label \"GLOBAL\" (shape input) (at 20 40 0) " + hidden + uuid(2) + field("GLOBAL_NOTE", 42) +
                                 " (property \"Intersheetrefs\" \"${INTERSHEET_REFS}\" (at 30 40 0) (effects (font (size 1.27 1.27)))))" +
                                 "(hierarchical_label \"HIER\" (shape output) (at 20 60 0) " + hidden + uuid(3) + field("HIER_NOTE", 62) + ")" +
                                 "(directive_label \"\" (length 2.54) (shape round) (at 20 80 0) " + hidden + uuid(4) + field("DIRECTIVE_NOTE", 82) +
                                 ")");
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    const std::vector<std::pair<const char*, qicad::Color4f>> kinds{{"LOCAL", styles.localLabel.color},
                                                                     {"GLOBAL", styles.globalLabel.color},
                                                                     {"HIER", styles.hierarchicalLabel.color},
                                                                     {"DIRECTIVE", styles.directiveLabel.color}};

    // By default: no text, flag, frame, stem, mark or field.
    const auto none = drawn(schematic);
    for (const auto& [name, colour] : kinds) {
        CHECK(shown(none, name) == nullptr);
        CHECK(shown(none, std::string(name) + "_NOTE") == nullptr);
        CHECK(!drawsIn(none, colour));
    }
    CHECK(none.empty());

    // As KiCad draws them: every one whole, as if it were shown.
    const auto all = drawn(schematic, visibleHiddenLabels());
    for (const auto& [name, colour] : kinds) {
        if (std::string(name) != "DIRECTIVE") {
            CHECK(shown(all, name) != nullptr);
        }
        CHECK(shown(all, std::string(name) + "_NOTE") != nullptr);
        CHECK(drawsIn(all, colour));
    }
    // With the same frame as a shown global label's.
    const auto shownGlobal = drawn(gates("(global_label \"GLOBAL\" (shape input) (at 20 40 0) (effects (font (size 1.27 1.27)))" + uuid(2) + ")"));
    const auto frameOf = [&](const std::vector<DrawnPage::Operation>& operations) -> std::optional<qicad::geo::Box2d> {
        const auto first = firstColour(operations, styles.globalLabel.color);
        if (first + 1 >= operations.size() || !std::holds_alternative<DrawnPage::Stroke>(operations[first + 1])) {
            return std::nullopt;
        }
        return std::get<qicad::geo::BRep2d>(std::get<DrawnPage::Stroke>(operations[first + 1]).shape).boundingBox();
    };
    const auto frame = frameOf(shownGlobal);
    const auto quirkFrame = frameOf(all);
    REQUIRE(frame.has_value());
    REQUIRE(quirkFrame.has_value());
    CHECK((quirkFrame->min() - frame->min()).magnitude() < 1e-9);
    CHECK((quirkFrame->max() - frame->max()).magnitude() < 1e-9);
}

TEST_CASE("schematic drawing: a placed symbol's hide, which KiCad has not, is kept as unknown data and changes nothing") {
    const auto symbol = [&](const std::string& more) {
        return gates("(symbol (lib_id \"L:Gate\") (at 10 20 0) (unit 1) (body_style 1)"
                     " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp yes)" + more +
                     " (uuid \"a0000000-0000-4000-8000-000000000002\")"
                     " (property \"Reference\" \"U?\" (at 10 15 0) (effects (font (size 1.27 1.27))))"
                     " (instances (project \"p\" (path \"" + rootPath + "\" (reference \"U7\") (unit 1)))))");
    };
    const auto hidden = symbol(" (hide yes)");
    const auto written = hidden.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(hide yes)") != std::string::npos);
    // Drawn as a symbol without it is, with every quirk asked for or none.
    const auto operations = drawn(hidden);
    CHECK(shown(operations, "U7A") != nullptr);
    CHECK(operations.size() == drawn(symbol("")).size());
    qicad::Environment quirks;
    const auto all = qicad::schematic::allKiCadQuirks();
    quirks.stylesheet.edit().schematic.drawing.kicadQuirks = {all.begin(), all.end()};
    CHECK(drawn(hidden, quirks).size() == operations.size());
}

TEST_CASE("schematic drawing: a hidden sheet pin draws nothing and links nowhere, unless KiCad's quirk shows it whole") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const std::string hidden = "(effects (font (size 1.27 1.27)) (hide yes))";
    const std::string pins = " (pin \"SHOWN\" input (at 50 55 180) " + effects + " (uuid \"d0000000-0000-4000-8000-000000000061\"))" +
                             " (pin \"HIDDEN\" input (at 50 57 180) " + hidden + " (uuid \"d0000000-0000-4000-8000-000000000062\"))";
    const auto sheet = gates(placedSheet("b0000000-0000-4000-8000-000000000009", "S", "child.kicad_sch", "2", pins));
    const qicad::SchematicStyles styles = qicad::Stylesheet().schematic;
    // The flags lie inside the sheet's left edge, from y 54.365 to 55.635
    // and from 56.365 to 57.635.
    const auto flagNear = [&](const std::vector<DrawnPage::Operation>& operations, double y) {
        std::optional<qicad::Color4f> current;
        for (const auto& operation : operations) {
            if (const auto* set = std::get_if<DrawnPage::SetColour>(&operation)) {
                current = set->color;
            } else if (const auto* stroke = std::get_if<DrawnPage::Stroke>(&operation); stroke != nullptr && current == styles.sheetPin.color) {
                const auto box = std::get<qicad::geo::BRep2d>(stroke->shape).boundingBox();
                if (box.min().y() < y && y < box.max().y()) {
                    return true;
                }
            }
        }
        return false;
    };

    const auto none = drawn(sheet);
    CHECK(shown(none, "SHOWN") != nullptr);
    CHECK(flagNear(none, 55.0));
    CHECK(shown(none, "HIDDEN") == nullptr);
    CHECK(!flagNear(none, 57.0));

    const auto all = drawn(sheet, visibleHiddenLabels());
    CHECK(shown(all, "HIDDEN") != nullptr);
    CHECK(flagNear(all, 57.0));
}

TEST_CASE("schematic drawing: a hidden hierarchical label or sheet pin offers no link or outline entry, unless KiCad's quirk shows it") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const std::string hidden = "(effects (font (size 1.27 1.27)) (hide yes))";
    const std::string child = "(hierarchical_label \"H\" (shape input) (at 100 200 0) " + hidden + " (uuid \"d0000000-0000-4000-8000-000000000071\"))";
    const std::string pins = " (pin \"H\" input (at 50 55 180) " + hidden + " (uuid \"d0000000-0000-4000-8000-000000000072\"))";
    using Link = qicad::detail::DrawnPage::PageLink;
    const auto count = [](const qicad::detail::Drawing& drawing, std::size_t page) {
        return std::ranges::count_if(drawing.pages[page].annotations, [](const auto& a) { return std::holds_alternative<Link>(a); });
    };
    for (const bool quirk : {false, true}) {
        Hierarchy hierarchy("", child, pins);
        if (quirk) {
            hierarchy.environment.stylesheet.edit().schematic.drawing.kicadQuirks = {qicad::schematic::KiCadQuirk::VisibleHiddenLabels};
        }
        const auto drawing = qicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
        REQUIRE(drawing.has_value());
        // The root's two sheets, and each one's pin when it shows.
        CHECK(count(*drawing, 0) == (quirk ? 4 : 2));
        // The child's label, leading to the root.
        CHECK(count(*drawing, 1) == (quirk ? 1 : 0));
        const auto& page = drawing->outline[0].children[0];
        const bool listed = std::ranges::any_of(page.children, [](const auto& group) { return group.title == "Hierarchical Labels"; });
        CHECK(listed == quirk);
    }
}

namespace {

    /// The searchable lines of `operations` reading `text`.
    std::vector<qicad::detail::DrawnPage::Text> linesReading(const std::vector<qicad::detail::DrawnPage::Operation>& operations, const std::string& text) {
        std::vector<qicad::detail::DrawnPage::Text> out;
        for (const auto& operation : operations) {
            if (const auto* line = std::get_if<qicad::detail::DrawnPage::Text>(&operation); line != nullptr && line->text == text) {
                out.push_back(*line);
            }
        }
        return out;
    }

}  // namespace

TEST_CASE("schematic drawing: free text turns to the nearer of horizontal and vertical") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto operations = drawn(gates("(text \"tilted\" (at 10 10 30) " + effects + " (uuid \"e0000000-0000-4000-8000-000000000001\"))"
                                        "(text \"steep\" (at 10 30 60) " + effects + " (uuid \"e0000000-0000-4000-8000-000000000002\"))"));
    const auto tilted = linesReading(operations, "tilted");
    const auto steep = linesReading(operations, "steep");
    REQUIRE(tilted.size() == 1);
    REQUIRE(steep.size() == 1);
    const auto along = [](const qicad::detail::DrawnPage::Text& line) { return qicad::geo::transformDirection(line.matrix, Vector2d(1.0, 0.0)); };
    CHECK(std::abs(along(tilted[0]).y()) < 1e-9);
    CHECK(std::abs(along(steep[0]).x()) < 1e-9);
}

TEST_CASE("schematic drawing: lines of text are the stroke font's pitch apart") {
    const std::string effects = "(effects (font (size 1.27 1.27)) (justify left top))";
    const auto operations = drawn(gates("(text \"one\\ntwo\" (at 10 10 0) " + effects + " (uuid \"e0000000-0000-4000-8000-000000000003\"))"));
    const auto one = linesReading(operations, "one");
    const auto two = linesReading(operations, "two");
    REQUIRE(one.size() == 1);
    REQUIRE(two.size() == 1);
    const double pitch = (qicad::geo::transformPoint(two[0].matrix, Vector2d(0.0, 0.0)) - qicad::geo::transformPoint(one[0].matrix, Vector2d(0.0, 0.0))).magnitude();
    CHECK(std::abs(pitch - std::round(1.68 * 0.9583 * 1.27 / 1e-4) * 1e-4) < 1e-6);
}

TEST_CASE("schematic drawing: an overlapping DNP symbol's cross is drawn again") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto placed = [&](const std::string& id, double x, const std::string& dnp) {
        return "(symbol (lib_id \"L:Gate\") (at " + std::to_string(x) + " 20 0) (unit 1) (body_style 1)"
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp " + dnp + ")"
               " (uuid \"" + id + "\") (property \"Reference\" \"U1\" (at 10 15 0) " + effects + ")"
               " (instances (project \"p\" (path \"" + rootPath + "\" (reference \"U1\") (unit 1)))))";
    };
    const auto operations = drawn(gates(placed("e0000000-0000-4000-8000-000000000004", 10, "yes") + placed("e0000000-0000-4000-8000-000000000005", 10.5, "no")));
    const auto& styles = qicad::Stylesheet().schematic;
    std::size_t crosses = 0;
    std::optional<qicad::Color4f> current;
    for (const auto& operation : operations) {
        if (const auto* set = std::get_if<qicad::detail::DrawnPage::SetColour>(&operation)) {
            current = set->color;
        } else if (std::holds_alternative<qicad::detail::DrawnPage::Stroke>(operation) && current == styles.dnp.color) {
            ++crosses;
        }
    }
    // Two strokes a cross, drawn twice.
    CHECK(crosses == 4);
}

TEST_CASE("schematic drawing: a stacked pin's number as it asks to be shown") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto stacked = [&](const std::string& number, const std::string& more) {
        auto parsed = qicad::Schematic::parse(
            "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\")"
            "(lib_symbols (symbol \"L:S\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
            " (symbol \"S_1_1\" (pin input line (at 0 0 0) (length 5) (name \"NAME\" " +
            effects + ") (number \"" + number + "\" " + effects + ") " + more +
            "))))"
            "(symbol (lib_id \"L:S\") (at 100 100 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)"
            " (uuid \"a0000000-0000-4000-8000-000000000002\")))");
        REQUIRE_OK(parsed);
        return drawn(*parsed);
    };
    // The boxes of the icon's bars.
    const auto bars = [](const std::vector<DrawnPage::Operation>& operations) {
        std::vector<qicad::geo::Box2d> out;
        for (const auto& operation : operations) {
            if (const auto* bar = std::get_if<DrawnPage::Fill>(&operation)) {
                // Not a text's glyphs, which are filled too.
                const auto box = bar->shape.boundingBox();
                if (bar->shape.loops.size() == 1 && bar->shape.loops.front().edges.size() == 4 && std::abs(box.size().x() - 1.27 * 0.8) < 2e-4) {
                    out.push_back(box);
                }
            }
        }
        std::ranges::sort(out, {}, [](const auto& box) { return box.min().y(); });
        return out;
    };
    const auto whole = stacked("[10,2,A3]", "");
    CHECK(shown(whole, "[10,2,A3]") != nullptr);
    const auto first = stacked("[10,2,A3]", "(number_display first)");
    CHECK(shown(first, "2") != nullptr);
    CHECK(shown(first, "[10,2,A3]") == nullptr);
    CHECK(bars(first).empty());
    const auto counted = stacked("[10,2,A3]", "(number_display first_and_count)");
    CHECK(shown(counted, "2") != nullptr);
    const auto* count = shown(counted, "3");
    REQUIRE(count != nullptr);
    const auto heightOf = [](const DrawnPage::Text* line) {
        return qicad::geo::transformDirection(line->matrix, Vector2d(0.0, 1.0)).magnitude();
    };
    CHECK(std::abs(heightOf(count) / heightOf(shown(counted, "2")) - 0.6) < 1e-6);
    // Three bars along the text, each 4/5 of its size long and 1/8 thick, 3/10 apart.
    const auto icon = bars(counted);
    REQUIRE(icon.size() == 3U);
    for (const auto& bar : icon) {
        CHECK(std::abs(bar.size().y() - 1.27 / 8.0) < 2e-4);
    }
    CHECK(std::abs(icon[1].min().y() - icon[0].min().y() - 1.27 * 0.3) < 2e-4);
    const auto uncounted = stacked("[10,2,A3]", "(number_display first_and_icon)");
    CHECK(shown(uncounted, "2") != nullptr);
    CHECK(shown(uncounted, "3") == nullptr);
    CHECK(bars(uncounted).size() == 3U);
    // Alone, it is in the middle of the pin.
    const auto alone = stacked("[10,2,A3]", "(number_display icon_only)");
    CHECK(shown(alone, "2") == nullptr);
    REQUIRE(bars(alone).size() == 3U);
    CHECK(std::abs((bars(alone)[1].min().x() + bars(alone)[1].max().x()) / 2.0 - 102.5) < 2e-4);
    const auto onName = stacked("[10,2,A3]", "(stack_icon_on_name yes)");
    CHECK(shown(onName, "[10,2,A3]") != nullptr);
    REQUIRE(bars(onName).size() == 3U);
    CHECK(bars(onName)[0].min().x() > 105.0);
    // One that is not of several contacts is drawn as it is spelled, with no icon.
    const auto single = stacked("7", "(number_display first_and_icon) (stack_icon_on_name yes)");
    CHECK(shown(single, "7") != nullptr);
    CHECK(bars(single).empty());
}

TEST_CASE("schematic drawing: a curve's line endings face along it") {
    const auto parsed = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\")"
        "(ellipse_arc (center 50 50) (major_radius 10) (minor_radius 5) (rotation_angle 0) (start_angle 0) (end_angle 90) (stroke (width 0.2) (type solid))"
        " (fill (type none)) (start_shape arrow (length 2) (width 1)) (uuid \"a0000000-0000-4000-8000-000000000002\")))");
    REQUIRE_OK(parsed);
    // The arc starts at (60, 50), where it runs straight up or down the page.
    bool found = false;
    for (const auto& operation : drawn(*parsed)) {
        if (const auto* head = std::get_if<DrawnPage::Fill>(&operation)) {
            const auto box = head->shape.boundingBox();
            found = true;
            CHECK(std::abs(box.min().x() - 59.5) < 1e-6);
            CHECK(std::abs(box.max().x() - 60.5) < 1e-6);
            CHECK(std::abs(box.size().y() - 2.0) < 1e-6);
        }
    }
    CHECK(found);
}

TEST_CASE("schematic drawing: the size of a line ending, and the line that stops under it") {
    const auto boxes = [](const std::string& more) {
        const auto parsed = qicad::Schematic::parse(
            "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\")"
            "(polyline (pts (xy 50 50) (xy 70 50)) (stroke (width 0.2) (type solid)) (fill (type none)) " +
            more + " (uuid \"a0000000-0000-4000-8000-000000000002\")))");
        REQUIRE_OK(parsed);
        std::pair<std::optional<qicad::geo::Box2d>, std::vector<qicad::geo::Box2d>> out;
        for (const auto& operation : drawn(*parsed)) {
            if (const auto* head = std::get_if<DrawnPage::Fill>(&operation)) {
                out.first = head->shape.boundingBox();
            } else if (const auto* line = std::get_if<DrawnPage::Stroke>(&operation)) {
                out.second.push_back(std::get<qicad::geo::BRep2d>(line->shape).boundingBox());
            }
        }
        return out;
    };
    const auto near = [](double a, double b) {
        return std::abs(a - b) < 1e-6;
    };
    // Neither given, or neither positive: five times the line's width.
    for (const std::string more : {"(end_shape arrow)", "(end_shape arrow (length 0) (width 0))"}) {
        const auto [head, lines] = boxes(more);
        REQUIRE(head.has_value());
        CHECK(near(head->min().x(), 69.0));
        CHECK(near(head->size().y(), 1.0));
        REQUIRE(lines.size() == 1U);
        CHECK(near(lines[0].max().x(), 69.0));
    }
    // Either for both.
    const auto one = boxes("(end_shape circle (width 2))");
    REQUIRE(one.first.has_value());
    CHECK(near(one.first->min().x(), 69.0));
    CHECK(near(one.first->max().x(), 71.0));
    // Its own stroke is its outline's alone.
    const auto outlined = boxes("(end_shape square (length 1) (width 2) (stroke (width 0.4) (type solid)))");
    REQUIRE(outlined.first.has_value());
    CHECK(near(outlined.first->size().x(), 1.0));
    CHECK(near(outlined.first->size().y(), 2.0));
    REQUIRE(outlined.second.size() == 2U);
    CHECK(near(outlined.second[0].max().x(), 69.7));
}
