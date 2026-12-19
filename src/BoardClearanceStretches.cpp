/// @file
/// Clearances along runs of track, joined into one violation for each continuous stretch along
/// which a run is too close to the same thing (drc::ClearanceStretches).  *This library's own way
/// of reporting them: KiCad reports one per pair of items it happens to test.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad {

    using geo::BRep2d;
    using detail::CopperKind;
    using detail::DrcInputs;
    using detail::LayerCopper;
    using detail::LayerItem;

    namespace {

        /// Lengths along a run closer than this are the same place.
        constexpr double samePlace = 1e-7;

        /// A track or routed arc on the layer: its centre line, exact, in board coordinates.
        struct Track {
            board::ItemReference reference;
            BRep2d::Edge centreLine;
            double length = 0.0;
            double halfWidth = 0.0;
            std::string net;
        };

        /// The box round `edge`, its corners in order.
        geo::Box2d boxOf(const BRep2d::Edge& edge) {
            BRep2d shape;
            shape.loops.push_back({{edge}});
            const geo::Box2d box = shape.boundingBox();
            return {box.min(), box.max()};
        }

        /// The smallest box round `a` and `b`.
        geo::Box2d unitedBox(const std::optional<geo::Box2d>& a, const geo::Box2d& b) {
            if (!a) {
                return b;
            }
            return {Point2d{std::min(a->min().x(), b.min().x()), std::min(a->min().y(), b.min().y())},
                    Point2d{std::max(a->max().x(), b.max().x()), std::max(a->max().y(), b.max().y())}};
        }

        double lengthOf(const BRep2d::Edge& edge) {
            if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                return line->length();
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                return arc->length();
            }
            return 0.0;
        }

        std::optional<Track> trackOf(const Board& board, std::size_t index, const std::string& layer) {
            const board::Item& item = board.items()[index];
            const auto placed = [&](BRep2d::Edge edge, const auto& track) -> std::optional<Track> {
                if (track.layer() != layer) {
                    return std::nullopt;
                }
                BRep2d line;
                line.loops.push_back({{std::move(edge)}});
                line = detail::placedShape(std::move(line), track.position().matrix());
                Track out{{index, std::nullopt}, line.loops.front().edges.front(), 0.0, std::max(track.width.value_or(0.0), 0.0) / 2, detail::netOf(board, {index, std::nullopt})};
                out.length = lengthOf(out.centreLine);
                return out;
            };
            if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                return placed(geo::Line2d{Point2d{}, Point2d{segment->end}}, *segment);
            }
            if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                return placed(arc->arc, *arc);
            }
            return std::nullopt;
        }

        /// One track of a run, and where it is along it.
        struct Member {
            std::size_t track = 0;  ///< Index into Runs::_tracks.
            bool reversed = false;  ///< Whether the run passes along it from its end to its start.
            double offset = 0.0;    ///< How far along the run it starts.
        };

        /// The runs of track on a layer: tracks and routed arcs of one net joined end to end, two
        /// at a joint, with no via or pad on it.
        class Runs {
        public:
            Runs(const DrcInputs& inputs, const std::string& layer) {
                const Board& board = inputs.board;
                for (std::size_t i = 0; i < board.items().size(); ++i) {
                    if (auto track = trackOf(board, i, layer); track && !track->net.empty()) {
                        _byReference.emplace(track->reference, _tracks.size());
                        _tracks.push_back(std::move(*track));
                    }
                }
                // Each end of each track, by where it is on the board's grid and its net.
                using Key = std::tuple<std::string, std::int64_t, std::int64_t>;
                std::map<Key, std::vector<std::pair<std::size_t, bool>>> ends;
                const auto keyOf = [&](std::size_t t, bool end) {
                    const Point2d at = endPoint(t, end);
                    return Key{_tracks[t].net, detail::onGrid(at.x()), detail::onGrid(at.y())};
                };
                for (std::size_t t = 0; t < _tracks.size(); ++t) {
                    for (const bool end : {false, true}) {
                        ends[keyOf(t, end)].emplace_back(t, end);
                    }
                }
                // A joint of two, but not where a via or pad is.
                std::vector<std::pair<Point2d, std::pair<std::pair<std::size_t, bool>, std::pair<std::size_t, bool>>>> joints;
                std::vector<std::size_t> lands;
                for (const auto& [key, at] : ends) {
                    if (at.size() != 2 || at[0].first == at[1].first) {
                        continue;
                    }
                    const Point2d point = endPoint(at[0].first, at[0].second);
                    for (const auto& entry : inputs.index.overlapping(layer, geo::Box2d{point - Vector2d{detail::nanometre, detail::nanometre}, point + Vector2d{detail::nanometre, detail::nanometre}})) {
                        if (detail::copperKind(board, entry.reference) == detail::CopperKind::Land) {
                            lands.push_back(entry.reference.item);
                        }
                    }
                    joints.push_back({point, {at[0], at[1]}});
                }
                std::ranges::sort(lands);
                lands.erase(std::ranges::unique(lands).begin(), lands.end());
                std::vector<Error> ignored;
                const LayerCopper landCopper = lands.empty() ? LayerCopper{} : detail::copperOn(inputs, layer, lands, ignored);
                _next.assign(_tracks.size(), {std::nullopt, std::nullopt});
                for (const auto& [point, pair] : joints) {
                    // Over a via's or pad's hole too, where tracks meet at its centre.
                    const bool onLand = std::ranges::any_of(landCopper, [&](const auto& entry) {
                        if (entry.second.kind != CopperKind::Land) {
                            return false;
                        }
                        const BRep2d solid = detail::solidLand(entry.second.shape);
                        return solid.windingAt(point) != 0 || solid.distanceTo(point) <= detail::nanometre;
                    });
                    if (onLand) {
                        continue;
                    }
                    const auto& [a, b] = pair;
                    _next[a.first][a.second ? 1 : 0] = b;
                    _next[b.first][b.second ? 1 : 0] = a;
                }
                link();
            }

            [[nodiscard]] const Track& track(std::size_t t) const { return _tracks[t]; }

            /// The run and member a track or routed arc is, if it is one on the layer.
            [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> find(const board::ItemReference& reference) const {
                const auto found = _byReference.find(reference);
                if (found == _byReference.end()) {
                    return std::nullopt;
                }
                return _place[found->second];
            }

            [[nodiscard]] const std::vector<Member>& run(std::size_t r) const { return _runs[r]; }

            /// Where along its run a place `s` along a member's centre line is.
            [[nodiscard]] double along(const Member& member, double s) const {
                const double length = _tracks[member.track].length;
                return member.offset + (member.reversed ? 1.0 - s : s) * length;
            }

        private:
            [[nodiscard]] Point2d endPoint(std::size_t t, bool end) const {
                const BRep2d::Edge& edge = _tracks[t].centreLine;
                return end ? BRep2d::endPoint(edge) : BRep2d::startPoint(edge);
            }

            /// Orders each run from one end, or anywhere round a loop.
            void link() {
                _place.assign(_tracks.size(), {0, 0});
                std::vector<bool> placed(_tracks.size(), false);
                for (std::size_t first = 0; first < _tracks.size(); ++first) {
                    if (placed[first]) {
                        continue;
                    }
                    // Back to an end of the run, or round to where this began.
                    std::size_t at = first;
                    bool back = false;  // The end of `at` that leads back.
                    for (std::size_t steps = 0; steps < _tracks.size(); ++steps) {
                        const auto previous = _next[at][back ? 1 : 0];
                        if (!previous || previous->first == first) {
                            break;
                        }
                        at = previous->first;
                        back = !previous->second;
                    }
                    std::vector<Member> run;
                    double offset = 0.0;
                    bool reversed = back;
                    while (!placed[at]) {
                        placed[at] = true;
                        _place[at] = {_runs.size(), run.size()};
                        run.push_back({at, reversed, offset});
                        offset += _tracks[at].length;
                        const auto next = _next[at][reversed ? 0 : 1];
                        if (!next) {
                            break;
                        }
                        at = next->first;
                        reversed = next->second;
                    }
                    _runs.push_back(std::move(run));
                }
            }

            std::vector<Track> _tracks;
            std::map<board::ItemReference, std::size_t> _byReference;
            /// For each track, what joins it at its start and at its end: a track and which of its ends.
            std::vector<std::array<std::optional<std::pair<std::size_t, bool>>, 2>> _next;
            std::vector<std::vector<Member>> _runs;
            std::vector<std::pair<std::size_t, std::size_t>> _place;
        };

        /// What a side of a clearance is: a run of track, or an item that is not track.
        using Side = std::variant<std::size_t, board::ItemReference>;

        /// A stretch along a run, from `from` to `to`.
        struct Interval {
            double from = 0.0;
            double to = 0.0;
        };

        /// A clearance of one pair, and what it is found to cover.
        struct Pair {
            std::size_t violation = 0;
            /// Its items by side: which of the violation's items is on each side.
            std::array<std::size_t, 2> itemOf{};
            /// For a side that is a run, the stretches near the other side's item, along the run.
            std::array<std::vector<Interval>, 2> covers;
        };

        /// Pairs of stretches joined into one violation.
        struct Group {
            std::array<Side, 2> sides;
            std::vector<Pair> pairs;
        };

        /// Joins the stretches along which the same two sides are too close.
        class Joiner {
        public:
            Joiner(const DrcInputs& inputs, const LayerCopper& copper, const Runs& runs, const std::vector<drc::Violation>& found)
            : _inputs(inputs), _copper(copper), _runs(runs), _found(found) {}

            /// The side an item of a clearance is on.
            [[nodiscard]] Side sideOf(const board::ItemReference& reference) const {
                const auto place = _runs.find(reference);
                return place ? Side{place->first} : Side{reference};
            }

            /// Which of the violation's items is on each side of `group`.
            [[nodiscard]] Pair pairOf(std::size_t index, const std::array<Side, 2>& sides) const {
                const drc::Violation& violation = _found[index];
                Pair out{index, {0, 1}, {}};
                if (sideOf(violation.items[0].reference) != sides[0]) {
                    out.itemOf = {1, 0};
                }
                return out;
            }

            /// Finds what each pair of `group` covers.
            void measure(Group& group) const {
                for (Pair& pair : group.pairs) {
                    const drc::Violation& violation = _found[pair.violation];
                    const double reach = tested(violation);
                    for (std::size_t s = 0; s < 2; ++s) {
                        const auto* run = std::get_if<std::size_t>(&group.sides[s]);
                        if (!run) {
                            continue;
                        }
                        const drc::ViolationItem& mine = violation.items[pair.itemOf[s]];
                        const drc::ViolationItem& theirs = violation.items[pair.itemOf[1 - s]];
                        const auto place = *_runs.find(mine.reference);
                        const Member& member = _runs.run(place.first)[place.second];
                        const Track& track = _runs.track(member.track);
                        const BRep2d near = nearShape(theirs.reference, reach + track.halfWidth, boxOf(track.centreLine));
                        for (const auto& [from, to] : near.stretchesInside(track.centreLine)) {
                            const double a = _runs.along(member, from);
                            const double b = _runs.along(member, to);
                            pair.covers[s].push_back({std::min(a, b), std::max(a, b)});
                        }
                        // Its closest approach is in it whatever the edges of `near` make of it.
                        for (const drc::Location& location : violation.locations) {
                            if (location.item == pair.itemOf[s]) {
                                const double at = _runs.along(member, placeOn(track.centreLine, location.point));
                                pair.covers[s].push_back({at, at});
                            }
                        }
                    }
                }
            }

            /// The violations `group` comes to: one for each set of its pairs whose stretches meet.
            [[nodiscard]] std::vector<drc::Violation> joined(const Group& group) const {
                // Each side's stretches, those meeting made one.
                std::array<std::vector<Interval>, 2> merged;
                for (std::size_t s = 0; s < 2; ++s) {
                    std::vector<Interval> all;
                    for (const Pair& pair : group.pairs) {
                        all.insert(all.end(), pair.covers[s].begin(), pair.covers[s].end());
                    }
                    std::ranges::sort(all, {}, &Interval::from);
                    for (const Interval& next : all) {
                        if (!merged[s].empty() && next.from <= merged[s].back().to + samePlace) {
                            merged[s].back().to = std::max(merged[s].back().to, next.to);
                        } else {
                            merged[s].push_back(next);
                        }
                    }
                }
                const auto indexOf = [&](std::size_t s, const Interval& interval) {
                    const auto found = std::ranges::upper_bound(merged[s], interval.from + samePlace, {}, &Interval::from);
                    return static_cast<std::size_t>(found - merged[s].begin()) - 1;
                };
                // The stretches of both sides that one pair covers are of one violation.
                const std::size_t count = merged[0].size() + merged[1].size();
                std::vector<std::size_t> parent(count);
                std::iota(parent.begin(), parent.end(), std::size_t{0});
                const auto root = [&](std::size_t n) {
                    while (parent[n] != n) {
                        n = parent[n] = parent[parent[n]];
                    }
                    return n;
                };
                std::vector<std::size_t> nodeOf(group.pairs.size());
                for (std::size_t p = 0; p < group.pairs.size(); ++p) {
                    std::optional<std::size_t> first;
                    for (std::size_t s = 0; s < 2; ++s) {
                        for (const Interval& interval : group.pairs[p].covers[s]) {
                            const std::size_t node = root((s == 0 ? 0 : merged[0].size()) + indexOf(s, interval));
                            if (!first) {
                                first = node;
                            } else if (node != root(*first)) {
                                parent[node] = root(*first);
                            }
                        }
                    }
                    nodeOf[p] = *first;
                }
                std::map<std::size_t, std::vector<std::size_t>> components;
                for (std::size_t p = 0; p < group.pairs.size(); ++p) {
                    components[root(nodeOf[p])].push_back(p);
                }
                std::vector<drc::Violation> out;
                for (const auto& [node, members] : components) {
                    std::array<std::vector<Interval>, 2> stretches;
                    for (std::size_t s = 0; s < 2; ++s) {
                        for (std::size_t i = 0; i < merged[s].size(); ++i) {
                            if (root((s == 0 ? 0 : merged[0].size()) + i) == node) {
                                stretches[s].push_back(merged[s][i]);
                            }
                        }
                    }
                    out.push_back(violationOf(group, members, stretches));
                }
                return out;
            }

        private:
            /// The distance short of which it is a violation.
            [[nodiscard]] double tested(const drc::Violation& violation) const {
                const double required = violation.measurement->required;
                return required > 0.0 ? required - _inputs.rules.clearanceEpsilon : 0.0;
            }

            /// The place along `edge` nearest `point`, from 0 to 1.
            [[nodiscard]] static double placeOn(const BRep2d::Edge& edge, const Point2d& point) {
                return std::clamp(BRep2d::placeNearest(edge, point), 0.0, 1.0);
            }

            /// The copper of the item at `reference` near `box`, all of it if it is small.
            [[nodiscard]] BRep2d copperNear(const board::ItemReference& reference, const geo::Box2d& box) const {
                const LayerItem& item = _copper.at(reference);
                if (box.contains(item.box.min()) && box.contains(item.box.max())) {
                    return item.shape;
                }
                return detail::shapeWithin(item, box).intersected(box.brep());
            }

            /// Where the centre line of `track` is within `within` of the copper of the item at
            /// `reference`, near `box`, where the centre line is.
            [[nodiscard]] BRep2d nearShape(const board::ItemReference& reference, double within, const geo::Box2d& box) const {
                if (const auto place = _runs.find(reference)) {
                    const Track& other = _runs.track(_runs.run(place->first)[place->second].track);
                    return BRep2d::stroke(other.centreLine, 2 * (within + other.halfWidth));
                }
                // Cut well clear of `box`, so the cut is never within reach.
                const double margin = 2 * within + 1.0;
                const geo::Box2d around{box.min() - Vector2d{margin, margin}, box.max() + Vector2d{margin, margin}};
                return copperNear(reference, around).expanded(within);
            }

            /// The pieces of run `r` from `interval.from` to `interval.to`, and the items they are of.
            [[nodiscard]] drc::TrackStretch stretchOf(std::size_t r, const Interval& interval, std::vector<drc::ViolationItem>& items) const {
                drc::TrackStretch out;
                for (const Member& member : _runs.run(r)) {
                    const Track& track = _runs.track(member.track);
                    const double start = member.offset;
                    const double end = member.offset + track.length;
                    const double from = std::max(interval.from, start);
                    const double to = std::min(interval.to, end);
                    const bool point = interval.to - interval.from <= samePlace;
                    if (to < from || (to - from <= samePlace && !(point && out.pieces.empty()))) {
                        continue;
                    }
                    const auto place = [&](double along) { return track.length > 0.0 ? (along - start) / track.length : 0.0; };
                    double s0 = place(from);
                    double s1 = place(to);
                    if (member.reversed) {
                        s0 = 1.0 - s0;
                        s1 = 1.0 - s1;
                    }
                    BRep2d::Edge piece = BRep2d::part(track.centreLine, std::min(s0, s1), std::max(s0, s1));
                    if (member.reversed) {
                        piece = BRep2d::reversed(piece);
                    }
                    out.pieces.push_back({itemIndex(track.reference, items), std::move(piece), track.halfWidth});
                }
                return out;
            }

            /// The index into `items` of the item at `reference`, added if it is not there.
            [[nodiscard]] std::size_t itemIndex(const board::ItemReference& reference, std::vector<drc::ViolationItem>& items) const {
                const auto found = std::ranges::find(items, reference, &drc::ViolationItem::reference);
                if (found != items.end()) {
                    return static_cast<std::size_t>(found - items.begin());
                }
                items.push_back({reference, detail::uuidOf(_inputs.board, reference), drc::WholeItem{}, detail::netOf(_inputs.board, reference)});
                return items.size() - 1;
            }

            /// One violation of `members`, pairs of `group`, along `stretches`: that of its closest
            /// approach, with every item along them.
            [[nodiscard]] drc::Violation violationOf(const Group& group, const std::vector<std::size_t>& members, const std::array<std::vector<Interval>, 2>& stretches) const {
                const auto closest = std::ranges::min(members, {}, [&](std::size_t p) {
                    const drc::Violation& violation = _found[group.pairs[p].violation];
                    return std::pair{violation.measurement->measured, group.pairs[p].violation};
                });
                const Pair& best = group.pairs[closest];
                drc::Violation out = _found[best.violation];
                out.principal = {0, 1};
                // An exclusion of any pair along it excludes the whole.
                for (std::size_t p : members) {
                    if (!out.exclusion && _found[group.pairs[p].violation].exclusion) {
                        out.exclusion = _found[group.pairs[p].violation].exclusion;
                    }
                }
                drc::ClearanceStretches detail;
                for (std::size_t item = 0; item < 2; ++item) {
                    // The side of the violation's item `item`.
                    const std::size_t s = best.itemOf[0] == item ? 0 : 1;
                    if (const auto* run = std::get_if<std::size_t>(&group.sides[s])) {
                        for (const Interval& interval : stretches[s]) {
                            detail.stretches[item].push_back(stretchOf(*run, interval, out.items));
                        }
                    }
                }
                for (std::size_t item = 0; item < 2; ++item) {
                    if (!detail.stretches[item].empty()) {
                        continue;
                    }
                    std::optional<geo::Box2d> box;
                    for (const drc::TrackStretch& stretch : detail.stretches[1 - item]) {
                        for (const drc::TrackPiece& piece : stretch.pieces) {
                            box = unitedBox(box, boxOf(piece.centreLine));
                        }
                    }
                    if (!box) {
                        continue;
                    }
                    const double margin = 2 * (out.measurement->required + 1.0);
                    detail.copper[item] = copperNear(out.items[item].reference, geo::Box2d{box->min() - Vector2d{margin, margin}, box->max() + Vector2d{margin, margin}});
                }
                // Every item of every pair, though some reach the stretch only at a point.
                for (std::size_t p : members) {
                    for (const drc::ViolationItem& item : _found[group.pairs[p].violation].items) {
                        if (std::ranges::find(out.items, item.reference, &drc::ViolationItem::reference) == out.items.end()) {
                            out.items.push_back(item);
                        }
                    }
                }
                out.detail = std::move(detail);
                return out;
            }

            const DrcInputs& _inputs;
            const LayerCopper& _copper;
            const Runs& _runs;
            const std::vector<drc::Violation>& _found;
        };

        /// Whether `violation` is a clearance short of contact between two items, which may be
        /// joined with others along a run of track.
        bool joinable(const drc::Violation& violation) {
            return violation.check == drc::Check::Clearance && violation.items.size() == 2 && violation.measurement && violation.measurement->measured > 0.0 &&
                   std::holds_alternative<drc::NoDetail>(violation.detail) &&
                   std::ranges::none_of(violation.locations, [](const drc::Location& location) { return location.region.has_value(); });
        }

    }  // namespace

    void detail::joinClearanceStretches(const DrcInputs& inputs, const std::string& layer, const LayerCopper& copper, std::vector<drc::Violation>& found) {
        std::vector<std::size_t> candidates;
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (joinable(found[i]) && std::ranges::any_of(found[i].items, [&](const drc::ViolationItem& item) {
                    return !item.reference.child && copperKind(inputs.board, item.reference) == CopperKind::Track;
                })) {
                candidates.push_back(i);
            }
        }
        if (candidates.empty()) {
            return;
        }
        const Runs runs(inputs, layer);
        const Joiner joiner(inputs, copper, runs, found);
        // By what is on each side and what is required of them.
        using Key = std::tuple<Side, Side, double, drc::RequirementSource, Severity>;
        std::map<Key, Group> groups;
        std::vector<bool> joined(found.size(), false);
        for (std::size_t i : candidates) {
            const drc::Violation& violation = found[i];
            std::array<Side, 2> sides{joiner.sideOf(violation.items[0].reference), joiner.sideOf(violation.items[1].reference)};
            if (!std::holds_alternative<std::size_t>(sides[0]) && !std::holds_alternative<std::size_t>(sides[1])) {
                continue;
            }
            if (sides[1] < sides[0]) {
                std::swap(sides[0], sides[1]);
            }
            Group& group = groups[Key{sides[0], sides[1], violation.measurement->required, violation.measurement->source, violation.severity}];
            group.sides = sides;
            group.pairs.push_back(joiner.pairOf(i, sides));
            joined[i] = true;
        }
        std::vector<drc::Violation> out;
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (!joined[i]) {
                out.push_back(std::move(found[i]));
            }
        }
        std::vector<drc::Violation> made;
        for (auto& [key, group] : groups) {
            joiner.measure(group);
            for (drc::Violation& violation : joiner.joined(group)) {
                made.push_back(std::move(violation));
            }
        }
        out.insert(out.end(), std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
        found = std::move(out);
    }

}  // namespace qicad
