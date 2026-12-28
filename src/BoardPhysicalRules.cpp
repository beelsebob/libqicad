/// @file
/// Checking a board's `physical_clearance`: how far apart items are, whatever their nets,
/// on the layers that make up the board, and the gaps within one zone's fill.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;

        /// Places this much nearer than others are nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        /// How many even steps a curve other than an arc is followed through to see how it turns.
        constexpr std::size_t turningSteps = 32;
        /// How far round an arc is looked along for where its neighbours end nearest, in radians.
        constexpr double arcStep = std::numbers::pi / 18.0;
        /// How far along an edge a place is moved to see whether it could be nearer, of its length.
        constexpr double nudge = 1e-3;
        /// Places this close along an edge, of its length, differ by rounding alone.
        constexpr double samePlace = 1e-9;

        /// Two items to compare.
        struct Pair {
            board::ItemReference a;
            board::ItemReference b;
        };

        /// What to compare on a layer that is not copper.
        struct OtherLayer {
            std::string name;
            LayerCopper tables;
            std::vector<Pair> pairs;
        };

        /// Whether `a` and `b` are a cell and the table that holds it, which are never compared.
        bool cellOfTable(const board::ItemReference& a, const board::ItemReference& b) {
            return a.item == b.item && a.child == b.child && a.cell.has_value() != b.cell.has_value();
        }

        bool nearerPlace(const Nearest& a, const Nearest& b) {
            if (std::abs(a.distance - b.distance) > equallyNear) {
                return a.distance < b.distance;
            }
            const auto key = [](const Nearest& n) { return std::tuple{onGrid(n.first.x()), onGrid(n.first.y()), onGrid(n.second.x()), onGrid(n.second.y())}; };
            return key(a) < key(b);
        }

        /// How far `to` is turned from `from`: more than zero from the x axis toward the y.
        double turnBetween(const Vector2d& from, const Vector2d& to) {
            return std::atan2(from.x() * to.y() - from.y() * to.x(), from.x() * to.x() + from.y() * to.y());
        }

        /// The boundary of a hole in a fill as it turns, for finding where it comes back on itself.
        /// Its sides are its edges as the BRep holds them, curves and all.  A place's neighbours are
        /// all it runs on into either way while running within the limit of how it runs there, which
        /// along a line is the same for all of it, and along a curve is not; so what is compared is
        /// two places, unless each is the other's neighbour.  On lines alone that is to compare two
        /// sides, as the specification says.  Where they curve there is also the place a neighbour
        /// stops being one, as nothing need be square there: which is all there is to a round hole.
        class HoleBoundary {
        public:
            /// Looks for what comes nearer than `tested`, a place's neighbours running within
            /// `limit` degrees of it.
            HoleBoundary(const BRep2d::Loop& loop, double tested, double limit) : _tested(tested), _limit(limit * std::numbers::pi / 180.0) {
                for (const auto& edge : loop.edges) {
                    BRep2d alone;
                    alone.loops.push_back({{edge}});
                    LayerItem body = holeItem(std::move(alone));
                    const Vector2d size = body.box.end - body.box.start;
                    // Too short for the way it runs to be anything but rounding.
                    if (std::max(std::abs(size.x()), std::abs(size.y())) > meeting) {
                        _sides.push_back(sideOf(edge, std::move(body)));
                    }
                }
                const std::size_t count = _sides.size();
                _found.resize(count);
                for (std::size_t k = 0; k < count; ++k) {
                    _sides[k].corner = turnBetween(wayAlong(_sides[k].edge, 1.0), wayAlong(_sides[(k + 1) % count].edge, 0.0));
                }
                // A line runs one way all along, so its neighbours end in the same places all along.
                for (std::size_t k = 0; k < count; ++k) {
                    if (!_sides[k].curved) {
                        _sides[k].onward = walkFrom({k, 0.5}, true);
                        _sides[k].back = walkFrom({k, 0.5}, false);
                    }
                }
            }

            /// The narrow places across it, those whose middles are less than `nearby` from the
            /// last, going round, made one, the narrowest of them.  A line finds the narrowest it
            /// can.  A curve can have several, in the order they are along it, so that one arc
            /// facing two things finds both, though what stays as near all along is one place.
            [[nodiscard]] std::vector<Nearest> gaps(double nearby) {
                if (_sides.empty()) {
                    return {};
                }
                compareSides();
                for (std::size_t k = 0; k < _sides.size(); ++k) {
                    compareAlong(k);
                    lookWhereNeighboursEnd(k);
                }
                std::vector<Nearest> out;
                const auto take = [&](const Nearest& here) {
                    const auto middle = [](const Nearest& n) { return Point2d{(n.first.x() + n.second.x()) / 2.0, (n.first.y() + n.second.y()) / 2.0}; };
                    if (out.empty() || (middle(here) - middle(out.back())).magnitude() >= nearby) {
                        out.push_back(here);
                    } else if (nearerPlace(here, out.back())) {
                        out.back() = here;
                    }
                };
                for (std::size_t k = 0; k < _sides.size(); ++k) {
                    auto& found = _found[k];
                    if (found.empty()) {
                        continue;
                    }
                    if (!_sides[k].curved) {
                        take(std::ranges::min_element(found, nearerPlace, &Found::nearest)->nearest);
                        continue;
                    }
                    std::ranges::stable_sort(found, {}, [](const Found& one) { return one.here.at; });
                    const Found* last = nullptr;
                    for (const Found& one : found) {
                        if (!last || !sameNarrowPlace(*last, one)) {
                            take(one.nearest);
                            last = &one;
                        }
                    }
                }
                return out;
            }

        private:
            /// A place on a side.
            struct Place {
                std::size_t side = 0;
                double at = 0.0;
            };

            /// A place on a side where another comes close, and on which it does.
            struct Found {
                Place here;
                Place there;
                Nearest nearest;
            };

            /// An edge of an outline, and how it turns.
            struct Side {
                BRep2d::Edge edge;
                LayerItem body;
                bool curved = false;
                /// For a curve other than an arc: how far it has turned at each of `turningSteps`
                /// even steps along it.
                std::vector<double> turned{};
                /// How far it turns from its start to its end, and the least and most on the way.
                double total = 0.0;
                double least = 0.0;
                double most = 0.0;
                /// How far the corner after it turns.
                double corner = 0.0;
                /// For a line: where its neighbours end, each way.
                std::optional<Place> onward{};
                std::optional<Place> back{};
            };

            /// A place along a side, and how far from something it is.
            struct OnSide {
                double at = 0.0;
                double distance = 0.0;
            };

            /// The way `edge` runs at the place `at`, or just along from there if it has no speed,
            /// as a Bézier can have at an end.
            [[nodiscard]] static Vector2d wayAlong(const BRep2d::Edge& edge, double at) {
                const Vector2d way = BRep2d::runningAt(edge, at);
                return way.magnitude() > 0.0 ? way : BRep2d::runningAt(edge, at < 0.5 ? at + nudge : at - nudge);
            }

            /// How far `edge` turns from the place `s0` to `s1`, halving the way until each part
            /// turns less than a right angle, so that a Bézier turning sharply between two places
            /// is not taken as turning the short way round.
            [[nodiscard]] static double turnOver(const BRep2d::Edge& edge, double s0, double s1, int depth = 0) {
                const double turn = turnBetween(wayAlong(edge, s0), wayAlong(edge, s1));
                if (std::abs(turn) <= std::numbers::pi / 2.0 || depth >= 24) {
                    return turn;
                }
                const double middle = (s0 + s1) / 2.0;
                return turnOver(edge, s0, middle, depth + 1) + turnOver(edge, middle, s1, depth + 1);
            }

            [[nodiscard]] static Side sideOf(const BRep2d::Edge& edge, LayerItem body) {
                Side out{edge, std::move(body)};
                out.curved = !qicad::holdsAlternative<geo::Line2d>(edge);
                if (const auto* arc = qicad::getIf<geo::Arc2d>(&edge)) {
                    out.total = arc->sweep.radians();
                } else if (out.curved) {
                    out.turned.push_back(0.0);
                    for (std::size_t k = 1; k <= turningSteps; ++k) {
                        out.turned.push_back(out.turned.back() + turnOver(edge, static_cast<double>(k - 1) / turningSteps, static_cast<double>(k) / turningSteps));
                    }
                    out.total = out.turned.back();
                    out.least = std::ranges::min(out.turned);
                    out.most = std::ranges::max(out.turned);
                    return out;
                }
                out.least = std::min(out.total, 0.0);
                out.most = std::max(out.total, 0.0);
                return out;
            }

            /// How far `side` has turned by the place `at`.
            [[nodiscard]] static double turnedBy(const Side& side, double at) {
                if (const auto* arc = qicad::getIf<geo::Arc2d>(&side.edge)) {
                    return arc->sweep.radians() * at;
                }
                if (side.turned.empty()) {
                    return 0.0;
                }
                const std::size_t k = std::min(static_cast<std::size_t>(at * turningSteps), turningSteps - 1);
                return side.turned[k] + turnOver(side.edge, static_cast<double>(k) / turningSteps, at);
            }

            /// The first place going along `side` from `enter` to `leave` where it runs the limit
            /// or more from a way it enters turned `entered` from.
            [[nodiscard]] std::optional<double> turningPast(const Side& side, double enter, double leave, double entered) const {
                if (!side.curved || enter == leave || std::abs(entered) + (side.most - side.least) < _limit) {
                    return std::nullopt;
                }
                const double going = leave > enter ? 1.0 : -1.0;
                if (const auto* arc = qicad::getIf<geo::Arc2d>(&side.edge)) {
                    const double rate = arc->sweep.radians() * going;
                    const double further = (std::copysign(_limit, rate) - entered) / rate;
                    return further <= std::abs(leave - enter) ? std::optional(enter + going * further) : std::nullopt;
                }
                const double from = turnedBy(side, enter);
                const auto past = [&](double at) { return std::abs(entered + turnedBy(side, at) - from) >= _limit; };
                const auto steps = static_cast<std::size_t>(std::ceil(std::abs(leave - enter) * turningSteps));
                double before = enter;
                for (std::size_t k = 1; k <= steps; ++k) {
                    const double at = k == steps ? leave : enter + going * static_cast<double>(k) / turningSteps;
                    if (past(at)) {
                        double after = at;
                        for (int n = 0; n < 60 && before != after; ++n) {
                            const double middle = (before + after) / 2.0;
                            (past(middle) ? after : before) = middle;
                        }
                        return after;
                    }
                    before = at;
                }
                return std::nullopt;
            }

            /// Where the neighbours of `from` end, going `onward` or back: the first place there
            /// that runs the limit or more from how it runs at `from`.  None if none does.
            [[nodiscard]] std::optional<Place> walkFrom(const Place& from, bool onward) const {
                const Vector2d base = wayAlong(_sides[from.side].edge, from.at);
                const std::size_t count = _sides.size();
                for (std::size_t step = 0; step <= count; ++step) {
                    const std::size_t k = onward ? (from.side + step) % count : (from.side + count - step % count) % count;
                    const double enter = step == 0 ? from.at : onward ? 0.0 : 1.0;
                    const double leave = step == count ? from.at : onward ? 1.0 : 0.0;
                    const double entered = turnBetween(base, wayAlong(_sides[k].edge, enter));
                    if (std::abs(entered) >= _limit) {
                        return Place{k, enter};
                    }
                    if (const auto past = turningPast(_sides[k], enter, leave, entered)) {
                        return Place{k, *past};
                    }
                }
                return std::nullopt;
            }

            [[nodiscard]] std::optional<Place> neighboursEnd(const Place& from, bool onward) const {
                const Side& side = _sides[from.side];
                return side.curved ? walkFrom(from, onward) : onward ? side.onward : side.back;
            }

            /// How far on round from `from` the place `to` is, to compare with others.
            [[nodiscard]] std::pair<std::size_t, double> onwardTo(const Place& from, const Place& to) const {
                const std::size_t steps = (to.side + _sides.size() - from.side) % _sides.size();
                return {steps == 0 && to.at < from.at ? _sides.size() : steps, to.at};
            }

            /// How far back round from `from` the place `to` is, to compare with others.
            [[nodiscard]] std::pair<std::size_t, double> backTo(const Place& from, const Place& to) const {
                const std::size_t steps = (from.side + _sides.size() - to.side) % _sides.size();
                return {steps == 0 && to.at > from.at ? _sides.size() : steps, -to.at};
            }

            /// Whether `other` is no neighbour of `from`.  The place they end is none, wherever
            /// rounding puts it, so that the two places either way round say the same of it.
            [[nodiscard]] bool beyond(const Place& from, const Place& other) const {
                const auto onward = neighboursEnd(from, true);
                const auto back = neighboursEnd(from, false);
                return onward && back && onwardTo(from, other) >= onwardTo(from, {onward->side, onward->at - samePlace}) && backTo(from, other) >= backTo(from, {back->side, back->at + samePlace});
            }

            /// Whether the boundary all the way from the start of side `i` on to the end of side
            /// `j` stays within the limit of itself, so that each place on one is a neighbour of
            /// each on the other.
            [[nodiscard]] bool together(std::size_t i, std::size_t j) const {
                double turned = 0.0;
                double least = 0.0;
                double most = 0.0;
                for (std::size_t k = i;; k = (k + 1) % _sides.size()) {
                    least = std::min(least, turned + _sides[k].least);
                    most = std::max(most, turned + _sides[k].most);
                    if (most - least >= _limit) {
                        return false;
                    }
                    if (k == j) {
                        return true;
                    }
                    turned += _sides[k].total + _sides[k].corner;
                }
            }

            /// The place between `from` and `to` along `side` nearest `point`.
            [[nodiscard]] static OnSide nearestOn(const Side& side, double from, double to, const Point2d& point) {
                const auto apart = [&](double at) { return (BRep2d::pointAlong(side.edge, at) - point).magnitude(); };
                OnSide out{from, apart(from)};
                const auto consider = [&](double at) {
                    if (const double distance = apart(at); distance < out.distance) {
                        out = {at, distance};
                    }
                };
                consider(to);
                if (const auto* line = qicad::getIf<geo::Line2d>(&side.edge)) {
                    const Vector2d along = line->end - line->start;
                    const Vector2d off = point - line->start;
                    consider(std::clamp((off.x() * along.x() + off.y() * along.y()) / (along.x() * along.x() + along.y() * along.y()), from, to));
                } else if (const auto* arc = qicad::getIf<geo::Arc2d>(&side.edge)) {
                    const double whole = 2.0 * std::numbers::pi;
                    const double round = std::atan2(point.y() - arc->center.y(), point.x() - arc->center.x()) - arc->start.radians();
                    const double swept = std::abs(arc->sweep.radians());
                    const double way = arc->sweep.radians() < 0.0 ? -round : round;
                    if (const double at = (way - whole * std::floor(way / whole)) / swept; at >= from && at <= to) {
                        consider(at);
                    }
                } else if (to > from) {
                    consider(from + (to - from) * BRep2d::placeNearest(BRep2d::part(side.edge, from, to), point));
                }
                return out;
            }

            /// Whether nowhere just along either side from these two places do they come nearer.
            /// Where an end of one comes nearest the other, or the line between them is square to
            /// both across a curve's far side, they may yet.
            [[nodiscard]] bool settled(const Place& a, const Point2d& onA, const Place& b, const Point2d& onB, double distance) const {
                const auto nearer = [&](const Place& place, const Point2d& other) {
                    return std::ranges::any_of(std::array{-nudge, nudge}, [&](double step) {
                        const Point2d moved = BRep2d::pointAlong(_sides[place.side].edge, std::clamp(place.at + step, 0.0, 1.0));
                        return (moved - other).magnitude() < distance - equallyNear;
                    });
                };
                return !nearer(a, onB) && !nearer(b, onA);
            }

            /// Keeps two places, if either is not the other's neighbour: each two once, from
            /// whichever has the other for no neighbour, and of those the one first round.
            void add(const Place& a, const Point2d& onA, const Place& b, const Point2d& onB, double distance) {
                const bool fromA = beyond(a, b);
                const bool fromB = beyond(b, a);
                if (fromA && (!fromB || a.side < b.side || (a.side == b.side && a.at <= b.at))) {
                    _found[a.side].push_back({a, b, {onA, onB, distance}});
                } else if (fromB) {
                    _found[b.side].push_back({b, a, {onB, onA, distance}});
                }
            }

            /// Keeps what an approach of sides `i` and `j`, perhaps one, says of where they come close.
            void addApproach(std::size_t i, std::size_t j, const BRep2d::Approach& approach) {
                if (approach.distance >= _tested - arithmeticNoise) {
                    return;
                }
                const Place a{i, nearestOn(_sides[i], 0.0, 1.0, approach.here).at};
                const Place b{j, nearestOn(_sides[j], 0.0, 1.0, approach.there).at};
                if ((!_sides[i].curved && !_sides[j].curved) || settled(a, approach.here, b, approach.there, approach.distance)) {
                    add(a, approach.here, b, approach.there, approach.distance);
                }
            }

            /// Looks at where each two sides near each other come closest.
            void compareSides() {
                std::vector<geo::Box2d> boxes;
                boxes.reserve(_sides.size());
                for (const Side& side : _sides) {
                    boxes.push_back(side.body.box);
                }
                const geo::BoxTree<2, double> tree(boxes);
                const Vector2d margin{_tested, _tested};
                for (std::size_t i = 0; i < _sides.size(); ++i) {
                    const BRep2d::Measure measure(_sides[i].body.shape);
                    (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                        if (j > i && !together(i, j) && !together(j, i)) {
                            measure.forEachApproach(_sides[j].body.shape, _tested, [&](const BRep2d::Approach& approach) { addApproach(i, j, approach); });
                        }
                        return false;
                    });
                }
            }

            /// Looks at where side `k` comes close to itself, cut where it has turned far enough
            /// for its parts to face each other.  An arc curves alike all along, so has no such
            /// place: only where its neighbours end.
            void compareAlong(std::size_t k) {
                const Side& side = _sides[k];
                if (side.turned.empty() || side.most - side.least < _limit) {
                    return;
                }
                std::vector<LayerItem> parts;
                std::size_t begun = 0;
                const auto cut = [&](std::size_t at) {
                    BRep2d alone;
                    alone.loops.push_back({{BRep2d::part(side.edge, static_cast<double>(begun) / turningSteps, static_cast<double>(at) / turningSteps)}});
                    parts.push_back(holeItem(std::move(alone)));
                    begun = at;
                };
                for (std::size_t at = 1; at < turningSteps; ++at) {
                    if (std::abs(side.turned[at] - side.turned[begun]) >= _limit / 2.0) {
                        cut(at);
                    }
                }
                cut(turningSteps);
                for (std::size_t a = 0; a < parts.size(); ++a) {
                    const BRep2d::Measure measure(parts[a].shape);
                    for (std::size_t b = a + 1; b < parts.size(); ++b) {
                        if (gapBetween(parts[a].box, parts[b].box) <= _tested) {
                            measure.forEachApproach(parts[b].shape, _tested, [&](const BRep2d::Approach& approach) { addApproach(k, k, approach); });
                        }
                    }
                }
            }

            /// The nearest to `from` of the sides its neighbours end on, from where they end, if
            /// it is within `within`.
            [[nodiscard]] std::optional<Found> nearestBeyond(const Place& from, double within) const {
                const auto onward = neighboursEnd(from, true);
                const auto back = neighboursEnd(from, false);
                // Where they have passed each other, nothing is beyond both.
                if (!onward || !back || onwardTo(from, *back) < onwardTo(from, *onward)) {
                    return std::nullopt;
                }
                const Point2d point = BRep2d::pointAlong(_sides[from.side].edge, from.at);
                std::optional<Found> out;
                const auto look = [&](std::size_t k, double start, double end) {
                    const Side& side = _sides[k];
                    if (gapBetween(side.body.box, geo::Box2d{point, point}) <= within) {
                        const OnSide on = nearestOn(side, start, end, point);
                        if (!out || on.distance < out->nearest.distance) {
                            out = Found{from, {k, on.at}, {point, BRep2d::pointAlong(side.edge, on.at), on.distance}};
                        }
                    }
                };
                const bool oneSide = onward->side == back->side && onward->at <= back->at;
                look(onward->side, onward->at, oneSide ? back->at : 1.0);
                if (!oneSide) {
                    look(back->side, 0.0, back->at);
                }
                return out;
            }

            /// Looks along side `k` for where it comes nearest where its neighbours end.  Between
            /// two lines those end at a corner, which comparing the sides has looked at.
            void lookWhereNeighboursEnd(std::size_t k) {
                const Side& side = _sides[k];
                const auto curves = [&](const std::optional<Place>& place) { return place && _sides[place->side].curved; };
                if (!side.curved && !curves(side.onward) && !curves(side.back)) {
                    return;
                }
                const auto* arc = qicad::getIf<geo::Arc2d>(&side.edge);
                const std::size_t steps = arc ? static_cast<std::size_t>(std::ceil(std::abs(arc->sweep.radians()) / arcStep)) : side.curved ? turningSteps : 1;
                const auto placeAt = [&](std::size_t step) { return static_cast<double>(step) / static_cast<double>(steps); };
                // Nothing can come nearer between two steps than the length of a step would let it.
                double stride = 0.0;
                for (std::size_t step = 0; step < steps; ++step) {
                    stride = std::max(stride, (BRep2d::pointAlong(side.edge, placeAt(step + 1)) - BRep2d::pointAlong(side.edge, placeAt(step))).magnitude());
                }
                const double within = _tested + 2.0 * stride;
                std::vector<std::optional<Found>> seen(steps + 1);
                for (std::size_t step = 0; step <= steps; ++step) {
                    seen[step] = nearestBeyond({k, placeAt(step)}, within);
                }
                const auto gapAt = [&](std::size_t step) { return seen[step] ? seen[step]->nearest.distance : std::numeric_limits<double>::infinity(); };
                for (std::size_t step = 0; step <= steps; ++step) {
                    // The first of those as near as each other, and no nearer than the next.
                    if (gapAt(step) > within || (step > 0 && gapAt(step - 1) <= gapAt(step) + equallyNear) || (step < steps && gapAt(step + 1) < gapAt(step) - equallyNear)) {
                        continue;
                    }
                    Found best = *seen[step];
                    const auto apart = [&](double at) {
                        const auto here = nearestBeyond({k, at}, within);
                        if (here && here->nearest.distance < best.nearest.distance) {
                            best = *here;
                        }
                        return here ? here->nearest.distance : std::numeric_limits<double>::infinity();
                    };
                    // Steps are short enough, ten degrees of an arc, that between the two
                    // either side of a nearest step the gap only falls then rises, so a ternary
                    // search finds its least.
                    double low = placeAt(step == 0 ? 0 : step - 1);
                    double high = placeAt(std::min(step + 1, steps));
                    for (int n = 0; n < 60 && high - low > std::numeric_limits<double>::epsilon(); ++n) {
                        const double left = low + (high - low) / 3.0;
                        const double right = high - (high - low) / 3.0;
                        if (apart(left) < apart(right)) {
                            high = right;
                        } else {
                            low = left;
                        }
                    }
                    if (best.nearest.distance < _tested - arithmeticNoise) {
                        add(best.here, best.nearest.first, best.there, best.nearest.second, best.nearest.distance);
                    }
                }
            }

            /// Whether what is found at two places along a curve is one narrow place: as near as
            /// each other, facing one side, and as near between them as between what they face.
            [[nodiscard]] bool sameNarrowPlace(const Found& a, const Found& b) const {
                if (a.there.side != b.there.side || std::abs(a.nearest.distance - b.nearest.distance) > equallyNear) {
                    return false;
                }
                const Point2d between = BRep2d::pointAlong(_sides[a.here.side].edge, (a.here.at + b.here.at) / 2.0);
                const auto [low, high] = std::minmax(a.there.at, b.there.at);
                return nearestOn(_sides[a.there.side], low, high, between).distance <= a.nearest.distance + equallyNear;
            }

            double _tested;
            /// In radians.
            double _limit;
            std::vector<Side> _sides;
            /// By side: what has been found from there.
            std::vector<std::vector<Found>> _found;
        };


    }  // namespace

    /// What the checks hold while they run.
    struct PhysicalChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        /// By position in the stack: what to compare there, and the bodies of its tables.
        std::vector<std::vector<Pair>> onCopper;
        std::vector<KeptWork> onCopperWork;
        std::vector<LayerCopper> tables;
        /// By position in the stack: the zones with a fill there.
        std::vector<std::vector<board::ItemReference>> zones;
        std::vector<KeptWork> zoneWork;
        std::vector<OtherLayer> otherLayers;
        std::vector<KeptWork> otherWork;
        std::vector<Error> warnings;

        /// What is on a layer of the item at `reference`.
        [[nodiscard]] const LayerItem* bodyOf(const board::ItemReference& reference, const LayerCopper& bodies, const LayerCopper& copper) const {
            if (const auto found = bodies.find(reference); found != bodies.end()) {
                return &found->second;
            }
            if (tableAt(inputs.board, reference)) {
                return nullptr;
            }
            const auto on = copper.find(reference);
            return on == copper.end() ? nullptr : &on->second;
        }

        void compare(const Pair& pair, const std::string& layer, const LayerCopper& bodies, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const LayerItem* a = bodyOf(pair.a, bodies, copper);
            const LayerItem* b = bodyOf(pair.b, bodies, copper);
            if (!a || !b) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::PhysicalClearance, pair.a, pair.b, layer);
            // A bound of nothing or less passes whatever it is measured against.
            if (!bounds.min || bounds.min->value <= 0.0) {
                return;
            }
            const Requirement requirement = requirementOf(*bounds.min);
            if (const double gap = gapBetween(a->box, b->box); gap > 0.0 && gap >= requirement.value) {
                return;
            }
            // The marker's order: UUIDs ascending, or failing that, as on the board.
            Participant first{pair.a, uuidOf(inputs.board, pair.a), {}};
            Participant second{pair.b, uuidOf(inputs.board, pair.b), {}};
            const LayerItem* firstItem = a;
            const LayerItem* secondItem = b;
            if (std::tie(first.uuid, first.reference) > std::tie(second.uuid, second.reference)) {
                std::swap(first, second);
                std::swap(firstItem, secondItem);
            }
            const std::optional<Separation> apart = separationOf(*firstItem, *secondItem, requirement.value);
            // Exactly its distance passes, with no epsilon, and no less.
            if (!apart || apart->distance >= quantized(requirement.value) - arithmeticNoise) {
                return;
            }
            first.point = apart->first;
            second.point = apart->second;
            first.part = partAt(inputs, layer, first.reference, first.point);
            second.part = partAt(inputs, layer, second.reference, second.point);
            const Reporting reporting = reportingOf(inputs, Check::PhysicalClearance, requirement.severity);
            drc::Violation violation = pairViolation(inputs.board, Check::PhysicalClearance, reporting.severity, first, second, apart->first, layer);
            if (apart->contact) {
                violation.locations = {drc::Location{std::nullopt, apart->first, layer, apart->overlap}};
            }
            violation.measurement = drc::Measurement{apart->distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Adds a violation of `zone` alone, a gap in its fill on `layer` being `nearest`.
        void foundWithin(const board::ItemReference& zone, const Requirement& requirement, const Nearest& nearest, const std::string& layer, std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::PhysicalClearance, requirement.severity);
            drc::Violation violation = itemViolation(inputs.board, Check::PhysicalClearance, reporting.severity, {zone, uuidOf(inputs.board, zone), nearest.first, partAt(inputs, layer, zone, nearest.first)});
            violation.locations = {{0, nearest.first, layer, std::nullopt}, {0, nearest.second, layer, std::nullopt}};
            violation.measurement = drc::Measurement{nearest.distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Looks within `zone`'s fill on `layer`, under the rule for the zone alone: each outer
        /// outline against the later ones, and across each hole.  An outer outline is not
        /// compared with itself, as what is close there is more likely to be a neck of copper.
        void compareWithin(const board::ItemReference& zone, const std::string& layer, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const auto on = copper.find(zone);
            if (on == copper.end()) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::PhysicalClearance, zone, layer);
            if (!bounds.min || bounds.min->value <= inputs.rules.clearanceEpsilon) {
                return;
            }
            const Requirement requirement = requirementOf(*bounds.min);
            const double required = quantized(requirement.value);
            const double tested = required - inputs.rules.clearanceEpsilon;
            // Outer loops turn the way the whole does, whatever flipped it.
            const BRep2d& shape = on->second.shape;
            const bool forward = shape.signedArea() >= 0.0;
            std::vector<LayerItem> outers;
            std::vector<geo::Box2d> boxes;
            for (const auto& loop : shape.loops) {
                if ((loop.signedArea() >= 0.0) == forward) {
                    outers.push_back(holeItem(BRep2d{{loop}}));
                    boxes.push_back(outers.back().box);
                } else {
                    for (const Nearest& gap : HoleBoundary(loop, tested, 180.0 - inputs.rules.sliverAngleTolerance).gaps(2.0 * required)) {
                        foundWithin(zone, requirement, gap, layer, found);
                    }
                }
            }
            if (outers.size() < 2) {
                return;
            }
            const geo::BoxTree<2, double> tree(boxes);
            const Vector2d margin{tested, tested};
            for (std::size_t i = 0; i < outers.size(); ++i) {
                (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                    if (j > i) {
                        const std::optional<Nearest> nearest = nearestBetween(outers[i], outers[j], tested);
                        if (nearest && nearest->distance < tested - arithmeticNoise) {
                            foundWithin(zone, requirement, *nearest, layer, found);
                        }
                    }
                    return false;
                });
            }
        }
    };

    bool PhysicalChecks::covers(Check check) noexcept {
        return check == Check::PhysicalClearance;
    }

    PhysicalChecks::PhysicalChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        data.onCopper.resize(stack.size());
        data.tables.resize(stack.size());
        data.zones.resize(stack.size());
        data.onCopperWork.resize(stack.size());
        data.zoneWork.resize(stack.size());
        const std::optional<double> largest = inputs.clearances.largestRuleValue(ConstraintType::PhysicalClearance);
        if (!inputs.rules.checks.contains(Check::PhysicalClearance) || !largest || *largest <= 0.0) {
            return;
        }
        const double reach = *largest;
        const board::SpatialIndex& index = inputs.index;
        const Vector2d margin{reach, reach};
        for (std::size_t l = 0; l < stack.size(); ++l) {
            data.tables[l] = tableBodiesOn(inputs, stack[l], data.warnings);
        }

        // What on `layer` that `faces` takes to compare, a table by its parts among `bodies`, and
        // a cell not with its own table, though with another cell of it.
        const auto pairsOn = [&](const std::string& layer, const LayerCopper& bodies, const auto& faces, std::vector<Pair>& pairs) {
            const auto takesPart = [&](const board::SpatialIndex::Entry& entry) {
                return faces(copperKind(board, entry.reference)) && !tableAt(board, entry.reference);
            };
            index.forEachPair(layer, reach, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                if (takesPart(a) && takesPart(b)) {
                    pairs.push_back({a.reference, b.reference});
                }
            });
            for (auto a = bodies.begin(); a != bodies.end(); ++a) {
                for (const auto& entry : index.overlapping(layer, geo::Box2d{a->second.box.start - margin, a->second.box.end + margin})) {
                    if (takesPart(entry)) {
                        pairs.push_back({a->first, entry.reference});
                    }
                }
                for (auto b = std::next(a); b != bodies.end(); ++b) {
                    if (!cellOfTable(a->first, b->first) && gapBetween(a->second.box, b->second.box) <= reach) {
                        pairs.push_back({a->first, b->first});
                    }
                }
            }
        };

        // On copper, all it holds, compared with each other and with the zones' fills, and
        // those by where the fill is.  Two zones are not compared.
        threadPool().forEach(stack.size(), [&](std::size_t l) {
            auto& pairs = data.onCopper[l];
            const auto faces = [](CopperKind kind) { return kind != CopperKind::None && kind != CopperKind::Zone; };
            pairsOn(stack[l], data.tables[l], faces, pairs);
            for (const FilledZone& zone : filledZonesOn(inputs, stack[l])) {
                data.zones[l].push_back(zone.reference);
                for (const auto& entry : index.overlapping(stack[l], geo::Box2d{zone.box.start - margin, zone.box.end + margin})) {
                    if (faces(copperKind(board, entry.reference)) && !tableAt(board, entry.reference)) {
                        pairs.push_back({zone.reference, entry.reference});
                    }
                }
                for (const auto& [reference, body] : data.tables[l]) {
                    if (gapBetween(zone.box, body.box) <= reach) {
                        pairs.push_back({zone.reference, reference});
                    }
                }
            }
            data.onCopperWork[l] = KeptWork(inputs, RuleWork::Physical, stack[l], pairs.size(), [&pairs](std::size_t k) { return WorkKey{pairs[k].a, pairs[k].b}; });
            // One twice, which stands only if none of its fill there has changed.
            data.zoneWork[l] = KeptWork(inputs, RuleWork::PhysicalWithin, stack[l], data.zones[l].size(), [&zones = data.zones[l]](std::size_t k) { return WorkKey{zones[k], zones[k]}; });
        });

        // Elsewhere, only what is placed on the layer: a pad's aperture and a zone are no
        // material there.
        for (const auto& layer : board.layers()) {
            if (!physicalLayer(layer.name)) {
                continue;
            }
            OtherLayer other{layer.name, tableBodiesOn(inputs, layer.name, data.warnings), {}};
            pairsOn(layer.name, other.tables, [](CopperKind kind) { return kind == CopperKind::Graphic || kind == CopperKind::Text; }, other.pairs);
            data.otherLayers.push_back(std::move(other));
        }
        for (const auto& other : data.otherLayers) {
            data.otherWork.emplace_back(inputs, RuleWork::PhysicalOther, other.name, other.pairs.size(), [&pairs = other.pairs](std::size_t k) { return WorkKey{pairs[k].a, pairs[k].b}; });
        }
    }

    PhysicalChecks::~PhysicalChecks() = default;

    std::size_t PhysicalChecks::total() const noexcept {
        std::size_t out = 0;
        for (const auto& pairs : _data->onCopper) {
            out += pairs.size();
        }
        for (const auto& zones : _data->zones) {
            out += zones.size();
        }
        for (const auto& other : _data->otherLayers) {
            out += other.pairs.size();
        }
        return out;
    }

    std::vector<std::size_t> PhysicalChecks::itemsOn(std::size_t layer) const {
        std::vector<std::size_t> out;
        out.reserve(_data->onCopper[layer].size() * 2 + _data->zones[layer].size());
        for (std::size_t k = 0; k < _data->onCopper[layer].size(); ++k) {
            if (!_data->onCopperWork[layer].stands(k)) {
                out.push_back(_data->onCopper[layer][k].a.item);
                out.push_back(_data->onCopper[layer][k].b.item);
            }
        }
        for (std::size_t k = 0; k < _data->zones[layer].size(); ++k) {
            if (!_data->zoneWork[layer].stands(k)) {
                out.push_back(_data->zones[layer][k].item);
            }
        }
        return out;
    }

    bool PhysicalChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        const auto& pairs = data.onCopper[layer];
        const auto& zones = data.zones[layer];
        return inBatches(
                   data.inputs, report, data.onCopperWork[layer],
                   [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(pairs[k], data.stack[layer], data.tables[layer], copper, found); }, advanced) &&
               inBatches(
                   data.inputs, report, data.zoneWork[layer], [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareWithin(zones[k], data.stack[layer], copper, found); }, advanced);
    }

    bool PhysicalChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        for (std::size_t o = 0; o < data.otherLayers.size(); ++o) {
            const OtherLayer& other = data.otherLayers[o];
            KeptWork& work = data.otherWork[o];
            if (other.pairs.empty()) {
                continue;
            }
            if (stopped(data.inputs)) {
                return false;
            }
            std::vector<std::size_t> items;
            items.reserve(other.pairs.size() * 2);
            for (std::size_t k = 0; k < other.pairs.size(); ++k) {
                if (!work.stands(k)) {
                    items.push_back(other.pairs[k].a.item);
                    items.push_back(other.pairs[k].b.item);
                }
            }
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            const LayerCopper shapes = copperOn(data.inputs, other.name, items, report.warnings);
            if (!inBatches(
                    data.inputs, report, work,
                    [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(other.pairs[k], other.name, other.tables, shapes, found); }, advanced)) {
                return false;
            }
        }
        return true;
    }

}  // namespace qicad::detail
