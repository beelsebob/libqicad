/// @file
/// Data model of the per-user KiCad local project state (`*.kicad_prl`).
/// This file is workstation and user specific and should normally not be
/// distributed with a shared project.  The conventions of Project.hpp apply.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/LocalState/BoardState.hpp"
#include "QiCad/LocalState/GitSettings.hpp"
#include "QiCad/LocalState/ProjectState.hpp"
#include "QiCad/LocalState/SchematicState.hpp"
#include "QiCad/LocalState/Versions.hpp"
#include "QiCad/LocalState/WorkspaceState.hpp"

namespace qicad {

    namespace localState {

        /// The content of a LocalState: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            std::optional<Metadata> metadata;                     ///< `meta`: the version of the schema it is in.
            std::optional<localState::BoardState> board;          ///< `board`: how boards are shown.
            std::optional<localState::SchematicState> schematic;  ///< `schematic`: how schematics are shown.
            std::optional<localState::ProjectState> project;      ///< `project`: the files open, and their windows.
            StringList openJobsets;                               ///< `open_jobsets`: the jobsets open.
            /// UI state with no stable schema; retained verbatim (must be an object).
            std::optional<Json> netInspectorPanel;
            std::optional<localState::GitSettings> gitSettings;  ///< `git`: what is set for Git integration.
            /// `workspace`: what is kept on this computer of the project's workspace.
            std::optional<localState::WorkspaceState> workspace;
            Json extra = Json::object();                         ///< Members this library does not type, kept as read.

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace localState

    /// A `.kicad_prl` document.
    class LocalState : public Document<LocalState, localState::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit LocalState(localState::Content content) : Document(std::move(content)) {}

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

        /// See localState::Content::metadata.
        [[nodiscard]] const std::optional<Metadata>& metadata() const noexcept { return content().metadata; }

        /// See localState::Content::board.
        [[nodiscard]] const std::optional<localState::BoardState>& board() const noexcept { return content().board; }

        /// See localState::Content::schematic.
        [[nodiscard]] const std::optional<localState::SchematicState>& schematic() const noexcept { return content().schematic; }

        /// See localState::Content::project.
        [[nodiscard]] const std::optional<localState::ProjectState>& project() const noexcept { return content().project; }

        /// See localState::Content::openJobsets.
        [[nodiscard]] const StringList& openJobsets() const noexcept { return content().openJobsets; }

        /// UI state with no stable schema; retained verbatim (must be an object).
        [[nodiscard]] const std::optional<Json>& netInspectorPanel() const noexcept { return content().netInspectorPanel; }

        /// See localState::Content::gitSettings.
        [[nodiscard]] const std::optional<localState::GitSettings>& gitSettings() const noexcept { return content().gitSettings; }

        /// See localState::Content::workspace.
        [[nodiscard]] const std::optional<localState::WorkspaceState>& workspace() const noexcept { return content().workspace; }

        /// See localState::Content::extra.
        [[nodiscard]] const Json& extra() const noexcept { return content().extra; }

        /// The identifier of each element of `openJobsets`, by index.
        [[nodiscard]] const std::vector<ItemId>& openJobsetIds() const { return idsOf(&localState::Content::openJobsets); }

        /// The index in `openJobsets` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfOpenJobset(ItemId id) const { return indexIn(&localState::Content::openJobsets, id); }

        /// The element of `openJobsets` with this identifier, or nullptr.
        [[nodiscard]] const std::string* findOpenJobset(ItemId id) const { return findIn(&localState::Content::openJobsets, id); }

        /// @name Reading and writing
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<LocalState> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<LocalState>> parse(std::string_view text, const ReadOptions& options);
        /// Read a document already parsed as JSON.
        [[nodiscard]] static Result<ReadResult<LocalState>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_prl".
        [[nodiscard]] static Result<LocalState> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<LocalState>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The document as JSON, as write() writes it.
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;
        /// Write the document to `path`, atomically.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;
        /// What is wrong with it: what a strict write would refuse.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        friend bool operator==(const LocalState&, const LocalState&) = default;
        /// @}
    };

    /// Changes a LocalState within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<LocalState> : public detail::MutableBase<LocalState> {
    public:
        using MutableBase::MutableBase;

        /// Set localState::Content::metadata.
        void setMetadata(std::optional<Metadata> value) { set(&localState::Content::metadata, std::move(value)); }

        /// Set localState::Content::board.
        void setBoard(std::optional<localState::BoardState> value) { set(&localState::Content::board, std::move(value)); }

        /// Set localState::Content::schematic.
        void setSchematic(std::optional<localState::SchematicState> value) { set(&localState::Content::schematic, std::move(value)); }

        /// Set localState::Content::project.
        void setProject(std::optional<localState::ProjectState> value) { set(&localState::Content::project, std::move(value)); }

        /// Set localState::Content::openJobsets.
        void setOpenJobsets(StringList value) { set(&localState::Content::openJobsets, std::move(value)); }

        /// Set localState::Content::netInspectorPanel.
        void setNetInspectorPanel(std::optional<Json> value) { set(&localState::Content::netInspectorPanel, std::move(value)); }

        /// Set localState::Content::gitSettings.
        void setGitSettings(std::optional<localState::GitSettings> value) { set(&localState::Content::gitSettings, std::move(value)); }

        /// Set localState::Content::workspace.
        void setWorkspace(std::optional<localState::WorkspaceState> value) { set(&localState::Content::workspace, std::move(value)); }

        /// Set localState::Content::extra.
        void setExtra(Json value) { set(&localState::Content::extra, std::move(value)); }

        /// Append to `openJobsets`, returning the new element's identifier.
        ItemId addOpenJobset(std::string value) { return add(&localState::Content::openJobsets, std::move(value)); }

        /// Insert into `openJobsets` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertOpenJobset(std::size_t index, std::string value) {
            return insert(&localState::Content::openJobsets, index, std::move(value));
        }

        /// Remove the element of `openJobsets` with this identifier.
        [[nodiscard]] Result<void> removeOpenJobset(ItemId id) { return remove(&localState::Content::openJobsets, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceOpenJobset(ItemId id, std::string value) { return replace(&localState::Content::openJobsets, id, std::move(value)); }
    };

    /// A shared LocalState.
    using LocalStatePtr = std::shared_ptr<LocalState>;

}  // namespace qicad
