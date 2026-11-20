#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
#include "KiCad/Schematic/ShapeItem.hpp"
#include "KiCad/Stylesheet.hpp"
#include "KiCad/Symbol.hpp"
#include "TestFramework.hpp"

namespace {

    using kicad::Vector2d;

    /// A 30 by 60 pixel PNG that records no resolution.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAB4AAAA8CAAAAABUP1VDAAAAF0lEQVR4nGNgGAWjYBSMglEwCkYBOQAAB0QAARjup/oAAAAASUVORK5CYII=";

    bool near(const Vector2d& a, const Vector2d& b) {
        return (a - b).magnitude() < 1e-9;
    }

    /// Where `image`'s matrix takes `corner` of its unit square.
    Vector2d corner(const kicad::detail::DrawnPage::Image& image, const Vector2d& corner) {
        return kicad::geo::transformPoint(image.matrix, corner);
    }

    /// A schematic of format `version` caching a two-unit part `L:Gate` (with
    /// common artwork, a De Morgan body for unit 1, and an alternate on pin 1)
    /// and `L:Nand`, which extends it by its local name, placing `placed`, on
    /// `paper`.
    kicad::Schematic gates(const std::string& placed, const std::string& version = "20261015", const std::string& paper = "A4") {
        const std::string pin = "(effects (font (size 1.27 1.27)))";
        const std::string text = "(kicad_sch (version " + version + ") (generator test) (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"" + paper + "\")"
            "(lib_symbols"
            " (symbol \"L:Gate\" (pin_names (offset 0.5)) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
            "  (symbol \"L:Gate_0_0\" (circle (center 0 0) (radius 1) (stroke (width 0) (type default)) (fill (type none))))"
            "  (symbol \"L:Gate_1_1\" (rectangle (start 0 0) (end 1 1) (stroke (width 0) (type default)) (fill (type none)))"
            "   (pin input line (at 0 0 0) (length 2) (name \"~\" " + pin + ") (number \"1\" " + pin + ") (alternate \"CLK\" input clock)))"
            "  (symbol \"L:Gate_1_2\" (polyline (pts (xy 0 0) (xy 1 0)) (stroke (width 0) (type default)) (fill (type none))))"
            "  (symbol \"L:Gate_2_1\" (pin output line (at 0 0 0) (length 2) (name \"Y\" " + pin + ") (number \"2\" " + pin + "))))"
            " (symbol \"L:Nand\" (extends \"Gate\") (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)))"
            + placed + ")";
        auto parsed = kicad::Schematic::parse(text);
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    std::string placedGate(const std::string& id, const std::string& more) {
        return "(symbol (lib_id \"" + id + "\") (at 10 20 90) " + more +
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"a0000000-0000-4000-8000-000000000002\"))";
    }

    const kicad::schematic::SymbolInstanceItem& firstSymbol(const kicad::Schematic& schematic) {
        for (const auto& item : schematic.items()) {
            if (const auto* symbol = kicad::getIf<kicad::schematic::SymbolInstanceItem>(&item)) {
                return *symbol;
            }
        }
        throw std::logic_error("no placed symbol");
    }

}  // namespace

TEST_CASE("schematic drawing: a placed symbol draws its unit's and style's bodies") {
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (pin \"1\" (uuid \"a0000000-0000-4000-8000-000000000003\") (alternate \"CLK\"))"));
    const auto resolved = kicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/a0000000-0000-4000-8000-000000000001");
    REQUIRE(resolved.has_value());
    CHECK(resolved->unit == 1);
    CHECK(resolved->bodyStyle == 1);
    // The common circle and unit 1's rectangle; not the De Morgan polyline.
    REQUIRE(resolved->items.size() == 2);
    CHECK(kicad::getIf<kicad::schematic::ShapeItemPtr>(resolved->items[0]) != nullptr);
    REQUIRE(resolved->pins.size() == 1);
    const auto& pin = resolved->pins[0];
    REQUIRE(pin.placed != nullptr);
    REQUIRE(pin.alternate != nullptr);
    CHECK(pin.name == "CLK");
    CHECK(pin.number == "1");
    CHECK(pin.style == kicad::schematic::PinGraphicStyle::Clock);
    REQUIRE(resolved->pinNames != nullptr);
    CHECK(resolved->pinNames->offset == 0.5);
}

