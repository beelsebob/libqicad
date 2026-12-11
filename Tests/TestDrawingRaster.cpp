#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "Detail/Drawing.hpp"
#include "Detail/ImageResolution.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Path.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

#if KICAD_RW_WITH_POPPLER
#include <memory>

#include <poppler-document.h>
#include <poppler-image.h>
#include <poppler-page-renderer.h>
#include <poppler-page.h>
#endif

namespace {

    using kicad::Color4f;
    using kicad::Vector2d;
    using kicad::detail::DecodedImage;
    using kicad::detail::DrawnPage;
    using kicad::detail::StrokeStyle;
    using kicad::geo::BRep2d;
    using kicad::geo::Path2d;

    const Color4f clear(0, 0, 0, 0.0f);
    const Color4f white(255, 255, 255, 1.0f);
    const Color4f red(200, 40, 20, 1.0f);

    /// A one-page drawing 100 points square, a drawing unit two points, on
    /// `background`, holding `operations`: at 72 dots per inch, pixel (x,
    /// y) spans drawing coordinates (x/2, y/2) to ((x+1)/2, (y+1)/2).
    kicad::detail::Drawing drawingOf(std::vector<DrawnPage::Operation> operations, Color4f background = clear) {
        kicad::detail::Drawing drawing;
        drawing.background = background;
        DrawnPage page;
        page.width = 100.0;
        page.height = 100.0;
        page.mapping = {2.0, Vector2d(0.0), 100.0};
        page.operations = std::move(operations);
        drawing.pages.push_back(std::move(page));
        return drawing;
    }

    DecodedImage paint(const kicad::detail::Drawing& drawing, double dotsPerInch = 72.0) {
        auto pixels = kicad::detail::drawingPixels(drawing, 0, dotsPerInch);
        REQUIRE(pixels.has_value());
        return std::move(*pixels);
    }

    /// Channel `c` (red, green, blue, alpha) of pixel (`x`, `y`).
    int at(const DecodedImage& image, std::size_t x, std::size_t y, std::size_t c) {
        return image.rgba[(y * image.width + x) * 4 + c];
    }

    int alphaAt(const DecodedImage& image, std::size_t x, std::size_t y) {
        return at(image, x, y, 3);
    }

    bool near(int value, int expected, int within = 2) {
        return std::abs(value - expected) <= within;
    }

    /// The loop through `points` in order and back to the first.
    BRep2d polygon(const std::vector<Vector2d>& points) {
        BRep2d::Loop loop;
        for (std::size_t i = 0; i < points.size(); ++i) {
            loop.edges.emplace_back(kicad::geo::Line2d{points[i], points[(i + 1) % points.size()]});
        }
        return BRep2d{{std::move(loop)}};
    }

    /// The rectangle from `from` to `to`, wound as `clockwise` says on the
    /// page (y down).
    BRep2d rectangle(Vector2d from, Vector2d to, bool clockwise = true) {
        std::vector<Vector2d> corners{from, Vector2d(to.x(), from.y()), to, Vector2d(from.x(), to.y())};
        if (!clockwise) {
            std::swap(corners[1], corners[3]);
        }
        return polygon(corners);
    }

    kicad::geo::Matrix3x3d scaled(double factor) {
        return kicad::geo::scaleMatrix(Vector2d(factor, factor));
    }

    BRep2d both(BRep2d a, const BRep2d& b) {
        for (const auto& loop : b.loops) {
            a.loops.push_back(loop);
        }
        return a;
    }

    /// The colour of pixel `i` of `image` (an index to its red), channel
    /// `c`, laid over white.
    double overWhite(const DecodedImage& image, std::size_t i, std::size_t c) {
        return image.rgba[i + c] * image.rgba[i + 3] / 255.0 + 255.0 - image.rgba[i + 3];
    }

