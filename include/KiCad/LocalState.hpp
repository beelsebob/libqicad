// Data model of the per-user KiCad local project state (`*.kicad_prl`).
// This file is workstation and user specific and should normally not be
// distributed with a shared project.  The conventions of Project.hpp apply.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/LocalState/BoardState.hpp"
#include "KiCad/LocalState/GitSettings.hpp"
#include "KiCad/LocalState/ProjectState.hpp"
#include "KiCad/LocalState/SchematicState.hpp"
#include "KiCad/LocalState/Versions.hpp"

namespace kicad {

    /// A `.kicad_prl` document.
    class LocalState {
    public:
        /// A new, empty local state stamped with the current schema version.
        LocalState();

        /// Copying is explicit (`LocalState copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit LocalState(const LocalState&) = default;
        LocalState(LocalState&&) noexcept = default;
        LocalState& operator=(const LocalState&) = delete;
        LocalState& operator=(LocalState&&) noexcept = default;
        ~LocalState() = default;

        [[nodiscard]] const std::optional<Metadata>& metadata() const noexcept { return _metadata; }

        [[nodiscard]] std::optional<Metadata>& metadata() noexcept { return _metadata; }

        void setMetadata(std::optional<Metadata> value) { _metadata = std::move(value); }

        [[nodiscard]] const std::optional<localState::BoardState>& board() const noexcept { return _board; }

        [[nodiscard]] std::optional<localState::BoardState>& board() noexcept { return _board; }

        void setBoard(std::optional<localState::BoardState> value) { _board = std::move(value); }

        [[nodiscard]] const std::optional<localState::SchematicState>& schematic() const noexcept { return _schematic; }

        [[nodiscard]] std::optional<localState::SchematicState>& schematic() noexcept { return _schematic; }

        void setSchematic(std::optional<localState::SchematicState> value) { _schematic = std::move(value); }

        [[nodiscard]] const std::optional<localState::ProjectState>& project() const noexcept { return _project; }

        [[nodiscard]] std::optional<localState::ProjectState>& project() noexcept { return _project; }

        void setProject(std::optional<localState::ProjectState> value) { _project = std::move(value); }

        [[nodiscard]] const StringList& openJobsets() const noexcept { return _openJobsets; }

        [[nodiscard]] StringList& openJobsets() noexcept { return _openJobsets; }

        void setOpenJobsets(StringList value) { _openJobsets = std::move(value); }

        /// UI state with no stable schema; retained verbatim (must be an object).
        [[nodiscard]] const std::optional<Json>& netInspectorPanel() const noexcept { return _netInspectorPanel; }

        [[nodiscard]] std::optional<Json>& netInspectorPanel() noexcept { return _netInspectorPanel; }

        void setNetInspectorPanel(std::optional<Json> value) { _netInspectorPanel = std::move(value); }

        [[nodiscard]] const std::optional<localState::GitSettings>& gitSettings() const noexcept { return _gitSettings; }

        [[nodiscard]] std::optional<localState::GitSettings>& gitSettings() noexcept { return _gitSettings; }

        void setGitSettings(std::optional<localState::GitSettings> value) { _gitSettings = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        // --- reading and writing --------------------------------------------------

        [[nodiscard]] static Result<LocalState> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<LocalState>> parse(std::string_view text, const ReadOptions& options);
        [[nodiscard]] static Result<ReadResult<LocalState>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_prl".
        [[nodiscard]] static Result<LocalState> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<LocalState>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const LocalState&, const LocalState&) = default;

    private:
        explicit LocalState(detail::Blank) {}

        std::optional<Metadata> _metadata;
        std::optional<localState::BoardState> _board;
        std::optional<localState::SchematicState> _schematic;
        std::optional<localState::ProjectState> _project;
        StringList _openJobsets;
        std::optional<Json> _netInspectorPanel;
        std::optional<localState::GitSettings> _gitSettings;
        Json _extra = Json::object();

        friend struct detail::DocumentAccess;
    };

    using LocalStatePtr = std::shared_ptr<LocalState>;

}  // namespace kicad
