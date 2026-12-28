/// @file
/// Which tracks make up each trace, and joining those that no one has said are one.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Layers.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/Traces.hpp"

namespace qicad::board {

    namespace {

        /// Calls `use` with the track `item` is, if it is one.
        template <typename ItemType, typename Use>
        bool withTrack(ItemType& item, const Use& use) {
            if (auto* segment = qicad::getIf<SegmentItem>(&item)) {
                use(*segment);
                return true;
            }
            if (auto* arc = qicad::getIf<TrackArcItem>(&item)) {
                use(*arc);
                return true;
            }
            return false;
        }

        bool meet(const Point2d& a, const Point2d& b) { return (a - b).magnitude() <= traceTolerance; }

        /// The two ends of `item`, a track: its start, then its end.
        std::array<Point2d, 2> endsOf(const Item& item) {
            std::array<Point2d, 2> out;
            withTrack(item, [&](const auto& track) { out = {track.startPoint(), track.endPoint()}; });
            return out;
        }

        /// Points, found by where they are.
        class Places {
        public:
            void add(const Point2d& at, std::size_t what) { _cells[cellOf(at)].emplace_back(at, what); }

            /// What is within the tolerance of `at`.
            [[nodiscard]] std::vector<std::size_t> near(const Point2d& at) const {
                std::vector<std::size_t> out;
                const auto [x, y] = cellOf(at);
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        const auto cell = _cells.find({x + dx, y + dy});
                        if (cell == _cells.end()) {
                            continue;
                        }
                        for (const auto& [point, what] : cell->second) {
                            if (meet(point, at)) {
                                out.push_back(what);
                            }
                        }
                    }
                }
                return out;
            }

        private:
            using Cell = std::pair<std::int64_t, std::int64_t>;
            static Cell cellOf(const Point2d& at) {
                return {static_cast<std::int64_t>(std::floor(at.x() / traceTolerance)), static_cast<std::int64_t>(std::floor(at.y() / traceTolerance))};
            }

