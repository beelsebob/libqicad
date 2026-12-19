/// @file
/// Nets: the net references of board objects.
#pragma once

#include <string>

namespace qicad {

    /// An object's net, `(net NAME)`.  Legacy code-based references are
    /// resolved to names through the board's net table on read.
    struct NetName {
        std::string name;  ///< The name, as the board holds it.

        friend bool operator==(const NetName&, const NetName&) = default;
    };

    /// A net class by name.  Net classes are not recorded in a board; they are
    /// defined, and assigned to nets, by the project's `net_settings`.
    struct NetClass {
        std::string name;  ///< The class's name.

        friend bool operator==(const NetClass&, const NetClass&) = default;
    };

}  // namespace qicad
