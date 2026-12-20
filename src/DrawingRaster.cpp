/// @file
/// A page of a Drawing painted into pixels, for Board::pngData: each
/// operation's shape filled by the non-zero winding rule, antialiased by the
/// share of each pixel it covers (exact across, sampled down), and laid over
/// what is there already in its colour and opacity, as a PDF viewer paints
/// the PDF of the same drawing.
#include <algorithm>
#include <ranges>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "Detail/Drawing.hpp"
#include "QiCad/Geometry/Transform.hpp"

namespace qicad::detail {

    namespace {

        using geo::BRep2d;

        /// How far from its curve a line standing in for it may stray, in
        /// pixels: far less than antialiasing shows.
        constexpr double pixelTolerance = 1.0 / 20.0;

        /// The most pixels a page may have: a gigabyte of them.
        constexpr double mostPixels = 268435456.0;

        /// An affine map of the plane: p' = origin + x across + y down.
        struct Affine {
            Vector2d origin;
            Vector2d across;
            Vector2d down;

            static Affine of(const geo::Matrix3x3d& matrix) {
                const Vector2d origin = geo::transformPoint(matrix, Vector2d(0.0, 0.0));
                return {origin, geo::transformPoint(matrix, Vector2d(1.0, 0.0)) - origin, geo::transformPoint(matrix, Vector2d(0.0, 1.0)) - origin};
            }

            [[nodiscard]] Vector2d operator()(const Vector2d& p) const { return origin + across * p.x() + down * p.y(); }

            /// At least as much as it stretches any length.
            [[nodiscard]] double stretch() const { return std::sqrt(across.dot(across) + down.dot(down)); }

            /// Its inverse, if it has one.
            [[nodiscard]] std::optional<Affine> inverse() const {
                const double determinant = across.x() * down.y() - across.y() * down.x();
                if (!(std::abs(determinant) > 0.0)) {
                    return std::nullopt;
                }
                const Vector2d inverseAcross(down.y() / determinant, -across.y() / determinant);
                const Vector2d inverseDown(-down.x() / determinant, across.x() / determinant);
                return Affine{-(inverseAcross * origin.x() + inverseDown * origin.y()), inverseAcross, inverseDown};
            }
        };

        /// Lines in page pixels, x right and y down, each winding one way
        /// or the other round the points to its side, and the box they
        /// span.
        struct Lines {
            /// A straight piece of an outline, and which way it turns about what it encloses.
            struct Segment {
                Vector2d from;
                Vector2d to;
                double winding;
            };
            std::vector<Segment> segments;
            double left = 0.0;
            double top = 0.0;
            double right = -1.0;
            double bottom = -1.0;

            void clear() {
                segments.clear();
                left = top = 0.0;
                right = bottom = -1.0;
            }

            [[nodiscard]] bool empty() const { return segments.empty(); }

            void add(const Vector2d& from, const Vector2d& to, double winding) {
                if (segments.empty()) {
                    left = right = from.x();
                    top = bottom = from.y();
                }
                for (const Vector2d& p : {from, to}) {
                    left = std::min(left, p.x());
                    right = std::max(right, p.x());
                    top = std::min(top, p.y());
                    bottom = std::max(bottom, p.y());
                }
                segments.push_back({from, to, winding});
            }

            /// Every loop of `shape`, its curves replaced by lines to within
            /// pixelTolerance once mapped by `map` into pixels, each winding
            /// `winding` times as the loop does.
            void add(const BRep2d& shape, const Affine& map, double winding) {
                const double stretch = map.stretch();
                if (!(stretch > 0.0)) {
                    return;
                }
                const BRep2d flat = shape.flattened(pixelTolerance / stretch);
                for (const auto& loop : flat.loops) {
                    for (const auto& edge : loop.edges) {
                        add(map(BRep2d::startPoint(edge)), map(BRep2d::endPoint(edge)), winding);
                    }
                }
            }
        };

        /// How many lines across each pixel row the winding is sampled
        /// along: as many levels of coverage as an edge along a row shows.
        constexpr int samplesPerRow = 16;

        /// How much of each pixel of a window of the page the lines added
        /// cover by the non-zero winding rule, row by row from the top:
        /// along each of samplesPerRow lines across a row, the stretches
        /// where the lines wind round a non-zero number of times, each
        /// covering the pixels it crosses by as much of them as it spans,
        /// and a pixel's share the mean over the lines.  Overlaps count once.
        class Coverage {
        public:
            /// Clears the window `width` by `height` pixels from (`left`,
            /// `top`).
            void reset(long left, long top, long width, long height) {
                _left = left;
                _top = top;
                _width = width;
                _height = height;
                _edges.clear();
                _active.clear();
                _next = 0;
                _row = 0;
            }

