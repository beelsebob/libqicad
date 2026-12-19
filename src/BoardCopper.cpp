/// @file
/// The copper board items put on each copper layer.
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Barcodes.hpp"
#include "Detail/BoardSpace.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DataMatrix.hpp"
#include "Detail/DimensionText.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/FramedText.hpp"
#include "Detail/Layers.hpp"
#include "Detail/Pads.hpp"
#include "Detail/QrCode.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/OrientedBox.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace {

        using geo::BRep2d;
        using geo::Box2d;

        /// How far apart a loop's ends may be and still count as joined.
        constexpr double joinTolerance = 1e-9;

        using detail::fillTolerance;

        template <class T>
        concept HasNet = requires(const T& item) {
            { item.net } -> std::convertible_to<const std::optional<NetName>&>;
        };

        /// `(dashed_line_dash_ratio R)` and `(dashed_line_gap_ratio R)` of
        /// the board's plot settings, which shape its dashed strokes.
        struct DashRatios {
            double dash = 12.0;
            double gap = 3.0;
        };

        /// The dash ratios of `setup`'s `pcbplotparams`, each defaulted where
        /// it is absent or not a number.
        DashRatios dashRatios(const std::optional<board::Setup>& setup) {
            DashRatios out;
            if (!setup) {
                return out;
            }
            for (const auto& kept : setup->extra) {
                // Only kept forms can be the settings; looked at in place,
                // since a variant's node is a copy.
                const auto* form = std::get_if<Unrecognized>(&kept);
                if (!form || form->name() != "pcbplotparams") {
                    continue;
                }
                const auto& node = detail::nodeOf(*form);
                if (!node.isList() || node.list().head != "pcbplotparams") {
                    continue;
                }
                for (const auto& n : node.list().args) {
                    if (!n.isList() || n.list().args.size() != 1 || !n.list().args[0].isAtom()) {
                        continue;
                    }
                    const std::string& text = n.list().args[0].atom().value;
                    if (!sexpr::isNumber(text)) {
                        continue;
                    }
                    if (n.list().head == "dashed_line_dash_ratio") {
                        out.dash = std::strtod(text.c_str(), nullptr);
                    } else if (n.list().head == "dashed_line_gap_ratio") {
                        out.gap = std::strtod(text.c_str(), nullptr);
                    }
                }
            }
            return out;
        }

        /// What a footprint supplies to text in it (see footprintValues()),
        /// worked out the first time text in it is shown: most footprints
        /// show none on copper, and working it out looks up every pad's net
        /// class.
        struct LazyFootprintValues {
            const board::FootprintInstanceItem& footprint;
            const Board& board;
            const Environment& environment;
            std::shared_ptr<const detail::FootprintValues> values;

            const std::shared_ptr<const detail::FootprintValues>& get() {
                if (!values) {
                    values = std::make_shared<const detail::FootprintValues>(detail::footprintValues(footprint, board, environment));
                }
                return values;
            }
        };

        /// The copper layer copper is asked for, and the board's copper layers
        /// in stack order.  `frame` places the item asked about on the board
        /// (a footprint's placement for its items), and `widthScale` scales
        /// its graphics' stroke widths (a footprint's mean scale).
        struct CopperLayer {
            const std::string& name;
            const std::vector<std::string>& stack;
            const Environment& environment;
            DashRatios dashRatios;
            Matrix3x3d frame = Matrix3x3d::identity();
            double widthScale = 1.0;
            /// The placement of the footprint the item is in, if any.
            std::optional<geo::SimilarityTransform> footprint;
            /// The board whose text variables text is drawn with; null draws
            /// text as stored.
            const Board* board = nullptr;
            /// What the footprint the item is in supplies to its text, if
            /// it is in one, shared by the footprint's items.
            std::shared_ptr<LazyFootprintValues> values;
            /// Where the lines of the text drawn are gathered, in board
            /// coordinates, when anything wants them: for drawings, to make
            /// the text searchable.
            std::vector<detail::TextLine>* lines = nullptr;

            /// Whether the item is in a footprint scaled other than evenly by 1.
            [[nodiscard]] bool scaled() const { return footprint && footprint->scale != Vector2d{1.0, 1.0}; }

            [[nodiscard]] bool outer() const { return copper() && (name == stack.front() || name == stack.back()); }

            /// Whether this is one of the board's copper layers.
            [[nodiscard]] bool copper() const { return std::ranges::find(stack, name) != stack.end(); }
        };

        using detail::boardPlacement;
        using detail::boxOnBoard;
        using detail::footprintPlacement;
        using detail::nanometres;
        using detail::scaledDrillSize;
        using detail::scaledText;

        /// `layer` for the items of `footprint`, drawn as footprintPlacement() says.
        CopperLayer inFootprint(const CopperLayer& layer, const board::FootprintInstanceItem& footprint) {
            const geo::SimilarityTransform placement = footprintPlacement(footprint);
            CopperLayer out = layer;
            out.frame = placement.matrix();
            out.widthScale = (placement.scale.x() + placement.scale.y()) / 2.0;
            out.footprint = placement;
            if (layer.board) {
                out.values = std::make_shared<LazyFootprintValues>(LazyFootprintValues{footprint, *layer.board, layer.environment, nullptr});
            }
            return out;
        }

        /// `text` as drawn on `layer`: its text variables expanded with
        /// `local` first, then the footprint's (see footprintValues(), its
        /// properties as `PROPERTY.NAME`, `NAME` matched without regard to
        /// case and with spaces for its underscores), then as
        /// Board::expandTextVariables does.  The stored text is not changed.
        std::string shownText(const std::string& text, const CopperLayer& layer, const StringMap& local) {
            if (!layer.board || text.find('{') == std::string::npos) {
                return text;
            }
            Environment environment = layer.values ? detail::inFootprintScope(layer.environment, layer.values->get(), local) : layer.environment.withTextScope(local);
            environment.board = layer.board;
            return environment.shownText(text);
        }

        /// `text` as shownText() shows it, `LAYER` the layer's name: the
        /// local value of text, fields, text boxes, barcodes and dimensions,
        /// which are drawn only on their own layers.
        std::string shownText(const std::string& text, const CopperLayer& layer) { return shownText(text, layer, StringMap{{"LAYER", layer.name}}); }

        /// `text` with shownText() in place of its string.
        qicad::Text shown(qicad::Text text, const CopperLayer& layer) {
            text.text = shownText(text.text, layer);
            return text;
        }

        /// `layer` drawing text as stored, for text already shown.
        CopperLayer shownLayer(const CopperLayer& layer) {
            CopperLayer out = layer;
            out.board = nullptr;
            return out;
        }

        /// `shape` with each loop that does not end where it starts closed by
        /// a line back to its start, and loops with no edges dropped.
        BRep2d closedLoops(BRep2d shape) {
            std::erase_if(shape.loops, [](const BRep2d::Loop& loop) { return loop.edges.empty(); });
            for (auto& loop : shape.loops) {
                if (!loop.closed(joinTolerance)) {
                    loop.edges.emplace_back(geo::Line2d{BRep2d::endPoint(loop.edges.back()), BRep2d::startPoint(loop.edges.front())});
                }
            }
            return shape;
        }

        /// `shape` with each run of lines that ends within `tolerance` of
        /// where it starts folded into the line before it (or after it, at a
        /// loop's start), so no line is left that short.  Other edges are
        /// kept as they are.
        BRep2d withoutJogs(BRep2d shape, double tolerance) {
            for (auto& loop : shape.loops) {
                std::vector<BRep2d::Edge> edges;
                for (const auto& edge : loop.edges) {
                    const auto* line = std::get_if<geo::Line2d>(&edge);
                    auto* last = edges.empty() ? nullptr : std::get_if<geo::Line2d>(&edges.back());
                    if (line != nullptr && last != nullptr && (line->end - last->start).magnitude() > tolerance &&
                        ((last->end - last->start).magnitude() <= tolerance || (line->end - line->start).magnitude() <= tolerance)) {
                        last->end = line->end;
                    } else {
                        edges.push_back(edge);
                    }
                }
                // A short line left at the start goes into the line after it.
                while (edges.size() > 1) {
                    auto* first = std::get_if<geo::Line2d>(&edges.front());
                    auto* second = std::get_if<geo::Line2d>(&edges[1]);
                    if (first == nullptr || second == nullptr || (first->end - first->start).magnitude() > tolerance) {
                        break;
                    }
                    second->start = first->start;
                    edges.erase(edges.begin());
                }
                loop.edges = std::move(edges);
            }
            return shape;
        }

        /// The closed loop through `corners`, leaving out sides of no length.
        BRep2d polygon(const std::vector<Point2d>& corners) {
            BRep2d::Loop loop;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const Point2d& from = corners[i];
                const Point2d& to = corners[(i + 1) % corners.size()];
                if ((to - from).magnitude() > joinTolerance) {
                    loop.edges.emplace_back(geo::Line2d{from, to});
                }
            }
            return loop.edges.empty() ? BRep2d{} : BRep2d{{std::move(loop)}};
        }

        /// `shape` moved by `matrix`.  Where the matrix keeps circles round
        /// (moving, turning, mirroring and scaling evenly), circular arcs stay
        /// circular arcs; otherwise they become elliptical arcs, as
        /// BRep::transform() leaves them.
        BRep2d placed(BRep2d shape, const Matrix3x3d& matrix) {
            const Vector2d a = geo::transformDirection(matrix, Vector2d{1.0, 0.0});
            const Vector2d b = geo::transformDirection(matrix, Vector2d{0.0, 1.0});
            const double scale = a.magnitude();
            const double tolerance = 1e-12 * std::max(scale * scale, 1.0);
            const bool round = std::abs(b.magnitude() * b.magnitude() - scale * scale) <= tolerance && std::abs(a.x() * b.x() + a.y() * b.y()) <= tolerance;
            if (!round) {
                shape.transform(matrix);
                return shape;
            }
            const bool mirrored = a.x() * b.y() - a.y() * b.x() < 0.0;
            for (auto& loop : shape.loops) {
                for (auto& edge : loop.edges) {
                    edge = qicad::visit(
                        [&](const auto& e) -> BRep2d::Edge {
                            if constexpr (std::is_same_v<std::decay_t<decltype(e)>, geo::Arc2d>) {
                                const Vector2d direction = geo::transformDirection(matrix, Vector2d{e.start.cos(), e.start.sin()});
                                return geo::Arc2d{geo::transformPoint(matrix, e.center), e.radius * scale,
                                                  geo::Angled::radians(std::atan2(direction.y(), direction.x())), mirrored ? -e.sweep : e.sweep};
                            } else {
                                return e.transformed(matrix);
                            }
                        },
                        edge);
                }
            }
            return shape;
        }

        /// The union of `parts`, joined in pairs, then pairs of those, and so
        /// on, as BRep::stroked() joins strokes.  Points closer than
        /// `tolerance` count as the same, as BRep::united() takes it: parts
        /// simplified at a tolerance must be joined at it too, as their loops
        /// may be left open by as much where two arcs meet.
        BRep2d joined(std::vector<BRep2d> parts, double tolerance = 0.0) {
            std::erase_if(parts, [](const BRep2d& part) { return part.loops.empty(); });
            if (parts.empty()) {
                return {};
            }
            while (parts.size() > 1) {
                std::vector<BRep2d> next;
                next.reserve((parts.size() + 1) / 2);
                for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
                    next.push_back(parts[i].united(parts[i + 1], tolerance));
                }
                if (parts.size() % 2 == 1) {
                    next.push_back(std::move(parts.back()));
                }
                parts = std::move(next);
            }
            return std::move(parts.front());
        }

        double strokeWidth(const std::optional<Stroke>& stroke) {
            return stroke && stroke->width ? std::max(*stroke->width, 0.0) : 0.0;
        }

        /// The region inside `region`, which may cross itself, grown by half
        /// `width`.
        BRep2d grownRegion(const BRep2d& region, double width) {
            const BRep2d simple = region.simplified();
            return width > 0.0 ? simple.expanded(width / 2.0) : simple;
        }

        /// The region `edge` and its chord enclose, grown by half `width`.
        BRep2d chordRegion(const BRep2d::Edge& edge, double width) {
            BRep2d::Loop loop{{edge}};
            const Point2d start = BRep2d::startPoint(edge);
            const Point2d end = BRep2d::endPoint(edge);
            if ((start - end).magnitude() > joinTolerance) {
                loop.edges.emplace_back(geo::Line2d{end, start});
            }
            return grownRegion(BRep2d{{std::move(loop)}}, width);
        }

        /// One step of a dashed stroke's pattern: a length along the
        /// centreline, and whether the stroke draws it.
        struct DashStep {
            double length;
            bool drawn;
        };

        /// The steps of `style`'s pattern for a stroke `width` wide, with the
        /// board's dash and gap ratios; none for a solid stroke.
        std::vector<DashStep> dashPattern(const std::optional<Stroke>& stroke, double width, const DashRatios& ratios) {
            const StrokeType style = stroke && stroke->type ? *stroke->type : StrokeType::Solid;
            const DashStep dash{std::max(ratios.dash - 1.0, 1.0) * width, true};
            const DashStep dot{0.2 * width, true};
            const DashStep gap{std::max(ratios.gap + 1.0, 1.0) * width, false};
            switch (style) {
                case StrokeType::Dash:
                    return {dash, gap};
                case StrokeType::Dot:
                    return {dot, gap};
                case StrokeType::DashDot:
                    return {dash, gap, dot, gap};
                case StrokeType::DashDotDot:
                    return {dash, gap, dot, gap, dot, gap};
                case StrokeType::Solid:
                case StrokeType::Default:
                    break;
            }
            return {};
        }

        /// The Bézier `curve` follows from `t0` to `t1`.
        geo::Bezier2d bezierPiece(const geo::Bezier2d& curve, double t0, double t1) {
            // Splits at `t`, keeping the part before it.
            const auto before = [](const geo::Bezier2d& c, double t) {
                const Point2d a = c.start + (c.control1 - c.start) * t;
                const Point2d b = c.control1 + (c.control2 - c.control1) * t;
                const Point2d d = c.control2 + (c.end - c.control2) * t;
                const Point2d ab = a + (b - a) * t;
                const Point2d bd = b + (d - b) * t;
                return geo::Bezier2d{c.start, a, ab, ab + (bd - ab) * t};
            };
            const geo::Bezier2d head = before(curve, t1);
            const geo::Bezier2d reversed{head.end, head.control2, head.control1, head.start};
            const geo::Bezier2d tail = before(reversed, t1 > 0.0 ? 1.0 - t0 / t1 : 1.0);
            return {tail.end, tail.control2, tail.control1, tail.start};
        }

        /// An edge measured along its length, so that the part of it between
        /// two distances along it can be taken.  A curve is measured by how
        /// fast it goes along it, nothing of it taken as straight, in
        /// stretches of its parameter halved until they say the same as their
        /// halves, within what could show on the board's grid.
        class MeasuredEdge {
        public:
            explicit MeasuredEdge(const BRep2d::Edge& edge) : _edge(edge) {
                if (qicad::holdsAlternative<geo::Bezier2d>(edge) || qicad::holdsAlternative<geo::EllipseArc2d>(edge) || qicad::holdsAlternative<geo::OffsetCurve2d>(edge)) {
                    constexpr std::size_t stretches = 16;
                    _parameters.push_back(0.0);
                    _lengths.push_back(0.0);
                    for (std::size_t i = 0; i < stretches; ++i) {
                        add(static_cast<double>(i) / stretches, static_cast<double>(i + 1) / stretches, 0);
                    }
                }
            }

            [[nodiscard]] double length() const {
                if (!_lengths.empty()) {
                    return _lengths.back();
                }
                if (const auto* line = qicad::getIf<geo::Line2d>(&_edge)) {
                    return line->length();
                }
                return qicad::get<geo::Arc2d>(_edge).length();
            }

            /// The part of the edge from `from` to `to` along it.
            [[nodiscard]] BRep2d::Edge between(double from, double to) const {
                const double s0 = parameterAt(from);
                const double s1 = parameterAt(to);
                return qicad::visit(
                    [&](const auto& e) -> BRep2d::Edge {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, geo::Line2d>) {
                            return geo::Line2d{e.start + e.direction() * s0, e.start + e.direction() * s1};
                        } else if constexpr (std::is_same_v<E, geo::Bezier2d>) {
                            return bezierPiece(e, s0, s1);
                        } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                            return e.piece(s0, s1);
                        } else {
                            E piece = e;
                            piece.start = e.start + e.sweep * s0;
                            piece.sweep = e.sweep * (s1 - s0);
                            return piece;
                        }
                    },
                    _edge);
            }

        private:
            /// Lengths this close are the same, far below the board's grid.
            static constexpr double sameLength = 1e-12;

            /// How far along the edge it goes from the parameter `s0` to `s1`, by five-point
            /// Gauss-Legendre quadrature.
            [[nodiscard]] double lengthBetween(double s0, double s1) const {
                static constexpr std::array<std::pair<double, double>, 5> points{{{0.0, 0.5688888888888889},
                                                                                  {-0.5384693101056831, 0.4786286704993665},
                                                                                  {0.5384693101056831, 0.4786286704993665},
                                                                                  {-0.9061798459386640, 0.2369268850561891},
                                                                                  {0.9061798459386640, 0.2369268850561891}}};
                const double half = (s1 - s0) / 2.0;
                double out = 0.0;
                for (const auto& [place, weight] : points) {
                    out += weight * BRep2d::runningAt(_edge, s0 + half * (place + 1.0)).magnitude();
                }
                return out * half;
            }

            /// Adds the stretch of the curve from `s0` to `s1`, halving it until that says no
            /// more or `depth` runs out.
            void add(double s0, double s1, int depth) {
                const double middle = (s0 + s1) / 2.0;
                const double halves = lengthBetween(s0, middle) + lengthBetween(middle, s1);
                if (depth >= 24 || std::abs(lengthBetween(s0, s1) - halves) <= sameLength) {
                    _parameters.push_back(s1);
                    _lengths.push_back(_lengths.back() + halves);
                    return;
                }
                add(s0, middle, depth + 1);
                add(middle, s1, depth + 1);
            }

            /// The parameter `distance` along the edge.
            [[nodiscard]] double parameterAt(double distance) const {
                const double total = length();
                if (!(total > 0.0)) {
                    return 0.0;
                }
                if (_lengths.empty()) {
                    return std::clamp(distance / total, 0.0, 1.0);
                }
                const auto upper = std::ranges::upper_bound(_lengths, distance);
                if (upper == _lengths.begin()) {
                    return 0.0;
                }
                if (upper == _lengths.end()) {
                    return 1.0;
                }
                const auto i = static_cast<std::size_t>(upper - _lengths.begin());
                const double wanted = distance - _lengths[i - 1];
                const double span = _lengths[i] - _lengths[i - 1];
                // By Newton's method, kept within the stretch.
                double low = _parameters[i - 1];
                double high = _parameters[i];
                double s = span > 0.0 ? low + (high - low) * (wanted / span) : low;
                for (int n = 0; n < 64; ++n) {
                    const double over = lengthBetween(_parameters[i - 1], s) - wanted;
                    if (std::abs(over) <= sameLength) {
                        break;
                    }
                    (over > 0.0 ? high : low) = s;
                    const double speed = BRep2d::runningAt(_edge, s).magnitude();
                    const double next = speed > 0.0 ? s - over / speed : low;
                    s = next > low && next < high ? next : (low + high) / 2.0;
                }
                return s;
            }

            BRep2d::Edge _edge;
            /// Parameters along a curve, and the distance along it to each.
            std::vector<double> _parameters;
            std::vector<double> _lengths;
        };

        /// The marks `pattern` draws along `edge`, starting at its start, each
        /// stroked `width` wide with round ends.
        void addDashes(const BRep2d::Edge& edge, const std::vector<DashStep>& pattern, double width, std::vector<BRep2d>& out) {
            const MeasuredEdge measured(edge);
            const double length = measured.length();
            double at = 0.0;
            for (std::size_t i = 0; at < length; i = (i + 1) % pattern.size()) {
                const DashStep& step = pattern[i];
                if (step.drawn) {
                    out.push_back(BRep2d::stroke(measured.between(at, std::min(at + step.length, length)), width));
                }
                at += step.length;
            }
        }

        /// The copper of a graphic's outline, drawn `width` wide along
        /// `edges`, solid or with `pattern` restarting on each edge.
        BRep2d outlineCopper(const BRep2d& edges, const std::vector<DashStep>& pattern, double width) {
            if (pattern.empty() || !(width > 0.0)) {
                return edges.stroked(width);
            }
            std::vector<BRep2d> marks;
            for (const auto& loop : edges.loops) {
                for (const auto& edge : loop.edges) {
                    addDashes(edge, pattern, width, marks);
                }
            }
            return joined(std::move(marks));
        }

        /// Where `edge` crosses the line `normal` · p = `value`: the distance
        /// along `along` of each crossing, and +1 or -1 as the edge crosses
        /// toward +`normal` or away.  An edge counts a crossing at its start
        /// but not at its end, so that one at a corner counts once.
        void addCrossings(const BRep2d::Edge& edge, const Vector2d& normal, double value, const Vector2d& along,
                          std::vector<std::pair<double, int>>& out) {
            const auto dot = [](const Vector2d& u, const Vector2d& v) { return u.x() * v.x() + u.y() * v.y(); };
            const auto add = [&](const Point2d& point, double rate) {
                if (rate != 0.0) {
                    out.emplace_back(dot(point, along), rate > 0.0 ? 1 : -1);
                }
            };
            qicad::visit(
                [&](const auto& e) {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        const double from = dot(e.start, normal) - value;
                        const double to = dot(e.end, normal) - value;
                        if ((from <= 0.0 && to > 0.0) || (from >= 0.0 && to < 0.0)) {
                            add(e.start + e.direction() * (from / (from - to)), to - from);
                        }
                    } else if constexpr (std::is_same_v<E, geo::Bezier2d> || std::is_same_v<E, geo::OffsetCurve2d>) {
                        // Sign changes over even steps, each narrowed by halving.
                        constexpr int steps = 64;
                        const auto f = [&](double t) { return dot(e.pointAt(t), normal) - value; };
                        double t0 = 0.0;
                        double f0 = f(0.0);
                        for (int i = 1; i <= steps; ++i) {
                            const double t1 = static_cast<double>(i) / steps;
                            const double f1 = f(t1);
                            if ((f0 <= 0.0 && f1 > 0.0) || (f0 >= 0.0 && f1 < 0.0)) {
                                double low = t0;
                                double high = t1;
                                for (int j = 0; j < 50; ++j) {
                                    const double mid = (low + high) / 2.0;
                                    ((f(mid) <= 0.0) == (f0 <= 0.0) ? low : high) = mid;
                                }
                                add(e.pointAt((low + high) / 2.0), f1 - f0);
                            }
                            t0 = t1;
                            f0 = f1;
                        }
                    } else {
                        // Arcs, circular or elliptical: centre + u cos θ + v sin θ.
                        const geo::EllipseArc2d arc = [&] {
                            if constexpr (std::is_same_v<E, geo::Arc2d>) {
                                return e.ellipseArc();
                            } else {
                                return e;
                            }
                        }();
                        const Vector2d u = arc.pointAt(geo::Angled::degrees(0.0)) - arc.center;
                        const Vector2d v = arc.pointAt(geo::Angled::degrees(90.0)) - arc.center;
                        const double p = dot(u, normal);
                        const double q = dot(v, normal);
                        const double r = std::hypot(p, q);
                        const double c = value - dot(arc.center, normal);
                        if (!(r > 0.0) || std::abs(c) > r) {
                            return;
                        }
                        constexpr double turn = 2.0 * std::numbers::pi;
                        const double sweep = arc.sweep.radians();
                        const double phase = std::atan2(q, p);
                        const double offset = std::acos(std::clamp(c / r, -1.0, 1.0));
                        for (const double theta : {phase + offset, phase - offset}) {
                            // How far round from the start, in the sweep's direction.
                            double from = std::fmod((theta - arc.start.radians()) * (sweep < 0.0 ? -1.0 : 1.0), turn);
                            if (from < 0.0) {
                                from += turn;
                            }
                            if (from < std::abs(sweep)) {
                                const double at = arc.start.radians() + (sweep < 0.0 ? -from : from);
                                // The rate of change of normal · p along the sweep.
                                add(arc.pointAt(geo::Angled::radians(at)), (q * std::cos(at) - p * std::sin(at)) * sweep);
                            }
                        }
                    }
                },
                edge);
        }

        /// The hatch marks of `fill` in `onBoard`, an interior in board
        /// coordinates.  The marks' centrelines are lines of slope -1
        /// (`hatch`), +1 (`reverse_hatch`) or both (`cross_hatch`) in board
        /// coordinates, ten widths apart with one through the board origin,
        /// cut to the parts within the interior by the non-zero winding rule.
        /// Each part is drawn `width` wide with round ends.
        BRep2d hatchCopper(const BRep2d& onBoard, board::FillType fill, double width) {
            if (!(width > 0.0) || onBoard.loops.empty()) {
                return {};
            }
            const Box2d box = onBoard.boundingBox();
            const double spacing = 10.0 * width;
            // The marks along the lines a * x + b * y = K.
            const auto family = [&](double a, double b) {
                const Vector2d normal{a, b};
                const Vector2d along = Vector2d{-b, a} / std::numbers::sqrt2;
                double low = std::numeric_limits<double>::infinity();
                double high = -low;
                for (const Point2d& corner : {box.min(), box.max(), Point2d{box.min().x(), box.max().y()}, Point2d{box.max().x(), box.min().y()}}) {
                    const double value = a * corner.x() + b * corner.y();
                    low = std::min(low, value);
                    high = std::max(high, value);
                }
                std::vector<BRep2d> marks;
                for (double k = std::ceil(low / spacing); k * spacing <= high; k += 1.0) {
                    const double value = k * spacing;
                    std::vector<std::pair<double, int>> crossings;
                    for (const auto& loop : onBoard.loops) {
                        for (const auto& edge : loop.edges) {
                            addCrossings(edge, normal, value, along, crossings);
                        }
                    }
                    std::ranges::sort(crossings);
                    // The point of the line nearest the origin.
                    const Point2d base = normal * (value / 2.0);
                    int winding = 0;
                    for (std::size_t i = 0; i + 1 < crossings.size(); ++i) {
                        winding += crossings[i].second;
                        if (winding != 0 && crossings[i + 1].first > crossings[i].first) {
                            marks.push_back(BRep2d::stroke(geo::Line2d{base + along * crossings[i].first, base + along * crossings[i + 1].first}, width));
                        }
                    }
                }
                return joined(std::move(marks));
            };
            BRep2d marks;
            switch (fill) {
                case board::FillType::Hatch:
                    marks = family(1.0, 1.0);
                    break;
                case board::FillType::ReverseHatch:
                    marks = family(-1.0, 1.0);
                    break;
                case board::FillType::CrossHatch:
                    marks = family(1.0, 1.0).united(family(-1.0, 1.0));
                    break;
                case board::FillType::Solid:
                case board::FillType::None:
                    break;
            }
            return marks;
        }

        /// The direction `edge` runs in at its start (`atEnd` false) or end.
        Vector2d tangent(const BRep2d::Edge& edge, bool atEnd) {
            const auto unit = [](const Vector2d& v) {
                const double length = v.magnitude();
                return length > 0.0 ? v / length : Vector2d{};
            };
            return qicad::visit(
                [&](const auto& e) -> Vector2d {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        return unit(e.direction());
                    } else if constexpr (std::is_same_v<E, geo::Bezier2d>) {
                        // The first control point apart from the end gives
                        // the direction.
                        const Point2d points[] = {e.start, e.control1, e.control2, e.end};
                        for (std::size_t i = 1; i < 4; ++i) {
                            const Vector2d v = atEnd ? points[3] - points[3 - i] : points[i] - points[0];
                            if (v.magnitude() > joinTolerance) {
                                return unit(v);
                            }
                        }
                        return {};
                    } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                        // Its tangent there, or where it stops, its chord to
                        // just beside.
                        const Vector2d d = e.derivativeAt(atEnd ? 1.0 : 0.0);
                        if (d.magnitude() > 0.0) {
                            return unit(d);
                        }
                        return atEnd ? unit(e.endPoint() - e.pointAt(1.0 - 1e-6)) : unit(e.pointAt(1e-6) - e.startPoint());
                    } else {
                        const geo::EllipseArc2d arc = [&] {
                            if constexpr (std::is_same_v<E, geo::Arc2d>) {
                                return e.ellipseArc();
                            } else {
                                return e;
                            }
                        }();
                        const Vector2d u = arc.pointAt(geo::Angled::degrees(0.0)) - arc.center;
                        const Vector2d v = arc.pointAt(geo::Angled::degrees(90.0)) - arc.center;
                        const double theta = (atEnd ? arc.end() : arc.start).radians();
                        const double turning = arc.sweep.radians() < 0.0 ? -1.0 : 1.0;
                        return unit((v * std::cos(theta) - u * std::sin(theta)) * turning);
                    }
                },
                edge);
        }

        /// A line ending's size along and across the line: its length and
        /// width, either standing for both when the other is absent, or five
        /// times the line's `width` when both are.
        Vector2d endingSize(const LineEnding& ending, double width) {
            if (ending.length && ending.width) {
                return {*ending.length, *ending.width};
            }
            const double both = ending.length ? *ending.length : ending.width ? *ending.width : 5.0 * width;
            return {both, both};
        }

        /// How far `ending` cuts back the line it ends.
        double endingCut(const std::optional<LineEnding>& ending, double width) {
            if (!ending) {
                return 0.0;
            }
            const double length = endingSize(*ending, width).x();
            double cut = 0.0;
            switch (ending->style) {
                case LineEndingStyle::Arrow:
                    cut = length;
                    break;
                case LineEndingStyle::Circle:
                case LineEndingStyle::Square:
                    cut = length / 2.0;
                    break;
                case LineEndingStyle::ArrowOpen:
                case LineEndingStyle::None:
                    return 0.0;
            }
            if (ending->stroke) {
                cut -= strokeWidth(ending->stroke) / 2.0;
            }
            return std::max(cut, 0.0);
        }

        /// The copper of `ending` at `tip`, the line arriving there along
        /// `direction`, for a line `width` wide.  Closed endings are filled,
        /// with no outline (as Gerber output draws them; an ending's own
        /// stroke only shortens the line); an open arrow is its two sides,
        /// at its own stroke or the line's width.
        BRep2d endingCopper(const LineEnding& ending, const Point2d& tip, const Vector2d& direction, double width) {
            const Vector2d size = endingSize(ending, width);
            const Vector2d across{-direction.y(), direction.x()};
            if (!(size.x() > 0.0) || !(size.y() > 0.0) || direction.magnitude() == 0.0) {
                return {};
            }
            const Point2d base = tip - direction * size.x();
            const Point2d left = base + across * (size.y() / 2.0);
            const Point2d right = base - across * (size.y() / 2.0);
            BRep2d filled;
            switch (ending.style) {
                case LineEndingStyle::Arrow:
                    filled = polygon({tip, left, right}).simplified();
                    break;
                case LineEndingStyle::ArrowOpen: {
                    const double sides = ending.stroke ? strokeWidth(ending.stroke) : width;
                    return joined({BRep2d::stroke(geo::Line2d{tip, left}, sides), BRep2d::stroke(geo::Line2d{tip, right}, sides)});
                }
                case LineEndingStyle::Circle:
                    filled = geo::Ellipse2d{tip, size / 2.0, geo::Angled::radians(std::atan2(direction.y(), direction.x()))}.brep();
                    break;
                case LineEndingStyle::Square: {
                    const Vector2d along = direction * (size.x() / 2.0);
                    const Vector2d side = across * (size.y() / 2.0);
                    filled = polygon({tip - along - side, tip + along - side, tip + along + side, tip - along + side}).simplified();
                    break;
                }
                case LineEndingStyle::None:
                    return {};
            }
            return filled;
        }

        /// The copper of an open graphic's `edge`: its stroke, solid or with
        /// `pattern`, cut back for its line endings, with the endings'
        /// copper.  An arc's endings face along it at its ends; a Bézier's
        /// along what is left of it.
        BRep2d openCopper(const board::ShapeItem& graphic, const BRep2d::Edge& edge, const std::vector<DashStep>& pattern, double width) {
            const bool dashed = !pattern.empty() && width > 0.0;
            const auto stroke = [&](const BRep2d::Edge& e) {
                return dashed ? outlineCopper(BRep2d{{{{e}}}}, pattern, width) : BRep2d::stroke(e, width);
            };
            const bool ends = (graphic.startShape && graphic.startShape->style != LineEndingStyle::None) ||
                              (graphic.endShape && graphic.endShape->style != LineEndingStyle::None);
            if (!ends) {
                return stroke(edge);
            }
            const MeasuredEdge measured(edge);
            const double length = measured.length();
            const double from = endingCut(graphic.startShape, width);
            const double to = length - endingCut(graphic.endShape, width);
            std::vector<BRep2d> parts;
            std::optional<BRep2d::Edge> body;
            if (to > from) {
                body = measured.between(from, to);
                parts.push_back(stroke(*body));
            }
            // A Bézier faces along its visible part; others along the whole.
            // A line of no length faces along the x axis.
            const BRep2d::Edge& facing = body && qicad::holdsAlternative<geo::Bezier2d>(edge) ? *body : edge;
            const auto direction = [&](bool atEnd) {
                const Vector2d t = tangent(facing, atEnd);
                return t.magnitude() == 0.0 && qicad::holdsAlternative<geo::Line2d>(edge) ? Vector2d{1.0, 0.0} : t;
            };
            if (graphic.startShape) {
                parts.push_back(endingCopper(*graphic.startShape, BRep2d::startPoint(edge), direction(false) * -1.0, width));
            }
            if (graphic.endShape) {
                parts.push_back(endingCopper(*graphic.endShape, BRep2d::endPoint(edge), direction(true), width));
            }
            return joined(std::move(parts));
        }

        /// A graphic's outline in its own frame, each edge running the way its
        /// stroke's pattern does: a rectangle's from its stored start through
        /// (end.x, start.y); a rounded rectangle's from the top side after its
        /// upper-left corner, clockwise; a circle's from its end (the local x
        /// axis) and an ellipse's from parametric 0°, by increasing angle; a
        /// polygon's with its closing edge.
        BRep2d graphicEdges(const board::GraphicShape& shape) {
            return qicad::visit(
                [&](const auto& s) -> BRep2d {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, BRep2d>) {
                        return closedLoops(s);
                    } else if constexpr (std::is_same_v<S, Box2d>) {
                        return polygon({s.start, {s.end.x(), s.start.y()}, s.end, {s.start.x(), s.end.y()}});
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d> || std::is_same_v<S, geo::Circle2d> || std::is_same_v<S, geo::Ellipse2d>) {
                        return s.brep();
                    } else {
                        return BRep2d{{{{s}}}};
                    }
                },
                shape);
        }

        /// A graphic's copper in its own frame, which `toBoard` places on the
        /// board.  It is drawn on the board, `widthScale` times its stroke
        /// width wide (to the nanometre), and brought back.
        BRep2d graphicCopper(const board::ShapeItem& graphic, const DashRatios& ratios, const Matrix3x3d& toBoard, double widthScale) {
            const auto fromBoard = toBoard.inverse();
            if (!fromBoard) {
                return {};
            }
            const double width = std::round(strokeWidth(graphic.stroke) * widthScale * 1e6) / 1e6;
            const std::vector<DashStep> pattern = dashPattern(graphic.stroke, width, ratios);
            const bool dashed = !pattern.empty() && width > 0.0;
            const board::FillType fill = graphic.fill && graphic.fill->type ? *graphic.fill->type : board::FillType::None;
            const bool hatched = fill == board::FillType::Hatch || fill == board::FillType::ReverseHatch || fill == board::FillType::CrossHatch;
            const BRep2d edges = placed(graphicEdges(graphic.shape), toBoard);
            if (edges.loops.empty()) {
                return {};
            }
            const auto outline = [&] { return dashed ? outlineCopper(edges, pattern, width) : edges.stroked(width); };
            const bool open = qicad::holdsAlternative<geo::Line2d>(graphic.shape) || qicad::holdsAlternative<geo::Bezier2d>(graphic.shape) ||
                              qicad::holdsAlternative<geo::Arc2d>(graphic.shape) || qicad::holdsAlternative<geo::EllipseArc2d>(graphic.shape);
            BRep2d out;
            if (open) {
                const BRep2d::Edge& edge = edges.loops.front().edges.front();
                // Lines and curves are never filled, and nothing open hatches.
                // A filled arc encloses what its chord cuts off, and, closed,
                // has no line endings.
                const bool arc = !qicad::holdsAlternative<geo::Line2d>(graphic.shape) && !qicad::holdsAlternative<geo::Bezier2d>(graphic.shape);
                if (arc && fill == board::FillType::Solid) {
                    out = dashed ? joined({chordRegion(edge, 0.0), outline()}) : chordRegion(edge, width);
                } else {
                    out = openCopper(graphic, edge, pattern, width);
                }
            } else if (fill == board::FillType::Solid) {
                // A dashed outline leaves the fill whole.
                out = dashed ? joined({edges.simplified(), outline()}) : grownRegion(edges, width);
            } else if (hatched) {
                out = joined({outline(), hatchCopper(edges.simplified(), fill, width)});
            } else {
                out = outline();
            }
            return placed(std::move(out), *fromBoard);
        }

        /// A custom pad primitive's copper in its own frame, which `toBoard`
        /// places on the board.  Primitives are copper geometry, not
        /// drawings: any dashed stroke is drawn whole, and any hatched fill
        /// is solid.  A footprint's scale moves their geometry but not their
        /// stroke widths or line endings, which are drawn on the board.
        BRep2d primitiveCopper(board::ShapeItem graphic, const Matrix3x3d& toBoard) {
            if (graphic.stroke) {
                graphic.stroke->type = StrokeType::Solid;
            }
            if (graphic.fill && graphic.fill->type && *graphic.fill->type != board::FillType::None) {
                graphic.fill->type = board::FillType::Solid;
            }
            return graphicCopper(graphic, {}, toBoard, 1.0);
        }

        /// The rectangle or rounded rectangle of `pad`, centred on the origin,
        /// with its chamfered corners cut away.
        BRep2d rectangleCopper(const detail::PadOutline& pad) {
            const Vector2d half = pad.size / 2.0;
            const double smaller = std::min(pad.size.x(), pad.size.y());
            const double radius = pad.shape == board::PadShape::RoundRectangle ? std::clamp(pad.roundrectRratio, 0.0, 0.5) * smaller : 0.0;
            const geo::RoundBox2d rounded{Box2d{half * -1.0, half}, radius};
            const double cut = std::clamp(pad.chamferRatio, 0.0, 0.5) * smaller;
            const board::ChamferCorners& c = pad.chamfer;
            if (!(cut > 0.0) || !(c.topLeft || c.topRight || c.bottomLeft || c.bottomRight)) {
                return rounded.brep();
            }
            // Round from the top left, where y grows downward: each chamfered
            // corner is replaced by the points `cut` along its two sides.
            const double hx = half.x();
            const double hy = half.y();
            std::vector<Point2d> corners;
            const auto corner = [&](bool chamfered, const Point2d& at, const Point2d& before, const Point2d& after) {
                if (chamfered) {
                    corners.insert(corners.end(), {before, after});
                } else {
                    corners.push_back(at);
                }
            };
            corner(c.topLeft, {-hx, -hy}, {-hx, -hy + cut}, {-hx + cut, -hy});
            corner(c.topRight, {hx, -hy}, {hx - cut, -hy}, {hx, -hy + cut});
            corner(c.bottomRight, {hx, hy}, {hx, hy - cut}, {hx - cut, hy});
            corner(c.bottomLeft, {-hx, hy}, {-hx + cut, hy}, {-hx, hy - cut});
            const BRep2d chamfered = polygon(corners);
            return radius > 0.0 ? rounded.brep().intersected(chamfered) : chamfered;
        }

        /// The copper of `pad`, in the pad's own frame, which `toBoard`
        /// places on the board (see PadItem's hit test for how its members
        /// are read).
        BRep2d padOutlineCopper(const detail::PadOutline& pad, const Matrix3x3d& toBoard, const Vector2d& primitiveScale = {1.0, 1.0}) {
            const Vector2d half = pad.size / 2.0;
            const bool sized = pad.size.x() > 0.0 && pad.size.y() > 0.0;
            BRep2d out;
            switch (pad.shape) {
                case board::PadShape::Circle:
                    if (half.x() > 0.0) {
                        out = geo::Circle2d{{}, half.x()}.brep();
                    }
                    break;
                case board::PadShape::Oval:
                    if (sized) {
                        out = geo::RoundBox2d{Box2d{half * -1.0, half}, std::min(pad.size.x(), pad.size.y()) / 2.0}.brep();
                    }
                    break;
                case board::PadShape::Trapezoid:
                    if (sized) {
                        const Vector2d d = pad.rectangleDelta / 2.0;
                        out = polygon({{-half.x() - d.y(), -half.y() - d.x()},
                                       {half.x() + d.y(), -half.y() + d.x()},
                                       {half.x() - d.y(), half.y() - d.x()},
                                       {-half.x() + d.y(), half.y() + d.x()}})
                                  .simplified();
                    }
                    break;
                case board::PadShape::Rectangle:
                case board::PadShape::RoundRectangle:
                    if (sized) {
                        out = rectangleCopper(pad);
                    }
                    break;
                case board::PadShape::Custom: {
                    std::vector<BRep2d> parts;
                    if (pad.anchor == detail::PadAnchor::Circle && half.x() > 0.0) {
                        parts.push_back(geo::Circle2d{{}, half.x()}.brep());
                    } else if (pad.anchor == detail::PadAnchor::Rectangle && sized) {
                        parts.push_back(Box2d{half * -1.0, half}.brep());
                    }
                    for (const auto& primitive : *pad.primitives) {
                        if (const auto* graphic = qicad::getIf<board::ShapeItem>(&primitive)) {
                            const Matrix3x3d matrix = geo::scaleMatrix(primitiveScale) * graphic->position().matrix();
                            const Matrix3x3d offset = geo::translationMatrix(Vector2d{pad.offset});
                            parts.push_back(placed(primitiveCopper(*graphic, toBoard * offset * matrix), matrix));
                        }
                    }
                    out = joined(std::move(parts));
                    break;
                }
            }
            return placed(std::move(out), geo::translationMatrix(Vector2d{pad.offset}));
        }

        /// The padstack record that shapes `pad` on `layer`, if any.
        const board::PadstackLayer* padstackRecord(const board::PadItem& pad, const CopperLayer& layer) {
            if (!pad.padstack || !pad.padstack->mode || *pad.padstack->mode == board::PadstackMode::Normal) {
                return nullptr;
            }
            // A technical layer takes the record of its side's outer copper.
            std::string name = layer.copper() ? layer.name : layer.name.starts_with("B.") ? "B.Cu" : "F.Cu";
            if (*pad.padstack->mode == board::PadstackMode::FrontInnerBack && name != "F.Cu" && name != "B.Cu") {
                name = "Inner";
            }
            const auto found = std::ranges::find(pad.padstack->layers, name, &board::PadstackLayer::name);
            return found == pad.padstack->layers.end() ? nullptr : &*found;
        }

        // Each item's copper on a layer, in its parent's frame: the board's,
        // or for a footprint's child, the footprint's.  Items with no copper
        // give an empty shape.

        template <class T>
        Result<BRep2d> copperOf(const T&, const CopperLayer&) {
            return BRep2d{};
        }

        Result<BRep2d> copperOf(const board::SegmentItem& segment, const CopperLayer& layer) {
            if (segment.layer() != layer.name) {
                return BRep2d{};
            }
            return placed(geo::Line2d{Point2d{}, Point2d{segment.end}}.strokeBrep(std::max(segment.width.value_or(0.0), 0.0)), segment.position().matrix());
        }

        Result<BRep2d> copperOf(const board::TrackArcItem& track, const CopperLayer& layer) {
            if (track.layer() != layer.name) {
                return BRep2d{};
            }
            return placed(track.arc.strokeBrep(std::max(track.width.value_or(0.0), 0.0)), track.position().matrix());
        }

        /// Whether `via` spans `layer`: from its start layer to its end layer,
        /// or, without a `layers` pair, F.Cu to B.Cu (every copper layer).
        bool spans(const board::ViaItem& via, const CopperLayer& layer) {
            if (!via.layers) {
                return true;
            }
            const auto position = [&](const std::string& name) {
                return std::ranges::find(layer.stack, name) - layer.stack.begin();
            };
            auto start = position(via.layers->start);
            auto end = position(via.layers->end);
            const auto at = position(layer.name);
            if (start == std::ssize(layer.stack) || end == std::ssize(layer.stack)) {
                return false;
            }
            if (start > end) {
                std::swap(start, end);
            }
            return start <= at && at <= end;
        }

        /// Whether `layer` is the start or end of `via`'s span.
        bool spanEnd(const board::ViaItem& via, const CopperLayer& layer) {
            return via.layers ? layer.name == via.layers->start || layer.name == via.layers->end : layer.outer();
        }

        Result<BRep2d> copperOf(const board::ViaItem& via, const CopperLayer& layer) {
            if (!layer.copper() || !spans(via, layer)) {
                return BRep2d{};
            }
            // `start_end_only` keeps only the lands on the span's ends.
            if (via.startEndOnly.value_or(false) && !spanEnd(via, layer)) {
                return BRep2d{};
            }
            const double radius = via.diameter(layer.name).value_or(0.0) / 2.0;
            if (!(radius > 0.0)) {
                return BRep2d{};
            }
            return geo::Circle2d{via.position().position, radius}.brep();
        }

        /// `shape`, drawn on the board, in the frame `layer` places on it.
        BRep2d backFromBoard(BRep2d shape, const CopperLayer& layer) {
            const auto inverse = layer.frame.inverse();
            return inverse ? placed(std::move(shape), *inverse) : BRep2d{};
        }

        /// Whether `pad` is a non-plated hole whose drill covers its land
        /// `outline` on a layer, which then has no copper: a centred circle
        /// with a round drill at least its size across, or a centred oval
        /// with an oval drill at least its size each way.  Neither the layer
        /// nor the drill may move the land off the hole.
        bool drillCovers(const board::PadItem& pad, const detail::PadOutline& outline) {
            if (pad.type != board::PadType::NonPlatedThroughHole || !pad.drill || outline.offset != Point2d{} ||
                pad.drill->offset.value_or(Point2d{}) != Point2d{}) {
                return false;
            }
            const board::Drill& drill = *pad.drill;
            if (outline.shape == board::PadShape::Circle && !drill.oval) {
                return drill.diameter && *drill.diameter >= outline.size.x();
            }
            if (outline.shape == board::PadShape::Oval && drill.oval) {
                return drill.width && drill.height && *drill.width >= outline.size.x() && *drill.height >= outline.size.y();
            }
            return false;
        }

        Result<BRep2d> copperOf(const board::PadItem& pad, const CopperLayer& layer) {
            if (!detail::takesLayer(pad.layers, layer.name)) {
                return BRep2d{};
            }
            const detail::PadOutline own = detail::padOutline(pad);
            const board::PadstackLayer* record = padstackRecord(pad, layer);
            detail::PadOutline outline = record ? detail::layerOutline(*record, own) : own;
            // Only copper: a mask or paste layer still opens over the hole.
            if (layer.copper() && drillCovers(pad, outline)) {
                return BRep2d{};
            }
            if (!layer.scaled()) {
                const Matrix3x3d matrix = pad.position().matrix();
                return placed(padOutlineCopper(outline, layer.frame * matrix), matrix);
            }
            // A scaled footprint scales the pad in its own axes, by the
            // footprint's scales as the pad is turned in it, and places it
            // on the board unstretched; a circle by the mean scale.  A
            // trapezoid's deltas keep their stored lengths.
            const Vector2d factors = detail::padScaleFactors(outline.shape, layer.footprint->scale, pad.position().angle);
            // The corner radius keeps its stored length; the chamfer ratio is
            // applied to the scaled pad.
            const double radius = std::clamp(outline.roundrectRratio, 0.0, 0.5) * std::min(outline.size.x(), outline.size.y());
            outline.size = Vector2d{outline.size.x() * factors.x(), outline.size.y() * factors.y()};
            outline.offset = Point2d{outline.offset.x() * factors.x(), outline.offset.y() * factors.y()};
            const double smaller = std::min(outline.size.x(), outline.size.y());
            outline.roundrectRratio = smaller > 0.0 ? radius / smaller : 0.0;
            const Matrix3x3d onBoard = boardPlacement(pad.position(), *layer.footprint).matrix();
            return backFromBoard(placed(padOutlineCopper(outline, onBoard, factors), onBoard), layer);
        }

        Result<BRep2d> copperOf(const board::ShapeItem& graphic, const CopperLayer& layer) {
            if (graphic.layer() != layer.name) {
                return BRep2d{};
            }
            const Matrix3x3d matrix = graphic.position().matrix();
            return placed(graphicCopper(graphic, layer.dashRatios, layer.frame * matrix, layer.widthScale), matrix);
        }


        /// `layer` for an item already drawn on the board.
        CopperLayer boardLayer(const CopperLayer& layer) {
            CopperLayer out = layer;
            out.frame = Matrix3x3d::identity();
            out.widthScale = 1.0;
            out.footprint.reset();
            return out;
        }

        /// The copper of `text`'s glyphs set at `position`, with the knockout
        /// around them when `knockout` is set, its margin from a pen `pen`
        /// wide.
        Result<BRep2d> textCopper(const qicad::Text& text, const geo::RigidTransform& position, bool knockout, double pen, const Environment& environment) {
            auto glyphs = detail::textBRep(text, environment.fontPaths, environment.useSystemFonts, true);
            if (!glyphs) {
                return glyphs;
            }
            const BRep2d letters = placed(*glyphs, position.matrix());
            if (!knockout || letters.loops.empty()) {
                return letters;
            }
            // The glyphs' box in the text's own frame, grown by the larger of
            // half the pen and a ninth of the height, each to the nanometre.
            const double margin = std::max(nanometres(pen / 2.0), nanometres(text.font.height.value_or(0.0) / 9.0));
            const Box2d local = placed(letters, position.inverseMatrix()).boundingBox();
            const Box2d grown{local.min() - Vector2d{margin, margin}, local.max() + Vector2d{margin, margin}};
            return placed(grown.brep(), position.matrix()).subtracted(letters);
        }

        /// Gathers the lines of `text`, set in `layer`'s frame by `placement`,
        /// on the board, when `layer` gathers them.
        Result<void> gatherLines(const qicad::Text& text, const Matrix3x3d& placement, const CopperLayer& layer) {
            if (!layer.lines) {
                return {};
            }
            auto lines = detail::textLines(text, layer.environment.fontPaths, layer.environment.useSystemFonts);
            if (!lines) {
                return std::unexpected(lines.error());
            }
            for (auto& line : *lines) {
                layer.lines->push_back({std::move(line.text), layer.frame * placement * line.matrix, {}});
            }
            return {};
        }

        /// The copper of text placed at `position` in `layer`'s frame.  In a
        /// scaled footprint it is set on the board by scaledText(), its pen
        /// for a knockout's margin the scaled text's.
        Result<BRep2d> placedTextCopper(const qicad::Text& stored, const geo::RigidTransform& position, bool knockout, const CopperLayer& layer) {
            const qicad::Text text = shown(stored, layer);
            // In a scaled footprint, set as it is set on the board.
            if (auto gathered = layer.scaled() ? gatherLines(scaledText(text, layer.footprint->scale), boardPlacement(position, *layer.footprint).matrix(),
                                                             boardLayer(layer))
                                               : gatherLines(text, position.matrix(), layer);
                !gathered) {
                return std::unexpected(gathered.error());
            }
            if (!layer.scaled()) {
                return textCopper(text, position, knockout, detail::textPen(text), layer.environment);
            }
            const qicad::Text scaled = scaledText(text, layer.footprint->scale);
            return textCopper(scaled, boardPlacement(position, *layer.footprint), knockout, detail::textPen(scaled), layer.environment)
                .transform([&](BRep2d shape) { return backFromBoard(std::move(shape), layer); });
        }

        Result<BRep2d> copperOf(const board::TextItem& text, const CopperLayer& layer) {
            if (text.layer() != layer.name) {
                return BRep2d{};
            }
            return placedTextCopper(text.text, text.position(), text.knockout, layer);
        }

        /// A text box's frame in its parent's frame: its corner points, or
        /// the box from its start to its end turned with it.
        BRep2d textBoxFrame(const board::TextBoxItem& box) {
            if (!box.points.empty()) {
                return closedLoops(BRep2d{{detail::pathLoop(box.points)}}).simplified();
            }
            const Point2d end = geo::transformPoint(box.position().inverseMatrix(), box.end.value_or(box.position().position));
            if (end.x() == 0.0 || end.y() == 0.0) {
                return {};
            }
            return placed(Box2d{Point2d{}, end}.brep(), box.position().matrix());
        }

        Result<BRep2d> copperOf(const board::TextBoxItem& box, const CopperLayer& layer) {
            if (box.layer() != layer.name) {
                return BRep2d{};
            }
            if (layer.board) {
                board::TextBoxItem expanded = box;
                expanded.text = shown(box.text, layer);
                return copperOf(expanded, shownLayer(layer));
            }
            if (layer.scaled()) {
                // Drawn on the board, its border the mean scale times as wide.
                board::TextBoxItem moved = boxOnBoard(box, *layer.footprint);
                if (moved.stroke && moved.stroke->width) {
                    moved.stroke->width = nanometres(*moved.stroke->width * layer.widthScale);
                }
                return copperOf(moved, boardLayer(layer)).transform([&](BRep2d shape) { return backFromBoard(std::move(shape), layer); });
            }
            auto glyphs = box.brep(layer.environment);
            if (!glyphs) {
                return glyphs;
            }
            const detail::FramedText framed = detail::textBoxText(box, layer.environment);
            if (auto gathered = gatherLines(framed.text, framed.placement.matrix(), layer); !gathered) {
                return std::unexpected(gathered.error());
            }
            const BRep2d letters = glyphs->simplified();
            const BRep2d frame = textBoxFrame(box);
            const double width = box.border.value_or(true) ? strokeWidth(box.stroke) : 0.0;
            if (box.knockout) {
                const BRep2d area = width > 0.0 && !frame.loops.empty() ? frame.expanded(width / 2.0) : frame;
                return letters.loops.empty() ? area : area.subtracted(letters);
            }
            return joined({frame.stroked(width), letters});
        }

        /// The copper of footprint text, in the footprint's frame.
        Result<BRep2d> footprintTextCopper(const board::TextAttributes& attributes, const geo::RigidTransform& position, const CopperLayer& layer) {
            if (attributes.layer != layer.name || attributes.text.hidden.value_or(false)) {
                return BRep2d{};
            }
            const Angled turn = layer.footprint ? layer.footprint->angle : Angled::degrees(0.0);
            return placedTextCopper(attributes.text, board::drawnPlacement(attributes, position, turn), attributes.knockout, layer);
        }

        Result<BRep2d> copperOf(const board::FootprintText& text, const CopperLayer& layer) {
            return footprintTextCopper(text.attributes, text.position, layer);
        }

        Result<BRep2d> copperOf(const board::FootprintProperty& property, const CopperLayer& layer) {
            if (!property.drawn()) {
                return BRep2d{};
            }
            return footprintTextCopper(property.attributes, property.position, layer);
        }

        /// A zone's copper: its fill, if it has one, on the layer.
        Result<BRep2d> copperOf(const board::ZoneItem& zone, const board::ZoneFills::Zone* filled, const CopperLayer& layer) {
            std::vector<BRep2d> parts;
            if (!filled) {
                return BRep2d{};
            }
            for (const auto& fill : filled->polygons) {
                // A fill with no layer is on the zone's one layer.
                const bool onLayer = fill.layer.empty() ? zone.layers.size() == 1 && zone.layers.front() == layer.name : fill.layer == layer.name;
                if (onLayer) {
                    parts.push_back(detail::filledPart(fill));
                }
            }
            return placed(joined(std::move(parts), fillTolerance), zone.position().matrix());
        }

        /// The outline of the dark modules of a `rows` by `columns` matrix
        /// (`isDark(r, c)`), module (r, c) the unit square from (c, r) to
        /// (c + 1, r + 1): the sides between dark and light modules, joined
        /// into loops that turn as BRep loops do (outer loops from the x axis
        /// toward the y axis, holes the other way).  Where two dark modules
        /// meet only at a corner, each loop turns away from the other, so
        /// loops touch there but never cross.
        template <class IsDark>
        BRep2d moduleOutline(int rows, int columns, IsDark isDark) {
            const auto dark = [&](int r, int c) { return r >= 0 && r < rows && c >= 0 && c < columns && isDark(r, c); };
            struct Side {
                int x, y, dx, dy;
                bool used = false;
            };
            // Each dark module's sides that face a light one, with the module
            // on their left; at most two leave any corner.
            std::vector<Side> sides;
            std::vector<std::vector<std::size_t>> leaving(static_cast<std::size_t>((rows + 1) * (columns + 1)));
            const auto corner = [&](int x, int y) { return static_cast<std::size_t>(y * (columns + 1) + x); };
            const auto add = [&](int x, int y, int dx, int dy) {
                leaving[corner(x, y)].push_back(sides.size());
                sides.push_back({x, y, dx, dy});
            };
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < columns; ++c) {
                    if (!dark(r, c)) {
                        continue;
                    }
                    if (!dark(r - 1, c)) {
                        add(c, r, 1, 0);
                    }
                    if (!dark(r, c + 1)) {
                        add(c + 1, r, 0, 1);
                    }
                    if (!dark(r + 1, c)) {
                        add(c + 1, r + 1, -1, 0);
                    }
                    if (!dark(r, c - 1)) {
                        add(c, r + 1, 0, -1);
                    }
                }
            }
            BRep2d out;
            for (std::size_t first = 0; first < sides.size(); ++first) {
                if (sides[first].used) {
                    continue;
                }
                // Follow the sides round, turning left where there is a
                // choice, and keep the corners where the direction changes.
                std::vector<Point2d> corners;
                std::size_t at = first;
                while (!sides[at].used) {
                    Side& side = sides[at];
                    side.used = true;
                    corners.emplace_back(side.x, side.y);
                    const int x = side.x + side.dx;
                    const int y = side.y + side.dy;
                    std::size_t next = at;
                    int bestTurn = 2;
                    for (const std::size_t candidate : leaving[corner(x, y)]) {
                        const Side& s = sides[candidate];
                        // Left is -1, straight 0, right 1.
                        const int cross = side.dx * s.dy - side.dy * s.dx;
                        const int turn = cross > 0 ? -1 : cross < 0 ? 1 : 0;
                        if ((!s.used || candidate == first) && turn < bestTurn) {
                            bestTurn = turn;
                            next = candidate;
                        }
                    }
                    at = next;
                }
                std::vector<Point2d> turning;
                for (std::size_t i = 0; i < corners.size(); ++i) {
                    const Point2d& before = corners[(i + corners.size() - 1) % corners.size()];
                    const Point2d& after = corners[(i + 1) % corners.size()];
                    const Vector2d in = corners[i] - before;
                    const Vector2d onward = after - corners[i];
                    if (in.x() * onward.y() - in.y() * onward.x() != 0.0) {
                        turning.push_back(corners[i]);
                    }
                }
                BRep2d::Loop loop;
                for (std::size_t i = 0; i < turning.size(); ++i) {
                    loop.edges.emplace_back(geo::Line2d{turning[i], turning[(i + 1) % turning.size()]});
                }
                out.loops.push_back(std::move(loop));
            }
            return out;
        }

        /// The wide-to-narrow ratio Code 39 bars are drawn at.
        constexpr double code39Ratio = 3.0;

        /// The artwork of `barcode`'s symbol in its own frame, filling its
        /// whole symbol rectangle: loops that neither cross nor overlap, so
        /// lying side by side, or nothing for a symbology this library does
        /// not encode or text it cannot encode.
        std::optional<BRep2d> barcodeArtwork(const board::BarcodeItem& barcode, const Box2d& symbol) {
            const std::string text = barcode.text.value_or("");
            const Vector2d size = symbol.max() - symbol.min();
            if (barcode.type == board::BarcodeType::Code39 || barcode.type == board::BarcodeType::Code128) {
                const auto encoded = barcode.type == board::BarcodeType::Code39 ? detail::code39(text, code39Ratio) : detail::code128(text);
                if (!encoded) {
                    return std::nullopt;
                }
                const double scale = size.x() / encoded->width;
                BRep2d bars;
                for (const auto& bar : encoded->bars) {
                    bars.loops.push_back(
                        Box2d{Point2d{symbol.min().x() + bar.start * scale, symbol.min().y()}, Point2d{symbol.min().x() + bar.end * scale, symbol.max().y()}}
                            .brep()
                            .loops.front());
                }
                return bars;
            }
            if (barcode.type == board::BarcodeType::Qr || barcode.type == board::BarcodeType::MicroQr) {
                const auto encoded =
                    detail::qr::encode(text, static_cast<detail::qr::Level>(barcode.eccLevel), barcode.type == board::BarcodeType::MicroQr);
                if (!encoded) {
                    return std::nullopt;
                }
                const int n = encoded->size;
                return placed(moduleOutline(n, n, [&](int r, int c) { return encoded->dark(r, c); }),
                              geo::translationMatrix(Vector2d{symbol.min()}) * geo::scaleMatrix(Vector2d{size.x() / n, size.y() / n}));
            }
            if (barcode.type == board::BarcodeType::DataMatrix) {
                const auto encoded = detail::datamatrix::encode(text);
                if (!encoded) {
                    return std::nullopt;
                }
                const int rows = encoded->size.rows;
                const int columns = encoded->size.columns;
                return placed(moduleOutline(rows, columns, [&](int r, int c) { return encoded->dark(r, c); }),
                              geo::translationMatrix(Vector2d{symbol.min()}) * geo::scaleMatrix(Vector2d{size.x() / columns, size.y() / rows}));
            }
            return std::nullopt;
        }

        /// A barcode's copper, its text `textScale` times as wide and tall.
        Result<BRep2d> barcodeCopper(const board::BarcodeItem& barcode, const Vector2d& textScale, const Environment& environment) {
            const auto text = detail::barcodeText(barcode, environment, textScale);
            if (!text) {
                return std::unexpected(text.error());
            }
            const detail::BarcodeLayout layout =
                detail::barcodeLayout(barcode, *text ? std::optional<Box2d>((*text)->boundingBox()) : std::nullopt);
            const bool knockout = barcode.knockout.value_or(false);
            const auto artwork = barcode.size.x() > 0.0 && barcode.size.y() > 0.0 ? barcodeArtwork(barcode, layout.symbol) : std::nullopt;
            // The text lies 1 mm below the symbol and both inside the
            // knockout box, so the parts' loops are put together as they are:
            // the artwork and glyphs, or the box less them.
            BRep2d out = knockout ? layout.knockout.brep() : artwork ? *artwork : layout.symbol.brep();
            if (knockout && artwork) {
                for (const auto& loop : artwork->loops) {
                    out.loops.push_back(loop.reversed());
                }
            }
            if (*text) {
                for (const auto& loop : (*text)->loops) {
                    out.loops.push_back(knockout ? loop.reversed() : loop);
                }
            }
            return placed(std::move(out), barcode.position().matrix());
        }

        /// The rectangles round a barcode's symbol and its visible text, in
        /// the frame `layer` gives, as copperOf() places its copper.
        Result<std::vector<BRep2d>> barcodeHullsOf(const board::BarcodeItem& barcode, const CopperLayer& layer) {
            if (layer.board && barcode.text) {
                board::BarcodeItem expanded = barcode;
                expanded.text = shownText(*barcode.text, layer);
                return barcodeHullsOf(expanded, shownLayer(layer));
            }
            board::BarcodeItem moved = barcode;
            Vector2d textScale{1.0, 1.0};
            if (layer.scaled()) {
                moved.setPosition(boardPlacement(barcode.position(), *layer.footprint));
                textScale = layer.footprint->scale;
            }
            const auto text = detail::barcodeText(moved, layer.environment, textScale);
            if (!text) {
                return std::unexpected(text.error());
            }
            const detail::BarcodeLayout layout = detail::barcodeLayout(moved, *text ? std::optional<Box2d>((*text)->boundingBox()) : std::nullopt);
            std::vector<BRep2d> out{placed(layout.symbol.brep(), moved.position().matrix())};
            if (*text && layout.text) {
                out.push_back(placed(layout.text->brep(), moved.position().matrix()));
            }
            if (layer.scaled()) {
                for (auto& hull : out) {
                    hull = backFromBoard(std::move(hull), layer);
                }
            }
            return out;
        }

        Result<BRep2d> copperOf(const board::BarcodeItem& barcode, const CopperLayer& layer) {
            if (barcode.layer() != layer.name) {
                return BRep2d{};
            }
            if (layer.board && barcode.text) {
                board::BarcodeItem expanded = barcode;
                expanded.text = shownText(*barcode.text, layer);
                return copperOf(expanded, shownLayer(layer));
            }
            if (layer.scaled()) {
                // A scaled footprint moves and turns the symbol but keeps its
                // sizes; only its text is scaled, as other text is.
                board::BarcodeItem moved = barcode;
                moved.setPosition(boardPlacement(barcode.position(), *layer.footprint));
                return barcodeCopper(moved, layer.footprint->scale, layer.environment).transform([&](BRep2d shape) {
                    return backFromBoard(std::move(shape), layer);
                });
            }
            return barcodeCopper(barcode, {1.0, 1.0}, layer.environment);
        }


        // --- Tables ------------------------------------------------------------
        //
        // Drawn from the grid its column widths and row heights make, set on
        // the board at its first cell's start and turned with it, as the PCB
        // format describes table rendering.

        /// The native border and separator stroke when a table omits one.
        constexpr double defaultTableStroke = 0.1;

        /// The renderer outline width a zero-width table stroke selects: one
        /// nanometre.
        constexpr double outlineWidth = 1e-6;

        /// A table line's width: its stroke's, the default when it is absent,
        /// or the outline width when it is zero.
        double tableStroke(const std::optional<Stroke>& stroke) {
            if (!stroke || !stroke->width) {
                return defaultTableStroke;
            }
            return *stroke->width > 0.0 ? *stroke->width : outlineWidth;
        }

        double textPen(const qicad::Text& text);

        /// `text` wrapped to `usable` across: words separated by spaces are
        /// added to a line until the next would make it wider than `usable`
        /// less the text's pen, explicit line breaks kept, and a word wider
        /// than that left whole.
        Result<std::string> wrapped(const qicad::Text& text, double usable, const Environment& environment) {
            const auto& font = text.font;
            const double limit = usable - textPen(text);
            std::string out;
            std::size_t start = 0;
            while (true) {
                const std::size_t newline = text.text.find('\n', start);
                const std::string paragraph = text.text.substr(start, newline == std::string::npos ? std::string::npos : newline - start);
                std::string line;
                std::size_t at = 0;
                while (at <= paragraph.size()) {
                    const std::size_t space = paragraph.find(' ', at);
                    const std::string word = paragraph.substr(at, space == std::string::npos ? std::string::npos : space - at);
                    at = space == std::string::npos ? paragraph.size() + 1 : space + 1;
                    if (word.empty()) {
                        continue;
                    }
                    const std::string candidate = line.empty() ? word : line + " " + word;
                    const auto size = font.measureText(candidate, environment.fontPaths, environment.useSystemFonts);
                    if (!size) {
                        return std::unexpected(size.error());
                    }
                    if (!line.empty() && size->x() > limit) {
                        out += line + "\n";
                        line = word;
                    } else {
                        line = candidate;
                    }
                }
                out += line;
                if (newline == std::string::npos) {
                    break;
                }
                out += "\n";
                start = newline + 1;
            }
            return out;
        }

        /// One cell's box, in the grid's axes, from the cell's stored geometry.
        Box2d storedCellBox(const board::TableCell& cell, const Matrix3x3d& inverse) {
            std::vector<Point2d> corners;
            const Point2d start = cell.position().position;
            if (!cell.points.empty()) {
                for (const auto& element : cell.points) {
                    if (const auto* point = qicad::getIf<Point2d>(&element)) {
                        corners.push_back(geo::transformPoint(inverse, *point));
                    }
                }
            } else {
                corners = {geo::transformPoint(inverse, start), geo::transformPoint(inverse, cell.end.value_or(start))};
            }
            if (corners.empty()) {
                return Box2d{};
            }
            Point2d low = corners.front();
            Point2d high = corners.front();
            for (const auto& p : corners) {
                low = Point2d{std::min(low.x(), p.x()), std::min(low.y(), p.y())};
                high = Point2d{std::max(high.x(), p.x()), std::max(high.y(), p.y())};
            }
            return Box2d{low, high};
        }

        /// The straight run from `from` to `to`, stroked `width` wide.
        BRep2d strokedLine(const Point2d& from, const Point2d& to, double width) { return geo::Line2d{from, to}.strokeBrep(width); }

        Result<BRep2d> copperOf(const board::TableItem& table, const CopperLayer& layer) {
            // The table's layer is every cell's.
            if (table.layer != layer.name || table.cells.empty()) {
                return BRep2d{};
            }
            if (layer.board) {
                // Each cell's `ROW` and `COL` count from 1, in row-major
                // order; its `ADDR` is a letter for its column, from A, again
                // from A after Z, and its row; its `LAYER` the table's.
                const std::size_t across = static_cast<std::size_t>(std::max<std::int64_t>(table.columnCount.value_or(1), 1));
                board::TableItem expanded = table;
                for (std::size_t i = 0; i < expanded.cells.size(); ++i) {
                    const std::string row = std::to_string(i / across + 1);
                    const StringMap local{{"ROW", row},
                                          {"COL", std::to_string(i % across + 1)},
                                          {"ADDR", std::string(1, static_cast<char>('A' + i % across % 26)) + row},
                                          {"LAYER", layer.name}};
                    expanded.cells[i].text.text = shownText(table.cells[i].text.text, layer, local);
                }
                return copperOf(expanded, shownLayer(layer));
            }
            if (layer.scaled()) {
                // Drawn on the board: its cells as text boxes are, its column
                // widths and row heights scaled by the footprint's x and y
                // scales in its own axes, and its border and separators as
                // wide as they are stored.
                board::TableItem moved = table;
                const double across = layer.footprint->scale.x();
                const double down = layer.footprint->scale.y();
                for (auto& width : moved.columnWidths) {
                    width *= across;
                }
                for (auto& height : moved.rowHeights) {
                    height *= down;
                }
                for (auto& cell : moved.cells) {
                    cell = boxOnBoard(cell, *layer.footprint);
                }
                return copperOf(moved, boardLayer(layer)).transform([&](BRep2d shape) { return backFromBoard(std::move(shape), layer); });
            }
            const std::size_t columns = static_cast<std::size_t>(std::max<std::int64_t>(table.columnCount.value_or(1), 1));
            const std::size_t rows = (table.cells.size() + columns - 1) / columns;
            // The grid's axes, turned as the table is, for sizes it lacks.
            const geo::RigidTransform turn = table.cells.front().position();
            const Matrix3x3d inverse = turn.inverseMatrix();

            // The grid lines, from the stored sizes; a size the table lacks
            // comes from the first cell of its column or row.
            std::vector<double> xs{0.0};
            for (std::size_t c = 0; c < columns; ++c) {
                const double width = c < table.columnWidths.size() ? table.columnWidths[c] : storedCellBox(table.cells[c], inverse).size().x();
                xs.push_back(xs.back() + width);
            }
            std::vector<double> ys{0.0};
            for (std::size_t r = 0; r < rows; ++r) {
                const std::size_t first = std::min(r * columns, table.cells.size() - 1);
                const double height = r < table.rowHeights.size() ? table.rowHeights[r] : storedCellBox(table.cells[first], inverse).size().y();
                ys.push_back(ys.back() + height);
            }

            // The grid is anchored by the centre of cell zero: its origin is
            // that centre less half the size cell zero's span covers, in the
            // table's turned axes.
            const geo::RigidTransform grid = [&] {
                const board::TableCell& first = table.cells.front();
                const Box2d stored = storedCellBox(first, inverse);
                const Point2d centre = geo::transformPoint(turn.matrix(), (stored.min() + stored.max()) / 2.0);
                const CellSpan span = first.span.value_or(CellSpan{});
                const std::size_t spanColumns = std::clamp<std::size_t>(static_cast<std::size_t>(std::max<std::int64_t>(span.columns, 1)), 1, columns);
                const std::size_t spanRows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max<std::int64_t>(span.rows, 1)), 1, rows);
                const Vector2d half{xs[spanColumns] / 2.0, ys[spanRows] / 2.0};
                const geo::RigidTransform turned{Point2d{}, turn.angle};
                return geo::RigidTransform{centre - geo::transformDirection(turned.matrix(), half), turn.angle};
            }();

            // Which visible cell covers each grid location: a cell with a
            // positive span covers its rectangle; one with a zero span is a
            // placeholder for a location another covers.
            std::vector<std::optional<std::size_t>> owner(rows * columns);
            for (std::size_t i = 0; i < table.cells.size(); ++i) {
                const CellSpan span = table.cells[i].span.value_or(CellSpan{});
                if (span.columns <= 0 || span.rows <= 0) {
                    continue;
                }
                const std::size_t row = i / columns;
                const std::size_t column = i % columns;
                for (std::size_t r = row; r < std::min(rows, row + static_cast<std::size_t>(span.rows)); ++r) {
                    for (std::size_t c = column; c < std::min(columns, column + static_cast<std::size_t>(span.columns)); ++c) {
                        owner[r * columns + c] = i;
                    }
                }
            }
            const auto spanned = [&](std::size_t r1, std::size_t c1, std::size_t r2, std::size_t c2) {
                const auto& a = owner[r1 * columns + c1];
                return a && a == owner[r2 * columns + c2];
            };

            const TableBorder border = table.border.value_or(TableBorder{});
            const TableSeparators separators = table.separators.value_or(TableSeparators{});
            const double borderWidth = tableStroke(border.stroke);
            const double separatorWidth = tableStroke(separators.stroke);
            const bool header = border.header.value_or(true);

            // Internal boundaries, joined into runs along each grid line where
            // neighbouring pieces have the same width.
            std::vector<BRep2d> parts;
            // Horizontal boundaries after each row but the last.
            for (std::size_t r = 1; r < rows; ++r) {
                const bool rule = r == 1 && header;
                const double width = rule ? borderWidth : separators.rows.value_or(true) ? separatorWidth : 0.0;
                std::optional<std::pair<double, double>> run;
                for (std::size_t c = 0; c <= columns; ++c) {
                    const bool drawn = c < columns && width > 0.0 && !spanned(r - 1, c, r, c);
                    if (drawn) {
                        run = run ? std::pair{run->first, xs[c + 1]} : std::pair{xs[c], xs[c + 1]};
                    } else if (run) {
                        parts.push_back(strokedLine({run->first, ys[r]}, {run->second, ys[r]}, width));
                        run.reset();
                    }
                }
            }
            // Vertical boundaries after each column but the last; in the first
            // row, the header makes them the border's.
            for (std::size_t c = 1; c < columns; ++c) {
                std::optional<std::pair<double, double>> run;
                double runWidth = 0.0;
                for (std::size_t r = 0; r <= rows; ++r) {
                    double width = 0.0;
                    if (r < rows && !spanned(r, c - 1, r, c)) {
                        width = r == 0 && header ? borderWidth : separators.cols.value_or(true) ? separatorWidth : 0.0;
                    }
                    if (run && width != runWidth) {
                        parts.push_back(strokedLine({xs[c], run->first}, {xs[c], run->second}, runWidth));
                        run.reset();
                    }
                    if (width > 0.0) {
                        run = run ? std::pair{run->first, ys[r + 1]} : std::pair{ys[r], ys[r + 1]};
                        runWidth = width;
                    }
                }
            }
            // The external border: the grid's four sides, with square corners.
            const double width = xs.back();
            const double height = ys.back();
            if (border.external.value_or(true) && width > 0.0 && height > 0.0) {
                const double h = borderWidth / 2.0;
                BRep2d frame = Box2d{Point2d{-h, -h}, Point2d{width + h, height + h}}.brep();
                if (width > borderWidth && height > borderWidth) {
                    frame.loops.push_back(Box2d{Point2d{h, h}, Point2d{width - h, height - h}}.brep().loops.front().reversed());
                }
                parts.push_back(std::move(frame));
            }
            BRep2d out = placed(joined(std::move(parts)), grid.matrix());

            // The visible cells' text, set in their grid rectangles.
            std::vector<BRep2d> texts{std::move(out)};
            for (std::size_t i = 0; i < table.cells.size(); ++i) {
                const board::TableCell& cell = table.cells[i];
                const CellSpan span = cell.span.value_or(CellSpan{});
                if (span.columns <= 0 || span.rows <= 0 || i / columns >= rows) {
                    continue;
                }
                const std::size_t row = i / columns;
                const std::size_t column = i % columns;
                const std::size_t lastRow = std::min(rows, row + static_cast<std::size_t>(span.rows));
                const std::size_t lastColumn = std::min(columns, column + static_cast<std::size_t>(span.columns));
                const Box2d box{Point2d{xs[column], ys[row]}, Point2d{xs[lastColumn], ys[lastRow]}};
                // Text turned a quarter from the grid wraps to the cell's
                // height rather than its width.
                const Margins margins = cell.margins.value_or(Margins{});
                const double quarter = std::fmod(std::abs((cell.position().angle - grid.angle).degrees()), 180.0);
                const bool vertical = std::abs(quarter - 90.0) < 45.0;
                const double usable = vertical ? box.size().y() - margins.top - margins.bottom : box.size().x() - margins.left - margins.right;
                qicad::Text content = cell.text;
                auto lines = wrapped(content, usable, layer.environment);
                if (!lines) {
                    return std::unexpected(lines.error());
                }
                content.text = std::move(*lines);
                detail::FramedText framed = detail::framedText(content, box, grid, cell.margins);
                framed.placement.angle = cell.position().angle;
                if (auto gathered = gatherLines(framed.text, framed.placement.matrix(), layer); !gathered) {
                    return std::unexpected(gathered.error());
                }
                const auto glyphs = framed.text.brep(layer.environment.fontPaths, layer.environment.useSystemFonts);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                BRep2d letters = placed(glyphs->simplified(), framed.placement.matrix());
                if (cell.knockout.value_or(false)) {
                    // Knockout is of the text alone: its box less its glyphs.
                    const auto measured = framed.text.measure(layer.environment.fontPaths, layer.environment.useSystemFonts);
                    if (!measured) {
                        return std::unexpected(measured.error());
                    }
                    const BRep2d area = placed(measured->box.brep(), framed.placement.matrix() * measured->matrix);
                    letters = letters.loops.empty() ? area : area.subtracted(letters);
                }
                texts.push_back(std::move(letters));
            }
            return joined(std::move(texts));
        }

        // --- Dimensions --------------------------------------------------------
        //
        // Built from their construction as the PCB format describes it: every
        // line drawn with the style's thickness, open two-stroke arrowheads,
        // and the embedded text.

        /// The style's construction defaults, for members a file leaves out.
        constexpr double defaultDimensionThickness = 0.2;
        constexpr double defaultArrowLength = 1.27;
        /// The angle either side of an arrowhead's rearward direction.
        constexpr double arrowHalfAngle = 27.5 * std::numbers::pi / 180.0;

        Vector2d unit(const Vector2d& v) {
            const double length = v.magnitude();
            return length > 0.0 ? v / length : Vector2d{};
        }

        Vector2d turned(const Vector2d& v, double angle) {
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            return {v.x() * c - v.y() * s, v.x() * s + v.y() * c};
        }

        /// A box in the axes of `matrix`, which sets it on the board.
        struct PlacedBox {
            Box2d box;
            Matrix3x3d matrix = Matrix3x3d::identity();
        };

        /// The pieces of the line from `from` to `to` outside `region`.
        std::vector<geo::Line2d> outside(const Point2d& from, const Point2d& to, const PlacedBox& region) {
            const auto invertible = region.matrix.inverse();
            if (!invertible) {
                return {geo::Line2d{from, to}};
            }
            const Matrix3x3d& inverse = *invertible;
            const Point2d a = geo::transformPoint(inverse, from);
            const Point2d b = geo::transformPoint(inverse, to);
            // The run of parameters inside the box, clipped axis by axis.
            double enter = 0.0;
            double leave = 1.0;
            for (std::size_t i = 0; i < 2; ++i) {
                const double delta = b[i] - a[i];
                const double low = region.box.min()[i];
                const double high = region.box.max()[i];
                if (delta == 0.0) {
                    if (a[i] < low || a[i] > high) {
                        return {geo::Line2d{from, to}};
                    }
                    continue;
                }
                double t0 = (low - a[i]) / delta;
                double t1 = (high - a[i]) / delta;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                enter = std::max(enter, t0);
                leave = std::min(leave, t1);
            }
            if (enter >= leave) {
                return {geo::Line2d{from, to}};
            }
            std::vector<geo::Line2d> out;
            const auto at = [&](double t) {
                return from + (to - from) * t;
            };
            if (enter > 0.0) {
                out.push_back({from, at(enter)});
            }
            if (leave < 1.0) {
                out.push_back({at(leave), to});
            }
            return out;
        }

        /// The text frame a leader stops at: a placed rectangle, or a circle.
        struct TextFrame {
            PlacedBox rectangle;
            std::optional<geo::Circle2d> circle;
        };

        /// Where the line from `from` to `to` first meets `frame`'s boundary,
        /// or `to` when it does not.
        Point2d firstHit(const Point2d& from, const Point2d& to, const TextFrame& frame) {
            const Vector2d d = to - from;
            std::optional<double> hit;
            const auto consider = [&](double t) {
                if (t >= 0.0 && t <= 1.0 && (!hit || t < *hit)) {
                    hit = t;
                }
            };
            if (frame.circle) {
                const Vector2d f = from - frame.circle->center;
                const double a = d.x() * d.x() + d.y() * d.y();
                const double b = 2.0 * (f.x() * d.x() + f.y() * d.y());
                const double c = f.x() * f.x() + f.y() * f.y() - frame.circle->radius * frame.circle->radius;
                const double discriminant = b * b - 4.0 * a * c;
                if (a > 0.0 && discriminant >= 0.0) {
                    consider((-b - std::sqrt(discriminant)) / (2.0 * a));
                    consider((-b + std::sqrt(discriminant)) / (2.0 * a));
                }
            } else {
                const Matrix3x3d inverse = frame.rectangle.matrix.inverse().value_or(Matrix3x3d::identity());
                const Point2d a = geo::transformPoint(inverse, from);
                const Point2d b = geo::transformPoint(inverse, to);
                const Box2d& box = frame.rectangle.box;
                for (std::size_t i = 0; i < 2; ++i) {
                    const double delta = b[i] - a[i];
                    if (delta == 0.0) {
                        continue;
                    }
                    for (const double side : {box.min()[i], box.max()[i]}) {
                        const double t = (side - a[i]) / delta;
                        const double other = a[1 - i] + (b[1 - i] - a[1 - i]) * t;
                        if (other >= box.min()[1 - i] && other <= box.max()[1 - i]) {
                            consider(t);
                        }
                    }
                }
            }
            return hit ? from + d * *hit : to;
        }

        /// The dimension's lines, before they are stroked.
        struct DimensionLines {
            std::vector<geo::Line2d> lines;
            std::optional<geo::Circle2d> circle;  ///< A circular text frame.

            /// An open arrowhead with its tip at `tip`, its strokes running
            /// back along `rearward`.
            void arrow(const Point2d& tip, const Vector2d& rearward, double length) {
                const Vector2d back = unit(rearward) * length;
                lines.push_back({tip, tip + turned(back, arrowHalfAngle)});
                lines.push_back({tip, tip + turned(back, -arrowHalfAngle)});
            }
        };

        /// The text of a dimension, placed: its measured box, set on the board.
        Result<PlacedBox> textBox(const board::TextItem& text, const Environment& environment) {
            const auto measured = text.text.measure(environment.fontPaths, environment.useSystemFonts);
            if (!measured) {
                return std::unexpected(measured.error());
            }
            return PlacedBox{measured->box, text.position().matrix() * measured->matrix};
        }

        /// `box` enlarged by `x` on each side across and `y` on each side up
        /// and down (inset where negative).
        PlacedBox enlarged(PlacedBox box, double x, double y) {
            box.box = Box2d{box.box.min() - Vector2d{x, y}, box.box.max() + Vector2d{x, y}};
            return box;
        }

        double textPen(const qicad::Text& text) { return detail::textPen(text); }

        double textPen(const board::TextItem& text) { return detail::textPen(text.text); }

        /// The text angle that reads along `direction`, turned upright.
        double uprightAngle(const Vector2d& direction) {
            const double a = std::atan2(direction.y(), direction.x()) * 180.0 / std::numbers::pi;
            double angle = std::fmod(360.0 - a, 360.0);
            if (angle < 0.0) {
                angle += 360.0;
            }
            return angle > 90.0 && angle <= 270.0 ? angle - 180.0 : angle;
        }

        /// A linear dimension's crossbar and the side its height puts it on.
        struct Crossbar {
            Point2d start;
            Point2d end;
            Vector2d normal;
        };

        Crossbar crossbar(const board::DimensionItem& dimension, const Point2d& p, const Point2d& q) {
            const double height = dimension.height.value_or(0.0);
            if (dimension.type == board::DimensionType::Aligned) {
                const Vector2d d = q - p;
                const Vector2d normal = unit(Vector2d{-d.y(), d.x()});
                return {p + normal * height, q + normal * height, normal};
            }
            if (dimension.orientation.value_or(0) == 1) {
                return {{p.x() + height, p.y()}, {p.x() + height, q.y()}, {1.0, 0.0}};
            }
            return {{p.x(), p.y() + height}, {q.x(), p.y() + height}, {0.0, 1.0}};
        }

        /// A dimension's text as drawn: its string regenerated from the
        /// measurement, or for a leader from its override (by default
        /// "Leader"), and, for linear dimensions not placed by hand, its
        /// anchor and angle from the construction.
        board::TextItem drawnText(const board::DimensionItem& dimension, const board::DimensionStyle& style, const Point2d& p, const Point2d& q) {
            board::TextItem text = *dimension.text;
            const bool linear = dimension.type == board::DimensionType::Aligned || dimension.type == board::DimensionType::Orthogonal;
            if (linear || dimension.type == board::DimensionType::Radial) {
                double measured = (q - p).magnitude();
                if (dimension.type == board::DimensionType::Orthogonal) {
                    measured = dimension.orientation.value_or(0) == 1 ? std::abs(q.y() - p.y()) : std::abs(q.x() - p.x());
                }
                text.text.text = detail::dimensionValue(dimension.format.value_or(board::DimensionFormat{}), measured);
            } else if (dimension.type == board::DimensionType::Leader) {
                board::DimensionFormat format = dimension.format.value_or(board::DimensionFormat{});
                format.overrideValue = format.overrideValue.value_or("Leader");
                text.text.text = detail::dimensionValue(format, 0.0);
            }
            if (dimension.type == board::DimensionType::Radial && style.keepTextAligned.value_or(true)) {
                // Along the leader's run from its knee to the text, to the
                // nearest degree.
                const Point2d knee = q + unit(q - p) * dimension.leaderLength.value_or(0.0);
                const double angle = std::round(uprightAngle(text.position().position - knee));
                text.setPosition(geo::RigidTransform{text.position().position, geo::Angled::degrees(angle)});
            }
            const std::int64_t mode = style.textPositionMode.value_or(0);
            if (!linear || mode == 2) {
                return text;
            }
            const Crossbar bar = crossbar(dimension, p, q);
            const Point2d middle = (bar.start + bar.end) / 2.0;
            const Vector2d c = (q - p) / 2.0;
            const double offset = text.text.font.height.value_or(0.0) + textPen(text);
            Point2d centre = middle;
            if (mode == 0) {
                if (dimension.type == board::DimensionType::Aligned) {
                    // Turned +90 degrees, +x toward -y, when c points right;
                    // -90 when it points left; by the sign of -c.y when it
                    // points neither way.
                    double r = c.x() > 0.0 ? 90.0 : c.x() < 0.0 ? -90.0 : 90.0 * (c.y() < 0.0 ? 1.0 : c.y() > 0.0 ? -1.0 : 0.0);
                    r *= -std::numbers::pi / 180.0;
                    centre = bar.start + c + unit(turned(c, r)) * offset;
                } else {
                    centre = middle + (dimension.orientation.value_or(0) == 1 ? Vector2d{-offset, 0.0} : Vector2d{0.0, -offset});
                }
            }
            double angle = text.position().angle.degrees();
            if (style.keepTextAligned.value_or(true)) {
                if (dimension.type == board::DimensionType::Aligned) {
                    angle = uprightAngle(c);
                } else {
                    // By half the crossbar, not of the measured points.
                    const Vector2d half = (bar.end - bar.start) / 2.0;
                    angle = std::abs(half.x()) > std::abs(half.y()) ? 0.0 : 90.0;
                }
            }
            text.setPosition(geo::RigidTransform{centre, geo::Angled::degrees(angle)});
            return text;
        }

        Result<BRep2d> dimensionCopper(const board::DimensionItem& dimension, const CopperLayer& layer);

        Result<BRep2d> copperOf(const board::DimensionItem& dimension, const CopperLayer& layer) {
            if (dimension.layer != layer.name) {
                return BRep2d{};
            }
            if (!layer.scaled()) {
                return dimensionCopper(dimension, layer);
            }
            // A scaled footprint moves the measured points, and scales the
            // text as other text; the dimension's own lengths are kept.
            board::DimensionItem moved = dimension;
            const Matrix3x3d matrix = layer.footprint->matrix();
            for (auto& element : moved.points) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    *point = geo::transformPoint(matrix, *point);
                }
            }
            if (moved.text) {
                moved.text->text = scaledText(moved.text->text, layer.footprint->scale);
                moved.text->setPosition(boardPlacement(moved.text->position(), *layer.footprint));
            }
            return dimensionCopper(moved, boardLayer(layer)).transform([&](BRep2d shape) { return backFromBoard(std::move(shape), layer); });
        }

        Result<BRep2d> dimensionCopper(const board::DimensionItem& dimension, const CopperLayer& layer) {
            std::vector<Point2d> points;
            for (const auto& element : dimension.points) {
                if (const auto* point = qicad::getIf<Point2d>(&element)) {
                    points.push_back(*point);
                }
            }
            if (points.size() < 2) {
                return BRep2d{};
            }
            const board::DimensionStyle style = dimension.style.value_or(board::DimensionStyle{});
            const double thickness = style.thickness.value_or(defaultDimensionThickness);
            const double arrowLength = style.arrowLength.value_or(defaultArrowLength);
            const double offset = style.extensionOffset.value_or(0.0);
            const double overshoot = style.extensionHeight.value_or(defaultArrowLength * std::sin(arrowHalfAngle));
            const bool outward = style.arrowDirection.value_or(board::ArrowDirection::Outward) == board::ArrowDirection::Outward;
            const std::int64_t textMode = style.textPositionMode.value_or(0);
            const Point2d p = points[0];
            const Point2d q = points[1];

            // The text as drawn; a centre mark has none.
            std::optional<board::TextItem> text;
            if (dimension.type != board::DimensionType::Center && dimension.text) {
                text = drawnText(dimension, style, p, q);
                text->text = shown(text->text, layer);
            }
            std::optional<PlacedBox> textArea;
            if (text) {
                auto area = textBox(*text, layer.environment);
                if (!area) {
                    return std::unexpected(area.error());
                }
                textArea = *area;
            }
            // The rectangle text breaks lines around: its bounds widened by
            // half its width on each side, and on each side up and down by
            // its pen (an aligned dimension's inset by it).
            const auto exclusion = [&]() -> std::optional<PlacedBox> {
                if (!textArea) {
                    return std::nullopt;
                }
                const double pen = textPen(*text);
                return enlarged(*textArea, textArea->box.size().x() / 2.0, dimension.type == board::DimensionType::Aligned ? -pen : pen);
            };

            DimensionLines drawing;
            switch (dimension.type) {
                case board::DimensionType::Aligned:
                case board::DimensionType::Orthogonal: {
                    const double height = dimension.height.value_or(0.0);
                    const Crossbar bar = crossbar(dimension, p, q);
                    const Point2d a = bar.start;
                    const Point2d b = bar.end;
                    const Vector2d normal = bar.normal;
                    // Extension lines: from a gap at each feature point to past
                    // the crossbar.
                    const Vector2d side = normal * (height < 0.0 ? -1.0 : 1.0);
                    for (const auto& [feature, onBar] : {std::pair{p, a}, std::pair{q, b}}) {
                        const Vector2d toBar = onBar - feature;
                        const Vector2d direction = toBar.magnitude() > 0.0 ? unit(toBar) : side;
                        const double length = toBar.magnitude() - offset + overshoot;
                        const Point2d start = feature + direction * offset;
                        drawing.lines.push_back({start, start + direction * length});
                    }
                    // The crossbar, broken around inline text.
                    if (textMode == 1 && exclusion()) {
                        for (const auto& piece : outside(a, b, *exclusion())) {
                            drawing.lines.push_back(piece);
                        }
                    } else {
                        drawing.lines.push_back({a, b});
                    }
                    const Vector2d along = unit(b - a);
                    if (outward) {
                        drawing.arrow(a, along, arrowLength);
                        drawing.arrow(b, -along, arrowLength);
                    } else {
                        drawing.arrow(a, -along, arrowLength);
                        drawing.arrow(b, along, arrowLength);
                        drawing.lines.push_back({a, a - along * (2.0 * arrowLength)});
                        drawing.lines.push_back({b, b + along * (2.0 * arrowLength)});
                    }
                    break;
                }
                case board::DimensionType::Leader: {
                    // The frame: the text's bounds enlarged by half its width
                    // across and twice its pen up and down, or the circle in it.
                    TextFrame frame;
                    const std::int64_t frameType = style.textFrame.value_or(0);
                    if (textArea) {
                        frame.rectangle = enlarged(*textArea, textArea->box.size().x() / 2.0, 2.0 * textPen(*text));
                        if (frameType == 2) {
                            const Point2d centre = geo::transformPoint(frame.rectangle.matrix, (frame.rectangle.box.min() + frame.rectangle.box.max()) / 2.0);
                            const double scale = geo::transformDirection(frame.rectangle.matrix, Vector2d{1.0, 0.0}).magnitude();
                            frame.circle = geo::Circle2d{centre, (frame.rectangle.box.size().x() / 2.0 - textPen(*text) / 2.0) * scale};
                        }
                    }
                    const Vector2d direction = unit(q - p);
                    const Point2d start = p + direction * offset;
                    drawing.arrow(start, direction, arrowLength);
                    const Point2d first = textArea ? firstHit(start, q, frame) : q;
                    drawing.lines.push_back({start, first});
                    if (textArea && first == q) {
                        drawing.lines.push_back({q, firstHit(q, text->position().position, frame)});
                    }
                    if (textArea && frameType == 1) {
                        const auto& r = frame.rectangle;
                        const Point2d corners[] = {geo::transformPoint(r.matrix, r.box.min()), geo::transformPoint(r.matrix, Point2d{r.box.max().x(), r.box.min().y()}),
                                                   geo::transformPoint(r.matrix, r.box.max()), geo::transformPoint(r.matrix, Point2d{r.box.min().x(), r.box.max().y()})};
                        for (std::size_t i = 0; i < 4; ++i) {
                            drawing.lines.push_back({corners[i], corners[(i + 1) % 4]});
                        }
                    } else if (frame.circle) {
                        drawing.circle = frame.circle;
                    }
                    break;
                }
                case board::DimensionType::Radial: {
                    drawing.lines.push_back({p - Vector2d{arrowLength, 0.0}, p + Vector2d{arrowLength, 0.0}});
                    drawing.lines.push_back({p - Vector2d{0.0, arrowLength}, p + Vector2d{0.0, arrowLength}});
                    const Vector2d away = unit(q - p);
                    const Point2d knee = q + away * dimension.leaderLength.value_or(0.0);
                    std::vector<geo::Line2d> leader{{q, knee}};
                    if (textArea) {
                        leader.push_back({knee, text->position().position});
                    }
                    for (const auto& segment : leader) {
                        if (const auto region = exclusion()) {
                            for (const auto& piece : outside(segment.start, segment.end, *region)) {
                                drawing.lines.push_back(piece);
                            }
                        } else {
                            drawing.lines.push_back(segment);
                        }
                    }
                    drawing.arrow(q, away, arrowLength);
                    break;
                }
                case board::DimensionType::Center: {
                    const Vector2d v = q - p;
                    const Vector2d across{-v.y(), v.x()};
                    drawing.lines.push_back({p - v, p + v});
                    drawing.lines.push_back({p - across, p + across});
                    break;
                }
            }

            std::vector<BRep2d> parts;
            for (const auto& line : drawing.lines) {
                parts.push_back(line.strokeBrep(thickness));
            }
            if (drawing.circle) {
                parts.push_back(drawing.circle->strokeBrep(thickness));
            }
            if (text) {
                auto glyphs = text->brep(layer.environment);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                if (auto gathered = gatherLines(text->text, text->position().matrix(), layer); !gathered) {
                    return std::unexpected(gathered.error());
                }
                parts.push_back(glyphs->simplified());
            }
            return joined(std::move(parts));
        }

        /// The net of an item, if it has one.
        template <class T>
        std::optional<NetName> netOf(const T& item) {
            if constexpr (HasNet<T>) {
                return item.net;
            } else {
                return std::nullopt;
            }
        }

        // `remove_unused_layers` takes a via's or plated pad's land off a
        // layer where nothing connects to it.  The ends of the span stay
        // with `keep_end_layers`, and the layers in `zone_layer_connections`
        // always; a via's `start_end_only` decides alone.
        //
        // Whether a land is flashed and whether it is conditional are apart:
        // a conditional land offers only its hole when another land is
        // tested against it, though `zone_layer_connections` keeps it, and
        // an intermediate `start_end_only` layer offers its hole too.

        bool listed(const StringList& layers, const CopperLayer& layer) {
            return std::ranges::find(layers, layer.name) != layers.end();
        }

        /// Whether `via`'s land on `layer` depends on what connects to it.
        bool conditional(const board::ViaItem& via, const CopperLayer& layer) {
            if (via.startEndOnly.value_or(false) || (via.removeUnusedLayers.value_or(false) && via.keepEndLayers.value_or(false))) {
                return !spanEnd(via, layer);
            }
            return via.removeUnusedLayers.value_or(false);
        }

        /// Whether `pad`'s land on `layer` depends on what connects to it.
        /// Only plated through-hole pads have such lands, and
        /// `keep_end_layers` keeps F.Cu and B.Cu.
        bool conditional(const board::PadItem& pad, const CopperLayer& layer) {
            return pad.type == board::PadType::ThroughHole && pad.removeUnusedLayers.value_or(false) && !(layer.outer() && pad.keepEndLayers.value_or(false));
        }

        /// Whether the land of `via` on `layer` goes when nothing connects to it.
        bool removable(const board::ViaItem& via, const CopperLayer& layer) {
            return !via.startEndOnly.value_or(false) && conditional(via, layer) && !listed(via.zoneLayerConnections, layer);
        }

        /// Whether the land of `pad` on `layer` goes when nothing connects to
        /// it, on the layers it lists.
        bool removable(const board::PadItem& pad, const CopperLayer& layer) {
            return conditional(pad, layer) && !listed(pad.zoneLayerConnections, layer);
        }

        template <class T>
        bool removable(const T&, const CopperLayer&) {
            return false;
        }

        /// Whether the boxes `a` and `b` share a point.
        bool meet(const Box2d& a, const Box2d& b) {
            return !(a.max().x() < b.min().x() || b.max().x() < a.min().x() || a.max().y() < b.min().y() || b.max().y() < a.min().y());
        }

        /// Whether `a`, whose box is `boxA`, and `b` share some area.
        bool overlap(const BRep2d& a, const Box2d& boxA, const BRep2d& b) {
            if (a.loops.empty() || b.loops.empty() || !meet(boxA, b.boundingBox())) {
                return false;
            }
            return !a.intersected(b).loops.empty();
        }

        /// The drilled hole of `via`, in the board's frame.
        BRep2d holeOf(const board::ViaItem& via) {
            const double radius = via.drill.value_or(0.0) / 2.0;
            return radius > 0.0 ? geo::Circle2d{via.position().position, radius}.brep() : BRep2d{};
        }

        /// The drilled hole of `pad`, in its footprint's frame: a disc, or an
        /// oval slot turned with the pad, centred on the pad whatever the
        /// drill's offset.  Backdrills do not widen it.  In a scaled
        /// footprint the drill is scaled by scaledDrillSize().
        BRep2d holeOf(const board::PadItem& pad, const CopperLayer& layer) {
            if (!pad.drill) {
                return {};
            }
            geo::RigidTransform position = pad.position();
            if (layer.scaled()) {
                position = boardPlacement(pad.position(), *layer.footprint);
            }
            const Vector2d size = scaledDrillSize(pad, layer.scaled() ? layer.footprint->scale : Vector2d{1.0, 1.0});
            const Point2d at{};
            BRep2d hole;
            if (pad.drill->oval) {
                const Vector2d half = size / 2.0;
                if (half.x() > 0.0 && half.y() > 0.0) {
                    hole = geo::RoundBox2d{Box2d{at - half, at + half}, std::min(half.x(), half.y())}.brep();
                }
            } else if (const double radius = size.x() / 2.0; radius > 0.0) {
                hole = geo::Circle2d{at, radius}.brep();
            }
            hole = placed(std::move(hole), position.matrix());
            return layer.scaled() ? backFromBoard(std::move(hole), layer) : hole;
        }

        /// The hole drilled through `value` on `layer`, in the frame `layer`
        /// places on the board: a via's on the layers it spans, a pad's on
        /// every layer; other items have none.
        BRep2d drilled(const board::ViaItem& via, const CopperLayer& layer) {
            return spans(via, layer) ? holeOf(via) : BRep2d{};
        }

        BRep2d drilled(const board::PadItem& pad, const CopperLayer& layer) {
            return holeOf(pad, layer);
        }

        template <class T>
        BRep2d drilled(const T&, const CopperLayer&) {
            return {};
        }

        /// The box around holeOf(via), if it has a hole.
        std::optional<Box2d> holeBox(const board::ViaItem& via) {
            const double radius = via.drill.value_or(0.0) / 2.0;
            if (!(radius > 0.0)) {
                return std::nullopt;
            }
            const Point2d at = via.position().position;
            return Box2d{at - radius, at + radius};
        }

        /// The box around holeOf(pad), in its footprint's frame, if it has a
        /// hole.
        std::optional<Box2d> holeBox(const board::PadItem& pad) {
            if (!pad.drill) {
                return std::nullopt;
            }
            const double radius = pad.drill->diameter.value_or(0.0) / 2.0;
            const Vector2d half =
                pad.drill->oval ? Vector2d{pad.drill->width.value_or(0.0) / 2.0, pad.drill->height.value_or(0.0) / 2.0} : Vector2d{radius, radius};
            if (!(half.x() > 0.0 && half.y() > 0.0)) {
                return std::nullopt;
            }
            return Box2d{half * -1.0, half}.transformed(pad.position().matrix()).boundingBox();
        }

        /// What a via or pad offers a connection on `layer`: its land, or,
        /// where that land is conditional, only its hole, so that no two
        /// conditional lands keep each other.
        Result<BRep2d> connectingCopper(const board::ViaItem& via, const CopperLayer& layer) {
            if (!spans(via, layer)) {
                return BRep2d{};
            }
            if (conditional(via, layer)) {
                return holeOf(via);
            }
            return copperOf(via, layer);
        }

        Result<BRep2d> connectingCopper(const board::PadItem& pad, const CopperLayer& layer) {
            if (!detail::takesLayer(pad.layers, layer.name)) {
                return BRep2d{};
            }
            if (conditional(pad, layer)) {
                return holeOf(pad, layer);
            }
            return copperOf(pad, layer);
        }

        template <class T>
        Result<BRep2d> connectingCopper(const T& value, const CopperLayer& layer) {
            return copperOf(value, layer);
        }

        // Whether a via or pad offers only its hole on `layer` and the hole,
        // moved into the board's frame, cannot reach `box`: told from the
        // hole's box, without drawing the hole.

        bool holeMisses(const board::ViaItem& via, const CopperLayer& layer, const Box2d& box) {
            if (!spans(via, layer) || !conditional(via, layer)) {
                return false;
            }
            const auto hole = holeBox(via);
            return !hole || !meet(*hole, box);
        }

        /// `layer` is for the pad's footprint.
        bool holeMisses(const board::PadItem& pad, const CopperLayer& layer, const Box2d& box) {
            if (!detail::takesLayer(pad.layers, layer.name) || !conditional(pad, layer)) {
                return false;
            }
            if (layer.scaled()) {
                const BRep2d hole = placed(holeOf(pad, layer), layer.frame);
                return hole.loops.empty() || !meet(hole.boundingBox(), box);
            }
            const auto hole = holeBox(pad);
            return !hole || !meet(hole->transformed(layer.frame).boundingBox(), box);
        }

        template <class T>
        bool holeMisses(const T&, const CopperLayer&, const Box2d&) {
            return false;
        }

        /// The name of a net, "" for the unconnected net or none.
        std::string_view netName(const std::optional<NetName>& net) {
            return net ? std::string_view{net->name} : std::string_view{};
        }

        template <class T>
        concept Track = std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem> || std::is_same_v<T, board::ViaItem>;

        /// The smallest box holding `a` and `b`.
        Box2d around(const Box2d& a, const Box2d& b) {
            return {
                {std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                {std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        /// A box that overlaps every other, for copper that cannot be bounded.
        Box2d anywhere() {
            const double nan = std::numeric_limits<double>::quiet_NaN();
            return {{nan, nan}, {nan, nan}};
        }

        /// The box around `shape`, or none when it is empty.
        std::optional<Box2d> boxOf(const BRep2d& shape) {
            return shape.loops.empty() ? std::nullopt : std::optional{shape.boundingBox()};
        }

        // A box, in the item's parent's frame, around the copper a track,
        // routed arc, via or pad offers a connection on any copper layer
        // (see connectingCopper()).

        Box2d connectingBox(const board::SegmentItem& segment, const Environment& environment) {
            return segment.boundingBox(environment).value_or(anywhere());
        }

        Box2d connectingBox(const board::TrackArcItem& track, const Environment& environment) {
            return track.boundingBox(environment).value_or(anywhere());
        }

        Box2d connectingBox(const board::ViaItem& via, const Environment& environment) {
            const Box2d box = via.boundingBox(environment).value_or(anywhere());
            const auto hole = holeBox(via);
            return hole ? around(box, *hole) : box;
        }

        /// The pad's box, which covers each outline of its padstack, with
        /// its hole's; and since curved primitives' strokes are drawn only
        /// close to the true curves, each custom outline's copper as drawn.
        Box2d connectingBox(const board::PadItem& pad, const Environment& environment) {
            const auto bounded = pad.boundingBox(environment);
            if (!bounded) {
                return anywhere();
            }
            Box2d box = *bounded;
            const auto add = [&](const std::optional<Box2d>& more) {
                if (more) {
                    box = around(box, *more);
                }
            };
            add(holeBox(pad));
            const detail::PadOutline own = detail::padOutline(pad);
            const auto addCustom = [&](const detail::PadOutline& outline) {
                if (outline.shape == board::PadShape::Custom) {
                    add(boxOf(placed(padOutlineCopper(outline, pad.position().matrix()), pad.position().matrix())));
                }
            };
            addCustom(own);
            if (pad.padstack) {
                for (const auto& record : pad.padstack->layers) {
                    addCustom(detail::layerOutline(record, own));
                }
            }
            return box;
        }

    }  // namespace

    geo::BRep2d detail::filledPart(const board::FilledPolygon& polygon) {
        return withoutJogs(closedLoops(polygon.shape), fillTolerance).simplified(fillTolerance);
    }

    std::optional<board::TextItem> detail::drawnDimensionText(const board::DimensionItem& dimension) {
        std::vector<Point2d> points;
        for (const auto& element : dimension.points) {
            if (const auto* point = qicad::getIf<Point2d>(&element)) {
                points.push_back(*point);
            }
        }
        if (points.size() < 2 || dimension.type == board::DimensionType::Center || !dimension.text) {
            return std::nullopt;
        }
        return drawnText(dimension, dimension.style.value_or(board::DimensionStyle{}), points[0], points[1]);
    }

    /// The board's tracks, routed arcs, vias and footprint pads, by net, each
    /// with a box around the copper it offers a connection on any copper
    /// layer, so that layer removal tests a land only against the copper
    /// near it.
    struct detail::CopperIndex {
        /// A top-level item, or the child of a footprint.
        struct Part {
            std::size_t item;
            std::optional<std::size_t> child;
        };

        /// The parts on one net, and a tree of their boxes, by index.
        struct Net {
            std::vector<Part> parts;
            geo::BoxTree2d boxes;
        };

        /// By name, "" for the unconnected net.
        std::map<std::string, Net, std::less<>> nets;
    };

    namespace {

        std::shared_ptr<const detail::CopperIndex> copperIndex(std::span<const board::Item> items, const Environment& environment) {
            struct Gathered {
                std::vector<detail::CopperIndex::Part> parts;
                std::vector<Box2d> boxes;
            };

            std::map<std::string, Gathered, std::less<>> nets;
            const auto add = [&](const std::optional<NetName>& net, detail::CopperIndex::Part part, const Box2d& box) {
                auto found = nets.find(netName(net));
                if (found == nets.end()) {
                    found = nets.try_emplace(std::string{netName(net)}).first;
                }
                found->second.parts.push_back(part);
                found->second.boxes.push_back(box);
            };
            for (std::size_t i = 0; i < items.size(); ++i) {
                qicad::visit(
                    [&](const auto& value) {
                        using T = std::decay_t<decltype(value)>;
                        if constexpr (Track<T>) {
                            add(value.net, {i, std::nullopt}, connectingBox(value, environment));
                        } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                            const Matrix3x3d matrix = value.transform().matrix();
                            for (std::size_t k = 0; k < value.footprint.items.size(); ++k) {
                                if (const auto* pad = qicad::getIf<board::PadItem>(&value.footprint.items[k])) {
                                    add(pad->net, {i, k}, connectingBox(*pad, environment).transformed(matrix).boundingBox());
                                }
                            }
                        }
                    },
                    items[i]);
            }
            auto out = std::make_shared<detail::CopperIndex>();
            for (auto& [name, net] : nets) {
                out->nets.try_emplace(name, detail::CopperIndex::Net{std::move(net.parts), geo::BoxTree2d{net.boxes}});
            }
            return out;
        }

        /// The identifier of `item` in the board's list; zero when it has none.
        ItemId idOf(const board::Item& item) {
            return qicad::visit(
                [](const auto& value) -> ItemId {
                    if constexpr (requires { requires std::is_same_v<std::remove_cvref_t<decltype(value.id)>, ItemId>; }) {
                        return value.id;
                    } else {
                        return {};
                    }
                },
                item);
        }

        /// Whether `a` and `b` are the one item, though one may have its text expanded.
        bool sameItem(const board::Item& a, const board::Item& b) {
            const ItemId id = idOf(a);
            return &a == &b || (id.value != 0 ? id == idOf(b) : a == b);
        }

        /// Whether a track, routed arc, via or pad of `index`, other than the
        /// land's own item and on its net (the unconnected net counting as
        /// one), shares some area with `land` on `layer`.  `self` is the
        /// top-level item the land belongs to, and `child` its index in a
        /// footprint.
        bool connected(const BRep2d& land, const std::optional<NetName>& net, std::span<const board::Item> items, const detail::CopperIndex& index,
                       const board::Item& self, std::optional<std::size_t> child, const CopperLayer& layer) {
            const auto found = index.nets.find(netName(net));
            if (found == index.nets.end() || land.loops.empty()) {
                return false;
            }
            const Box2d box = land.boundingBox();
            const auto touches = [&](const Result<BRep2d>& shape) {
                return shape && overlap(land, box, *shape);
            };
            const auto& parts = found->second.parts;
            // Only copper whose box meets the land's can share area with it;
            // a nanometre more allows for rounding.
            const Box2d near{box.min() - 1e-6, box.max() + 1e-6};
            return found->second.boxes.anyOverlapping(near, [&](std::size_t k) {
                const auto& part = parts[k];
                const board::Item& item = items[part.item];
                const bool same = sameItem(item, self);
                return qicad::visit(
                    [&](const auto& value) {
                        using T = std::decay_t<decltype(value)>;
                        if constexpr (Track<T>) {
                            return !same && !holeMisses(value, layer, near) && touches(connectingCopper(value, layer));
                        } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                            if (same && child == part.child) {
                                return false;
                            }
                            const CopperLayer within = inFootprint(layer, value);
                            const Matrix3x3d& matrix = within.frame;
                            const auto& pad = qicad::get<board::PadItem>(value.footprint.items[*part.child]);
                            return !holeMisses(pad, within, near) &&
                                   touches(connectingCopper(pad, within).transform([&](BRep2d s) { return placed(std::move(s), matrix); }));
                        } else {
                            return false;
                        }
                    },
                    item);
            });
        }

    }  // namespace

std::string detail::dimensionValue(const board::DimensionFormat& format, double measured) {
        const double nanometres = std::round(measured * 1e6);
        const std::int64_t units = format.units.value_or(3);
        double value = nanometres / 1e6;
        std::string unitName = "mm";
        int setIndex = 2;
        if (units == 0) {
            value = nanometres / 25.4e6;
            unitName = "in";
            setIndex = 0;
        } else if (units == 1) {
            value = nanometres / 25400.0;
            unitName = "mils";
            setIndex = 1;
        }
        // Codes 6 to 9 are digits by unit: inches, mils, millimetres.
        static constexpr int unitDigits[4][3] = {{2, 0, 1}, {3, 1, 2}, {4, 2, 3}, {5, 3, 4}};
        const std::int64_t precision = std::clamp<std::int64_t>(format.precision.value_or(4), 0, 9);
        const int digits = precision <= 5 ? static_cast<int>(precision) : unitDigits[precision - 6][setIndex];
        std::string number;
        if (format.overrideValue) {
            number = *format.overrideValue;
        } else {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.*f", digits, value);
            number = buffer;
            if (number == "-0" || (number.starts_with("-") && std::strtod(number.c_str(), nullptr) == 0.0)) {
                number.erase(0, 1);
            }
            if (format.suppressZeroes.value_or(false) && number.find('.') != std::string::npos) {
                while (number.ends_with('0')) {
                    number.pop_back();
                }
                if (number.ends_with('.')) {
                    number.pop_back();
                }
            }
        }
        const std::int64_t unitsFormat = format.unitsFormat.value_or(0);
        if (unitsFormat == 1) {
            number += " " + unitName;
        } else if (unitsFormat == 2) {
            number += " (" + unitName + ")";
        }
        return format.prefix.value_or("") + number + format.suffix.value_or("");
    }

    double detail::textPen(const qicad::Text& text) {
        const auto& font = text.font;
        const double width = std::abs(font.width.value_or(font.height.value_or(0.0)));
        const double height = std::abs(font.height.value_or(font.width.value_or(0.0)));
        double pen = 0.0;
        if (font.thickness && *font.thickness > 1e-6) {
            pen = *font.thickness;
        } else {
            pen = std::round(width / (font.bold.value_or(false) ? 5.0 : 8.0) * 1e6) / 1e6;
        }
        return std::min(pen, std::min(width, height) / 4.0);
    }

    Result<std::optional<BRep2d>> detail::barcodeText(const board::BarcodeItem& b, const Environment& environment, const Vector2d& scale) {
        const std::string content = b.text.value_or("");
        const double height = std::max(b.textHeight.value_or(0.0), 0.0);
        if (b.hide.value_or(false) || content.empty() || !(height > 0.0)) {
            return std::optional<BRep2d>{};
        }
        qicad::Text text;
        text.text = content;
        text.font.height = height * scale.y();
        text.font.width = height * scale.x();
        text.font.thickness = std::round(height / 8.0 * (scale.x() + scale.y()) / 2.0 * 1e6) / 1e6;  // to the nearest nanometre
        auto glyphs = text.brep(environment.fontPaths, environment.useSystemFonts);
        if (!glyphs) {
            return std::unexpected(glyphs.error());
        }
        BRep2d drawn = glyphs->simplified();
        if (drawn.loops.empty()) {
            return std::optional<BRep2d>{};
        }
        const Box2d box = drawn.boundingBox();
        const double top = b.size.y() / 2.0 + 1.0;
        drawn.transform(geo::translationMatrix(Vector2d{-(box.min().x() + box.max().x()) / 2.0, top - box.min().y()}));
        return std::optional<BRep2d>{std::move(drawn)};
    }

    geo::BRep2d detail::placedShape(geo::BRep2d shape, const Matrix3x3d& matrix) {
        return placed(std::move(shape), matrix);
    }

    geo::BRep2d detail::joinedShapes(std::vector<geo::BRep2d> parts) {
        return joined(std::move(parts));
    }

    bool detail::sameDashRatios(const std::optional<board::Setup>& a, const std::optional<board::Setup>& b) {
        const DashRatios x = dashRatios(a);
        const DashRatios y = dashRatios(b);
        return x.dash == y.dash && x.gap == y.gap;
    }

    std::vector<std::string> detail::copperStack(const Board& board) {
        std::vector<std::string> out;
        for (const auto& layer : board.layers()) {
            if (layer.name.ends_with(".Cu")) {
                out.push_back(layer.name);
            }
        }
        return out;
    }

    Matrix3x3d detail::footprintFrame(const board::FootprintInstanceItem& footprint) {
        static const Environment environment;
        const CopperLayer on{"", {}, environment, {}, Matrix3x3d::identity(), 1.0, std::nullopt, nullptr, nullptr};
        return inFootprint(on, footprint).frame;
    }

    std::vector<Point2d> detail::padLandCentres(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const std::vector<std::string>& stack) {
        static const Environment environment;
        const detail::PadOutline own = detail::padOutline(pad);
        std::vector<Point2d> out;
        for (const std::string& name : stack) {
            const CopperLayer layer = inFootprint(CopperLayer{name, stack, environment, {}, Matrix3x3d::identity(), 1.0, std::nullopt, nullptr, nullptr}, footprint);
            if (!detail::takesLayer(pad.layers, layer.name)) {
                continue;
            }
            const board::PadstackLayer* record = padstackRecord(pad, layer);
            const detail::PadOutline outline = record ? detail::layerOutline(*record, own) : own;
            // Placed as copperOf() places the land, its offset in the pad's own axes, though a drill
            // covers it.
            if (!layer.scaled()) {
                out.push_back(geo::transformPoint(layer.frame * pad.position().matrix(), outline.offset));
            } else {
                const Vector2d factors = detail::padScaleFactors(outline.shape, layer.footprint->scale, pad.position().angle);
                const Point2d offset{outline.offset.x() * factors.x(), outline.offset.y() * factors.y()};
                out.push_back(geo::transformPoint(boardPlacement(pad.position(), *layer.footprint).matrix(), offset));
            }
        }
        return out;
    }

    geo::BRep2d detail::zoneOutline(const board::ZoneItem& zone) {
        if (zone.polygons.empty()) {
            return {};
        }
        const auto region = [](const board::ZonePolygon& polygon) { return withoutJogs(closedLoops(polygon.shape), fillTolerance).simplified(fillTolerance); };
        std::vector<BRep2d> cutouts;
        for (std::size_t i = 1; i < zone.polygons.size(); ++i) {
            cutouts.push_back(region(zone.polygons[i]));
        }
        return region(zone.polygons.front()).subtracted(joined(std::move(cutouts), fillTolerance), fillTolerance);
    }

    Point2d detail::graphicPosition(const board::ShapeItem& graphic) {
        const std::optional<Point2d> centre = qicad::visit(
            [](const auto& shape) -> std::optional<Point2d> {
                if constexpr (requires { shape.center; }) {
                    return Point2d(shape.center);
                } else {
                    return std::nullopt;
                }
            },
            graphic.shape);
        const Matrix3x3d frame = graphic.position().matrix();
        if (centre) {
            return geo::transformPoint(frame, *centre);
        }
        if (const auto* round = qicad::getIf<geo::RoundBox2d>(&graphic.shape)) {
            return geo::transformPoint(frame, round->box.start);
        }
        const BRep2d edges = placed(graphicEdges(graphic.shape), frame);
        return edges.loops.empty() || edges.loops.front().edges.empty() ? graphic.position().position : BRep2d::startPoint(edges.loops.front().edges.front());
    }

    BRep2d detail::graphicPath(const board::ShapeItem& graphic) {
        return placed(graphicEdges(graphic.shape), graphic.position().matrix());
    }

    std::vector<Point2d> detail::graphicAnchors(const board::ShapeItem& graphic, const Matrix3x3d& holder) {
        const Matrix3x3d frame = holder * graphic.position().matrix();
        const auto onBoard = [&](const std::vector<Point2d>& points) {
            std::vector<Point2d> out;
            out.reserve(points.size());
            for (const Point2d& point : points) {
                out.push_back(geo::transformPoint(frame, point));
            }
            return out;
        };
        const bool solid = graphic.fill && graphic.fill->type == board::FillType::Solid;
        return qicad::visit(
            [&](const auto& s) -> std::vector<Point2d> {
                using S = std::decay_t<decltype(s)>;
                if constexpr (std::is_same_v<S, geo::Line2d> || std::is_same_v<S, geo::Bezier2d>) {
                    return onBoard({s.start, s.end});
                } else if constexpr (std::is_same_v<S, Box2d>) {
                    return onBoard(solid ? std::vector{(s.start + s.end) / 2.0} : std::vector<Point2d>{s.start, {s.end.x(), s.start.y()}, s.end, {s.start.x(), s.end.y()}});
                } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                    const Box2d& box = s.box;
                    return onBoard(solid ? std::vector{(box.start + box.end) / 2.0}
                                         : std::vector<Point2d>{box.start, {box.end.x(), box.start.y()}, box.end, {box.start.x(), box.end.y()}});
                } else if constexpr (std::is_same_v<S, geo::Circle2d>) {
                    // Its cardinal points along the board's own axes.
                    const Point2d centre = geo::transformPoint(frame, s.center);
                    if (solid) {
                        return {centre};
                    }
                    const double radius = (geo::transformPoint(frame, s.center + Vector2d{s.radius, 0.0}) - centre).magnitude();
                    return {centre + Vector2d{0.0, radius}, centre + Vector2d{radius, 0.0}, centre + Vector2d{0.0, -radius}, centre + Vector2d{-radius, 0.0}};
                } else if constexpr (std::is_same_v<S, geo::Ellipse2d>) {
                    const auto at = [&](double degrees) { return s.pointAt(geo::Angled::degrees(degrees)); };
                    return onBoard(solid ? std::vector{s.center} : std::vector{at(0.0), at(180.0), at(90.0), at(270.0)});
                } else if constexpr (std::is_same_v<S, geo::Arc2d>) {
                    return onBoard(solid ? std::vector{s.center} : std::vector{s.startPoint(), s.endPoint(), s.midPoint()});
                } else if constexpr (std::is_same_v<S, geo::EllipseArc2d>) {
                    return onBoard(solid ? std::vector{s.center} : std::vector{s.startPoint(), s.endPoint(), s.pointAt(s.start + s.sweep / 2.0)});
                } else {
                    // A polygon: its vertices, or solid, the middle of its box.
                    if (solid) {
                        const Box2d box = s.boundingBox();
                        return onBoard({(box.start + box.end) / 2.0});
                    }
                    std::vector<Point2d> out;
                    for (const auto& loop : closedLoops(s).loops) {
                        for (const auto& edge : loop.edges) {
                            out.push_back(BRep2d::startPoint(edge));
                        }
                    }
                    return onBoard(out);
                }
            },
            graphic.shape);
    }

    bool detail::solidObstacle(const board::ShapeItem& graphic) {
        const board::FillType fill = graphic.fill && graphic.fill->type ? *graphic.fill->type : board::FillType::None;
        if (qicad::holdsAlternative<geo::Box2d>(graphic.shape) || qicad::holdsAlternative<geo::RoundBox2d>(graphic.shape) || qicad::holdsAlternative<BRep2d>(graphic.shape)) {
            return fill == board::FillType::Solid;
        }
        return (qicad::holdsAlternative<geo::Circle2d>(graphic.shape) || qicad::holdsAlternative<geo::Ellipse2d>(graphic.shape)) && fill != board::FillType::None;
    }

    std::vector<detail::EdgeCut> detail::edgeCuts(const Board& board) {
        std::vector<EdgeCut> out;
        const auto add = [&](const board::ShapeItem& graphic, const Matrix3x3d& frame, std::size_t item, std::optional<std::size_t> child) {
            if (graphic.layer() == "Edge.Cuts") {
                const double width = graphic.stroke && graphic.stroke->width ? *graphic.stroke->width : 0.0;
                out.push_back({placed(graphicEdges(graphic.shape), frame * graphic.position().matrix()), width, solidObstacle(graphic), item, child});
            }
        };
        const auto& items = board.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (const auto* graphic = qicad::getIf<board::ShapeItem>(&items[i])) {
                add(*graphic, Matrix3x3d::identity(), i, std::nullopt);
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items[i])) {
                const Matrix3x3d frame = footprintFrame(*footprint);
                for (std::size_t c = 0; c < footprint->footprint.items.size(); ++c) {
                    if (const auto* drawn = qicad::getIf<board::ShapeItem>(&footprint->footprint.items[c])) {
                        add(*drawn, frame, i, c);
                    }
                }
            }
        }
        return out;
    }

    namespace {

        /// One loop of an outline, and the Edge.Cuts shape each of its edges is from.
        struct OutlineLoop {
            BRep2d::Loop loop;
            std::vector<std::size_t> from;
        };

        /// Where edges of an outline this close meet: rounding alone keeps them apart.
        constexpr double outlineContact = 1e-7;

        BRep2d loneEdge(const BRep2d::Edge& edge) {
            BRep2d out;
            out.loops.push_back({{edge}});
            return out;
        }

        /// Whether `a` comes before `b` by x and then y.
        bool leastFirst(const Point2d& a, const Point2d& b) {
            return std::pair{a.x(), a.y()} < std::pair{b.x(), b.y()};
        }

        /// The shapes at `cuts`, each once, in order.
        std::vector<std::size_t> eachOnce(std::vector<std::size_t> cuts) {
            std::ranges::sort(cuts);
            cuts.erase(std::ranges::unique(cuts).begin(), cuts.end());
            return cuts;
        }

        /// Where the marker of a fault at `point` goes, as the shapes `at` come to it: for
        /// two, the middle of where their boxes overlap, if that has width and height, and
        /// else midway between their nearest points, the least of those equally near.
        Point2d markedAt(const std::vector<detail::EdgeCut>& cuts, const std::vector<std::size_t>& at, const Point2d& point) {
            if (at.size() != 2) {
                return point;
            }
            const BRep2d& first = cuts[at[0]].edges;
            const BRep2d& second = cuts[at[1]].edges;
            const Box2d a = first.boundingBox();
            const Box2d b = second.boundingBox();
            const Point2d low{std::max(a.start.x(), b.start.x()), std::max(a.start.y(), b.start.y())};
            const Point2d high{std::min(a.end.x(), b.end.x()), std::min(a.end.y(), b.end.y())};
            if (low.x() < high.x() && low.y() < high.y()) {
                return Point2d{(low.x() + high.x()) / 2.0, (low.y() + high.y()) / 2.0};
            }
            const BRep2d::Measure measure(first);
            std::optional<BRep2d::Approach> nearest;
            const double across = (Point2d{std::max(a.end.x(), b.end.x()), std::max(a.end.y(), b.end.y())} - Point2d{std::min(a.start.x(), b.start.x()), std::min(a.start.y(), b.start.y())}).magnitude();
            measure.forEachApproach(second, across, [&](const BRep2d::Approach& approach) {
                const bool nearer = !nearest || approach.distance < nearest->distance - outlineContact;
                const bool equal = nearest && approach.distance <= nearest->distance + outlineContact;
                if (nearer || (equal && (leastFirst(approach.here, nearest->here) || (!leastFirst(nearest->here, approach.here) && leastFirst(approach.there, nearest->there))))) {
                    nearest = approach;
                }
            });
            return nearest ? Point2d{(nearest->here.x() + nearest->there.x()) / 2.0, (nearest->here.y() + nearest->there.y()) / 2.0} : point;
        }

        /// What is wrong with `outline`, a loop enclosing no one region: where two of its
        /// edges cross or touch, other than where one follows the other, or if none do
        /// that its start.
        detail::OutlineFault selfCrossing(const OutlineLoop& outline, const std::vector<detail::EdgeCut>& cuts, double joinGap) {
            const auto& edges = outline.loop.edges;
            std::vector<BRep2d> alone;
            std::vector<Box2d> boxes;
            alone.reserve(edges.size());
            boxes.reserve(edges.size());
            for (const auto& edge : edges) {
                alone.push_back(loneEdge(edge));
                boxes.push_back(alone.back().boundingBox());
            }
            std::optional<Point2d> least;
            std::vector<std::size_t> at;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                const BRep2d::Measure measure(alone[i]);
                for (std::size_t j = i + 1; j < edges.size(); ++j) {
                    if (!meet(boxes[i], boxes[j])) {
                        continue;
                    }
                    const bool follows = j == i + 1;
                    const bool wraps = i == 0 && j + 1 == edges.size();
                    measure.forEachApproach(alone[j], outlineContact, [&](const BRep2d::Approach& approach) {
                        if (approach.distance > outlineContact || (follows && (approach.here - BRep2d::endPoint(edges[i])).magnitude() <= joinGap) ||
                            (wraps && (approach.here - BRep2d::startPoint(edges[i])).magnitude() <= joinGap)) {
                            return;
                        }
                        if (!least || leastFirst(approach.here, *least)) {
                            least = approach.here;
                            at = {outline.from[i], outline.from[j]};
                        }
                    });
                }
            }
            if (!least) {
                const Point2d start = BRep2d::startPoint(edges.front());
                return {{outline.from.front()}, {start}, start, drc::OutlineCondition::SelfCrossing, {}, BRep2d{{outline.loop}}};
            }
            at = eachOnce(std::move(at));
            const Point2d marker = markedAt(cuts, at, *least);
            return {std::move(at), {*least}, marker, drc::OutlineCondition::SelfCrossing, {}, BRep2d{{outline.loop}}};
        }

        /// The shape of `outline` whose edge is nearest `point`.
        std::size_t shapeAt(const OutlineLoop& outline, const Point2d& point) {
            std::size_t out = outline.from.front();
            double best = std::numeric_limits<double>::max();
            for (std::size_t k = 0; k < outline.loop.edges.size(); ++k) {
                if (const double distance = loneEdge(outline.loop.edges[k]).distanceTo(point); distance < best) {
                    best = distance;
                    out = outline.from[k];
                }
            }
            return out;
        }


        /// What is wrong with two loops that cross or are one loop: where their edges first
        /// meet, by x and then y.
        detail::OutlineFault crossing(const OutlineLoop& a, const OutlineLoop& b, const std::vector<detail::EdgeCut>& cuts) {
            const BRep2d first{{a.loop}};
            const BRep2d second{{b.loop}};
            const BRep2d::Measure measure(first);
            std::optional<Point2d> least;
            measure.forEachApproach(second, outlineContact, [&](const BRep2d::Approach& approach) {
                if (approach.distance <= outlineContact && (!least || leastFirst(approach.here, *least))) {
                    least = approach.here;
                }
            });
            const Point2d point = least ? *least : BRep2d::startPoint(a.loop.edges.front());
            std::vector<std::size_t> at = eachOnce({shapeAt(a, point), shapeAt(b, point)});
            const Point2d marker = markedAt(cuts, at, point);
            return {std::move(at), {point}, marker, drc::OutlineCondition::Crossing, {}, BRep2d{{a.loop, b.loop}}};
        }

    }  // namespace

    namespace {

        /// An edge of a shape that does not close alone, and the shape it is from.
        using LooseEdge = std::pair<BRep2d::Edge, std::size_t>;

        /// Puts `next` at the end of `run`, a gap the join spans bridged by a line.
        void addToRun(OutlineLoop& run, LooseEdge next) {
            auto& edges = run.loop.edges;
            if (!edges.empty()) {
                const Point2d end = BRep2d::endPoint(edges.back());
                if ((BRep2d::startPoint(next.first) - end).magnitude() > joinTolerance) {
                    edges.emplace_back(geo::Line2d{end, BRep2d::startPoint(next.first)});
                    run.from.push_back(next.second);
                }
            }
            edges.push_back(std::move(next.first));
            run.from.push_back(next.second);
        }

        /// Closes `run`, its ends near enough to join.
        void closeRun(OutlineLoop& run) {
            auto& edges = run.loop.edges;
            if (!run.loop.closed(joinTolerance)) {
                edges.emplace_back(geo::Line2d{BRep2d::endPoint(edges.back()), BRep2d::startPoint(edges.front())});
                run.from.push_back(run.from.back());
            }
        }

        /// The shapes of `cuts` that close alone, as loops, the edges of the rest going to `open`.
        std::vector<OutlineLoop> closedShapes(const std::vector<detail::EdgeCut>& cuts, std::vector<LooseEdge>& open) {
            std::vector<OutlineLoop> loops;
            for (std::size_t c = 0; c < cuts.size(); ++c) {
                for (const auto& loop : cuts[c].edges.loops) {
                    if (loop.edges.size() == 1 && !loop.closed(joinTolerance)) {
                        open.emplace_back(loop.edges.front(), c);
                    } else if (!loop.edges.empty()) {
                        loops.push_back({loop, std::vector<std::size_t>(loop.edges.size(), c)});
                    }
                }
            }
            return loops;
        }

        /// Joins `open` end to end where they meet within `joinGap`, either way round, following
        /// the first edge at each end: each run that closes goes to `loops`, and there is a fault
        /// for each that does not.  Where more than two ends meet it may follow the wrong one:
        /// see branchedLoops().
        void followRuns(std::vector<LooseEdge> open, const std::vector<detail::EdgeCut>& cuts, double joinGap, std::vector<OutlineLoop>& loops,
                        std::vector<detail::OutlineFault>& faults) {
            // The edge of `open` with an end at `point`, taken from it, facing away from there
            // if `onward` and toward there if not.
            const auto takeAt = [&](const Point2d& point, bool onward) -> std::optional<LooseEdge> {
                for (std::size_t i = 0; i < open.size(); ++i) {
                    const bool startsThere = (BRep2d::startPoint(open[i].first) - point).magnitude() <= joinGap;
                    const bool endsThere = (BRep2d::endPoint(open[i].first) - point).magnitude() <= joinGap;
                    if (!startsThere && !endsThere) {
                        continue;
                    }
                    auto taken = std::move(open[i]);
                    open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
                    if (onward ? !startsThere : !endsThere) {
                        taken.first = BRep2d::reversed(taken.first);
                    }
                    return taken;
                }
                return std::nullopt;
            };
            while (!open.empty()) {
                OutlineLoop run;
                addToRun(run, std::move(open.back()));
                open.pop_back();
                auto& edges = run.loop.edges;
                const auto closes = [&] { return (BRep2d::endPoint(edges.back()) - BRep2d::startPoint(edges.front())).magnitude() <= joinGap; };
                while (!closes()) {
                    auto next = takeAt(BRep2d::endPoint(edges.back()), true);
                    if (!next) {
                        break;
                    }
                    addToRun(run, std::move(*next));
                }
                if (!closes()) {
                    // Nothing can close it now, so all that is left is where it ends the other
                    // way, for the fault to say.
                    while (auto earlier = takeAt(BRep2d::startPoint(edges.front()), false)) {
                        edges.insert(edges.begin(), std::move(earlier->first));
                        run.from.insert(run.from.begin(), earlier->second);
                    }
                    const Point2d start = BRep2d::startPoint(edges.front());
                    const Point2d end = BRep2d::endPoint(edges.back());
                    std::vector<std::size_t> at = eachOnce({run.from.front(), run.from.back()});
                    const Point2d marker = markedAt(cuts, at, leastFirst(start, end) ? start : end);
                    faults.push_back({std::move(at), {start, end}, marker, drc::OutlineCondition::Open, {run.from.front(), run.from.back()}, BRep2d{{std::move(run.loop)}}});
                    continue;
                }
                closeRun(run);
                loops.push_back(std::move(run));
            }
        }

        /// Whether `region`, `loop` simplified, is the one region it encloses.
        bool enclosesOneRegion(const BRep2d::Loop& loop, const BRep2d& region) {
            constexpr double areaTolerance = 1e-9;
            const double area = std::abs(loop.signedArea());
            return region.loops.size() == 1 && std::abs(region.signedArea() - area) <= areaTolerance * std::max(area, 1.0);
        }

        /// Which junction each end of `edges` is at, edge i's start being end 2i and its end
        /// 2i + 1.  Ends that coincide are at one, and an end that coincides with no other joins
        /// the other such ends within `joinGap` and the nearest junction that is: so short edges
        /// that meet exactly keep their ends apart.
        std::vector<std::size_t> junctionsOf(const std::vector<LooseEdge>& edges, double joinGap) {
            const std::size_t n = edges.size() * 2;
            std::vector<Point2d> points;
            points.reserve(n);
            for (const auto& edge : edges) {
                points.push_back(BRep2d::startPoint(edge.first));
                points.push_back(BRep2d::endPoint(edge.first));
            }
            std::vector<std::size_t> byX(n);
            std::iota(byX.begin(), byX.end(), std::size_t{0});
            std::ranges::sort(byX, {}, [&](std::size_t end) { return points[end].x(); });
            const auto forEachNear = [&](double within, auto&& visit) {
                for (std::size_t i = 0; i < n; ++i) {
                    for (std::size_t j = i + 1; j < n && points[byX[j]].x() - points[byX[i]].x() <= within; ++j) {
                        if (const double apart = (points[byX[j]] - points[byX[i]]).magnitude(); apart <= within) {
                            visit(byX[i], byX[j], apart);
                        }
                    }
                }
            };
            std::vector<std::size_t> parent(n);
            std::iota(parent.begin(), parent.end(), std::size_t{0});
            const auto root = [&](std::size_t end) {
                while (parent[end] != end) {
                    parent[end] = parent[parent[end]];
                    end = parent[end];
                }
                return end;
            };
            std::vector<bool> loose(n, true);
            forEachNear(std::min(outlineContact, joinGap), [&](std::size_t a, std::size_t b, double) {
                parent[root(a)] = root(b);
                loose[a] = false;
                loose[b] = false;
            });
            std::vector<std::optional<std::pair<double, std::size_t>>> nearest(n);
            forEachNear(joinGap, [&](std::size_t a, std::size_t b, double apart) {
                if (loose[a] && loose[b]) {
                    parent[root(a)] = root(b);
                } else if (loose[a] != loose[b]) {
                    auto& found = nearest[loose[a] ? a : b];
                    if (!found || apart < found->first) {
                        found = {apart, loose[a] ? b : a};
                    }
                }
            });
            for (std::size_t end = 0; end < n; ++end) {
                if (nearest[end]) {
                    parent[root(end)] = root(nearest[end]->second);
                }
            }
            std::vector<std::size_t> out(n);
            for (std::size_t end = 0; end < n; ++end) {
                out[end] = root(end);
            }
            return out;
        }

        /// How far `edge` gets from its start.
        double reachOf(const BRep2d::Edge& edge) {
            double out = 0.0;
            for (int k = 1; k <= 8; ++k) {
                out = std::max(out, (BRep2d::pointAlong(edge, k / 8.0) - BRep2d::startPoint(edge)).magnitude());
            }
            return out;
        }

        /// The way `edge` has gone where it is first `radius` from its start, which tells apart
        /// edges that set out the same way and then curve apart.
        double headingAt(const BRep2d::Edge& edge, double radius) {
            const Point2d start = BRep2d::startPoint(edge);
            const auto beyond = [&](double s) { return (BRep2d::pointAlong(edge, s) - start).magnitude() >= radius; };
            constexpr int steps = 64;
            double high = 1.0;
            for (int k = 1; k <= steps; ++k) {
                if (beyond(static_cast<double>(k) / steps)) {
                    high = static_cast<double>(k) / steps;
                    break;
                }
            }
            double low = high - 1.0 / steps;
            for (int k = 0; k < 48; ++k) {
                const double middle = (low + high) / 2.0;
                (beyond(middle) ? high : low) = middle;
            }
            const Vector2d way = BRep2d::pointAlong(edge, high) - start;
            return std::atan2(way.y(), way.x());
        }

        /// The loops among `open`, whichever edge comes first where several meet, each taken from
        /// it; what is left closes nothing.  Edges joined to one another are taken apart from
        /// the outside in: the loop that encloses most, of those that do not cross themselves,
        /// then the same of what that leaves.  So of two ways round, as a line across the board
        /// from corner to corner makes, the outer is the outline.
        std::vector<OutlineLoop> branchedLoops(std::vector<LooseEdge>& open, double joinGap) {
            const std::vector<std::size_t> junction = junctionsOf(open, joinGap);
            const std::size_t ends = junction.size();
            // Each edge is gone along both ways, away from each of its ends: `end` names the one
            // setting out from there, and `end ^ 1` the same edge the other way.
            const auto setOut = [&](std::size_t end) { return end % 2 == 0 ? open[end / 2].first : BRep2d::reversed(open[end / 2].first); };
            std::vector<std::vector<std::size_t>> at(ends);
            for (std::size_t end = 0; end < ends; ++end) {
                at[junction[end]].push_back(end);
            }
            // An edge the join swallows whole, at a junction of others, is no part of any loop.
            std::vector<bool> swallowed(open.size(), false);
            std::vector<bool> used(open.size(), false);
            for (std::size_t e = 0; e < open.size(); ++e) {
                swallowed[e] = junction[2 * e] == junction[2 * e + 1] && at[junction[2 * e]].size() > 2 && reachOf(open[e].first) <= joinGap;
            }
            // Nor can one that lies along another be, as a side drawn twice, with that one there.
            std::vector<bool> aside = swallowed;
            const auto liesAlong = [&](std::size_t a, std::size_t b) {
                const BRep2d::Edge one = setOut(a);
                const BRep2d::Edge other = setOut(b);
                return std::ranges::all_of(std::array{0.25, 0.5, 0.75}, [&](double s) {
                    const Point2d point = BRep2d::pointAlong(one, s);
                    return (point - BRep2d::pointAlong(other, BRep2d::placeNearest(other, point))).magnitude() <= joinGap;
                });
            };
            for (const auto& here : at) {
                for (std::size_t i = 0; here.size() > 2 && i < here.size(); ++i) {
                    for (std::size_t j = i + 1; j < here.size() && !aside[here[i] / 2]; ++j) {
                        if (here[i] / 2 != here[j] / 2 && !aside[here[j] / 2] && junction[here[i] ^ 1] == junction[here[j] ^ 1] && liesAlong(here[i], here[j]) && liesAlong(here[j], here[i])) {
                            aside[here[j] / 2] = true;
                        }
                    }
                }
            }
            // The edges at each junction, in the order they go round it.
            for (auto& here : at) {
                std::erase_if(here, [&](std::size_t end) { return aside[end / 2]; });
                if (here.size() < 3) {
                    continue;
                }
                double radius = std::numeric_limits<double>::max();
                for (const std::size_t end : here) {
                    radius = std::min(radius, reachOf(setOut(end)) / 4.0);
                }
                std::vector<std::pair<double, std::size_t>> round;
                round.reserve(here.size());
                for (const std::size_t end : here) {
                    round.emplace_back(headingAt(setOut(end), radius), end);
                }
                std::ranges::sort(round);
                std::ranges::transform(round, here.begin(), [](const auto& entry) { return entry.second; });
            }

            constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
            std::vector<OutlineLoop> out;
            while (true) {
                // Turning always the same way at a junction goes round each face between the
                // edges, and the outside.  Where such a walk comes back to a junction it has
                // closed a loop, unless it only went out along an edge and back.
                std::vector<std::size_t> next(ends, none);
                std::vector<std::size_t> group(ends);
                std::iota(group.begin(), group.end(), std::size_t{0});
                const auto groupOf = [&](std::size_t j) {
                    while (group[j] != j) {
                        group[j] = group[group[j]];
                        j = group[j];
                    }
                    return j;
                };
                for (const auto& here : at) {
                    for (std::size_t k = 0; k < here.size(); ++k) {
                        next[here[k] ^ 1] = here[(k + 1) % here.size()];
                        group[groupOf(junction[here[k]])] = groupOf(junction[here[k] ^ 1]);
                    }
                }
                // Each walk, by the group of joined edges it is among, and how many junctions less
                // edges and more walks that has: two, if none of its edges cross.
                std::map<std::size_t, std::pair<std::vector<std::vector<std::size_t>>, std::ptrdiff_t>> groups;
                std::vector<bool> walked(ends, false);
                for (std::size_t first = 0; first < ends; ++first) {
                    if (next[first] == none) {
                        continue;
                    }
                    auto& [walks, characteristic] = groups[groupOf(junction[first])];
                    if (first == at[junction[first]].front()) {
                        ++characteristic;
                    }
                    if (first % 2 == 0) {
                        --characteristic;
                    }
                    if (walked[first]) {
                        continue;
                    }
                    ++characteristic;
                    auto& walk = walks.emplace_back();
                    for (std::size_t end = first; !walked[end]; end = next[end]) {
                        walked[end] = true;
                        walk.push_back(end);
                    }
                }
                struct Found {
                    OutlineLoop loop;
                    std::vector<std::size_t> way;
                    double area = 0.0;
                };
                std::map<std::size_t, std::vector<Found>> found;
                std::vector<std::size_t> reached(ends, none);
                for (const auto& [inGroup, walksAndCharacteristic] : groups) {
                    const auto& [walks, characteristic] = walksAndCharacteristic;
                    std::set<std::vector<std::size_t>> seen;
                    const auto add = [&](std::vector<std::size_t> round) {
                        std::vector<std::size_t> edges;
                        edges.reserve(round.size());
                        std::ranges::transform(round, std::back_inserter(edges), [](std::size_t end) { return end / 2; });
                        std::ranges::sort(edges);
                        if ((edges.size() == 2 && edges[0] == edges[1]) || !seen.insert(std::move(edges)).second) {
                            return;
                        }
                        Found closed;
                        for (const std::size_t part : round) {
                            addToRun(closed.loop, {setOut(part), open[part / 2].second});
                        }
                        closeRun(closed.loop);
                        closed.area = std::abs(closed.loop.loop.signedArea());
                        closed.way = std::move(round);
                        found[inGroup].push_back(std::move(closed));
                    };
                    for (const auto& walk : walks) {
                        // Where edges cross, which loops a walk closes depends on where it starts.
                        for (std::size_t start = 0; start < (characteristic == 2 ? 1 : walk.size()); ++start) {
                            if (start > 0 && at[junction[walk[start]]].size() < 3) {
                                continue;
                            }
                            std::vector<std::size_t> way;
                            reached[junction[walk[start]]] = 0;
                            for (std::size_t k = 0; k < walk.size(); ++k) {
                                way.push_back(walk[(start + k) % walk.size()]);
                                const std::size_t arrived = junction[way.back() ^ 1];
                                if (reached[arrived] == none) {
                                    reached[arrived] = way.size();
                                    continue;
                                }
                                const auto from = way.begin() + static_cast<std::ptrdiff_t>(reached[arrived]);
                                std::vector<std::size_t> round(from, way.end());
                                way.erase(from, way.end());
                                for (std::size_t m = 0; m + 1 < round.size(); ++m) {
                                    reached[junction[round[m] ^ 1]] = none;
                                }
                                add(std::move(round));
                            }
                            // A walk ends where it began, so nothing but that is still reached.
                            reached[junction[walk[start]]] = none;
                        }
                    }
                }
                if (found.empty()) {
                    break;
                }
                for (auto& [_, loops] : found) {
                    std::ranges::stable_sort(loops, std::ranges::greater{}, &Found::area);
                    auto best = std::ranges::find_if(loops, [](const Found& one) { return enclosesOneRegion(one.loop.loop, BRep2d{{one.loop.loop}}.simplified(fillTolerance)); });
                    if (best == loops.end()) {
                        best = loops.begin();
                    }
                    for (const std::size_t end : best->way) {
                        used[end / 2] = true;
                    }
                    out.push_back(std::move(best->loop));
                }
                for (auto& here : at) {
                    std::erase_if(here, [&](std::size_t end) { return used[end / 2]; });
                }
            }

            std::vector<bool> onLoop(ends, false);
            for (std::size_t end = 0; end < ends; ++end) {
                if (used[end / 2]) {
                    onLoop[junction[end]] = true;
                }
            }
            std::vector<LooseEdge> left;
            for (std::size_t e = 0; e < open.size(); ++e) {
                if (!used[e] && !(swallowed[e] && onLoop[junction[2 * e]])) {
                    left.push_back(std::move(open[e]));
                }
            }
            open = std::move(left);
            return out;
        }

        /// The loops `cuts` make, closed shapes as they are and the rest joined end to end where
        /// they meet within `joinGap`, either way round, and a fault for each run that never
        /// closes.  With `branched`, edges may branch: see branchedLoops().
        std::vector<OutlineLoop> outlineLoops(const std::vector<detail::EdgeCut>& cuts, std::vector<detail::OutlineFault>& faults, double joinGap, bool branched) {
            std::vector<LooseEdge> open;
            std::vector<OutlineLoop> loops = closedShapes(cuts, open);
            if (branched) {
                std::ranges::move(branchedLoops(open, joinGap), std::back_inserter(loops));
            }
            followRuns(std::move(open), cuts, joinGap, loops, faults);
            return loops;
        }

        /// What `loops` enclose, adding what is wrong with them to `faults`, what is already
        /// known to be wrong.
        detail::BoardOutline outlineOf(const std::vector<OutlineLoop>& loops, std::vector<detail::OutlineFault> faults, const std::vector<detail::EdgeCut>& cuts, double joinGap) {
            detail::BoardOutline out;
            out.faults = std::move(faults);
            if (loops.empty() && out.faults.empty()) {
                out.faults.push_back({{}, {}, Point2d{}, drc::OutlineCondition::Missing});
                return out;
            }
            // Each loop must enclose one region without crossing itself...
            constexpr double areaTolerance = 1e-9;
            std::vector<BRep2d> regions;
            regions.reserve(loops.size());
            for (const auto& loop : loops) {
                BRep2d region = BRep2d{{loop.loop}}.simplified(fillTolerance);
                if (!enclosesOneRegion(loop.loop, region)) {
                    out.faults.push_back(selfCrossing(loop, cuts, joinGap));
                    region = {};
                }
                regions.push_back(std::move(region));
            }
            // ...and lie wholly inside or outside each of the others, and not be one of them
            // again, which would cut it away.
            std::vector<bool> crossed(regions.size(), false);
            std::vector<std::vector<std::size_t>> around(regions.size());
            for (std::size_t i = 0; i < regions.size(); ++i) {
                for (std::size_t j = i + 1; j < regions.size(); ++j) {
                    if (regions[i].loops.empty() || regions[j].loops.empty() || !meet(regions[i].boundingBox(), regions[j].boundingBox())) {
                        continue;
                    }
                    const double shared = regions[i].intersected(regions[j], fillTolerance).signedArea();
                    const double smaller = std::min(regions[i].signedArea(), regions[j].signedArea());
                    const double larger = std::max(regions[i].signedArea(), regions[j].signedArea());
                    const double slack = areaTolerance * std::max(smaller, 1.0);
                    const bool nested = std::abs(shared - smaller) <= slack;
                    if ((shared > slack && !nested) || (nested && larger - smaller <= slack)) {
                        out.faults.push_back(crossing(loops[i], loops[j], cuts));
                        crossed[i] = true;
                        crossed[j] = true;
                    } else if (nested) {
                        const bool first = regions[i].signedArea() < regions[j].signedArea();
                        around[first ? i : j].push_back(first ? j : i);
                    }
                }
            }
            // The loops with nothing wrong, largest first, each inside the region so far
            // cutting it out and each outside it adding to it: inside an even number of
            // loops is board, inside an odd number is not.
            std::vector<std::size_t> sound;
            for (std::size_t i = 0; i < regions.size(); ++i) {
                if (!crossed[i] && !regions[i].loops.empty()) {
                    sound.push_back(i);
                }
            }
            std::ranges::sort(sound, [&](std::size_t a, std::size_t b) { return std::abs(regions[a].signedArea()) > std::abs(regions[b].signedArea()); });
            for (const std::size_t i : sound) {
                const bool cut = std::ranges::count_if(around[i], [&](std::size_t outer) { return !crossed[outer]; }) % 2 != 0;
                out.region = cut ? out.region.subtracted(regions[i], fillTolerance) : out.region.united(regions[i], fillTolerance);
            }
            return out;
        }

    }  // namespace

    detail::BoardOutline detail::boardOutline(const std::vector<EdgeCut>& cuts, double joinGap) {
        std::vector<OutlineFault> faults;
        std::vector<OutlineLoop> loops = outlineLoops(cuts, faults, joinGap, false);
        BoardOutline out = outlineOf(loops, std::move(faults), cuts, joinGap);
        // With something wrong, it may be only that an edge that leads nowhere was followed.
        const bool joined = std::ranges::any_of(cuts, [](const EdgeCut& cut) {
            return std::ranges::any_of(cut.edges.loops, [](const BRep2d::Loop& loop) { return loop.edges.size() == 1 && !loop.closed(joinTolerance); });
        });
        if (!out.faults.empty() && joined) {
            faults.clear();
            loops = outlineLoops(cuts, faults, joinGap, true);
            out = outlineOf(loops, std::move(faults), cuts, joinGap);
        }
        return out;
    }

    std::optional<std::size_t> detail::positionOf(const Board& board, const board::Item& item) {
        const auto found = std::ranges::find_if(board.items(), [&](const board::Item& other) { return sameItem(other, item); });
        return found == board.items().end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - board.items().begin()));
    }

    namespace {

        /// Whether any of `path` is outside `region` by more than `within`.
        bool strays(const BRep2d& path, const BRep2d& region, double within) {
            if (region.loops.empty()) {
                return !path.loops.empty();
            }
            const auto outside = [&](const Point2d& point) { return region.windingAt(point) == 0 && region.distanceTo(point) > within; };
            for (const auto& loop : path.loops) {
                for (const auto& edge : loop.edges) {
                    if (outside(BRep2d::startPoint(edge)) || outside(BRep2d::endPoint(edge))) {
                        return true;
                    }
                    // Between the stretches inside, it is outside or along the boundary.
                    double from = 0.0;
                    std::vector<std::pair<double, double>> inside = region.stretchesInside(edge);
                    inside.emplace_back(1.0, 1.0);
                    for (const auto& [enters, leaves] : inside) {
                        constexpr int places = 8;
                        for (int k = 1; enters > from && k < places; ++k) {
                            if (outside(BRep2d::pointAlong(edge, from + (enters - from) * k / places))) {
                                return true;
                            }
                        }
                        from = leaves;
                    }
                }
            }
            return false;
        }

    }  // namespace

    board::Outline Board::outline(double joinGap) const {
        const std::vector<detail::EdgeCut> cuts = detail::edgeCuts(*this);
        detail::BoardOutline made = detail::boardOutline(cuts, joinGap);
        board::Outline out{std::move(made.region), {}};
        out.faults.reserve(made.faults.size());
        for (auto& fault : made.faults) {
            board::OutlineFault& shown = out.faults.emplace_back(fault.condition, std::move(fault.points), std::vector<board::ItemReference>{}, strays(fault.path, out.region, joinGap));
            for (const std::size_t cut : fault.cuts) {
                shown.items.push_back({cuts[cut].item, cuts[cut].child});
            }
        }
        return out;
    }

    geo::BRep2d detail::boardRegion(const Board& board) {
        return boardOutline(edgeCuts(board)).region;
    }

    geo::BRep2d detail::clippingRegion(const Board& board) {
        BoardOutline outline = boardOutline(edgeCuts(board));
        return outline.faults.empty() ? std::move(outline.region) : BRep2d{};
    }

    std::vector<detail::EdgeCut> detail::courtyardCuts(const board::FootprintInstanceItem& footprint, std::size_t item, const std::string& layer) {
        const Matrix3x3d frame = footprintFrame(footprint);
        std::vector<EdgeCut> cuts;
        const auto& children = footprint.footprint.items;
        for (std::size_t c = 0; c < children.size(); ++c) {
            if (const auto* graphic = qicad::getIf<board::ShapeItem>(&children[c]); graphic && graphic->layer() == layer) {
                cuts.push_back({placed(graphicEdges(graphic->shape), frame * graphic->position().matrix()), 0.0, false, item, c});
            }
        }
        return cuts;
    }

    geo::BRep2d detail::courtyardRegion(const board::FootprintInstanceItem& footprint, const std::string& layer) {
        const std::vector<EdgeCut> cuts = courtyardCuts(footprint, 0, layer);
        return cuts.empty() ? BRep2d{} : boardOutline(cuts, courtyardJoinGap).region;
    }

    geo::BRep2d detail::footprintCourtyard(const board::FootprintInstanceItem& footprint, const std::string& layer) {
        const std::vector<EdgeCut> cuts = courtyardCuts(footprint, 0, layer);
        std::vector<OutlineFault> faults;
        std::vector<OutlineLoop> loops = outlineLoops(cuts, faults, courtyardJoinGap, false);
        if (!faults.empty()) {
            loops = outlineLoops(cuts, faults, courtyardJoinGap, true);
        }
        std::ranges::sort(loops, {}, [](const OutlineLoop& loop) { return std::ranges::min(loop.from); });
        for (const auto& loop : loops) {
            if (BRep2d region = BRep2d{{loop.loop}}.simplified(fillTolerance); enclosesOneRegion(loop.loop, region)) {
                return region;
            }
        }
        return {};
    }

    Result<std::vector<board::CopperShape>> Board::copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                std::vector<board::UndrawnItem>* undrawn) const {
        return copperShapes(item, layer, environment, board::LandHoles::Drilled, undrawn);
    }

    Result<std::vector<board::CopperShape>> Board::copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                const board::ZoneFills& fills, std::vector<board::UndrawnItem>* undrawn) const {
        return copperShapes(item, layer, environment, fills, board::LandHoles::Drilled, undrawn);
    }

    Result<std::vector<board::CopperShape>> Board::copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                board::LandHoles holes, std::vector<board::UndrawnItem>* undrawn) const {
        const std::vector<std::string> stack = detail::copperStack(*this);
        if (std::ranges::find(stack, layer) == stack.end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a copper layer of the board"});
        }
        return shapesOn(item, layer, environment, ownFills(), false, nullptr, holes, undrawn);
    }

    Result<std::vector<board::CopperShape>> Board::copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                const board::ZoneFills& fills, board::LandHoles holes,
                                                                std::vector<board::UndrawnItem>* undrawn) const {
        const std::vector<std::string> stack = detail::copperStack(*this);
        if (std::ranges::find(stack, layer) == stack.end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a copper layer of the board"});
        }
        return shapesOn(item, layer, environment, &fills, false, nullptr, holes, undrawn);
    }

    Result<std::vector<board::CopperShape>> detail::BoardAccess::drawnShapes(const Board& board, const board::Item& item, const std::string& layer,
                                                                             const Environment& environment, std::vector<board::UndrawnItem>* undrawn) {
        return board.shapesOn(item, layer, environment, board.ownFills(), false, nullptr, board::LandHoles::Drilled, undrawn);
    }

    Result<std::vector<board::CopperShape>> detail::BoardAccess::shapesWithText(const Board& board, const board::Item& item, const std::string& layer,
                                                                                const Environment& environment, std::vector<detail::TextLine>& lines) {
        return board.shapesOn(item, layer, environment, board.ownFills(), false, &lines);
    }

    Result<std::vector<board::CopperShape>> detail::BoardAccess::wholeLands(const Board& board, const board::Item& item, const std::string& layer,
                                                                            const Environment& environment) {
        return board.shapesOn(item, layer, environment, nullptr, true);
    }

    Result<std::vector<board::CopperShape>> detail::BoardAccess::shapesOn(const Board& board, const board::Item& item, const std::string& layer,
                                                                          const Environment& environment, const board::ZoneFills& fills) {
        return board.shapesOn(item, layer, environment, &fills);
    }

    Result<std::vector<board::CopperShape>> Board::shapesOn(const board::Item& item, const std::string& layer, const Environment& environment,
                                                            const board::ZoneFills* fills, bool wholeLandsOnly, std::vector<detail::TextLine>* lines,
                                                            board::LandHoles holes, std::vector<board::UndrawnItem>* undrawn) const {
        const std::vector<std::string> stack = detail::copperStack(*this);
        if (std::ranges::find(layers(), layer, &board::LayerDefinition::name) == layers().end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a layer of the board"});
        }
        // Copper shows text itself, so items must not show it again.
        std::optional<Environment> unshown;
        if (environment.board) {
            unshown = environment;
            unshown->board = nullptr;
        }
        // A job's copy draws text as it is given, already expanded.
        const CopperLayer on{layer, stack, unshown ? *unshown : environment, dashRatios(setup()), Matrix3x3d::identity(), 1.0, std::nullopt, _forJob ? nullptr : this, nullptr,
                             lines};
        std::vector<board::CopperShape> out;
        // The zones' fills go by the identifier of the top-level item.
        const ItemId id = idOf(item);
        // Where `item` is on the board, once something of it is not drawn.
        std::optional<std::size_t> position;
        // Adds `value`'s copper, drawn `within` its footprint (if it is in
        // one, moved by `matrix`, its frame), as the part `child`.
        const auto add = [&](const auto& value, std::optional<std::size_t> child, const CopperLayer& within,
                             const std::optional<Matrix3x3d>& matrix) -> Result<void> {
            if constexpr (!std::is_same_v<std::decay_t<decltype(value)>, board::PadItem> && !std::is_same_v<std::decay_t<decltype(value)>, board::ViaItem>) {
                if (wholeLandsOnly) {
                    return {};
                }
            }
            if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::ZoneItem>) {
                if (!fills) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "a job's copy of a board has no zone fills: a job needs the ZoneFill job's, or the latest"});
                }
            }
            auto shape = [&]() -> Result<BRep2d> {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::ZoneItem>) {
                    return copperOf(value, fills->find(id, child), within);
                } else {
                    return copperOf(value, within);
                }
            }();
            if (!shape) {
                if (!undrawn) {
                    return std::unexpected(shape.error());
                }
                // Looked for only now, as hardly any item fails.
                if (!position) {
                    position = detail::positionOf(*this, item).value_or(items().size());
                }
                undrawn->push_back({{*position, child}, layer, std::move(shape.error())});
                return {};
            }
            if (shape->loops.empty()) {
                return {};
            }
            BRep2d onBoard = matrix ? placed(std::move(*shape), *matrix) : std::move(*shape);
            if (!on.copper()) {
                out.push_back({child, netOf(value), std::move(onBoard)});
                return {};
            }
            if (!wholeLandsOnly && removable(value, on)) {
                // No item's box depends on the environment, so the index is
                // kept until the content changes.
                const auto& index = _copperIndex.get(revision(), [&] { return copperIndex(items(), environment); });
                if (!connected(onBoard, netOf(value), items(), *index, item, child, on)) {
                    return {};
                }
            }
            // The land is tested whole, then drilled.
            if (BRep2d hole = wholeLandsOnly || holes == board::LandHoles::Undrilled ? BRep2d{} : drilled(value, within); !hole.loops.empty()) {
                onBoard = onBoard.subtracted(matrix ? placed(std::move(hole), *matrix) : hole);
                if (onBoard.loops.empty()) {
                    return {};
                }
            }
            out.push_back({child, netOf(value), std::move(onBoard)});
            return {};
        };
        Result<void> added;
        qicad::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                    const CopperLayer within = inFootprint(on, value);
                    const std::optional<Matrix3x3d> matrix = within.frame;
                    for (std::size_t i = 0; i < value.footprint.items.size() && added; ++i) {
                        qicad::visit([&](const auto& child) { added = add(child, i, within, matrix); }, value.footprint.items[i]);
                    }
                } else {
                    added = add(value, std::nullopt, on, std::nullopt);
                }
            },
            item);
        if (!added) {
            return std::unexpected(added.error());
        }
        return out;
    }

    Result<std::vector<geo::BRep2d>> detail::barcodeHulls(const Board& board, const board::Item& item, std::optional<std::size_t> child,
                                                         const std::string& layer, const Environment& environment) {
        const std::vector<std::string> stack = copperStack(board);
        std::optional<Environment> unshown;
        if (environment.board) {
            unshown = environment;
            unshown->board = nullptr;
        }
        const CopperLayer on{layer, stack, unshown ? *unshown : environment, dashRatios(board.setup()), Matrix3x3d::identity(),
                             1.0, std::nullopt, detail::BoardAccess::isCopyForJob(board) ? nullptr : &board, nullptr};
        const board::BarcodeItem* barcode = nullptr;
        std::optional<CopperLayer> within;
        if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item); footprint && child && *child < footprint->footprint.items.size()) {
            barcode = qicad::getIf<board::BarcodeItem>(&footprint->footprint.items[*child]);
            within.emplace(inFootprint(on, *footprint));
        } else if (!child) {
            barcode = qicad::getIf<board::BarcodeItem>(&item);
        }
        if (barcode == nullptr || barcode->layer() != layer) {
            return std::vector<BRep2d>{};
        }
        auto hulls = barcodeHullsOf(*barcode, within ? *within : on);
        if (hulls && within) {
            for (auto& hull : *hulls) {
                hull = placed(std::move(hull), within->frame);
            }
        }
        return hulls;
    }

    std::vector<std::pair<std::optional<std::size_t>, geo::BRep2d>> detail::drilledHoles(const board::Item& item, const std::string& layer,
                                                                                       const std::vector<std::string>& stack) {
        static const Environment environment;
        const CopperLayer on{layer, stack, environment, {}, Matrix3x3d::identity(), 1.0, std::nullopt, nullptr, nullptr};
        std::vector<std::pair<std::optional<std::size_t>, BRep2d>> out;
        qicad::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                    const CopperLayer within = inFootprint(on, value);
                    for (std::size_t i = 0; i < value.footprint.items.size(); ++i) {
                        qicad::visit(
                            [&](const auto& part) {
                                if (BRep2d hole = drilled(part, within); !hole.loops.empty()) {
                                    out.emplace_back(i, placed(std::move(hole), within.frame));
                                }
                            },
                            value.footprint.items[i]);
                    }
                } else if (BRep2d hole = drilled(value, on); !hole.loops.empty()) {
                    out.emplace_back(std::nullopt, std::move(hole));
                }
            },
            item);
        return out;
    }

    Vector2d detail::drillSize(const board::PadItem& pad, const board::FootprintInstanceItem& footprint) {
        return scaledDrillSize(pad, footprintPlacement(footprint).scale);
    }

    double detail::drillScale(const board::FootprintInstanceItem& footprint) {
        const Vector2d scale = footprintPlacement(footprint).scale;
        return (scale.x() + scale.y()) / 2.0;
    }

    board::ResolvedViaProtection detail::viaProtection(const board::ViaItem& via, const std::optional<board::Setup>& setup, std::int64_t version) {
        static const board::Setup none;
        const board::Setup& defaults = setup ? *setup : none;
        const bool inherits = version >= board::versions::viaProtectionDefaults;
        const auto side = [](const std::optional<board::ViaProtection>& own, const std::optional<board::ViaProtection>& inherited, bool front) {
            const auto of = [&](const std::optional<board::ViaProtection>& protection) {
                return protection ? (front ? protection->front : protection->back) : std::optional<bool>{};
            };
            return of(own).value_or(of(inherited).value_or(false));
        };
        static const std::optional<board::ViaProtection> unset;
        const auto& covering = inherits ? defaults.covering : unset;
        const auto& plugging = inherits ? defaults.plugging : unset;
        board::ResolvedViaProtection out;
        out.tentedFront = side(via.tenting, defaults.tenting, true);
        out.tentedBack = side(via.tenting, defaults.tenting, false);
        out.coveredFront = side(via.covering, covering, true);
        out.coveredBack = side(via.covering, covering, false);
        out.pluggedFront = side(via.plugging, plugging, true);
        out.pluggedBack = side(via.plugging, plugging, false);
        out.filled = via.filling.value_or(inherits && defaults.filling.value_or(false));
        out.capped = via.capping.value_or(inherits && defaults.capping.value_or(false));
        return out;
    }

    board::ResolvedViaProtection Board::protection(const board::ViaItem& via) const {
        return detail::viaProtection(via, setup(), version());
    }

    std::optional<board::ConductorType> board::StackupLayer::conductor() const {
        if (name.ends_with(".Cu")) {
            return ConductorType::Copper;
        }
        if (name.ends_with(".Paste")) {
            return ConductorType::SolderPaste;
        }
        if (type == "copper" && !insulator()) {
            return ConductorType::Copper;
        }
        return std::nullopt;
    }

    std::optional<board::InsulatorType> board::StackupLayer::insulator() const {
        if (name.ends_with(".Mask")) {
            return InsulatorType::SolderMask;
        }
        if (name.ends_with(".SilkS")) {
            return InsulatorType::Silkscreen;
        }
        if (name.ends_with(".Cu") || name.ends_with(".Paste")) {
            return std::nullopt;
        }
        if (type == "core") {
            return InsulatorType::Core;
        }
        if (type == "prepreg") {
            return InsulatorType::Prepreg;
        }
        return name.starts_with("dielectric") ? std::optional(InsulatorType::Other) : std::nullopt;
    }

    bool board::StackupLayer::isSubstrate() const {
        const std::optional<InsulatorType> is = insulator();
        return is == InsulatorType::Core || is == InsulatorType::Prepreg || is == InsulatorType::Other;
    }

    std::vector<board::StackupSublayer> board::StackupLayer::sections() const {
        std::vector<StackupSublayer> out;
        out.reserve(1 + sublayers.size());
        out.push_back(properties);
        out.insert(out.end(), sublayers.begin(), sublayers.end());
        return out;
    }

    bool detail::stackupBody(const board::StackupLayer& layer) {
        return layer.conductor() == board::ConductorType::Copper || layer.isSubstrate();
    }

    std::optional<double> detail::stackupThickness(const board::StackupLayer& layer) {
        if (!layer.properties.thickness) {
            return std::nullopt;
        }
        double out = *layer.properties.thickness;
        for (const auto& section : layer.sublayers) {
            if (!section.thickness) {
                return std::nullopt;
            }
            out += *section.thickness;
        }
        return out;
    }

    board::Stackup detail::effectiveStackup(const Board& board, const std::vector<std::string>& stack) {
        if (const auto& setup = board.setup(); setup && setup->stackup && !setup->stackup->layers.empty()) {
            return *setup->stackup;
        }
        constexpr double foil = 0.035;
        constexpr double mask = 0.01;
        const auto& general = board.generalSettings();
        const double thickness = general && general->thickness ? *general->thickness : 1.6;
        const auto has = [&](std::string_view name) { return std::ranges::find(board.layers(), name, &board::LayerDefinition::name) != board.layers().end(); };
        const int masks = (has("F.Mask") ? 1 : 0) + (has("B.Mask") ? 1 : 0);
        const std::size_t dielectrics = std::max<std::size_t>(stack.size(), 2) - 1;
        const double each = std::max(thickness - static_cast<double>(stack.size()) * foil - static_cast<double>(masks) * mask, 0.0) / static_cast<double>(dielectrics);
        board::Stackup out;
        const auto addMask = [&](const char* name, const char* type) {
            if (has(name)) {
                board::StackupLayer layer;
                layer.name = name;
                layer.type = type;
                layer.properties.thickness = mask;
                out.layers.push_back(std::move(layer));
            }
        };
        addMask("F.Mask", "Top Solder Mask");
        for (std::size_t k = 0; k < std::max<std::size_t>(stack.size(), 2); ++k) {
            if (k < stack.size()) {
                board::StackupLayer copper;
                copper.name = stack[k];
                copper.type = "copper";
                copper.properties.thickness = foil;
                out.layers.push_back(std::move(copper));
            }
            if (k < dielectrics) {
                board::StackupLayer dielectric;
                dielectric.name = "dielectric " + std::to_string(k + 1);
                dielectric.type = k % 2 == 0 ? "core" : "prepreg";
                dielectric.properties.thickness = each;
                out.layers.push_back(std::move(dielectric));
            }
        }
        addMask("B.Mask", "Bottom Solder Mask");
        return out;
    }

    board::Stackup Board::effectiveStackup() const {
        return detail::effectiveStackup(*this, detail::copperStack(*this));
    }

    detail::LayerDepths detail::layerDepths(const Board& board, const std::vector<std::string>& stack) {
        if (stack.empty()) {
            return {};
        }
        // Dielectric passed on the way to each foil, and each foil's own thickness.
        std::vector<double> dielectricBefore(stack.size(), 0.0);
        std::vector<double> foil(stack.size(), 0.0);
        double dielectric = 0.0;
        std::size_t next = 0;
        for (const auto& layer : effectiveStackup(board, stack).layers) {
            if (!stackupBody(layer)) {
                continue;
            }
            const auto thickness = stackupThickness(layer);
            if (!thickness) {
                return {};
            }
            if (next < stack.size() && layer.name == stack[next]) {
                dielectricBefore[next] = dielectric;
                foil[next] = *thickness;
                ++next;
            } else if (layer.isSubstrate()) {
                dielectric += *thickness;
            }
        }
        if (next != stack.size()) {
            return {};
        }
        LayerDepths out{std::vector<double>(stack.size(), 0.0), std::vector<double>(stack.size(), 0.0)};
        const std::size_t last = stack.size() - 1;
        const auto inFoil = [&](std::size_t l) { return l == 0 || l == last ? foil[l] : foil[l] / 2.0; };
        double fromFront = inFoil(0);
        for (std::size_t l = 1; l <= last; ++l) {
            fromFront += dielectricBefore[l] - dielectricBefore[l - 1] + inFoil(l);
            out.fromFront[l] = fromFront;
        }
        double fromBack = inFoil(last);
        for (std::size_t l = last; l-- > 0;) {
            fromBack += dielectricBefore[l + 1] - dielectricBefore[l] + inFoil(l);
            out.fromBack[l] = fromBack;
        }
        return out;
    }

    namespace {

        /// Opens `out` up on the layers `drill` names.
        void openSpan(detail::HoleOpenings& out, const std::optional<board::LayerSpanDrill>& drill, double scale, const std::vector<std::string>& stack) {
            if (!drill || !drill->size) {
                return;
            }
            const double diameter = *drill->size * scale;
            out.largest = std::max(out.largest, diameter);
            if (!drill->startLayer || !drill->endLayer) {
                return;
            }
            const auto start = std::ranges::find(stack, *drill->startLayer);
            const auto end = std::ranges::find(stack, *drill->endLayer);
            if (start == stack.end() || end == stack.end()) {
                return;
            }
            out.onLayer.resize(stack.size(), 0.0);
            for (auto l = static_cast<std::size_t>(std::min(start, end) - stack.begin()); l <= static_cast<std::size_t>(std::max(start, end) - stack.begin()); ++l) {
                out.onLayer[l] = std::max(out.onLayer[l], diameter);
            }
        }

        /// Opens `out` up from one face of the board, on the layers `machining` reaches.
        void openFromFace(detail::HoleOpenings& out, const std::optional<board::PostMachining>& machining, bool front, double scale, const std::vector<std::string>& stack,
                          const detail::LayerDepths& depths) {
            if (!machining || !machining->size || stack.empty()) {
                return;
            }
            const double size = *machining->size * scale;
            out.largest = std::max(out.largest, size);
            // A counterbore is its size all the way; a countersink with an angle narrows
            // by that angle, which with its size says how deep it is if nothing else does.
            const bool tapers = machining->kind == board::PostMachiningKind::Countersink && machining->angle;
            const double taper = tapers ? std::tan(machining->angle->radians() / 2.0) : 0.0;
            const double depth = machining->depth.value_or(taper > 0.0 ? size / 2.0 / taper : 0.0);
            const auto& distances = front ? depths.fromFront : depths.fromBack;
            out.onLayer.resize(stack.size(), 0.0);
            // With no stackup to say, it can still be told of the layer at its own face.
            if (distances.empty()) {
                out.needsStackup = true;
                if (depth > 0.0) {
                    const std::size_t own = front ? 0 : stack.size() - 1;
                    out.onLayer[own] = std::max(out.onLayer[own], size);
                }
                return;
            }
            for (std::size_t k = 0; k < stack.size(); ++k) {
                const std::size_t l = front ? k : stack.size() - 1 - k;
                // By whole nanometres, so that a depth to the layer does not reach it.
                if (std::llround(distances[l] * 1e6) >= std::llround(depth * 1e6)) {
                    break;
                }
                out.onLayer[l] = std::max(out.onLayer[l], size - 2.0 * distances[l] * taper);
            }
        }

    }  // namespace

    detail::HoleOpenings detail::holeOpenings(const board::ViaItem& via, const std::vector<std::string>& stack, const LayerDepths& depths) {
        HoleOpenings out;
        openSpan(out, via.backdrill, 1.0, stack);
        openSpan(out, via.tertiaryDrill, 1.0, stack);
        openFromFace(out, via.frontPostMachining, true, 1.0, stack, depths);
        openFromFace(out, via.backPostMachining, false, 1.0, stack, depths);
        return out;
    }

    detail::HoleOpenings detail::holeOpenings(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const std::vector<std::string>& stack,
                                              const LayerDepths& depths) {
        HoleOpenings out;
        if (pad.backdrill || pad.tertiaryDrill || pad.frontPostMachining || pad.backPostMachining) {
            const double scale = drillScale(footprint);
            openSpan(out, pad.backdrill, scale, stack);
            openSpan(out, pad.tertiaryDrill, scale, stack);
            openFromFace(out, pad.frontPostMachining, true, scale, stack, depths);
            openFromFace(out, pad.backPostMachining, false, scale, stack, depths);
        }
        return out;
    }

    BRep2d detail::openedHole(const BRep2d& hole, double diameter) {
        const Box2d box = hole.boundingBox();
        const Point2d centre{(box.start.x() + box.end.x()) / 2.0, (box.start.y() + box.end.y()) / 2.0};
        return joinedShapes({hole, geo::Circle2d{centre, diameter / 2.0}.brep()});
    }

    std::vector<detail::EffectiveHole> detail::effectiveHoles(const board::Item& item, const std::string& layer, const std::vector<std::string>& stack, const LayerDepths& depths) {
        std::vector<EffectiveHole> out;
        const auto at = static_cast<std::size_t>(std::ranges::find(stack, layer) - stack.begin());
        const auto* via = qicad::getIf<board::ViaItem>(&item);
        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
        for (auto& [child, hole] : drilledHoles(item, layer, stack)) {
            EffectiveHole effective{child, std::move(hole), false};
            const auto* pad = footprint && child ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*child]) : nullptr;
            if (via || pad) {
                const HoleOpenings openings = via ? holeOpenings(*via, stack, depths) : holeOpenings(*pad, *footprint, stack, depths);
                if (at < openings.onLayer.size() && openings.onLayer[at] > 0.0) {
                    BRep2d opened = openedHole(effective.shape, openings.onLayer[at]);
                    effective.opened = std::abs(opened.signedArea()) > std::abs(effective.shape.signedArea());
                    effective.shape = std::move(opened);
                }
            }
            out.push_back(std::move(effective));
        }
        return out;
    }

    Result<geo::BRep2d> Board::holeShape(const board::Item& item, const std::string& layer) const {
        const std::vector<std::string> stack = detail::copperStack(*this);
        if (std::ranges::find(stack, layer) == stack.end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a copper layer of the board"});
        }
        std::vector<BRep2d> holes;
        for (auto& [child, hole] : detail::drilledHoles(item, layer, stack)) {
            holes.push_back(std::move(hole));
        }
        return joined(std::move(holes));
    }

    Result<geo::BRep2d> Board::copperShape(const board::Item& item, const std::string& layer, const Environment& environment,
                                           std::vector<board::UndrawnItem>* undrawn) const {
        return copperShape(item, layer, environment, board::LandHoles::Drilled, undrawn);
    }

    Result<geo::BRep2d> Board::copperShape(const board::Item& item, const std::string& layer, const Environment& environment, board::LandHoles holes,
                                           std::vector<board::UndrawnItem>* undrawn) const {
        return copperShapes(item, layer, environment, holes, undrawn).transform([](std::vector<board::CopperShape> parts) {
            std::vector<BRep2d> shapes;
            shapes.reserve(parts.size());
            for (auto& part : parts) {
                shapes.push_back(std::move(part.shape));
            }
            return joined(std::move(shapes));
        });
    }

}  // namespace qicad