    /// The most any colour of `image` laid over white is from `other`'s, and
    /// any alpha from its, in levels of 255.
    int worstDifference(const DecodedImage& image, const DecodedImage& other) {
        REQUIRE(image.rgba.size() == other.rgba.size());
        double worst = 0.0;
        for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
            for (std::size_t c = 0; c < 3; ++c) {
                worst = std::max(worst, std::abs(overWhite(image, i, c) - overWhite(other, i, c)));
            }
            worst = std::max(worst, std::abs(static_cast<double>(image.rgba[i + 3]) - static_cast<double>(other.rgba[i + 3])));
        }
        return static_cast<int>(std::lround(worst));
    }

    /// How far, in the mean, the colours of `image` laid over white are
    /// from `other`'s, in levels of 255, over the pixels both have.
    double meanDifference(const DecodedImage& image, const DecodedImage& other) {
        const std::size_t width = std::min(image.width, other.width);
        const std::size_t height = std::min(image.height, other.height);
        REQUIRE(width > 0);
        REQUIRE(height > 0);
        double sum = 0.0;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                for (std::size_t c = 0; c < 3; ++c) {
                    sum += std::abs(overWhite(image, (y * image.width + x) * 4, c) - overWhite(other, (y * other.width + x) * 4, c));
                }
            }
        }
        return sum / static_cast<double>(width * height * 3);
    }

    /// The share of the pixels both `image` and `other` have whose colours
    /// laid over white are more than `by` levels of 255 apart in any
    /// channel.
    double shareApart(const DecodedImage& image, const DecodedImage& other, double by) {
        const std::size_t width = std::min(image.width, other.width);
        const std::size_t height = std::min(image.height, other.height);
        std::size_t apart = 0;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                for (std::size_t c = 0; c < 3; ++c) {
                    if (std::abs(overWhite(image, (y * image.width + x) * 4, c) - overWhite(other, (y * other.width + x) * 4, c)) > by) {
                        ++apart;
                        break;
                    }
                }
            }
        }
        return static_cast<double>(apart) / static_cast<double>(width * height);
    }

}  // namespace

TEST_CASE("drawing pixels: the page's size at the resolution, rounded up") {
    const auto drawing = drawingOf({});
    const DecodedImage at72 = paint(drawing);
    CHECK_EQ(at72.width, 100U);
    CHECK_EQ(at72.height, 100U);
    CHECK_EQ(at72.rgba.size(), std::size_t{100 * 100 * 4});
    const DecodedImage at150 = paint(drawing, 150.0);
    CHECK_EQ(at150.width, 209U);
    CHECK_EQ(at150.height, 209U);
    // Nothing drawn on a clear background is clear.
    CHECK(alphaAt(at72, 50, 50) == 0);
}

TEST_CASE("drawing pixels: the background covers the page") {
    const DecodedImage image = paint(drawingOf({}, Color4f(10, 20, 30, 1.0f)));
    for (const auto [x, y] : {std::pair<std::size_t, std::size_t>{0, 0}, {99, 99}, {0, 99}, {50, 50}}) {
        CHECK(at(image, x, y, 0) == 10);
        CHECK(at(image, x, y, 1) == 20);
        CHECK(at(image, x, y, 2) == 30);
        CHECK(alphaAt(image, x, y) == 255);
    }
}

TEST_CASE("drawing pixels: a fill covers what it covers, and part of the pixels on its edges") {
    // Pixels 10 to 30 across and 10 to 20.5 down.
    const DecodedImage image = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Fill{rectangle(Vector2d(5, 5), Vector2d(15, 10.25))}}));
    CHECK(alphaAt(image, 15, 15) == 255);
    CHECK(at(image, 15, 15, 0) == 200);
    CHECK(at(image, 15, 15, 1) == 40);
    CHECK(at(image, 15, 15, 2) == 20);
    CHECK(alphaAt(image, 10, 10) == 255);
    CHECK(alphaAt(image, 29, 19) == 255);
    CHECK(alphaAt(image, 9, 15) == 0);
    CHECK(alphaAt(image, 30, 15) == 0);
    CHECK(alphaAt(image, 15, 9) == 0);
    // Half the last row: half as opaque, its colour as it is.
    CHECK(near(alphaAt(image, 15, 20), 128));
    CHECK(near(at(image, 15, 20, 0), 200));
    CHECK(alphaAt(image, 15, 21) == 0);
    // The same wound the other way round.
    const DecodedImage reversed = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Fill{rectangle(Vector2d(5, 5), Vector2d(15, 10.25), false)}}));
    CHECK(reversed.rgba == image.rgba);
}