            [[nodiscard]] long left() const { return _left; }
            [[nodiscard]] long top() const { return _top; }
            [[nodiscard]] long width() const { return _width; }
            [[nodiscard]] long height() const { return _height; }

            /// Adds `lines`, before the first row is read.
            void add(const Lines& lines) {
                const Vector2d offset(static_cast<double>(_left), static_cast<double>(_top));
                const auto height = static_cast<double>(_height);
                for (const auto& segment : lines.segments) {
                    Vector2d a = segment.from - offset;
                    Vector2d b = segment.to - offset;
                    int winding = segment.winding < 0.0 ? -1 : 1;
                    if (a.y() > b.y()) {
                        std::swap(a, b);
                        winding = -winding;
                    }
                    // None along a row, and none above or below the window.
                    if (!(a.y() < b.y()) || b.y() <= 0.0 || a.y() >= height) {
                        continue;
                    }
                    _edges.push_back({a.y(), b.y(), a.x(), (b.x() - a.x()) / (b.y() - a.y()), winding});
                }
                std::ranges::sort(_edges, {}, &Edge::top);
            }

            /// The share of each pixel of the next row of the window covered,
            /// from 0 to 1, into `out`.
            void next(std::vector<float>& out) {
                const auto row = static_cast<double>(_row++);
                const auto width = static_cast<std::size_t>(_width);
                _cells.assign(width + 2, 0.0);
                // The edges reaching into this row.
                while (_next < _edges.size() && _edges[_next].top < row + 1.0) {
                    _active.push_back(_next++);
                }
                std::erase_if(_active, [&](std::size_t i) { return _edges[i].bottom <= row; });
                if (!_active.empty()) {
                    constexpr double weight = 1.0 / samplesPerRow;
                    for (int sample = 0; sample < samplesPerRow; ++sample) {
                        const double y = row + (sample + 0.5) * weight;
                        _crossings.clear();
                        for (const std::size_t i : _active) {
                            const Edge& edge = _edges[i];
                            if (edge.top <= y && y < edge.bottom) {
                                _crossings.push_back({edge.x + (y - edge.top) * edge.slope, edge.winding});
                            }
                        }
                        std::ranges::sort(_crossings, {}, &Crossing::x);
                        int winding = 0;
                        double start = 0.0;
                        for (const Crossing& crossing : _crossings) {
                            const int before = winding;
                            winding += crossing.winding;
                            if (before == 0 && winding != 0) {
                                start = crossing.x;
                            } else if (before != 0 && winding == 0) {
                                span(start, crossing.x, weight);
                            }
                        }
                    }
                }
                out.resize(width);
                double sum = 0.0;
                for (std::size_t x = 0; x < width; ++x) {
                    sum += _cells[x];
                    out[x] = static_cast<float>(std::clamp(sum, 0.0, 1.0));
                }
            }

        private:
            /// An edge of an outline, as rows of pixels meet it.
            struct Edge {
                double top;
                double bottom;
                /// Where it is at `top`, and how far it goes across for each
                /// pixel down.
                double x;
                double slope;
                int winding;
            };

            /// Where an edge crosses the row.
            struct Crossing {
                double x;
                int winding;
            };

            /// Covers the pixels from `from` to `to` across the row by as much
            /// of each as the stretch spans, times `weight`: the change in
            /// coverage at each end, summed along the row.
            void span(double from, double to, double weight) {
                const auto width = static_cast<double>(_width);
                from = std::clamp(from, 0.0, width);
                to = std::clamp(to, 0.0, width);
                if (!(from < to)) {
                    return;
                }
                for (const auto& [at, sign] : {std::pair{from, weight}, std::pair{to, -weight}}) {
                    const double whole = std::floor(at);
                    const auto i = static_cast<std::size_t>(whole);
                    const double part = at - whole;
                    _cells[i] += sign * (1.0 - part);
                    _cells[i + 1] += sign * part;
                }
            }

            long _left = 0;
            long _top = 0;
            long _width = 0;
            long _height = 0;
            std::vector<Edge> _edges;
            std::vector<std::size_t> _active;
            std::size_t _next = 0;
            long _row = 0;
            std::vector<Crossing> _crossings;
            std::vector<double> _cells;
        };

        /// A page's pixels, painted in order, as premultiplied 8-bit RGBA.
        class Canvas {
        public:
            Canvas(long width, long height) : _width(width), _height(height), _pixels(static_cast<std::size_t>(width * height) * 4, 0) {}

