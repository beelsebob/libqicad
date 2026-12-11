// Checking routes: how long the route a rule selects of each net or net chain is, in space or in time,
// how many vias it has, how far the lengths of the nets a rule selects differ, how a chain's stubs branch
// off its trunk and where it runs off its return path, and how the two nets of a differential pair run
// together: the gap between them where they do, and how much of each runs apart.  And which net classes
// name tuning profiles the project has not got.  Lengths are exact: a routed arc is measured along its
// curve, the part of a track inside a land is found by where its centre line crosses the land's edge,
// and where two arcs run together the gap is that of the arcs.
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Evaluation.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad::detail {

    std::optional<PairName> pairName(std::string_view net) {
        // Past any digits and underscores it ends with, which the other net's name has too.
        std::size_t at = net.size();
        while (at > 0 && (std::isdigit(static_cast<unsigned char>(net[at - 1])) != 0 || net[at - 1] == '_')) {
            --at;
        }
        if (at < 2) {
            return std::nullopt;
        }
        static constexpr std::array<std::pair<char, char>, 2> polarities{{{'+', '-'}, {'P', 'N'}}};
        const char polarity = net[at - 1];
        for (const auto& [positive, negative] : polarities) {
            if (polarity == positive || polarity == negative) {
                std::string base(net.substr(0, at - 1));
                std::string partner = base + (polarity == positive ? negative : positive) + std::string(net.substr(at));
                return PairName{std::move(base), polarity == positive, std::move(partner)};
            }
        }
        return std::nullopt;
    }

    std::vector<NetChain> netChainsOf(const Board& board, std::vector<Error>* warnings) {
        std::vector<NetChain> out;
        const auto firstAtom = [](const sexpr::List& list) -> const sexpr::Atom* {
            for (const auto& argument : list.args) {
                if (argument.isAtom()) {
                    return &argument.atom();
                }
            }
            return nullptr;
        };
        for (const auto& item : board.items()) {
            const auto* kept = std::get_if<Unrecognized>(&item);
            if (!kept || kept->name() != "net_chains" || !nodeOf(*kept).isList()) {
                continue;
            }
            for (const auto& entry : nodeOf(*kept).list().args) {
                if (!entry.isList() || entry.list().head != "net_chain") {
                    continue;
                }
                NetChain chain;
                // A member is `(net "NAME")`, or in the older form `(member (net CODE))`.
                const auto addMember = [&](const auto& self, const sexpr::Node& node) -> void {
                    if (!node.isList()) {
                        return;
                    }
                    const sexpr::List& list = node.list();
                    if (list.head == "member") {
                        for (const auto& inner : list.args) {
                            self(self, inner);
                        }
                    } else if (const sexpr::Atom* net = list.head == "net" ? firstAtom(list) : nullptr) {
                        const bool code = !net->quoted && !net->value.empty() &&
                                          std::ranges::all_of(net->value, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
                        if (!code) {
                            chain.members.push_back(net->value);
                        } else if (warnings) {
                            warnings->push_back({ErrorCode::InvalidValue, "net chain \"" + chain.name + "\" names a member by the net code " + net->value +
                                                                              ", which the board no longer numbers, so it is left out"});
                        }
                    }
                };
                for (const auto& member : entry.list().args) {
                    if (!member.isList()) {
                        continue;
                    }
                    const sexpr::List& list = member.list();
                    if (list.head == "name") {
                        if (const auto* name = firstAtom(list)) {
                            chain.name = name->value;
                        }
                    } else if (list.head == "terminal_pad") {
                        if (const auto* uuid = firstAtom(list)) {
                            chain.terminals.push_back(uuid->value);
                        }
                    } else if (list.head == "members") {
                        for (const auto& net : list.args) {
                            addMember(addMember, net);
                        }
                    }
                }
                out.push_back(std::move(chain));
            }
        }
        return out;
    }

    namespace {

        using customRules::ConstraintType;
        using drc::Check;

        constexpr double turn = 2.0 * std::numbers::pi;
        constexpr std::size_t none = static_cast<std::size_t>(-1);

        [[nodiscard]] double cross(const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        }

        /// `angle` taken into [0, 2 pi).
        [[nodiscard]] double wrapped(double angle) {
            const double out = std::fmod(angle, turn);
            return out < 0.0 ? out + turn : out;
        }

        /// The point of the segment from `a` to `b` nearest `point`.
        [[nodiscard]] Point2d footOn(const Point2d& point, const Point2d& a, const Point2d& b) {
            const Vector2d along = b - a;
            const double squared = along.dot(along);
            const double t = squared > 0.0 ? std::clamp((point - a).dot(along) / squared, 0.0, 1.0) : 0.0;
            return a + along * t;
        }

        /// The smallest box holding a centre line, its smaller corner first.
        [[nodiscard]] geo::Box2d boxOf(const geo::BRep2d::Edge& edge) {
            if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                return {Point2d{std::min(line->start.x(), line->end.x()), std::min(line->start.y(), line->end.y())},
                        Point2d{std::max(line->start.x(), line->end.x()), std::max(line->start.y(), line->end.y())}};
            }
            return std::get<geo::Arc2d>(edge).boundingBox();
        }

        /// The length of the union of `intervals`.
        double coveredBy(std::vector<std::pair<double, double>> intervals) {
            std::ranges::sort(intervals);
            double out = 0.0;
            std::optional<std::pair<double, double>> run;
            for (const auto& interval : intervals) {
                if (run && interval.first <= run->second) {
                    run->second = std::max(run->second, interval.second);
                    continue;
                }
                if (run) {
                    out += run->second - run->first;
                }
                run = interval;
            }
            return run ? out + run->second - run->first : out;
        }

        enum class PieceKind : char {
            Track,
            Arc,
            Via,
            Pad,
        };

        /// A track, routed arc, via or pad of a net, as routes are measured.
        struct Piece {
            board::ItemReference reference;
            Uuid uuid;
            PieceKind kind = PieceKind::Track;
            std::size_t net = 0;  ///< Into Data::nets.
            Point2d position;
            /// Where a result naming it as one of two is marked: a track's middle, an arc's stored middle,
            /// else its position.
            Point2d focus;
            /// The one layer its rules are resolved on: a track's or arc's own, a via's declared drill start, a
            /// pad's principal layer.
            std::string representative;
            /// A track's or arc's layer, as a position in the stack.
            std::size_t layer = 0;
            double width = 0.0;
            /// A track's or arc's length along its centre line.
            double length = 0.0;
            /// A track's centre line on the board, or an arc's.
            geo::BRep2d::Edge centre;
            /// A via's span as it is declared, as positions in the stack, front first.
            std::size_t top = 0;
            std::size_t bottom = 0;
            const board::PadItem* pad = nullptr;
            /// A member of a tuning pattern, which differential pairs leave out.
            bool tuned = false;
        };

        [[nodiscard]] bool routed(const Piece& piece) {
            return piece.kind == PieceKind::Track || piece.kind == PieceKind::Arc;
        }

        /// The pieces one rule selects for one constraint, of one net or one net chain.
        struct RouteSet {
            board::SelectedRule rule;
            /// Into Data::nets, or Data::chains for a chain's.
            std::size_t owner = 0;
            /// By UUID, and by position for finding them.
            std::vector<std::size_t> pieces;
            std::vector<std::size_t> sorted;

            [[nodiscard]] bool holds(std::size_t piece) const { return std::ranges::binary_search(sorted, piece); }
        };

        /// Part of a track or arc on a layer that may lie in the land of a pad or via of its net.
        struct LandStretch {
            std::size_t track = 0;  ///< Into Data::pieces.
            std::size_t land = 0;
            /// Of the track's centre line, as places along it from 0 to 1.
            std::vector<std::pair<double, double>> inside;

            /// Whether the track's end, or else its start, lies in the land.
            [[nodiscard]] bool holdsEnd(bool end) const {
                return std::ranges::any_of(inside, [&](const auto& interval) { return end ? interval.second >= 1.0 : interval.first <= 0.0; });
            }
        };

        /// A pad of a via's net that may hold the via on a layer.
        struct ViaPad {
            std::size_t via = 0;  ///< Into Data::pieces.
            std::size_t pad = 0;
            std::size_t layer = 0;
            bool holds = false;
        };

        /// Where a piece of a pair's positive net and one of its negative net face each other on a layer.
        struct Span {
            std::size_t pair = 0;
            std::size_t positive = 0;  ///< Into Data::pieces.
            std::size_t negative = 0;
            std::size_t layer = 0;
            /// How long it is along the negative piece, clipped to where it faces the positive one.
            double along = 0.0;
            /// The nearest the centre lines come, less half of each width.
            double gap = 0.0;
            /// The line along which other copper parts them: joining where two tracks come nearest,
            /// or two arcs' middles.
            geo::Line2d across;
            /// The ends of the two clipped members, positive then negative: what a track, arc or via
            /// running on from one of them covers.  None for arcs.
            std::vector<Point2d> clippedEnds;
            /// *Of two parallel tracks, every point of one as near the other: the clipped members,
            /// positive then negative, which run together too close or not at all.  KiCad takes the
            /// clipped positive member's start; this library takes the middle of what runs together,
            /// and keeps it all.
            std::optional<std::array<geo::Line2d, 2>> parallel;
            /// What could be there.
            std::vector<board::ItemReference> around;
            /// Nothing else is there, so they run together.
            bool clear = false;
        };

        /// Sets `span`'s gap and the line across it by the nearest of `candidates`, pairs of points one on
        /// each piece.
        void takeNearest(Span& span, const std::vector<std::pair<Point2d, Point2d>>& candidates, double halfWidths) {
            const auto nearest = std::ranges::min_element(candidates, {}, [](const auto& pair) { return (pair.first - pair.second).magnitude(); });
            span.gap = (nearest->first - nearest->second).magnitude() - halfWidths;
            span.across = geo::Line2d{nearest->first, nearest->second};
        }

        /// Where two straight tracks face each other: the negative one projected onto the positive one's
        /// line, both clipped to where they overlap there, if the lines they lie on do not meet: parallel,
        /// and not one line.  *Parallel where the way one runs is within a nanometre of the other's over the
        /// shorter of them, as rounding to the board's grid leaves them; KiCad instead takes lines meeting
        /// beyond its coordinates' range, about 2.147 m away, as not meeting, which tolerates more the
        /// further apart they are.  On one line where they are within a nanometre of each other across.
        std::optional<Span> straightSpan(const Piece& p, const Piece& n) {
            const auto& lp = std::get<geo::Line2d>(p.centre);
            const auto& ln = std::get<geo::Line2d>(n.centre);
            const Vector2d alongP = lp.end - lp.start;
            const Vector2d alongN = ln.end - ln.start;
            const double lengthP = alongP.magnitude();
            if (lengthP <= meeting || alongN.magnitude() <= meeting) {
                return std::nullopt;
            }
            // |sin| of the angle between them at most a nanometre over the shorter: |cross| / (|p| |n|) <=
            // nanometre / min(|p|, |n|), so |cross| <= nanometre * max(|p|, |n|).  And the negative one's
            // start more than a nanometre off the positive one's line.
            const double lengthN = alongN.magnitude();
            if (std::abs(cross(alongP, alongN)) > nanometre * std::max(lengthP, lengthN) ||
                std::abs(cross(alongP, ln.start - lp.start)) <= nanometre * lengthP) {
                return std::nullopt;
            }
            const Vector2d u = alongP / lengthP;
            const double from = (ln.start - lp.start).dot(u);
            const double to = (ln.end - lp.start).dot(u);
            const double t0 = std::max(0.0, std::min(from, to));
            const double t1 = std::min(lengthP, std::max(from, to));
            // Overlapping by a positive amount on the board's grid.
            if (onGrid(t1) <= onGrid(t0)) {
                return std::nullopt;
            }
            const auto onN = [&](double t) { return ln.start + alongN * ((t - from) / (to - from)); };
            const Point2d x0 = lp.start + u * t0;
            const Point2d x1 = lp.start + u * t1;
            const Point2d y0 = onN(t0);
            const Point2d y1 = onN(t1);
            Span out;
            out.along = (y1 - y0).magnitude();
            takeNearest(out, {{x0, footOn(x0, y0, y1)}, {x1, footOn(x1, y0, y1)}, {footOn(y0, x0, x1), y0}, {footOn(y1, x0, x1), y1}}, (p.width + n.width) / 2.0);
            out.clippedEnds = {x0, x1, y0, y1};
            // Parallel, each end of the positive one as near the negative one: the middle of the two.
            if (std::abs((x0 - footOn(x0, y0, y1)).magnitude() - (x1 - footOn(x1, y0, y1)).magnitude()) <= meeting) {
                const Point2d middle = (x0 + x1) / 2.0;
                out.across = geo::Line2d{middle, footOn(middle, y0, y1)};
                out.parallel = std::array{geo::Line2d{x0, x1}, geo::Line2d{y0, y1}};
            }
            return out;
        }

        /// An arc's angles as it is swept anticlockwise: from `low` through `width`.
        struct Sweep {
            double low = 0.0;
            double width = 0.0;
        };

        [[nodiscard]] Sweep sweepOf(const geo::Arc2d& arc) {
            const double start = arc.start.radians();
            const double sweep = arc.sweep.radians();
            return sweep >= 0.0 ? Sweep{wrapped(start), sweep} : Sweep{wrapped(start + sweep), -sweep};
        }

        /// Where two routed arcs face each other: the angles both sweep, each about its own centre, if their
        /// centres are nearer than the positive one's width and no further apart than half the larger
        /// radius, nor their radii.  Up to two, where one sweep wraps round past the other's.
        std::vector<Span> arcSpans(const Piece& p, const Piece& n) {
            std::vector<Span> out;
            const auto& a = std::get<geo::Arc2d>(p.centre);
            const auto& b = std::get<geo::Arc2d>(n.centre);
            const double larger = std::max(a.radius, b.radius);
            const double apart = (a.center - b.center).magnitude();
            if (!(apart < p.width) || apart > larger / 2.0 || std::abs(a.radius - b.radius) > larger / 2.0 || a.radius <= meeting || b.radius <= meeting) {
                return out;
            }
            const Sweep sa = sweepOf(a);
            const Sweep sb = sweepOf(b);
            const double d = wrapped(sb.low - sa.low);
            const auto pointOn = [](const geo::Arc2d& arc, double angle) { return arc.center + Vector2d{std::cos(angle), std::sin(angle)} * arc.radius; };
            // The nearest point to `point` of `arc` clipped to the angles from `low` through `width`: on
            // the clipped arc, not merely on its circle, else the nearer of its ends.
            const auto toClipped = [&](const Point2d& point, const geo::Arc2d& arc, double low, double width) {
                const Vector2d off = point - arc.center;
                if (off.magnitude() > 0.0) {
                    const double offset = wrapped(std::atan2(off.y(), off.x()) - low);
                    if (offset <= width) {
                        return pointOn(arc, low + offset);
                    }
                }
                const Point2d first = pointOn(arc, low);
                const Point2d last = pointOn(arc, low + width);
                return (point - first).magnitude() <= (point - last).magnitude() ? first : last;
            };
            // The angles from `fromA` to `toA` into a's sweep, and from `fromB` into b's.
            // Sweeps overlapping by more than KiCad's least parallel angle, 0.001 degrees, and each
            // clipped arc longer than a nanometre.
            constexpr double leastAngle = 0.001 * std::numbers::pi / 180.0;
            const auto add = [&](double fromA, double toA, double fromB) {
                if (toA - fromA <= leastAngle || a.radius * (toA - fromA) <= nanometre || b.radius * (toA - fromA) <= nanometre) {
                    return;
                }
                const double width = toA - fromA;
                const double lowA = sa.low + fromA;
                const double lowB = sb.low + fromB;
                std::vector<std::pair<Point2d, Point2d>> candidates;
                // Each clipped arc's ends against the other clipped arc.
                for (const double angle : {lowA, lowA + width}) {
                    const Point2d at = pointOn(a, angle);
                    candidates.emplace_back(at, toClipped(at, b, lowB, width));
                }
                for (const double angle : {lowB, lowB + width}) {
                    const Point2d at = pointOn(b, angle);
                    candidates.emplace_back(toClipped(at, a, lowA, width), at);
                }
                // Where either is straight across from the other's centre, if that is within it.
                if (apart > 0.0) {
                    const Vector2d off = a.center - b.center;
                    const double across = std::atan2(off.y(), off.x());
                    for (const double direction : {across, across + std::numbers::pi}) {
                        if (const double offset = wrapped(direction - lowA); offset > 0.0 && offset < width) {
                            const Point2d at = pointOn(a, lowA + offset);
                            candidates.emplace_back(at, toClipped(at, b, lowB, width));
                        }
                        if (const double offset = wrapped(direction - lowB); offset > 0.0 && offset < width) {
                            const Point2d at = pointOn(b, lowB + offset);
                            candidates.emplace_back(toClipped(at, a, lowA, width), at);
                        }
                    }
                }
                Span span;
                span.along = b.radius * (toA - fromA);
                takeNearest(span, candidates, (p.width + n.width) / 2.0);
                // What parts arcs is tested between their middles.
                span.across = geo::Line2d{pointOn(a, lowA + width / 2.0), pointOn(b, lowB + width / 2.0)};
                out.push_back(std::move(span));
            };
            if (d < sa.width) {
                add(d, std::min(sa.width, d + sb.width), 0.0);
            }
            if (d + sb.width > turn) {
                add(0.0, std::min(sa.width, d + sb.width - turn), turn - d);
            }
            return out;
        }

        /// A bound a measurement is tested against, and what set it.
        struct Limit {
            double value = 0.0;
            drc::RequirementSource source;
            std::optional<customRules::Severity> severity{};
        };

        /// Whether `measured` breaks `bound` on the board's grid, as a `max` or else a `min`: equality passes.
        [[nodiscard]] bool breaks(double measured, double bound, bool maximum) {
            return maximum ? quantized(measured) > quantized(bound) : quantized(measured) < quantized(bound);
        }

        /// A chain's route as a graph: places on layers, pads and vias' layers, joined where route or a bridge
        /// runs between them.
        struct Topology {
            struct Edge {
                std::size_t a = 0;
                std::size_t b = 0;
                double weight = 0.0;
                std::vector<std::size_t> items;  ///< Into Data::pieces.
            };

            struct Node {
                Point2d point;
                std::size_t layer = 0;
                double weight = 0.0;              ///< What its pads add.
                std::vector<std::size_t> items;  ///< Its pads.
            };

            std::vector<Node> nodes;
            std::vector<Edge> edges;
            std::vector<std::size_t> parent;
            std::map<std::tuple<int, std::int64_t, std::int64_t, std::int64_t>, std::size_t> at;
            /// A via's height could not be told.
            bool unmeasured = false;

            std::size_t node(const std::tuple<int, std::int64_t, std::int64_t, std::int64_t>& key, const Point2d& point, std::size_t layer) {
                const auto [found, added] = at.emplace(key, nodes.size());
                if (added) {
                    nodes.push_back({point, layer, 0.0, {}});
                    parent.push_back(found->second);
                }
                return found->second;
            }

            std::size_t root(std::size_t k) {
                while (parent[k] != k) {
                    parent[k] = parent[parent[k]];
                    k = parent[k];
                }
                return k;
            }

            void join(std::size_t a, std::size_t b) {
                a = root(a);
                b = root(b);
                if (a != b) {
                    parent[std::max(a, b)] = std::min(a, b);
                }
            }
        };

    }  // namespace

    struct LengthChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        bool lengths = false;
        bool viaCounts = false;
        bool skews = false;
        bool gaps = false;
        bool uncoupled = false;
        bool chainLengths = false;
        bool stubLengths = false;
        bool returnPaths = false;
        bool missingProfiles = false;
        /// `rules.use_height_for_length_calcs`: vias add their height, and are counted.
        bool heights = true;
        LayerDepths depths;
        std::vector<Piece> pieces;
        std::vector<std::string> nets;
        /// Each net's pieces, by position.
        std::vector<std::vector<std::size_t>> netPieces;
        /// The piece that is each item.
        std::map<board::ItemReference, std::size_t> pieceAt;
        std::vector<NetChain> chains;
        /// The chain each net is a member of, the last record naming it; and each chain's items, by
        /// position, which its topology is made of whatever the rules select.
        std::map<std::size_t, std::size_t> chainOf;
        std::vector<std::vector<std::size_t>> chainItems;
        std::vector<Error> warnings;
        /// The sets of routes the rules select, by constraint.
        std::vector<RouteSet> lengthSets;
        std::vector<RouteSet> viaSets;
        std::vector<RouteSet> skewSets;
        std::vector<RouteSet> chainSets;
        std::vector<RouteSet> stubSets;
        std::vector<RouteSet> returnSets;
        /// Positive net then negative, into `nets`, by the positive net's name.
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        /// Each track's or arc's stretches in lands, and those on each layer.
        std::vector<LandStretch> landStretches;
        std::vector<std::vector<std::size_t>> landStretchesOn;
        std::map<std::size_t, std::vector<std::size_t>> landStretchesOf;
        /// The pads that may hold each via, and those on each layer.
        std::vector<ViaPad> viaPads;
        std::vector<std::vector<std::size_t>> viaPadsOn;
        std::map<std::size_t, std::vector<std::size_t>> viaPadsOf;
        /// Where pairs' pieces face each other, those on each layer, and those of each pair.
        std::vector<Span> spans;
        std::vector<std::vector<std::size_t>> spansOn;
        std::vector<std::vector<std::size_t>> spansOf;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        [[nodiscard]] bool any() const {
            return lengths || viaCounts || skews || gaps || uncoupled || chainLengths || stubLengths || returnPaths || missingProfiles;
        }

        // --- what routes are made of -----------------------------------------------------------------

        /// The positions in the stack of the copper layers `pad` names, wildcards those of the board.
        [[nodiscard]] std::vector<std::size_t> padLayers(const board::PadItem& pad) const {
            std::vector<std::size_t> out;
            for (std::size_t l = 0; l < stack.size(); ++l) {
                const bool outer = l == 0 || l + 1 == stack.size();
                if (std::ranges::any_of(pad.layers, [&](const std::string& name) { return name == stack[l] || name == "*.Cu" || (outer && name == "F&B.Cu"); })) {
                    out.push_back(l);
                }
            }
            return out;
        }

        /// The tuning profile `net`'s effective net class names, if the project has it.
        [[nodiscard]] const project::ImpedanceProfile* profileOf(std::size_t net) const {
            const auto& fallbacks = inputs.rules.fallbacks;
            if (!fallbacks.tuningProfiles) {
                return nullptr;
            }
            const std::optional<std::string> named = effectiveNetClass(fallbacks.netSettings, NetName{nets[net]}).settings.tuningProfile;
            if (!named) {
                return nullptr;
            }
            const auto& profiles = fallbacks.tuningProfiles->tuningProfilesImpedanceGeometric;
            const auto profile = std::ranges::find(profiles, named, &project::ImpedanceProfile::profileName);
            return profile == profiles.end() ? nullptr : &*profile;
        }

        /// The layer entry of `profile` for the stack's layer `layer`, if it has one.
        [[nodiscard]] const project::TuningLayerEntry* entryOf(const project::ImpedanceProfile* profile, std::size_t layer) const {
            if (!profile) {
                return nullptr;
            }
            const auto found = std::ranges::find(profile->layerEntries, std::optional(stack[layer]), &project::TuningLayerEntry::signalLayer);
            return found == profile->layerEntries.end() ? nullptr : &*found;
        }

        /// How far through the board from layer `a` to layer `b`; none if the stackup does not say.
        [[nodiscard]] std::optional<double> distance(std::size_t a, std::size_t b) const {
            if (depths.fromFront.empty()) {
                return std::nullopt;
            }
            return std::abs(depths.fromFront[b] - depths.fromFront[a]);
        }

        /// The layers within its span where via `k` joins what `set` holds: ends of tracks and arcs in its
        /// land, and pads holding it.  In stack order, each once.
        [[nodiscard]] std::vector<std::size_t> joinedLayers(std::size_t k, const RouteSet& set) const {
            const Piece& via = pieces[k];
            std::set<std::size_t> out;
            for (const std::size_t t : set.sorted) {
                const Piece& track = pieces[t];
                if (!routed(track) || track.layer < via.top || track.layer > via.bottom) {
                    continue;
                }
                const auto found = landStretchesOf.find(t);
                if (found == landStretchesOf.end()) {
                    continue;
                }
                for (const std::size_t s : found->second) {
                    if (landStretches[s].land == k && (landStretches[s].holdsEnd(false) || landStretches[s].holdsEnd(true))) {
                        out.insert(track.layer);
                    }
                }
            }
            if (const auto found = viaPadsOf.find(k); found != viaPadsOf.end()) {
                for (const std::size_t v : found->second) {
                    if (viaPads[v].holds && set.holds(viaPads[v].pad)) {
                        out.insert(viaPads[v].layer);
                    }
                }
            }
            return {out.begin(), out.end()};
        }

        /// What via `k` adds to `set`'s route, in millimetres or picoseconds as its rule says: nothing without
        /// heights or where nothing passes through it; none if its height cannot be told.
        [[nodiscard]] std::optional<double> viaContribution(std::size_t k, const RouteSet& set) const {
            const std::vector<std::size_t> joined = joinedLayers(k, set);
            if (!heights || joined.size() < 2) {
                return 0.0;
            }
            const Piece& via = pieces[k];
            const auto height = distance(joined.front(), joined.back());
            if (!set.rule.time) {
                return height;
            }
            const project::ImpedanceProfile* profile = profileOf(via.net);
            if (!profile || !profile->enableTimeDomainTuning.value_or(false)) {
                return 0.0;
            }
            for (const auto& override_ : profile->viaOverrides) {
                if (override_.signalLayerFrom == stack[joined.front()] && override_.signalLayerTo == stack[joined.back()] && override_.viaLayerFrom == stack[via.top] &&
                    override_.viaLayerTo == stack[via.bottom]) {
                    return static_cast<double>(override_.delay.value_or(0));
                }
            }
            return height ? std::optional(static_cast<double>(profile->viaPropagationDelay.value_or(0)) * *height) : std::nullopt;
        }

        /// How much of track or arc `k` between the places `from` and `to` along it lies outside the lands of
        /// the pads and vias of `set`, in millimetres, or picoseconds by its net's profile.
        [[nodiscard]] double trackContribution(std::size_t k, const RouteSet& set, double from = 0.0, double to = 1.0) const {
            const Piece& track = pieces[k];
            std::vector<std::pair<double, double>> inside;
            if (const auto found = landStretchesOf.find(k); found != landStretchesOf.end()) {
                for (const std::size_t s : found->second) {
                    if (set.holds(landStretches[s].land)) {
                        for (const auto& [a, b] : landStretches[s].inside) {
                            if (std::min(b, to) > std::max(a, from)) {
                                inside.emplace_back(std::max(a, from), std::min(b, to));
                            }
                        }
                    }
                }
            }
            const double length = track.length * (to - from - coveredBy(std::move(inside)));
            if (!set.rule.time) {
                return length;
            }
            const project::TuningLayerEntry* entry = entryOf(profileOf(track.net), track.layer);
            return length * static_cast<double>(entry ? entry->delay.value_or(0) : 0);
        }

        [[nodiscard]] double padContribution(std::size_t k, const RouteSet& set) const {
            return (set.rule.time ? pieces[k].pad->dieDelay : pieces[k].pad->dieLength).value_or(0.0);
        }

        /// What the pieces `items` of `set` add up to; none if a via's height cannot be told.
        [[nodiscard]] std::optional<double> measure(const RouteSet& set, const std::vector<std::size_t>& items) const {
            double out = 0.0;
            for (const std::size_t k : items) {
                switch (pieces[k].kind) {
                    case PieceKind::Track:
                    case PieceKind::Arc:
                        out += trackContribution(k, set);
                        break;
                    case PieceKind::Pad:
                        out += padContribution(k, set);
                        break;
                    case PieceKind::Via: {
                        const auto added = viaContribution(k, set);
                        if (!added) {
                            return std::nullopt;
                        }
                        out += *added;
                        break;
                    }
                }
            }
            return out;
        }

        // --- reporting ------------------------------------------------------------------------------

        /// A violation of `check` by the pieces at `items`, in that order, its marker the first four
        /// UUIDs ascending at `point`, or else at the first of them that has one.
        drc::Violation routeViolation(Check check, Severity severity, const std::vector<std::size_t>& items, const std::optional<Point2d>& point = std::nullopt,
                                      const std::optional<std::string>& layer = std::nullopt) const {
            drc::Violation out;
            out.check = check;
            out.severity = severity;
            std::vector<Uuid> uuids;
            for (const std::size_t k : items) {
                const Piece& piece = pieces[k];
                out.items.push_back({piece.reference, piece.uuid, drc::WholeItem{}, nets[piece.net]});
                uuids.push_back(piece.uuid);
            }
            std::ranges::sort(uuids, {}, [](const Uuid& uuid) { return std::string_view(uuid.str()); });
            if (point) {
                out.locations = {{std::nullopt, *point, layer, std::nullopt}};
                out.marker = markerOf(check, *point, uuids);
                return out;
            }
            const auto named = std::ranges::find_if(uuids, [](const Uuid& uuid) { return !nilUuid(uuid.str()); });
            const auto first = std::ranges::find(items, named != uuids.end() ? *named : uuids.front(), [&](std::size_t k) { return pieces[k].uuid; });
            const std::size_t index = static_cast<std::size_t>(first - items.begin());
            const Point2d& at = pieces[items[index]].position;
            out.locations = {{index, at, layer, std::nullopt}};
            out.marker = markerOf(check, at, uuids);
            return out;
        }

        /// Reports `check` by `items` if `measured` breaks `min` or `max`, the `min` first.
        void test(Check check, const std::optional<Limit>& min, const std::optional<Limit>& max, double measured, drc::Unit unit, const std::vector<std::size_t>& items,
                  std::vector<drc::Violation>& found, const std::optional<Point2d>& point = std::nullopt, const std::optional<std::string>& layer = std::nullopt) const {
            const bool low = min && breaks(measured, min->value, false);
            if (!low && !(max && breaks(measured, max->value, true))) {
                return;
            }
            const Limit& broken = low ? *min : *max;
            const Reporting reporting = reportingOf(inputs, check, broken.severity);
            drc::Violation violation = routeViolation(check, reporting.severity, items, point, layer);
            violation.measurement = drc::Measurement{measured, broken.value, !low, unit, broken.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        [[nodiscard]] static std::optional<Limit> limit(const std::optional<double>& value, const board::SelectedRule& rule) {
            return value ? std::optional(Limit{*value, {drc::RequirementSource::Kind::Rule, rule.rule}, rule.severity}) : std::nullopt;
        }

        [[nodiscard]] static drc::Unit unitOf(const board::SelectedRule& rule) { return rule.time ? drc::Unit::Picoseconds : drc::Unit::Millimetres; }

        /// Checks set `k` of `sets`, of `check`; false if it could not be measured.
        bool checkSet(Check check, const std::vector<RouteSet>& sets, std::size_t k, std::vector<drc::Violation>& found) const {
            const RouteSet& set = sets[k];
            if (check == Check::TooManyVias) {
                const auto vias = heights ? std::ranges::count_if(set.pieces, [&](std::size_t p) { return pieces[p].kind == PieceKind::Via; }) : 0;
                test(check, limit(set.rule.min, set.rule), limit(set.rule.max, set.rule), static_cast<double>(vias), drc::Unit::Count, set.pieces, found);
                return true;
            }
            const auto measured = measure(set, set.pieces);
            if (!measured) {
                return false;
            }
            test(check, limit(set.rule.min, set.rule), limit(set.rule.max, set.rule), *measured, unitOf(set.rule), set.pieces, found);
            return true;
        }

        /// Checks the skew of the nets each rule selects, each differential pair apart under
        /// `(within_diff_pairs)`: how far each is from the longest, which is not tested itself.
        void checkSkews(const std::vector<std::optional<double>>& measured, std::vector<drc::Violation>& found) const {
            std::map<std::size_t, std::size_t> pairOf;
            for (std::size_t p = 0; p < pairs.size(); ++p) {
                pairOf.emplace(pairs[p].first, p);
                pairOf.emplace(pairs[p].second, p);
            }
            std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> groups;
            for (std::size_t k = 0; k < skewSets.size(); ++k) {
                const RouteSet& set = skewSets[k];
                if (!measured[k]) {
                    continue;
                }
                std::size_t pair = none;
                if (set.rule.withinDifferentialPairs) {
                    const auto in = pairOf.find(set.owner);
                    if (in == pairOf.end()) {
                        continue;
                    }
                    pair = in->second;
                }
                groups[{set.rule.index, pair}].push_back(k);
            }
            for (const auto& [key, members] : groups) {
                if (members.size() < 2) {
                    continue;
                }
                // The longest, those as long the first by net name.
                const std::size_t reference = *std::ranges::min_element(members, [&](std::size_t a, std::size_t b) {
                    return *measured[a] != *measured[b] ? *measured[a] > *measured[b] : nets[skewSets[a].owner] < nets[skewSets[b].owner];
                });
                for (const std::size_t k : members) {
                    if (k == reference) {
                        continue;
                    }
                    const board::SelectedRule& rule = skewSets[k].rule;
                    test(Check::SkewOutOfRange, limit(rule.min, rule), limit(rule.max, rule), std::abs(*measured[reference] - *measured[k]), unitOf(rule), skewSets[k].pieces,
                         found);
                }
            }
        }

        // --- net chains ------------------------------------------------------------------------------

        /// What a bridge adds a millimetre in time to chain `chain`'s route: the bridge delay of the profile
        /// of the first of its member nets with route whose net class names one.
        [[nodiscard]] double bridgeDelay(std::size_t chain) const {
            const auto& fallbacks = inputs.rules.fallbacks;
            for (const std::string& member : chains[chain].members) {
                const auto net = std::ranges::find(nets, member);
                if (net == nets.end()) {
                    continue;
                }
                const std::size_t k = static_cast<std::size_t>(net - nets.begin());
                const bool profiled = effectiveNetClass(fallbacks.netSettings, NetName{member}).settings.tuningProfile.has_value();
                if (std::ranges::none_of(netPieces[k], [&](std::size_t p) { return routed(pieces[p]); }) || !profiled) {
                    continue;
                }
                const project::ImpedanceProfile* profile = profileOf(k);
                return profile ? static_cast<double>(profile->netChainBridgePropagationDelay.value_or(0)) : 0.0;
            }
            return 0.0;
        }

        /// The bridges of chain set `whole`: each two pads of one footprint on different nets of its chain,
        /// as long as the distance between their centres, or that times its bridge delay.
        [[nodiscard]] std::vector<std::tuple<std::size_t, std::size_t, double>> bridgesOf(const RouteSet& whole) const {
            std::map<std::size_t, std::vector<std::size_t>> padsOf;
            for (const std::size_t k : whole.sorted) {
                if (pieces[k].kind == PieceKind::Pad) {
                    padsOf[pieces[k].reference.item].push_back(k);
                }
            }
            const double delay = whole.rule.time ? bridgeDelay(whole.owner) : 1.0;
            std::vector<std::tuple<std::size_t, std::size_t, double>> out;
            for (const auto& [footprint, pads] : padsOf) {
                for (std::size_t i = 0; i < pads.size(); ++i) {
                    for (std::size_t j = i + 1; j < pads.size(); ++j) {
                        const Piece& a = pieces[pads[i]];
                        const Piece& b = pieces[pads[j]];
                        if (a.net != b.net) {
                            out.emplace_back(pads[i], pads[j], (a.position - b.position).magnitude() * delay);
                        }
                    }
                }
            }
            return out;
        }

        /// All of `set`'s chain, under its rule: what a chain's topology is made of.
        [[nodiscard]] RouteSet wholeChain(const RouteSet& set) const { return RouteSet{set.rule, set.owner, chainItems[set.owner], chainItems[set.owner]}; }

        /// The graph of chain set `whole`'s route, its nodes places on copper layers on the board's grid,
        /// so that what meets there exactly joins: its tracks and arcs, a straight one split where another's
        /// end meets its middle within a nanometre, from end to end; its pads, at their centres on each of
        /// their copper layers, joined; its vias, from layer to layer through the board between those they
        /// join, sharing what each adds by the heights between; and a bridge between each two of a
        /// footprint's pads on different nets of the chain.
        [[nodiscard]] Topology topologyOf(const RouteSet& whole) const {
            Topology out;
            const auto at = [&](std::size_t layer, const Point2d& point) {
                return out.node({0, static_cast<std::int64_t>(layer), onGrid(point.x()), onGrid(point.y())}, point, layer);
            };
            for (const std::size_t k : whole.sorted) {
                const Piece& pad = pieces[k];
                if (pad.kind != PieceKind::Pad) {
                    continue;
                }
                const std::vector<std::size_t> layers = padLayers(*pad.pad);
                const std::size_t first = at(layers.front(), pad.position);
                out.nodes[first].items.push_back(k);
                out.nodes[first].weight += padContribution(k, whole);
                for (std::size_t l = 1; l < layers.size(); ++l) {
                    out.join(first, at(layers[l], pad.position));
                }
            }
            for (const std::size_t k : whole.sorted) {
                const Piece& track = pieces[k];
                if (!routed(track)) {
                    continue;
                }
                // Where other route of the chain ends on a straight track's middle, within a nanometre.
                std::vector<std::pair<double, Point2d>> cuts;
                if (track.kind == PieceKind::Track) {
                    const auto& line = std::get<geo::Line2d>(track.centre);
                    const Vector2d along = line.end - line.start;
                    const double squared = along.dot(along);
                    for (const std::size_t o : whole.sorted) {
                        if (o == k || !routed(pieces[o]) || pieces[o].layer != track.layer || squared <= 0.0) {
                            continue;
                        }
                        for (const Point2d& point : {geo::BRep2d::startPoint(pieces[o].centre), geo::BRep2d::endPoint(pieces[o].centre)}) {
                            const double s = (point - line.start).dot(along) / squared;
                            const Point2d foot = line.start + along * s;
                            if (s > 0.0 && s < 1.0 && (point - foot).magnitude() <= nanometre && (point - line.start).magnitude() > nanometre &&
                                (point - line.end).magnitude() > nanometre) {
                                cuts.emplace_back(s, point);
                            }
                        }
                    }
                }
                std::ranges::sort(cuts, {}, &std::pair<double, Point2d>::first);
                std::vector<std::pair<double, std::size_t>> stops{{0.0, at(track.layer, geo::BRep2d::startPoint(track.centre))}};
                for (const auto& [s, point] : cuts) {
                    stops.emplace_back(s, at(track.layer, point));
                }
                stops.emplace_back(1.0, at(track.layer, geo::BRep2d::endPoint(track.centre)));
                for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
                    out.edges.push_back({stops[i].second, stops[i + 1].second, trackContribution(k, whole, stops[i].first, stops[i + 1].first), {k}});
                }
            }
            // Vias: what each adds as a whole, shared among the layers between those it joins by height.
            for (const std::size_t k : whole.sorted) {
                const Piece& via = pieces[k];
                if (via.kind != PieceKind::Via) {
                    continue;
                }
                const std::vector<std::size_t> joined = joinedLayers(k, whole);
                if (joined.size() < 2) {
                    continue;
                }
                const auto total = viaContribution(k, whole);
                const auto height = distance(joined.front(), joined.back());
                out.unmeasured = out.unmeasured || !total;
                for (std::size_t l = joined.front(); l < joined.back(); ++l) {
                    const auto step = distance(l, l + 1);
                    const double weight = total && height && step && *height > 0.0 ? *total * *step / *height : 0.0;
                    out.edges.push_back({at(l, via.position), at(l + 1, via.position), weight, {k}});
                }
            }
            for (const auto& [a, b, weight] : bridgesOf(whole)) {
                out.edges.push_back({at(padLayers(*pieces[a].pad).front(), pieces[a].position), at(padLayers(*pieces[b].pad).front(), pieces[b].position), weight, {}});
            }
            return out;
        }

        /// What a chain's topology gives: its trunk's length and pieces, and each stub's, with where it
        /// branches off.
        struct Trunk {
            struct Stub {
                double length = 0.0;
                std::vector<std::size_t> items;
                Point2d point;
                std::size_t layer = 0;
            };

            double length = 0.0;
            std::vector<std::size_t> items;
            std::vector<Stub> stubs;
        };

        /// The trunk of chain set `whole`; none if its chain's terminals are not two of its pads joined
        /// through `graph` with no loop, or a via's height on it cannot be told.
        [[nodiscard]] std::optional<Trunk> trunkOf(const RouteSet& whole, Topology& graph) const {
            const NetChain& chain = chains[whole.owner];
            std::vector<std::size_t> ends;
            for (const std::string& terminal : chain.terminals) {
                for (const std::size_t k : whole.sorted) {
                    if (pieces[k].kind == PieceKind::Pad && pieces[k].uuid.str() == terminal) {
                        const Point2d& centre = pieces[k].position;
                        ends.push_back(graph.root(graph.at.at({0, static_cast<std::int64_t>(padLayers(*pieces[k].pad).front()), onGrid(centre.x()), onGrid(centre.y())})));
                    }
                }
            }
            if (ends.size() != 2 || ends[0] == ends[1] || graph.unmeasured) {
                return std::nullopt;
            }
            // The graph on the joined nodes, without what runs from a node to itself.
            std::map<std::size_t, std::vector<std::size_t>> incident;
            std::vector<std::pair<std::size_t, std::size_t>> joined(graph.edges.size());
            for (std::size_t e = 0; e < graph.edges.size(); ++e) {
                joined[e] = {graph.root(graph.edges[e].a), graph.root(graph.edges[e].b)};
                if (joined[e].first != joined[e].second) {
                    incident[joined[e].first].push_back(e);
                    incident[joined[e].second].push_back(e);
                }
            }
            const auto across = [&](std::size_t e, std::size_t from) { return joined[e].first == from ? joined[e].second : joined[e].first; };
            // The part holding the first terminal, which must hold the second and be a tree.
            std::map<std::size_t, std::size_t> reachedBy{{ends[0], none}};
            std::vector<std::size_t> pending{ends[0]};
            std::set<std::size_t> edges;
            while (!pending.empty()) {
                const std::size_t node = pending.back();
                pending.pop_back();
                for (const std::size_t e : incident[node]) {
                    edges.insert(e);
                    if (reachedBy.emplace(across(e, node), e).second) {
                        pending.push_back(across(e, node));
                    }
                }
            }
            if (!reachedBy.contains(ends[1]) || edges.size() + 1 != reachedBy.size()) {
                return std::nullopt;
            }
            // What each joined node's pads add, and where it is: of its first node.
            std::map<std::size_t, std::pair<double, std::vector<std::size_t>>> held;
            std::map<std::size_t, std::size_t> firstOf;
            for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                const std::size_t root = graph.root(n);
                firstOf.emplace(root, n);
                auto& into = held[root];
                into.first += graph.nodes[n].weight;
                into.second.insert(into.second.end(), graph.nodes[n].items.begin(), graph.nodes[n].items.end());
            }
            Trunk out;
            std::vector<std::size_t> trunkNodes;
            std::set<std::size_t> trunkEdges;
            for (std::size_t node = ends[1];; node = across(reachedBy[node], node)) {
                trunkNodes.push_back(node);
                if (reachedBy[node] == none) {
                    break;
                }
                trunkEdges.insert(reachedBy[node]);
            }
            for (const std::size_t node : trunkNodes) {
                out.length += held[node].first;
                out.items.insert(out.items.end(), held[node].second.begin(), held[node].second.end());
            }
            for (const std::size_t e : trunkEdges) {
                out.length += graph.edges[e].weight;
                out.items.insert(out.items.end(), graph.edges[e].items.begin(), graph.edges[e].items.end());
            }
            // Each branch off the trunk, from where it leaves.
            for (const std::size_t node : trunkNodes) {
                for (const std::size_t first : incident[node]) {
                    if (trunkEdges.contains(first)) {
                        continue;
                    }
                    Trunk::Stub stub;
                    stub.point = graph.nodes[firstOf[node]].point;
                    stub.layer = graph.nodes[firstOf[node]].layer;
                    std::vector<std::pair<std::size_t, std::size_t>> walk{{across(first, node), first}};
                    while (!walk.empty()) {
                        const auto [at, by] = walk.back();
                        walk.pop_back();
                        // Named by its route, not its pads, though their die lengths count.
                        stub.length += graph.edges[by].weight + held[at].first;
                        stub.items.insert(stub.items.end(), graph.edges[by].items.begin(), graph.edges[by].items.end());
                        for (const std::size_t e : incident[at]) {
                            if (e != by) {
                                walk.emplace_back(across(e, at), e);
                            }
                        }
                    }
                    out.stubs.push_back(std::move(stub));
                }
            }
            return out;
        }

        /// Each once, by UUID.
        void ordered(std::vector<std::size_t>& items) const {
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            std::ranges::sort(items, {}, [&](std::size_t k) { return std::string_view(pieces[k].uuid.str()); });
        }

        /// Checks chain set `k` of `sets`, of `check`: the trunk's length for `length_out_of_range`, named by
        /// the items the rule selects, and each stub's for `net_chain_stub_length`; or, where there is no
        /// trunk to follow, the selected items of the chain's member nets and its bridges together, or each
        /// member net with no terminal as a stub.
        void checkChain(Check check, const std::vector<RouteSet>& sets, std::size_t k, std::vector<drc::Violation>& found, std::atomic<std::size_t>& unmeasured,
                        std::atomic<std::size_t>& aggregate) const {
            const RouteSet& set = sets[k];
            const auto min = limit(set.rule.min, set.rule);
            const auto max = limit(set.rule.max, set.rule);
            const RouteSet whole = wholeChain(set);
            Topology graph = topologyOf(whole);
            if (auto trunk = trunkOf(whole, graph)) {
                if (check == Check::LengthOutOfRange) {
                    test(check, min, max, trunk->length, unitOf(set.rule), set.pieces, found);
                } else {
                    for (auto& stub : trunk->stubs) {
                        ordered(stub.items);
                        if (!stub.items.empty()) {
                            test(check, min, max, stub.length, unitOf(set.rule), stub.items, found, stub.point, stack[stub.layer]);
                        }
                    }
                }
                return;
            }
            aggregate.fetch_add(1, std::memory_order_relaxed);
            std::map<std::size_t, std::vector<std::size_t>> members;
            for (const std::size_t p : set.pieces) {
                members[pieces[p].net].push_back(p);
            }
            if (check == Check::LengthOutOfRange) {
                double total = 0.0;
                for (const auto& [net, items] : members) {
                    const auto measured = measure(set, items);
                    if (!measured) {
                        unmeasured.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    total += *measured;
                }
                for (const auto& bridge : bridgesOf(whole)) {
                    total += std::get<2>(bridge);
                }
                test(check, min, max, total, unitOf(set.rule), set.pieces, found);
                return;
            }
            const NetChain& chain = chains[set.owner];
            for (const auto& [net, items] : members) {
                const bool terminal = std::ranges::any_of(netPieces[net], [&](std::size_t p) {
                    return pieces[p].kind == PieceKind::Pad && std::ranges::find(chain.terminals, pieces[p].uuid.str()) != chain.terminals.end();
                });
                if (terminal) {
                    continue;
                }
                if (const auto measured = measure(set, items)) {
                    test(check, min, max, *measured, unitOf(set.rule), items, found);
                } else {
                    unmeasured.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }

        /// Reports where the tracks and arcs of return-path set `k` run off the fills of the board's zones on its
        /// rule's layer whose nets match its pattern, an unfilled one standing for its outline: each place a
        /// track's copper is not over one, places meeting as one result naming the tracks of each.
        void checkReturnPath(std::size_t k, std::vector<drc::Violation>& found) const {
            const RouteSet& set = returnSets[k];
            const std::string& layer = set.rule.referenceLayer;
            const Board& board = inputs.board;
            std::vector<geo::BRep2d> references;
            for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
                const bool onLayer = std::ranges::any_of(zone->layers, [&](const std::string& name) {
                    return name == layer || (layer.ends_with(".Cu") && (name == "*.Cu" || (name == "F&B.Cu" && (layer == "F.Cu" || layer == "B.Cu"))));
                });
                // Board-level zones alone; a pattern matches a zone with no net by the empty name.
                const std::string net = zone->net ? zone->net->name : std::string();
                if (zone.childIndex() || ruleArea(*zone) || !onLayer || (set.rule.referenceNet && !customRules::wildcardMatch(*set.rule.referenceNet, net))) {
                    continue;
                }
                const board::ItemReference reference{zone.itemIndex(), zone.childIndex()};
                const Matrix3x3d frame = zoneFrame(board, reference, *zone);
                const auto* fill = inputs.fills.find(board.itemIds()[reference.item], reference.child);
                bool filled = false;
                if (fill) {
                    for (const auto& polygon : fill->polygons) {
                        if (fillOnLayer(polygon, *zone, layer)) {
                            references.push_back(placedShape(filledPart(polygon), frame));
                            filled = true;
                        }
                    }
                }
                if (!filled) {
                    references.push_back(placedShape(zoneOutline(*zone), frame));
                }
            }
            const geo::BRep2d reference = geo::BRep2d::united(references);
            // Each track's copper not over it, each place apart, those meeting then one.
            std::vector<std::pair<std::size_t, LayerItem>> parts;
            for (const std::size_t t : set.pieces) {
                for (geo::BRep2d& part : geo::BRep2d::stroke(pieces[t].centre, pieces[t].width).subtracted(reference).components()) {
                    if (std::abs(part.signedArea()) >= leastOverlap) {
                        parts.emplace_back(t, holeItem(std::move(part)));
                    }
                }
            }
            std::vector<std::size_t> group(parts.size());
            std::iota(group.begin(), group.end(), std::size_t{0});
            const auto root = [&](std::size_t k) {
                while (group[k] != k) {
                    k = group[k] = group[group[k]];
                }
                return k;
            };
            for (std::size_t i = 0; i < parts.size(); ++i) {
                for (std::size_t j = i + 1; j < parts.size(); ++j) {
                    if (root(i) != root(j) && touching(parts[i].second, parts[j].second)) {
                        group[std::max(root(i), root(j))] = std::min(root(i), root(j));
                    }
                }
            }
            const Reporting reporting = reportingOf(inputs, Check::NetChainReturnPath, set.rule.severity);
            for (std::size_t g = 0; g < parts.size(); ++g) {
                if (root(g) != g) {
                    continue;
                }
                std::vector<std::size_t> items;
                std::vector<geo::BRep2d> shapes;
                for (std::size_t i = 0; i < parts.size(); ++i) {
                    if (root(i) == g) {
                        items.push_back(parts[i].first);
                        shapes.push_back(parts[i].second.shape);
                    }
                }
                ordered(items);
                geo::BRep2d region = geo::BRep2d::united(shapes);
                const geo::Box2d box = region.boundingBox();
                const Point2d centre = (box.start + box.end) / 2.0;
                drc::Violation violation = routeViolation(Check::NetChainReturnPath, reporting.severity, items, centre, stack[pieces[items.front()].layer]);
                violation.locations.front().region = std::move(region);
                violation.source = drc::RequirementSource{drc::RequirementSource::Kind::Rule, set.rule.rule};
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }

        /// The net classes naming tuning profiles the project has not got, each a violation of the project
        /// alone, with no item, place or marker.
        void checkProfiles(std::vector<drc::Violation>& found) const {
            const auto& fallbacks = inputs.rules.fallbacks;
            for (const auto& netClass : fallbacks.netSettings.classes) {
                if (!netClass.tuningProfile || netClass.tuningProfile->empty()) {
                    continue;
                }
                const auto* profiles = fallbacks.tuningProfiles ? &fallbacks.tuningProfiles->tuningProfilesImpedanceGeometric : nullptr;
                if (profiles && std::ranges::find(*profiles, netClass.tuningProfile, &project::ImpedanceProfile::profileName) != profiles->end()) {
                    continue;
                }
                drc::Violation violation;
                violation.check = Check::MissingTuningProfile;
                violation.severity = inputs.rules.checks.at(Check::MissingTuningProfile);
                violation.detail = drc::MissingProfile{netClass.name, *netClass.tuningProfile};
                found.push_back(std::move(violation));
            }
        }

        // --- differential pairs ----------------------------------------------------------------------

        /// The bounds of the gap at `span`: the rules' for its two pieces on its layer, else its tuning
        /// profile's for the layer, else the board's least clearance; the `min` raised to the clearance the
        /// two keep.
        void gapLimits(const Span& span, std::optional<Limit>& min, std::optional<Limit>& max) const {
            const Piece& p = pieces[span.positive];
            const Piece& n = pieces[span.negative];
            const std::string& layer = stack[span.layer];
            const ClearanceResolver& resolver = inputs.clearances;
            const board::RuleBounds bounds = resolver.ruleBounds(ConstraintType::DifferentialPairGap, p.reference, n.reference, layer);
            const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
            const auto boardMinimum = limits.find("min_clearance");
            // The board's least clearance, 0 when the project gives none.
            const std::optional<Limit> board = boardMinimum == limits.end() ? Limit{0.0, {drc::RequirementSource::Kind::BuiltIn, {}}, std::nullopt}
                                                                            : Limit{boardMinimum->second, {drc::RequirementSource::Kind::Project, {}}, std::nullopt};
            if (bounds.selected()) {
                if (bounds.min) {
                    min = Limit{bounds.min->value, {drc::RequirementSource::Kind::Rule, bounds.min->rule}, bounds.min->severity};
                }
                if (bounds.max) {
                    max = Limit{bounds.max->value, {drc::RequirementSource::Kind::Rule, bounds.max->rule}, bounds.max->severity};
                }
            } else if (const project::TuningLayerEntry* entry = entryOf(profileOf(p.net), span.layer); entry && entry->differentialPairGap) {
                const double gap = static_cast<double>(*entry->differentialPairGap) * nanometre;
                // Named for the class whose tuning profile gave it.
                const auto effective = effectiveNetClass(inputs.rules.fallbacks.netSettings, NetName{nets[p.net]});
                const auto from = effective.from.find("tuning_profile");
                const drc::RequirementSource source{drc::RequirementSource::Kind::NetClass, from != effective.from.end() ? from->second : effective.name};
                min = Limit{gap, source, std::nullopt};
                max = min;
                if (board && board->value > gap) {
                    min = board;
                }
            } else {
                min = board;
            }
            if (const auto clearance = resolver.clearance(p.reference, n.reference, layer); clearance && (!min || clearance->value > min->value)) {
                min = Limit{clearance->value, sourceOf(*clearance), clearance->severity};
            }
        }

        /// Whether `gap` keeps within `min` and `max`, allowing the clearance epsilon.
        [[nodiscard]] bool within(double gap, const std::optional<Limit>& min, const std::optional<Limit>& max) const {
            const double epsilon = inputs.rules.clearanceEpsilon;
            return !(min && gap < min->value - epsilon) && !(max && gap > max->value + epsilon);
        }

        /// Checks pair `k`: the gap at each span of it that nothing comes between, and how much of each net
        /// runs apart from the other.
        void checkPair(std::size_t k, std::vector<drc::Violation>& found) const {
            const auto [positive, negative] = pairs[k];
            // The working sets: each track and arc of either net, other than a tuning pattern's, under the
            // rules for its gap and its uncoupled length, each resolved for it alone.
            struct Member {
                std::optional<board::SelectedRule> gap;
                std::optional<board::SelectedRule> uncoupled;
            };
            std::map<std::size_t, Member> memberOf;
            const ClearanceResolver& resolver = inputs.clearances;
            for (const std::size_t net : {positive, negative}) {
                for (const std::size_t p : netPieces[net]) {
                    if (routed(pieces[p]) && !pieces[p].tuned) {
                        memberOf[p] = {resolver.selectedRule(ConstraintType::DifferentialPairGap, pieces[p].reference, pieces[p].representative),
                                       uncoupled ? resolver.selectedRule(ConstraintType::DifferentialPairUncoupled, pieces[p].reference, pieces[p].representative)
                                                 : std::nullopt};
                    }
                }
            }
            const auto keyOf = [&](std::size_t piece) {
                const Member& member = memberOf.at(piece);
                return std::pair{member.gap ? member.gap->index : none, member.uncoupled ? member.uncoupled->index : none};
            };
            struct Working {
                const Member* rules = nullptr;
                std::vector<std::size_t> spans;
                std::vector<bool> satisfied;
                std::vector<std::size_t> positives;
                std::vector<std::size_t> negatives;
                std::vector<drc::Violation> gapFailures;
            };
            std::map<std::pair<std::size_t, std::size_t>, Working> sets;
            for (const auto& [piece, member] : memberOf) {
                Working& set = sets[keyOf(piece)];
                set.rules = &member;
                (pieces[piece].net == positive ? set.positives : set.negatives).push_back(piece);
            }
            for (const std::size_t s : spansOf[k]) {
                const Span& span = spans[s];
                if (!span.clear || keyOf(span.positive) != keyOf(span.negative)) {
                    continue;
                }
                Working& set = sets[keyOf(span.positive)];
                std::optional<Limit> min;
                std::optional<Limit> max;
                gapLimits(span, min, max);
                const bool ok = within(span.gap, min, max);
                set.spans.push_back(s);
                set.satisfied.push_back(ok);
                if (ok || !gaps) {
                    continue;
                }
                const bool low = min && span.gap < min->value - inputs.rules.clearanceEpsilon;
                Limit broken = low ? *min : *max;
                // A result is put down to the rule of its working set, whatever gave the bound.
                if (set.rules->gap) {
                    broken.source = {drc::RequirementSource::Kind::Rule, set.rules->gap->rule};
                    broken.severity = set.rules->gap->severity;
                }
                const Piece& p = pieces[span.positive];
                const Piece& n = pieces[span.negative];
                const Reporting reporting = reportingOf(inputs, Check::DifferentialPairGapOutOfRange, broken.severity);
                drc::Violation violation = pairViolation(inputs.board, Check::DifferentialPairGapOutOfRange, reporting.severity, {p.reference, p.uuid, p.focus, drc::WholeItem{}},
                                                         {n.reference, n.uuid, n.focus, drc::WholeItem{}}, p.focus, stack[span.layer]);
                violation.measurement = drc::Measurement{span.gap, broken.value, !low, drc::Unit::Millimetres, broken.source};
                selectNetClassRule(inputs, violation, nets[p.net], "diff_pair_gap");
                // *Two parallel tracks run too close all along what runs together: kept from end to end, and
                // put at its middle, where KiCad puts it at the positive one's focus.
                if (span.parallel) {
                    drc::ClearanceStretches stretches;
                    for (std::size_t side = 0; side < 2; ++side) {
                        const Piece& member = side == 0 ? p : n;
                        const geo::Line2d& clipped = (*span.parallel)[side];
                        stretches.stretches[side].push_back(drc::TrackStretch{{drc::TrackPiece{side, clipped, member.width / 2.0}}});
                        violation.locations[side].point = (clipped.start + clipped.end) / 2.0;
                    }
                    violation.detail = std::move(stretches);
                }
                finish(inputs, std::move(violation), reporting.excluded, set.gapFailures);
            }
            for (auto& [key, set] : sets) {
                bool passes = false;
                const auto& rule = set.rules->uncoupled;
                if (rule && rule->max && !set.positives.empty() && !set.negatives.empty()) {
                    const auto total = [&](const std::vector<std::size_t>& members) {
                        double out = 0.0;
                        for (const std::size_t p : members) {
                            out += pieces[p].length;
                        }
                        return out;
                    };
                    double coupled = 0.0;
                    for (std::size_t i = 0; i < set.spans.size(); ++i) {
                        coupled += set.satisfied[i] ? spans[set.spans[i]].along : 0.0;
                    }
                    const double apart = std::max(total(set.positives), total(set.negatives)) - coupled;
                    passes = !breaks(apart, *rule->max, true);
                    // One of each net first, then the rest of each.
                    std::vector<std::size_t> items{set.positives.front(), set.negatives.front()};
                    items.insert(items.end(), set.positives.begin() + 1, set.positives.end());
                    items.insert(items.end(), set.negatives.begin() + 1, set.negatives.end());
                    test(Check::DifferentialPairUncoupledLengthTooLong, std::nullopt, limit(rule->max, *rule), apart, drc::Unit::Millimetres, items, found);
                } else if (rule) {
                    // A rule with no `max` enforces nothing, so passes.
                    passes = true;
                }
                // An uncoupled length that passes hides the gaps of its set.
                if (!passes) {
                    found.insert(found.end(), std::make_move_iterator(set.gapFailures.begin()), std::make_move_iterator(set.gapFailures.end()));
                }
            }
        }
    };

    bool LengthChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::LengthOutOfRange:
            case Check::SkewOutOfRange:
            case Check::TooManyVias:
            case Check::DifferentialPairGapOutOfRange:
            case Check::DifferentialPairUncoupledLengthTooLong:
            case Check::NetChainStubLength:
            case Check::NetChainReturnPath:
            case Check::MissingTuningProfile:
                return true;
            default:
                return false;
        }
    }

    std::optional<drc::Unavailability> LengthChecks::unavailability(Check check) noexcept {
        switch (check) {
            case Check::NetChainTuningProfiles:
            case Check::Creepage:
                return drc::Unavailability::NeedsGeneratedData;
            default:
                return std::nullopt;
        }
    }

    LengthChecks::LengthChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const ClearanceResolver& resolver = inputs.clearances;
        data.missingProfiles = data.runs(Check::MissingTuningProfile);
        if (!stack.empty()) {
            data.lengths = data.runs(Check::LengthOutOfRange) && resolver.hasRule(ConstraintType::Length);
            data.viaCounts = data.runs(Check::TooManyVias) && resolver.hasRule(ConstraintType::ViaCount);
            data.skews = data.runs(Check::SkewOutOfRange) && resolver.hasRule(ConstraintType::Skew);
            // A pair's gap is held to its clearance with no rule at all.
            data.gaps = data.runs(Check::DifferentialPairGapOutOfRange);
            data.uncoupled = data.runs(Check::DifferentialPairUncoupledLengthTooLong) && resolver.hasRule(ConstraintType::DifferentialPairUncoupled);
            data.chainLengths = data.runs(Check::LengthOutOfRange) && resolver.hasRule(ConstraintType::NetChainLength);
            data.stubLengths = data.runs(Check::NetChainStubLength) && resolver.hasRule(ConstraintType::StubLength);
            data.returnPaths = data.runs(Check::NetChainReturnPath) && resolver.hasRule(ConstraintType::ReturnPath);
        }
        if (!data.lengths && !data.viaCounts && !data.skews && !data.gaps && !data.uncoupled && !data.chainLengths && !data.stubLengths && !data.returnPaths) {
            return;
        }
        const Board& board = inputs.board;
        data.heights = inputs.rules.fallbacks.projectLimits.useHeightForLengthCalculations.value_or(true);
        data.depths = layerDepths(board, stack);
        const auto inStack = [&](const std::string& name) -> std::optional<std::size_t> {
            const auto at = std::ranges::find(stack, name);
            return at == stack.end() ? std::nullopt : std::optional(static_cast<std::size_t>(at - stack.begin()));
        };

        // What tuning patterns made.
        std::set<std::string> tuned;
        for (const auto& item : board.items()) {
            if (const auto* generated = qicad::getIf<board::GeneratedItem>(&item); generated && generated->type == "tuning_pattern") {
                for (const auto& member : generated->members) {
                    tuned.insert(member.str());
                }
            }
        }

        // Each named net's tracks, routed arcs, vias and pads on the board's copper layers.
        std::map<std::string, std::size_t> netIndex;
        const auto add = [&](Piece piece, const std::optional<NetName>& net) {
            if (!net || net->name.empty()) {
                return;
            }
            const auto [entry, added] = netIndex.emplace(net->name, data.nets.size());
            if (added) {
                data.nets.push_back(net->name);
                data.netPieces.emplace_back();
            }
            piece.net = entry->second;
            piece.tuned = tuned.contains(piece.uuid.str());
            data.netPieces[piece.net].push_back(data.pieces.size());
            data.pieces.push_back(std::move(piece));
        };
        for (std::size_t i = 0; i < board.items().size(); ++i) {
            const board::Item& item = board.items()[i];
            const board::ItemReference reference{i, std::nullopt};
            Piece piece;
            piece.reference = reference;
            piece.uuid = uuidOf(board, reference);
            piece.position = positionOn(board, reference);
            piece.focus = piece.position;
            if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                const auto layer = inStack(segment->layer());
                if (!layer) {
                    continue;
                }
                const Matrix3x3d frame = segment->position().matrix();
                const geo::Line2d line{geo::transformPoint(frame, Point2d{}), geo::transformPoint(frame, Point2d{segment->end})};
                piece.focus = (line.start + line.end) / 2.0;
                piece.centre = line;
                piece.layer = *layer;
                piece.representative = segment->layer();
                piece.width = segment->width.value_or(0.0);
                piece.length = line.length();
                add(std::move(piece), segment->net);
            } else if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                const auto layer = inStack(arc->layer());
                if (!layer) {
                    continue;
                }
                const Matrix3x3d frame = arc->position().matrix();
                geo::Arc2d placed = arc->arc;
                placed.center = geo::transformPoint(frame, arc->arc.center);
                const Vector2d toStart = geo::transformPoint(frame, arc->arc.startPoint()) - placed.center;
                placed.start = Angled::radians(std::atan2(toStart.y(), toStart.x()));
                piece.kind = PieceKind::Arc;
                piece.focus = geo::transformPoint(frame, arc->arc.midPoint());
                piece.centre = placed;
                piece.layer = *layer;
                piece.representative = arc->layer();
                piece.width = arc->width.value_or(0.0);
                piece.length = static_cast<double>(arc->arc.length());
                add(std::move(piece), arc->net);
            } else if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                const auto top = via->layers ? inStack(via->layers->start) : std::optional<std::size_t>(0);
                const auto bottom = via->layers ? inStack(via->layers->end) : std::optional(stack.size() - 1);
                if (!top || !bottom) {
                    continue;
                }
                piece.kind = PieceKind::Via;
                piece.top = std::min(*top, *bottom);
                piece.bottom = std::max(*top, *bottom);
                piece.representative = stack[*top];
                add(std::move(piece), via->net);
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                const auto& children = footprint->footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    const auto* pad = qicad::getIf<board::PadItem>(&children[c]);
                    if (!pad || data.padLayers(*pad).empty()) {
                        continue;
                    }
                    Piece ofPad;
                    ofPad.reference = {i, c};
                    ofPad.uuid = uuidOf(board, ofPad.reference);
                    ofPad.position = positionOn(board, ofPad.reference);
                    ofPad.focus = ofPad.position;
                    ofPad.kind = PieceKind::Pad;
                    ofPad.pad = pad;
                    ofPad.representative = principalLayer(*pad, board, stack).value_or(stack.front());
                    add(std::move(ofPad), pad->net);
                }
            }
        }
        for (std::size_t k = 0; k < data.pieces.size(); ++k) {
            data.pieceAt.emplace(data.pieces[k].reference, k);
        }
        const auto byUuid = [&](std::vector<std::size_t>& pieces) {
            std::ranges::sort(pieces, {}, [&](std::size_t k) { return std::string_view(data.pieces[k].uuid.str()); });
        };

        // The chains, and which each net is a member of.
        if (data.chainLengths || data.stubLengths || data.returnPaths) {
            data.chains = netChainsOf(board, &data.warnings);
            for (std::size_t c = 0; c < data.chains.size(); ++c) {
                for (const std::string& member : data.chains[c].members) {
                    if (const auto net = netIndex.find(member); net != netIndex.end()) {
                        data.chainOf.insert_or_assign(net->second, c);
                    }
                }
            }
            data.chainItems.resize(data.chains.size());
            for (std::size_t k = 0; k < data.pieces.size(); ++k) {
                if (const auto chain = data.chainOf.find(data.pieces[k].net); chain != data.chainOf.end()) {
                    data.chainItems[chain->second].push_back(k);
                }
            }
        }

        // The sets each rule selects, each piece in the set of the last rule selecting it on its
        // representative layer, of its net, or of its net's chain.
        const auto setsOf = [&](ConstraintType type, std::vector<RouteSet>& into, bool ofChains, bool routedOnly) {
            std::vector<std::optional<board::SelectedRule>> selected(data.pieces.size());
            threadPool().forEach(data.pieces.size(), [&](std::size_t k) {
                const Piece& piece = data.pieces[k];
                if ((!ofChains || data.chainOf.contains(piece.net)) && (!routedOnly || routed(piece))) {
                    selected[k] = resolver.selectedRule(type, piece.reference, piece.representative);
                }
            });
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> setAt;
            for (std::size_t k = 0; k < data.pieces.size(); ++k) {
                if (!selected[k]) {
                    continue;
                }
                const std::size_t owner = ofChains ? data.chainOf.at(data.pieces[k].net) : data.pieces[k].net;
                const auto [at, added] = setAt.emplace(std::pair{selected[k]->index, owner}, into.size());
                if (added) {
                    into.push_back({*selected[k], owner, {}, {}});
                }
                into[at->second].sorted.push_back(k);
            }
            for (RouteSet& set : into) {
                set.pieces = set.sorted;
                byUuid(set.pieces);
            }
        };
        if (data.lengths) {
            setsOf(ConstraintType::Length, data.lengthSets, false, false);
        }
        if (data.viaCounts) {
            setsOf(ConstraintType::ViaCount, data.viaSets, false, false);
        }
        if (data.skews) {
            setsOf(ConstraintType::Skew, data.skewSets, false, false);
        }
        if (data.chainLengths) {
            setsOf(ConstraintType::NetChainLength, data.chainSets, true, false);
        }
        if (data.stubLengths) {
            setsOf(ConstraintType::StubLength, data.stubSets, true, false);
        }
        if (data.returnPaths) {
            setsOf(ConstraintType::ReturnPath, data.returnSets, true, true);
            const auto known = [&](const RouteSet& set) {
                return std::ranges::find(board.layers(), set.rule.referenceLayer, &board::LayerDefinition::name) != board.layers().end();
            };
            for (const RouteSet& set : data.returnSets) {
                if (!known(set)) {
                    data.warnings.push_back({ErrorCode::InvalidValue, "rule \"" + set.rule.rule + "\": its return_path layer " + set.rule.referenceLayer +
                                                                          " is not one the board has, so it is not tested"});
                }
            }
            std::erase_if(data.returnSets, [&](const RouteSet& set) { return !known(set); });
        }

        // Where the tracks and arcs measured may run into the lands of pads and vias of their nets, and which
        // pads may hold the vias measured.
        std::vector<bool> measured(data.pieces.size());
        for (const auto* sets : {&data.lengthSets, &data.viaSets, &data.skewSets, &data.chainSets, &data.stubSets}) {
            for (const RouteSet& set : *sets) {
                for (const std::size_t k : set.sorted) {
                    measured[k] = true;
                }
                // A chain's topology is made of all its items.
                if (sets == &data.chainSets || sets == &data.stubSets) {
                    for (const std::size_t k : data.chainItems[set.owner]) {
                        measured[k] = true;
                    }
                }
            }
        }
        data.landStretchesOn.resize(stack.size());
        data.viaPadsOn.resize(stack.size());
        for (std::size_t k = 0; k < data.pieces.size(); ++k) {
            const Piece& piece = data.pieces[k];
            if (!measured[k]) {
                continue;
            }
            if (routed(piece)) {
                for (const auto& entry : inputs.index.overlapping(stack[piece.layer], boxOf(piece.centre))) {
                    const auto land = data.pieceAt.find(entry.reference);
                    if (land == data.pieceAt.end() || data.pieces[land->second].net != piece.net ||
                        (data.pieces[land->second].kind != PieceKind::Pad && data.pieces[land->second].kind != PieceKind::Via)) {
                        continue;
                    }
                    data.landStretchesOn[piece.layer].push_back(data.landStretches.size());
                    data.landStretchesOf[k].push_back(data.landStretches.size());
                    data.landStretches.push_back({k, land->second, {}});
                }
            } else if (piece.kind == PieceKind::Via) {
                for (std::size_t l = piece.top; l <= piece.bottom; ++l) {
                    for (const auto& entry : inputs.index.overlapping(stack[l], geo::Box2d{piece.position, piece.position})) {
                        const auto pad = data.pieceAt.find(entry.reference);
                        if (pad == data.pieceAt.end() || data.pieces[pad->second].kind != PieceKind::Pad || data.pieces[pad->second].net != piece.net) {
                            continue;
                        }
                        data.viaPadsOn[l].push_back(data.viaPads.size());
                        data.viaPadsOf[k].push_back(data.viaPads.size());
                        data.viaPads.push_back({k, pad->second, l, false});
                    }
                }
            }
        }

        // The pairs, and where their tracks and arcs face each other.
        for (const auto& [name, k] : netIndex) {
            const auto pair = pairName(name);
            if (!pair || !pair->positive) {
                continue;
            }
            if (const auto other = netIndex.find(pair->partner); other != netIndex.end()) {
                data.pairs.emplace_back(k, other->second);
            }
        }
        data.spansOn.resize(stack.size());
        data.spansOf.resize(data.pairs.size());
        if (data.gaps || data.uncoupled) {
            for (std::size_t p = 0; p < data.pairs.size(); ++p) {
                const auto [positive, negative] = data.pairs[p];
                for (const std::size_t i : data.netPieces[positive]) {
                    const Piece& a = data.pieces[i];
                    if (!routed(a) || a.tuned) {
                        continue;
                    }
                    for (const std::size_t j : data.netPieces[negative]) {
                        const Piece& b = data.pieces[j];
                        if (b.kind != a.kind || b.layer != a.layer || b.tuned) {
                            continue;
                        }
                        std::vector<Span> facing;
                        if (a.kind == PieceKind::Track) {
                            if (auto span = straightSpan(a, b)) {
                                facing.push_back(std::move(*span));
                            }
                        } else {
                            facing = arcSpans(a, b);
                        }
                        for (Span& span : facing) {
                            span.pair = p;
                            span.positive = i;
                            span.negative = j;
                            span.layer = a.layer;
                            // Zones' fills are not among what can come between.
                            const geo::Box2d box = boxOf(span.across);
                            for (const auto& entry : inputs.index.overlapping(stack[a.layer], box)) {
                                if (copperKind(inputs.board, entry.reference) != CopperKind::Zone) {
                                    span.around.push_back(entry.reference);
                                }
                            }
                            std::ranges::sort(span.around);
                            span.around.erase(std::ranges::unique(span.around).begin(), span.around.end());
                            data.spansOn[a.layer].push_back(data.spans.size());
                            data.spansOf[p].push_back(data.spans.size());
                            data.spans.push_back(std::move(span));
                        }
                    }
                }
            }
        }
    }

    LengthChecks::~LengthChecks() = default;

    std::size_t LengthChecks::total() const noexcept {
        const Data& data = *_data;
        if (!data.any()) {
            return 0;
        }
        return data.landStretches.size() + data.viaPads.size() + data.spans.size() + data.lengthSets.size() + data.viaSets.size() + data.skewSets.size() +
               data.chainSets.size() + data.stubSets.size() + data.returnSets.size() + (data.gaps || data.uncoupled ? data.pairs.size() : 0) +
               (data.missingProfiles ? 1 : 0);
    }

    std::vector<std::size_t> LengthChecks::itemsOn(std::size_t layer) const {
        const Data& data = *_data;
        std::vector<std::size_t> out;
        if (layer >= data.landStretchesOn.size()) {
            return out;
        }
        for (const std::size_t s : data.landStretchesOn[layer]) {
            out.push_back(data.pieces[data.landStretches[s].land].reference.item);
        }
        for (const std::size_t v : data.viaPadsOn[layer]) {
            out.push_back(data.pieces[data.viaPads[v].pad].reference.item);
        }
        for (const std::size_t s : data.spansOn[layer]) {
            const Span& span = data.spans[s];
            out.push_back(data.pieces[span.positive].reference.item);
            out.push_back(data.pieces[span.negative].reference.item);
            for (const auto& reference : span.around) {
                out.push_back(reference.item);
            }
        }
        std::ranges::sort(out);
        out.erase(std::ranges::unique(out).begin(), out.end());
        return out;
    }

    bool LengthChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        if (layer >= data.landStretchesOn.size()) {
            return true;
        }
        // How much of each track's centre line lies in each land.
        const auto& stretches = data.landStretchesOn[layer];
        const auto inLand = [&](std::size_t k, std::vector<drc::Violation>&) {
            LandStretch& stretch = data.landStretches[stretches[k]];
            const auto land = copper.find(data.pieces[stretch.land].reference);
            if (land != copper.end()) {
                stretch.inside = solidLand(land->second.shape).stretchesInside(data.pieces[stretch.track].centre);
            }
        };
        // Which pads hold a via of their net.
        const auto& viaPads = data.viaPadsOn[layer];
        const auto holding = [&](std::size_t k, std::vector<drc::Violation>&) {
            ViaPad& candidate = data.viaPads[viaPads[k]];
            const auto pad = copper.find(data.pieces[candidate.pad].reference);
            candidate.holds = pad != copper.end() && landHolds(pad->second, data.pieces[candidate.via].position);
        };
        // Whether other copper touches the line across a span, as the specification has it.  Of two tracks,
        // but for route (tracks, arcs and vias) covering an end of either clipped member; of two arcs, but
        // for route of either net of the pair.  And for a pad either original member exits, holding just one
        // of its ends.  Zones' fills are not looked at.
        const auto& spans = data.spansOn[layer];
        const auto holds = [](const LayerItem& item, const Point2d& point) {
            const geo::BRep2d solid = solidLand(item.shape);
            return solid.windingAt(point) != 0 || solid.distanceTo(point) <= meeting;
        };
        const auto between = [&](std::size_t k, std::vector<drc::Violation>&) {
            Span& span = data.spans[spans[k]];
            span.clear = true;
            if ((span.across.end - span.across.start).magnitude() <= meeting) {
                return;
            }
            const Piece* members[2] = {&data.pieces[span.positive], &data.pieces[span.negative]};
            const bool arcs = members[0]->kind == PieceKind::Arc;
            geo::BRep2d line;
            line.loops.push_back({{span.across}});
            const geo::Box2d box = boxOf(span.across);
            for (const auto& reference : span.around) {
                if (reference == members[0]->reference || reference == members[1]->reference) {
                    continue;
                }
                const auto found = copper.find(reference);
                if (found == copper.end() || found->second.kind == CopperKind::Zone || gapBetween(found->second.box, box) > meeting) {
                    continue;
                }
                const LayerItem& other = found->second;
                const auto at = data.pieceAt.find(reference);
                const Piece* piece = at == data.pieceAt.end() ? nullptr : &data.pieces[at->second];
                // Route by what it is, netless or not.
                const board::Item& top = data.inputs.board.items()[reference.item];
                const bool route = !reference.child && (qicad::holdsAlternative<board::SegmentItem>(top) || qicad::holdsAlternative<board::TrackArcItem>(top) ||
                                                        qicad::holdsAlternative<board::ViaItem>(top));
                if (route) {
                    const bool excused = arcs ? piece && (piece->net == members[0]->net || piece->net == members[1]->net)
                                              : std::ranges::any_of(span.clippedEnds, [&](const Point2d& end) { return holds(other, end); });
                    if (excused) {
                        continue;
                    }
                } else if (piece && piece->kind == PieceKind::Pad) {
                    const auto exits = [&](const Piece* member) {
                        return int(holds(other, geo::BRep2d::startPoint(member->centre))) + int(holds(other, geo::BRep2d::endPoint(member->centre))) == 1;
                    };
                    if (exits(members[0]) || exits(members[1])) {
                        continue;
                    }
                }
                // Touching it is enough.
                bool touched = !other.shape.stretchesInside(span.across).empty();
                if (!touched) {
                    std::optional<geo::BRep2d::Measure> own;
                    const geo::BRep2d::Measure& measure = other.measure ? *other.measure : own.emplace(other.shape);
                    measure.forEachApproach(line, meeting, [&](const geo::BRep2d::Approach& approach) { touched = touched || approach.distance <= meeting; });
                }
                if (touched) {
                    span.clear = false;
                    return;
                }
            }
        };
        return inBatches(data.inputs, report, stretches.size(), inLand, advanced) && inBatches(data.inputs, report, viaPads.size(), holding, advanced) &&
               inBatches(data.inputs, report, spans.size(), between, advanced);
    }

    bool LengthChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        if (!data.any()) {
            return true;
        }
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        std::atomic<std::size_t> unmeasured = 0;
        for (const auto& [kind, of] : {std::pair{Check::LengthOutOfRange, &data.lengthSets}, std::pair{Check::TooManyVias, &data.viaSets}}) {
            const bool ok = inBatches(
                data.inputs, report, of->size(),
                [&, check = kind, sets = of](std::size_t k, std::vector<drc::Violation>& found) {
                    if (!data.checkSet(check, *sets, k, found)) {
                        unmeasured.fetch_add(1, std::memory_order_relaxed);
                    }
                },
                advanced);
            if (!ok) {
                return false;
            }
        }
        if (data.skews) {
            std::vector<std::optional<double>> measured(data.skewSets.size());
            threadPool().forEach(data.skewSets.size(), [&](std::size_t k) {
                measured[k] = data.measure(data.skewSets[k], data.skewSets[k].pieces);
                if (!measured[k]) {
                    unmeasured.fetch_add(1, std::memory_order_relaxed);
                }
            });
            std::vector<drc::Violation> found;
            data.checkSkews(measured, found);
            report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
            advanced(data.skewSets.size());
        }
        // Net chains: their trunks' lengths and their stubs'.
        std::atomic<std::size_t> aggregate = 0;
        for (const auto& [kind, of] : {std::pair{Check::LengthOutOfRange, &data.chainSets}, std::pair{Check::NetChainStubLength, &data.stubSets}}) {
            const bool ok = inBatches(
                data.inputs, report, of->size(),
                [&, check = kind, sets = of](std::size_t k, std::vector<drc::Violation>& found) { data.checkChain(check, *sets, k, found, unmeasured, aggregate); }, advanced);
            if (!ok) {
                return false;
            }
        }
        if (unmeasured > 0) {
            report.warnings.push_back({ErrorCode::InvalidValue, std::to_string(unmeasured.load()) +
                                                                    " route(s) not checked for length, skew or stub length, as the stackup does not give how far a via "
                                                                    "of theirs goes through the board"});
        }
        if (aggregate > 0) {
            report.warnings.push_back({ErrorCode::InvalidValue, std::to_string(aggregate.load()) +
                                                                    " net chain route(s) had no trunk to follow, their terminals missing, apart or joined by a loop, so "
                                                                    "were measured as a whole, which KiCad's markers may not match"});
        }
        if (!inBatches(data.inputs, report, data.returnSets.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.checkReturnPath(k, found); }, advanced)) {
            return false;
        }
        if (data.missingProfiles) {
            std::vector<drc::Violation> found;
            data.checkProfiles(found);
            report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
            advanced(1);
        }
        if (!data.gaps && !data.uncoupled) {
            return true;
        }
        return inBatches(data.inputs, report, data.pairs.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.checkPair(k, found); }, advanced);
    }

}  // namespace qicad::detail
