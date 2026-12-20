/// @file
/// A document drawn as pages of painting operations, in drawing coordinates,
/// for the PDF, PostScript and SVG writers to write out each in its own
/// format.
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/ImageResolution.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Path.hpp"
#include "QiCad/Geometry/StrokeStyle.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail {

    /// Maps drawing coordinates (the stylesheet's transform applied to
    /// the document's millimetres, y down) onto page points, y up.
    struct PageMapping {
        double scale = 1.0;
        Vector2d origin;  ///< The drawing point at the page's lower left corner.
        double pageHeight = 0.0;

        /// The page point that the drawing point `p` is at.
        [[nodiscard]] Vector2d operator()(const Vector2d& p) const {
            return Vector2d((p.x() - origin.x()) * scale, pageHeight - (p.y() - origin.y()) * scale);
        }
    };

    /// How a stroke's ends, corners and dashes are drawn, in drawing units.
    /// The defaults are those PDF and PostScript start a page with, so a
    /// stroke left in them writes no style of its own.
    using StrokeStyle = geo::StrokeStyle<double>;

    /// An image a drawing places: its pixels, the bytes they were decoded
    /// from (a PNG, JPEG or BMP, as `format` says), for formats that embed
    /// those, and its horizontal resolution (see imagePpi()).
    struct DrawnImage {
        DecodedImage pixels;
        std::vector<std::uint8_t> encoded;
        ImageFormat format = ImageFormat::Png;
        long pixelsPerInch = 300;
    };

    /// One page of a drawing.  Its operations paint in order, each in the
    /// colour last set; lengths are in drawing units.
    struct DrawnPage {
        /// Paint what follows in this colour (its alpha the opacity).
        struct SetColour {
            Color4f color;
        };
        /// Fill `shape` by the non-zero winding rule.
        struct Fill {
            geo::BRep2d shape;
        };
        /// Stroke `shape` `width` wide, as `style` says.  A BRep's loops that
        /// end where they start are stroked closed, joined at that point and
        /// with no ends; any other loop, and every Path, has two ends.
        struct Stroke {
            std::variant<geo::BRep2d, geo::Path2d> shape;
            double width;
            StrokeStyle style = {};
        };
        /// Stroke `lines` `width` wide, clipped to `region` by the non-zero
        /// winding rule.
        struct Hatch {
            geo::BRep2d region;
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            double width;
        };
        /// Fill Drawing::glyphs[`glyph`], placed by `matrix`.
        struct Glyph {
            std::size_t glyph;
            geo::Matrix3x3d matrix;
        };
        /// Paint Drawing::images[`image`] over the unit square (x
        /// right, y down, the image's top-left corner at the origin) placed
        /// by `matrix`.
        struct Image {
            std::size_t image;
            geo::Matrix3x3d matrix;
            /// Its opacity, 0 to 1; absent is 1.
            std::optional<double> opacity;
        };
        /// A line of `text` (UTF-8), invisible, for finding and copying: it
        /// spans the unit square (x right along the line, y down) placed by
        /// `matrix`, its baseline at y = 0.8, so that the square is the
        /// line's box from the top of its letters to below their baseline.
        /// PDF and SVG write it over the glyphs that draw the line;
        /// PostScript, which has no invisible text, leaves it out.
        struct Text {
            std::string text;
            geo::Matrix3x3d matrix;
            /// Each character's share of the square's width, in order, so
            /// that it lies over its glyph and the gaps between words are
            /// where they are drawn; empty to share it evenly, a space a
            /// quarter of another character's share.
            std::vector<double> advances = {};
        };
        using Operation = std::variant<SetColour, Fill, Stroke, Hatch, Glyph, Image, Text>;

        /// A note shown over `box`, such as a footprint's reference and
        /// value: written by PDF and SVG, not PostScript.
        struct Popup {
            geo::Box2d box;
            std::string text;
        };
        /// A link from `box` to `uri`, outside the drawing.
        struct Link {
            geo::Box2d box;
            std::string uri;
        };
        /// A link from `box` to the page or place the drawing names `page`
        /// (see `name` and `places`; namedPage()).  A link to a name nothing
        /// has is left out.
        struct PageLink {
            geo::Box2d box;
            std::string page;
        };
        using Annotation = std::variant<Popup, Link, PageLink>;

        /// The page's size in points.
        double width = 0.0;
        double height = 0.0;
        /// How drawing coordinates map onto this page.
        PageMapping mapping;
        /// The name links reach this page by, and a PDF's named destination
        /// for it: none when empty.  Where pages share a name, it is the
        /// first's.
        std::string name;
        std::string title;
        Color4f titleColour;
        std::vector<Operation> operations;
        /// Areas of the page, in drawing coordinates, that show a note or
        /// lead elsewhere when clicked.
        std::vector<Annotation> annotations;

        /// A spot on the page links can lead to, by `name`: a PDF's named
        /// destination, shown zoomed to `box` (zoomedView()).
        struct Place {
            std::string name;
            geo::Box2d box;
        };
        /// The page's places.  Where a place shares a name with a page or an
        /// earlier place, the first wins.
        std::vector<Place> places;
    };

    /// A drawing's pages, each its own size, filled with `background` before
    /// its operations.
    struct Drawing {
        /// An entry in a PDF's outline (its bookmarks): `title` (UTF-8),
        /// leading to pages[`page`], zoomed to `box` (in that page's drawing
        /// coordinates) where it has one, else the whole page fitted, with
        /// `children` nested under it.  Entries at the top level start open,
        /// those below closed (our convention).  PostScript and SVG leave the
        /// outline out.
        struct OutlineEntry {
            std::string title;
            std::size_t page = 0;
            std::optional<geo::Box2d> box;
            std::vector<OutlineEntry> children;
        };

        std::vector<DrawnPage> pages;
        /// The outline's top-level entries, in order; an entry for a page the
        /// drawing does not have is left out, with its children.
        std::vector<OutlineEntry> outline;
        /// The shapes DrawnPage::Glyph places, y down, drawn once each.
        std::vector<geo::BRep2d> glyphs;
        /// The images DrawnPage::Image places.
        std::vector<DrawnImage> images;
        Color4f background;
    };

    /// The images a drawing places, each decoded once however often it is
    /// placed, and however many items hold the same bytes.
    class ImageSet {
    public:
        /// The index in images() of the image `bytes` encode, decoding it the
        /// first time.  Fails with ErrorCode::InvalidValue when no available
        /// decoder (PNG, JPEG when built with libjpeg, and with `bmp` BMP) can
        /// decode it, or it has no pixels.
        [[nodiscard]] Result<std::size_t> add(std::span<const std::uint8_t> bytes, bool bmp = false);

        /// The images, each once.
        [[nodiscard]] const std::vector<DrawnImage>& images() const noexcept { return _images; }

        /// Takes the images, leaving none.
        [[nodiscard]] std::vector<DrawnImage> take() noexcept {
            _index.clear();
            return std::move(_images);
        }

    private:
        std::vector<DrawnImage> _images;
        std::map<std::vector<std::uint8_t>, std::size_t> _index;
    };

    /// `images[index]` placed upright, centred on `center` (drawing
    /// millimetres, y down), `scale` times the size its pixels have at
    /// its horizontal resolution: 300 pixels per inch when it records none
    /// that is usable (see imagePpi()).  Vertical resolution is ignored.
    [[nodiscard]] DrawnPage::Image placedImage(const ImageSet& images, std::size_t index, const Vector2d& center, double scale);

    /// `drawing` as a PDF file, a page for each of its pages.
    [[nodiscard]] std::vector<std::uint8_t> drawingPdf(const Drawing& drawing);

    /// Page `page` of `drawing` painted into pixels at `dotsPerInch`, as a
    /// PDF viewer paints drawingPdf() of it: rows top first, 8-bit RGBA
    /// with straight (not premultiplied) alpha, the page's size in points
    /// at that resolution rounded up.  It starts clear and takes the
    /// background, then each operation in turn: its shape filled by the
    /// non-zero winding rule (a stroke's as its pieces, see
    /// BRep::strokedRunParts(); hatching's lines in the plain style clipped
    /// to its region), each pixel taking the colour as much as the share of
    /// it covered times the colour's opacity, over what is there.  The share
    /// covered is the mean, over sixteen lines evenly down the pixel, of the
    /// part of each line across it where the shape winds round.  Curves
    /// are taken as lines no more than a twentieth of a pixel from them.  As
    /// viewers draw them, strokes and hatching lines thinner than a pixel
    /// (none wide among them) are a pixel wide.  An image shows the pixel under
    /// each pixel's centre, or where it is shrunk the mean of an even grid
    /// of points across the pixel.  Invisible text, notes and links paint
    /// nothing.  Fails with ErrorCode::InvalidArgument when `page` is past
    /// the last page or `dotsPerInch` is not above 0 and at most 10000, and
    /// with ErrorCode::RenderingFailed when the page would have more than
    /// 2^28 pixels.
    [[nodiscard]] Result<DecodedImage> drawingPixels(const Drawing& drawing, std::size_t page, double dotsPerInch);

    /// `drawing` as a PostScript file, a page for each of its pages.
    [[nodiscard]] std::vector<std::uint8_t> drawingPostScript(const Drawing& drawing);

    /// Page `page` of `drawing` as an SVG file.  Each page is a file of its
    /// own, so a link to another page leads to `pageFile` of that page's
    /// index, and is left out when there is no `pageFile`.
    [[nodiscard]] std::vector<std::uint8_t> drawingSvg(const Drawing& drawing, std::size_t page,
                                                       const std::function<std::string(std::size_t)>& pageFile = {});

    /// How many characters UTF-8 `text` holds: its bytes that start one.
    [[nodiscard]] inline std::size_t characterCount(std::string_view text) {
        std::size_t out = 0;
        for (const char c : text) {
            out += (static_cast<unsigned char>(c) & 0xC0U) != 0x80 ? 1 : 0;
        }
        return out;
    }

    /// The index of the page `drawing` names `name`: the first, where pages
    /// share it; else of the page holding the first place so named.
    [[nodiscard]] std::optional<std::size_t> namedPage(const Drawing& drawing, std::string_view name);

    /// A view of `page` zoomed to `box` (drawing coordinates): its top
    /// left corner in page points and its zoom, such that `box` fills as much
    /// of a window the page's shape as it can, centred, but kept within the
    /// page.  PDF's `/XYZ`, which
    /// viewers honour more widely than `/FitR`.
    struct ZoomedView {
        double left = 0.0;
        double top = 0.0;
        double zoom = 1.0;
    };
    [[nodiscard]] ZoomedView zoomedView(const DrawnPage& page, const geo::Box2d& box);

    /// A number for a PDF, PostScript or SVG file.
    inline std::string drawingNumber(double value) {
        // As "%.4f" prints it.  Tens of thousandths are counted directly
        // unless the value lies so near halfway between two that rounding
        // its product could differ from rounding the value itself, or is too
        // large to count; those are left to std::to_chars, which rounds as
        // printf does but far more slowly.
        if (value < 5e-5 && value > -5e-5) {
            value = 0.0;
        }
        const double scaled = value * 1e4;
        const double rounded = std::nearbyint(scaled);
        if (std::abs(scaled) >= 1e15 || std::abs(std::abs(scaled - rounded) - 0.5) < 1e-6) {
            char buffer[400];
            const auto end = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 4).ptr;
            return std::string(buffer, end);
        }
        const bool negative = rounded < 0.0;
        auto count = static_cast<unsigned long long>(negative ? -rounded : rounded);
        char buffer[32];
        char* at = buffer + sizeof buffer;
        for (int i = 0; i < 4; ++i) {
            *--at = static_cast<char>('0' + count % 10);
            count /= 10;
        }
        *--at = '.';
        do {
            *--at = static_cast<char>('0' + count % 10);
            count /= 10;
        } while (count != 0);
        if (negative) {
            *--at = '-';
        }
        return std::string(at, buffer + sizeof buffer);
    }

}  // namespace qicad::detail
