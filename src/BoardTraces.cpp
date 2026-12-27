/// @file
/// Which tracks make up each trace, and joining those that no one has said are one.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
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

    std::vector<std::vector<std::size_t>> buses(std::span<const Item> items, std::span<const Trace> traces) {
        std::vector<std::vector<std::size_t>> out;
        std::map<std::string, std::size_t> found;
        for (std::size_t i = 0; i < traces.size(); ++i) {
            for (const auto& piece : traces[i].pieces) {
                std::optional<Uuid> bus;
                withTrack(items[piece.item], [&](const auto& track) { bus = track.trace ? track.trace->bus : std::nullopt; });
                if (!bus) {
                    continue;
                }
                const auto at = found.try_emplace(bus->str(), out.size()).first->second;
                if (at == out.size()) {
                    out.emplace_back();
                }
                out[at].push_back(i);
                break;
            }
        }
        std::erase_if(out, [](const auto& bus) { return bus.size() < 2; });
        return out;
    }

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
            std::optional<Uuid> bus;
            std::optional<BusMeanders> meanders;
            for (const std::size_t index : run) {
                withTrack(items[index], [&](const auto& track) {
                    if (!bus && track.trace && track.trace->bus) {
                        bus = track.trace->bus;
                        meanders = track.trace->meanders;
                    }
                });
            }
            for (std::size_t i = 0; i < run.size(); ++i) {
                withTrack(items[run[i]], [&](auto& track) { track.trace = TracePlace{trace, static_cast<double>(i), bus, meanders}; });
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
        std::ranges::sort(given);
        return given;
    }

}  // namespace qicad::board