TEST_CASE("schematic drawing: a symbol's unit and style are selected per sheet use") {
    const std::string instances = "(instances (project \"p\" (path \"/a0000000-0000-4000-8000-000000000001/b\" (reference \"U1\") (unit 2))))";
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 2) " + instances));
    const auto& symbol = firstSymbol(schematic);
    const auto here = kicad::detail::resolveSymbol(schematic, symbol, "/a0000000-0000-4000-8000-000000000001");
    REQUIRE(here.has_value());
    CHECK(here->unit == 1);
    REQUIRE(here->items.size() == 2);  // common circle, De Morgan polyline
    CHECK(here->pins.empty());
    const auto there = kicad::detail::resolveSymbol(schematic, symbol, "/a0000000-0000-4000-8000-000000000001/b");
    REQUIRE(there.has_value());
    CHECK(there->unit == 2);
    CHECK(there->items.size() == 1);  // unit 2 has no De Morgan body
    CHECK(there->pins.empty());
}

TEST_CASE("schematic drawing: a placed symbol's body style 0 is the normal style") {
    const auto schematic = gates(placedGate("L:Gate", "(unit 1) (body_style 0)"));
    const auto resolved = kicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/");
    REQUIRE(resolved.has_value());
    CHECK(resolved->bodyStyle == 1);
    CHECK(resolved->items.size() == 2);
}

TEST_CASE("schematic drawing: a derived symbol draws its parent's bodies") {
    const auto schematic = gates(placedGate("L:Nand", "(unit 1) (body_style 1)"));
    const auto resolved = kicad::detail::resolveSymbol(schematic, firstSymbol(schematic), "/");
    REQUIRE(resolved.has_value());
    CHECK(resolved->definition->libraryId() == "L:Nand");
    CHECK(resolved->artwork->libraryId() == "L:Gate");
    CHECK(resolved->items.size() == 2);
    CHECK(resolved->pins.size() == 1);
    CHECK(resolved->pinNames != nullptr);
}

TEST_CASE("schematic drawing: unresolved symbols, alternates and old tildes") {
    const auto missing = gates(placedGate("L:Other", "(unit 1) (body_style 1)"));
    const auto failed = kicad::detail::resolveSymbol(missing, firstSymbol(missing), "/");
    REQUIRE(!failed.has_value());
    CHECK(failed.error().code == kicad::ErrorCode::InvalidValue);

    const auto old = gates(placedGate("L:Gate", "(unit 1) (convert 1) (pin \"1\" (uuid \"a0000000-0000-4000-8000-000000000003\") (alternate \"NONE\"))"), "20231120");
    const auto resolved = kicad::detail::resolveSymbol(old, firstSymbol(old), "/");
    REQUIRE(resolved.has_value());
    REQUIRE(resolved->pins.size() == 1);
    CHECK(resolved->pins[0].alternate == nullptr);
    CHECK(resolved->pins[0].name.empty());
    CHECK(resolved->pins[0].style == kicad::schematic::PinGraphicStyle::Line);

    const auto current = gates(placedGate("L:Gate", "(unit 1) (body_style 1)"));
    const auto literal = kicad::detail::resolveSymbol(current, firstSymbol(current), "/");
    REQUIRE(literal.has_value());
    CHECK(literal->pins[0].name == "~");
}

