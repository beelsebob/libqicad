// The items of one page of a schematic drawn as painting operations: see
// drawSchematicItems() in Detail/SchematicDrawing.hpp.
//
// Every glyph and outline here (pin decorations, label and sheet-pin frames,
// junction dots, line endings, the DNP cross, hatching) is this library's own
// design; the format documents say only what the stored values mean.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/FramedText.hpp"
#include "Detail/Paths.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/WorksheetDrawing.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/Items.hpp"

namespace kicad::detail {

    namespace {

        using geo::BRep2d;
        using geo::Matrix3x3d;
        using schematic::LabelShape;

        // Sizes the format leaves to the program drawing it: all ours.
        /// A font size where text gives none.
        constexpr double defaultTextSize = 1.27;
        /// A pin's length where it gives none.
        constexpr double defaultPinLength = 2.54;
        /// The inside-name offset where a symbol has no `pin_names`.
        constexpr double defaultPinNameOffset = 0.5;
        /// A junction's diameter where it gives none (or 0).
        constexpr double defaultJunctionDiameter = 0.9;
        /// A directive label's stem where it gives no length.
        constexpr double defaultDirectiveLength = 2.54;
        /// Between a line and text set beside it.
        constexpr double textGap = 0.3;
        /// A library shape's stroke where it has none at all (the format's
        /// historical default stroke).
        constexpr double historicalLibraryWidth = 0.1524;
        /// The spacing and width of hatching.
        constexpr double hatchPitch = 0.5;
        constexpr double hatchWidth = 0.1;
        /// The size of a pin decoration, and of a line ending without one.
        constexpr double decorationSize = 0.8;
        /// How opaque a DNP symbol or sheet, and its fields, are drawn.
        constexpr float dnpOpacity = 0.35f;
        /// A sheet-pin or label frame's size, in its text's heights.
        constexpr double frameScale = 1.4;

        /// Label and sheet-pin text with the escapes the format documents for
        /// characters names cannot hold (`{slash}`, `{backslash}`,
        /// `{dblquote}`, `{lt}`, `{gt}`, `{bar}`, `{colon}`, `{tab}`,
        /// `{return}`) shown as those characters.  The schematic format does
        /// not yet say that these apply to label text; the table is the symbol
        /// library directory format's, and applying it here is our convention.
        std::string unescapedName(const std::string& text) {
            static constexpr std::pair<std::string_view, std::string_view> escapes[] = {
                {"{slash}", "/"}, {"{backslash}", "\\"}, {"{dblquote}", "\""}, {"{lt}", "<"}, {"{gt}", ">"},
                {"{bar}", "|"},   {"{colon}", ":"},       {"{tab}", "\t"},     {"{return}", "\n"},
            };
            if (text.find('{') == std::string::npos) {
                return text;
            }
            std::string out;
            out.reserve(text.size());
            for (std::size_t i = 0; i < text.size();) {
                bool matched = false;
                if (text[i] == '{') {
                    for (const auto& [escape, character] : escapes) {
                        if (std::string_view(text).substr(i, escape.size()) == escape) {
                            out += character;
                            i += escape.size();
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched) {
                    out += text[i++];
                }
            }
            return out;
        }

        /// The page direction of a stored cardinal angle in degrees (y down,
        /// positive turning +x toward -y).
        Vector2d pageDirection(double degrees) {
            const double r = degrees * std::numbers::pi / 180.0;
            return Vector2d(std::cos(r), -std::sin(r));
        }

        /// The loop through `points`, closed when `close`.
        BRep2d::Loop polyline(const std::vector<Point2d>& points, bool close) {
            BRep2d::Loop loop;
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                loop.edges.emplace_back(geo::Line2d{points[i], points[i + 1]});
            }
            if (close && points.size() > 2) {
                loop.edges.emplace_back(geo::Line2d{points.back(), points.front()});
            }
            return loop;
        }

        BRep2d segment(const Point2d& a, const Point2d& b) {
            return BRep2d{{polyline({a, b}, false)}};
        }

        /// `shape` as a BRep: one loop, open for an arc, a Bézier or an open
        /// polyline.
        BRep2d shapeBRep(const schematic::GraphicShape& shape) {
            return std::visit(
                [](const auto& s) -> BRep2d {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, BRep2d>) {
                        return s;
                    } else if constexpr (std::is_same_v<S, geo::Arc2d> || std::is_same_v<S, geo::Bezier2d> || std::is_same_v<S, geo::EllipseArc2d>) {
                        BRep2d::Loop loop;
                        loop.edges.emplace_back(s);
                        return BRep2d{{std::move(loop)}};
                    } else {
                        return BRep2d(s.brep());
                    }
                },
                shape);
        }

        /// `shape` with every open loop closed, for filling.
        BRep2d closedShape(BRep2d shape) {
            for (auto& loop : shape.loops) {
                if (!loop.edges.empty() && !loop.closed(1e-9)) {
                    loop.edges.emplace_back(geo::Line2d{BRep2d::endPoint(loop.edges.back()), BRep2d::startPoint(loop.edges.front())});
                }
            }
            return shape;
        }

        /// Lines `hatchPitch` apart across `box` and past it, at `angle`
        /// degrees to x, for clipping to a region inside it.
        std::vector<std::pair<Vector2d, Vector2d>> hatchLines(const geo::Box2d& box, double angle) {
            const Vector2d along = Vector2d(std::cos(angle * std::numbers::pi / 180.0), std::sin(angle * std::numbers::pi / 180.0));
            const Vector2d across(-along.y(), along.x());
            const Vector2d centre = (box.min() + box.max()) / 2.0;
            const double reach = (box.max() - box.min()).magnitude() / 2.0 + hatchPitch;
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            for (double offset = -std::floor(reach / hatchPitch) * hatchPitch; offset <= reach; offset += hatchPitch) {
                const Vector2d middle = centre + across * offset;
                lines.emplace_back(middle - along * reach, middle + along * reach);
            }
            return lines;
        }

        /// The stroke pattern of `type` for a stroke `width` wide: our own
        /// dash, dot and gap lengths, with round ends so dots show.
        StrokeStyle strokeStyle(std::optional<StrokeType> type, double width) {
            StrokeStyle style;
            style.cap = StrokeStyle::Cap::round;
            style.join = StrokeStyle::Join::round;
            const double w = std::max(width, 0.05);
            const double dash = 5.0 * w;
            const double gap = 3.0 * w;
            switch (type.value_or(StrokeType::Solid)) {
                case StrokeType::Dash:
                    style.dashes = {dash, gap};
                    break;
                case StrokeType::Dot:
                    style.dashes = {0.0, gap};
                    break;
                case StrokeType::DashDot:
                    style.dashes = {dash, gap, 0.0, gap};
                    break;
                case StrokeType::DashDotDot:
                    style.dashes = {dash, gap, 0.0, gap, 0.0, gap};
                    break;
                case StrokeType::Solid:
                case StrokeType::Default:
                    break;
            }
            return style;
        }

        HorizontalJustification flipped(HorizontalJustification j) {
            return j == HorizontalJustification::Left ? HorizontalJustification::Right
                 : j == HorizontalJustification::Right ? HorizontalJustification::Left
                                                       : j;
        }

        VerticalJustification flipped(VerticalJustification j) {
            return j == VerticalJustification::Top ? VerticalJustification::Bottom : j == VerticalJustification::Bottom ? VerticalJustification::Top : j;
        }

        /// Text set at `anchor` on the page with its own x and down axes along
        /// `xAxis` and `downAxis`, made legible: its glyphs never mirrored, and
        /// turned to read left to right or bottom to top, its justification
        /// following so that it covers the same side of its anchor.  How text
        /// follows a turned or mirrored owner is our convention.
        struct PlacedText {
            kicad::Text text;
            Matrix3x3d matrix;
        };

