// Data model of the per-user KiCad local project state (`*.kicad_prl`).
// This file is workstation and user specific and should normally not be
// distributed with a shared project.  The conventions of project.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"
#include "kicad/local_state/board_state.hpp"
#include "kicad/local_state/git_settings.hpp"
#include "kicad/local_state/project_state.hpp"
#include "kicad/local_state/schematic_state.hpp"
#include "kicad/local_state/versions.hpp"

namespace kicad {

    /// A `.kicad_prl` document.
    struct LocalState {
        std::optional<Meta> meta;
        std::optional<local_state::BoardState> board;
        std::optional<local_state::SchematicState> schematic;
        std::optional<local_state::ProjectState> project;
        std::optional<StringList> open_jobsets;
        /// UI state with no stable schema; retained verbatim (must be an object).
        std::optional<Json> net_inspector_panel;
        std::optional<local_state::GitSettings> git;
        Json extra = Json::object();

        /// A new, empty local state stamped with the current schema version.
        [[nodiscard]] static LocalState make_new();

        friend bool operator==(const LocalState&, const LocalState&) = default;
    };

}  // namespace kicad
