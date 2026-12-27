/// @file
/// The wires of a bus as groups, one in another, each to be as long as the rest of it by meanders of its own. Internal to the library.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "QiCad/Routing/BusEditing.hpp"
#include "QiCad/Routing/TrackBus.hpp"

namespace qicad::routing::detail {

    MeanderShape shapeOf(const board::BusMeanders& meanders);

    /// The innermost of `group` and those in it that holds both wires; null if none does.
    const BusGroup* holderOf(const BusGroup& group, std::size_t a, std::size_t b);

    /// Takes out of `paths`, `half` as wide to each side, the meanders that balancing `group` gave them: those of each wire, and those of the groups in it that
    /// went as one. Whether there were any.
    bool straightenGroup(std::vector<CornerPath>& paths, const std::vector<double>& half, const BusGroup& group);

    /// What `balanceGroup` has wires clear of, and how far apart; as `balance` does.
    struct GroupGround {
        const std::vector<double>& half;
        const std::vector<std::vector<double>>& apart;
        const std::vector<char>&isBack, &isFromEnd;
        const std::vector<std::shared_ptr<const TrackField>>& fields;
        const TrackField& whole;
        std::function<bool()> isMoot = nullptr;
    };

    /// Has the wires of `group` as near to as long as each other as it asks, and those of each group in it as that does. One in it whose wires run side by side has
    /// meanders as one, as wide as all of them, to be as long as the rest, where there is room for that; else each of its wires has its own. If it `canOpen`, the
    /// wires can go further apart on the way for that. False, with `paths` as they were, if there isn't room.
    bool balanceGroup(std::vector<CornerPath>& paths, const BusGroup& group, const GroupGround& ground, bool canOpen);

    /// Whether `group` or any in it says how nearly as long as each other its wires are to be.
    bool isMatched(const BusGroup& group);

}  // namespace qicad::routing::detail