TEST_CASE("schematic drawing: library coordinates are mirrored, turned and moved") {
    // (at 10 20 90): a positive 90 degrees takes schematic (x, y) to (y, -x).
    const auto plain = gates(placedGate("L:Gate", "(unit 1) (body_style 1)"));
    const auto a = kicad::detail::resolveSymbol(plain, firstSymbol(plain), "/");
    REQUIRE(a.has_value());
    // Library (1, 0) is schematic (1, 0), turned to (0, -1).
    CHECK(near(kicad::geo::transformPoint(a->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 19.0)));
    // Library (0, 1) is schematic (0, -1), turned to (-1, 0).
    CHECK(near(kicad::geo::transformPoint(a->matrix, Vector2d(0.0, 1.0)), Vector2d(9.0, 20.0)));

    const auto mirrored = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (mirror x)"));
    const auto b = kicad::detail::resolveSymbol(mirrored, firstSymbol(mirrored), "/");
    REQUIRE(b.has_value());
    // Mirror x, after the turn, negates page y about the anchor: library
    // (1, 0), turned to (0, -1), becomes (0, 1); (0, 1), turned to (-1, 0),
    // stays.
    CHECK(near(kicad::geo::transformPoint(b->matrix, Vector2d(0.0, 1.0)), Vector2d(9.0, 20.0)));
    CHECK(near(kicad::geo::transformPoint(b->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 21.0)));

    const auto both = gates(placedGate("L:Gate", "(unit 1) (body_style 1) (mirror y)"));
    const auto c = kicad::detail::resolveSymbol(both, firstSymbol(both), "/");
    REQUIRE(c.has_value());
    // Mirror y, after the turn, negates page x: library (1, 0), turned to
    // (0, -1), stays; (0, 1), turned to (-1, 0), becomes (1, 0).
    CHECK(near(kicad::geo::transformPoint(c->matrix, Vector2d(1.0, 0.0)), Vector2d(10.0, 19.0)));
    CHECK(near(kicad::geo::transformPoint(c->matrix, Vector2d(0.0, 1.0)), Vector2d(11.0, 20.0)));
}

TEST_CASE("schematic drawing: images fill their bounding box") {
    kicad::schematic::ImageItem image(kicad::geo::RigidTransform{{10.0, 10.0}});
    image.scale = 0.5;
    image.data = {png.substr(0, 40), png.substr(40)};
    kicad::detail::ImageSet images;
    const auto placed = kicad::detail::drawImage(image, images);
    REQUIRE(placed.has_value());
    REQUIRE(images.images().size() == 1);
    CHECK(images.images()[0].pixels.width == 30);
    CHECK(images.images()[0].pixels.height == 60);
    CHECK(images.images()[0].format == kicad::detail::ImageFormat::Png);
    // 30 by 60 pixels at 300 to the inch, halved: 1.27 by 2.54 mm, its
    // top-left pixel at the unit square's origin.
    CHECK(near(corner(*placed, Vector2d(0, 0)), Vector2d(10.0 - 0.635, 10.0 - 1.27)));
    CHECK(near(corner(*placed, Vector2d(1, 1)), Vector2d(10.0 + 0.635, 10.0 + 1.27)));
    const auto box = image.boundingBox(kicad::Environment{});
    REQUIRE(box.has_value());
    CHECK(near(corner(*placed, Vector2d(0, 0)), box->min()));
    CHECK(near(corner(*placed, Vector2d(1, 1)), box->max()));
}

