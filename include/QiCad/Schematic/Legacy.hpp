/// @file
/// Members of the schematic file kept only for older files.  The conventions of
/// Schematic.hpp apply.
#pragma once

#include <utility>
#include <vector>

#include "QiCad/Schematic/Instances.hpp"

namespace qicad::schematic {

    /// The legacy members of a schematic (Schematic::_legacy()): read and
    /// written back, but not to be created by new code.
    class Legacy {
    public:
        /// The legacy root annotation store, `symbol_instances`.  In files from
        /// before format 20221002, when references moved to the symbols, each
        /// entry for a symbol on the root sheet is moved to that symbol's
        /// `instances` on read (under ReadOptions::projectName), with its value
        /// and footprint, if not empty, moved to the symbol's fields.  Entries for
        /// symbols in other files remain here, their paths starting with the root
        /// UUID, until Schematic::upgradeInstances() moves them.  In later files
        /// they have no effect, and all stay.
        [[nodiscard]] const std::vector<LegacySymbolSheetInstance>& symbolInstances() const noexcept { return _symbolInstances; }

        /// As above, to change.
        [[nodiscard]] std::vector<LegacySymbolSheetInstance>& symbolInstances() noexcept { return _symbolInstances; }

        /// Replace `symbol_instances`.
        void setSymbolInstances(std::vector<LegacySymbolSheetInstance> value) { _symbolInstances = std::move(value); }

        friend bool operator==(const Legacy&, const Legacy&) = default;

    private:
        std::vector<LegacySymbolSheetInstance> _symbolInstances;
    };

}  // namespace qicad::schematic
