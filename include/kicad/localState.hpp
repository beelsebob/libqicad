// Data model of the per-user KiCad local project state (`*.kicad_prl`).
// This file is workstation and user specific and should normally not be
// distributed with a shared project.  The conventions of project.hpp apply.
#pragma once

#include <optional>
#include <utility>

#include "kicad/common.hpp"
#include "kicad/localState/boardState.hpp"
#include "kicad/localState/gitSettings.hpp"
#include "kicad/localState/projectState.hpp"
#include "kicad/localState/schematicState.hpp"
#include "kicad/localState/versions.hpp"

namespace kicad {

    /// A `.kicad_prl` document.
    class LocalState {
    public:
        /// A new, empty local state stamped with the current schema version.
        LocalState();

        [[nodiscard]] const std::optional<Meta>& meta() const noexcept { return _meta; }

        [[nodiscard]] std::optional<Meta>& meta() noexcept { return _meta; }

        void setMeta(std::optional<Meta> value) { _meta = std::move(value); }

        [[nodiscard]] const std::optional<localState::BoardState>& board() const noexcept { return _board; }

        [[nodiscard]] std::optional<localState::BoardState>& board() noexcept { return _board; }

        void setBoard(std::optional<localState::BoardState> value) { _board = std::move(value); }

        [[nodiscard]] const std::optional<localState::SchematicState>& schematic() const noexcept { return _schematic; }

        [[nodiscard]] std::optional<localState::SchematicState>& schematic() noexcept { return _schematic; }

        void setSchematic(std::optional<localState::SchematicState> value) { _schematic = std::move(value); }

        [[nodiscard]] const std::optional<localState::ProjectState>& project() const noexcept { return _project; }

        [[nodiscard]] std::optional<localState::ProjectState>& project() noexcept { return _project; }

        void setProject(std::optional<localState::ProjectState> value) { _project = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& openJobsets() const noexcept { return _openJobsets; }

        [[nodiscard]] std::optional<StringList>& openJobsets() noexcept { return _openJobsets; }

        void setOpenJobsets(std::optional<StringList> value) { _openJobsets = std::move(value); }

        /// UI state with no stable schema; retained verbatim (must be an object).
        [[nodiscard]] const std::optional<Json>& netInspectorPanel() const noexcept { return _netInspectorPanel; }

        [[nodiscard]] std::optional<Json>& netInspectorPanel() noexcept { return _netInspectorPanel; }

        void setNetInspectorPanel(std::optional<Json> value) { _netInspectorPanel = std::move(value); }

        [[nodiscard]] const std::optional<localState::GitSettings>& git() const noexcept { return _git; }

        [[nodiscard]] std::optional<localState::GitSettings>& git() noexcept { return _git; }

        void setGit(std::optional<localState::GitSettings> value) { _git = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        friend bool operator==(const LocalState&, const LocalState&) = default;

    private:
        explicit LocalState(detail::Blank) {}

        std::optional<Meta> _meta;
        std::optional<localState::BoardState> _board;
        std::optional<localState::SchematicState> _schematic;
        std::optional<localState::ProjectState> _project;
        std::optional<StringList> _openJobsets;
        std::optional<Json> _netInspectorPanel;
        std::optional<localState::GitSettings> _git;
        Json _extra = Json::object();

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
