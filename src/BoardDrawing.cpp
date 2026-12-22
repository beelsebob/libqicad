/// @file
/// detail::drawBoard: a board's layers drawn as pages of painting operations,
/// a page for each layer group, for the PDF, PostScript and SVG writers.
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/BoardDrawing.hpp"
#include "Detail/BoardJobs.hpp"
#include "Detail/Colours.hpp"
#include "Detail/Copper.hpp"
#include "Detail/Layers.hpp"
#include "Detail/WorksheetDrawing.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    Result<void> detail::refillAllZones(Board& board, const Environment& environment, const CustomRules* rules) {
        std::size_t expected = 0;
        for (const auto& zone : board.zones()) {
            if (!zone.keepout && !(zone.placement && zone.placement->enabled)) {
                ++expected;
            }
        }
        if (expected == 0) {
            return {};
        }
        // The fill runs on another thread; what it reports to is kept alive
        // by the completion as long as it needs it.
        struct Collected {
            std::mutex mutex;
            std::condition_variable changed;
            std::vector<board::ZoneFillResult> results;
            std::optional<Error> failure;
        };
        auto collected = std::make_shared<Collected>();
        board.refillZones(environment, rules, [collected](Result<board::ZoneFillResult> result) {
            const std::lock_guard lock(collected->mutex);
            if (result) {
                collected->results.push_back(std::move(*result));
            } else {
                collected->failure = std::move(result.error());
            }
            collected->changed.notify_all();
        });
        std::vector<board::ZoneFillResult> results;
        {
            std::unique_lock lock(collected->mutex);
            collected->changed.wait(lock, [&] { return collected->results.size() == expected || collected->failure; });
            if (collected->failure) {
                return std::unexpected(*collected->failure);
            }
            results = std::move(collected->results);
        }
        for (const auto& result : results) {
            if (auto applied = board.applyZoneFill(result); !applied) {
                return std::unexpected(applied.error());
            }
        }
        return {};
    }

    namespace {

        /// The value of the footprint field `name`, as stored.
        std::optional<std::string> fieldOf(const board::FootprintInstanceItem& footprint, std::string_view name) {
            for (const auto& child : footprint.footprint.items) {
                if (const auto* field = qicad::getIf<board::FootprintProperty>(&child); field && field->name == name) {
                    return field->attributes.text.text;
                }
            }
            return std::nullopt;
        }

        /// Whether every drilled pad of `footprint` is non-plated (and it has one).
        bool onlyNonPlatedHoles(const board::FootprintInstanceItem& footprint) {
            bool any = false;
            for (const auto& child : footprint.footprint.items) {
                if (const auto* pad = qicad::getIf<board::PadItem>(&child)) {
                    if (pad->type == board::PadType::NonPlatedThroughHole) {
                        any = true;
                    } else if (pad->type == board::PadType::ThroughHole) {
                        return false;
                    }
                }
            }
            return any;
        }

        /// The style a footprint's reference or value is drawn in on the
        /// silkscreen layer `layer` when `stylesheet` overrides it there.
        const ItemStyle* silkscreenOverride(const Stylesheet& stylesheet, const board::Item& item, const std::optional<std::size_t>& child,
                                            const std::string& layer) {
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            if (!footprint || !child || *child >= footprint->footprint.items.size()) {
                return nullptr;
            }
            const auto* field = qicad::getIf<board::FootprintProperty>(&footprint->footprint.items[*child]);
            if (!field) {
                return nullptr;
            }
            const bool front = layer == "F.SilkS";
            if (!front && layer != "B.SilkS") {
                return nullptr;
            }
            const std::optional<ItemStyle>* style = nullptr;
            if (field->name == "Reference") {
                style = front ? &stylesheet.pcb.frontSilkscreenReference : &stylesheet.pcb.backSilkscreenReference;
            } else if (field->name == "Value") {
                style = front ? &stylesheet.pcb.frontSilkscreenValue : &stylesheet.pcb.backSilkscreenValue;
            }
            return style && *style ? &**style : nullptr;
        }


        /// What the rats nest of `board` draws, on the board: a line for each link its nets lack,
        /// as `unconnected_items` finds them, or a ring where a link's ends are one above the other.
        Result<std::vector<geo::BRep2d>> ratsNest(const Board& board, const Environment& environment) {
            constexpr double ringRadius = 0.25;  // mm
            constexpr double samePlace = 1e-6;   // mm: the board's grid
            drc::RuleSet rules;
            rules.checks.emplace(drc::Check::UnconnectedItems, Severity::Error);
            const auto report = board.checkDesignRulesAndWait(std::move(rules), environment);
            if (!report) {
                return std::unexpected(report.error());
            }
            std::vector<geo::BRep2d> out;
            for (const drc::Violation& violation : report->violations) {
                if (violation.check != drc::Check::UnconnectedItems || violation.locations.size() != 2) {
                    continue;
                }
                const Point2d& from = violation.locations[0].point;
                const Point2d& to = violation.locations[1].point;
                if ((to - from).magnitude() < samePlace) {
                    out.push_back(geo::Circle2d{from, ringRadius}.brep());
                } else {
                    out.push_back(geo::BRep2d{{{{geo::Line2d{from, to}}}}});
                }
            }
            return out;
        }

        /// Lines of slope -1 (in drawing coordinates) `pitch` apart, centre
        /// to centre, across `region`'s box and on past it, to be clipped to
        /// `region`.
        std::vector<std::pair<Vector2d, Vector2d>> hatchLines(const geo::BRep2d& region, double pitch) {
            const geo::Box2d box = region.boundingBox();
            // Lines x + y = c, `pitch` apart square to them, step c by pitch √2.
            const double spacing = pitch * std::numbers::sqrt2;
            const double low = box.min().x() + box.min().y();
            const double high = box.max().x() + box.max().y();
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            for (double k = std::floor(low / spacing); k * spacing <= high; k += 1.0) {
                const double value = k * spacing;
                // Where the line crosses the box's left and right sides,
                // run on past them; the clip trims the rest.
                const double x0 = box.min().x() - spacing;
                const double x1 = box.max().x() + spacing;
                lines.emplace_back(Vector2d(x0, value - x0), Vector2d(x1, value - x1));
            }
            return lines;
        }

        /// One glyph of a label: which of Glyphs' shapes, and the matrix that
        /// places it.
        struct PlacedGlyph {
            std::size_t glyph;
            geo::Matrix3x3d matrix;
        };

        /// `glyphs`, each moved by `matrix` first.
        std::vector<PlacedGlyph> transformed(std::vector<PlacedGlyph> glyphs, const geo::Matrix3x3d& matrix) {
            for (auto& glyph : glyphs) {
                glyph.matrix = matrix * glyph.matrix;
            }
            return glyphs;
        }

        /// A pad's number and its net's name, or a via's net's name, drawn
        /// in their own styles.
        struct PadLabel {
            std::vector<PlacedGlyph> number;
            std::vector<PlacedGlyph> net;
            std::vector<PlacedGlyph> viaNet;
        };

        /// The characters labels are set in, each in the default font at a
        /// size of 1 with its pen's origin at its top left, outlined once
        /// however often it is drawn, so that the PDF can draw each once
        /// and place it wherever it appears.
        class Glyphs {
        public:
            explicit Glyphs(const Environment& environment) : _environment(environment) {}

            /// The characters' shapes, by PlacedGlyph::glyph.
            [[nodiscard]] const std::vector<geo::BRep2d>& shapes() const { return _shapes; }

            /// `text` as large as fits `box`, centred in it; nothing when
            /// nothing fits.  `text` is a net name's markup: `~{…}` is set
            /// with a bar over it, `^{…}` raised and `_{…}` lowered, both
            /// smaller; they nest.  Each character is placed where its pen
            /// would be in its run of like-set text: after the advance of
            /// those before it and any kerning against the one before.
            /// Characters are set alone, so ligatures and other shaping
            /// across them are lost, as is kerning from one run to the next.
            Result<std::vector<PlacedGlyph>> fitted(const std::string& text, const geo::Box2d& box) {
                const Vector2d room = box.max() - box.min();
                if (text.empty() || !(room.x() > 0.0) || !(room.y() > 0.0)) {
                    return std::vector<PlacedGlyph>{};
                }
                std::vector<Run> runs;
                std::vector<Bar> bars;
                std::size_t at = 0;
                parse(text, at, Run{}, false, runs, bars);
                // Lay the runs out at a size of 1: each glyph's pen, and each
                // bar as the box it covers.
                struct Set {
                    std::size_t glyph;
                    Vector2d pen;
                    Vector2d size;
                };
                std::vector<Set> set;
                double penX = 0.0;
                double top = 0.0;
                double bottom = 0.0;
                bool any = false;
                for (const Run& run : runs) {
                    const auto measured = measure(run.text);
                    if (!measured) {
                        return std::unexpected(measured.error());
                    }
                    for (std::size_t from = 0; from < run.text.size();) {
                        const std::size_t length = characterLength(run.text, from);
                        const std::string character = run.text.substr(from, length);
                        from += length;
                        // The pen is where the run so far ends, less this character's own advance.
                        const auto through = measure(run.text.substr(0, from));
                        const auto alone = measure(character);
                        if (!through || !alone) {
                            return std::unexpected(!through ? through.error() : alone.error());
                        }
                        const auto glyph = glyphOf(character);
                        if (!glyph) {
                            return std::unexpected(glyph.error());
                        }
                        if (*glyph) {
                            set.push_back({**glyph, Vector2d(penX + (through->x() - alone->x()) * run.scale, run.rise), Vector2d(run.scale, run.scale)});
                        }
                    }
                    const double width = measured->x() * run.scale;
                    if (run.bar && width > 0.0) {
                        Bar& bar = bars[*run.bar];
                        bar.left = bar.right ? bar.left : penX;
                        bar.right = penX + width;
                        bar.top = std::min(bar.top, run.rise);
                    }
                    if (width > 0.0 || measured->y() > 0.0) {
                        top = any ? std::min(top, run.rise) : run.rise;
                        bottom = any ? std::max(bottom, run.rise + measured->y() * run.scale) : run.rise + measured->y() * run.scale;
                        any = true;
                    }
                    penX += width;
                }
                // Each bar runs unbroken over its whole group, a little above
                // the group's highest text, a sixteenth of the group's size thick.
                for (const Bar& bar : bars) {
                    if (bar.right) {
                        const double barTop = bar.top - 0.1 * bar.scale;
                        set.push_back({barGlyph(), Vector2d(bar.left, barTop), Vector2d(*bar.right - bar.left, bar.scale / 16.0)});
                        top = std::min(top, barTop);
                    }
                }
                const Vector2d measured(penX, bottom - top);
                if (!(measured.x() > 0.0) || !(measured.y() > 0.0)) {
                    return std::vector<PlacedGlyph>{};
                }
                const double size = std::min(room.x() / measured.x(), room.y() / measured.y());
                const Vector2d origin = (box.min() + box.max()) / 2.0 - measured * size / 2.0 - Vector2d(0.0, top * size);
                std::vector<PlacedGlyph> out;
                out.reserve(set.size());
                for (const Set& placed : set) {
                    out.push_back({placed.glyph, geo::translationMatrix(origin + placed.pen * size) * geo::scaleMatrix(placed.size * size)});
                }
                return out;
            }

        private:
            const Environment& _environment;
            std::vector<geo::BRep2d> _shapes;
            std::map<std::string, std::optional<std::size_t>> _glyphs;
            std::map<std::string, Vector2d> _sizes;
            std::optional<std::size_t> _bar;

            /// A stretch of a label set alike: its size and how far it is
            /// lowered (both relative to plain text), and the bar over it, if any.
            struct Run {
                std::string text;
                double scale = 1.0;
                double rise = 0.0;
                std::optional<std::size_t> bar;
            };

            /// A bar over a `~{…}` group: the group's size, and, once laid
            /// out, the extent of the text under it and that text's top.
            struct Bar {
                double scale;
                double top;
                double left = 0.0;
                std::optional<double> right;
            };

            /// The runs of `text` from `at`, set as `style`, until the `}`
            /// closing a group when `nested` (which is consumed) or the end.
            /// Each outermost `~{…}` group adds one bar to `bars`.  A marker not followed by `{` and an unmatched `}` are text.
            static void parse(const std::string& text, std::size_t& at, const Run& style, bool nested, std::vector<Run>& runs, std::vector<Bar>& bars) {
                Run run = style;
                const auto flush = [&] {
                    if (!run.text.empty()) {
                        runs.push_back(run);
                        run.text.clear();
                    }
                };
                while (at < text.size()) {
                    const char c = text[at];
                    if (nested && c == '}') {
                        ++at;
                        break;
                    }
                    if ((c == '~' || c == '^' || c == '_') && at + 1 < text.size() && text[at + 1] == '{') {
                        flush();
                        at += 2;
                        // Raised and lowered text is set at 0.7 the size; a
                        // convention of this library's, not taken from KiCad.
                        Run inner = style;
                        inner.text.clear();
                        if (c == '~') {
                            if (!inner.bar) {
                                inner.bar = bars.size();
                                bars.push_back({style.scale, style.rise, 0.0, std::nullopt});
                            }
                        } else {
                            inner.scale = style.scale * 0.7;
                            inner.rise = style.rise + (c == '^' ? -0.25 : 0.45) * style.scale;
                        }
                        parse(text, at, inner, true, runs, bars);
                        continue;
                    }
                    run.text += c;
                    ++at;
                }
                flush();
            }

            /// The unit square, drawn stretched as a bar.
            std::size_t barGlyph() {
                if (!_bar) {
                    geo::BRep2d::Loop loop;
                    const Point2d corners[] = {Point2d(0.0, 0.0), Point2d(1.0, 0.0), Point2d(1.0, 1.0), Point2d(0.0, 1.0)};
                    for (std::size_t i = 0; i < 4; ++i) {
                        loop.edges.emplace_back(geo::Line2d{corners[i], corners[(i + 1) % 4]});
                    }
                    _bar = _shapes.size();
                    _shapes.push_back(geo::BRep2d{{loop}});
                }
                return *_bar;
            }

            /// The bytes of the UTF-8 character at `at` in `text`.
            static std::size_t characterLength(const std::string& text, std::size_t at) {
                const auto lead = static_cast<unsigned char>(text[at]);
                const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                return std::min(length, text.size() - at);
            }

            static Text unitText(const std::string& text) {
                Text out{.text = text};
                out.font.height = 1.0;
                out.font.width = 1.0;
                return out;
            }

            /// The size of `text` at a size of 1.
            Result<Vector2d> measure(const std::string& text) {
                if (const auto found = _sizes.find(text); found != _sizes.end()) {
                    return found->second;
                }
                const auto measured = unitText(text).font.measureText(text, _environment.fontPaths, _environment.useSystemFonts);
                if (!measured) {
                    return std::unexpected(measured.error());
                }
                return _sizes.emplace(text, *measured).first->second;
            }

            /// The shape of `character`, or none when it draws nothing.
            Result<std::optional<std::size_t>> glyphOf(const std::string& character) {
                if (const auto found = _glyphs.find(character); found != _glyphs.end()) {
                    return found->second;
                }
                Text text = unitText(character);
                text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
                auto shape = text.brep(_environment.fontPaths, _environment.useSystemFonts);
                if (!shape) {
                    return std::unexpected(shape.error());
                }
                std::optional<std::size_t> glyph;
                if (!shape->loops.empty()) {
                    glyph = _shapes.size();
                    _shapes.push_back(std::move(*shape));
                }
                return _glyphs.emplace(character, glyph).first->second;
            }
        };

        /// `name` without its sheet path: what follows its last `/` outside
        /// any markup braces.
        std::string shortNetName(const std::string& name) {
            std::size_t start = 0;
            int depth = 0;
            for (std::size_t at = 0; at < name.size(); ++at) {
                if (name[at] == '{') {
                    ++depth;
                } else if (name[at] == '}' && depth > 0) {
                    --depth;
                } else if (name[at] == '/' && depth == 0) {
                    start = at + 1;
                }
            }
            return name.substr(start);
        }

        /// The label of the pad `child` of `footprint`, whose copper is
        /// `copper` (board coordinates): the pad's box in the footprint's
        /// frame (a quarter turn more when taller than wide), turned with the footprint but not mirrored or scaled, cut
        /// in two across, its number fitted in the top half and its net's
        /// name without its sheet path (`x` when it has none or is an `unconnected…` one) in the bottom, each half kept in from every side by 3% of the pad's shorter side.
        /// Turned a half turn more when, once drawn through `view`, its up
        /// would point below the horizontal (or, upright on its side, to the
        /// right), so it never reads upside down.  In board coordinates; no
        /// glyphs for a child that is no pad.
        Result<PadLabel> padLabel(const board::FootprintInstanceItem& footprint, std::size_t child, const geo::BRep2d& copper,
                                  const geo::Matrix3x3d& view, Glyphs& glyphs) {
            const auto* pad = child < footprint.footprint.items.size() ? qicad::getIf<board::PadItem>(&footprint.footprint.items[child]) : nullptr;
            if (!pad || copper.loops.empty()) {
                return PadLabel{};
            }
            geo::RigidTransform frame(footprint.position().position, footprint.position().angle);
            geo::Box2d box = copper.transformed(frame.inverseMatrix()).boundingBox();
            // A pad taller than it is wide is labelled along its length.
            if (box.max().y() - box.min().y() > box.max().x() - box.min().x()) {
                frame = geo::RigidTransform(footprint.position().position, footprint.position().angle + geo::Angle<double>::degrees(90.0));
                box = copper.transformed(frame.inverseMatrix()).boundingBox();
            }
            // Each half is kept in from every side by 3% of the pad's shorter side.
            const double padding = 0.03 * std::min(box.max().x() - box.min().x(), box.max().y() - box.min().y());
            const double middle = (box.min().y() + box.max().y()) / 2.0;
            const geo::Box2d top{box.min() + padding, Vector2d(box.max().x(), middle) - padding};
            const geo::Box2d bottom{Vector2d(box.min().x(), middle) + padding, box.max() - padding};
            auto number = glyphs.fitted(pad->number, top);
            if (!number) {
                return std::unexpected(number.error());
            }
            // A pad with no net, or one KiCad named only for being
            // unconnected, is shown as `x`.
            const bool unconnected = !pad->net || pad->net->name.empty() || pad->net->name.starts_with("unconnected");
            auto net = glyphs.fitted(unconnected ? std::string("x") : shortNetName(pad->net->name), bottom);
            if (!net) {
                return std::unexpected(net.error());
            }
            // Up is -y, as KiCad displays the board.
            const Vector2d up = transformDirection(view * frame.matrix(), Vector2d(0.0, -1.0));
            const double tolerance = 1e-9 * up.magnitude();
            geo::Matrix3x3d placement = frame.matrix();
            if (up.y() > tolerance || (std::abs(up.y()) <= tolerance && up.x() > 0.0)) {
                placement = placement * aboutPoint(affineMatrix(geo::Matrix<2, 2, double>{{-1.0, 0.0}, {0.0, -1.0}}), (box.min() + box.max()) / 2.0);
            }
            return PadLabel{transformed(std::move(*number), placement), transformed(std::move(*net), placement), {}};
        }

        /// The label of a via on `net`, whose copper is `copper` (board
        /// coordinates): its net's name without its sheet path, fitted in
        /// the square inscribed in the copper's box, kept in from every side
        /// by 3% of its side, set upright once drawn through `view`.  No
        /// glyphs for a via with no net or an `unconnected…` one.
        Result<PadLabel> viaLabel(const NetName& net, const geo::BRep2d& copper, const geo::Matrix3x3d& view, Glyphs& glyphs) {
            if (copper.loops.empty() || net.name.empty() || net.name.starts_with("unconnected")) {
                return PadLabel{};
            }
            const geo::Box2d box = copper.boundingBox();
            const Vector2d centre = (box.min() + box.max()) / 2.0;
            const double half = std::min(box.max().x() - box.min().x(), box.max().y() - box.min().y()) / (2.0 * std::sqrt(2.0)) * 0.94;
            auto text = glyphs.fitted(shortNetName(net.name), geo::Box2d{Vector2d(-half), Vector2d(half)});
            if (!text) {
                return std::unexpected(text.error());
            }
            // Fitted about the origin, then set along the board directions
            // `view` draws rightward and downward, so it reads upright
            // however the view turns or mirrors the board.
            const Vector2d a = transformDirection(view, Vector2d(1.0, 0.0));
            const Vector2d b = transformDirection(view, Vector2d(0.0, 1.0));
            const double det = a.x() * b.y() - b.x() * a.y();
            if (det == 0.0) {
                return PadLabel{};
            }
            const Vector2d right = Vector2d(b.y(), -a.y()) / det;
            const Vector2d down = Vector2d(-b.x(), a.x()) / det;
            const Vector2d r = right / right.magnitude();
            const Vector2d d = down / down.magnitude();
            const geo::Matrix3x3d placement = affineMatrix(geo::Matrix<2, 2, double>{{r.x(), r.y()}, {d.x(), d.y()}}, centre);
            return PadLabel{{}, {}, transformed(std::move(*text), placement)};
        }

        /// The label of a track on `net`, `width` wide: its net's name without
        /// its sheet path, as large as fits a box centred on `centre` (board
        /// coordinates) running along `direction`, `2 * halfLength` long and
        /// as tall as 80% of the width, set to read left to right once drawn
        /// through `view` (bottom to top when it runs straight up the page).
        /// With a `bend`, the centre of the arc the track follows, each glyph
        /// is then turned about it by its distance along the label over the
        /// arc's radius, so the label follows the arc.  No glyphs for a track
        /// with no net or an `unconnected…` one, or whose box is no longer
        /// than it is tall.  This placement is our own convention.
        Result<PadLabel> trackLabel(const std::optional<NetName>& net, double width, const Vector2d& centre, const Vector2d& direction,
                                    double halfLength, const std::optional<Vector2d>& bend, const geo::Matrix3x3d& view, Glyphs& glyphs) {
            const double halfHeight = 0.4 * width;
            if (!net || net->name.empty() || net->name.starts_with("unconnected") || !(halfHeight > 0.0) || !(halfLength > halfHeight)) {
                return PadLabel{};
            }
            auto text = glyphs.fitted(shortNetName(net->name), geo::Box2d{Vector2d(-halfLength, -halfHeight), Vector2d(halfLength, halfHeight)});
            if (!text) {
                return std::unexpected(text.error());
            }
            // Along the track as `view` draws it, turned to point right (or
            // up, -y, when it runs straight up and down), with down a quarter
            // turn clockwise from it, both taken back to the board.
            Vector2d along = transformDirection(view, direction);
            const double tolerance = 1e-9 * along.magnitude();
            if (along.x() < -tolerance || (std::abs(along.x()) <= tolerance && along.y() > 0.0)) {
                along = -along;
            }
            const Vector2d a = transformDirection(view, Vector2d(1.0, 0.0));
            const Vector2d b = transformDirection(view, Vector2d(0.0, 1.0));
            const double det = a.x() * b.y() - b.x() * a.y();
            if (det == 0.0) {
                return PadLabel{};
            }
            // Board direction drawn as `v`, through the inverse of [a b].
            const auto onBoard = [&](const Vector2d& v) {
                const Vector2d out((v.x() * b.y() - v.y() * b.x()) / det, (a.x() * v.y() - a.y() * v.x()) / det);
                return out / out.magnitude();
            };
            const Vector2d r = onBoard(along);
            const Vector2d d = onBoard(Vector2d(-along.y(), along.x()));
            const geo::Matrix3x3d placement = affineMatrix(geo::Matrix<2, 2, double>{{r.x(), r.y()}, {d.x(), d.y()}}, centre);
            if (bend) {
                // In the label's frame the arc's centre is straight below
                // (or above) its middle; each glyph's horizontal middle on the
                // label's centre line is taken that far round the arc.
                const double below = (*bend - centre).dot(d);
                if (below == 0.0) {
                    return PadLabel{};
                }
                const Vector2d pivot(0.0, below);
                for (auto& glyph : *text) {
                    const geo::Box2d box = glyphs.shapes()[glyph.glyph].boundingBox();
                    const double middle = transformPoint(glyph.matrix * geo::scaleMatrix(Vector2d(1.0, -1.0)), (box.min() + box.max()) / 2.0).x();
                    glyph.matrix = aboutPoint(rotationMatrix(geo::Angle<double>::radians(middle / below)), pivot) *
                                   geo::translationMatrix(Vector2d(-middle, 0.0)) * glyph.matrix;
                }
            }
            return PadLabel{{}, transformed(std::move(*text), placement), {}};
        }

        /// A straight track's label, in the segment's body between its
        /// rounded ends: as long as the segment less its width, centred on
        /// its middle.
        Result<PadLabel> trackLabel(const board::SegmentItem& segment, const geo::Matrix3x3d& view, Glyphs& glyphs) {
            const double width = std::max(segment.width.value_or(0.0), 0.0);
            const geo::Matrix3x3d frame = segment.position().matrix();
            return trackLabel(segment.net, width, transformPoint(frame, segment.end / 2.0), transformDirection(frame, segment.end),
                              (segment.end.magnitude() - width) / 2.0, std::nullopt, view, glyphs);
        }

        /// An arc track's label, following the arc through its middle: as
        /// long as the arc less its width.  None on an arc bent tighter than
        /// half its width, where the label's inner side would fold over.
        Result<PadLabel> trackLabel(const board::TrackArcItem& track, const geo::Matrix3x3d& view, Glyphs& glyphs) {
            const double width = std::max(track.width.value_or(0.0), 0.0);
            const geo::Arc2d& arc = track.arc;
            if (!(arc.radius > width / 2.0)) {
                return PadLabel{};
            }
            const geo::Matrix3x3d frame = track.position().matrix();
            const Vector2d middle = arc.midPoint();
            const Vector2d radial = middle - arc.center;
            return trackLabel(track.net, width, transformPoint(frame, middle), transformDirection(frame, Vector2d(-radial.y(), radial.x())),
                              (arc.length() - width) / 2.0, transformPoint(frame, arc.center), view, glyphs);
        }

    }  // namespace

    Result<detail::Drawing> detail::drawBoard(const Board& self, const Environment& baseEnvironment, const CustomRules* rules, FootprintPopupStyle footprintPopups) {
        const Stylesheet& stylesheet = *baseEnvironment.stylesheet;
        const DrawingSettings& settings = stylesheet.pcb.drawing;

        // Refilling works on a copy, so this board is left as it is.
        std::optional<Board> refilled;
        Environment environment = baseEnvironment;
        if (settings.variant) {
            environment.variant = settings.variant;
        }
        if (settings.refillZones) {
            refilled.emplace(self);
            environment.board = &*refilled;
            if (auto filled = refillAllZones(*refilled, environment, rules); !filled) {
                return std::unexpected(filled.error());
            }
        } else {
            environment.board = &self;
        }
        const Board& board = refilled ? *refilled : self;

        // The layer groups: those asked for, else each copper layer alone.
        struct Group {
            std::vector<std::string> layers;  ///< Drawn in order: the group's last layer first.
            std::string title;
        };
        std::vector<Group> groups;
        /// Whether some layer of the board has the canonical name `name`.
        const auto canonical = [&](const std::string& name) {
            return std::ranges::any_of(board.layers(), [&](const auto& definition) { return definition.name == name; });
        };
        /// The display name of the board's layer `definition` when it may
        /// stand for the layer: it has one, and no layer has it as its
        /// canonical name.
        const auto displayName = [&](const board::LayerDefinition& definition) -> std::optional<std::string> {
            if (definition.displayName && !canonical(*definition.displayName)) {
                return definition.displayName;
            }
            return std::nullopt;
        };
        /// The canonical name of the board's layer `specifier` names, if it
        /// has one: by ID, canonical name, or else display name.
        const auto layerName = [&](const LayerSpecifier& specifier) -> std::optional<std::string> {
            if (const auto* name = std::get_if<std::string>(&specifier)) {
                const auto found = board.findLayer(*name);
                return found ? std::optional(found->name) : std::nullopt;
            }
            for (const auto& definition : board.layers()) {
                if (definition.id >= 0 && static_cast<std::size_t>(definition.id) == std::get<std::size_t>(specifier)) {
                    return definition.name;
                }
            }
            return std::nullopt;
        };
        /// The style of the layer named `name`: the stylesheet's for its
        /// display name when it has one there, else for its canonical name.
        const auto layerStyle = [&](const std::string& name) -> const ItemStyle& {
            for (const auto& definition : board.layers()) {
                if (definition.name == name) {
                    if (const auto display = displayName(definition)) {
                        if (const auto found = stylesheet.pcb.layers.find(*display); found != stylesheet.pcb.layers.end()) {
                            return found->second;
                        }
                    }
                    break;
                }
            }
            return stylesheet.pcb.layerStyle(name);
        };
        if (settings.layers.empty()) {
            for (const auto& definition : board.layers()) {
                if (definition.name.ends_with(".Cu")) {
                    groups.push_back({{definition.name}, definition.name});
                }
            }
        }
        for (const auto& style : settings.layers) {
            if (style.layers.empty()) {
                continue;
            }
            if (style.primaryLayer >= style.layers.size()) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "a layer group's primary layer is not one of its layers"});
            }
            Group group;
            for (auto layer = style.layers.rbegin(); layer != style.layers.rend(); ++layer) {
                if (auto name = layerName(*layer)) {
                    group.layers.push_back(std::move(*name));
                }
            }
            const LayerSpecifier& primary = style.layers[style.primaryLayer];
            group.title = layerName(primary).value_or(std::visit(
                [](const auto& s) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(s)>, std::string>) {
                        return s;
                    } else {
                        return "layer " + std::to_string(s);
                    }
                },
                primary));
            groups.push_back(std::move(group));
        }
        if (groups.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there are no layers to draw"});
        }

        // Each layer's copper and holes, in drawing coordinates, by the style
        // they are drawn in.
        // Each net's style on each layer, when coloured by net: the layer's
        // (or the via style) in the net's colour.
        std::map<std::string, std::optional<Color4f>> netColours;
        const auto netColourOf = [&](const NetName& net) -> std::optional<Color4f> {
            if (!settings.netColours || !environment.project || net.name.empty()) {
                return std::nullopt;
            }
            const auto [found, added] = netColours.try_emplace(net.name);
            if (added) {
                found->second = environment.project->netColour(net);
            }
            return found->second;
        };
        std::vector<std::unique_ptr<ItemStyle>> netStyles;  // stable addresses for Drawn
        constexpr float zoneFillOpacity = 0.85f;

        struct Drawn {
            const ItemStyle* style;
            geo::BRep2d shape;
            bool filled;  ///< Copper is filled whatever its style.
            float opacity = 1.0f;  ///< Zone fills are drawn see-through.
            /// When positive, the shape is not painted but hatched: lines of
            /// slope -1 stroked in the style with this much clear between
            /// them, cut to it.
            double hatchSpacing = 0.0;
        };
        std::map<std::string, std::vector<Drawn>> drawn;
        // The lines of text each layer draws, on the board, laid invisibly
        // over the drawn glyphs so the text can be found.
        std::map<std::string, std::vector<detail::TextLine>> layerText;
        // Each copper layer's pad labels, by the pad they label (its
        // footprint and its index there), so a pad on several layers of a
        // group is labelled once.
        using PadKey = std::pair<const board::Item*, std::size_t>;
        std::map<std::string, std::vector<std::pair<PadKey, PadLabel>>> padLabels;
        Glyphs glyphs(environment);
        // The board's shapes show their text with the board's variables
        // whatever the environment's board, so they are given one without
        // it, which they would otherwise copy the environment to clear.
        Environment shapesEnvironment = environment;
        shapesEnvironment.board = nullptr;
        std::optional<geo::Box2d> extent;
        const auto grow = [&](const geo::Box2d& box) {
            extent = extent ? geo::Box2d{Vector2d(std::min(extent->min().x(), box.min().x()), std::min(extent->min().y(), box.min().y())),
                                         Vector2d(std::max(extent->max().x(), box.max().x()), std::max(extent->max().y(), box.max().y()))}
                            : box;
        };
        // What each non-copper layer draws, in board coordinates, with the
        // style override of each part that has one.
        struct Part {
            const ItemStyle* style;
            geo::BRep2d shape;
            bool zone;
        };
        std::map<std::string, std::vector<Part>> layerParts;
        const auto partsOn = [&](const std::string& name) -> Result<const std::vector<Part>*> {
            const auto [found, added] = layerParts.try_emplace(name);
            if (added) {
                for (const auto& item : board.items()) {
                    auto parts = BoardAccess::shapesWithText(board, item, name, shapesEnvironment, layerText[name]);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    for (auto& part : *parts) {
                        found->second.push_back({silkscreenOverride(stylesheet, item, part.child, name), std::move(part.shape),
                                                 std::holds_alternative<board::ZoneItemPtr>(item)});
                    }
                }
            }
            return &found->second;
        };

        // Each zone on layer `name`, outlined over the layer's shapes: the
        // outline as the user drew it, not its fill, stroked thinly in the
        // layer's colour (or its net's, when coloured by net), with a band
        // just inside it hatched in the same strokes.
        constexpr double zoneOutlineWidth = 0.05;  // mm
        constexpr double zoneHatchBand = 0.75;     // mm
        constexpr double zoneHatchSpacing = 0.4;   // mm
        const auto outlineZones = [&](const std::string& name, std::vector<Drawn>& shapes) {
            std::map<std::string, const ItemStyle*> styles;  // by net, "" uncoloured
            for (auto it = board.zones(); it != ZoneIterator(); ++it) {
                const board::ZoneItem& zone = *it;
                if (!detail::takesLayer(zone.layers, name)) {
                    continue;
                }
                // A footprint's zone is stored in the footprint's frame.
                geo::Matrix3x3d frame = zone.position().matrix();
                if (it.childIndex()) {
                    frame = detail::footprintFrame(qicad::get<board::FootprintInstanceItem>(board.items()[it.itemIndex()])) * frame;
                }
                geo::BRep2d outline = detail::placedShape(detail::zoneOutline(zone), frame);
                if (outline.loops.empty()) {
                    continue;
                }
                if (outline.signedArea() < 0.0) {
                    for (auto& loop : outline.loops) {
                        loop = loop.reversed();
                    }
                }
                const auto colour = zone.net ? netColourOf(*zone.net) : std::nullopt;
                const ItemStyle*& style = styles[colour ? zone.net->name : std::string()];
                if (!style) {
                    auto& stroked = netStyles.emplace_back(std::make_unique<ItemStyle>(layerStyle(name)));
                    stroked->fill = board::FillType::None;
                    stroked->strokeWidth = zoneOutlineWidth;
                    if (colour) {
                        stroked->color = *colour;
                    }
                    style = stroked.get();
                }
                outline = outline.transformed(settings.transform);
                grow(outline.boundingBox());
                geo::BRep2d band = outline.subtracted(outline.expanded(-zoneHatchBand));
                if (!band.loops.empty()) {
                    shapes.push_back({style, std::move(band), false, 1.0f, zoneHatchSpacing});
                }
                shapes.push_back({style, std::move(outline), false});
            }
        };

        // The board area, inside Edge.Cuts, beneath every page's layers.
        const geo::BRep2d boardArea = detail::boardRegion(board).transformed(settings.transform);
        if (!boardArea.loops.empty()) {
            grow(boardArea.boundingBox());
        }

        for (const auto& group : groups) {
            for (const auto& name : group.layers) {
                if (drawn.contains(name)) {
                    continue;
                }
                auto& shapes = drawn[name];
                if (!name.ends_with(".Cu")) {
                    auto parts = partsOn(name);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    // Silkscreen trimmed away where its side's mask is open.
                    // Each opening is kept apart, with its bounds, so a part
                    // is cut only by the openings near it.
                    struct Opening {
                        const geo::BRep2d* shape;
                        geo::Box2d box;
                    };
                    std::vector<Opening> openings;
                    if (settings.trimSilkscreenToSolderMask && (name == "F.SilkS" || name == "B.SilkS")) {
                        const std::string mask = name == "F.SilkS" ? "F.Mask" : "B.Mask";
                        if (std::ranges::find(board.layers(), mask, &board::LayerDefinition::name) != board.layers().end()) {
                            auto maskParts = partsOn(mask);
                            if (!maskParts) {
                                return std::unexpected(maskParts.error());
                            }
                            for (const auto& part : **maskParts) {
                                if (!part.shape.loops.empty()) {
                                    openings.push_back({&part.shape, part.shape.boundingBox()});
                                }
                            }
                        }
                    }
                    const auto overlap = [](const geo::Box2d& a, const geo::Box2d& b) {
                        return a.min().x() <= b.max().x() && b.min().x() <= a.max().x() && a.min().y() <= b.max().y() && b.min().y() <= a.max().y();
                    };
                    std::vector<geo::BRep2d> near;
                    for (const auto& part : **parts) {
                        near.clear();
                        if (!openings.empty() && !part.shape.loops.empty()) {
                            const geo::Box2d box = part.shape.boundingBox();
                            for (const auto& opening : openings) {
                                if (overlap(box, opening.box)) {
                                    near.push_back(*opening.shape);
                                }
                            }
                        }
                        geo::BRep2d shape = near.empty() ? part.shape : part.shape.subtracted(std::span<const geo::BRep2d>(near));
                        if (shape.loops.empty()) {
                            continue;
                        }
                        shape = shape.transformed(settings.transform);
                        grow(shape.boundingBox());
                        shapes.push_back({part.style ? part.style : &layerStyle(name), std::move(shape), true, part.zone ? zoneFillOpacity : 1.0f});
                    }
                    outlineZones(name, shapes);
                    continue;
                }
                // Vias' rings over the tracks they join, holes over both.
                std::vector<Drawn> vias;
                std::vector<Drawn> holes;
                for (const auto& item : board.items()) {
                    auto parts = BoardAccess::shapesWithText(board, item, name, shapesEnvironment, layerText[name]);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    const bool via = std::holds_alternative<board::ViaItemPtr>(item);
                    const float opacity = std::holds_alternative<board::ZoneItemPtr>(item) ? zoneFillOpacity : 1.0f;
                    for (auto& part : *parts) {
                        geo::BRep2d shape = part.shape.transformed(settings.transform);
                        grow(shape.boundingBox());
                        const ItemStyle* style = via ? &stylesheet.pcb.via : &layerStyle(name);
                        if (const auto colour = part.net ? netColourOf(*part.net) : std::nullopt) {
                            auto& coloured = netStyles.emplace_back(std::make_unique<ItemStyle>(*style));
                            coloured->color = *colour;
                            style = coloured.get();
                        }
                        if (via && part.net) {
                            auto label = viaLabel(*part.net, part.shape, settings.transform, glyphs);
                            if (!label) {
                                return std::unexpected(label.error());
                            }
                            if (!label->viaNet.empty()) {
                                padLabels[name].push_back({{&item, 0}, {{}, {}, transformed(std::move(label->viaNet), settings.transform)}});
                            }
                        }
                        const auto* segment = qicad::getIf<board::SegmentItem>(&item);
                        const auto* arc = qicad::getIf<board::TrackArcItem>(&item);
                        if (segment || arc) {
                            auto label = segment ? trackLabel(*segment, settings.transform, glyphs) : trackLabel(*arc, settings.transform, glyphs);
                            if (!label) {
                                return std::unexpected(label.error());
                            }
                            if (!label->net.empty()) {
                                padLabels[name].push_back({{&item, 0}, {{}, transformed(std::move(label->net), settings.transform), {}}});
                            }
                        }
                        if (part.child) {
                            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                                auto label = padLabel(*footprint, *part.child, part.shape, settings.transform, glyphs);
                                if (!label) {
                                    return std::unexpected(label.error());
                                }
                                if (!label->number.empty() || !label->net.empty()) {
                                    padLabels[name].push_back({{&item, *part.child},
                                                               {transformed(std::move(label->number), settings.transform),
                                                                transformed(std::move(label->net), settings.transform), {}}});
                                }
                            }
                        }
                        (via ? vias : shapes).push_back({style, std::move(shape), !via, opacity});
                    }
                    auto hole = board.holeShape(item, name);
                    if (!hole) {
                        return std::unexpected(hole.error());
                    }
                    if (!hole->loops.empty()) {
                        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                        const bool nonPlated = footprint && onlyNonPlatedHoles(*footprint);
                        holes.push_back({nonPlated ? &stylesheet.pcb.nonPlatedHole : &stylesheet.pcb.background, hole->transformed(settings.transform), true});
                    }
                }
                std::move(vias.begin(), vias.end(), std::back_inserter(shapes));
                std::move(holes.begin(), holes.end(), std::back_inserter(shapes));
                outlineZones(name, shapes);
            }
        }

        // The rats nest, over every page with copper.
        const auto hasCopper = [](const Group& group) {
            return std::ranges::any_of(group.layers, [](const std::string& name) { return name.ends_with(".Cu"); });
        };
        std::vector<geo::BRep2d> missingLinks;
        if (settings.ratsNest && std::ranges::any_of(groups, hasCopper)) {
            auto links = ratsNest(board, environment);
            if (!links) {
                return std::unexpected(links.error());
            }
            for (const auto& link : *links) {
                grow(missingLinks.emplace_back(link.transformed(settings.transform)).boundingBox());
            }
        }

        // The footprints' popups, on the sides asked for.
        std::vector<DrawnPage::Popup> popups;
        if (footprintPopups.any()) {
            for (const auto& item : board.items()) {
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                if (!footprint) {
                    continue;
                }
                const BoardSide side = footprint->layer() == "B.Cu" ? BoardSide::Back : BoardSide::Front;
                if (!footprintPopups.test(static_cast<std::size_t>(side))) {
                    continue;
                }
                auto box = footprint->boundingBox(environment);
                if (!box) {
                    return std::unexpected(box.error());
                }
                const geo::BRep2d outline{{{{geo::Line2d{box->min(), Vector2d(box->max().x(), box->min().y())},
                                             geo::Line2d{Vector2d(box->max().x(), box->min().y()), box->max()},
                                             geo::Line2d{box->max(), Vector2d(box->min().x(), box->max().y())},
                                             geo::Line2d{Vector2d(box->min().x(), box->max().y()), box->min()}}}}};
                const std::string reference = fieldOf(*footprint, "Reference").value_or("?");
                const std::string value = fieldOf(*footprint, "Value").value_or("");
                popups.push_back({outline.transformed(settings.transform).boundingBox(), value.empty() ? reference : reference + ": " + value});
            }
        }

        Drawing drawing;
        // Every page of a board is the same size, mapped the same way.
        double pageWidth = 0.0;
        double pageHeight = 0.0;
        PageMapping mapping;
        constexpr double pointsPerMillimetre = 72.0 / 25.4;
        // With the worksheet: the board's paper at full size, its worksheet
        // the project's drawing sheet when it names one that can be found
        // (none for `empty.kicad_wks`), else the stylesheet's.
        std::optional<Vector2d> paper;
        std::optional<worksheet::Content> projectSheet;
        const worksheet::Content* sheet = nullptr;
        if (settings.worksheet) {
            auto size = paperSize(board.pageSetup());
            if (!size) {
                return std::unexpected(size.error());
            }
            paper = *size;
            sheet = &stylesheet.worksheet;
            const project::PcbnewSettings* pcbnew = environment.project && environment.project->pcbnewSettings() ? &*environment.project->pcbnewSettings() : nullptr;
            if (pcbnew && pcbnew->pageLayoutDescriptionFile && !pcbnew->pageLayoutDescriptionFile->empty()) {
                const std::string& file = *pcbnew->pageLayoutDescriptionFile;
                if (std::filesystem::path(file).filename() == "empty.kicad_wks") {
                    sheet = nullptr;
                } else if (auto loaded = environment.loadWorksheet(file)) {
                    projectSheet = loaded->content();
                    sheet = &*projectSheet;
                } else if (loaded.error().code != ErrorCode::IoError) {
                    return std::unexpected(loaded.error());
                }
            }
            pageWidth = paper->x() * pointsPerMillimetre;
            pageHeight = paper->y() * pointsPerMillimetre;
            mapping = PageMapping{pointsPerMillimetre, Vector2d(0.0), pageHeight};
        } else {
            // A4 landscape, everything drawn fitted inside a margin, the same on every page.
            pageWidth = 842.0;
            pageHeight = 595.0;
            constexpr double margin = 36.0;
            const geo::Box2d box = extent.value_or(geo::Box2d{Vector2d(0.0), Vector2d(1.0)});
            const double spanX = std::max(box.max().x() - box.min().x(), 1e-3);
            const double spanY = std::max(box.max().y() - box.min().y(), 1e-3);
            const double scale = std::min((pageWidth - 2 * margin) / spanX, (pageHeight - 2 * margin - 18.0) / spanY);
            mapping = PageMapping{scale,
                                 Vector2d(box.min().x() - (pageWidth / scale - spanX) / 2.0,
                                          box.min().y() - (pageHeight / scale - spanY) / 2.0 + 9.0 / scale),
                                 pageHeight};
        }
        ImageSet images;
        std::optional<WorksheetPainter> painter;
        if (sheet) {
            painter.emplace(*sheet, stylesheet.pcb.worksheetLines, environment, images);
        }
        drawing.background = stylesheet.pcb.background.color;

        for (std::size_t index = 0; index < groups.size(); ++index) {
            const Group& group = groups[index];
            DrawnPage page;
            auto& out = page.operations;
            if (painter) {
                // The page's own variables, ahead of the board's.  A board
                // has no sheets, so its sheet name is empty and its path the
                // root's; KICAD_VERSION names this library.
                Environment pageEnvironment = environment;
                const Generator& generator = Generator::currentLibQiCad;
                pageEnvironment.textVariables.insert(pageEnvironment.textVariables.begin(),
                                                     StringMap{{"#", std::to_string(index + 1)},
                                                               {"##", std::to_string(groups.size())},
                                                               {"LAYER", group.title},
                                                               {"PAPER", paperName(board.pageSetup())},
                                                               {"SHEETNAME", ""},
                                                               {"SHEETPATH", "/"},
                                                               {"KICAD_VERSION", generator.name + (generator.version ? " " + *generator.version : "")}});
                auto operations = painter->draw(WorksheetPage{*paper, static_cast<std::int64_t>(index + 1), [&](std::string_view text) {
                                                                  return board.expandTextVariables(text, pageEnvironment);
                                                              }});
                if (!operations) {
                    return std::unexpected(operations.error());
                }
                std::move(operations->begin(), operations->end(), std::back_inserter(out));
            }
            if (!boardArea.loops.empty()) {
                out.emplace_back(DrawnPage::SetColour{stylesheet.pcb.boardArea.color});
                out.emplace_back(DrawnPage::Fill{boardArea});
            }
            for (const auto& name : group.layers) {
                const auto found = drawn.find(name);
                if (found == drawn.end()) {
                    continue;
                }
                for (const auto& shape : found->second) {
                    Color4f color = shape.style->color;
                    color[3] *= shape.opacity;
                    out.emplace_back(DrawnPage::SetColour{color});
                    if (shape.hatchSpacing > 0.0) {
                        out.emplace_back(DrawnPage::Hatch{shape.shape, hatchLines(shape.shape, shape.hatchSpacing + shape.style->strokeWidth),
                                                          shape.style->strokeWidth});
                    } else if (shape.filled || shape.style->fill != board::FillType::None) {
                        // Filled when it has any fill, else stroked at its width.
                        out.emplace_back(DrawnPage::Fill{shape.shape});
                    } else {
                        out.emplace_back(DrawnPage::Stroke{shape.shape, shape.style->strokeWidth});
                    }
                }
                if (const auto lines = layerText.find(name); lines != layerText.end()) {
                    for (const auto& line : lines->second) {
                        out.emplace_back(DrawnPage::Text{line.text, settings.transform * line.matrix, line.advances});
                    }
                }
            }
            if (!missingLinks.empty() && hasCopper(group)) {
                out.emplace_back(DrawnPage::SetColour{stylesheet.pcb.ratsNest.color});
                for (const auto& link : missingLinks) {
                    out.emplace_back(DrawnPage::Stroke{link, stylesheet.pcb.ratsNest.strokeWidth});
                }
            }
            // The pad, via and track labels over everything else: numbers in the
            // pad name style, net names in the net name style (the via net
            // name style on vias), each glyph drawn by placing its shape,
            // drawn once for the whole file.
            std::vector<const PadLabel*> labels;
            std::set<PadKey> labelled;
            for (const auto& name : group.layers) {
                if (const auto found = padLabels.find(name); found != padLabels.end()) {
                    for (const auto& [key, label] : found->second) {
                        if (labelled.insert(key).second) {
                            labels.push_back(&label);
                        }
                    }
                }
            }
            for (const auto& [member, style] : {std::pair{&PadLabel::number, &stylesheet.pcb.padName}, std::pair{&PadLabel::net, &stylesheet.pcb.trackNetName},
                                                 std::pair{&PadLabel::viaNet, &stylesheet.pcb.viaNetName}}) {
                if (std::ranges::any_of(labels, [&](const PadLabel* label) { return !(label->*member).empty(); })) {
                    out.emplace_back(DrawnPage::SetColour{style->color});
                    for (const PadLabel* label : labels) {
                        for (const PlacedGlyph& glyph : label->*member) {
                            out.emplace_back(DrawnPage::Glyph{glyph.glyph, glyph.matrix});
                        }
                    }
                }
            }
            page.title = group.title;
            page.titleColour = layerStyle(group.title).color;
            page.annotations.assign(popups.begin(), popups.end());
            page.width = pageWidth;
            page.height = pageHeight;
            page.mapping = mapping;
            drawing.pages.push_back(std::move(page));
        }
        drawing.glyphs = glyphs.shapes();
        drawing.images = images.take();
        return drawing;
    }


}  // namespace qicad
