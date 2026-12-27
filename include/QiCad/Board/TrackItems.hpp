/// @file
/// Routed tracks (segments and arcs) and vias.  The conventions of Board.hpp
/// apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/ViaArray.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/PlacedItem.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::board {

    /// What the meanders that make the traces of a bus as long as each other are to be like.
    struct BusMeanders {
        /// Which sides of a trace they go to, as it goes along: `Either` is one side of each trace, whichever has room.
        enum class Sides { Left, Right, Either, Both };
        /// The angle they turn by, and whether on arcs.
        enum class Style { Slanted, SlantedRound, Square, SquareRound };
        /// Where along the bus they go: near where each trace gets shorter than the longest; as near its start or its end, or the middle of each, as they can;
        /// or where they part traces that would run straight on beside each other.
        enum class Mode { AtError, FromStart, FromEnd, Centred, Interleaved };

        double furthest = 4.0;  ///< How far from the line of the trace they go at the most, in millimetres.
        double longest = 5.0;   ///< How far along it each goes at the most, from where it leaves that to where it is back.
        Sides sides = Sides::Both;
        Style style = Style::SquareRound;
        double shortest = 0.0;  ///< How far along it each goes at the least, and the trace itself from one to the next; nought for as short as the trace's width has it.
        Mode mode = Mode::AtError;

        friend bool operator==(const BusMeanders&, const BusMeanders&) = default;
    };

    /// Which trace a track is a piece of, and where in it.  This library's own: the board format
    /// has only the tracks (see Traces.hpp).
    struct TracePlace {
        Uuid trace;          ///< The same for every piece of a trace; not kept by files.
        double order = 0.0;  ///< Pieces follow each other by this, lowest first.
        /// The bus the trace is of: the same for every piece of each of its traces, and not kept by files.
        std::optional<Uuid> bus = std::nullopt;
        /// The meanders of that bus, if they aren't as usual: the same for every piece of each of its traces.
        std::optional<BusMeanders> meanders = std::nullopt;

        friend bool operator==(const TracePlace&, const TracePlace&) = default;
    };

    /// `segment`: a straight track.  Its start is its position, and `end` is
    /// held relative to it.
    struct SegmentItem : PlacedItem, ParentedItem {
    public:
        /// A track starting at `position`, on `layer`.
        explicit SegmentItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        Vector2d end;                 ///< Where it ends.
        std::optional<double> width;  ///< How wide it is.
        std::optional<NetName> net;   ///< Its net, if any.
        /// `(layers COPPER MASK)` in place of `(layer COPPER)`: the matching side's mask layer, which
        /// this outer copper shows through.  None for the usual one layer.
        std::optional<std::string> maskLayer;
        /// `(solder_mask_margin LENGTH)`: how far its opening in the mask grows beyond its copper.
        std::optional<double> solderMaskMargin;
        std::optional<TracePlace> trace;  ///< The trace it is a piece of; none for a track no one has given one.

        /// Where the track starts, in the frame that holds it: its position.
        [[nodiscard]] Point2d startPoint() const;
        /// Where it ends.  An end within a thousandth of a nanometre of a whole
        /// one, as files give them, is taken as that, so that tracks and vias
        /// that meet have equal points.
        [[nodiscard]] Point2d endPoint() const;
        /// Its centre line from start to end, in the frame that holds it: one
        /// open edge, a line from startPoint() to endPoint().
        /// `track.centreline().flattened(tolerance)` gives it as lines, its
        /// ends unmoved.
        [[nodiscard]] geo::BRep2d centreline() const;

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] SegmentItem toBoardSpace() const { return *this; }

        friend bool operator==(const SegmentItem&, const SegmentItem&) = default;

    private:
        /// The smallest axis-aligned box containing the segment, widened on
        /// every side by half the track width.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `arc`: a routed arc, written as its start, mid and end points.  Its mid
    /// point is its position, and `arc`, which passes through the local
    /// origin, is held relative to it.
    struct TrackArcItem : PlacedItem, ParentedItem {
    public:
        /// A track along `a`, which is placed by `position`, on `layer`.
        explicit TrackArcItem(const geo::RigidTransform& position = {}, const geo::Arc2d& a = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        , arc(a)
        {}

        geo::Arc2d arc;               ///< The arc its centre line follows.
        std::optional<double> width;  ///< How wide it is.
        std::optional<NetName> net;   ///< Its net, if any.
        /// `(layers COPPER MASK)` in place of `(layer COPPER)`: the matching side's mask layer, which
        /// this outer copper shows through.  None for the usual one layer.
        std::optional<std::string> maskLayer;
        /// `(solder_mask_margin LENGTH)`: how far its opening in the mask grows beyond its copper.
        std::optional<double> solderMaskMargin;
        std::optional<TracePlace> trace;  ///< The trace it is a piece of; none for a track no one has given one.

        /// Where the track starts, in the frame that holds it.  An end within a
        /// thousandth of a nanometre of a whole one, as files give them, is
        /// taken as that, so that tracks and vias that meet have equal points.
        [[nodiscard]] Point2d startPoint() const;
        /// Where it ends, as startPoint().
        [[nodiscard]] Point2d endPoint() const;
        /// Its centre line from start to end, in the frame that holds it: one
        /// open edge, a circular arc, whose own ends are startPoint() and
        /// endPoint() to within rounding.
        /// `track.centreline().flattened(tolerance)` gives it as lines, its
        /// ends unmoved.
        [[nodiscard]] geo::BRep2d centreline() const;

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] TrackArcItem toBoardSpace() const { return *this; }

        friend bool operator==(const TrackArcItem&, const TrackArcItem&) = default;

    private:
        /// The smallest axis-aligned box containing the arc, widened on every
        /// side by half the track width.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(layer NAME (size DIAMETER))` in a via's padstack: the via's diameter
    /// on one copper layer (`B.Cu`, an inner layer, or `Inner` for every inner
    /// layer).
    struct ViaPadstackLayer {
        std::string name;       ///< The copper layer, or `Inner` for every inner one.
        double diameter = 0.0;  ///< The via's diameter there.

        friend bool operator==(const ViaPadstackLayer&, const ViaPadstackLayer&) = default;
    };

    /// `(padstack (mode front_inner_back|custom) (layer ...)...)`: a via's
    /// diameter per copper layer.  Unlike a pad's padstack it holds only
    /// diameters, since a via is a circle on every layer, and it has no
    /// `normal` mode: a via with one diameter has no padstack.  ViaItem::size
    /// is the front diameter, and a `F.Cu` record overrides it.
    struct ViaPadstack {
        PadstackMode mode = PadstackMode::FrontInnerBack;  ///< Never PadstackMode::Normal.
        std::vector<ViaPadstackLayer> layers;              ///< Its diameter on each layer given one.

        friend bool operator==(const ViaPadstack&, const ViaPadstack&) = default;
    };

    /// `(via [blind|buried|micro] MEMBER ...)`
    struct ViaItem : public PositionedItem, ParentedItem {
    public:
        /// A via at `position`.
        explicit ViaItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        ViaType type = ViaType::Through;      ///< Which layers it is made to join.
        std::optional<double> size;           ///< Diameter (on the front layer, with a padstack).
        std::optional<double> drill;          ///< Diameter.
        std::optional<ViaPadstack> padstack;  ///< Its diameter on each layer, when that varies.
        std::optional<ViaLayers> layers;      ///< The layers it runs between.
        /// `(backdrill (size D) (layers START END))`, as for a pad.
        std::optional<LayerSpanDrill> backdrill;
        /// `(tertiary_drill ...)`, as `backdrill`.
        std::optional<LayerSpanDrill> tertiaryDrill;
        /// `(front_post_machining ...)` and `(back_post_machining ...)`, as for a pad.
        std::optional<PostMachining> frontPostMachining;
        std::optional<PostMachining> backPostMachining;  ///< The profile machined into its back.
        /// Protection overrides; an absent one inherits the board's default
        /// in the setup (from board::versions::viaProtectionDefaults).
        std::optional<ViaProtection> tenting;
        std::optional<ViaProtection> covering;   ///< Whether it is covered, on either side.
        std::optional<ViaProtection> plugging;   ///< Whether it is plugged, on either side.
        std::optional<bool> filling;             ///< Whether it is filled.
        std::optional<bool> capping;             ///< Whether it is capped.
        std::optional<NetName> net;              ///< Its net, if any.
        std::optional<bool> free;                ///< Whether it keeps its net when what it touches changes.
        std::optional<bool> removeUnusedLayers;  ///< Whether its land is left out of layers nothing connects to it on.
        std::optional<bool> keepEndLayers;       ///< Whether its lands on the first and last layers are kept all the same.
        std::optional<bool> startEndOnly;        ///< Whether its land is on its first and last layers alone.
        /// Copper layers whose land is kept under `remove_unused_layers`,
        /// for a zone to connect.
        StringList zoneLayerConnections;

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] ViaItem toBoardSpace() const { return *this; }

        /// The diameter on copper layer `layer` (`F.Cu`, `B.Cu` or `InN.Cu`),
        /// from the padstack, or `size` when it has none for that layer.  This
        /// is the diameter whether or not the via spans `layer`.
        [[nodiscard]] std::optional<double> diameter(const std::string& layer) const;
        /// The largest diameter on any layer.
        [[nodiscard]] std::optional<double> largestDiameter() const;

        friend bool operator==(const ViaItem&, const ViaItem&) = default;
    private:
        /// The square around the via's diameter, centred on its position.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// How a via is protected, with nothing left to inherit (see
    /// Board::protection()).
    struct ResolvedViaProtection {
        bool tentedFront = false;   ///< Whether mask covers it on the front.
        bool tentedBack = false;    ///< Whether mask covers it on the back.
        bool coveredFront = false;  ///< Whether it is covered on the front.
        bool coveredBack = false;   ///< Whether it is covered on the back.
        bool pluggedFront = false;  ///< Whether it is plugged from the front.
        bool pluggedBack = false;   ///< Whether it is plugged from the back.
        bool filled = false;        ///< Whether it is filled.
        bool capped = false;        ///< Whether it is capped.

        friend bool operator==(const ResolvedViaProtection&, const ResolvedViaProtection&) = default;
    };

}  // namespace qicad::board
