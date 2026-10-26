// Schematic connectivity: wires, buses, junctions, no-connect markers, bus
// entries, bus aliases and net chains.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::schematic {

    /// `wire` or `bus`.  Canonical forms have exactly two points; more are kept
    /// as one polyline, never split.
    struct Wire {
        bool bus = false;
        std::vector<PathElement> pts;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const Wire&, const Wire&) = default;
    };

    struct Junction {
        Placement at;
        std::optional<double> diameter;
        std::optional<Color> color;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const Junction&, const Junction&) = default;
    };

    struct NoConnect {
        Placement at;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const NoConnect&, const NoConnect&) = default;
    };

    /// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
    struct BusEntry {
        Placement at;
        std::optional<Point> size;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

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
        std::optional<std::string> net_class;
        std::optional<Color> color;
        std::optional<StringList> nets;
        Extra extra;

        friend bool operator==(const NetChain&, const NetChain&) = default;
    };

}  // namespace kicad::schematic
