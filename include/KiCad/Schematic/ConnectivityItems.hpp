// Schematic connectivity: wires, buses, junctions, no-connect markers, bus
// entries, bus aliases and net chains.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PositionedItem.hpp"

namespace kicad::schematic {

    /// `wire` or `bus`.  Canonical forms have exactly two points; more are kept
    /// as one polyline, never split.
    struct WireItem : kicad::Item {
        bool bus = false;
        std::vector<PathElement> points;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;

        /// The smallest axis-aligned box containing the points, widened on
        /// every side by half the stroke width.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geometry::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const WireItem&, const WireItem&) = default;
    };

    /// `(junction (at X Y) [(diameter D)] [(color R G B A)] (uuid U) ...)`
    struct JunctionItem : kicad::PositionedItem {
    public:
        explicit JunctionItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<double> diameter;
        std::optional<Color4f> color;
        CustomProperties customProperties;

        friend bool operator==(const JunctionItem&, const JunctionItem&) = default;

    private:
        /// The square around the junction's diameter, centred on its position
        /// (the position itself when it has no diameter).
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(no_connect (at X Y) (uuid U) ...)`
    struct NoConnectItem : kicad::PositionedItem {
    public:
        explicit NoConnectItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        CustomProperties customProperties;

        friend bool operator==(const NoConnectItem&, const NoConnectItem&) = default;

    private:
        /// The smallest box containing the stylesheet's no-connect prototypes
        /// (see Stylesheet::noConnect), or the empty box at the position when
        /// there are none.  The flag is hit anywhere in this box.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
    struct BusEntryItem : kicad::PositionedItem {
    public:
        explicit BusEntryItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<Point2d> size;
        std::optional<Stroke> stroke;
        CustomProperties customProperties;

        friend bool operator==(const BusEntryItem&, const BusEntryItem&) = default;

    private:
        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(bus_alias "NAME" (members "MEMBER" ...))`
    struct BusAliasItem {
        std::string name;
        StringList members;
        Extra extra;

        friend bool operator==(const BusAliasItem&, const BusAliasItem&) = default;
    };

    /// `(from REFERENCE PIN-NUMBER)` / `(to ...)`
    struct NetChainEnd {
        std::string reference;
        std::string pin;

        friend bool operator==(const NetChainEnd&, const NetChainEnd&) = default;
    };

    /// `(net_chain NAME (from ...) (to ...) [(net_class N)] [(color ...)] [(nets ...)])`
    struct NetChainItem {
        std::string name;
        std::optional<NetChainEnd> from;
        std::optional<NetChainEnd> to;
        std::optional<std::string> netClass;
        std::optional<Color4f> color;
        StringList nets;
        Extra extra;

        friend bool operator==(const NetChainItem&, const NetChainItem&) = default;
    };

}  // namespace kicad::schematic
