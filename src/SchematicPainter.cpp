/// @file
/// The items of one page of a schematic drawn as painting operations: see
/// drawSchematicItems() in Detail/SchematicDrawing.hpp.
///
/// Where the format documents give the geometry (pin decorations and text,
/// label frames and offsets, directive marks, dashes, hatching, junction sizes,
/// the DNP cross and dimming, the order of drawing) it is followed; the rest
/// (hierarchical and sheet-pin shapes beyond the stylesheet's, line endings,
/// the placement of directive-label text) is this library's own design.
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <cmath>
#include <numbers>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Colours.hpp"
#include "Detail/FramedText.hpp"
#include "Detail/MeasuredEdge.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/Paths.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/WorksheetDrawing.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Worksheet/Items.hpp"

namespace qicad::detail {

    namespace {

        using geo::BRep2d;
        using geo::Matrix3x3d;
        using schematic::LabelShape;

        /// A mil and a schematic internal unit, in millimetres.
        constexpr double mil = 0.0254;
        constexpr double internalUnit = 1e-4;

        /// `length` rounded to internal units.
        double roundedToUnits(double length) { return std::round(length / internalUnit) * internalUnit; }

        // Sizes the format documents for absent values.
        /// A font size where text gives none.
        constexpr double defaultTextSize = 50 * mil;
        /// A pin's length where it gives none.
        constexpr double defaultPinLength = 100 * mil;
        /// The inside-name offset where a symbol has no `pin_names` offset.
        constexpr double defaultPinNameOffset = 20 * mil;
        /// A directive label's stem where it gives no length.
        constexpr double defaultDirectiveLength = 100 * mil;
        /// The size of a directive label's mark (a round mark's radius).
        constexpr double directiveSymbolSize = 20 * mil;
        /// The width of the DNP cross.
        constexpr double dnpCrossWidth = 18 * mil;
        /// The pointer from a global label's frame to the wire it stands on, in
        /// the length of the points at the frame's ends; and how opaque the
        /// background behind that frame is.
        constexpr double standingPointerSize = 0.2;
        constexpr float standingBackingOpacity = 0.6f;
        /// A library shape's stroke where it has none at all (the format's
        /// historical default stroke).
        constexpr double historicalLibraryWidth = 0.1524;

        // Sizes the format leaves to the program drawing it: ours.
        /// The icon of a stacked pin, in its size: how long its bars are, how thick, and how far
        /// apart their middles; the gaps before it and after it in a pin's number; and how
        /// far its middle is from the end of a pin's name.
        constexpr double stackBarLength = 4.0 / 5.0;
        constexpr double stackBarThickness = 1.0 / 8.0;
        constexpr double stackBarPitch = 3.0 / 10.0;
        constexpr double stackGapBefore = 1.0 / 4.0;
        constexpr double stackGapAfter = 1.0 / 8.0;
        constexpr double stackFromName = 3.0 / 4.0;
        /// The largest an icon is.
        constexpr double largestStackIcon = 1.5;
        /// The size of a stack's count, and how far below the middle of the number its own is,
        /// in the number's size.
        constexpr double stackCountSize = 3.0 / 5.0;
        constexpr double stackCountDrop = 1.0 / 5.0;

        /// The drawing settings of a project, with the format's defaults for
        /// those it lacks, in millimetres.
        struct DrawingSettings {
            double dashRatio = 12.0;
            double gapRatio = 3.0;
            double textOffsetRatio = 0.15;
            double labelSizeRatio = 0.375;
            /// The pin decoration size; 0 for one from the pin's text sizes.
            double pinSymbolSize = 0.0;
            /// A junction's diameter where it gives none (or 0).
            double junctionDiameter = 0.0;
            /// Whether DNP symbols and sheets are crossed.
            bool dnpMarkers = true;
            /// The renderer's default pen: the default line thickness.
            double defaultPen = 6 * mil;
            /// Intersheet references.
            /// Whether intersheet references show: the project's setting,
            /// when it has one, else each field's own visibility.
            std::optional<bool> intersheetsShow;
            bool intersheetsOwnPage = true;
            bool intersheetsShort = false;
            std::string intersheetsPrefix = "[";
            std::string intersheetsSuffix = "]";
        };

        DrawingSettings drawingSettings(const Project* project) {
            DrawingSettings out;
            const project::SchematicDrawing* drawing =
                project && project->schematicSettings() && project->schematicSettings()->drawing ? &*project->schematicSettings()->drawing : nullptr;
            if (drawing) {
                out.dashRatio = drawing->dashedLinesDashLengthRatio.value_or(out.dashRatio);
                out.gapRatio = drawing->dashedLinesGapLengthRatio.value_or(out.gapRatio);
                out.textOffsetRatio = drawing->textOffsetRatio.value_or(out.textOffsetRatio);
                out.labelSizeRatio = drawing->labelSizeRatio.value_or(out.labelSizeRatio);
                out.pinSymbolSize = drawing->pinSymbolSize.value_or(0.0) * mil;
                out.dnpMarkers = drawing->showDnpMarkers.value_or(true);
                out.defaultPen = drawing->defaultLineThickness.value_or(6.0) * mil;
                out.intersheetsShow = drawing->intersheetsReferenceShow;
                out.intersheetsOwnPage = drawing->intersheetsReferenceOwnPage.value_or(true);
                out.intersheetsShort = drawing->intersheetsReferenceShort.value_or(false);
                out.intersheetsPrefix = drawing->intersheetsReferencePrefix.value_or("[");
                out.intersheetsSuffix = drawing->intersheetsReferenceSuffix.value_or("]");
            }
            // Junctions: the size choice (3 by default) multiplies the
            // Default net class's wire width (6 mil by default).
            static constexpr double multipliers[] = {0.0, 1.7, 4.0, 6.0, 9.0, 12.0};
            std::int64_t choice = drawing ? drawing->junctionSizeChoice.value_or(3) : 3;
            if (choice < 0 || choice > 5) {
                choice = 3;
            }
            double wireWidth = 6.0;
            if (project) {
                for (const auto& netClass : project->netClasses()) {
                    if (netClass.name == "Default" && netClass.wireWidth) {
                        wireWidth = *netClass.wireWidth;
                    }
                }
            }
            out.junctionDiameter = std::max(multipliers[choice] * wireWidth * mil, internalUnit);
            return out;
        }

        /// A colour as a DNP item shows it: desaturated (its HSL saturation
        /// zero, its lightness kept) and mixed equally with `background`.
        Color4f dimmed(const Color4f& c, const Color4f& background) {
            const float lightness = (std::max({c.r(), c.g(), c.b()}) + std::min({c.r(), c.g(), c.b()})) / 2.0f;
            return Color4f((lightness + background.r()) / 2.0f, (lightness + background.g()) / 2.0f, (lightness + background.b()) / 2.0f, c.a());
        }

