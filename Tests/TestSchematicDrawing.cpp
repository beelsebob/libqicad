#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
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

}  // namespace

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
