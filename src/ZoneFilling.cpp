#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Project.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace kicad {

    namespace board::detail {

        /// What a refill's worker and applyZoneFill share.
        struct ZoneFillJob {
            /// The board's revision the next result must find; only the
            /// board's own thread, in applyZoneFill, touches it.
            std::uint64_t revision = 0;
            /// Set when a result is refused, to stop the worker.
            std::atomic<bool> cancelled = false;
        };

    }  // namespace board::detail

    namespace {

        /// A zone to fill, by its place in the board's items.
        struct ZoneSlot {
            std::size_t item = 0;
            std::optional<std::size_t> child;
            std::int64_t priority = 0;
        };

        /// The zone at `child` of `item`, or `item` itself when `child` is none;
        /// null when there is no zone there.
        template <class Item>
        [[nodiscard]] auto* zoneIn(Item& item, std::optional<std::size_t> child) {
            if (!child) {
                return kicad::getIf<board::ZoneItem>(&item);
            }
            auto* instance = kicad::getIf<board::FootprintInstanceItem>(&item);
            return instance && *child < instance->footprint.items.size() ? kicad::getIf<board::ZoneItem>(&instance->footprint.items[*child])
                                                                         : decltype(kicad::getIf<board::ZoneItem>(&item)){};
        }

        /// The new fill of `zone`, from the board as filled so far.
        /// Placeholder: keeps the cached fill.
        [[nodiscard]] Result<std::vector<board::FilledPolygon>> fillZone(const board::ZoneItem& zone, const Board& /*board*/, const Project& /*project*/) {
            return zone.filledPolygons;
        }

        void startRefill(const Board& board, std::uint64_t revision, std::vector<ZoneSlot> slots, const Project& project,
                         board::ZoneFillCompletion completion) {
            std::ranges::stable_sort(slots, [](const ZoneSlot& a, const ZoneSlot& b) { return a.priority > b.priority; });
            auto job = std::make_shared<board::detail::ZoneFillJob>();
            job->revision = revision;
            std::vector<ItemId> ids;
            for (const auto& slot : slots) {
                ids.push_back(board.itemIds()[slot.item]);
            }
            std::thread([snapshot = Board(board.content()), project = std::make_shared<Project>(project), slots = std::move(slots), ids = std::move(ids),
                         completion = std::move(completion), job = std::move(job)]() mutable {
                for (std::size_t i = 0; i < slots.size(); ++i) {
                    if (job->cancelled) {
                        completion(std::unexpected(Error{ErrorCode::DocumentChanged, "the board changed while its zones were being refilled"}));
                        return;
                    }
                    const auto snapshotId = snapshot.itemIds()[slots[i].item];
                    auto item = snapshot.items()[slots[i].item];
                    auto* zone = zoneIn(item, slots[i].child);
                    Result<std::vector<board::FilledPolygon>> fill = std::vector<board::FilledPolygon>{};
                    try {
                        fill = fillZone(*zone, snapshot, *project);
                    } catch (const std::exception& e) {
                        fill = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                    }
                    if (!fill) {
                        completion(std::unexpected(std::move(fill.error())));
                        return;
                    }
                    zone->filledPolygons = *fill;
                    // Later zones are filled against this one's new fill.
                    (void)snapshot.transaction("Refill zone", [&](Mutable<Board>& change) { return change.replaceItem(snapshotId, std::move(item)); });
                    completion(board::ZoneFillResult{ids[i], slots[i].child, std::move(*fill), job});
                }
            }).detach();
        }

        void failNow(const board::ZoneFillCompletion& completion, std::string message) {
            completion(std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)}));
        }

    }  // namespace

    void Board::refillZones(ZoneIterator zones, const Project& project, board::ZoneFillCompletion completion, bool refillLowerPriority) const {
        std::set<const board::ZoneItem*> named;
        for (const auto& zone : zones) {
            named.insert(&zone);
        }
        std::vector<ZoneSlot> all;
        std::optional<std::int64_t> highest;
        std::size_t found = 0;
        for (auto it = this->zones(); it != ZoneIterator(); ++it) {
            const ZoneSlot slot{it.itemIndex(), it.childIndex(), it->priority.value_or(0)};
            all.push_back(slot);
            if (named.contains(&*it)) {
                ++found;
                highest = std::max(highest.value_or(slot.priority), slot.priority);
            }
        }
        if (found != named.size()) {
            failNow(completion, "a zone to refill is not on this board");
            return;
        }
        std::vector<ZoneSlot> slots;
        for (auto it = this->zones(); const auto& slot : all) {
            if (named.contains(&*it) || (refillLowerPriority && highest && slot.priority < *highest)) {
                slots.push_back(slot);
            }
            ++it;
        }
        startRefill(*this, revision(), std::move(slots), project, std::move(completion));
    }

    void Board::refillZone(const board::ZoneItem& zone, const Project& project, board::ZoneFillCompletion completion, bool refillLowerPriority) const {
        std::vector<ZoneSlot> slots;
        bool found = false;
        for (auto it = zones(); it != ZoneIterator(); ++it) {
            const ZoneSlot slot{it.itemIndex(), it.childIndex(), it->priority.value_or(0)};
            found = found || &*it == &zone;
            if (&*it == &zone || (refillLowerPriority && slot.priority < zone.priority.value_or(0))) {
                slots.push_back(slot);
            }
        }
        if (!found) {
            failNow(completion, "the zone to refill is not on this board");
            return;
        }
        startRefill(*this, revision(), std::move(slots), project, std::move(completion));
    }

    void Board::refillZones(const Project& project, board::ZoneFillCompletion completion) const {
        std::vector<ZoneSlot> slots;
        for (auto it = zones(); it != ZoneIterator(); ++it) {
            slots.push_back({it.itemIndex(), it.childIndex(), it->priority.value_or(0)});
        }
        startRefill(*this, revision(), std::move(slots), project, std::move(completion));
    }

    Result<const board::ZoneItem*> Board::applyZoneFill(const board::ZoneFillResult& result) {
        if (!result.job) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result belongs to no refill"});
        }
        if (result.job->revision != revision()) {
            result.job->cancelled = true;
            return std::unexpected(Error{ErrorCode::DocumentChanged, "the board changed while its zones were being refilled"});
        }
        const auto index = indexOf(result.item);
        if (!index) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result's item is not on this board"});
        }
        auto item = items()[*index];
        auto* zone = zoneIn(item, result.child);
        if (!zone) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result's item is not a zone"});
        }
        zone->filledPolygons = result.filledPolygons;
        auto applied = transaction("Refill zone", [&](Mutable<Board>& change) { return change.replaceItem(result.item, std::move(item)); });
        if (!applied) {
            return std::unexpected(std::move(applied.error()));
        }
        result.job->revision = revision();
        return zoneIn(items()[*index], result.child);
    }

}  // namespace kicad
