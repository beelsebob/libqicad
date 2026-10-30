// Routed tracks (segments and arcs) and vias.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board/PadItem.hpp"
#include "KiCad/Board/Setup.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/PlacedItem.hpp"
#include "KiCad/Nets.hpp"

namespace kicad::board {

    /// `segment`: a straight track.  Its start is its position, and `end` is
    /// held relative to it.
    struct SegmentItem : PlacedItem {
    public:
        explicit SegmentItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        Vector2d end;
        std::optional<double> width;
        std::optional<NetName> net;

        friend bool operator==(const SegmentItem&, const SegmentItem&) = default;

    private:
        /// The smallest axis-aligned box containing the segment, widened on
        /// every side by half the track width.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `arc`: a routed arc, written as its start, mid and end points.  Its mid
    /// point is its position, and `arc`, which passes through the local
    /// origin, is held relative to it.
    struct TrackArcItem : PlacedItem {
    public:
        explicit TrackArcItem(const geometry::RigidTransform& position = {}, const geometry::Arc2d& a = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        , arc(a)
        {}

        geometry::Arc2d arc;
        std::optional<double> width;
        std::optional<NetName> net;

        friend bool operator==(const TrackArcItem&, const TrackArcItem&) = default;

    private:
        /// The smallest axis-aligned box containing the arc, widened on every
        /// side by half the track width.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    enum class ViaType {
        Through,  ///< No type atom.
        Blind,
        Buried,
        Micro,
    };

    struct ViaLayers {
        std::string start;
        std::string end;

        friend bool operator==(const ViaLayers&, const ViaLayers&) = default;
    };

    /// `(via [blind|buried|micro] MEMBER ...)`
    struct ViaItem : public PositionedItem {
    public:
        explicit ViaItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        ViaType type = ViaType::Through;
        std::optional<double> size;   ///< Diameter.
        std::optional<double> drill;  ///< Diameter.
        std::optional<ViaLayers> layers;
        /// `(backdrill (size D) (layers START END))`, as for a pad.
        std::optional<LayerSpanDrill> backdrill;
        /// `(tertiary_drill ...)`, as `backdrill`.
        std::optional<LayerSpanDrill> tertiaryDrill;
        /// Protection overrides; an absent one inherits the board's default
        /// in the setup (from board::versions::viaProtectionDefaults).
        std::optional<ViaProtection> tenting;
        std::optional<ViaProtection> covering;
        std::optional<ViaProtection> plugging;
        std::optional<bool> filling;
        std::optional<bool> capping;
        std::optional<NetName> net;
        std::optional<bool> free;
        std::optional<bool> removeUnusedLayers;
        std::optional<bool> keepEndLayers;
        std::optional<bool> startEndOnly;

        friend bool operator==(const ViaItem&, const ViaItem&) = default;
    private:
        /// The square around the via's diameter, centred on its position.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