TEST_CASE("drawing pixels: a slanted edge covers each pixel by the share of it inside") {
    // The triangle under the diagonal from (0, 0) to (40, 40) pixels: each
    // pixel on the diagonal half covered, those under it whole.
    const DecodedImage image = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Fill{polygon({Vector2d(0, 0), Vector2d(20, 20), Vector2d(0, 20)})}}));
    for (std::size_t i = 1; i < 39; ++i) {
        CHECK(near(alphaAt(image, i, i), 128));
        CHECK(alphaAt(image, i - 1, i) == 255);
        CHECK(alphaAt(image, i + 1, i) == 0);
    }
    // A shallow edge: from (0, 50) to (80, 54) pixels, so each pixel of row
    // 51 is covered from 1 - (x + 0.5) / 20 at its middle, and so on.
    const DecodedImage shallow = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Fill{polygon({Vector2d(0, 25), Vector2d(40, 27), Vector2d(40, 30), Vector2d(0, 30)})}}));
    for (std::size_t x = 0; x < 80; x += 7) {
        const double edge = 50.0 + (static_cast<double>(x) + 0.5) / 20.0;
        for (std::size_t y = 49; y < 56; ++y) {
            const double covered = std::clamp(static_cast<double>(y + 1) - edge, 0.0, 1.0);
            CHECK(near(alphaAt(shallow, x, y), static_cast<int>(std::lround(covered * 255.0))));
        }
    }
}

TEST_CASE("drawing pixels: holes are left clear, and overlaps are painted once") {
    // A square with a square hole wound the other way.
    const BRep2d frame = both(rectangle(Vector2d(5, 5), Vector2d(25, 25)), rectangle(Vector2d(10, 10), Vector2d(20, 20), false));
    const DecodedImage holed = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Fill{frame}}));
    CHECK(alphaAt(holed, 15, 15) == 255);
    CHECK(alphaAt(holed, 30, 30) == 0);
    // Two squares overlapping, wound alike, at half opacity: the overlap no
    // more opaque than the rest.
    const BRep2d overlapping = both(rectangle(Vector2d(5, 5), Vector2d(20, 20)), rectangle(Vector2d(10, 10), Vector2d(25, 25)));
    const DecodedImage overlap = paint(drawingOf({DrawnPage::SetColour{Color4f(200, 40, 20, 0.5f)}, DrawnPage::Fill{overlapping}}));
    CHECK(near(alphaAt(overlap, 12, 12), 128));
    CHECK(near(alphaAt(overlap, 30, 30), 128));
    CHECK(near(alphaAt(overlap, 45, 45), 128));
    CHECK(alphaAt(overlap, 45, 12) == 0);
}

TEST_CASE("drawing pixels: the colour's opacity lays it over what is there") {
    const DecodedImage image = paint(drawingOf({DrawnPage::SetColour{Color4f(0, 0, 255, 0.25f)}, DrawnPage::Fill{rectangle(Vector2d(0, 0), Vector2d(50, 50))}}, white));
    CHECK(alphaAt(image, 50, 50) == 255);
    CHECK(near(at(image, 50, 50, 0), 191));
    CHECK(near(at(image, 50, 50, 1), 191));
    CHECK(at(image, 50, 50, 2) == 255);
    // Over a clear page, the colour as it is, a quarter opaque.
    const DecodedImage clearImage = paint(drawingOf({DrawnPage::SetColour{Color4f(0, 0, 255, 0.25f)}, DrawnPage::Fill{rectangle(Vector2d(0, 0), Vector2d(50, 50))}}));
    CHECK(near(alphaAt(clearImage, 50, 50), 64));
    CHECK(at(clearImage, 50, 50, 2) == 255);
}