            [[nodiscard]] long width() const { return _width; }
            [[nodiscard]] long height() const { return _height; }

            /// The window of the page the box of `lines` reaches, set in
            /// `coverage`, or false when it reaches none.
            [[nodiscard]] bool window(const Lines& lines, Coverage& coverage) const {
                if (lines.empty() || !(lines.right > 0.0) || !(lines.bottom > 0.0) || !(lines.left < static_cast<double>(_width)) ||
                    !(lines.top < static_cast<double>(_height))) {
                    return false;
                }
                const long left = std::max(0L, static_cast<long>(std::floor(lines.left)));
                const long top = std::max(0L, static_cast<long>(std::floor(lines.top)));
                const long right = std::min(_width, static_cast<long>(std::ceil(lines.right)) + 1);
                const long bottom = std::min(_height, static_cast<long>(std::ceil(lines.bottom)) + 1);
                if (right <= left || bottom <= top) {
                    return false;
                }
                coverage.reset(left, top, right - left, bottom - top);
                return true;
            }

            /// Lays `colour` (red, green and blue from 0 to 255, its alpha
            /// the opacity) over pixel (`x`, `y`) where `share` of it is
            /// covered.
            void blend(long x, long y, const Color4f& colour, double share) {
                const double alpha = std::clamp(static_cast<double>(colour[3]), 0.0, 1.0) * share;
                if (!(alpha > 0.0)) {
                    return;
                }
                std::uint8_t* pixel = &_pixels[static_cast<std::size_t>(y * _width + x) * 4];
                const double keep = 1.0 - alpha;
                for (std::size_t c = 0; c < 3; ++c) {
                    const double paint = std::clamp(static_cast<double>(colour[c]), 0.0, 255.0) * alpha;
                    pixel[c] = static_cast<std::uint8_t>(std::lround(std::min(255.0, paint + pixel[c] * keep)));
                }
                pixel[3] = static_cast<std::uint8_t>(std::lround(std::min(255.0, 255.0 * alpha + pixel[3] * keep)));
            }

            /// Lays `colour` over every pixel of `coverage`'s window, as much
            /// as it is covered.
            void paint(Coverage& coverage, const Color4f& colour) {
                for (long y = 0; y < coverage.height(); ++y) {
                    coverage.next(_row);
                    for (long x = 0; x < coverage.width(); ++x) {
                        blend(coverage.left() + x, coverage.top() + y, colour, _row[static_cast<std::size_t>(x)]);
                    }
                }
            }

            /// The pixels with their alpha taken out of their colour, rows top
            /// first.
            [[nodiscard]] DecodedImage image() const {
                DecodedImage out{static_cast<std::uint32_t>(_width), static_cast<std::uint32_t>(_height), _pixels};
                for (std::size_t at = 0; at < out.rgba.size(); at += 4) {
                    const unsigned alpha = out.rgba[at + 3];
                    if (alpha == 0) {
                        out.rgba[at] = out.rgba[at + 1] = out.rgba[at + 2] = 0;
                    } else if (alpha < 255) {
                        for (std::size_t c = 0; c < 3; ++c) {
                            out.rgba[at + c] = static_cast<unsigned char>(std::min(255U, (out.rgba[at + c] * 255U + alpha / 2) / alpha));
                        }
                    }
                }
                return out;
            }

        private:
            long _width;
            long _height;
            std::vector<std::uint8_t> _pixels;
            std::vector<float> _row;
        };

        /// Paints the operations of one page.
        class Painter {
        public:
            Painter(const Drawing& drawing, const DrawnPage& page, double dotsPerInch, Canvas& canvas)
                : _drawing(drawing), _canvas(canvas), _colour(drawing.background) {
                // Drawing coordinates to page points (y up), then to pixels
                // (y down from the page's top).
                const PageMapping& mapping = page.mapping;
                const double k = dotsPerInch / 72.0;
                _toPixels = geo::translationMatrix(Vector2d(0.0, k * page.height)) * geo::scaleMatrix(Vector2d(k, -k)) *
                            geo::translationMatrix(Vector2d(0.0, mapping.pageHeight)) * geo::scaleMatrix(Vector2d(mapping.scale, -mapping.scale)) *
                            geo::translationMatrix(Vector2d(-mapping.origin.x(), -mapping.origin.y()));
                _map = Affine::of(_toPixels);
                // The background over the whole page.
                Coverage whole;
                whole.reset(0, 0, canvas.width(), canvas.height());
                _lines.clear();
                const auto w = static_cast<double>(canvas.width());
                const auto h = static_cast<double>(canvas.height());
                _lines.add(Vector2d(0.0, 0.0), Vector2d(0.0, h), 1.0);
                _lines.add(Vector2d(w, h), Vector2d(w, 0.0), 1.0);
                whole.add(_lines);
                canvas.paint(whole, drawing.background);
            }

