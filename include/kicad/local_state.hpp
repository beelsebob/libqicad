// Data model of the per-user KiCad local project state (`*.kicad_prl`).
// This file is workstation and user specific and should normally not be
// distributed with a shared project.  The conventions of project.hpp apply.
#pragma once

#include <optional>
#include <utility>

#include "kicad/common.hpp"
#include "kicad/local_state/board_state.hpp"
#include "kicad/local_state/git_settings.hpp"
#include "kicad/local_state/project_state.hpp"
#include "kicad/local_state/schematic_state.hpp"
#include "kicad/local_state/versions.hpp"

namespace kicad {

    /// A `.kicad_prl` document.
    class LocalState {
    public:
        /// A new, empty local state stamped with the current schema version.
        LocalState();

        [[nodiscard]] const std::optional<Meta>& meta() const noexcept { return meta_; }

        [[nodiscard]] std::optional<Meta>& meta() noexcept { return meta_; }

        void set_meta(std::optional<Meta> value) { meta_ = std::move(value); }

        [[nodiscard]] const std::optional<local_state::BoardState>& board() const noexcept { return board_; }

        [[nodiscard]] std::optional<local_state::BoardState>& board() noexcept { return board_; }

        void set_board(std::optional<local_state::BoardState> value) { board_ = std::move(value); }

        [[nodiscard]] const std::optional<local_state::SchematicState>& schematic() const noexcept { return schematic_; }

        [[nodiscard]] std::optional<local_state::SchematicState>& schematic() noexcept { return schematic_; }

        void set_schematic(std::optional<local_state::SchematicState> value) { schematic_ = std::move(value); }

        [[nodiscard]] const std::optional<local_state::ProjectState>& project() const noexcept { return project_; }

        [[nodiscard]] std::optional<local_state::ProjectState>& project() noexcept { return project_; }

        void set_project(std::optional<local_state::ProjectState> value) { project_ = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& open_jobsets() const noexcept { return open_jobsets_; }

        [[nodiscard]] std::optional<StringList>& open_jobsets() noexcept { return open_jobsets_; }

        void set_open_jobsets(std::optional<StringList> value) { open_jobsets_ = std::move(value); }

        /// UI state with no stable schema; retained verbatim (must be an object).
        [[nodiscard]] const std::optional<Json>& net_inspector_panel() const noexcept { return net_inspector_panel_; }

        [[nodiscard]] std::optional<Json>& net_inspector_panel() noexcept { return net_inspector_panel_; }

        void set_net_inspector_panel(std::optional<Json> value) { net_inspector_panel_ = std::move(value); }

        [[nodiscard]] const std::optional<local_state::GitSettings>& git() const noexcept { return git_; }

        [[nodiscard]] std::optional<local_state::GitSettings>& git() noexcept { return git_; }

        void set_git(std::optional<local_state::GitSettings> value) { git_ = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return extra_; }

        [[nodiscard]] Json& extra() noexcept { return extra_; }

        void set_extra(Json value) { extra_ = std::move(value); }

        friend bool operator==(const LocalState&, const LocalState&) = default;

    private:
        explicit LocalState(detail::Blank) {}

        std::optional<Meta> meta_;
        std::optional<local_state::BoardState> board_;
        std::optional<local_state::SchematicState> schematic_;
        std::optional<local_state::ProjectState> project_;
        std::optional<StringList> open_jobsets_;
        std::optional<Json> net_inspector_panel_;
        std::optional<local_state::GitSettings> git_;
        Json extra_ = Json::object();

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