TEST_CASE("drawing pixels: a stroke's pieces paint as the stroke they make") {
    // Each stroke painted from its pieces, as the rasteriser does, and its
    // outline filled whole, are the same pixels, to rounding.
    const std::vector<Path2d> paths{
        Path2d::polyline({Vector2d(5, 5), Vector2d(25, 30), Vector2d(45, 5)}),
        // Crossing itself.
        Path2d::polyline({Vector2d(5, 10), Vector2d(40, 40), Vector2d(40, 10), Vector2d(5, 40)}),
        // Back on itself, sharply.
        Path2d::polyline({Vector2d(5, 20), Vector2d(45, 22), Vector2d(5, 24)}),
    };
    std::vector<StrokeStyle> styles(5);
    styles[1].cap = StrokeStyle::Cap::round;
    styles[1].join = StrokeStyle::Join::round;
    styles[2].cap = StrokeStyle::Cap::square;
    styles[2].join = StrokeStyle::Join::bevel;
    styles[3].mitreLimit = 1.5;
    styles[4].cap = StrokeStyle::Cap::round;
    styles[4].join = StrokeStyle::Join::round;
    styles[4].dashes = {6.0, 3.0, 0.0, 3.0};
    const Color4f halfRed(200, 40, 20, 0.5f);
    for (const Path2d& path : paths) {
        for (const StrokeStyle& style : styles) {
            const DecodedImage pieces = paint(drawingOf({DrawnPage::SetColour{halfRed}, DrawnPage::Stroke{path, 3.0, style}}));
            const DecodedImage whole = paint(drawingOf({DrawnPage::SetColour{halfRed}, DrawnPage::Fill{path.stroked(3.0, style, 1e-4)}}));
            const int worst = worstDifference(pieces, whole);
            CHECK(worst <= 3);
            // Never more opaque than the colour, where the pieces overlap.
            for (std::size_t i = 3; i < pieces.rgba.size(); i += 4) {
                CHECK(pieces.rgba[i] <= 129);
            }
        }
    }
}

TEST_CASE("drawing pixels: ends and corners as the style says") {
    // A line along pixel row 50, 4 pixels wide, from x = 20 to 80.
    const Path2d line = Path2d::polyline({Vector2d(10, 25), Vector2d(40, 25)});
    StrokeStyle butt;
    StrokeStyle round;
    round.cap = StrokeStyle::Cap::round;
    StrokeStyle square;
    square.cap = StrokeStyle::Cap::square;
    const DecodedImage butted = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Stroke{line, 2.0, butt}}));
    const DecodedImage rounded = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Stroke{line, 2.0, round}}));
    const DecodedImage squared = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Stroke{line, 2.0, square}}));
    CHECK(alphaAt(butted, 50, 48) == 255);
    CHECK(alphaAt(butted, 50, 51) == 255);
    CHECK(alphaAt(butted, 50, 52) == 0);
    CHECK(alphaAt(butted, 18, 49) == 0);
    // Round: a half disk 2 pixels about (20, 50); square: 2 pixels more
    // of the line.
    CHECK(alphaAt(rounded, 19, 49) == 255);
    CHECK(alphaAt(rounded, 18, 48) > 0);
    CHECK(alphaAt(rounded, 18, 48) < 200);
    CHECK(alphaAt(squared, 18, 48) == 255);
    CHECK(alphaAt(squared, 17, 49) == 0);
    // Dashes leave gaps: 4 pixels on, 4 off, from the start.
    StrokeStyle dashed;
    dashed.dashes = {2.0, 2.0};
    const DecodedImage dashes = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Stroke{line, 2.0, dashed}}));
    CHECK(alphaAt(dashes, 21, 49) == 255);
    CHECK(alphaAt(dashes, 25, 49) == 0);
    CHECK(alphaAt(dashes, 29, 49) == 255);
}

TEST_CASE("drawing pixels: no stroke is thinner than a pixel") {
    // Along y = 50.5 pixels, so a pixel-wide stroke fills row 50.
    const Path2d line = Path2d::polyline({Vector2d(10, 25.25), Vector2d(40, 25.25)});
    for (const double width : {0.0, 0.1}) {
        const DecodedImage image = paint(drawingOf({DrawnPage::SetColour{red}, DrawnPage::Stroke{line, width, StrokeStyle{}}}));
        CHECK(alphaAt(image, 50, 50) == 255);
        CHECK(alphaAt(image, 50, 49) == 0);
        CHECK(alphaAt(image, 50, 51) == 0);
    }
}

