// Electrical-rules-check settings of the project file (`erc`).  The conventions
// of Project.hpp apply.
#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// Pin electrical types in `erc.pin_map` row/column order.
    enum class PinType : std::size_t {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        NotInternallyConnected,
        Unspecified,
        PowerInput,
        PowerOutput,
        OpenCollector,
        OpenEmitter,
        NotConnected,
    };
    inline constexpr std::size_t pinTypeCount = 12;

    /// `erc.pin_map` cell value.  Numbers are read permissively: a value other
    /// than the four defined ones is retained as read (static_cast to and from
    /// std::int64_t) and written back unchanged.
    enum class PinConflict : std::int64_t {
        Ok = 0,           ///< Connection permitted.
        Warning = 1,      ///< Connection produces a warning.
        Error = 2,        ///< Connection produces an error.
        Unconnected = 3,  ///< Reserved: the unconnected classification, checked as an error.
    };

    using PinMap = std::array<std::array<PinConflict, pinTypeCount>, pinTypeCount>;

    struct ErcSettings {
        std::optional<Metadata> metadata;
        /// Stable ERC rule identifier -> severity.  Unrecognised identifiers are kept.
        std::optional<std::map<std::string, Severity>> ruleSeverities;
        /// Exclusion records retained verbatim (their representation is not a
        /// stable hand-authored schema).
        std::vector<Json> ercExclusions;
        std::optional<PinMap> pinMap;
        Json extra = Json::object();

        /// Pin-map lookup.  Precondition: pin_map has a value.
        [[nodiscard]] PinConflict conflict(PinType row, PinType column) const {
            return (*pinMap)[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)];
        }

        friend bool operator==(const ErcSettings&, const ErcSettings&) = default;
    };

}  // namespace qicad::project
