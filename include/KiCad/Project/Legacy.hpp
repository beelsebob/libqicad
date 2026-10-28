// Members of the project file kept only for older files.  The conventions of
// Project.hpp apply.
#pragma once

#include <optional>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"
#include "KiCad/Project/LegacyEntry.hpp"

namespace kicad::project {

    /// The legacy members of a project (Project::_legacy()): read and written
    /// back, but not to be created by new code.
    class Legacy {
    public:
        /// `sheets[]`: legacy project-manager entries.
        [[nodiscard]] const std::vector<LegacyEntry>& sheets() const noexcept { return _sheets; }

        [[nodiscard]] std::vector<LegacyEntry>& sheets() noexcept { return _sheets; }

        void setSheets(std::vector<LegacyEntry> value) { _sheets = std::move(value); }

        /// `boards[]`: legacy project-manager entries.
        [[nodiscard]] const std::vector<LegacyEntry>& boards() const noexcept { return _boards; }

        [[nodiscard]] std::vector<LegacyEntry>& boards() noexcept { return _boards; }

        void setBoards(std::vector<LegacyEntry> value) { _boards = std::move(value); }

        /// `time_domain_parameters`: obsolete; retained verbatim.
        [[nodiscard]] const std::optional<Json>& timeDomainParameters() const noexcept { return _timeDomainParameters; }

        [[nodiscard]] std::optional<Json>& timeDomainParameters() noexcept { return _timeDomainParameters; }

        void setTimeDomainParameters(std::optional<Json> value) { _timeDomainParameters = std::move(value); }

        friend bool operator==(const Legacy&, const Legacy&) = default;

    private:
        std::vector<LegacyEntry> _sheets;
        std::vector<LegacyEntry> _boards;
        std::optional<Json> _timeDomainParameters;
    };

}  // namespace kicad::project