TEST_CASE("drawing pixels: hatching is its lines within its region") {
    // Lines across the page every 4 pixels down, 2 pixels wide, within the
    // square of pixels 20 to 60.
    DrawnPage::Hatch hatch{rectangle(Vector2d(10, 10), Vector2d(30, 30)), {}, 1.0};
    for (double y = 0.0; y < 50.0; y += 2.0) {
        hatch.lines.emplace_back(Vector2d(0, y + 0.5), Vector2d(50, y + 0.5));
    }
    const DecodedImage image = paint(drawingOf({DrawnPage::SetColour{red}, hatch}));
    // A line's rows (0 to 2 of every 4), inside the region and out.
    CHECK(alphaAt(image, 40, 40) == 255);
    CHECK(alphaAt(image, 40, 41) == 255);
    CHECK(alphaAt(image, 40, 42) == 0);
    CHECK(alphaAt(image, 10, 40) == 0);
    CHECK(alphaAt(image, 40, 16) == 0);
    CHECK(alphaAt(image, 70, 44) == 0);
    // Half way into a pixel at the region's edge, half covered.
    DrawnPage::Hatch edge{rectangle(Vector2d(10, 10), Vector2d(30.25, 30)), {{Vector2d(0, 20.5), Vector2d(50, 20.5)}}, 1.0};
    const DecodedImage edged = paint(drawingOf({DrawnPage::SetColour{red}, edge}));
    CHECK(near(alphaAt(edged, 60, 40), 128));
    CHECK(alphaAt(edged, 59, 40) == 255);
}

TEST_CASE("drawing pixels: glyphs are filled where their matrices place them") {
    auto drawing = drawingOf({DrawnPage::SetColour{red}, DrawnPage::Glyph{0, kicad::geo::translationMatrix(Vector2d(30, 30)) * scaled(5.0)}});
    drawing.glyphs.push_back(rectangle(Vector2d(0, 0), Vector2d(1, 1)));
    const DecodedImage image = paint(drawing);
    CHECK(alphaAt(image, 60, 60) == 255);
    CHECK(alphaAt(image, 69, 69) == 255);
    CHECK(alphaAt(image, 70, 65) == 0);
    CHECK(alphaAt(image, 59, 65) == 0);
}

TEST_CASE("drawing pixels: images show their pixels over the square they are placed on") {
    auto drawing = drawingOf({DrawnPage::SetColour{white},
                              DrawnPage::Image{0, kicad::geo::translationMatrix(Vector2d(10, 10)) * scaled(20.0)},
                              DrawnPage::Image{1, kicad::geo::translationMatrix(Vector2d(40, 40)) * scaled(2.0)}});
    // Red, green / blue, half-clear white, top row first.
    kicad::detail::DrawnImage quadrants;
    quadrants.pixels = {2, 2, {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 128}};
    drawing.images.push_back(quadrants);
    // A black and white checkerboard of 8 by 8, shrunk onto 4 by 4 pixels.
    kicad::detail::DrawnImage checkers;
    checkers.pixels = {8, 8, {}};
    for (std::size_t y = 0; y < 8; ++y) {
        for (std::size_t x = 0; x < 8; ++x) {
            const unsigned char v = (x + y) % 2 == 0 ? 0 : 255;
            checkers.pixels.rgba.insert(checkers.pixels.rgba.end(), {v, v, v, 255});
        }
    }
    drawing.images.push_back(checkers);
    const DecodedImage image = paint(drawing);
    CHECK(at(image, 30, 30, 0) == 255);
    CHECK(at(image, 30, 30, 1) == 0);
    CHECK(alphaAt(image, 30, 30) == 255);
    CHECK(at(image, 50, 30, 1) == 255);
    CHECK(at(image, 30, 50, 2) == 255);
    CHECK(at(image, 50, 50, 0) == 255);
    CHECK(near(alphaAt(image, 50, 50), 128));
    CHECK(alphaAt(image, 19, 30) == 0);
    CHECK(alphaAt(image, 60, 30) == 0);
    // Each shrunk pixel the mean of the four it spans.
    for (std::size_t y = 80; y < 84; ++y) {
        for (std::size_t x = 80; x < 84; ++x) {
            CHECK(near(at(image, x, y, 0), 128));
            CHECK(alphaAt(image, x, y) == 255);
        }
    }
    CHECK(alphaAt(image, 84, 80) == 0);
    // The colour's opacity applies to images too.
    drawing.pages[0].operations.front() = DrawnPage::SetColour{Color4f(0, 0, 0, 0.5f)};
    const DecodedImage faded = paint(drawing);
    CHECK(near(alphaAt(faded, 30, 30), 128));
    CHECK(at(faded, 30, 30, 0) == 255);
}

