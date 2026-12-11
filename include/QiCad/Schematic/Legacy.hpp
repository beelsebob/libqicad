// Members of the schematic file kept only for older files.  The conventions of
// Schematic.hpp apply.
#pragma once

#include <utility>
#include <vector>

#include "QiCad/Schematic/Instances.hpp"

namespace qicad::schematic {

    /// The legacy members of a schematic (Schematic::_legacy()): read and
    /// written back, but not to be created by new code.
    class Legacy {
    public:
        /// The legacy root annotation store, `symbol_instances`.  In files older
        /// than the current format each entry naming a placed symbol in this
        /// file is moved to that symbol's `instances` on read (under
        /// ReadOptions::projectName), with its value and footprint moved to the
        /// symbol's fields; entries naming symbols in other files remain here.
        [[nodiscard]] const std::vector<LegacySymbolSheetInstance>& symbolInstances() const noexcept { return _symbolInstances; }

        [[nodiscard]] std::vector<LegacySymbolSheetInstance>& symbolInstances() noexcept { return _symbolInstances; }

        void setSymbolInstances(std::vector<LegacySymbolSheetInstance> value) { _symbolInstances = std::move(value); }

        friend bool operator==(const Legacy&, const Legacy&) = default;

    private:
        std::vector<LegacySymbolSheetInstance> _symbolInstances;
    };

}  // namespace qicad::schematic