        PlacedText legible(kicad::Text text, const Point2d& anchor, const Vector2d& xAxis, const Vector2d& downAxis) {
            Justification j = text.justification.value_or(Justification{});
            j.mirror = false;
            if (xAxis.x() * downAxis.y() - xAxis.y() * downAxis.x() < 0.0) {
                j.vertical = flipped(j.vertical);
            }
            double angle = std::atan2(-xAxis.y(), xAxis.x()) * 180.0 / std::numbers::pi;
            if (angle > 90.0 + 1e-6 || angle <= -90.0 + 1e-6) {
                angle += 180.0;
                j.horizontal = flipped(j.horizontal);
                j.vertical = flipped(j.vertical);
            }
            angle = std::remainder(angle, 360.0);
            text.justification = j;
            return {std::move(text), geo::RigidTransform{anchor, Angled::degrees(angle)}.matrix()};
        }

        /// `text` with a usable font: `defaultTextSize` for a size it lacks,
        /// and `thickness` (at most an eighth of its height) for a stroke
        /// width it lacks.
        kicad::Text withFont(kicad::Text text, double thickness) {
            if (!text.font.height && !text.font.width) {
                text.font.height = defaultTextSize;
            }
            text.font.height = text.font.height.value_or(*text.font.width);
            text.font.width = text.font.width.value_or(*text.font.height);
            if (!text.font.thickness && thickness > 0.0) {
                // No heavier than an eighth of the text's height, so small
                // text drawn in a heavy style stays readable.
                text.font.thickness = std::min(thickness, *text.font.height / 8.0);
            }
            return text;
        }