TEST_CASE("schematic drawing: images with the same data are decoded once") {
    kicad::detail::ImageSet images;
    kicad::schematic::ImageItem first;
    first.data = {png};
    kicad::schematic::ImageItem second(kicad::geo::RigidTransform{{50.0, 0.0}});
    second.data = {png.substr(0, 10), png.substr(10)};
    const auto a = kicad::detail::drawImage(first, images);
    const auto b = kicad::detail::drawImage(second, images);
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
    kicad::detail::ImageSet images;
    kicad::schematic::ImageItem image;
    image.data = {"not base64!"};
    CHECK(!kicad::detail::drawImage(image, images));
    image.data = {"AAAA"};
    const auto bad = kicad::detail::drawImage(image, images);
    REQUIRE(!bad);
    CHECK(bad.error().code == kicad::ErrorCode::InvalidValue);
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
    std::array<unsigned char, 4> at(const kicad::detail::DecodedImage& image, std::uint32_t x, std::uint32_t y) {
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

    kicad::detail::DecodedImage decoded(const Bytes& bytes) {
        const auto image = kicad::detail::decodePixels(bytes, true);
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
    CHECK(!kicad::detail::decodePixels(bmp(40, 2, 2, 24, 0, {}, rows24)));
    CHECK(!kicad::detail::decodeImage(bmp(40, 2, 2, 24, 0, {}, rows24)));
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
    CHECK(!kicad::detail::decodePixels(bmp(40, 2, 2, 24, 0, {}, {255, 0, 0}), true));
    CHECK(!kicad::detail::decodePixels(bmp(40, 2, 2, 24, 4, {}, rows24), true));
    CHECK(!kicad::detail::decodePixels(Bytes{'B', 'M', 0, 0}, true));
}

TEST_CASE("schematic drawing: BMP images") {
    // 2 by 2 at 3780 pixels a metre: 96 to the inch.
    const Bytes bytes = bmp(40, 2, 2, 24, 0, {}, {255, 0, 0, 255, 255, 255, 0, 0, 0, 0, 255, 0, 255, 0, 0, 0}, 3780);
    kicad::schematic::ImageItem image;
    image.data = {kicad::detail::encodeBase64(bytes)};
    kicad::detail::ImageSet images;
    const auto placed = kicad::detail::drawImage(image, images);
    REQUIRE(placed.has_value());
    CHECK(images.images()[0].format == kicad::detail::ImageFormat::Bmp);
    CHECK(images.images()[0].pixelsPerInch == 96);
    CHECK(near(corner(*placed, Vector2d(1, 1)), Vector2d(25.4 / 96.0, 25.4 / 96.0)));
    const auto box = image.boundingBox(kicad::Environment{});
    REQUIRE(box.has_value());
    CHECK(near(corner(*placed, Vector2d(1, 1)), box->max()));
    // A worksheet bitmap must still be a PNG.
    CHECK(!kicad::detail::ImageSet{}.add(bytes));

    // An SVG embeds it as a PNG of the same pixels.
    kicad::detail::Drawing drawing;
    drawing.images = images.take();
    kicad::detail::DrawnPage page;
    page.width = 100.0;
    page.height = 100.0;
    page.mapping = {1.0, Vector2d(0.0), 100.0};
    page.operations = {*placed};
    drawing.pages.push_back(page);
    const auto svg = kicad::detail::drawingSvg(drawing, 0);
    const std::string text(svg.begin(), svg.end());
    const std::string marker = "href=\"data:image/png;base64,";
    const auto start = text.find(marker);
    REQUIRE(start != std::string::npos);
    const auto end = text.find('"', start + marker.size());
    const auto embedded = kicad::detail::decodeBase64(text.substr(start + marker.size(), end - start - marker.size()));
    REQUIRE(embedded.has_value());
    const auto round = kicad::detail::decodePixels(*embedded);
    REQUIRE(round.has_value());
    CHECK(round->rgba == drawing.images[0].pixels.rgba);
    // A core header records no resolution, so its box is at 300 to the inch.
    kicad::schematic::ImageItem core;
    core.data = {kicad::detail::encodeBase64(bmp(12, 3, 1, 24, 0, {}, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}))};
    const auto coreBox = core.boundingBox(kicad::Environment{});
    REQUIRE(coreBox.has_value());
    CHECK(std::abs(coreBox->max().x() - 1.5 * 25.4 / 300.0) < 1e-9);
}

namespace {

    using kicad::detail::DrawnPage;

    constexpr const char* rootPath = "/a0000000-0000-4000-8000-000000000001";

    /// The gates schematic placing `L:Gate` as U7 (dnp as `dnp` says) with a
    /// wire, a junction, a label pointing left and a no-connect.
    kicad::Schematic page(const std::string& dnp) {
        const std::string effects = "(effects (font (size 1.27 1.27)))";
        return gates(
            "(wire (pts (xy 0 0) (xy 5 0)) (stroke (width 0) (type default)) (uuid \"a0000000-0000-4000-8000-000000000010\"))"
            "(junction (at 5 0) (diameter 0) (color 0 0 0 0) (uuid \"a0000000-0000-4000-8000-000000000011\"))"
            "(label \"NET\" (at 5 0 180) " + effects + " (uuid \"a0000000-0000-4000-8000-000000000012\"))"
            "(no_connect (at 30 30) (uuid \"a0000000-0000-4000-8000-000000000013\"))"
            "(symbol (lib_id \"L:Gate\") (at 10 20 90) (unit 1) (body_style 1)"
            " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp " + dnp + ")"
            " (uuid \"a0000000-0000-4000-8000-000000000002\")"
            " (property \"Reference\" \"U?\" (at 10 15 0) " + effects + ")"
            " (property \"Value\" \"SECRET\" (at 10 25 0) (effects (font (size 1.27 1.27)) (hide yes)))"
            " (instances (project \"p\" (path \"" + rootPath + "\" (reference \"U7\") (unit 1)))))");
    }

    std::vector<DrawnPage::Operation> drawn(const kicad::Schematic& schematic, kicad::Environment environment = {}) {
        environment = environment.forSchematic(schematic, "root.kicad_sch");
        const auto pages = kicad::detail::schematicPages(schematic, environment);
        REQUIRE(pages.size() == 1);
        kicad::detail::ImageSet images;
        auto operations = kicad::detail::drawSchematicItems(pages, 0, environment, images);
        REQUIRE(operations.has_value());
        return std::move(*operations);
    }

    /// The index of the first SetColour of `colour`, or the size when none.
    std::size_t firstColour(const std::vector<DrawnPage::Operation>& operations, const kicad::Color4f& colour) {
        for (std::size_t i = 0; i < operations.size(); ++i) {
            if (const auto* set = std::get_if<DrawnPage::SetColour>(&operations[i]); set != nullptr && set->color == colour) {
                return i;
            }
        }
        return operations.size();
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
    const kicad::SchematicStyles styles = kicad::Stylesheet().schematic;

    // The wire first, at its style's width as it stores none.
    REQUIRE(!operations.empty());
    CHECK(std::get<DrawnPage::SetColour>(operations[0]).color == styles.wire.color);
    const auto& wire = std::get<DrawnPage::Stroke>(operations[1]);
    CHECK(wire.width == styles.wire.strokeWidth);

    // Labels before the symbol, the junction after it.
    const auto label = firstColour(operations, styles.localLabel.color);
    const auto body = firstColour(operations, styles.bodyOutline.color);
    const auto junction = firstColour(operations, styles.junction.color);
    CHECK(label < body);
    std::size_t lastJunction = 0;
    for (std::size_t i = 0; i < operations.size(); ++i) {
        if (const auto* set = std::get_if<DrawnPage::SetColour>(&operations[i]); set != nullptr && set->color == styles.junction.color) {
            lastJunction = i;
        }
    }
    CHECK(junction < operations.size());
    CHECK(lastJunction > body);

    // The no-connect last of all, over what it marks.
    CHECK(firstColour(operations, styles.noConnectFlag.color) > lastJunction);
    CHECK(std::holds_alternative<DrawnPage::Stroke>(operations.back()));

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
    const Vector2d start = kicad::geo::transformPoint(label->matrix, Vector2d(0.0, 0.8));
    const Vector2d end = kicad::geo::transformPoint(label->matrix, Vector2d(1.0, 0.8));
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
    const kicad::SchematicStyles styles = kicad::Stylesheet().schematic;
    const auto first = firstColour(operations, styles.globalLabel.color);
    REQUIRE(first + 1 < operations.size());
    const auto& frame = std::get<DrawnPage::Stroke>(operations[first + 1]);
    const auto box = std::get<kicad::geo::BRep2d>(frame.shape).boundingBox();
    CHECK(std::abs(box.min().x() - 40.0) < 1e-9);
    CHECK(box.max().x() > 41.0);
    CHECK(box.max().x() < 50.0);
}

TEST_CASE("schematic drawing: a DNP symbol is dimmed and crossed") {
    const auto operations = drawn(page("yes"));
    const kicad::SchematicStyles styles = kicad::Stylesheet().schematic;
    // Its outline is drawn at reduced opacity, never at full.
    CHECK(firstColour(operations, styles.bodyOutline.color) == operations.size());
    // The cross comes last: two strokes in the DNP style.
    REQUIRE(operations.size() >= 3);
    CHECK(std::get<DrawnPage::SetColour>(operations[operations.size() - 3]).color == styles.dnp.color);
    CHECK(std::holds_alternative<DrawnPage::Stroke>(operations[operations.size() - 2]));
    CHECK(std::holds_alternative<DrawnPage::Stroke>(operations[operations.size() - 1]));
}

TEST_CASE("schematic drawing: the drawing transform maps every item") {
    kicad::Environment environment;
    environment.stylesheet.schematic.drawing.transform = kicad::geo::scaleMatrix(Vector2d(2.0, 2.0));
    const auto operations = drawn(page("no"), environment);
    const auto& wire = std::get<DrawnPage::Stroke>(operations[1]);
    CHECK(std::abs(wire.width - 2.0 * kicad::Stylesheet().schematic.wire.strokeWidth) < 1e-12);
    CHECK(near(std::get<kicad::geo::BRep2d>(wire.shape).boundingBox().max(), Vector2d(10.0, 0.0)));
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
        fs::path directory = fs::temp_directory_path() / "kicad_rw_schematic_pages_test";
        kicad::Schematic root;
        kicad::Environment environment;

        explicit Hierarchy(const std::string& more = "", const std::string& childMore = "", const std::string& pins = "") {
            fs::remove_all(directory);
            fs::create_directories(directory);
            const std::string effects = "(effects (font (size 1.27 1.27)))";
            const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
            const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";
            auto child = gates("(text \"page ${#} of ${##} in ${SHEETNAME}\" (at 0 40 0) " + effects + " (uuid \"c0000000-0000-4000-8000-000000000001\"))"
                               "(symbol (lib_id \"L:Gate\") (at 10 20 0) (unit 1) (body_style 1)"
                               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)"
                               " (uuid \"c0000000-0000-4000-8000-000000000002\")"
                               " (property \"Reference\" \"U?\" (at 10 15 0) " + effects + ")"
                               " (instances (project \"p\" (path \"" + s1 + "\" (reference \"U1\") (unit 1))"
                               " (path \"" + s2 + "\" (reference \"U2\") (unit 1)))))" + childMore,
                               "20261015", "A3");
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
    const auto drawing = kicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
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
    CHECK(drawing->background == hierarchy.environment.stylesheet.schematic.background.color);
}

TEST_CASE("schematic drawing: sheet symbols link to their pages, and the outline nests sheets and symbols") {
    Hierarchy hierarchy;
    const auto drawing = kicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
    const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";

    // Each sheet symbol's box, on the root, leads to its own use's page.
    const auto& links = drawing->pages[0].annotations;
    REQUIRE(links.size() == 2);
    const auto* first = std::get_if<kicad::detail::DrawnPage::PageLink>(&links[0]);
    const auto* second = std::get_if<kicad::detail::DrawnPage::PageLink>(&links[1]);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->page == s1);
    CHECK(second->page == s2);
    CHECK(first->box.min() == kicad::Vector2d(50, 50));
    CHECK(first->box.max() == kicad::Vector2d(70, 60));
    CHECK(drawing->pages[1].annotations.empty());

    // The root, by its file's name, with its sheets under it, each with
    // its own use's symbol zoomed to.
    REQUIRE(drawing->outline.size() == 1);
    const auto& root = drawing->outline[0];
    CHECK(root.title == "p.kicad_sch");
    CHECK(root.page == 0);
    CHECK(!root.box);
    REQUIRE(root.children.size() >= 2);
    CHECK(root.children[0].title == "S1");
    CHECK(root.children[0].page == 1);
    CHECK(root.children[1].title == "S2");
    CHECK(root.children[1].page == 2);
    REQUIRE(!root.children[0].children.empty());
    CHECK(root.children[0].children[0].title.starts_with("U1"));
    CHECK(root.children[0].children[0].page == 1);
    REQUIRE(root.children[0].children[0].box.has_value());
    CHECK(root.children[1].children[0].title.starts_with("U2"));

    const auto pdf = hierarchy.root.pdfData(hierarchy.environment);
    REQUIRE(pdf.has_value());
    const std::string text(pdf->begin(), pdf->end());
    CHECK(text.find("/Subtype /Link /Rect [") != std::string::npos);
    CHECK(text.find("/Dest (" + s1 + ") >>") != std::string::npos);
    CHECK(text.find("/Title (S1)") != std::string::npos);
    CHECK(text.find("/Outlines") != std::string::npos);
}

TEST_CASE("schematic drawing: labels lead to their other uses, and hierarchical labels to their sheet pins") {
    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const auto uuid = [](int n) { return " (uuid \"d0000000-0000-4000-8000-00000000000" + std::to_string(n) + "\"))"; };
    // On the child: local labels A, A, B; a global G; a hierarchical H.
    const std::string child = "(label \"A\" (at 100 100 0) " + effects + uuid(1) + "(label \"A\" (at 150 100 0) " + effects + uuid(2) +
                              "(label \"B\" (at 200 100 0) " + effects + uuid(3) + "(global_label \"G\" (shape input) (at 100 150 0) " + effects + uuid(4) +
                              "(hierarchical_label \"H\" (shape input) (at 100 200 0) " + effects + uuid(5);
    // On the root: a global G, and a pin H on each sheet.
    const std::string pins = " (pin \"H\" input (at 50 55 180) " + effects + " (uuid \"d0000000-0000-4000-8000-000000000006\"))";
    Hierarchy hierarchy("(global_label \"G\" (shape input) (at 20 20 0) " + effects + uuid(7), child, pins);
    const auto drawing = kicad::detail::drawSchematic(hierarchy.root, hierarchy.environment);
    REQUIRE(drawing.has_value());
    const std::string s1 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000001";
    const std::string s2 = std::string(rootPath) + "/b0000000-0000-4000-8000-000000000002";
    using Link = kicad::detail::DrawnPage::PageLink;
    const auto links = [&](std::size_t page) {
        std::vector<Link> out;
        for (const auto& a : drawing->pages[page].annotations) {
            if (const auto* l = std::get_if<Link>(&a)) {
                out.push_back(*l);
            }
        }
        return out;
    };
    const auto placeOf = [&](const std::string& name) -> std::optional<std::pair<std::size_t, kicad::geo::Box2d>> {
        for (std::size_t p = 0; p < drawing->pages.size(); ++p) {
            for (const auto& place : drawing->pages[p].places) {
                if (place.name == name) {
                    return std::pair{p, place.box};
                }
            }
        }
        return std::nullopt;
    };
    const auto near = [](const kicad::geo::Box2d& box, double x, double y) { return box.min().x() <= x && x <= box.max().x() && box.min().y() <= y + 2 && y - 2 <= box.max().y(); };

    // S1's page: the two A's lead to each other, B nowhere, G onward, H to
    // S1's pin on the root.
    const auto onS1 = links(1);
    std::size_t locals = 0;
    for (const auto& l : onS1) {
        const auto to = placeOf(l.page);
        REQUIRE(to.has_value());
        if (near(l.box, 101, 100)) {
            ++locals;
            CHECK(to->first == 1);
            CHECK(near(to->second, 151, 100));
        } else if (near(l.box, 151, 100)) {
            ++locals;
            CHECK(near(to->second, 101, 100));
        } else if (near(l.box, 101, 150)) {
            // Global: S1's G, then S2's, then the root's (page order: root, S1, S2).
            CHECK(to->first == 2);
        } else if (near(l.box, 101, 200)) {
            CHECK(to->first == 0);
            CHECK(near(to->second, 51, 55));
        } else {
            CHECK(!near(l.box, 201, 100));
        }
    }
    CHECK(locals == 2);
    CHECK(onS1.size() == 4);

    // The root: two sheet links, its G leading to S1's, each pin to its own use's H.
    const auto onRoot = links(0);
    REQUIRE(onRoot.size() == 5);
    CHECK(onRoot[0].page == s1);
    CHECK(onRoot[1].page == s2);
    std::size_t pinLinks = 0;
    for (std::size_t i = 2; i < onRoot.size(); ++i) {
        const auto to = placeOf(onRoot[i].page);
        REQUIRE(to.has_value());
        if (near(onRoot[i].box, 21, 20)) {
            CHECK(to->first == 1);
        } else {
            ++pinLinks;
            CHECK(near(to->second, 101, 200));
        }
    }
    CHECK(pinLinks == 2);
    // The pins' links come after the sheets', so they lie over them.
    CHECK(placeOf(onRoot.back().page)->first == 2);
}

TEST_CASE("schematic drawing: a sheet that cannot be read fails the drawing") {
    Hierarchy hierarchy(placedSheet("b0000000-0000-4000-8000-000000000003", "Gone", "missing.kicad_sch", "4"));
    CHECK(!kicad::detail::drawSchematic(hierarchy.root, hierarchy.environment).has_value());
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
