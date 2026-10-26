// Board nets: the net table and the net references of board objects.  The
// conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kicad::board {

    /// The legacy members of a NetRef (NetRef::_legacy).
    struct NetRefLegacy {
        /// A legacy code-only reference `(net CODE)` in a footprint file, which
        /// has no net table to resolve it (`name` is then empty).  It has no
        /// current representation: a library write omits it with the other net
        /// assignments, and any other write refuses it.
        std::optional<std::int64_t> code = std::nullopt;

        friend bool operator==(const NetRefLegacy&, const NetRefLegacy&) = default;
    };

    /// An object's net, `(net NAME)`.  Legacy code-based references are
    /// resolved to names through the board's net table on read.
    struct NetRef {
        std::string name;
        /// Kept only for older files; the leading underscore marks it as legacy.
        NetRefLegacy _legacy = {};

        friend bool operator==(const NetRef&, const NetRef&) = default;
    };

    /// Board-level `(net CODE NAME)`.
    struct NetDefinition {
        std::int64_t code = 0;  ///< 0 is the unconnected net.
        std::string name;

        friend bool operator==(const NetDefinition&, const NetDefinition&) = default;
    };

}  // namespace kicad::board