            void paint(const DrawnPage::Operation& operation) {
                std::visit([&](const auto& op) { paint(op); }, operation);
            }

        private:
            void paint(const DrawnPage::SetColour& op) { _colour = op.color; }

            void paint(const DrawnPage::Fill& op) {
                _lines.clear();
                _lines.add(op.shape, _map, 1.0);
                fill();
            }

            void paint(const DrawnPage::Stroke& op) {
                const double stretch = _map.stretch();
                if (!(stretch > 0.0)) {
                    return;
                }
                // No stroke is thinner than a pixel, as viewers draw them.
                const double width = std::max(op.width, std::sqrt(2.0) / stretch);
                const double tolerance = pixelTolerance / stretch;
                const std::vector<BRep2d> parts =
                    std::visit([&](const auto& shape) { return shape.strokedParts(width, op.style, tolerance); }, op.shape);
                _lines.clear();
                for (const BRep2d& part : parts) {
                    _lines.add(part, _map, part.signedArea() < 0.0 ? -1.0 : 1.0);
                }
                fill();
            }

            void paint(const DrawnPage::Hatch& op) {
                // The lines, in the plain stroke style: each a band square at
                // its ends, all winding the same way.
                const double stretch = _map.stretch();
                if (!(stretch > 0.0) || op.lines.empty()) {
                    return;
                }
                const double half = std::max(op.width, std::sqrt(2.0) / stretch) / 2;
                _lines.clear();
                for (const auto& [from, to] : op.lines) {
                    const Vector2d along = to - from;
                    const double length = along.magnitude();
                    if (!(length > 0.0)) {
                        continue;
                    }
                    const Vector2d side = Vector2d(-along.y(), along.x()) * (half / length);
                    const Vector2d corners[] = {_map(from - side), _map(to - side), _map(to + side), _map(from + side)};
                    for (int i = 0; i < 4; ++i) {
                        _lines.add(corners[i], corners[(i + 1) % 4], 1.0);
                    }
                }
                Lines region;
                region.add(op.region, _map, 1.0);
                if (region.empty() || _lines.empty()) {
                    return;
                }
                // Within the region's box: where the lines cover, as far as
                // the region does.
                Lines both = region;
                both.left = std::max(region.left, _lines.left);
                both.top = std::max(region.top, _lines.top);
                both.right = std::min(region.right, _lines.right);
                both.bottom = std::min(region.bottom, _lines.bottom);
                if (!(both.left < both.right) || !(both.top < both.bottom) || !_canvas.window(both, _coverage)) {
                    return;
                }
                Coverage clip;
                clip.reset(_coverage.left(), _coverage.top(), _coverage.width(), _coverage.height());
                clip.add(region);
                _coverage.add(_lines);
                std::vector<float> rows;
                std::vector<float> clipped;
                for (long y = 0; y < _coverage.height(); ++y) {
                    _coverage.next(rows);
                    clip.next(clipped);
                    for (long x = 0; x < _coverage.width(); ++x) {
                        const auto i = static_cast<std::size_t>(x);
                        _canvas.blend(_coverage.left() + x, _coverage.top() + y, _colour, static_cast<double>(rows[i]) * clipped[i]);
                    }
                }
            }

            void paint(const DrawnPage::Glyph& op) {
                if (op.glyph >= _drawing.glyphs.size()) {
                    return;
                }
                _lines.clear();
                _lines.add(_drawing.glyphs[op.glyph], Affine::of(_toPixels * op.matrix), 1.0);
                fill();
            }