        /// The effective DNP of a symbol or sheet on the use `path` of its
        /// sheet: the variant's override when the variant drawn has one.
        template <class Instances>
        bool effectiveDnp(bool stored, const Instances& instances, std::string_view path, const std::optional<std::string>& variant) {
            if (!variant) {
                return stored;
            }
            for (const auto& project : instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path != path) {
                        continue;
                    }
                    for (const auto& v : instance.variants) {
                        if (v.name == *variant && v.dnp) {
                            return *v.dnp;
                        }
                    }
                }
            }
            return stored;
        }

        /// A field's shown text: `value` expanded, prefixed by its name when it shows it.
        std::string fieldText(const schematic::Property& field, const std::string& value, const Environment& environment) {
            const std::string shown = environment.shownText(value);
            if (shown.empty()) {
                return shown;
            }
            return field.showName.value_or(false) ? field.name + ": " + shown : shown;
        }

        bool fieldHidden(const schematic::Property& field) {
            return field.isPrivate || field.hide.value_or(false) || field.text.hidden.value_or(false);
        }

        /// The box bounding `box` mapped by `transform`.
        geo::Box2d transformedBox(const geo::Box2d& box, const Matrix3x3d& transform) {
            std::optional<geo::Box2d> out;
            for (const Point2d& corner : {box.min(), Point2d(box.max().x(), box.min().y()), box.max(), Point2d(box.min().x(), box.max().y())}) {
                const Point2d p = geo::transformPoint(transform, corner);
                out = out ? geo::Box2d{Point2d(std::min(out->min().x(), p.x()), std::min(out->min().y(), p.y())),
                                       Point2d(std::max(out->max().x(), p.x()), std::max(out->max().y(), p.y()))}
                          : geo::Box2d{p, p};
            }
            return *out;
        }

        /// Whether `a` sorts before `b`, runs of digits compared as numbers.
        bool naturalLess(std::string_view a, std::string_view b) {
            std::size_t i = 0;
            std::size_t j = 0;
            const auto digit = [](char c) { return c >= '0' && c <= '9'; };
            while (i < a.size() && j < b.size()) {
                if (digit(a[i]) && digit(b[j])) {
                    std::size_t ei = i;
                    std::size_t ej = j;
                    while (ei < a.size() && digit(a[ei])) ++ei;
                    while (ej < b.size() && digit(b[ej])) ++ej;
                    std::string_view x = a.substr(i, ei - i);
                    std::string_view y = b.substr(j, ej - j);
                    x.remove_prefix(std::min(x.find_first_not_of('0'), x.size()));
                    y.remove_prefix(std::min(y.find_first_not_of('0'), y.size()));
                    if (x.size() != y.size()) return x.size() < y.size();
                    if (x != y) return x < y;
                    i = ei;
                    j = ej;
                } else {
                    if (a[i] != b[j]) return a[i] < b[j];
                    ++i;
                    ++j;
                }
            }
            return a.size() - i < b.size() - j || (a.size() - i == b.size() - j && a < b);
        }

        class Painter {
        public:
            Painter(const SchematicStyles& styles, const Environment& environment, ImageSet& images)
            : _styles(styles)
            , _environment(environment)
            , _images(images)
            {
                // The stylesheet's face, where it can be found; else the
                // library's default font.
                if (!styles.drawing.font.empty()) {
                    Font probe;
                    probe.height = probe.width = 1.0;
                    probe.face = styles.drawing.font;
                    if (probe.measureText("A", environment.fontPaths, environment.useSystemFonts)) {
                        _face = styles.drawing.font;
                    }
                }
            }

            std::vector<DrawnPage::Operation> take() { return std::move(_out); }

            /// The extent of the fills, strokes and text drawn since operation `first`.
            std::optional<geo::Box2d> extentSince(std::size_t first) const {
                std::optional<geo::Box2d> extent;
                for (std::size_t i = first; i < _out.size(); ++i) {
                    const geo::Box2d b = std::visit(
                        [](const auto& op) -> geo::Box2d {
                            using O = std::decay_t<decltype(op)>;
                            if constexpr (std::is_same_v<O, DrawnPage::Fill>) {
                                return op.shape.boundingBox();
                            } else if constexpr (std::is_same_v<O, DrawnPage::Stroke>) {
                                return std::holds_alternative<BRep2d>(op.shape) ? std::get<BRep2d>(op.shape).boundingBox() : geo::Box2d{};
                            } else if constexpr (std::is_same_v<O, DrawnPage::Text>) {
                                return transformedBox(geo::Box2d{Point2d(0.0, 0.0), Point2d(1.0, 1.0)}, op.matrix);
                            } else {
                                return geo::Box2d{};
                            }
                        },
                        _out[i]);
                    if (b.size().x() > 0.0 || b.size().y() > 0.0) {
                        extent = extent ? geo::Box2d{Point2d(std::min(extent->min().x(), b.min().x()), std::min(extent->min().y(), b.min().y())),
                                                     Point2d(std::max(extent->max().x(), b.max().x()), std::max(extent->max().y(), b.max().y()))}
                                        : b;
                    }
                }
                return extent;
            }

            // --- primitives -------------------------------------------------------

            void colour(Color4f c) {
                c.a() *= _opacity;
                if (!_current || *_current != c) {
                    _current = c;
                    _out.emplace_back(DrawnPage::SetColour{c});
                }
            }

            void fill(const BRep2d& shape, const Color4f& c) {
                if (shape.loops.empty()) {
                    return;
                }
                colour(c);
                _out.emplace_back(DrawnPage::Fill{shape});
            }

            void stroke(const BRep2d& shape, double width, const Color4f& c, const StrokeStyle& style) {
                if (shape.loops.empty() || !(width > 0.0)) {
                    return;
                }
                colour(c);
                _out.emplace_back(DrawnPage::Stroke{shape, width, style});
            }

            void stroke(const BRep2d& shape, double width, const Color4f& c) { stroke(shape, width, c, strokeStyle(StrokeType::Solid, width)); }

            /// `region` (in a frame `matrix` places) hatched as `type` says.
            void hatch(const BRep2d& region, const Matrix3x3d& matrix, schematic::FillType type, const Color4f& c) {
                std::vector<std::pair<Vector2d, Vector2d>> lines;
                const auto add = [&](double angle) {
                    for (const auto& [a, b] : hatchLines(region.boundingBox(), angle)) {
                        lines.emplace_back(geo::transformPoint(matrix, a), geo::transformPoint(matrix, b));
                    }
                };
                if (type != schematic::FillType::ReverseHatch) {
                    add(45.0);
                }
                if (type != schematic::FillType::Hatch) {
                    add(-45.0);
                }
                colour(c);
                _out.emplace_back(DrawnPage::Hatch{region.transformed(matrix), std::move(lines), hatchWidth});
            }

            /// `placed`, its variables already expanded, filled in `c` and laid
            /// over with its searchable lines.
            Result<void> text(const PlacedText& placed, const Color4f& c) {
                if (placed.text.text.empty()) {
                    return {};
                }
                const kicad::Text faced = inFace(placed.text);
                auto glyphs = textBRep(faced, _environment.fontPaths, _environment.useSystemFonts, false);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                fill(glyphs->transformed(placed.matrix), c);
                auto lines = textLines(faced, _environment.fontPaths, _environment.useSystemFonts);
                if (!lines) {
                    return std::unexpected(lines.error());
                }
                for (auto& line : *lines) {
                    _out.emplace_back(DrawnPage::Text{std::move(line.text), placed.matrix * line.matrix, std::move(line.advances)});
                }
                return {};
            }

            /// The width `text`'s glyphs span, as drawn (markup applied).
            Result<double> drawnWidth(const kicad::Text& text) {
                if (text.text.empty()) {
                    return 0.0;
                }
                auto glyphs = textBRep(inFace(text), _environment.fontPaths, _environment.useSystemFonts, false);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                if (glyphs->loops.empty()) {
                    return 0.0;
                }
                const geo::Box2d box = glyphs->boundingBox();
                return box.max().x() - box.min().x();
            }

            // --- shapes -----------------------------------------------------------

            /// `item` placed by `matrix`: stroked at its own width, else
            /// `defaultWidth` (none when negative), in its own colour, else
            /// `kind`'s; filled as its fill says.  `scale` multiplies its
            /// stored widths (for prototypes drawn in units other than mm).
            void shape(const schematic::ShapeItem& item, const Matrix3x3d& matrix, const ItemStyle& kind, double defaultWidth, double scale = 1.0) {
                const BRep2d local = shapeBRep(item.shape);
                double width = defaultWidth;
                if (item.stroke && item.stroke->width) {
                    width = *item.stroke->width < 0.0 ? -1.0 : *item.stroke->width > 0.0 ? *item.stroke->width * scale : defaultWidth;
                }
                const Color4f strokeColour = _styles.colour(item.stroke ? item.stroke->color : std::nullopt, kind);
                if (item.fill && item.fill->type) {
                    const BRep2d region = closedShape(local);
                    switch (*item.fill->type) {
                        case schematic::FillType::None:
                            break;
                        case schematic::FillType::Outline:
                            fill(region.transformed(matrix), strokeColour);
                            break;
                        case schematic::FillType::Background:
                            fill(region.transformed(matrix), _styles.bodyFill.color);
                            break;
                        case schematic::FillType::Color:
                            fill(region.transformed(matrix), _styles.colour(item.fill->color, kind));
                            break;
                        case schematic::FillType::Hatch:
                        case schematic::FillType::ReverseHatch:
                        case schematic::FillType::CrossHatch:
                            hatch(region, matrix, *item.fill->type, strokeColour);
                            break;
                    }
                }
                if (width > 0.0) {
                    const BRep2d placed = local.transformed(matrix);
                    stroke(placed, width, strokeColour, strokeStyle(item.stroke ? item.stroke->type : std::nullopt, width));
                    if (local.loops.size() == 1 && !local.loops.front().edges.empty() && !local.loops.front().closed(1e-9)) {
                        const auto& edges = placed.loops.front().edges;
                        ending(item.startShape, BRep2d::startPoint(edges.front()), BRep2d::endPoint(edges.front()), width, strokeColour);
                        ending(item.endShape, BRep2d::endPoint(edges.back()), BRep2d::startPoint(edges.back()), width, strokeColour);
                    }
                }
            }

            /// A line ending at `tip`, its line arriving from toward `from`.
            void ending(const std::optional<LineEnding>& end, const Point2d& tip, const Point2d& from, double width, const Color4f& lineColour) {
                if (!end || end->style == LineEndingStyle::None || (tip - from).magnitude() == 0.0) {
                    return;
                }
                const double length = end->length.value_or(decorationSize * 1.5);
                const double across = end->width.value_or(length * 0.6);
                const double w = end->stroke && end->stroke->width && *end->stroke->width > 0.0 ? *end->stroke->width : width;
                const Color4f c = end->stroke ? _styles.colour(end->stroke->color, ItemStyle{lineColour}) : lineColour;
                const Vector2d back = (from - tip) / (from - tip).magnitude();
                const Vector2d side(-back.y(), back.x());
                switch (end->style) {
                    case LineEndingStyle::Arrow:
                        fill(BRep2d{{polyline({tip, tip + back * length + side * across / 2.0, tip + back * length - side * across / 2.0}, true)}}, c);
                        break;
                    case LineEndingStyle::ArrowOpen:
                        stroke(BRep2d{{polyline({tip + back * length + side * across / 2.0, tip, tip + back * length - side * across / 2.0}, false)}}, w, c);
                        break;
                    case LineEndingStyle::Circle:
                        stroke(BRep2d(geo::Circle2d{tip, across / 2.0}.brep()), w, c);
                        break;
                    case LineEndingStyle::Square: {
                        const double h = across / 2.0;
                        stroke(BRep2d{{polyline({tip + back * h + side * h, tip - back * h + side * h, tip - back * h - side * h, tip + back * h - side * h}, true)}}, w, c);
                        break;
                    }
                    case LineEndingStyle::None:
                        break;
                }
            }

            // --- page items -------------------------------------------------------

            void wire(const schematic::WireItem& item) {
                const ItemStyle& kind = item.bus ? _styles.bus : _styles.wire;
                connection(BRep2d{{pathLoop(item.points)}}, item.stroke, kind);
            }

            void busEntry(const schematic::BusEntryItem& item) {
                const Point2d at = item.position().position;
                connection(segment(at, at + item.size.value_or(Point2d())), item.stroke, _styles.busEntry);
            }

            void connection(const BRep2d& shape, const std::optional<Stroke>& own, const ItemStyle& kind) {
                const double width = own && own->width && *own->width > 0.0 ? *own->width : kind.strokeWidth;
                if (own && own->width && *own->width < 0.0) {
                    return;
                }
                stroke(shape, width, _styles.colour(own ? own->color : std::nullopt, kind), strokeStyle(own ? own->type : std::nullopt, width));
            }

            void junction(const schematic::JunctionItem& item) {
                const double diameter = item.diameter && *item.diameter > 0.0 ? *item.diameter : defaultJunctionDiameter;
                fill(BRep2d(geo::Circle2d{item.position().position, diameter / 2.0}.brep()), _styles.colour(item.color, _styles.junction));
            }

            void noConnect(const schematic::NoConnectItem& item) {
                for (const auto& prototype : _styles.noConnect) {
                    shape(prototype, item.position().matrix(), _styles.noConnectFlag, _styles.noConnectFlag.strokeWidth);
                }
            }

            Result<void> image(const schematic::ImageItem& item) {
                auto placed = drawImage(item, _images);
                if (!placed) {
                    return std::unexpected(placed.error());
                }
                _out.emplace_back(std::move(*placed));
                return {};
            }

            /// Free text: as stored, turned to stay legible.
            Result<void> freeText(const schematic::TextItem& item) {
                const auto& kind = _styles.text;
                return positionedText(item.text, item.position().matrix(), kind, _environment);
            }

            /// `text` in the frame `matrix` places (y down), its variables
            /// expanded in `environment`.
            Result<void> positionedText(const kicad::Text& stored, const Matrix3x3d& matrix, const ItemStyle& kind, const Environment& environment) {
                if (stored.hidden.value_or(false)) {
                    return {};
                }
                kicad::Text shown = withFont(stored, kind.strokeWidth);
                shown.text = environment.shownText(stored.text);
                const PlacedText placed = legible(std::move(shown), geo::transformPoint(matrix, Point2d()), geo::transformDirection(matrix, Vector2d(1.0, 0.0)),
                                                  geo::transformDirection(matrix, Vector2d(0.0, 1.0)));
                return text(placed, _styles.colour(stored.font.color, kind));
            }

            /// A box of `size` in the frame `matrix` places, its text set
            /// inside it by its margins (as a text box or table cell).
            Result<void> boxText(const kicad::Text& stored, const geo::Box2d& frame, const geo::RigidTransform& placement, const std::optional<Margins>& margins,
                                 const Matrix3x3d& outer, const ItemStyle& kind, const Environment& environment) {
                const FramedText framed = framedText(stored, frame, placement, margins);
                return positionedText(framed.text, outer * framed.placement.matrix(), kind, environment);
            }

            Result<void> textBox(const schematic::TextBoxItem& item, const Matrix3x3d& outer, const ItemStyle& kind, double defaultWidth, const Environment& environment) {
                schematic::ShapeItem frame;
                frame.shape = geo::Box2d{Point2d(), item.size};
                frame.stroke = item.stroke;
                frame.fill = item.fill;
                if (!frame.stroke) {
                    // A text box with no stroke has no border.
                    frame.stroke = Stroke{.width = -1.0};
                }
                shape(frame, outer * item.position().matrix(), kind, defaultWidth);
                geo::RigidTransform local = item.position();
                return boxText(item.text, geo::Box2d{Point2d(), item.size}, geo::RigidTransform{Point2d(), local.angle}, item.margins,
                               outer * geo::translationMatrix(local.position), kind, environment);
            }

            Result<void> table(const schematic::TableItem& item) {
                const ItemStyle& kind = _styles.notes;
                std::vector<geo::Box2d> boxes;
                std::optional<geo::Box2d> whole;
                for (const auto& cell : item.cells) {
                    const Point2d at = cell.position().position;
                    const geo::Box2d box{at, at + cell.size};
                    boxes.push_back(box);
                    if (cell.size.x() > 0.0 && cell.size.y() > 0.0) {
                        whole = whole ? geo::Box2d{Point2d(std::min(whole->min().x(), box.min().x()), std::min(whole->min().y(), box.min().y())),
                                                   Point2d(std::max(whole->max().x(), box.max().x()), std::max(whole->max().y(), box.max().y()))}
                                      : box;
                    }
                }
                if (!whole) {
                    return {};
                }
                // A cell lying inside another's span is covered by it.
                const auto covered = [&](std::size_t i) {
                    const geo::Box2d& b = boxes[i];
                    for (std::size_t k = 0; k < boxes.size(); ++k) {
                        const geo::Box2d& o = boxes[k];
                        if (k != i && (o.size().x() > b.size().x() + 1e-9 || o.size().y() > b.size().y() + 1e-9) && o.min().x() <= b.min().x() + 1e-9 &&
                            o.min().y() <= b.min().y() + 1e-9 && o.max().x() >= b.max().x() - 1e-9 && o.max().y() >= b.max().y() - 1e-9) {
                            return true;
                        }
                    }
                    return false;
                };
                for (std::size_t i = 0; i < item.cells.size(); ++i) {
                    const auto& cell = item.cells[i];
                    if (!(cell.size.x() > 0.0 && cell.size.y() > 0.0) || covered(i)) {
                        continue;
                    }
                    if (cell.fill && cell.fill->type) {
                        schematic::ShapeItem back;
                        back.shape = boxes[i];
                        back.fill = cell.fill;
                        back.stroke = Stroke{.width = -1.0};
                        shape(back, Matrix3x3d::identity(), kind, -1.0);
                    }
                    if (auto drawn = boxText(cell.text, geo::Box2d{Point2d(), cell.size}, geo::RigidTransform{Point2d(), cell.position().angle}, cell.margins,
                                             geo::translationMatrix(cell.position().position), kind, _environment);
                        !drawn) {
                        return drawn;
                    }
                }
                const auto lineOf = [&](const std::optional<Stroke>& own) {
                    const double width = own && own->width && *own->width > 0.0 ? *own->width : kind.strokeWidth;
                    return std::tuple{width, _styles.colour(own ? own->color : std::nullopt, kind), strokeStyle(own ? own->type : std::nullopt, width)};
                };
                const std::optional<Stroke> borderStroke = item.border ? item.border->stroke : std::nullopt;
                const std::optional<Stroke> separatorStroke = item.separators ? item.separators->stroke : std::nullopt;
                const auto [bw, bc, bs] = lineOf(borderStroke);
                const auto [sw, sc, ss] = lineOf(separatorStroke);
                const bool rows = !item.separators || item.separators->rows.value_or(true);
                const bool cols = !item.separators || item.separators->cols.value_or(true);
                const double eps = 1e-6;
                for (std::size_t i = 0; i < item.cells.size(); ++i) {
                    const geo::Box2d& b = boxes[i];
                    if (!(b.size().x() > 0.0 && b.size().y() > 0.0) || covered(i)) {
                        continue;
                    }
                    if (cols && b.max().x() < whole->max().x() - eps) {
                        stroke(segment(Point2d(b.max().x(), b.min().y()), b.max()), sw, sc, ss);
                    }
                    const bool headerRow = std::abs(b.min().y() - whole->min().y()) < eps;
                    if (b.max().y() < whole->max().y() - eps) {
                        if (headerRow && item.border && item.border->header.value_or(false)) {
                            stroke(segment(Point2d(b.min().x(), b.max().y()), b.max()), bw, bc, bs);
                        } else if (rows) {
                            stroke(segment(Point2d(b.min().x(), b.max().y()), b.max()), sw, sc, ss);
                        }
                    }
                }
                if (!item.border || item.border->external.value_or(true)) {
                    stroke(BRep2d(whole->brep()), bw, bc, bs);
                }
                return {};
            }

            void ruleArea(const schematic::RuleAreaItem& item) {
                schematic::ShapeItem boundary = item.boundary;
                boundary.shape = closedShape(shapeBRep(boundary.shape));
                shape(boundary, Matrix3x3d::identity(), _styles.ruleArea, _styles.ruleArea.strokeWidth);
            }

            // --- labels and sheets ------------------------------------------------

            /// The frame a label or sheet pin at `at` pointing `direction`
            /// draws its shape in: x along `direction`, `scale` long.
            static Matrix3x3d pointing(const Point2d& at, const Vector2d& direction, double scale) {
                const Vector2d x = direction * scale;
                const Vector2d y = Vector2d(-direction.y(), direction.x()) * scale;
                return geo::affineMatrix(geo::Matrix2x2d{x, y}, at);
            }

            /// The prototype of `shape`, or our own when the stylesheet has none:
            /// for the directive shapes a dot, a ring, a diamond and a square,
            /// each spanning x 0 to 1.
            std::vector<schematic::ShapeItem> prototype(LabelShape shape) const {
                if (const auto found = _styles.sheetPins.find(shape); found != _styles.sheetPins.end()) {
                    return found->second;
                }
                schematic::ShapeItem item;
                item.stroke = Stroke{.width = 0.1};
                switch (shape) {
                    case LabelShape::Dot:
                        item.shape = geo::Circle2d{Point2d(0.5, 0.0), 0.5};
                        item.fill = schematic::Fill{.type = schematic::FillType::Outline};
                        break;
                    case LabelShape::Round:
                        item.shape = geo::Circle2d{Point2d(0.5, 0.0), 0.5};
                        break;
                    case LabelShape::Diamond:
                        item.shape = BRep2d{{polyline({Point2d(0.0, 0.0), Point2d(0.5, -0.5), Point2d(1.0, 0.0), Point2d(0.5, 0.5)}, true)}};
                        break;
                    default:
                        item.shape = BRep2d{{polyline({Point2d(0.0, -0.5), Point2d(1.0, -0.5), Point2d(1.0, 0.5), Point2d(0.0, 0.5)}, true)}};
                        break;
                }
                return {item};
            }

            /// Text reading away from `at` along `direction` (or, when
            /// legibility turns it, ending there), starting `from` along it,
            /// centred on the line through `at` when `centred`, else sitting
            /// just beside it.
            Result<void> labelText(const kicad::Text& stored, const Point2d& at, const Vector2d& direction, double from, bool centred, const ItemStyle& kind,
                                   const Environment& environment) {
                if (stored.hidden.value_or(false)) {
                    return {};
                }
                kicad::Text shown = withFont(stored, kind.strokeWidth);
                shown.text = unescapedName(environment.shownText(stored.text));
                shown.justification = Justification{HorizontalJustification::Left, centred ? VerticalJustification::Center : VerticalJustification::Bottom};
                const Vector2d up = std::abs(direction.x()) >= std::abs(direction.y()) ? Vector2d(0.0, -1.0) : Vector2d(-1.0, 0.0);
                const Point2d anchor = at + direction * from + (centred ? Vector2d() : up * textGap);
                // The text's down axis is away from `up`, so that flipping it
                // to read left to right keeps it on the same side of its line.
                return text(legible(std::move(shown), anchor, direction, -up), _styles.colour(stored.font.color, kind));
            }

            Result<void> label(const schematic::TextItem& item) {
                const ItemStyle& kind = item.kind == schematic::TextKind::Label             ? _styles.localLabel
                                      : item.kind == schematic::TextKind::GlobalLabel       ? _styles.globalLabel
                                      : item.kind == schematic::TextKind::HierarchicalLabel ? _styles.hierarchicalLabel
                                                                                            : _styles.directiveLabel;
                const Point2d at = item.position().position;
                const Vector2d direction = pageDirection(item.position().angle.degrees());
                const Color4f c = _styles.colour(std::nullopt, kind);
                const std::size_t firstOperation = _out.size();
                const double height = withFont(item.text, 0.0).font.height.value_or(defaultTextSize);
                const double scale = height * frameScale;
                Result<void> drawn;
                switch (item.kind) {
                    case schematic::TextKind::Label:
                        drawn = labelText(item.text, at, direction, 0.0, false, kind, _environment);
                        break;
                    case schematic::TextKind::HierarchicalLabel:
                        for (const auto& part : prototype(item.shape.value_or(LabelShape::Input))) {
                            shape(part, pointing(at, direction, scale), kind, kind.strokeWidth, scale);
                        }
                        drawn = labelText(item.text, at, direction, scale + textGap, true, kind, _environment);
                        break;
                    case schematic::TextKind::GlobalLabel: {
                        kicad::Text shown = withFont(item.text, kind.strokeWidth);
                        shown.text = unescapedName(_environment.shownText(item.text.text));
                        auto width = drawnWidth(shown);
                        if (!width) {
                            return std::unexpected(width.error());
                        }
                        // One outline round the text, in units of `scale`:
                        // a point at the anchor for a signal coming in, at the
                        // far end for one going out, at both for one going
                        // both ways, and square ends otherwise.
                        const LabelShape kindOfShape = item.shape.value_or(LabelShape::Input);
                        const bool bothWays = kindOfShape == LabelShape::Bidirectional || kindOfShape == LabelShape::TriState;
                        const double nearTip = kindOfShape == LabelShape::Input || bothWays ? 0.5 : 0.0;
                        const double farTip = kindOfShape == LabelShape::Output || bothWays ? 0.5 : 0.0;
                        const double end = nearTip + (*width + 2.0 * textGap) / scale;
                        std::vector<Point2d> outline;
                        if (nearTip > 0.0) {
                            outline.emplace_back(0.0, 0.0);
                        }
                        outline.emplace_back(nearTip, -0.5);
                        outline.emplace_back(end, -0.5);
                        if (farTip > 0.0) {
                            outline.emplace_back(end + farTip, 0.0);
                        }
                        outline.emplace_back(end, 0.5);
                        outline.emplace_back(nearTip, 0.5);
                        stroke(BRep2d{{polyline(outline, true)}}.transformed(pointing(at, direction, scale)), kind.strokeWidth, c);
                        drawn = labelText(item.text, at, direction, nearTip * scale + textGap, true, kind, _environment);
                        break;
                    }
                    case schematic::TextKind::DirectiveLabel: {
                        const double length = item.length.value_or(defaultDirectiveLength);
                        stroke(segment(at, at + direction * length), kind.strokeWidth, c);
                        const double mark = height * 0.6;
                        for (const auto& part : prototype(item.shape.value_or(LabelShape::Round))) {
                            shape(part, pointing(at + direction * length, direction, mark), kind, kind.strokeWidth, mark);
                        }
                        drawn = labelText(item.text, at, direction, length + mark + textGap, true, kind, _environment);
                        break;
                    }
                    case schematic::TextKind::Text:
                        break;
                }
                if (!drawn) {
                    return drawn;
                }
                if (_marks && item.kind != schematic::TextKind::DirectiveLabel) {
                    _marks->labels.push_back({item.kind, unescapedName(_environment.shownText(item.text.text)), extentSince(firstOperation).value_or(geo::Box2d{at, at})});
                }
                return fields(item.properties, Matrix3x3d::identity(), kind, kind, _environment, {});
            }

            /// The visible fields of an item, each at its stored place, turned
            /// with `turn` (the owner's rotation and mirror) and kept legible;
            /// `values` stands in for stored values by name.
            Result<void> fields(const std::vector<schematic::Property>& list, const Matrix3x3d& turn, const ItemStyle& first, const ItemStyle& rest,
                                const Environment& environment, const StringMap& values, const ItemStyle* second = nullptr) {
                for (std::size_t i = 0; i < list.size(); ++i) {
                    const auto& field = list[i];
                    if (fieldHidden(field)) {
                        continue;
                    }
                    const auto found = values.find(field.name);
                    kicad::Text shown = withFont(field.text, rest.strokeWidth);
                    shown.text = fieldText(field, found != values.end() ? found->second : field.text.text, environment);
                    const ItemStyle& kind = i == 0 ? first : i == 1 && second != nullptr ? *second : rest;
                    const Matrix3x3d frame = turn * placementRotationMatrix(field.position.angle);
                    const PlacedText placed =
                        legible(std::move(shown), field.position.position, geo::transformDirection(frame, Vector2d(1.0, 0.0)), geo::transformDirection(frame, Vector2d(0.0, 1.0)));
                    if (auto drawn = text(placed, _styles.colour(field.text.font.color, kind)); !drawn) {
                        return drawn;
                    }
                }
                return {};
            }

            Result<void> sheet(const schematic::SheetItem& item, std::string_view parentPath) {
                const bool dnp = effectiveDnp(item.doNotPopulate, item.instances, parentPath, _variant);
                const float opacity = _opacity;
                if (dnp) {
                    _opacity *= dnpOpacity;
                }
                const Point2d at = item.position().position;
                const geo::Box2d box{at, at + item.size};
                schematic::ShapeItem frame;
                frame.shape = box;
                frame.stroke = item.stroke;
                frame.fill = item.fill;
                if (!item.fill.type || *item.fill.type == schematic::FillType::None) {
                    // A sheet with no fill colour of its own takes the stylesheet's.
                    if (!item.fill.color || *item.fill.color == Color4f(0, 0, 0, 0.0f)) {
                        fill(BRep2d(box.brep()), _styles.sheetFill.color);
                    } else {
                        frame.fill->type = schematic::FillType::Color;
                    }
                }
                shape(frame, Matrix3x3d::identity(), _styles.sheetBorder, _styles.sheetBorder.strokeWidth);

                for (const auto& pin : item.pins) {
                    const Point2d anchor = pin.position().position;
                    const Vector2d direction = pageDirection(pin.position().angle.degrees());
                    const double height = withFont(pin.text, 0.0).font.height.value_or(defaultTextSize);
                    const double scale = height * frameScale;
                    // The shape lies inside the sheet against its edge, facing
                    // out as the pin does, and the name inside it.
                    const Point2d centre = (box.min() + box.max()) / 2.0;
                    const Vector2d toward = (centre - anchor).dot(direction) > 0.0 ? direction : -direction;
                    const std::size_t firstOperation = _out.size();
                    for (const auto& part : prototype(pin.shape)) {
                        shape(part, pointing(anchor + toward * scale, -toward, scale), _styles.sheetPin, _styles.sheetPin.strokeWidth, scale);
                    }
                    if (auto drawn = labelText(pin.text, anchor, toward, scale + textGap, true, _styles.sheetPin, _environment); !drawn) {
                        return drawn;
                    }
                    if (_marks) {
                        _marks->pins.push_back({&item, unescapedName(_environment.shownText(pin.text.text)), extentSince(firstOperation).value_or(geo::Box2d{anchor, anchor})});
                    }
                }
                if (auto drawn = fields(item.properties, Matrix3x3d::identity(), _styles.sheetName, _styles.sheetField, _environment, {}, &_styles.sheetFileName); !drawn) {
                    return drawn;
                }
                _opacity = opacity;
                if (dnp) {
                    dnpCross(box);
                }
                return {};
            }

            // --- symbols ----------------------------------------------------------

            Result<void> symbol(const Schematic& document, const schematic::SymbolInstanceItem& item, std::string_view sheetPath, std::vector<geo::Box2d>& dnpBoxes) {
                auto resolved = resolveSymbol(document, item, sheetPath);
                if (!resolved) {
                    return std::unexpected(resolved.error());
                }
                const Environment scope = inSymbolScope(_environment, document, item, sheetPath);
                const StringMap values = symbolValues(document, item, sheetPath, _environment);
                const bool dnp = effectiveDnp(item.doNotPopulate, item.instances, sheetPath, _variant);
                const float opacity = _opacity;
                if (dnp) {
                    _opacity *= dnpOpacity;
                }
                const std::size_t firstOperation = _out.size();
                const Matrix3x3d& m = resolved->matrix;
                for (const auto* body : resolved->items) {
                    if (const auto* shapeItem = kicad::getIf<schematic::ShapeItem>(body)) {
                        const double width = !shapeItem->stroke ? historicalLibraryWidth : _styles.bodyOutline.strokeWidth;
                        shape(*shapeItem, m, _styles.bodyOutline, width);
                    } else if (const auto* textItem = kicad::getIf<schematic::TextItem>(body)) {
                        // Library text: y up, so its down axis is library -y.
                        const Matrix3x3d frame = m * geo::translationMatrix(textItem->position().position) *
                                                 geo::scaleMatrix(Vector2d(1.0, -1.0)) * placementRotationMatrix(textItem->position().angle);
                        if (auto drawn = positionedText(textItem->text, frame, _styles.bodyOutline, scope); !drawn) {
                            return drawn;
                        }
                    } else if (const auto* box = kicad::getIf<schematic::TextBoxItem>(body)) {
                        if (auto drawn = textBox(*box, m * geo::scaleMatrix(Vector2d(1.0, -1.0)), _styles.bodyOutline, _styles.bodyOutline.strokeWidth, scope);
                            !drawn) {
                            return drawn;
                        }
                    }
                }
                for (const auto& pin : resolved->pins) {
                    if (auto drawn = this->pin(*resolved, pin, scope); !drawn) {
                        return drawn;
                    }
                }
                // The body's extent, for the DNP mark, before the fields.
                const std::optional<geo::Box2d> extent = extentSince(firstOperation);
                // Fields turn with the symbol's rotation and then its mirror
                // in page axes, as its body does (resolveSymbol()), not its
                // flip of y.
                const schematic::Mirror mirror = item.mirror.value_or(schematic::Mirror{});
                const Matrix3x3d turn = geo::scaleMatrix(Vector2d(mirror.y ? -1.0 : 1.0, mirror.x ? -1.0 : 1.0)) * placementRotationMatrix(item.position().angle);
                if (auto drawn = fields(item.properties, turn, _styles.reference, _styles.field, scope, values, &_styles.value); !drawn) {
                    return drawn;
                }
                _opacity = opacity;
                if (dnp && extent) {
                    dnpBoxes.push_back(*extent);
                }
                if (_marks) {
                    const auto found = values.find("Reference");
                    const std::string reference = scope.shownText(found != values.end() ? found->second : std::string());
                    if (!reference.empty() && !reference.starts_with('#')) {
                        const auto value = values.find("Value");
                        const Point2d at = item.position().position;
                        _marks->symbols.push_back({reference, value != values.end() ? scope.shownText(value->second) : std::string(), extent.value_or(geo::Box2d{at, at})});
                    }
                }
                return {};
            }

            /// A pin: its line, its decoration at the body end, its name and number.
            Result<void> pin(const ResolvedSymbol& symbol, const ResolvedPin& pin, const Environment& scope) {
                const auto& library = *pin.library;
                if (library.hide.value_or(false) || !library.at) {
                    return {};
                }
                const Matrix3x3d& m = symbol.matrix;
                const Point2d start = library.at->position;
                const double angle = library.at->angle.degrees() * std::numbers::pi / 180.0;
                const Vector2d along(std::cos(angle), std::sin(angle));  // library y up
                const Vector2d side(-along.y(), along.x());
                const double length = library.length.value_or(defaultPinLength);
                const Point2d end = start + along * length;
                const double width = _styles.pin.strokeWidth;
                const Color4f c = _styles.pin.color;
                const auto place = [&](const BRep2d& shape) { return shape.transformed(m); };
                const double s = decorationSize;
                using Style = schematic::PinGraphicStyle;
                const bool bubble = pin.style == Style::Inverted || pin.style == Style::InvertedClock;
                stroke(place(segment(start, bubble ? end - along * s : end)), width, c);
                if (bubble) {
                    stroke(place(BRep2d(geo::Circle2d{end - along * (s / 2.0), s / 2.0}.brep())), width, c);
                }
                if (pin.style == Style::Clock || pin.style == Style::InvertedClock || pin.style == Style::ClockLow || pin.style == Style::EdgeClockHigh) {
                    stroke(place(BRep2d{{polyline({end + side * (s / 2.0), end + along * s, end - side * (s / 2.0)}, false)}}), width, c);
                }
                if (pin.style == Style::InputLow || pin.style == Style::ClockLow || pin.style == Style::EdgeClockHigh) {
                    stroke(place(BRep2d{{polyline({end, end + side * s, end - along * (1.5 * s)}, false)}}), width, c);
                }
                if (pin.style == Style::OutputLow) {
                    stroke(place(segment(end + side * s, end - along * (1.5 * s))), width, c);
                }
                if (pin.style == Style::NonLogic) {
                    const double h = s / 2.0;
                    stroke(place(segment(end - along * h - side * h, end + along * h + side * h)), width, c);
                    stroke(place(segment(end - along * h + side * h, end + along * h - side * h)), width, c);
                }

                const bool showNames = !(symbol.pinNames && symbol.pinNames->hide.value_or(false));
                const bool showNumbers = !(symbol.pinNumbers && symbol.pinNumbers->hide.value_or(false));
                const std::string name = showNames ? scope.shownText(pin.name) : std::string();
                const std::string number = showNumbers ? scope.shownText(pin.number) : std::string();
                const double offset = symbol.pinNames ? symbol.pinNames->offset.value_or(defaultPinNameOffset) : defaultPinNameOffset;
                // Library text along the pin, its down axis library -y turned with it.
                const auto setText = [&](const std::optional<schematic::PinText>& stored, const std::string& shown, const Point2d& anchor,
                                         HorizontalJustification h, VerticalJustification v, const ItemStyle& kind) -> Result<void> {
                    if (shown.empty()) {
                        return {};
                    }
                    kicad::Text text = withFont(stored ? stored->text : kicad::Text{}, kind.strokeWidth);
                    text.text = shown;
                    text.justification = Justification{h, v};
                    const PlacedText placed =
                        legible(std::move(text), geo::transformPoint(m, anchor), geo::transformDirection(m, along), geo::transformDirection(m, -side));
                    return this->text(placed, _styles.colour(stored ? stored->text.font.color : std::nullopt, kind));
                };
                const Point2d middle = start + along * (length / 2.0);
                const double gap = textGap + width / 2.0;
                if (offset > 0.0) {
                    // Inside: the name past the body end, the number over the pin.
                    if (auto drawn = setText(library.name, name, end + along * offset, HorizontalJustification::Left, VerticalJustification::Center, _styles.pinName);
                        !drawn) {
                        return drawn;
                    }
                    return setText(library.number, number, middle + side * gap, HorizontalJustification::Center, VerticalJustification::Bottom, _styles.pinNumber);
                }
                // Outside: the name over the pin and the number under it; a
                // lone number takes the name's side.
                if (auto drawn = setText(library.name, name, middle + side * gap, HorizontalJustification::Center, VerticalJustification::Bottom, _styles.pinName);
                    !drawn) {
                    return drawn;
                }
                if (name.empty()) {
                    return setText(library.number, number, middle + side * gap, HorizontalJustification::Center, VerticalJustification::Bottom, _styles.pinNumber);
                }
                return setText(library.number, number, middle - side * gap, HorizontalJustification::Center, VerticalJustification::Top, _styles.pinNumber);
            }

            /// Our DNP mark: a cross corner to corner of `box`.
            void dnpCross(const geo::Box2d& box) {
                const double w = _styles.dnp.strokeWidth;
                stroke(segment(box.min(), box.max()), w, _styles.dnp.color);
                stroke(segment(Point2d(box.min().x(), box.max().y()), Point2d(box.max().x(), box.min().y())), w, _styles.dnp.color);
            }

            std::optional<std::string> _variant;
            PageMarks* _marks = nullptr;

        private:
            const SchematicStyles& _styles;
            const Environment& _environment;
            ImageSet& _images;
            std::vector<DrawnPage::Operation> _out;
            std::optional<Color4f> _current;
            float _opacity = 1.0f;
            /// The face text naming none is set in; empty for the default font.
            std::string _face;

            /// `text` in the stylesheet's face when it names none of its own.
            kicad::Text inFace(kicad::Text text) const {
                if (!_face.empty() && text.font.face.value_or("").empty()) {
                    text.font.face = _face;
                }
                return text;
            }
        };

        /// `operation` moved by `matrix`, its widths scaled with it.
        DrawnPage::Operation transformed(DrawnPage::Operation operation, const Matrix3x3d& matrix, double scale) {
            std::visit(
                [&](auto& op) {
                    using O = std::decay_t<decltype(op)>;
                    if constexpr (std::is_same_v<O, DrawnPage::Fill>) {
                        op.shape = op.shape.transformed(matrix);
                    } else if constexpr (std::is_same_v<O, DrawnPage::Stroke>) {
                        op.shape = std::get<BRep2d>(op.shape).transformed(matrix);
                        op.width *= scale;
                        for (auto& d : op.style.dashes) {
                            d *= scale;
                        }
                    } else if constexpr (std::is_same_v<O, DrawnPage::Hatch>) {
                        op.region = op.region.transformed(matrix);
                        for (auto& [a, b] : op.lines) {
                            a = geo::transformPoint(matrix, a);
                            b = geo::transformPoint(matrix, b);
                        }
                        op.width *= scale;
                    } else if constexpr (requires { op.matrix; }) {
                        op.matrix = matrix * op.matrix;
                    }
                },
                operation);
            return operation;
        }

    }  // namespace

    Result<std::vector<DrawnPage::Operation>> drawSchematicItems(const std::vector<SchematicPage>& pages, std::size_t index, const Environment& environment,
                                                                 ImageSet& images, PageMarks* marks) {
        const SchematicPage& page = pages[index];
        const Schematic& document = *page.document;
        const SchematicStyles& styles = environment.stylesheet.schematic;
        const Environment scope = inSheetScope(environment, pages, index);
        Painter painter(styles, scope, images);
        painter._variant = styles.drawing.variant ? styles.drawing.variant : environment.variant;
        const std::size_t firstSymbol = marks ? marks->symbols.size() : 0;
        const std::size_t firstLabel = marks ? marks->labels.size() : 0;
        const std::size_t firstPin = marks ? marks->pins.size() : 0;
        painter._marks = marks;
        const std::string_view sheetPath = page.sheet.path;

        const auto each = [&](auto&& draw) -> Result<void> {
            for (const auto& item : document.items()) {
                if (auto drawn = draw(item); !drawn) {
                    return drawn;
                }
            }
            return {};
        };
        using namespace schematic;

        // Graphics: images under everything, then wires and buses, bus
        // entries, shapes, text, text boxes, tables and rule areas.
        for (auto pass : {0, 1, 2, 3, 4, 5, 6, 7}) {
            auto drawn = each([&](const schematic::Item& item) -> Result<void> {
                switch (pass) {
                    case 0:
                        if (const auto* image = getIf<ImageItem>(&item)) {
                            return painter.image(*image);
                        }
                        break;
                    case 1:
                        if (const auto* wire = getIf<WireItem>(&item)) {
                            painter.wire(*wire);
                        }
                        break;
                    case 2:
                        if (const auto* entry = getIf<BusEntryItem>(&item)) {
                            painter.busEntry(*entry);
                        }
                        break;
                    case 3:
                        if (const auto* shape = getIf<ShapeItem>(&item)) {
                            painter.shape(*shape, Matrix3x3d::identity(), styles.notes, styles.notes.strokeWidth);
                        }
                        break;
                    case 4:
                        if (const auto* text = getIf<TextItem>(&item); text != nullptr && text->kind == TextKind::Text) {
                            return painter.freeText(*text);
                        }
                        break;
                    case 5:
                        if (const auto* box = getIf<TextBoxItem>(&item)) {
                            return painter.textBox(*box, Matrix3x3d::identity(), styles.notes, styles.notes.strokeWidth, scope);
                        }
                        break;
                    case 6:
                        if (const auto* table = getIf<TableItem>(&item)) {
                            return painter.table(*table);
                        }
                        break;
                    case 7:
                        if (const auto* area = getIf<RuleAreaItem>(&item)) {
                            painter.ruleArea(*area);
                        }
                        break;
                }
                return {};
            });
            if (!drawn) {
                return std::unexpected(drawn.error());
            }
        }

        // Labels, then sheets with their pins and fields.
        if (auto drawn = each([&](const schematic::Item& item) -> Result<void> {
                if (const auto* text = getIf<TextItem>(&item); text != nullptr && text->kind != TextKind::Text) {
                    return painter.label(*text);
                }
                return {};
            });
            !drawn) {
            return std::unexpected(drawn.error());
        }
        std::vector<geo::Box2d> dnpBoxes;
        if (auto drawn = each([&](const schematic::Item& item) -> Result<void> {
                if (const auto* sheet = getIf<SheetItem>(&item)) {
                    return painter.sheet(*sheet, sheetPath);
                }
                return {};
            });
            !drawn) {
            return std::unexpected(drawn.error());
        }

        // Symbols: bodies, pins, fields.
        if (auto drawn = each([&](const schematic::Item& item) -> Result<void> {
                if (const auto* symbol = getIf<SymbolInstanceItem>(&item)) {
                    return painter.symbol(document, *symbol, sheetPath, dnpBoxes);
                }
                return {};
            });
            !drawn) {
            return std::unexpected(drawn.error());
        }

        each([&](const schematic::Item& item) -> Result<void> {
            if (const auto* junction = getIf<JunctionItem>(&item)) {
                painter.junction(*junction);
            }
            return {};
        });

        // No-connects over everything they mark: wires, pins and symbols.
        each([&](const schematic::Item& item) -> Result<void> {
            if (const auto* flag = getIf<NoConnectItem>(&item)) {
                painter.noConnect(*flag);
            }
            return {};
        });

        // Overlays.
        for (const auto& box : dnpBoxes) {
            painter.dnpCross(box);
        }

        std::vector<DrawnPage::Operation> out = painter.take();
        const Matrix3x3d& transform = styles.drawing.transform;
        if (transform != Matrix3x3d::identity()) {
            const double scale = std::sqrt(std::abs(transform[0, 0] * transform[1, 1] - transform[1, 0] * transform[0, 1]));
            for (auto& operation : out) {
                operation = transformed(std::move(operation), transform, scale);
            }
            if (marks) {
                for (std::size_t i = firstSymbol; i < marks->symbols.size(); ++i) {
                    marks->symbols[i].box = transformedBox(marks->symbols[i].box, transform);
                }
                for (std::size_t i = firstLabel; i < marks->labels.size(); ++i) {
                    marks->labels[i].box = transformedBox(marks->labels[i].box, transform);
                }
                for (std::size_t i = firstPin; i < marks->pins.size(); ++i) {
                    marks->pins[i].box = transformedBox(marks->pins[i].box, transform);
                }
            }
        }
        return out;
    }

    namespace {

        /// `box` grown about its centre to at least a quarter of `page`'s
        /// drawing width and height, so that a view of it shows its
        /// surroundings.
        geo::Box2d placeBox(const DrawnPage& page, const geo::Box2d& box) {
            const Vector2d least(page.width / page.mapping.scale / 4.0, page.height / page.mapping.scale / 4.0);
            const Vector2d size(std::max(box.size().x(), least.x()), std::max(box.size().y(), least.y()));
            const Point2d centre = (box.min() + box.max()) / 2.0;
            return geo::Box2d{centre - size / 2.0, centre + size / 2.0};
        }

        /// The label links drawSchematic() documents.
        void linkLabels(const std::vector<SchematicPage>& pages, const std::vector<PageMarks>& marks, Drawing& drawing) {
            // Each label or pin a link leads to is a place, added once.
            std::set<std::string> placed;
            const auto target = [&](std::size_t page, std::string_view what, std::size_t index, const geo::Box2d& box) {
                std::string name = pages[page].sheet.path + "#" + std::string(what) + std::to_string(index);
                if (placed.insert(name).second) {
                    drawing.pages[page].places.push_back({name, placeBox(drawing.pages[page], box)});
                }
                return name;
            };
            const auto link = [&](std::size_t page, const geo::Box2d& box, std::string to) {
                drawing.pages[page].annotations.push_back(DrawnPage::PageLink{box, std::move(to)});
            };
            // Each label of a group leads to the next, the last to the first.
            using Use = std::pair<std::size_t, std::size_t>;  // page, label
            const auto cycle = [&](const std::map<std::string, std::vector<Use>>& groups) {
                for (const auto& [text, uses] : groups) {
                    if (uses.size() < 2) {
                        continue;
                    }
                    for (std::size_t k = 0; k < uses.size(); ++k) {
                        const auto [page, label] = uses[k];
                        const auto [nextPage, nextLabel] = uses[(k + 1) % uses.size()];
                        link(page, marks[page].labels[label].box, target(nextPage, "label", nextLabel, marks[nextPage].labels[nextLabel].box));
                    }
                }
            };
            std::map<std::string, std::vector<Use>> global;
            for (std::size_t page = 0; page < pages.size(); ++page) {
                std::map<std::string, std::vector<Use>> local;
                const auto& labels = marks[page].labels;
                for (std::size_t i = 0; i < labels.size(); ++i) {
                    if (labels[i].kind == schematic::TextKind::Label) {
                        local[labels[i].text].emplace_back(page, i);
                    } else if (labels[i].kind == schematic::TextKind::GlobalLabel) {
                        global[labels[i].text].emplace_back(page, i);
                    }
                }
                cycle(local);
            }
            cycle(global);

            // Hierarchical labels and the pins of the sheet symbol placing their page.
            for (std::size_t page = 0; page < pages.size(); ++page) {
                if (!pages[page].placing || !pages[page].parent) {
                    continue;
                }
                const std::size_t parent = *pages[page].parent;
                const auto& labels = marks[page].labels;
                const auto& pins = marks[parent].pins;
                for (std::size_t j = 0; j < pins.size(); ++j) {
                    if (pins[j].sheet != pages[page].placing) {
                        continue;
                    }
                    bool first = true;
                    for (std::size_t i = 0; i < labels.size(); ++i) {
                        if (labels[i].kind != schematic::TextKind::HierarchicalLabel || labels[i].text != pins[j].name) {
                            continue;
                        }
                        link(page, labels[i].box, target(parent, "pin", j, pins[j].box));
                        if (first) {
                            link(parent, pins[j].box, target(page, "label", i, labels[i].box));
                            first = false;
                        }
                    }
                }
            }
        }

    }  // namespace

    Result<Drawing> drawSchematic(const Schematic& root, const Environment& environment) {
        std::optional<Error> unread;
        const std::vector<SchematicPage> pages = schematicPages(root, environment, [&](const std::string&, const Error& error) {
            if (!unread) {
                unread = error;
            }
        });
        if (unread) {
            return std::unexpected(*unread);
        }

        constexpr double pointsPerMillimetre = 72.0 / 25.4;
        Drawing drawing;
        drawing.background = environment.stylesheet.schematic.background.color;
        ImageSet images;
        const Matrix3x3d& transform = environment.stylesheet.schematic.drawing.transform;
        std::vector<Drawing::OutlineEntry> entries(pages.size());
        std::vector<PageMarks> allMarks(pages.size());
        for (std::size_t index = 0; index < pages.size(); ++index) {
            const SchematicPage& page = pages[index];
            auto paper = paperSize(page.document->pageSetup());
            if (!paper) {
                return std::unexpected(paper.error());
            }
            PageMarks& pageMarks = allMarks[index];
            auto operations = drawSchematicItems(pages, index, environment, images, &pageMarks);
            if (!operations) {
                return std::unexpected(operations.error());
            }
            DrawnPage drawn;
            drawn.width = paper->x() * pointsPerMillimetre;
            drawn.height = paper->y() * pointsPerMillimetre;
            drawn.mapping = PageMapping{pointsPerMillimetre, Vector2d(0.0), drawn.height};
            drawn.name = page.sheet.path;
            drawn.title = page.sheetPath;
            drawn.operations = std::move(*operations);
            drawing.pages.push_back(std::move(drawn));

            // The sheet symbol placing this page leads to it.
            Drawing::OutlineEntry& entry = entries[index];
            entry.page = index;
            if (page.placing && page.parent) {
                const Point2d at = page.placing->position().position;
                drawing.pages[*page.parent].annotations.push_back(DrawnPage::PageLink{transformedBox(geo::Box2d{at, at + page.placing->size}, transform), page.sheet.path});
                std::string_view path = page.sheetPath;
                path.remove_suffix(path.ends_with('/') ? 1 : 0);
                entry.title = std::string(path.substr(path.rfind('/') + 1));
            } else {
                const std::string file = environment.schematicPath ? toUtf8(environment.schematicPath->filename()) : std::string();
                entry.title = file.empty() ? "/" : file;
            }
            std::vector<SymbolMark> marks = pageMarks.symbols;
            std::ranges::stable_sort(marks, [](const SymbolMark& a, const SymbolMark& b) { return naturalLess(a.reference, b.reference); });
            for (const auto& mark : marks) {
                const Vector2d grow = mark.box.size() / 2.0;
                entry.children.push_back({mark.value.empty() ? mark.reference : mark.reference + " (" + mark.value + ")", index,
                                          geo::Box2d{mark.box.min() - grow, mark.box.max() + grow}, {}});
            }
        }
        linkLabels(pages, allMarks, drawing);

        // Nest each page under its parent, ahead of the parent's symbols;
        // children come after their parents, so the deepest go first.
        for (std::size_t index = pages.size(); index-- > 1;) {
            if (const auto parent = pages[index].parent) {
                auto& siblings = entries[*parent].children;
                // Backwards, each inserted first, leaves them in order.
                siblings.insert(siblings.begin(), std::move(entries[index]));
            }
        }
        if (!pages.empty()) {
            drawing.outline.push_back(std::move(entries[0]));
        }
        drawing.images = images.take();
        return drawing;
    }

}  // namespace kicad::detail