            std::map<Cell, std::vector<std::pair<Point2d, std::size_t>>> _cells;
        };

        /// The pieces of `sorted`, tracks of one trace in order, in runs that meet from piece to piece.
        void addRuns(std::span<const Item> items, std::span<const std::size_t> sorted, std::vector<Trace>& out) {
            Trace run;
            Point2d end;
            for (std::size_t i = 0; i < sorted.size(); ++i) {
                const auto own = endsOf(items[sorted[i]]);
                bool reversed = false;
                if (!run.pieces.empty() && (meet(own[0], end) || meet(own[1], end))) {
                    reversed = !meet(own[0], end);
                } else {
                    if (!run.pieces.empty()) {
                        out.push_back(std::exchange(run, {}));
                    }
                    // Which way it runs is for the next to say.
                    if (i + 1 < sorted.size()) {
                        const auto next = endsOf(items[sorted[i + 1]]);
                        const auto touches = [&](const Point2d& point) { return meet(point, next[0]) || meet(point, next[1]); };
                        reversed = !touches(own[1]) && touches(own[0]);
                    }
                }
                run.pieces.push_back({sorted[i], reversed});
                end = own[reversed ? 0 : 1];
            }
            if (!run.pieces.empty()) {
                out.push_back(std::move(run));
            }
        }

    }  // namespace

    std::vector<Trace> traces(std::span<const Item> items) {
        std::vector<Trace> out;
        std::map<std::tuple<std::string, std::string, std::string>, std::vector<std::pair<double, std::size_t>>> groups;
        for (std::size_t index = 0; index < items.size(); ++index) {
            withTrack(items[index], [&](const auto& track) {
                if (!track.trace) {
                    out.push_back(Trace{{{index, false}}});
                    return;
                }
                groups[{track.trace->trace.str(), track.layer(), track.net ? track.net->name : std::string()}].emplace_back(track.trace->order, index);
            });
        }
        std::vector<std::size_t> sorted;
        for (auto& [key, pieces] : groups) {
            std::ranges::sort(pieces);
            sorted.clear();
            for (const auto& [order, index] : pieces) {
                sorted.push_back(index);
            }
            addRuns(items, sorted, out);
        }
        std::ranges::sort(out, {}, [](const Trace& trace) { return std::ranges::min(trace.pieces, {}, &TracePiece::item).item; });
        return out;
    }

    std::vector<TraceGroup> traceGroups(std::span<const Item> items, std::span<const Trace> traces) {
        // The groups that could be, and what their members are.
        std::vector<std::size_t> candidates;
        std::map<Uuid, std::size_t> candidateOf;
        for (std::size_t index = 0; index < items.size(); ++index) {
            const auto* group = qicad::getIf<GroupItem>(&items[index]);
            if (group && !group->viaArray && !group->members.empty()) {
                if (group->uuid) {
                    candidateOf.emplace(*group->uuid, candidates.size());
                }
                candidates.push_back(index);
            }
        }
        if (candidates.empty()) {
            return {};
        }

        struct Held {
            std::vector<std::size_t> traces, groups;
            bool isOther = false;
        };

        std::vector<Held> held(candidates.size());
        std::vector<std::optional<std::size_t>> parents(candidates.size());
        std::map<Uuid, std::size_t> traceOf;
        for (std::size_t i = 0; i < traces.size(); ++i) {
            for (const auto& piece : traces[i].pieces) {
                withTrack(items[piece.item], [&](const auto& track) {
                    if (track.uuid()) {
                        traceOf.emplace(*track.uuid(), i);
                    }
                });
            }
        }
        // Those of anything else but vias; one of nothing that is there is no matter.
        std::set<Uuid> others;
        for (const Item& item : items) {
            if (qicad::getIf<ViaItem>(&item) || qicad::getIf<SegmentItem>(&item) || qicad::getIf<TrackArcItem>(&item)) {
                continue;
            }
            qicad::visit(
                [&](const auto& held) {
                    std::optional<Uuid> uuid;
                    if constexpr (requires { uuid = held.uuid(); }) {
                        uuid = held.uuid();
                    } else if constexpr (requires { uuid = held.uuid; }) {
                        uuid = held.uuid;
                    } else if constexpr (requires { uuid = held.attributes.uuid; }) {
                        uuid = held.attributes.uuid;
                    }
                    if (uuid) {
                        others.insert(*uuid);
                    }
                },
                item);
        }
        std::map<Uuid, std::size_t> holderOf;
        for (std::size_t n = 0; n < candidates.size(); ++n) {
            for (const Uuid& member : qicad::getIf<GroupItem>(&items[candidates[n]])->members) {
                if (traceOf.contains(member)) {
                    holderOf.emplace(member, n);
                } else if (const auto group = candidateOf.find(member); group != candidateOf.end()) {
                    // None can be in itself, however far down.
                    bool isInside = false;
                    for (std::optional<std::size_t> at = n; at && !isInside; at = parents[*at]) {
                        isInside = *at == group->second;
                    }
                    if (!isInside && !parents[group->second]) {
                        parents[group->second] = n;
                        held[n].groups.push_back(group->second);
                    }
                } else if (others.contains(member)) {
                    held[n].isOther = true;
                }
            }
        }
        for (std::size_t i = 0; i < traces.size(); ++i) {
            for (const auto& piece : traces[i].pieces) {
                std::optional<std::size_t> holder;
                withTrack(items[piece.item], [&](const auto& track) {
                    const auto found = track.uuid() ? holderOf.find(*track.uuid()) : holderOf.end();
                    holder = found == holderOf.end() ? std::nullopt : std::optional(found->second);
                });
                if (holder) {
                    held[*holder].traces.push_back(i);
                    break;
                }
            }
        }
        // Each after those in it: what isn't one isn't there for the one that holds it.
        std::vector<char> isOne(candidates.size(), 0), isKnown(candidates.size(), 0);
        const auto find = [&](const auto& self, std::size_t n) -> void {
            if (isKnown[n]) {
                return;
            }
            isKnown[n] = 1;
            for (const std::size_t inner : held[n].groups) {
                self(self, inner);
            }
            std::vector<std::size_t> groups;
            bool hasOther = held[n].isOther;
            for (const std::size_t inner : held[n].groups) {
                if (isOne[inner]) {
                    groups.push_back(inner);
                } else if (!held[inner].isOther && held[inner].traces.size() + held[inner].groups.size() == 1) {
                    // One with only one left in it is no more than that.
                    held[n].traces.insert(held[n].traces.end(), held[inner].traces.begin(), held[inner].traces.end());
                    groups.insert(groups.end(), held[inner].groups.begin(), held[inner].groups.end());
                } else {
                    hasOther = true;
                }
            }
            held[n].groups = std::move(groups);
            held[n].isOther = hasOther;
            std::ranges::sort(held[n].traces);
            isOne[n] = held[n].traces.size() + held[n].groups.size() > 1 && (!hasOther || qicad::getIf<GroupItem>(&items[candidates[n]])->matching);
        };
        std::vector<TraceGroup> out;
        std::vector<std::size_t> placeOf(candidates.size(), 0);
        for (std::size_t n = 0; n < candidates.size(); ++n) {
            find(find, n);
            if (isOne[n]) {
                placeOf[n] = out.size();
                out.push_back({candidates[n], std::nullopt, held[n].traces, {}});
            }
        }
        for (std::size_t n = 0; n < candidates.size(); ++n) {
            if (!isOne[n]) {
                continue;
            }
            for (const std::size_t inner : held[n].groups) {
                out[placeOf[n]].groups.push_back(placeOf[inner]);
                out[placeOf[inner]].parent = placeOf[n];
            }
        }
        return out;
    }

    namespace {

        /// Has each group of `items` that holds some of the tracks of a trace hold the rest: those of them that changed.
        std::vector<std::size_t> completeGroups(std::span<Item> items) {
            std::map<Uuid, std::size_t> holders;
            for (std::size_t index = 0; index < items.size(); ++index) {
                if (const auto* group = qicad::getIf<GroupItem>(&items[index]); group && !group->viaArray) {
                    for (const Uuid& member : group->members) {
                        holders.emplace(member, index);
                    }
                }
            }
            std::vector<std::size_t> changed;
            if (holders.empty()) {
                return changed;
            }
            for (const Trace& trace : traces(std::span<const Item>(items.data(), items.size()))) {
                std::optional<std::size_t> holder;
                std::vector<Uuid> missing;
                for (const auto& piece : trace.pieces) {
                    withTrack(items[piece.item], [&](const auto& track) {
                        if (!track.uuid()) {
                            return;
                        }
                        const auto found = holders.find(*track.uuid());
                        if (found == holders.end()) {
                            missing.push_back(*track.uuid());
                        } else if (!holder) {
                            holder = found->second;
                        }
                    });
                }
                if (!holder || missing.empty()) {
                    continue;
                }
                auto& members = qicad::getIf<GroupItem>(&items[*holder])->members;
                members.insert(members.end(), missing.begin(), missing.end());
                changed.push_back(*holder);
            }
            return changed;
        }

    }  // namespace

    std::vector<std::size_t> stitchTraces(std::span<Item> items) {
        std::vector<std::size_t> given;
        const auto untraced = [](const Item& item) {
            bool out = false;
            withTrack(item, [&](const auto& track) { out = !track.trace; });
            return out;
        };
        if (std::ranges::none_of(items, untraced)) {
            return given;
        }

        // The ends of the tracks on each layer: end 0 or 1 of item i is 2i or 2i + 1.
        std::map<std::string, Places> ends;
        Places vias;
        Places pads;
        std::vector<StringList> padLayers;
        for (std::size_t index = 0; index < items.size(); ++index) {
            const Item& item = items[index];
            if (const auto* via = qicad::getIf<ViaItem>(&item)) {
                const auto at = via->position().position;
                vias.add({at.x(), at.y()}, index);
            } else if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
                for (const auto& child : footprint->footprint.items) {
                    if (const auto* pad = qicad::getIf<PadItem>(&child)) {
                        const auto at = pad->toBoardSpace().position().position;
                        pads.add({at.x(), at.y()}, padLayers.size());
                        padLayers.push_back(pad->layers);
                    }
                }
            } else {
                withTrack(item, [&](const auto& track) {
                    ends[track.layer()].add(track.startPoint(), 2 * index);
                    ends[track.layer()].add(track.endPoint(), 2 * index + 1);
                });
            }
        }

        // The end each end runs on to.
        std::vector<std::optional<std::size_t>> next(2 * items.size());
        const auto old = traces(std::span<const Item>(items.data(), items.size()));
        const auto link = [&](std::size_t a, std::size_t b) {
            next[a] = b;
            next[b] = a;
        };
        for (const auto& trace : old) {
            for (std::size_t i = 1; i < trace.pieces.size(); ++i) {
                const auto& before = trace.pieces[i - 1];
                const auto& after = trace.pieces[i];
                link(2 * before.item + (before.reversed ? 0 : 1), 2 * after.item + (after.reversed ? 1 : 0));
            }
        }
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (!untraced(items[index])) {
                continue;
            }
            withTrack(items[index], [&](const auto& track) {
                const std::array places{track.startPoint(), track.endPoint()};
                for (std::size_t end = 0; end < 2; ++end) {
                    const std::size_t own = 2 * index + end;
                    const auto meeting = ends[track.layer()].near(places[end]);
                    if (next[own] || meeting.size() != 2) {
                        continue;
                    }
                    const std::size_t other = meeting[0] == own ? meeting[1] : meeting[0];
                    const Item& to = items[other / 2];
                    if (other / 2 == index || next[other] || ends[track.layer()].near(endsOf(to)[other % 2]).size() != 2) {
                        continue;
                    }
                    bool alike = false;
                    withTrack(to, [&](const auto& second) { alike = second.net == track.net && second.locked() == track.locked(); });
                    const auto padThere = std::ranges::any_of(pads.near(places[end]), [&](std::size_t pad) { return detail::takesLayer(padLayers[pad], track.layer()); });
                    if (alike && !padThere && vias.near(places[end]).empty()) {
                        link(own, other);
                    }
                }
            });
        }

        // Each run of tracks, from an end that nothing goes on from; then the loops, which have none.
        std::vector<bool> done(items.size());
        std::vector<std::size_t> run;
        const auto follow = [&](std::size_t from) {
            run.clear();
            bool changed = false;
            for (std::optional<std::size_t> into = from; into && !done[*into / 2]; into = next[*into ^ 1U]) {
                done[*into / 2] = true;
                run.push_back(*into / 2);
                changed = changed || untraced(items[*into / 2]);
            }
            if (!changed) {
                return;
            }
            const Uuid trace = newUuid();
            std::optional<LengthMatching> length;
            for (const std::size_t index : run) {
                withTrack(items[index], [&](const auto& track) {
                    if (!length && track.trace) {
                        length = track.trace->length;
                    }
                });
            }
            for (std::size_t i = 0; i < run.size(); ++i) {
                withTrack(items[run[i]], [&](auto& track) { track.trace = TracePlace{trace, static_cast<double>(i), length}; });
                given.push_back(run[i]);
            }
        };
        for (const bool loops : {false, true}) {
            for (std::size_t index = 0; index < items.size(); ++index) {
                if (done[index] || !withTrack(items[index], [](const auto&) {})) {
                    continue;
                }
                if (!next[2 * index] || loops) {
                    follow(2 * index);
                } else if (!next[2 * index + 1]) {
                    follow(2 * index + 1);
                }
            }
        }
        const auto groups = completeGroups(items);
        given.insert(given.end(), groups.begin(), groups.end());
        std::ranges::sort(given);
        given.erase(std::ranges::unique(given).begin(), given.end());
        return given;
    }

}  // namespace qicad::board