            void paint(const DrawnPage::Image& op) {
                if (op.image >= _drawing.images.size()) {
                    return;
                }
                const DecodedImage& pixels = _drawing.images[op.image].pixels;
                if (pixels.width == 0 || pixels.height == 0 || pixels.rgba.size() < static_cast<std::size_t>(pixels.width) * pixels.height * 4) {
                    return;
                }
                // The image's own alpha, times its opacity.
                const double opacity = op.opacity.value_or(1.0);
                // The unit square, x right and y down, placed in pixels.
                const Affine place = Affine::of(_toPixels * op.matrix);
                const std::optional<Affine> back = place.inverse();
                if (!back) {
                    return;
                }
                const Vector2d corners[] = {place(Vector2d(0.0, 0.0)), place(Vector2d(1.0, 0.0)), place(Vector2d(1.0, 1.0)), place(Vector2d(0.0, 1.0))};
                _lines.clear();
                for (int i = 0; i < 4; ++i) {
                    _lines.add(corners[i], corners[(i + 1) % 4], 1.0);
                }
                if (!_canvas.window(_lines, _coverage)) {
                    return;
                }
                _coverage.add(_lines);
                // Each pixel shows the image pixel under its centre, or where
                // the image is shrunk, the mean of those under an even grid of
                // points across it, as many each way as image pixels it spans.
                const auto width = static_cast<double>(pixels.width);
                const auto height = static_cast<double>(pixels.height);
                const Vector2d stepAcross(back->across.x() * width, back->across.y() * height);
                const Vector2d stepDown(back->down.x() * width, back->down.y() * height);
                const double span = std::max(std::abs(stepAcross.x()) + std::abs(stepDown.x()), std::abs(stepAcross.y()) + std::abs(stepDown.y()));
                const int samples = std::clamp(static_cast<int>(std::ceil(span - 1e-9)), 1, 8);
                std::vector<float> rows;
                for (long y = 0; y < _coverage.height(); ++y) {
                    _coverage.next(rows);
                    for (long x = 0; x < _coverage.width(); ++x) {
                        const double share = rows[static_cast<std::size_t>(x)];
                        if (!(share > 0.0)) {
                            continue;
                        }
                        const long px = _coverage.left() + x;
                        const long py = _coverage.top() + y;
                        double sum[4] = {0.0, 0.0, 0.0, 0.0};
                        for (int sy = 0; sy < samples; ++sy) {
                            for (int sx = 0; sx < samples; ++sx) {
                                const Vector2d at((static_cast<double>(px) + (sx + 0.5) / samples), (static_cast<double>(py) + (sy + 0.5) / samples));
                                const Vector2d uv = (*back)(at);
                                const auto ix = static_cast<std::size_t>(std::clamp(std::floor(uv.x() * width), 0.0, width - 1.0));
                                const auto iy = static_cast<std::size_t>(std::clamp(std::floor(uv.y() * height), 0.0, height - 1.0));
                                const unsigned char* source = &pixels.rgba[(iy * pixels.width + ix) * 4];
                                const double a = source[3] / 255.0 * opacity;
                                for (int c = 0; c < 3; ++c) {
                                    sum[c] += source[c] * a;
                                }
                                sum[3] += a;
                            }
                        }
                        if (!(sum[3] > 0.0)) {
                            continue;
                        }
                        const double count = static_cast<double>(samples) * samples;
                        const Color4f colour(static_cast<float>(sum[0] / sum[3]), static_cast<float>(sum[1] / sum[3]), static_cast<float>(sum[2] / sum[3]),
                                             _colour[3] * static_cast<float>(sum[3] / count));
                        _canvas.blend(px, py, colour, share);
                    }
                }
            }

            /// Invisible text paints nothing.
            void paint(const DrawnPage::Text&) {}

            /// Lays the colour over the pixels `_lines` covers.
            void fill() {
                if (!_canvas.window(_lines, _coverage)) {
                    return;
                }
                _coverage.add(_lines);
                _canvas.paint(_coverage, _colour);
            }

            const Drawing& _drawing;
            Canvas& _canvas;
            Color4f _colour;
            geo::Matrix3x3d _toPixels;
            Affine _map;
            Lines _lines;
            Coverage _coverage;
        };

    }  // namespace

    Result<DecodedImage> drawingPixels(const Drawing& drawing, std::size_t page, double dotsPerInch) {
        if (!(dotsPerInch > 0) || dotsPerInch > 10000) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the resolution must be above 0 and at most 10000 dots per inch"});
        }
        if (page >= drawing.pages.size()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "page " + std::to_string(page) + " is past the drawing's " +
                                                                         std::to_string(drawing.pages.size()) + " page(s)"});
        }
        const DrawnPage& drawn = drawing.pages[page];
        const double k = dotsPerInch / 72.0;
        const double width = std::max(1.0, std::ceil(drawn.width * k - 1e-6));
        const double height = std::max(1.0, std::ceil(drawn.height * k - 1e-6));
        if (!(width * height <= mostPixels)) {
            return std::unexpected(Error{ErrorCode::RenderingFailed, "page " + std::to_string(page) + " would be " + std::to_string(std::llround(width)) + " by " +
                                                                         std::to_string(std::llround(height)) + " pixels at that resolution, too many to draw"});
        }
        Canvas canvas(static_cast<long>(width), static_cast<long>(height));
        Painter painter(drawing, drawn, dotsPerInch, canvas);
        for (const auto& operation : drawn.operations) {
            painter.paint(operation);
        }
        return canvas.image();
    }

}  // namespace qicad::detail
