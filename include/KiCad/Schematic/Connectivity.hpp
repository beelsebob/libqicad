// Schematic connectivity: wires, buses, junctions, no-connect markers, bus
// entries, bus aliases and net chains.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::schematic {

    /// `wire` or `bus`.  Canonical forms have exactly two points; more are kept
    /// as one polyline, never split.
    struct Wire {
        bool bus = false;
        std::vector<PathElement> points;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The smallest axis-aligned box containing the points, widened on
        /// every side by half the stroke width.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Wire&, const Wire&) = default;
    };

    struct Junction {
        geometry::RigidTransform at;
        std::optional<double> diameter;
        std::optional<Color4f> color;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The square around the junction's diameter, centred on its position
        /// (the position itself when it has no diameter).
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Junction&, const Junction&) = default;
    };

    struct NoConnect {
        geometry::RigidTransform at;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The empty box at the position.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const NoConnect&, const NoConnect&) = default;
    };

    /// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
    struct BusEntry {
        geometry::RigidTransform at;
        std::optional<Point2d> size;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const BusEntry&, const BusEntry&) = default;
    };

    /// `(bus_alias "NAME" (members "MEMBER" ...))`
    struct BusAlias {
        std::string name;
        StringList members;
        Extra extra;

        friend bool operator==(const BusAlias&, const BusAlias&) = default;
    };

    /// `(from REFERENCE PIN-NUMBER)` / `(to ...)`
    struct NetChainEnd {
        std::string reference;
        std::string pin;

        friend bool operator==(const NetChainEnd&, const NetChainEnd&) = default;
    };

    /// `(net_chain NAME (from ...) (to ...) [(net_class N)] [(color ...)] [(nets ...)])`
    struct NetChain {
        std::string name;
        std::optional<NetChainEnd> from;
        std::optional<NetChainEnd> to;
        std::optional<std::string> netClass;
        std::optional<Color4f> color;
        StringList nets;
        Extra extra;

        friend bool operator==(const NetChain&, const NetChain&) = default;
    };

}  // namespace kicad::schematic
