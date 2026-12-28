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
#include "QiCad/Board/LengthMatching.hpp"
#include "QiCad/Board/Traces.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/TrackBus.hpp"
#include "QiCad/Routing/WireRouter.hpp"

namespace qicad::routing {

    /// Which wires of a bus are in a group, and which in groups in that; and how long those are to be, and how far apart.
    struct BusGroup {
        /// Those that it holds itself, by where they are among those of the whole bus.
        std::vector<std::size_t> wires = {};
        std::vector<BusGroup> groups = {};
        board::LengthMatching matching = {};
        /// What the meanders that it has now are like, if that isn't what it is to have.
        std::optional<board::BusMeanders> made = std::nullopt;
        /// Whether it is the one to change: one of them is.
        bool isChosen = false;

        /// Those of groups in it too.
        [[nodiscard]] std::vector<std::size_t> all() const;
        /// The one that is chosen, it or one in it; null if none is.
        [[nodiscard]] BusGroup* chosen();
        /// `count` wires and no groups, chosen.
        [[nodiscard]] static BusGroup of(std::size_t count, const board::LengthMatching& matching = {});
    };

    /// The innermost of `group` and those in it that holds both wires; null if none does.
    const BusGroup* holderOf(const BusGroup& group, std::size_t a, std::size_t b);

    /// That of `groups[index]`, as board::traceGroups() has them of `items`, with `isChosen` the one that `chosen` is. Adds which of the traces its wires are to
    /// `traces`, in the order that they are numbered in.
    BusGroup busGroupOf(std::span<const board::TraceGroup> groups, std::size_t index, std::size_t chosen, std::span<const board::Item> items,
                        std::vector<std::size_t>& traces);

    /// The wires of a bus.
    struct BusWires {
        std::vector<CornerPath> paths;
        /// Half the width of each.
        std::vector<double> half;
        /// The canonical name of the layer that all of them are on.
        std::string layer;

        /// Where `straighten` had them go straight on.
        std::vector<ClosedWire> closed;
        /// What made them as long as each other.
        BusGroup group = {};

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

    /// Those of `traces`, of `items`, which `group` is of: none if they aren't all on one layer, or any isn't as wide all along.
    std::optional<BusWires> wiresOf(const std::vector<board::Trace>& traces, std::span<const board::Item> items, BusGroup group);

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

    /// What is to be different about a bus: about the group in it that is chosen, but for its corners, which are of the whole.
    struct BusChange {
        enum class What {
            /// How far apart its wires are, from edge to edge: by `value`, or as the design rules have them.
            Spacing,
            RuleSpacing,
            /// The radius of its corners, at the inside edge of the whole.
            CornerRadius,
            /// How wide its wires are.
            Width,
            /// How much their lengths may differ by; or, that they needn't be balanced.
            LengthSpread,
            NoLengthSpread,
            /// What the meanders that balance those are like.
            Meanders,
            /// The least and the most that they can be apart.
            Separations
        };

        What what = What::Spacing;
        double value = 0;
        /// How much the lengths of its wires may differ by from now on, whatever else is changed; without, as much as its group says, or if that says nothing and
        /// they have meanders, as they do.
        std::optional<double> lengthSpread = std::nullopt;
        /// For `Meanders`.
        std::optional<board::BusMeanders> meanders = std::nullopt;
        /// For `Separations`; none for however far.
        std::optional<double> leastSeparation = std::nullopt, mostSeparation = std::nullopt;
    };

    /// How a bus is to be laid out.
    struct LaidOutBus {
        /// The new way of each of its wires; empty if only what its group says changes.
        std::vector<CornerPath> ways;
        /// Which of those go the other way from its trace.
        std::vector<char> reversed;
        /// Half the width of each.
        std::vector<double> half;
        /// What the group that was chosen says from now on, or the trace.
        board::LengthMatching matching;
    };

    /// Why a bus can't be changed, for a person to read.
    struct BusFailure {
        std::string message;
        /// About how near to as long as each other its wires could be, where they can't be as near as they were to be.
        std::optional<double> nearestSpread = std::nullopt;
        /// About how long a trace could be, where it can't be as long as it was to be.
        std::optional<double> nearestLength = std::nullopt;
    };

    /// Finds the ground of a bus with wires of those nets on that layer. It is asked for once, if at all.
    using GroundOf = std::function<std::shared_ptr<const BusGround>(const std::string& layer, const std::vector<std::string>& nets)>;

    /// Lays the bus of `traces`, of `items`, which `group` is of, out again with `change` made to it. Its wires stay about the middle of where they run side by side, and go from there to
    /// what they are on. Where they don't all, or can't, their ways are found again as those of one being drawn are. Where it is to be balanced, and there isn't
    /// room as it is for the meanders for that, its wires go as much further apart as does.
    std::expected<LaidOutBus, BusFailure> layOutBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, const BusGroup& group,
                                                    const BusChange& change, const GroundOf& groundOf);

    /// How far a trace can be from as long as it is to be where nothing says, in millimetres.
    inline constexpr double usualTolerance = 0.1;

    /// Gives `trace`, of `items`, meanders to be as long as `matching` says, or takes out those it has if that says nothing. `made` is what it was matched by before,
    /// if it was; any that it has from a group that it is no longer in go too. `ways` is empty if it is as it is to be.
    std::expected<LaidOutBus, BusFailure> layOutTrace(const board::Trace& trace, std::span<const board::Item> items, const board::LengthMatching& matching,
                                                      const std::optional<board::LengthMatching>& made, const GroundOf& groundOf);

    /// Has what changing the bus of `traces` takes ready in `ground` for when it is: what is in the way of its wires, and the ways of those
    /// further apart, for where there isn't room to balance them as they are. It returns soon after `isMoot`, asked from any thread, is true.
    void prepareBus(const std::vector<board::Trace>& traces, std::span<const board::Item> items, const BusGroup& group, const std::shared_ptr<const BusGround>& ground,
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