TEST_CASE("drawing pixels: bad pages and resolutions are refused") {
    const auto drawing = drawingOf({});
    CHECK(kicad::detail::drawingPixels(drawing, 1, 72.0).error().code == kicad::ErrorCode::InvalidArgument);
    CHECK(kicad::detail::drawingPixels(drawing, 0, 0.0).error().code == kicad::ErrorCode::InvalidArgument);
    CHECK(kicad::detail::drawingPixels(drawing, 0, 10001.0).error().code == kicad::ErrorCode::InvalidArgument);
    CHECK(kicad::detail::drawingPixels(drawing, 0, std::nan("")).error().code == kicad::ErrorCode::InvalidArgument);
    // A page too big to hold at that resolution.
    auto huge = drawing;
    huge.pages[0].width = huge.pages[0].height = 14400.0;
    CHECK(kicad::detail::drawingPixels(huge, 0, 10000.0).error().code == kicad::ErrorCode::RenderingFailed);
}

#if KICAD_RW_WITH_POPPLER
TEST_CASE("drawing pixels: a board's PNG looks as Poppler paints its PDF") {
    auto board = kicad::Board::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE(board.has_value());
    const auto pdf = board->pdfData({});
    REQUIRE(pdf.has_value());
    const std::unique_ptr<poppler::document> document{
        poppler::document::load_from_raw_data(reinterpret_cast<const char*>(pdf->data()), static_cast<int>(pdf->size()))};
    REQUIRE(document != nullptr);
    for (int page = 0; page < document->pages(); ++page) {
        const std::unique_ptr<poppler::page> drawn{document->create_page(page)};
        REQUIRE(drawn != nullptr);
        poppler::page_renderer renderer;
        renderer.set_render_hints(poppler::page_renderer::antialiasing | poppler::page_renderer::text_antialiasing);
        renderer.set_image_format(poppler::image::format_argb32);
        renderer.set_paper_color(0x00000000);
        const poppler::image rendered = renderer.render_page(drawn.get(), 100.0, 100.0);
        REQUIRE(rendered.is_valid());
        // Poppler's pixels are premultiplied ARGB in native order: taken
        // out of their alpha, as the PNG holds them.
        DecodedImage theirs{static_cast<std::uint32_t>(rendered.width()), static_cast<std::uint32_t>(rendered.height()), {}};
        for (int y = 0; y < rendered.height(); ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(rendered.const_data() + static_cast<std::ptrdiff_t>(y) * rendered.bytes_per_row());
            for (int x = 0; x < rendered.width(); ++x) {
                const std::uint32_t pixel = row[x];
                const unsigned alpha = pixel >> 24;
                for (const int shift : {16, 8, 0}) {
                    const unsigned value = pixel >> shift & 0xffU;
                    theirs.rgba.push_back(static_cast<unsigned char>(alpha == 0 ? 0 : std::min(255U, (value * 255U + alpha / 2) / alpha)));
                }
                theirs.rgba.push_back(static_cast<unsigned char>(alpha));
            }
        }
        const auto png = board->pngData({}, static_cast<std::size_t>(page), 100.0);
        REQUIRE(png.has_value());
        const auto ours = kicad::detail::decodePixels(*png);
        REQUIRE(ours.has_value());
        // Poppler's page rounded down and ours up; edges antialiased a
        // little apart, thin lines that Poppler moves onto whole pixels, and
        // Helvetica in whichever face each finds, but the same picture: a
        // mean of 0.4 to 0.7 levels apart when written, with 0.4% of the
        // pixels more than a quarter apart, and 0.1% more than half.
        CHECK(std::abs(static_cast<long>(ours->width) - static_cast<long>(theirs.width)) <= 1);
        CHECK(std::abs(static_cast<long>(ours->height) - static_cast<long>(theirs.height)) <= 1);
        CHECK(meanDifference(*ours, theirs) < 1.5);
        CHECK(shareApart(*ours, theirs, 64.0) < 0.015);
        CHECK(shareApart(*ours, theirs, 128.0) < 0.005);
    }
}
#endif
