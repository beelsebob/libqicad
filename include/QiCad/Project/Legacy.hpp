/// @file
/// Members of the project file kept only for older files.  The conventions of
/// Project.hpp apply.
#pragma once

#include <optional>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project/LegacyEntry.hpp"

namespace qicad::project {

    /// The legacy members of a project (Project::_legacy()): read and written
    /// back, but not to be created by new code.
    class Legacy {
    public:
        /// `sheets[]`: legacy project-manager entries.
        [[nodiscard]] const std::vector<LegacyEntry>& sheets() const noexcept { return _sheets; }

        /// As above, to change.
        [[nodiscard]] std::vector<LegacyEntry>& sheets() noexcept { return _sheets; }

        /// Replace `sheets`.
        void setSheets(std::vector<LegacyEntry> value) { _sheets = std::move(value); }

        /// `boards[]`: legacy project-manager entries.
        [[nodiscard]] const std::vector<LegacyEntry>& boards() const noexcept { return _boards; }

        /// As above, to change.
        [[nodiscard]] std::vector<LegacyEntry>& boards() noexcept { return _boards; }

        /// Replace `boards`.
        void setBoards(std::vector<LegacyEntry> value) { _boards = std::move(value); }

        /// `time_domain_parameters`: obsolete; retained verbatim.
        [[nodiscard]] const std::optional<Json>& timeDomainParameters() const noexcept { return _timeDomainParameters; }

        /// As above, to change.
        [[nodiscard]] std::optional<Json>& timeDomainParameters() noexcept { return _timeDomainParameters; }

        /// Replace `time_domain_parameters`.
        void setTimeDomainParameters(std::optional<Json> value) { _timeDomainParameters = std::move(value); }

        friend bool operator==(const Legacy&, const Legacy&) = default;

    private:
        std::vector<LegacyEntry> _sheets;
        std::vector<LegacyEntry> _boards;
        std::optional<Json> _timeDomainParameters;
    };

}  // namespace qicad::project
