/// @file
/// Schematic connectivity: wires, buses, junctions, no-connect markers, bus
/// entries, bus aliases and net chains.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"

namespace qicad::schematic {

    /// `wire` or `bus`.  Canonical forms have exactly two points; more are kept
    /// as one polyline, never split.
    struct WireItem : qicad::Item {
        bool bus = false;                   ///< Whether it is a bus.
        std::vector<PathElement> points;    ///< The points it runs through.
        std::optional<Stroke> stroke;       ///< How it is drawn.
        std::optional<Uuid> uuid;           ///< Its UUID, if it has one.
        std::optional<bool> locked;         ///< Whether it is locked.
        CustomProperties customProperties;  ///< Its `custom_property` records.

        /// The smallest axis-aligned box containing the points, widened on
        /// every side by half the stroke width.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const WireItem&, const WireItem&) = default;
    };

    /// `(junction (at X Y) [(diameter D)] [(color R G B A)] (uuid U) ...)`
    struct JunctionItem : qicad::PositionedItem {
    public:
        /// A junction at `position`.
        explicit JunctionItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<double> diameter;     ///< How large its dot is.
        std::optional<Color4f> color;       ///< The colour of its dot.
        CustomProperties customProperties;  ///< Its `custom_property` records.

        friend bool operator==(const JunctionItem&, const JunctionItem&) = default;

    private:
        /// The square around the junction's diameter, centred on its position
        /// (the position itself when it has no diameter).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(no_connect (at X Y) (uuid U) ...)`
    struct NoConnectItem : qicad::PositionedItem {
    public:
        /// A no-connect mark at `position`.
        explicit NoConnectItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        CustomProperties customProperties;  ///< Its `custom_property` records.

        friend bool operator==(const NoConnectItem&, const NoConnectItem&) = default;

    private:
        /// The smallest box containing the stylesheet's no-connect prototypes
        /// (see SchematicStyles::noConnect), or the empty box at the position when
        /// there are none.  The flag is hit anywhere in this box.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
    struct BusEntryItem : qicad::PositionedItem {
    public:
        /// A bus entry from `position`.
        explicit BusEntryItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<Point2d> size;        ///< How far its other end is from its position.
        std::optional<Stroke> stroke;       ///< How it is drawn.
        CustomProperties customProperties;  ///< Its `custom_property` records.

        friend bool operator==(const BusEntryItem&, const BusEntryItem&) = default;

    private:
        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(bus_alias "NAME" (members "MEMBER" ...))`
    struct BusAliasItem {
        std::string name;    ///< The alias.
        StringList members;  ///< The nets and buses it stands for.
        Extra extra;         ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const BusAliasItem&, const BusAliasItem&) = default;
    };

    /// `(from REFERENCE PIN-NUMBER)` / `(to ...)`
    struct NetChainEnd {
        std::string reference;  ///< The symbol's reference.
        std::string pin;        ///< The pin's number.

        friend bool operator==(const NetChainEnd&, const NetChainEnd&) = default;
    };

    /// `(net_chain NAME (from ...) (to ...) [(net_class N)] [(color ...)] [(nets ...)])`
    struct NetChainItem {
        std::string name;                     ///< The chain's name.
        std::optional<NetChainEnd> from;      ///< The pin it starts at.
        std::optional<NetChainEnd> to;        ///< The pin it ends at.
        std::optional<std::string> netClass;  ///< The net class its nets are in.
        std::optional<Color4f> color;         ///< The colour its nets are drawn in.
        StringList nets;                      ///< The names of its nets.
        Extra extra;                          ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const NetChainItem&, const NetChainItem&) = default;
    };

}  // namespace qicad::schematic