        /// The pen width the format gives `text` (of `font`'s size): its own
        /// thickness when over an internal unit (1.6 times for bold), else a
        /// fifth of its width when bold, else `fallback` when over an internal
        /// unit, else an eighth of its width; at most a quarter of its smaller
        /// dimension, each rounded to internal units.
        double textPen(const qicad::Text& text, double fallback) {
            const double width = std::abs(text.font.width.value_or(text.font.height.value_or(1.27)));
            const double height = std::abs(text.font.height.value_or(width));
            const bool bold = text.font.bold.value_or(false);
            const double thickness = text.font.thickness.value_or(0.0);
            double pen = thickness > internalUnit ? thickness * (bold ? 1.6 : 1.0)
                       : bold                     ? roundedToUnits(width / 5.0)
                       : fallback > internalUnit  ? fallback
                                                  : roundedToUnits(width / 8.0);
            return std::min(pen, roundedToUnits(0.25 * std::min(width, height)));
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

        /// A straight wire or bus segment, as a hop-over sees it.
        struct Crossable {
            Point2d start;
            Point2d end;
        };

        /// The straight segments of every wire and bus in `items`.
        template <class Items>
        std::vector<Crossable> crossables(const Items& items) {
            std::vector<Crossable> out;
            for (const auto& item : items) {
                if (const auto* wire = qicad::getIf<schematic::WireItem>(&item)) {
                    const Point2d* previous = nullptr;
                    for (const auto& element : wire->points) {
                        const auto* point = std::get_if<Point2d>(&element);
                        if (point && previous) {
                            out.push_back({*previous, *point});
                        }
                        if (point || std::holds_alternative<PathArc>(element)) {
                            previous = point;
                        }
                    }
                }
            }
            return out;
        }

        /// The hop-over radius the project's `drawing.hop_over_size_choice`
        /// gives, in millimetres: its multiplier of `default_line_thickness`
        /// (6 mil when absent).  An absent or unknown choice is 0, none.
        double hopOverRadius(const Project* project) {
            if (!project || !project->schematicSettings() || !project->schematicSettings()->drawing) {
                return 0.0;
            }
            const auto& drawing = *project->schematicSettings()->drawing;
            static constexpr double multipliers[] = {0.0, 1.7, 4.0, 6.0, 9.0, 12.0};
            const std::int64_t choice = drawing.hopOverSizeChoice.value_or(0);
            if (choice < 0 || choice > 5) {
                return 0.0;
            }
            return multipliers[choice] * drawing.defaultLineThickness.value_or(6.0) * 0.0254;
        }

        /// Whether segment `a` hops over segment `b` where they cross: the
        /// shallower one does, and of equal and opposite slopes the negative.
        bool hops(const Crossable& a, const Crossable& b) {
            const Vector2d da = a.end - a.start;
            const Vector2d db = b.end - b.start;
            // |dya/dxa| against |dyb/dxb| without dividing, so vertical is steepest.
            const double steepA = std::abs(da.y()) * std::abs(db.x());
            const double steepB = std::abs(db.y()) * std::abs(da.x());
            if (steepA != steepB) {
                return steepA < steepB;
            }
            return da.x() * da.y() < 0.0 && db.x() * db.y() > 0.0;
        }

        /// Where `a` and `b` cross strictly inside both, if they do.
        std::optional<Point2d> crossing(const Crossable& a, const Crossable& b) {
            const Vector2d da = a.end - a.start;
            const Vector2d db = b.end - b.start;
            const double denominator = da.x() * db.y() - da.y() * db.x();
            if (denominator == 0.0) {
                return std::nullopt;  // parallel or collinear: no hop
            }
            const Vector2d ab = b.start - a.start;
            const double s = (ab.x() * db.y() - ab.y() * db.x()) / denominator;
            const double t = (ab.x() * da.y() - ab.y() * da.x()) / denominator;
            constexpr double inside = 1e-9;
            if (s <= inside || s >= 1.0 - inside || t <= inside || t >= 1.0 - inside) {
                return std::nullopt;
            }
            return a.start + da * s;
        }

        /// Where `hopping` hops over `others`, in order from its start.
        std::vector<Point2d> hopPoints(const Crossable& hopping, const std::vector<Crossable>& others) {
            const Vector2d along = hopping.end - hopping.start;
            std::vector<Point2d> crossings;
            for (const auto& other : others) {
                if (const auto c = crossing(hopping, other); c && hops(hopping, other)) {
                    // Adjacent duplicates are dropped as they are found.
                    if (crossings.empty() || crossings.back() != *c) {
                        crossings.push_back(*c);
                    }
                }
            }
            std::ranges::stable_sort(crossings, {}, [&](const Point2d& c) { return (c - hopping.start).dot(along); });
            return crossings;
        }

        /// The edges of `hopping` with a semicircular bridge of `radius` over
        /// each of `others` it hops, in order from its start; the straight
        /// pieces alone and the bridges alone.
        struct HoppedSegment {
            std::vector<geo::Line2d> straights;
            std::vector<geo::Arc2d> bridges;
        };

        HoppedSegment hopped(const Crossable& hopping, const std::vector<Crossable>& others, double radius) {
            const Vector2d along = hopping.end - hopping.start;
            const double length = along.magnitude();
            HoppedSegment out;
            if (!(radius > 0.0) || !(length > 0.0)) {
                out.straights.emplace_back(hopping.start, hopping.end);
                return out;
            }
            const Vector2d u = along / length;
            const std::vector<Point2d> crossings = hopPoints(hopping, others);
            // The bridge bulges to C + R(sin t, -cos t), t the direction
            // reduced to [0, pi): centred on C from -u around to +u.
            const double direction = std::atan2(u.y(), u.x());
            double t = std::fmod(direction, std::numbers::pi);
            if (t < 0.0) {
                t += std::numbers::pi;
            }
            const bool forward = std::abs(std::remainder(direction - t, 2.0 * std::numbers::pi)) < std::numbers::pi / 2.0;
            Point2d from = hopping.start;
            for (const auto& c : crossings) {
                out.straights.emplace_back(from, c - u * radius);
                out.bridges.push_back(geo::Arc2d{c, radius, Angled::radians(direction + std::numbers::pi),
                                                 Angled::radians(forward ? std::numbers::pi : -std::numbers::pi)});
                from = c + u * radius;
            }
            out.straights.emplace_back(from, hopping.end);
            return out;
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

        /// Lines `pitch` apart across `box` and past it, at `angle` degrees
        /// to x, for clipping to a region inside it.
        std::vector<std::pair<Vector2d, Vector2d>> hatchLines(const geo::Box2d& box, double angle, double pitch) {
            const Vector2d along = Vector2d(std::cos(angle * std::numbers::pi / 180.0), std::sin(angle * std::numbers::pi / 180.0));
            const Vector2d across(-along.y(), along.x());
            const Vector2d centre = (box.min() + box.max()) / 2.0;
            const double reach = (box.max() - box.min()).magnitude() / 2.0 + pitch;
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            for (double offset = -std::floor(reach / pitch) * pitch; offset <= reach; offset += pitch) {
                const Vector2d middle = centre + across * offset;
                lines.emplace_back(middle - along * reach, middle + along * reach);
            }
            return lines;
        }

        /// The stroke pattern of `type` for a stroke `width` wide, with the
        /// project's dash and gap ratios: dashes of width * max(dash - 1, 1),
        /// dots of a fifth of the width and gaps of width * max(gap + 1, 1),
        /// all centreline lengths, with round ends.
        StrokeStyle strokeStyle(std::optional<StrokeType> type, double width, const DrawingSettings& settings) {
            StrokeStyle style;
            style.cap = StrokeStyle::Cap::round;
            style.join = StrokeStyle::Join::round;
            const double w = std::max(width, internalUnit);
            const double dash = w * std::max(settings.dashRatio - 1.0, 1.0);
            const double dot = w * 0.2;
            const double gap = w * std::max(settings.gapRatio + 1.0, 1.0);
            switch (type.value_or(StrokeType::Solid)) {
                case StrokeType::Dash:
                    style.dashes = {dash, gap};
                    break;
                case StrokeType::Dot:
                    style.dashes = {dot, gap};
                    break;
                case StrokeType::DashDot:
                    style.dashes = {dash, gap, dot, gap};
                    break;
                case StrokeType::DashDotDot:
                    style.dashes = {dash, gap, dot, gap, dot, gap};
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
            qicad::Text text;
            Matrix3x3d matrix;
        };

        PlacedText legible(qicad::Text text, const Point2d& anchor, const Vector2d& xAxis, const Vector2d& downAxis) {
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
        qicad::Text withFont(qicad::Text text, double thickness) {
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

        /// For each shown text of a global label, the pages showing one, in
        /// pageNumberOrder() and each once.
        std::map<std::string, std::vector<std::size_t>> globalLabelPages(const std::vector<SchematicPage>& pages, const Environment& environment) {
            std::map<std::string, std::vector<std::size_t>> out;
            for (const std::size_t index : pageNumberOrder(pages)) {
                const Environment scope = inSheetScope(environment, pages, index);
                for (const auto& item : pages[index].document->items()) {
                    const auto* text = qicad::getIf<schematic::TextItem>(&item);
                    if (text == nullptr || text->kind != schematic::TextKind::GlobalLabel) {
                        continue;
                    }
                    auto& list = out[inFieldScope(scope, text->properties).shownText(decodedBraceEscapes(text->text.text))];
                    if (list.empty() || list.back() != index) {
                        list.push_back(index);
                    }
                }
            }
            return out;
        }

        /// Draws a schematic's items.
        class Painter {
        public:
            Painter(const SchematicStyles& styles, const Environment& environment, ImageSet& images)
            : _styles(styles)
            , _environment(environment)
            , _images(images)
            {
                _settings = drawingSettings(environment.project);
                _dimInto = styles.background.color;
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
            std::size_t operationCount() const { return _out.size(); }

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
                if (_dimmed) {
                    c = dimmed(c, _dimInto);
                }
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

            void stroke(const BRep2d& shape, double width, const Color4f& c) { stroke(shape, width, c, strokeStyle(StrokeType::Solid, width, _settings)); }

            /// `region` (in a frame `matrix` places) hatched as `type` says,
            /// for a shape stroked `shapeWidth` wide: lines half that wide
            /// (in internal units), forty of their widths apart.
            void hatch(const BRep2d& region, const Matrix3x3d& matrix, schematic::FillType type, const Color4f& c, double shapeWidth) {
                const double width = std::max(std::floor(shapeWidth / 2.0 / internalUnit) * internalUnit, internalUnit);
                const double pitch = 40.0 * width;
                std::vector<std::pair<Vector2d, Vector2d>> lines;
                const auto add = [&](double angle) {
                    for (const auto& [a, b] : hatchLines(region.boundingBox(), angle, pitch)) {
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
                _out.emplace_back(DrawnPage::Hatch{region.transformed(matrix), std::move(lines), width});
            }

            /// `placed`, its variables already expanded, filled in `c` and laid
            /// over with its searchable lines.
            Result<void> text(const PlacedText& placed, const Color4f& c) {
                if (placed.text.text.empty()) {
                    return {};
                }
                const qicad::Text faced = withSchematicPitch(inFace(placed.text), !placed.text.font.face.value_or("").empty());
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
                    if (!_searchable) {
                        break;
                    }
                    _out.emplace_back(DrawnPage::Text{std::move(line.text), placed.matrix * line.matrix, std::move(line.advances)});
                }
                return {};
            }

            /// `text` with its line spacing set so that, in a face standing in
            /// for the default stroke font (not one of its own), its lines are
            /// 1.68 x 0.9583 x its height x its line spacing apart, rounded to
            /// internal units, as the format gives the default font's pitch.
            qicad::Text withSchematicPitch(qicad::Text text, bool ownFace) {
                if (ownFace || text.text.find('\n') == std::string::npos) {
                    return text;
                }
                const double height = std::abs(text.font.height.value_or(text.font.width.value_or(1.27)));
                const double spacing = text.font.lineSpacing.value_or(1.0);
                const double wanted = roundedToUnits(1.68 * 0.9583 * height * spacing);
                qicad::Text probe = text;
                probe.text = "A\nA";
                probe.font.lineSpacing = 1.0;
                auto lines = textLines(probe, _environment.fontPaths, _environment.useSystemFonts);
                if (!lines || lines->size() < 2) {
                    return text;
                }
                const double natural = (geo::transformPoint((*lines)[1].matrix, Point2d()) - geo::transformPoint((*lines)[0].matrix, Point2d())).magnitude();
                if (natural > 0.0) {
                    text.font.lineSpacing = wanted / natural;
                }
                return text;
            }

            /// The width `text`'s glyphs span, as drawn (markup applied).
            Result<double> drawnWidth(const qicad::Text& text) {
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

            /// Which of a shape's parts a pass draws: the background pass its
            /// background, colour and hatch fills, the foreground pass its
            /// outline fill and stroke.
            enum class Pass { All, Background, Foreground };

            /// `item` placed by `matrix`, the parts `pass` draws: stroked at
            /// its own width, else `defaultWidth` (none when negative), in its
            /// own colour, else `kind`'s; filled as its fill says.  `scale`
            /// multiplies its stored widths (for prototypes drawn in units
            /// other than mm).
            void shape(const schematic::ShapeItem& item, const Matrix3x3d& matrix, const ItemStyle& kind, double defaultWidth, double scale = 1.0,
                       Pass pass = Pass::All) {
                const bool back = pass != Pass::Foreground;
                const bool fore = pass != Pass::Background;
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
                            if (fore) {
                                fill(region.transformed(matrix), strokeColour);
                            }
                            break;
                        case schematic::FillType::Background:
                            if (back) {
                                fill(region.transformed(matrix), _styles.bodyFill.color);
                            }
                            break;
                        case schematic::FillType::Color:
                            if (back) {
                                fill(region.transformed(matrix), _styles.colour(item.fill->color, kind));
                            }
                            break;
                        case schematic::FillType::Hatch:
                        case schematic::FillType::ReverseHatch:
                        case schematic::FillType::CrossHatch:
                            if (back) {
                                    hatch(region, matrix, *item.fill->type, strokeColour, width > 0.0 ? width : std::max(defaultWidth, kind.strokeWidth));
                            }
                            break;
                    }
                }
                if (fore && width > 0.0) {
                    const BRep2d placed = local.transformed(matrix);
                    const StrokeStyle style = strokeStyle(item.stroke ? item.stroke->type : std::nullopt, width, _settings);
                    const bool ends = (item.startShape && item.startShape->style != LineEndingStyle::None) ||
                                      (item.endShape && item.endShape->style != LineEndingStyle::None);
                    if (ends && placed.loops.size() == 1 && !placed.loops.front().edges.empty() && !placed.loops.front().closed(1e-9)) {
                        endedLine(placed.loops.front().edges, item.startShape, item.endShape, width, strokeColour, style);
                    } else {
                        stroke(placed, width, strokeColour, style);
                    }
                }
            }

            /// The length and width of `end`, of a line `width` wide: either for both where it
            /// gives no other, or five times the line's where it gives neither.
            static Vector2d endingSize(const LineEnding& end, double width) {
                const double length = std::max(end.length.value_or(0.0), 0.0);
                const double across = std::max(end.width.value_or(0.0), 0.0);
                const double either = std::max(length, across);
                const double both = either > 0.0 ? either : 5.0 * width;
                return {length > 0.0 ? length : both, across > 0.0 ? across : both};
            }

            /// How much of a line `width` wide `end` stands in place of.
            static double endingDepth(const std::optional<LineEnding>& end, double width) {
                if (!end || end->style == LineEndingStyle::None || end->style == LineEndingStyle::ArrowOpen) {
                    return 0.0;
                }
                const double length = endingSize(*end, width).x();
                const double outline = end->stroke ? std::max(end->stroke->width.value_or(0.0), 0.0) : 0.0;
                return std::max((end->style == LineEndingStyle::Arrow ? length : length / 2.0) - outline / 2.0, 0.0);
            }

            /// An open line of `edges`, `width` wide, with its endings: each at the line's own
            /// end, the line stopping short under those that are closed (endingDepth()).
            void endedLine(const std::vector<BRep2d::Edge>& edges, const std::optional<LineEnding>& start, const std::optional<LineEnding>& end, double width,
                           const Color4f& colour, const StrokeStyle& style) {
                std::vector<detail::MeasuredEdge> measured;
                double whole = 0.0;
                for (const auto& edge : edges) {
                    whole += measured.emplace_back(edge).length();
                }
                const double from = endingDepth(start, width);
                const double to = whole - endingDepth(end, width);
                BRep2d::Loop body;
                double before = 0.0;
                for (std::size_t i = 0; i < edges.size(); ++i) {
                    const double length = measured[i].length();
                    const double first = std::max(from - before, 0.0);
                    const double last = std::min(to - before, length);
                    if (last > first) {
                        body.edges.push_back(first > 0.0 || last < length ? measured[i].between(first, last) : edges[i]);
                    }
                    before += length;
                }
                // The way each end faces, out of the line.
                const auto facing = [&](bool atEnd, const std::optional<LineEnding>& shape) -> Vector2d {
                    const BRep2d::Edge& edge = atEnd ? edges.back() : edges.front();
                    const Point2d tip = atEnd ? BRep2d::endPoint(edge) : BRep2d::startPoint(edge);
                    if (qicad::holdsAlternative<geo::Bezier2d>(edge) && shape) {
                        const detail::MeasuredEdge& along = atEnd ? measured.back() : measured.front();
                        const double length = along.length();
                        Vector2d out;
                        if (shape->style == LineEndingStyle::ArrowOpen) {
                            const double back = std::min(endingSize(*shape, width).x(), length);
                            out = tip - (atEnd ? BRep2d::startPoint(along.between(length - back, length)) : BRep2d::endPoint(along.between(0.0, back)));
                        } else if (!body.edges.empty()) {
                            out = tip - (atEnd ? BRep2d::endPoint(body.edges.back()) : BRep2d::startPoint(body.edges.front()));
                        }
                        // Not where the line stops a rounding short of its end.
                        if (out.magnitude() > internalUnit) {
                            return out;
                        }
                    }
                    const Vector2d running = BRep2d::runningAt(edge, atEnd ? 1.0 : 0.0) * (atEnd ? 1.0 : -1.0);
                    return running.magnitude() > 0.0 ? running : tip - (atEnd ? BRep2d::startPoint(edge) : BRep2d::endPoint(edge));
                };
                if (!body.edges.empty()) {
                    stroke(BRep2d{{std::move(body)}}, width, colour, style);
                }
                ending(start, BRep2d::startPoint(edges.front()), facing(false, start), width, colour);
                ending(end, BRep2d::endPoint(edges.back()), facing(true, end), width, colour);
            }

            /// The line ending `end` at `tip`, facing `outward`, of a line `width` wide.  A
            /// closed one is filled, with an outline where it has a stroke of its own.
            void ending(const std::optional<LineEnding>& end, const Point2d& tip, const Vector2d& outward, double width, const Color4f& lineColour) {
                if (!end || end->style == LineEndingStyle::None || outward.magnitude() == 0.0) {
                    return;
                }
                const Vector2d size = endingSize(*end, width);
                const double length = size.x();
                const double across = size.y();
                const double own = end->stroke ? std::max(end->stroke->width.value_or(0.0), 0.0) : 0.0;
                const Color4f outline = end->stroke ? _styles.colour(end->stroke->color, ItemStyle{lineColour}) : lineColour;
                const Vector2d back = outward / -outward.magnitude();
                const Vector2d side(-back.y(), back.x());
                if (end->style == LineEndingStyle::ArrowOpen) {
                    stroke(BRep2d{{polyline({tip + back * length + side * across / 2.0, tip, tip + back * length - side * across / 2.0}, false)}},
                           own > 0.0 ? own : width, outline);
                    return;
                }
                BRep2d closed;
                if (end->style == LineEndingStyle::Arrow) {
                    closed = BRep2d{{polyline({tip, tip + back * length + side * across / 2.0, tip + back * length - side * across / 2.0}, true)}};
                } else if (end->style == LineEndingStyle::Circle) {
                    geo::Ellipse2d ellipse;
                    ellipse.center = tip;
                    ellipse.radii = Vector2d(length / 2.0, across / 2.0);
                    ellipse.rotation = Angled::radians(std::atan2(back.y(), back.x()));
                    closed = ellipse.brep();
                } else {
                    const Vector2d a = back * length / 2.0;
                    const Vector2d b = side * across / 2.0;
                    closed = BRep2d{{polyline({tip + a + b, tip - a + b, tip - a - b, tip + a - b}, true)}};
                }
                fill(closed, lineColour);
                if (own > 0.0) {
                    stroke(closed, own, outline);
                }
            }

            // --- page items -------------------------------------------------------

            void wire(const schematic::WireItem& item) {
                const ItemStyle& kind = item.bus ? _styles.bus : _styles.wire;
                const bool straight = std::ranges::all_of(item.points, [](const auto& e) { return std::holds_alternative<Point2d>(e); });
                if (!(_hopOverRadius > 0.0) || !straight || item.points.size() < 2) {
                    connection(BRep2d{{pathLoop(item.points)}}, item.stroke, kind, netOf(&item), item.bus);
                    return;
                }
                const auto& own = item.stroke;
                if (own && own->width && *own->width < 0.0) {
                    return;
                }
                const ConnectionStroke resolved = connectionStroke(own, kind, netOf(&item), item.bus);
                const double width = resolved.width;
                const Color4f colour = resolved.colour;
                const StrokeStyle style = resolved.style;
                // Each segment of the wire on its own, its bridges solid and
                // the dash pattern restarted on every straight piece.  A solid
                // wire keeps its pieces in one run, joined.
                BRep2d::Loop run;
                for (std::size_t i = 0; i + 1 < item.points.size(); ++i) {
                    const Crossable segment{std::get<Point2d>(item.points[i]), std::get<Point2d>(item.points[i + 1])};
                    const HoppedSegment pieces = hopped(segment, _crossables, _hopOverRadius);
                    if (style.dashes.empty()) {
                        for (std::size_t k = 0; k < pieces.straights.size(); ++k) {
                            run.edges.emplace_back(pieces.straights[k]);
                            if (k < pieces.bridges.size()) {
                                run.edges.emplace_back(pieces.bridges[k]);
                            }
                        }
                        continue;
                    }
                    for (const auto& line : pieces.straights) {
                        stroke(BRep2d{{BRep2d::Loop{{line}}}}, width, colour, style);
                    }
                    for (const auto& bridge : pieces.bridges) {
                        stroke(BRep2d{{BRep2d::Loop{{bridge}}}}, width, colour);
                    }
                }
                if (!run.edges.empty()) {
                    stroke(BRep2d{{std::move(run)}}, width, colour, style);
                }
            }

            void busEntry(const schematic::BusEntryItem& item) {
                const Point2d at = item.position().position;
                // A wire-layer item: its class through its wire side.
                connection(segment(at, at + item.size.value_or(Point2d())), item.stroke, _styles.busEntry, netOf(&item), false);
            }

            void connection(const BRep2d& shape, const std::optional<Stroke>& own, const ItemStyle& kind, const schematic::ConnectedNet* net, bool bus) {
                if (own && own->width && *own->width < 0.0) {
                    return;
                }
                const ConnectionStroke resolved = connectionStroke(own, kind, net, bus);
                stroke(shape, resolved.width, resolved.colour, resolved.style);
            }

            /// How a wire, bus or bus entry is stroked.
            struct ConnectionStroke {
                double width = 0.0;
                Color4f colour;
                StrokeStyle style;
            };

            /// Each of a connectable item's width, colour and style: its own
            /// where it has one, else its net class's (`bus_width` for a bus,
            /// `wire_width` otherwise; `schematic_color`; `line_style`), else
            /// its kind's.
            ConnectionStroke connectionStroke(const std::optional<Stroke>& own, const ItemStyle& kind, const schematic::ConnectedNet* net, bool bus) const {
                const project::NetClass* settings = net ? &net->settings : nullptr;
                ConnectionStroke out;
                const std::optional<double> classWidth = settings ? (bus ? settings->busWidth : settings->wireWidth) : std::nullopt;
                out.width = own && own->width && *own->width > 0.0 ? *own->width : classWidth && *classWidth > 0.0 ? *classWidth * mil : kind.strokeWidth;
                out.colour = colourOf(own ? own->color : std::nullopt, net, kind);
                std::optional<StrokeType> type = own ? own->type : std::nullopt;
                if ((!type || *type == StrokeType::Default) && settings && settings->lineStyle && *settings->lineStyle >= 0 && *settings->lineStyle <= 4) {
                    static constexpr StrokeType styles[] = {StrokeType::Solid, StrokeType::Dash, StrokeType::Dot, StrokeType::DashDot, StrokeType::DashDotDot};
                    type = styles[*settings->lineStyle];
                }
                out.style = strokeStyle(type, out.width, _settings);
                return out;
            }

            /// An item's colour: its own where it has one, else its net
            /// class's `schematic_color`, else its kind's.  Like an item's own
            /// colour, the class's is used only with `drawing.itemColours`.
            Color4f colourOf(const std::optional<Color4f>& own, const schematic::ConnectedNet* net, const ItemStyle& kind) const {
                if (own && _styles.drawing.itemColours && *own != Color4f(0, 0, 0, 0.0f)) {
                    return *own;
                }
                if (net && net->settings.schematicColor && _styles.drawing.itemColours) {
                    if (const auto parsed = parseColour(*net->settings.schematicColor); parsed && parsed->a() > 0.0f) {
                        return *parsed;
                    }
                }
                return kind.color;
            }

            void junction(const schematic::JunctionItem& item) {
                const schematic::ConnectedNet* net = netOf(&item);
                double diameter = item.diameter && *item.diameter > 0.0 ? *item.diameter : _settings.junctionDiameter;
                // At least 1.7 times its own class's wire width (a bus
                // junction's too), truncated to internal units; a diameter of
                // one unit (no junctions) is kept.
                const std::int64_t units = std::llround(diameter / internalUnit);
                if (units != 1 && net && net->settings.wireWidth) {
                    const double least = std::floor(1.7 * *net->settings.wireWidth * mil / internalUnit) * internalUnit;
                    diameter = std::max(diameter, least);
                }
                const double radius = std::max(std::floor(diameter / 2.0 / internalUnit), 1.0) * internalUnit;
                const ItemStyle& kind = _busJunctions.contains(&item) ? _styles.busJunction : _styles.junction;
                fill(BRep2d(geo::Circle2d{item.position().position, radius}.brep()), colourOf(item.color, net, kind));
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
                // Its angle normalised to horizontal or vertical, the nearer:
                // [0, 45], (135, 225] and [315, 360) horizontal.
                double degrees = std::fmod(item.position().angle.degrees(), 360.0);
                if (degrees < 0.0) {
                    degrees += 360.0;
                }
                const bool horizontal = degrees <= 45.0 || (degrees > 135.0 && degrees <= 225.0) || degrees >= 315.0;
                geo::RigidTransform placed = item.position();
                placed.angle = Angled::degrees(horizontal ? 0.0 : 90.0);
                return positionedText(item.text, placed.matrix(), kind, _environment);
            }

            /// `text` in the frame `matrix` places (y down), its variables
            /// expanded in `environment`.
            Result<void> positionedText(const qicad::Text& stored, const Matrix3x3d& matrix, const ItemStyle& kind, const Environment& environment) {
                if (stored.hidden.value_or(false)) {
                    return {};
                }
                qicad::Text shown = withFont(stored, kind.strokeWidth);
                shown.text = environment.shownText(stored.text);
                const PlacedText placed = legible(std::move(shown), geo::transformPoint(matrix, Point2d()), geo::transformDirection(matrix, Vector2d(1.0, 0.0)),
                                                  geo::transformDirection(matrix, Vector2d(0.0, 1.0)));
                return text(placed, _styles.colour(stored.font.color, kind));
            }

            /// A box of `size` in the frame `matrix` places, its text set
            /// inside it by its margins (as a text box or table cell).
            Result<void> boxText(const qicad::Text& stored, const geo::Box2d& frame, const geo::RigidTransform& placement, const std::optional<Margins>& margins,
                                 const Matrix3x3d& outer, const ItemStyle& kind, const Environment& environment) {
                const FramedText framed = framedText(stored, frame, placement, margins);
                return positionedText(framed.text, outer * framed.placement.matrix(), kind, environment);
            }

            Result<void> textBox(const schematic::TextBoxItem& item, const Matrix3x3d& outer, const ItemStyle& kind, double defaultWidth, const Environment& environment,
                                 Pass pass = Pass::All) {
                schematic::ShapeItem frame;
                frame.shape = geo::Box2d{Point2d(), item.size};
                frame.stroke = item.stroke;
                frame.fill = item.fill;
                if (!frame.stroke) {
                    // A text box with no stroke has no border.
                    frame.stroke = Stroke{.width = -1.0};
                }
                shape(frame, outer * item.position().matrix(), kind, defaultWidth, 1.0, pass);
                if (pass == Pass::Background) {
                    return {};
                }
                geo::RigidTransform local = item.position();
                return boxText(item.text, geo::Box2d{Point2d(), item.size}, geo::RigidTransform{Point2d(), local.angle}, item.margins,
                               outer * geo::translationMatrix(local.position), kind, environment);
            }

            Result<void> table(const schematic::TableItem& item, Pass pass = Pass::All) {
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
                        shape(back, Matrix3x3d::identity(), kind, -1.0, 1.0, pass);
                    }
                    if (pass == Pass::Background) {
                        continue;
                    }
                    if (auto drawn = boxText(cell.text, geo::Box2d{Point2d(), cell.size}, geo::RigidTransform{Point2d(), cell.position().angle}, cell.margins,
                                             geo::translationMatrix(cell.position().position), kind, _environment);
                        !drawn) {
                        return drawn;
                    }
                }
                if (pass == Pass::Background) {
                    return {};
                }
                const auto lineOf = [&](const std::optional<Stroke>& own) {
                    const double width = own && own->width && *own->width > 0.0 ? *own->width : kind.strokeWidth;
                    return std::tuple{width, _styles.colour(own ? own->color : std::nullopt, kind), strokeStyle(own ? own->type : std::nullopt, width, _settings)};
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

            void ruleArea(const schematic::RuleAreaItem& item, Pass pass = Pass::All) {
                schematic::ShapeItem boundary = item.boundary;
                boundary.shape = closedShape(shapeBRep(boundary.shape));
                shape(boundary, Matrix3x3d::identity(), _styles.ruleArea, _styles.ruleArea.strokeWidth, 1.0, pass);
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

            /// The side of a line along `direction` that text beside it sits
            /// on: above a horizontal line, left of a vertical one.
            static Vector2d upFrom(const Vector2d& direction) {
                return std::abs(direction.x()) >= std::abs(direction.y()) ? Vector2d(0.0, -1.0) : Vector2d(-1.0, 0.0);
            }

            /// Text reading away from `at` along `direction` (or, when
            /// legibility turns it, ending there), starting `along` it and
            /// `across` toward upFrom(); its middle on that line when
            /// `centred`, else its baseline, or its top when `hanging`.
            Result<void> labelText(const qicad::Text& stored, const Point2d& at, const Vector2d& direction, double along, double across, bool centred,
                                   const ItemStyle& kind, const Environment& environment, const schematic::ConnectedNet* net = nullptr,
                                   bool hanging = false) {
                qicad::Text shown = withFont(stored, kind.strokeWidth);
                shown.text = environment.shownText(decodedBraceEscapes(stored.text));
                shown.justification = Justification{HorizontalJustification::Left, centred ? VerticalJustification::Center : hanging ? VerticalJustification::Top : VerticalJustification::Bottom};
                const Vector2d up = upFrom(direction);
                const Point2d anchor = at + direction * along + up * across;
                // The text's down axis is away from `up`, so that flipping it
                // to read left to right keeps it on the same side of its line.
                // The text, unlike its flag, takes its net class's colour.
                return text(legible(std::move(shown), anchor, direction, -up), colourOf(stored.font.color, net, kind));
            }

            /// A directive label's mark at `centre`, along `direction`: its
            /// half-length along it.
            double directiveMark(LabelShape mark, const Point2d& centre, const Vector2d& direction, const ItemStyle& kind, const Color4f& c) {
                const double size = directiveSymbolSize;
                const double half = mark == LabelShape::Dot ? 0.7 * size : mark == LabelShape::Rectangle ? 0.8 * size : size;
                if (const auto found = _styles.sheetPins.find(mark); found != _styles.sheetPins.end()) {
                    for (const auto& part : found->second) {
                        shape(part, pointing(centre - direction * half, direction, 2.0 * half), kind, kind.strokeWidth, 2.0 * half);
                    }
                    return half;
                }
                const Vector2d side(-direction.y(), direction.x());
                switch (mark) {
                    case LabelShape::Dot:
                        fill(BRep2d(geo::Circle2d{centre, half}.brep()), c);
                        break;
                    case LabelShape::Diamond:
                        stroke(BRep2d{{polyline({centre + direction * half, centre + side * (2.0 * half), centre - direction * half, centre - side * (2.0 * half)}, true)}},
                               kind.strokeWidth, c);
                        break;
                    case LabelShape::Rectangle:
                        stroke(BRep2d{{polyline({centre + direction * half + side * (2.0 * half), centre - direction * half + side * (2.0 * half),
                                                 centre - direction * half - side * (2.0 * half), centre + direction * half - side * (2.0 * half)},
                                                true)}},
                               kind.strokeWidth, c);
                        break;
                    default:
                        stroke(BRep2d(geo::Circle2d{centre, half}.brep()), kind.strokeWidth, c);
                        break;
                }
                return half;
            }

            /// The intersheet references of a global label showing `text`.
            std::string intersheetReferences(const std::string& text) const {
                const auto found = _globalPages.find(text);
                std::string inside = "?";
                if (found != _globalPages.end()) {
                    std::vector<std::string> numbers;
                    for (const std::size_t page : found->second) {
                        if (page != _pageIndex || _settings.intersheetsOwnPage) {
                            numbers.push_back((*_pages)[page].sheet.page.value_or(""));
                        }
                    }
                    inside.clear();
                    if (_settings.intersheetsShort && numbers.size() > 2) {
                        inside = numbers.front() + ".." + numbers.back();
                    } else {
                        for (std::size_t i = 0; i < numbers.size(); ++i) {
                            inside += (i ? "," : "") + numbers[i];
                        }
                    }
                }
                return _settings.intersheetsPrefix + inside + _settings.intersheetsSuffix;
            }

            /// A directive label's stem direction for its stored angle: 0 up,
            /// 90 left, 180 down and 270 right.
            static Vector2d directiveDirection(double degrees) {
                const Vector2d d = pageDirection(degrees);
                return Vector2d(d.y(), -d.x());
            }

            /// Whether a label or sheet pin with this text draws nothing: its
            /// effects say `hide yes`, and the stylesheet does not ask for
            /// KiCad's ignoring that (schematic::KiCadQuirk::VisibleHiddenLabels).
            bool hidden(const qicad::Text& stored) const {
                return stored.hidden.value_or(false) && !_styles.drawing.kicadQuirks.contains(schematic::KiCadQuirk::VisibleHiddenLabels);
            }

            /// The width of the widest wire, bus or pin `item` lies along
            /// (linesUnderLabel()), or none for one that lies along none.
            std::optional<double> widthUnder(const schematic::TextItem& item) const {
                std::optional<double> width;
                for (const auto& [start, end, index, wire] : linesUnderLabel(_lines, item)) {
                    width = std::max(width.value_or(0.0), wire ? connectionStroke(wire->stroke, wire->bus ? _styles.bus : _styles.wire, netOf(wire), wire->bus).width
                                                               : _styles.pin.strokeWidth);
                }
                return width;
            }

            Result<void> label(const schematic::TextItem& item) {
                // A hidden label draws nothing, its fields and flag included,
                // and so offers no link either.
                if (hidden(item.text)) {
                    return {};
                }
                const ItemStyle& kind = item.kind == schematic::TextKind::Label             ? _styles.localLabel
                                      : item.kind == schematic::TextKind::GlobalLabel       ? _styles.globalLabel
                                      : item.kind == schematic::TextKind::HierarchicalLabel ? _styles.hierarchicalLabel
                                                                                            : _styles.directiveLabel;
                const Point2d at = item.position().position;
                const Vector2d direction = pageDirection(item.position().angle.degrees());
                // Its own fields first, then a global label's references.
                const bool typed = item.kind == schematic::TextKind::GlobalLabel || item.kind == schematic::TextKind::HierarchicalLabel;
                Environment scope = inFieldScope(_environment, item.properties).withTextScope(netValues(netOf(&item), localName(&item), typed ? item.shape : std::nullopt));
                std::vector<schematic::Property> properties = item.properties;
                // The flag takes the text's own colour, else its kind's.
                const Color4f c = _styles.colour(item.text.font.color, kind);
                const std::size_t firstOperation = _out.size();
                const qicad::Text font = withFont(item.text, kind.strokeWidth);
                const double height = *font.font.height;
                const double offset = roundedToUnits(height * _settings.textOffsetRatio);
                // Lying along a wire or pin, a flag or frame stands on it, its tip
                // touching the wire's edge, beside the text's line.
                const std::optional<double> lineWidth = widthUnder(item);
                const double lift = lineWidth ? (*lineWidth + kind.strokeWidth) / 2.0 : 0.0;
                // Which side of the wire that is, as its text is justified:
                // above for bottom (1), the bottom of its text by the wire, and
                // below for top (-1), or left and right of an upright wire; or in the middle, over it (0).
                const Justification justified = item.text.justification.value_or(Justification{});
                const HorizontalJustification side = justified.horizontal;
                const bool level = std::abs(direction.x()) >= std::abs(direction.y());
                const bool over = level ? justified.vertical == VerticalJustification::Center : side == HorizontalJustification::Center;
                const double sideOfWire = over ? 0.0 : (level ? justified.vertical == VerticalJustification::Top : side == HorizontalJustification::Right) ? -1.0 : 1.0;
                // Whether the text, read left to right or upward, starts at
                // the anchor's end when it extends along `direction`.
                const bool forward = direction.x() - direction.y() > 0.0;
                const auto backing = [&](const BRep2d& shape) {
                    // What it covers, such as the wire above, shows faintly
                    // through it.
                    const Color4f& paper = _styles.background.color;
                    fill(shape, Color4f(paper.r(), paper.g(), paper.b(), paper.a() * standingBackingOpacity));
                };
                Result<void> drawn;
                switch (item.kind) {
                    case schematic::TextKind::Label:
                        if (lineWidth) {
                            // From the anchor the way its justification
                            // extends it, or centred on it, beside the wire
                            // or over it with a background.
                            qicad::Text shown = font;
                            shown.text = scope.shownText(decodedBraceEscapes(item.text.text));
                            const auto textWidth = drawnWidth(shown);
                            if (!textWidth) {
                                return std::unexpected(textWidth.error());
                            }
                            const bool along = side == HorizontalJustification::Center || (side == HorizontalJustification::Left) == forward;
                            const Vector2d reading = along ? direction : -direction;
                            const double start = side == HorizontalJustification::Center ? -*textWidth / 2.0 : 0.0;
                            if (over) {
                                const Point2d near = at + reading * (start - offset);
                                const Point2d far = at + reading * (start + *textWidth + offset);
                                const Vector2d half = upFrom(direction) * (height / 2.0 + offset);
                                backing(BRep2d{{polyline({near - half, far - half, far + half, near + half}, true)}});
                            }
                            drawn = labelText(item.text, at, reading, start, sideOfWire * (offset + textPen(font, 0.0)), over, kind, scope, netOf(&item), sideOfWire < 0.0);
                            break;
                        }
                        drawn = labelText(item.text, at, direction, 0.0, offset + textPen(font, 0.0), false, kind, scope, netOf(&item));
                        break;
                    case schematic::TextKind::HierarchicalLabel:
                        if (lineWidth) {
                            // The text on the side of the anchor that its
                            // justification extends it to, as a global
                            // label's; else the way the label points.
                            const bool along = side == HorizontalJustification::Center || (side == HorizontalJustification::Left) == forward;
                            const Vector2d reading = along ? direction : -direction;
                            const Vector2d up = upFrom(direction);
                            const auto parts = prototype(item.shape.value_or(LabelShape::Input));
                            if (over) {
                                // Along the wire, as at the end of one, with
                                // a background from the anchor past the text.
                                qicad::Text shown = font;
                                shown.text = scope.shownText(decodedBraceEscapes(item.text.text));
                                const auto textWidth = drawnWidth(shown);
                                if (!textWidth) {
                                    return std::unexpected(textWidth.error());
                                }
                                const double start = offset + *font.font.width;
                                const Vector2d length = reading * (start + *textWidth + offset);
                                const Vector2d half = up * (height / 2.0 + offset);
                                backing(BRep2d{{polyline({at - half, at + length - half, at + length + half, at + half}, true)}});
                                for (const auto& part : parts) {
                                    shape(part, pointing(at, reading, height), kind, kind.strokeWidth, height);
                                }
                                drawn = labelText(item.text, at, reading, start, 0.0, true, kind, scope, netOf(&item));
                                break;
                            }
                            // The flag turned to stand on the wire, at the
                            // anchor; the text beside it as a local label's,
                            // or hanging as far below.
                            for (const auto& part : parts) {
                                shape(part, pointing(at + up * (sideOfWire * lift), up * sideOfWire, height), kind, kind.strokeWidth, height);
                            }
                            drawn = labelText(item.text, at, reading, (height + kind.strokeWidth) / 2.0 + offset, sideOfWire * (offset + textPen(font, 0.0)), false, kind,
                                              scope, netOf(&item), sideOfWire < 0.0);
                            break;
                        }
                        // The flag one text height long, the text past it by
                        // the offset and the text's width.
                        for (const auto& part : prototype(item.shape.value_or(LabelShape::Input))) {
                            shape(part, pointing(at, direction, height), kind, kind.strokeWidth, height);
                        }
                        drawn = labelText(item.text, at, direction, offset + *font.font.width, 0.0, true, kind, scope, netOf(&item));
                        break;
                    case schematic::TextKind::GlobalLabel: {
                        qicad::Text shown = font;
                        shown.text = scope.shownText(decodedBraceEscapes(item.text.text));
                        auto textWidth = drawnWidth(shown);
                        if (!textWidth) {
                            return std::unexpected(textWidth.error());
                        }
                        const LabelShape kindOfShape = item.shape.value_or(LabelShape::Input);
                        const bool bothWays = kindOfShape == LabelShape::Bidirectional || kindOfShape == LabelShape::TriState;
                        const bool inward = kindOfShape == LabelShape::Input || bothWays;
                        const bool outward = kindOfShape == LabelShape::Output || bothWays;
                        const double margin = roundedToUnits(height * _settings.labelSizeRatio);
                        const double h = height / 2.0 + margin;
                        const double pen = textPen(font, 0.0);
                        const double x = *textWidth + 2.0 * margin + pen + 3.0 * internalUnit;
                        const double y = h + pen + 3.0 * internalUnit;
                        // The frame extending to -x from the anchor.
                        std::vector<Point2d> outline{Point2d(0.0, 0.0), Point2d(0.0, -y), Point2d(-x, -y), Point2d(-x, 0.0), Point2d(-x, y), Point2d(0.0, y)};
                        if (inward) {
                            outline[0] = Point2d(h, 0.0);
                            for (auto& p : outline) {
                                p = Point2d(p.x() - h, p.y());
                            }
                        }
                        if (outward) {
                            outline[3] = Point2d(outline[3].x() - h, 0.0);
                        }
                        double along = margin + (inward ? 0.75 * height : 0.0);
                        double across = -0.0715 * height;
                        if (lineWidth) {
                            // The same frame on the side of the wire its text
                            // is justified to (above for bottom and below for
                            // top, or left and right of an upright wire),
                            // or in the middle over it.  From beside
                            // the wire a pointer reaches to the anchor:
                            // under the start, middle or end of its text as
                            // that is read, as it is justified left, centre or
                            // right, but clear of the points at its ends.
                            const double nearCorner = inward ? h : 0.0;
                            const double farCorner = nearCorner + x;
                            const double farEnd = farCorner + (outward ? h : 0.0);
                            const double pointer = standingPointerSize * h;
                            const double half = std::min(pointer, x / 2.0);
                            const double under = side == HorizontalJustification::Center             ? farEnd / 2.0
                                               : (side == HorizontalJustification::Left) == forward ? along
                                                                                                    : along + *textWidth;
                            const double tip = std::clamp(under, nearCorner + half, std::max(nearCorner + half, farCorner - half));
                            // The frame's near edge, from the wire's middle
                            // outward.
                            const double base = over ? -y : lift + pointer;
                            const Vector2d up = upFrom(direction) * (over ? 1.0 : sideOfWire);
                            std::vector<Point2d> raised;
                            const auto add = [&](double alongFrame, double above) {
                                const Point2d point = at + direction * (alongFrame - tip) + up * above;
                                if (raised.empty() || (point - raised.back()).magnitude() > internalUnit) {
                                    raised.push_back(point);
                                }
                            };
                            if (!over) {
                                add(tip, lift);
                                add(tip - half, base);
                            }
                            add(nearCorner, base);
                            if (inward) {
                                add(0.0, base + y);
                            }
                            add(nearCorner, base + 2.0 * y);
                            add(farCorner, base + 2.0 * y);
                            if (outward) {
                                add(farEnd, base + y);
                            }
                            add(farCorner, base);
                            if (!over) {
                                add(tip + half, base);
                            }
                            const BRep2d frame{{polyline(raised, true)}};
                            backing(frame);
                            stroke(frame, kind.strokeWidth, c);
                            along -= tip;
                            across += sideOfWire * (base + y);
                        } else {
                            stroke(BRep2d{{polyline(outline, true)}}.transformed(pointing(at, -direction, 1.0)), kind.strokeWidth, c);
                        }
                        // Its intersheet references: the field shown as the
                        // project says, moved by the label's text offset.
                        scope = scope.withTextScope(StringMap{{"INTERSHEET_REFS", intersheetReferences(shown.text)}});
                        const Vector2d textOffset = direction * along + upFrom(direction) * across;
                        for (auto& property : properties) {
                            if (property.name == "Intersheetrefs") {
                                if (_settings.intersheetsShow) {
                                    property.hide = !*_settings.intersheetsShow;
                                    property.text.hidden = std::nullopt;
                                }
                                property.position.position = property.position.position + textOffset;
                            }
                        }
                        drawn = labelText(item.text, at, direction, along, across, true, kind, scope, netOf(&item));
                        break;
                    }
                    case schematic::TextKind::DirectiveLabel: {
                        // No text of its own: its fields show what it says.
                        const double length = item.length.value_or(defaultDirectiveLength);
                        const LabelShape mark = item.shape.value_or(LabelShape::Round);
                        const double half = mark == LabelShape::Dot ? 0.7 * directiveSymbolSize : mark == LabelShape::Rectangle ? 0.8 * directiveSymbolSize : directiveSymbolSize;
                        const Vector2d stem = directiveDirection(item.position().angle.degrees());
                        stroke(segment(at, at + stem * std::max(length - half, 0.0)), kind.strokeWidth, c);
                        directiveMark(mark, at + stem * length, stem, kind, c);
                        drawn = {};
                        break;
                    }
                    case schematic::TextKind::Text:
                        break;
                }
                if (!drawn) {
                    return drawn;
                }
                if (_marks && item.kind != schematic::TextKind::DirectiveLabel) {
                    _marks->labels.push_back({item.kind, scope.shownText(decodedBraceEscapes(item.text.text)), extentSince(firstOperation).value_or(geo::Box2d{at, at}), &item, lineWidth.has_value()});
                }
                return fields(properties, Matrix3x3d::identity(), kind, kind, scope, {});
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
                    qicad::Text shown = withFont(field.text, rest.strokeWidth);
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

            /// A sheet's fill, for the background pass: its own, else the
            /// stylesheet's when it has none.
            void sheetBackground(const schematic::SheetItem& item) {
                const Point2d at = item.position().position;
                const geo::Box2d box{at, at + item.size};
                schematic::ShapeItem frame;
                frame.shape = box;
                frame.stroke = Stroke{.width = -1.0};
                frame.fill = item.fill;
                if (!item.fill.type || *item.fill.type == schematic::FillType::None) {
                    if (!item.fill.color || *item.fill.color == Color4f(0, 0, 0, 0.0f)) {
                        fill(BRep2d(box.brep()), _styles.sheetFill.color);
                        frame.fill.reset();
                    } else {
                        frame.fill->type = schematic::FillType::Color;
                    }
                }
                if (frame.fill) {
                    shape(frame, Matrix3x3d::identity(), _styles.sheetBorder, -1.0);
                }
            }

            /// The colour a sheet's fill shows: its own, else the stylesheet's.
            Color4f sheetFillColour(const schematic::SheetItem& item) const {
                if (item.fill.color && *item.fill.color != Color4f(0, 0, 0, 0.0f) && (!item.fill.type || *item.fill.type == schematic::FillType::None ||
                                                                                    *item.fill.type == schematic::FillType::Color)) {
                    return _styles.colour(item.fill.color, _styles.sheetFill);
                }
                return _styles.sheetFill.color;
            }

            /// A sheet's border, pins and fields, and its DNP cross.
            Result<void> sheet(const schematic::SheetItem& item, std::string_view parentPath) {
                // A DNP sheet's border, pins and fields are dimmed into its fill.
                const bool dnp = effectiveDnp(item.doNotPopulate, item.instances, parentPath, _variant);
                _dimmed = dnp;
                _dimInto = sheetFillColour(item);
                const std::size_t first = _out.size();
                const Point2d at = item.position().position;
                const geo::Box2d box{at, at + item.size};
                schematic::ShapeItem frame;
                frame.shape = box;
                frame.stroke = item.stroke;
                shape(frame, Matrix3x3d::identity(), _styles.sheetBorder, _styles.sheetBorder.strokeWidth);

                for (std::size_t pinIndex = 0; pinIndex < item.pins.size(); ++pinIndex) {
                    const auto& pin = item.pins[pinIndex];
                    if (hidden(pin.text)) {
                        continue;
                    }
                    const Point2d anchor = pin.position().position;
                    // The stored angle names the side the pin faces out of;
                    // its flag and name extend inward from it, the input and
                    // output flags exchanged.
                    const Vector2d inward = -pageDirection(pin.position().angle.degrees());
                    const qicad::Text font = withFont(pin.text, _styles.sheetPin.strokeWidth);
                    const double height = *font.font.height;
                    const double offset = roundedToUnits(height * _settings.textOffsetRatio);
                    const LabelShape flag = pin.shape == LabelShape::Input ? LabelShape::Output : pin.shape == LabelShape::Output ? LabelShape::Input : pin.shape;
                    const std::size_t firstOperation = _out.size();
                    for (const auto& part : prototype(flag)) {
                        shape(part, pointing(anchor, inward, height), _styles.sheetPin, _styles.sheetPin.strokeWidth, height);
                    }
                    const schematic::ConnectedNet* pinNet = sheetPinNet(&item, pinIndex);
                    const Environment pinScope = _environment.withTextScope(netValues(pinNet, localName(&item, pinIndex), pin.shape));
                    if (auto drawn = labelText(pin.text, anchor, inward, offset + *font.font.width, 0.0, true, _styles.sheetPin, pinScope, pinNet);
                        !drawn) {
                        return drawn;
                    }
                    if (_marks) {
                        _marks->pins.push_back({&item, pinScope.shownText(decodedBraceEscapes(pin.text.text)), extentSince(firstOperation).value_or(geo::Box2d{anchor, anchor})});
                    }
                }
                if (auto drawn = fields(item.properties, Matrix3x3d::identity(), _styles.sheetName, _styles.sheetField, _environment, {}, &_styles.sheetFileName); !drawn) {
                    return drawn;
                }
                if (_marks) {
                    _marks->sheetExtents[&item] = extentSince(first).value_or(box);
                }
                _dimmed = false;
                _dimInto = _styles.background.color;
                if (dnp && _settings.dnpMarkers) {
                    cross(expandedCross(box, extentSince(first).value_or(box)));
                }
                return {};
            }

            // --- symbols ----------------------------------------------------------

            /// A placed symbol resolved for drawing on the use `sheetPath` of its sheet.
            struct PreparedSymbol {
                ResolvedSymbol resolved;
                Environment scope;
                StringMap values;
                bool dnp = false;
            };

            Result<PreparedSymbol> prepare(const Schematic& document, const schematic::SymbolInstanceItem& item, std::string_view sheetPath) {
                auto resolved = resolveSymbol(document, item, sheetPath);
                if (!resolved) {
                    return std::unexpected(resolved.error());
                }
                // Its pin-qualified net functions, after its own values.
                const TextResolver pinNets = [pages = _pages, page = _pageIndex, symbol = &item, environment = _environment](const std::string& name) {
                    return symbolPinNet(*pages, page, *symbol, name, environment);
                };
                return PreparedSymbol{std::move(*resolved), inSymbolScope(_environment.withTextScope({}, pinNets), document, item, sheetPath, _sheetStatus),
                                      symbolValues(document, item, sheetPath, _environment, _sheetStatus), effectiveDnp(item.doNotPopulate, item.instances, sheetPath, _variant)};
            }

            /// A symbol's background fills, of every unit and style selected,
            /// for the background pass.
            Result<void> symbolBackground(const Schematic& document, const schematic::SymbolInstanceItem& item, std::string_view sheetPath) {
                auto prepared = prepare(document, item, sheetPath);
                if (!prepared) {
                    return std::unexpected(prepared.error());
                }
                _dimmed = prepared->dnp;
                for (const auto* body : prepared->resolved.items) {
                    if (const auto* shapeItem = qicad::getIf<schematic::ShapeItem>(body)) {
                        const double width = !shapeItem->stroke ? historicalLibraryWidth : _styles.bodyOutline.strokeWidth;
                        shape(*shapeItem, prepared->resolved.matrix, _styles.bodyOutline, width, 1.0, Pass::Background);
                    } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(body)) {
                        if (auto drawn = textBox(*box, prepared->resolved.matrix * geo::scaleMatrix(Vector2d(1.0, -1.0)), _styles.bodyOutline,
                                                 _styles.bodyOutline.strokeWidth, prepared->scope, Pass::Background);
                            !drawn) {
                            return drawn;
                        }
                    }
                }
                _dimmed = false;
                return {};
            }

            /// A symbol's body (but its background fills), pins and fields,
            /// and its DNP cross; the extent of everything drawn for it.
            Result<std::optional<geo::Box2d>> symbol(const Schematic& document, const schematic::SymbolInstanceItem& item, std::string_view sheetPath) {
                auto prepared = prepare(document, item, sheetPath);
                if (!prepared) {
                    return std::unexpected(prepared.error());
                }
                const ResolvedSymbol& resolved = prepared->resolved;
                const Environment& scope = prepared->scope;
                _dimmed = prepared->dnp;
                const std::size_t firstOperation = _out.size();
                const Matrix3x3d& m = resolved.matrix;
                for (const auto* body : resolved.items) {
                    if (const auto* shapeItem = qicad::getIf<schematic::ShapeItem>(body)) {
                        const double width = !shapeItem->stroke ? historicalLibraryWidth : _styles.bodyOutline.strokeWidth;
                        shape(*shapeItem, m, _styles.bodyOutline, width, 1.0, Pass::Foreground);
                    } else if (const auto* textItem = qicad::getIf<schematic::TextItem>(body)) {
                        // Library text: y up, so its down axis is library -y.
                        const Matrix3x3d frame = m * geo::translationMatrix(textItem->position().position) *
                                                 geo::scaleMatrix(Vector2d(1.0, -1.0)) * placementRotationMatrix(textItem->position().angle);
                        if (auto drawn = positionedText(textItem->text, frame, _styles.bodyOutline, scope); !drawn) {
                            return std::unexpected(drawn.error());
                        }
                    } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(body)) {
                        if (auto drawn = textBox(*box, m * geo::scaleMatrix(Vector2d(1.0, -1.0)), _styles.bodyOutline, _styles.bodyOutline.strokeWidth, scope,
                                                 Pass::Foreground);
                            !drawn) {
                            return std::unexpected(drawn.error());
                        }
                    }
                }
                const std::optional<geo::Box2d> body = extentSince(firstOperation);
                if (auto drawn = pins(resolved, scope); !drawn) {
                    return std::unexpected(drawn.error());
                }
                const std::optional<geo::Box2d> extent = extentSince(firstOperation);
                if (auto drawn = symbolFields(item, *prepared); !drawn) {
                    return std::unexpected(drawn.error());
                }
                if (_marks) {
                    const Point2d at = item.position().position;
                    _marks->symbolExtents[&item] = extentSince(firstOperation).value_or(geo::Box2d{at, at});
                }
                _dimmed = false;
                if (prepared->dnp && _settings.dnpMarkers && body && extent) {
                    _crosses[&item] = expandedCross(*body, *extent);
                    cross(_crosses[&item]);
                }
                const std::optional<geo::Box2d> whole = extentSince(firstOperation);
                if (_marks) {
                    const auto found = prepared->values.find("Reference");
                    const std::string reference = scope.shownText(found != prepared->values.end() ? found->second : std::string());
                    const bool power = prepared->resolved.definition && prepared->resolved.definition->power();
                    if (!reference.empty() && !power) {
                        const auto value = prepared->values.find("Value");
                        const Point2d at = item.position().position;
                        _marks->symbols.push_back(
                            {reference, value != prepared->values.end() ? scope.shownText(value->second) : std::string(), extent.value_or(geo::Box2d{at, at})});
                    }
                }
                return whole;
            }

            /// A symbol's pins and fields drawn again, over symbols it overlaps.
            Result<void> symbolOverlay(const Schematic& document, const schematic::SymbolInstanceItem& item, std::string_view sheetPath) {
                auto prepared = prepare(document, item, sheetPath);
                if (!prepared) {
                    return std::unexpected(prepared.error());
                }
                _dimmed = prepared->dnp;
                _searchable = false;
                Result<void> drawn = pins(prepared->resolved, prepared->scope);
                if (drawn) {
                    drawn = symbolFields(item, *prepared);
                }
                _searchable = true;
                _dimmed = false;
                if (const auto found = _crosses.find(&item); drawn && found != _crosses.end()) {
                    cross(found->second);
                }
                return drawn;
            }

            /// A symbol's fields, turned with its rotation and then its mirror
            /// in page axes, as its body is (resolveSymbol()).
            Result<void> symbolFields(const schematic::SymbolInstanceItem& item, const PreparedSymbol& prepared) {
                const schematic::Mirror mirror = item.mirror.value_or(schematic::Mirror{});
                const Matrix3x3d turn = geo::scaleMatrix(Vector2d(mirror.y ? -1.0 : 1.0, mirror.x ? -1.0 : 1.0)) * placementRotationMatrix(item.position().angle);
                return fields(item.properties, turn, _styles.reference, _styles.field, prepared.scope, prepared.values, &_styles.value);
            }

            Result<void> pins(const ResolvedSymbol& symbol, const Environment& scope) {
                for (const auto& pin : symbol.pins) {
                    if (auto drawn = this->pin(symbol, pin, scope); !drawn) {
                        return drawn;
                    }
                }
                return {};
            }

            /// A pin: its line, its decoration at the body end, its name and
            /// number, all laid out in page axes.
            Result<void> pin(const ResolvedSymbol& symbol, const ResolvedPin& pin, const Environment& scope) {
                const auto& library = *pin.library;
                if (library.hide.value_or(false) || !library.at) {
                    return {};
                }
                const Matrix3x3d& m = symbol.matrix;
                const double angle = library.at->angle.degrees() * std::numbers::pi / 180.0;
                const double length = library.length.value_or(defaultPinLength);
                const Point2d anchor = geo::transformPoint(m, library.at->position);
                const Point2d body = geo::transformPoint(m, library.at->position + Vector2d(std::cos(angle), std::sin(angle)) * length);
                if (!((anchor - body).magnitude() > 0.0)) {
                    return {};
                }
                // e toward the anchor, t across the pin, and the primary side:
                // above a horizontal pin, left of a vertical one.
                const Vector2d e = (anchor - body) / (anchor - body).magnitude();
                const Vector2d t(-e.y(), e.x());
                const bool horizontal = std::abs(e.x()) >= std::abs(e.y());
                const Vector2d primary = horizontal ? Vector2d(0.0, -1.0) : Vector2d(-1.0, 0.0);
                const double width = _styles.pin.strokeWidth;
                const Color4f c = _styles.pin.color;

                const auto heightOf = [](const std::optional<schematic::PinText>& stored) {
                    return stored && stored->text.font.height ? *stored->text.font.height : defaultTextSize;
                };
                const double numberSize = heightOf(library.number);
                const double nameSize = library.name && library.name->text.font.height && *library.name->text.font.height > 0.0 ? *library.name->text.font.height
                                                                                                                                  : numberSize;
                const double r = _settings.pinSymbolSize > 0.0 ? _settings.pinSymbolSize : numberSize / 2.0;
                const double clockR = _settings.pinSymbolSize > 0.0 ? _settings.pinSymbolSize : nameSize / 2.0;
                using Style = schematic::PinGraphicStyle;
                const Style style = pin.style;
                const bool bubble = style == Style::Inverted || style == Style::InvertedClock;
                const bool inwardClock = style == Style::Clock || style == Style::InvertedClock || style == Style::ClockLow;
                const Point2d lineStart = bubble ? body + e * (2.0 * r) : style == Style::EdgeClockHigh ? body + e * (2.0 * clockR) : body;
                stroke(segment(lineStart, anchor), width, c);
                if (bubble) {
                    stroke(BRep2d(geo::Circle2d{body + e * r, r}.brep()), width, c);
                }
                if (inwardClock) {
                    stroke(BRep2d{{polyline({body + t * clockR, body - e * (2.0 * clockR), body - t * clockR}, false)}}, width, c);
                }
                if (style == Style::EdgeClockHigh) {
                    stroke(BRep2d{{polyline({body + t * clockR, body + e * (2.0 * clockR), body - t * clockR}, false)}}, width, c);
                }
                if (style == Style::InputLow || style == Style::ClockLow) {
                    stroke(BRep2d{{polyline({body + e * (2.0 * r), body + e * (2.0 * r) + primary * (2.0 * r), body}, false)}}, width, c);
                }
                if (style == Style::OutputLow) {
                    stroke(segment(body + primary * (2.0 * r), body + e * (2.0 * r)), width, c);
                }
                if (style == Style::NonLogic) {
                    stroke(segment(body + Vector2d(-r, -r), body + Vector2d(r, r)), width, c);
                    stroke(segment(body + Vector2d(-r, r), body + Vector2d(r, -r)), width, c);
                }

                const bool showNames = !(symbol.pinNames && symbol.pinNames->hide.value_or(false));
                const bool showNumbers = !(symbol.pinNumbers && symbol.pinNumbers->hide.value_or(false));
                const std::string name = showNames ? scope.shownText(pin.name) : std::string();
                // A stacked pin's number as it asks for it to be drawn; a number that is
                // malformed, or is of one contact, is drawn as it is spelled.
                const auto contacts = library.numberDisplay == schematic::PinNumberDisplay::All && !library.stackIconOnName
                                          ? std::nullopt
                                          : pinContacts(library.number ? library.number->text.text : std::string(), symbol.version);
                const bool stacked = contacts && contacts->size() > 1;
                const std::string number = !showNumbers ? std::string()
                                           : stacked    ? stackedNumber(library.numberDisplay, pin.number, *contacts, scope)
                                                        : scope.shownText(pin.number);
                using Display = schematic::PinNumberDisplay;
                const bool numberIcon = stacked && showNumbers && library.numberDisplay != Display::All && library.numberDisplay != Display::First;
                const bool nameIcon = stacked && library.stackIconOnName && !name.empty();
                const double offset = symbol.pinNames ? symbol.pinNames->offset.value_or(defaultPinNameOffset) : defaultPinNameOffset;
                // Text reads left to right, or bottom to top beside a vertical
                // pin, its top toward the primary side.
                const Vector2d reading = horizontal ? Vector2d(1.0, 0.0) : Vector2d(0.0, -1.0);
                const auto setText = [&](const std::optional<schematic::PinText>& stored, const std::string& shown, const Point2d& at,
                                         HorizontalJustification h, VerticalJustification v, const ItemStyle& kind) -> Result<void> {
                    if (shown.empty()) {
                        return {};
                    }
                    qicad::Text text = withFont(stored ? stored->text : qicad::Text{}, kind.strokeWidth);
                    const Color4f colour = _styles.colour(stored ? stored->text.font.color : std::nullopt, kind);
                    text.text = shown;
                    text.justification = Justification{h, v};
                    return this->text(legible(std::move(text), at, reading, -primary), colour);
                };
                // How far `shown` reaches along the line it is read along.
                const auto widthOf = [&](qicad::Text text, const std::string& shown) -> Result<double> {
                    text.text = shown;
                    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Center};
                    auto glyphs = textBRep(withSchematicPitch(inFace(text), !text.font.face.value_or("").empty()), _environment.fontPaths,
                                           _environment.useSystemFonts, false);
                    if (!glyphs) {
                        return std::unexpected(glyphs.error());
                    }
                    return glyphs->loops.empty() ? 0.0 : glyphs->boundingBox().max().x();
                };
                const auto sizeOf = [](const std::optional<schematic::PinText>& stored) {
                    const qicad::Text text = withFont(stored ? stored->text : qicad::Text{}, 0.0);
                    return std::abs(*text.font.height);
                };
                // A stack's number: the first of them, its icon and how many they are, as it asks
                // for, centred together at `at`.
                const auto stackNumber = [&](const Point2d& at, VerticalJustification v) -> Result<void> {
                    const ItemStyle& kind = _styles.pinNumber;
                    qicad::Text text = withFont(library.number ? library.number->text : qicad::Text{}, kind.strokeWidth);
                    const Color4f colour = _styles.colour(library.number ? library.number->text.font.color : std::nullopt, kind);
                    const double own = sizeOf(library.number);
                    const double size = own > 0.0 ? own : sizeOf(library.name) > 0.0 ? sizeOf(library.name) : defaultTextSize;
                    const double icon = std::min(size, largestStackIcon);
                    const std::string count = library.numberDisplay == Display::FirstAndCount ? std::to_string(contacts->size()) : std::string();
                    qicad::Text small = text;
                    small.font.height = *text.font.height * stackCountSize;
                    small.font.width = *text.font.width * stackCountSize;
                    if (small.font.thickness) {
                        small.font.thickness = *small.font.thickness * stackCountSize;
                    }
                    const auto first = number.empty() ? Result<double>(0.0) : widthOf(text, number);
                    const auto last = count.empty() ? Result<double>(0.0) : widthOf(small, count);
                    if (!first || !last) {
                        return std::unexpected(first ? last.error() : first.error());
                    }
                    const double before = number.empty() ? 0.0 : *first + icon * stackGapBefore;
                    const double after = count.empty() ? 0.0 : *last + icon * stackGapAfter;
                    const double bars = icon * stackBarLength;
                    const double start = -(before + bars + after) / 2.0;
                    const Point2d middle = at + primary * (v == VerticalJustification::Bottom ? size / 2.0
                                                           : v == VerticalJustification::Top  ? -size / 2.0
                                                                                              : 0.0);
                    if (!number.empty()) {
                        text.text = number;
                        text.justification = Justification{HorizontalJustification::Left, v};
                        if (auto drawn = this->text(legible(text, at + reading * start, reading, -primary), colour); !drawn) {
                            return drawn;
                        }
                    }
                    stackIcon(middle + reading * (start + before + bars / 2.0), reading, icon, colour);
                    if (count.empty()) {
                        return {};
                    }
                    small.text = count;
                    small.justification = Justification{HorizontalJustification::Left, VerticalJustification::Center};
                    const Point2d place = middle + reading * (start + before + bars + icon * stackGapAfter) - primary * (size * stackCountDrop);
                    return this->text(legible(std::move(small), place, reading, -primary), colour);
                };
                // A stack's icon beyond the end of its name, which `outward` is the way to.
                const auto nameStack = [&](const Point2d& at, HorizontalJustification h, VerticalJustification v, const Vector2d& outward) -> Result<void> {
                    const ItemStyle& kind = _styles.pinName;
                    const qicad::Text text = withFont(library.name ? library.name->text : qicad::Text{}, kind.strokeWidth);
                    const auto nameWidth = widthOf(text, name);
                    if (!nameWidth) {
                        return std::unexpected(nameWidth.error());
                    }
                    const double size = sizeOf(library.name);
                    const double icon = std::min(size, largestStackIcon);
                    const double reach = (h == HorizontalJustification::Center ? *nameWidth / 2.0 : *nameWidth) + icon * stackFromName;
                    const double up = v == VerticalJustification::Bottom ? size / 2.0 : v == VerticalJustification::Top ? -size / 2.0 : 0.0;
                    stackIcon(at + primary * up + outward * reach, reading, icon,
                              _styles.colour(library.name ? library.name->text.font.color : std::nullopt, kind));
                    return {};
                };
                // Beside the line: the renderer's default pen, 4 mil and the
                // offset ratio's share of 24 mil clear of its centreline,
                // centred along it.
                const auto clearance = [&](const std::optional<schematic::PinText>&, const ItemStyle&) {
                    return _settings.defaultPen + 4.0 * mil + std::round(24.0 * _settings.textOffsetRatio) * mil;
                };
                const Point2d middle = body + (anchor - body) / 2.0;
                const auto numberOn = [&](bool primarySide) {
                    const Point2d at = middle + primary * (clearance(library.number, _styles.pinNumber) * (primarySide ? 1.0 : -1.0));
                    const VerticalJustification v = primarySide ? VerticalJustification::Bottom : VerticalJustification::Top;
                    return numberIcon ? stackNumber(at, v) : setText(library.number, number, at, HorizontalJustification::Center, v, _styles.pinNumber);
                };
                if (offset > 0.0) {
                    // Inside: the name from the body end inward by the offset,
                    // the number on the primary side.
                    const HorizontalJustification h = (-e).dot(reading) > 0.0 ? HorizontalJustification::Left : HorizontalJustification::Right;
                    if (auto drawn = setText(library.name, name, body - e * offset, h, VerticalJustification::Center, _styles.pinName); !drawn) {
                        return drawn;
                    }
                    if (nameIcon) {
                        if (auto drawn = nameStack(body - e * offset, h, VerticalJustification::Center, -e); !drawn) {
                            return drawn;
                        }
                    }
                    return numberOn(true);
                }
                // Outside: the name on the primary side and the number on the
                // other; one alone takes the primary side.
                if (name.empty()) {
                    return numberOn(true);
                }
                const Point2d above = middle + primary * clearance(library.name, _styles.pinName);
                if (auto drawn = setText(library.name, name, above, HorizontalJustification::Center, VerticalJustification::Bottom, _styles.pinName); !drawn) {
                    return drawn;
                }
                if (nameIcon) {
                    if (auto drawn = nameStack(above, HorizontalJustification::Center, VerticalJustification::Bottom, e); !drawn) {
                        return drawn;
                    }
                }
                return numberOn(false);
            }

            /// What is drawn for the number of a pin with `contacts`: the first of them in
            /// natural order, unless it is `whole` or the icon alone.
            static std::string stackedNumber(schematic::PinNumberDisplay display, const std::string& whole, const std::vector<std::string>& contacts,
                                             const Environment& scope) {
                using Display = schematic::PinNumberDisplay;
                if (display == Display::All) {
                    return scope.shownText(whole);
                }
                if (display == Display::IconOnly) {
                    return {};
                }
                return scope.shownText(*std::ranges::min_element(contacts, [](const std::string& a, const std::string& b) {
                    const int order = naturalCompare(a, b, false);
                    return order != 0 ? order < 0 : a < b;
                }));
            }

            /// The icon of a stack of pins, `size` large: three bars, one above another,
            /// that run the way the text beside it is read.
            void stackIcon(const Point2d& centre, const Vector2d& reading, double size, const Color4f& colour) {
                const Vector2d down(-reading.y(), reading.x());
                const Vector2d half = reading * (roundedToUnits(size * stackBarLength) / 2.0);
                const Vector2d thick = down * (std::max(roundedToUnits(size * stackBarThickness), internalUnit) / 2.0);
                const double pitch = roundedToUnits(size * stackBarPitch);
                const Point2d middle(roundedToUnits(centre.x()), roundedToUnits(centre.y()));
                for (const double row : {-1.0, 0.0, 1.0}) {
                    const Point2d at = middle + down * (row * pitch);
                    fill(BRep2d{{polyline({at - half - thick, at + half - thick, at + half + thick, at - half + thick}, true)}}, colour);
                }
            }

            /// The box a DNP cross spans: `body` grown toward the rest of
            /// `whole` by the larger of 0.6 of its reach past `body` along an
            /// axis and 0.3 of the other's, each rounded to internal units.
            static geo::Box2d expandedCross(const geo::Box2d& body, const geo::Box2d& whole) {
                const double reachX = std::max({body.min().x() - whole.min().x(), whole.max().x() - body.max().x(), 0.0});
                const double reachY = std::max({body.min().y() - whole.min().y(), whole.max().y() - body.max().y(), 0.0});
                const double x = roundedToUnits(std::max(0.6 * reachX, 0.3 * reachY));
                const double y = roundedToUnits(std::max(0.6 * reachY, 0.3 * x));
                return geo::Box2d{body.min() - Vector2d(x, y), body.max() + Vector2d(x, y)};
            }

            /// The DNP mark: the diagonals of `box`, 18 mil wide.
            void cross(const geo::Box2d& box) {
                stroke(segment(box.min(), box.max()), dnpCrossWidth, _styles.dnp.color);
                stroke(segment(Point2d(box.min().x(), box.max().y()), Point2d(box.max().x(), box.min().y())), dnpCrossWidth, _styles.dnp.color);
            }

            std::optional<std::string> _variant;
            /// The status the sheets placing the page give its symbols.
            SheetStatus _sheetStatus;
            /// The pages, the one drawn, and the pages (in order, each once)
            /// holding a global label of each shown text.
            const std::vector<SchematicPage>* _pages = nullptr;
            std::size_t _pageIndex = 0;
            std::map<std::string, std::vector<std::size_t>> _globalPages;
            /// The page's wire and bus segments, which wires hop, and the
            /// radius they hop with (none when not positive).
            std::vector<Crossable> _crossables;
            /// The page's wires and pins, among which labels look for those
            /// under them.
            std::vector<ConnectedLine> _lines;
            double _hopOverRadius = 0.0;
            PageMarks* _marks = nullptr;
            /// The net each connectable item of the page is on, by its address,
            /// and each sheet pin's, by its sheet's address and index.
            std::map<const void*, const schematic::ConnectedNet*> _nets;
            std::map<std::pair<const void*, std::size_t>, const schematic::ConnectedNet*> _sheetPinNets;
            /// Local names (SheetConnections), by item and by sheet pin.
            std::map<const void*, std::string> _localNames;
            std::map<std::pair<const void*, std::size_t>, std::string> _sheetPinLocalNames;

            [[nodiscard]] std::string localName(const void* item) const {
                const auto found = _localNames.find(item);
                return found == _localNames.end() ? std::string() : found->second;
            }

            [[nodiscard]] std::string localName(const void* sheet, std::size_t pin) const {
                const auto found = _sheetPinLocalNames.find({sheet, pin});
                return found == _sheetPinLocalNames.end() ? std::string() : found->second;
            }
            /// The junctions touching a bus, by address.
            std::set<const void*> _busJunctions;
            /// Each DNP symbol's cross, to draw again over symbols it overlaps.
            std::map<const void*, geo::Box2d> _crosses;

            [[nodiscard]] const schematic::ConnectedNet* netOf(const void* item) const {
                const auto found = _nets.find(item);
                return found == _nets.end() ? nullptr : found->second;
            }

            [[nodiscard]] const schematic::ConnectedNet* sheetPinNet(const void* sheet, std::size_t pin) const {
                const auto found = _sheetPinNets.find({sheet, pin});
                return found == _sheetPinNets.end() ? nullptr : found->second;
            }

        private:
            const SchematicStyles& _styles;
            const Environment& _environment;
            ImageSet& _images;
            std::vector<DrawnPage::Operation> _out;
            std::optional<Color4f> _current;
            /// Whether text drawn gets searchable lines (not when drawn again).
            bool _searchable = true;
            /// Whether colours are dimmed, as for a DNP item, and the colour
            /// they are mixed with.
            bool _dimmed = false;
            Color4f _dimInto;
            DrawingSettings _settings;
            /// The face text naming none is set in; empty for the default font.
            std::string _face;

            /// `text` in the stylesheet's face when it names none of its own.
            qicad::Text inFace(qicad::Text text) const {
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

    geo::Box2d PageMarks::extentOf(const schematic::SymbolInstanceItem& symbol) const {
        const auto found = symbolExtents.find(&symbol);
        const Point2d at = symbol.position().position;
        return found != symbolExtents.end() ? found->second : geo::Box2d{at, at};
    }

    geo::Box2d PageMarks::extentOf(const schematic::SheetItem& sheet) const {
        const auto found = sheetExtents.find(&sheet);
        const Point2d at = sheet.position().position;
        return found != sheetExtents.end() ? found->second : geo::Box2d{at, at + sheet.size};
    }

    std::vector<ConnectedLine> connectedLines(const schematic::Item& item, std::size_t index, const Schematic& document, std::string_view sheetPath) {
        std::vector<ConnectedLine> out;
        if (const auto* wire = qicad::getIf<schematic::WireItem>(&item)) {
            for (const Crossable& segment : crossables(std::span(&item, 1))) {
                out.push_back({segment.start, segment.end, index, wire});
            }
        } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
            const auto resolved = resolveSymbol(document, *symbol, sheetPath);
            if (!resolved) {
                return out;
            }
            for (const auto& pin : resolved->pins) {
                if (pin.library == nullptr || pin.library->hide.value_or(false) || !pin.library->at) {
                    continue;
                }
                const auto& at = *pin.library->at;
                const double angle = at.angle.degrees() * std::numbers::pi / 180.0;
                const Vector2d along = Vector2d(std::cos(angle), std::sin(angle)) * pin.library->length.value_or(defaultPinLength);
                if (along.magnitude() > 0.0) {
                    out.push_back({geo::transformPoint(resolved->matrix, at.position), geo::transformPoint(resolved->matrix, at.position + along), index, nullptr});
                }
            }
        }
        return out;
    }

    std::vector<ConnectedLine> connectedLines(const Schematic& document, std::string_view sheetPath) {
        std::vector<ConnectedLine> out;
        const auto& items = document.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            out.append_range(connectedLines(items[i], i, document, sheetPath));
        }
        return out;
    }

    std::vector<ConnectedLine> linesUnderLabel(const std::vector<ConnectedLine>& lines, const schematic::TextItem& label) {
        std::vector<ConnectedLine> out;
        if (label.kind == schematic::TextKind::Text || label.kind == schematic::TextKind::DirectiveLabel) {
            return out;
        }
        const Point2d at = label.position().position;
        const Vector2d direction = pageDirection(label.position().angle.degrees());
        // Whether the line passes through the anchor and on, the way the text reads from it.
        std::ranges::copy_if(lines, std::back_inserter(out), [&](const ConnectedLine& line) {
            constexpr double reach = internalUnit;
            const auto off = [&](const Point2d& p) { return std::abs((p - at).x() * direction.y() - (p - at).y() * direction.x()); };
            const auto along = [&](const Point2d& p) { return (p - at).x() * direction.x() + (p - at).y() * direction.y(); };
            const double a = along(line.start), b = along(line.end);
            return off(line.start) <= reach && off(line.end) <= reach && std::min(a, b) <= reach && std::max(a, b) > reach;
        });
        return out;
    }

    bool wiresHop(const Environment& environment) {
        return environment.stylesheet->schematic.drawing.hopOvers && hopOverRadius(environment.project) > 0.0;
    }

    std::vector<Point2d> wireHops(const schematic::WireItem& wire, const std::vector<schematic::Item>& others) {
        std::vector<Point2d> out;
        if (!std::ranges::all_of(wire.points, [](const auto& e) { return std::holds_alternative<Point2d>(e); })) {
            return out;
        }
        const std::vector<Crossable> crossed = crossables(others);
        for (std::size_t i = 0; i + 1 < wire.points.size(); ++i) {
            const auto points = hopPoints({std::get<Point2d>(wire.points[i]), std::get<Point2d>(wire.points[i + 1])}, crossed);
            out.insert(out.end(), points.begin(), points.end());
        }
        return out;
    }

    RuleAreaReach ruleAreaReach(const Schematic& document, const PageMarks& marks) {
        RuleAreaReach out;
        for (const auto& item : document.items()) {
            const auto* area = qicad::getIf<schematic::RuleAreaItem>(&item);
            if (!area || !givesFlags(*area)) {
                continue;
            }
            const RuleAreaOutline outline = ruleAreaOutline(area->boundary.shape);
            if (outline.points.size() < 3) {
                continue;
            }
            for (const auto& other : document.items()) {
                if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&other); symbol && outline.touches(marks.extentOf(*symbol))) {
                    out.symbols[symbol].push_back(area);
                } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&other); sheet && outline.touches(marks.extentOf(*sheet))) {
                    out.sheets[sheet].push_back(area);
                }
            }
        }
        return out;
    }

    Result<std::vector<DrawnPage::Operation>> drawSchematicItems(const std::vector<SchematicPage>& pages, std::size_t index, const Environment& environment,
                                                                 ImageSet& images, PageMarks* marks, const schematic::Connectivity* connectivity,
                                                                 const std::set<std::size_t>* only) {
        const SchematicPage& page = pages[index];
        const Schematic& document = *page.document;
        const SchematicStyles& styles = environment.stylesheet->schematic;
        Environment scope = inSheetScope(environment, pages, index);
        scope.connectivity = connectivity;
        Painter painter(styles, scope, images);
        painter._variant = styles.drawing.variant ? styles.drawing.variant : environment.variant;
        painter._sheetStatus = effectiveStatus(pages, index, environment, painter._variant);
        painter._pages = &pages;
        painter._pageIndex = index;
        const auto isLabel = [](const schematic::TextItem* text) { return text != nullptr && text->kind != schematic::TextKind::Text; };
        for (std::size_t i = 0; i < document.items().size(); ++i) {
            // Not for a page, or for items, without labels.
            if ((!only || only->contains(i)) && isLabel(qicad::getIf<schematic::TextItem>(&document.items()[i]))) {
                painter._lines = connectedLines(document, page.sheet.path);
                break;
            }
        }
        painter._globalPages = globalLabelPages(pages, environment);
        const std::size_t firstSymbol = marks ? marks->symbols.size() : 0;
        const std::size_t firstLabel = marks ? marks->labels.size() : 0;
        const std::size_t firstPin = marks ? marks->pins.size() : 0;
        painter._marks = marks;
        if (const schematic::SheetConnections* connections = connectivity ? connectivity->sheet(page.sheet.path) : nullptr) {
            const auto& items = document.items();
            for (const auto& [item, net] : connections->items) {
                if (item < items.size()) {
                    std::visit(
                        [&](const auto& held) {
                            if constexpr (requires { held.get(); }) {
                                painter._nets[held.get()] = &connectivity->nets[net];
                            }
                        },
                        items[item]);
                }
            }
            for (const std::size_t item : connections->busJunctions) {
                if (const auto* junction = item < items.size() ? qicad::getIf<schematic::JunctionItem>(&items[item]) : nullptr) {
                    painter._busJunctions.insert(junction);
                }
            }
            for (const auto& [where, net] : connections->sheetPins) {
                if (const auto* sheet = where.first < items.size() ? qicad::getIf<schematic::SheetItem>(&items[where.first]) : nullptr) {
                    painter._sheetPinNets[{sheet, where.second}] = &connectivity->nets[net];
                }
            }
            for (const auto& [item, local] : connections->itemLocalNames) {
                if (item < items.size()) {
                    std::visit(
                        [&](const auto& held) {
                            if constexpr (requires { held.get(); }) {
                                painter._localNames[held.get()] = local;
                            }
                        },
                        items[item]);
                }
            }
            for (const auto& [where, local] : connections->sheetPinLocalNames) {
                if (const auto* sheet = where.first < items.size() ? qicad::getIf<schematic::SheetItem>(&items[where.first]) : nullptr) {
                    painter._sheetPinLocalNames[{sheet, where.second}] = local;
                }
            }
        }
        if (wiresHop(environment)) {
            painter._hopOverRadius = hopOverRadius(environment.project);
            painter._crossables = crossables(document.items());
        }
        const std::string_view sheetPath = page.sheet.path;

        // Which item each operation draws, when marks are kept.
        std::vector<std::size_t> operationItems;
        const auto attribute = [&](std::size_t item) {
            if (marks) {
                operationItems.resize(painter.operationCount(), item);
            }
        };
        const auto each = [&](auto&& draw) -> Result<void> {
            const auto& items = document.items();
            for (std::size_t index = 0; index < items.size(); ++index) {
                if (only && !only->contains(index)) {
                    continue;
                }
                attribute(PageMarks::noItem);
                auto drawn = draw(items[index]);
                attribute(index);
                if (!drawn) {
                    return drawn;
                }
            }
            return {};
        };
        // Where this page's operations start among the marks'.
        const std::size_t firstOperation = marks ? marks->operationItems.size() : 0;
        using namespace schematic;

        // Images under everything; then a background pass and a foreground
        // pass, each in the order sheets, symbols, directive labels, rule
        // areas, hierarchical, global and local labels, tables, wires, buses
        // and graphic lines, bus entries, no-connect flags, hierarchical,
        // global and local labels standing on wires (down the page), text boxes, free
        // text and other graphic shapes.  Symbols overlapping another have
        // their pins and fields drawn again after the passes, and junctions
        // come last.
        const auto drawn = [&]() -> Result<void> {
            if (auto r = each([&](const schematic::Item& item) -> Result<void> {
                    if (const auto* image = getIf<ImageItem>(&item)) {
                        return painter.image(*image);
                    }
                    return {};
                });
                !r) {
                return r;
            }
            using Pass = Painter::Pass;
            // A graphic line: a lone straight segment, drawn with the wires.
            const auto isLine = [](const ShapeItem& shape) {
                const auto* brep = std::get_if<BRep2d>(&shape.shape);
                return brep != nullptr && brep->loops.size() == 1 && brep->loops.front().edges.size() == 1 &&
                       std::holds_alternative<geo::Line2d>(brep->loops.front().edges.front());
            };
            const auto pass = [&](Pass which, std::vector<std::pair<const SymbolInstanceItem*, geo::Box2d>>* extents) -> Result<void> {
                const bool fore = which == Pass::Foreground;
                const auto step = [&](auto&& draw) { return each(draw); };
                if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* sheet = getIf<SheetItem>(&item)) {
                            if (!fore) {
                                painter.sheetBackground(*sheet);
                                return {};
                            }
                            return painter.sheet(*sheet, sheetPath);
                        }
                        return {};
                    });
                    !r) {
                    return r;
                }
                if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* symbol = getIf<SymbolInstanceItem>(&item)) {
                            if (!fore) {
                                return painter.symbolBackground(document, *symbol, sheetPath);
                            }
                            auto extent = painter.symbol(document, *symbol, sheetPath);
                            if (!extent) {
                                return std::unexpected(extent.error());
                            }
                            if (*extent) {
                                extents->emplace_back(symbol, **extent);
                            }
                        }
                        return {};
                    });
                    !r) {
                    return r;
                }
                if (marks) {
                    (fore ? marks->symbolsEnd : marks->symbolBackgroundsEnd) = firstOperation + painter.operationCount();
                }
                for (const TextKind kind : {TextKind::DirectiveLabel, TextKind::Text, TextKind::HierarchicalLabel, TextKind::GlobalLabel, TextKind::Label}) {
                    if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                            if (kind == TextKind::Text) {
                                // Rule areas come between directive and hierarchical labels.
                                if (const auto* area = getIf<RuleAreaItem>(&item)) {
                                    painter.ruleArea(*area, which);
                                }
                                return {};
                            }
                            if (const auto* text = getIf<TextItem>(&item); fore && text != nullptr && text->kind == kind && !painter.widthUnder(*text)) {
                                return painter.label(*text);
                            }
                            return {};
                        });
                        !r) {
                        return r;
                    }
                }
                if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* table = getIf<TableItem>(&item)) {
                            return painter.table(*table, which);
                        }
                        return {};
                    });
                    !r) {
                    return r;
                }
                static_cast<void>(step([&](const schematic::Item& item) -> Result<void> {
                    if (const auto* wire = getIf<WireItem>(&item); fore && wire != nullptr) {
                        painter.wire(*wire);
                    } else if (const auto* shape = getIf<ShapeItem>(&item); shape != nullptr && isLine(*shape)) {
                        painter.shape(*shape, Matrix3x3d::identity(), styles.notes, styles.notes.strokeWidth, 1.0, which);
                    }
                    return {};
                }));
                if (fore) {
                    static_cast<void>(step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* entry = getIf<BusEntryItem>(&item)) {
                            painter.busEntry(*entry);
                        }
                        return {};
                    }));
                    static_cast<void>(step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* flag = getIf<NoConnectItem>(&item)) {
                            painter.noConnect(*flag);
                        }
                        return {};
                    }));
                    // Labels standing on wires, over the wires above them: down
                    // the page, so that the lower of two that overlap is on top.
                    std::vector<std::pair<double, std::size_t>> standing;
                    const auto& items = document.items();
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        const auto* text = getIf<TextItem>(&items[i]);
                        if (text != nullptr && (!only || only->contains(i)) && painter.widthUnder(*text)) {
                            standing.emplace_back(text->position().position.y(), i);
                        }
                    }
                    std::ranges::sort(standing);
                    for (const auto& [y, i] : standing) {
                        attribute(PageMarks::noItem);
                        auto r = painter.label(*getIf<TextItem>(&items[i]));
                        attribute(i);
                        if (!r) {
                            return r;
                        }
                    }
                }
                if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* box = getIf<TextBoxItem>(&item)) {
                            return painter.textBox(*box, Matrix3x3d::identity(), styles.notes, styles.notes.strokeWidth, scope, which);
                        }
                        return {};
                    });
                    !r) {
                    return r;
                }
                if (auto r = step([&](const schematic::Item& item) -> Result<void> {
                        if (const auto* text = getIf<TextItem>(&item); fore && text != nullptr && text->kind == TextKind::Text) {
                            return painter.freeText(*text);
                        }
                        return {};
                    });
                    !r) {
                    return r;
                }
                static_cast<void>(step([&](const schematic::Item& item) -> Result<void> {
                    if (const auto* shape = getIf<ShapeItem>(&item); shape != nullptr && !isLine(*shape)) {
                        painter.shape(*shape, Matrix3x3d::identity(), styles.notes, styles.notes.strokeWidth, 1.0, which);
                    }
                    return {};
                }));
                return {};
            };
            std::vector<std::pair<const SymbolInstanceItem*, geo::Box2d>> extents;
            if (auto r = pass(Pass::Background, nullptr); !r) {
                return r;
            }
            if (auto r = pass(Pass::Foreground, &extents); !r) {
                return r;
            }
            // Pins and fields of overlapping symbols, over the others.
            const auto overlaps = [](const geo::Box2d& a, const geo::Box2d& b) {
                return a.min().x() < b.max().x() && b.min().x() < a.max().x() && a.min().y() < b.max().y() && b.min().y() < a.max().y();
            };
            for (std::size_t i = 0; i < extents.size(); ++i) {
                for (std::size_t j = 0; j < extents.size(); ++j) {
                    if (i != j && overlaps(extents[i].second, extents[j].second)) {
                        attribute(PageMarks::noItem);
                        auto r = painter.symbolOverlay(document, *extents[i].first, sheetPath);
                        if (marks) {
                            const auto& items = document.items();
                            const auto found = std::ranges::find_if(items, [&](const schematic::Item& item) {
                                return getIf<SymbolInstanceItem>(&item) == extents[i].first;
                            });
                            attribute(found == items.end() ? PageMarks::noItem : static_cast<std::size_t>(found - items.begin()));
                        }
                        if (!r) {
                            return r;
                        }
                        break;
                    }
                }
            }
            if (marks) {
                marks->symbolOverlaysEnd = firstOperation + painter.operationCount();
                std::map<const SymbolInstanceItem*, std::size_t> indices;
                for (std::size_t i = 0; i < document.items().size(); ++i) {
                    if (const auto* symbol = getIf<SymbolInstanceItem>(&document.items()[i])) {
                        indices.emplace(symbol, i);
                    }
                }
                for (const auto& [symbol, box] : extents) {
                    marks->symbolBoxes.emplace_back(indices.at(symbol), box);
                }
            }
            static_cast<void>(each([&](const schematic::Item& item) -> Result<void> {
                if (const auto* junction = getIf<JunctionItem>(&item)) {
                    painter.junction(*junction);
                }
                return {};
            }));
            return {};
        }();
        if (!drawn) {
            return std::unexpected(drawn.error());
        }

        attribute(PageMarks::noItem);
        std::vector<DrawnPage::Operation> out = painter.take();
        if (marks) {
            marks->operationItems.insert(marks->operationItems.end(), operationItems.begin(), operationItems.end());
        }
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

        /// The links drawSchematic() documents: a hierarchical label to the
        /// page placing its page, and a sheet pin to the page its sheet
        /// places.
        void linkLabels(const std::vector<SchematicPage>& pages, const std::vector<PageMarks>& marks, Drawing& drawing) {
            for (std::size_t page = 0; page < pages.size(); ++page) {
                if (const auto parent = pages[page].parent) {
                    for (const auto& label : marks[page].labels) {
                        if (label.kind == schematic::TextKind::HierarchicalLabel) {
                            drawing.pages[page].annotations.push_back(DrawnPage::PageLink{label.box, pages[*parent].sheet.path});
                        }
                    }
                }
                for (const auto& pin : marks[page].pins) {
                    for (std::size_t child = 0; child < pages.size(); ++child) {
                        if (pages[child].parent == page && pages[child].placing == pin.sheet) {
                            drawing.pages[page].annotations.push_back(DrawnPage::PageLink{pin.box, pages[child].sheet.path});
                            break;
                        }
                    }
                }
            }
        }

    }  // namespace

    Result<std::optional<worksheet::Content>> schematicWorksheet(const Environment& environment) {
        if (!environment.stylesheet->schematic.drawing.worksheet) {
            return std::nullopt;
        }
        const project::SchematicSettings* settings = environment.project && environment.project->schematicSettings() ? &*environment.project->schematicSettings() : nullptr;
        if (settings && settings->pageLayoutDescriptionFile && !settings->pageLayoutDescriptionFile->empty()) {
            const std::string& file = *settings->pageLayoutDescriptionFile;
            if (std::filesystem::path(file).filename() == "empty.kicad_wks") {
                return std::nullopt;
            }
            if (auto loaded = environment.loadWorksheet(file)) {
                return loaded->content();
            } else if (loaded.error().code != ErrorCode::IoError) {
                return std::unexpected(loaded.error());
            }
        }
        return environment.stylesheet->worksheet;
    }

    Environment worksheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index) {
        const Generator& generator = Generator::currentLibQiCad;
        return inSheetScope(environment, pages, index)
            .withTextScope(StringMap{{"PAPER", paperName(pages[index].document->pageSetup())},
                                     {"KICAD_VERSION", generator.name + (generator.version ? " " + *generator.version : "")}});
    }

    Result<Drawing> drawSchematic(const Schematic& root, const Environment& environment, const schematic::Connectivity* connectivity,
                                  std::vector<PageMarks>* marks) {
        std::optional<Error> unread;
        const std::vector<SchematicPage> pages = schematicPages(root, environment, [&](const std::string&, const Error& error) {
            if (!unread) {
                unread = error;
            }
        });
        if (unread) {
            return std::unexpected(*unread);
        }
        std::optional<schematic::Connectivity> derived;
        if (!connectivity) {
            auto made = schematicConnectivity(pages, environment);
            if (!made) {
                return std::unexpected(made.error());
            }
            derived = std::move(*made);
            connectivity = &*derived;
        }

        constexpr double pointsPerMillimetre = 72.0 / 25.4;
        Drawing drawing;
        drawing.background = environment.stylesheet->schematic.background.color;
        ImageSet images;
        const Matrix3x3d& transform = environment.stylesheet->schematic.drawing.transform;
        std::vector<Drawing::OutlineEntry> entries(pages.size());
        std::vector<PageMarks> allMarks(pages.size());

        auto sheet = schematicWorksheet(environment);
        if (!sheet) {
            return std::unexpected(sheet.error());
        }
        std::optional<WorksheetPainter> worksheetPainter;
        if (*sheet) {
            worksheetPainter.emplace(**sheet, environment.stylesheet->schematic.worksheetLines, environment, images);
        }
        const std::vector<std::size_t> places = pageNumberPlaces(pages);
        for (std::size_t index = 0; index < pages.size(); ++index) {
            const SchematicPage& page = pages[index];
            auto paper = paperSize(page.document->pageSetup());
            if (!paper) {
                return std::unexpected(paper.error());
            }
            PageMarks& pageMarks = allMarks[index];
            auto operations = drawSchematicItems(pages, index, environment, images, &pageMarks, connectivity);
            if (!operations) {
                return std::unexpected(operations.error());
            }
            DrawnPage drawn;
            if (worksheetPainter) {
                const Environment pageScope = worksheetScope(environment, pages, index);
                auto lines = worksheetPainter->draw(WorksheetPage{
                    *paper, static_cast<std::int64_t>(places[index]) + 1, [&](std::string_view text) { return pageScope.shownText(std::string(text)); },
                    drawingSettings(environment.project).defaultPen});
                if (!lines) {
                    return std::unexpected(lines.error());
                }
                drawn.operations = std::move(*lines);
            }
            drawn.width = paper->x() * pointsPerMillimetre;
            drawn.height = paper->y() * pointsPerMillimetre;
            drawn.mapping = PageMapping{pointsPerMillimetre, Vector2d(0.0), drawn.height};
            drawn.name = page.sheet.path;
            drawn.title = page.sheetPath;
            std::move(operations->begin(), operations->end(), std::back_inserter(drawn.operations));
            drawing.pages.push_back(std::move(drawn));

            // The sheet symbol placing this page leads to it.
            Drawing::OutlineEntry& entry = entries[index];
            entry.page = index;
            if (page.placing && page.parent) {
                const Point2d at = page.placing->position().position;
                drawing.pages[*page.parent].annotations.push_back(DrawnPage::PageLink{transformedBox(geo::Box2d{at, at + page.placing->size}, transform), page.sheet.path});
            }
            // `SHEETNAME (Page PAGE)`, or `Page PAGE` without a name; that of
            // the only top-level sheet, which has none, is `Root`.
            const std::string sheetName = page.sheet.name.value_or(page.parent ? "" : "Root");
            const std::string pageTitle = "Page " + page.sheet.page.value_or("");
            entry.title = sheetName.empty() ? pageTitle : sheetName + " (" + pageTitle + ")";
            // Its hierarchical labels, then its symbols, each group sorted
            // by title and leading to the page; each entry to its object.
            const auto group = [&](std::string title, std::vector<Drawing::OutlineEntry> members) {
                if (members.empty()) {
                    return;
                }
                std::ranges::stable_sort(members, {}, &Drawing::OutlineEntry::title);
                entry.children.push_back({std::move(title), index, std::nullopt, std::move(members)});
            };
            std::vector<Drawing::OutlineEntry> labels;
            for (const auto& mark : pageMarks.labels) {
                if (mark.kind == schematic::TextKind::HierarchicalLabel) {
                    labels.push_back({mark.text, index, mark.box, {}});
                }
            }
            group("Hierarchical Labels", std::move(labels));
            std::vector<Drawing::OutlineEntry> symbols;
            for (const auto& mark : pageMarks.symbols) {
                symbols.push_back({mark.reference, index, mark.box, {}});
            }
            group("Symbols", std::move(symbols));
        }
        linkLabels(pages, allMarks, drawing);
        if (marks) {
            *marks = std::move(allMarks);
        }

        // Nest each page under its parent, after the parent's groups;
        // children come after their parents, so the deepest go first.
        std::vector<std::size_t> groups(pages.size());
        for (std::size_t index = 0; index < pages.size(); ++index) {
            groups[index] = entries[index].children.size();
        }
        for (std::size_t index = pages.size(); index-- > 1;) {
            if (const auto parent = pages[index].parent) {
                auto& siblings = entries[*parent].children;
                // Backwards, each inserted first after the groups, leaves them in order.
                siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(groups[*parent]), std::move(entries[index]));
            }
        }
        for (std::size_t index = 0; index < pages.size(); ++index) {
            if (!pages[index].parent) {
                drawing.outline.push_back(std::move(entries[index]));
            }
        }
        drawing.images = images.take();
        return drawing;
    }

    Result<std::vector<Font>> schematicFonts(const Environment& environment) {
        std::vector<Font> fonts;
        // What a font is drawn in, and nothing else (its colour, say), each once.
        const auto add = [&](const Font& font) {
            Font drawnIn;
            drawnIn.face = font.face;
            drawnIn.height = font.height;
            drawnIn.width = font.width;
            drawnIn.thickness = font.thickness;
            drawnIn.bold = font.bold;
            drawnIn.italic = font.italic;
            if (!drawnIn.height && !drawnIn.width) {
                drawnIn.height = drawnIn.width = 1.27;  // KiCad's default text size.
            }
            if (std::ranges::find(fonts, drawnIn) == fonts.end()) {
                fonts.push_back(std::move(drawnIn));
            }
        };

        if (const std::string& face = environment.stylesheet->schematic.drawing.font; !face.empty()) {
            Font font;
            font.face = face;
            add(font);
        }

        auto sheet = schematicWorksheet(environment);
        if (!sheet) {
            return std::unexpected(sheet.error());
        }
        if (*sheet) {
            const double minimumPen = drawingSettings(environment.project).defaultPen;
            for (const auto& item : (*sheet)->items) {
                if (const auto* text = std::get_if<worksheet::TextItemPtr>(&item)) {
                    add(worksheetTextFont(**text, (*sheet)->setup, minimumPen));
                }
            }
        }

        if (environment.schematic) {
            // Text naming no face is set in the stylesheet's, added above.
            const auto addOwn = [&](const qicad::Text& text) {
                if (!text.font.face.value_or("").empty()) {
                    add(text.font);
                }
            };
            const auto addFields = [&](const std::vector<schematic::Property>& properties) {
                for (const auto& property : properties) {
                    addOwn(property.text);
                }
            };
            environment.schematic->forEachSheet(environment, [&](const Schematic& document, const SchematicSheet&) {
                for (const auto& item : document.items()) {
                    if (const auto* text = std::get_if<schematic::TextItemPtr>(&item)) {
                        addOwn((*text)->text);
                        addFields((*text)->properties);
                    } else if (const auto* box = std::get_if<schematic::TextBoxItemPtr>(&item)) {
                        addOwn((*box)->text);
                    } else if (const auto* table = std::get_if<schematic::TableItemPtr>(&item)) {
                        for (const auto& cell : (*table)->cells) {
                            addOwn(cell.text);
                        }
                    } else if (const auto* symbol = std::get_if<schematic::SymbolInstanceItemPtr>(&item)) {
                        addFields((*symbol)->properties);
                    } else if (const auto* placed = std::get_if<schematic::SheetItemPtr>(&item)) {
                        addFields((*placed)->properties);
                        for (const auto& pin : (*placed)->pins) {
                            addOwn(pin.text);
                        }
                    }
                }
            });
        }
        return fonts;
    }

}  // namespace qicad::detail
