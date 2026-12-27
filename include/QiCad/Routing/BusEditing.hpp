/// @file
/// Changes the buses that a board has: how far apart their wires are and how wide, how round their corners are, how nearly as long as each other they are, and
/// which wires they have. Each is laid out again for that, clear of the rest of the board by its rules. Millimetres, y down.
#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Traces.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/TrackBus.hpp"
#include "QiCad/Routing/WireRouter.hpp"

namespace qicad::routing {

    /// The wires of a bus.
    struct BusWires {
        std::vector<CornerPath> paths;
        /// Half the width of each.
        std::vector<double> half;
        /// The canonical name of the layer that all of them are on.
        std::string layer;

        /// Where `straighten` had them go straight on.
        std::vector<ClosedWire> closed;
        /// How long the meanders that they have are at the least, and at the most if some may be as long as that; else nought.
        double least = 0, longest = 0;

        /// Takes out what balances their lengths, and has them side by side again where they had been opened out for that, if they are to be `closing`.
        /// Whether anything did.
        bool straighten(bool closing = true);
        /// How much longer the longest is than the shortest.
        double spread() const;
        /// The biggest of their corners.
        double radius() const;
        /// Whether they only go at right angles.
        bool isSquare() const;
    };

    /// Those of `traces`, of `items`: none if they aren't all on one layer, or any isn't as wide all along.
    std::optional<BusWires> wiresOf(const std::vector<board::Trace>& traces, std::span<const board::Item> items);

    /// What the meanders of the bus whose first trace is `trace` are to be like.
    board::BusMeanders meandersOf(const board::Trace& trace, std::span<const board::Item> items);

    /// How far apart each wire of `layout` is to be from the next by `rules`, which are for each two; without one, the first is how near any two can come.
    std::vector<double> gapsBy(const std::vector<std::vector<double>>& rules, const std::optional<BusLayout>& layout);

    /// The board without a bus on it, as its wires are to be laid out on: ready once it has been asked for, as long as nothing else on the board changes.
    /// Its parts are each found the first time that one is needed, on whichever thread that is.
    class BusGround {
    public:
        /// For wires of `nets`, in that order, on `layer`. `make` makes the board without the bus, when that is first needed; null if it can't.
        BusGround(std::string layer, std::vector<std::string> nets, std::shared_ptr<const ProjectContext> context,
                  std::function<std::shared_ptr<const RoutedBoard>()> make);
        ~BusGround();
        BusGround(const BusGround&) = delete;
        BusGround& operator=(const BusGround&) = delete;

        /// How far apart the design rules have each two of its wires side by side: for a differential pair, as far as those are. None if that can't be told.
        const std::optional<std::vector<std::vector<double>>>& asked() const;

        struct Parts;

        /// What the library lays wires out by.
        const Parts& parts() const { return *_parts; }

    private:
        std::unique_ptr<Parts> _parts;
    };

    /// What is to be different about a bus.
    struct BusChange {
        enum class What {
            /// How far apart its wires are, from edge to edge: by `value`, or as the design rules have them.
            Spacing,
            RuleSpacing,
            /// The radius of its corners, at the inside edge of the whole.
            CornerRadius,
            /// How wide its wires are.
            Width,
            /// How much their lengths may differ by.
            LengthSpread,
            /// What the meanders that balance those are like.
            Meanders
        };

        What what = What::Spacing;
        double value = 0;
        /// How much the lengths of its wires may differ by, where they are balanced, whatever else is changed; without, as much as they do.
        std::optional<double> lengthSpread = std::nullopt;
        /// For `Meanders`.
        std::optional<board::BusMeanders> meanders = std::nullopt;
    };

    /// How a bus is to be laid out.
    struct LaidOutBus {
        /// The new way of each of its wires; empty if only its meanders' settings change.
        std::vector<CornerPath> ways;
        /// Which of those go the other way from its trace.
        std::vector<char> reversed;
        /// Half the width of each.
        std::vector<double> half;
        /// The settings of its meanders, for its tracks to keep; none for those that they have by default.
        std::optional<board::BusMeanders> meanders;
    };

    /// Why a bus can't be changed, for a person to read.
    struct BusFailure {
        std::string message;
        /// About how near to as long as each other its wires could be, where they can't be as near as they were to be.
        std::optional<double> nearestSpread = std::nullopt;
    };

    /// Finds the ground of a bus with wires of those nets on that layer. It is asked for once, if at all.
    using GroundOf = std::function<std::shared_ptr<const BusGround>(const std::string& layer, const std::vector<std::string>& nets)>;

    /// Lays the bus of `traces`, of `items`, out again with `change` made to it. Its wires stay about the middle of where they run side by side, and go from there to
    /// what they are on. Where they don't all, or can't, their ways are found again as those of one being drawn are. Where it is to be balanced, and there isn't
    /// room as it is for the meanders for that, its wires go as much further apart as does.
    std::expected<LaidOutBus, BusFailure> layOutBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, const BusChange& change,
                                                    const GroundOf& groundOf);

    /// Has what changing the bus of `traces` takes ready in `ground` for when it is: what is in the way of its wires, now `gap` apart, and the ways of those
    /// further apart, for where there isn't room to balance them as they are. It returns soon after `isMoot`, asked from any thread, is true.
    void prepareBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, double gap, const std::shared_ptr<const BusGround>& ground,
                    const std::function<bool()>& isMoot);

    /// A wire for a bus.
    struct WireForBus {
        /// One that the board has.
        std::optional<board::Trace> found;
        /// Else a new one, finished.
        WireRoutes routes;
    };

    /// The wire of `net` that is to go in the bus of `traces`: the nearest there is on its layer, or if there is none, a new one from the pad or via of the net
    /// nearest where the bus starts to that nearest where it ends. Or why there is none.
    std::expected<WireForBus, std::string> wireForBus(const std::string& net, const std::vector<board::Trace>& traces,
                                                      const std::shared_ptr<const RoutedBoard>& routed, const std::shared_ptr<const ProjectContext>& context);

}  // namespace qicad::routing
