// Data model of the portable KiCad project file (`*.kicad_pro`).
//
// Conventions used throughout the model:
//  * Every member the format declares optional is a std::optional; an absent
//    value has the application's default meaning and is not written.  A list
//    whose default is empty is a plain vector instead: empty when absent, and
//    not written when empty.
//  * Every object carries `extra`, a JSON object holding members this library
//    does not interpret.  They are written back unchanged so that documents
//    from newer producers survive a read/write cycle.  Typed members take
//    precedence over an `extra` member of the same name when writing.
//  * Lengths are millimetres unless the member says otherwise; delays are
//    picoseconds.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/boardDefaults.hpp"
#include "kicad/project/boardExportSettings.hpp"
#include "kicad/project/boardSettings.hpp"
#include "kicad/project/boardViewSettings.hpp"
#include "kicad/project/componentClassSettings.hpp"
#include "kicad/project/designSettings.hpp"
#include "kicad/project/ercSettings.hpp"
#include "kicad/project/legacy.hpp"
#include "kicad/project/librarySettings.hpp"
#include "kicad/project/netSettings.hpp"
#include "kicad/project/pcbnewSettings.hpp"
#include "kicad/project/schematicSettings.hpp"
#include "kicad/project/tuningProfiles.hpp"
#include "kicad/project/versions.hpp"

namespace kicad {

    /// A `.kicad_pro` document.
    class Project {
    public:
        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        Project();

        [[nodiscard]] const std::optional<Metadata>& metadata() const noexcept { return _metadata; }

        [[nodiscard]] std::optional<Metadata>& metadata() noexcept { return _metadata; }

        void setMetadata(std::optional<Metadata> value) { _metadata = std::move(value); }

        [[nodiscard]] const std::optional<StringMap>& textVariables() const noexcept { return _textVariables; }

        [[nodiscard]] std::optional<StringMap>& textVariables() noexcept { return _textVariables; }

        void setTextVariables(std::optional<StringMap> value) { _textVariables = std::move(value); }

        [[nodiscard]] const std::optional<project::LibrarySettings>& libraries() const noexcept { return _libraries; }

        [[nodiscard]] std::optional<project::LibrarySettings>& libraries() noexcept { return _libraries; }

        void setLibraries(std::optional<project::LibrarySettings> value) { _libraries = std::move(value); }

        [[nodiscard]] const std::optional<project::CvpcbSettings>& cvpcb() const noexcept { return _cvpcb; }

        [[nodiscard]] std::optional<project::CvpcbSettings>& cvpcb() noexcept { return _cvpcb; }

        void setCvpcb(std::optional<project::CvpcbSettings> value) { _cvpcb = std::move(value); }

        [[nodiscard]] const std::optional<project::SchematicSettings>& schematic() const noexcept { return _schematic; }

        [[nodiscard]] std::optional<project::SchematicSettings>& schematic() noexcept { return _schematic; }

        void setSchematic(std::optional<project::SchematicSettings> value) { _schematic = std::move(value); }

        [[nodiscard]] const std::optional<project::ErcSettings>& erc() const noexcept { return _erc; }

        [[nodiscard]] std::optional<project::ErcSettings>& erc() noexcept { return _erc; }

        void setErc(std::optional<project::ErcSettings> value) { _erc = std::move(value); }

        [[nodiscard]] const std::optional<project::NetSettings>& netSettings() const noexcept { return _netSettings; }

        [[nodiscard]] std::optional<project::NetSettings>& netSettings() noexcept { return _netSettings; }

        void setNetSettings(std::optional<project::NetSettings> value) { _netSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::ComponentClassSettings>& componentClassSettings() const noexcept { return _componentClassSettings; }

        [[nodiscard]] std::optional<project::ComponentClassSettings>& componentClassSettings() noexcept { return _componentClassSettings; }

        void setComponentClassSettings(std::optional<project::ComponentClassSettings> value) { _componentClassSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::TuningProfiles>& tuningProfiles() const noexcept { return _tuningProfiles; }

        [[nodiscard]] std::optional<project::TuningProfiles>& tuningProfiles() noexcept { return _tuningProfiles; }

        void setTuningProfiles(std::optional<project::TuningProfiles> value) { _tuningProfiles = std::move(value); }

        [[nodiscard]] const std::optional<project::BoardSettings>& board() const noexcept { return _board; }

        [[nodiscard]] std::optional<project::BoardSettings>& board() noexcept { return _board; }

        void setBoard(std::optional<project::BoardSettings> value) { _board = std::move(value); }

        [[nodiscard]] const std::optional<project::PcbnewSettings>& pcbnew() const noexcept { return _pcbnew; }

        [[nodiscard]] std::optional<project::PcbnewSettings>& pcbnew() noexcept { return _pcbnew; }

        void setPcbnew(std::optional<project::PcbnewSettings> value) { _pcbnew = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const project::Legacy& _legacy() const noexcept { return _legacyFields; }

        [[nodiscard]] project::Legacy& _legacy() noexcept { return _legacyFields; }

        // --- reading and writing --------------------------------------------------

        /// Parse JSON text (comments permitted) into a Project, strictly.
        [[nodiscard]] static Result<Project> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Project>> parse(std::string_view text, const ReadOptions& options);

        /// Interpret an already-parsed JSON document as a Project.
        [[nodiscard]] static Result<ReadResult<Project>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_pro".
        [[nodiscard]] static Result<Project> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Project>> read(const std::filesystem::path& path, const ReadOptions& options);

        /// Build the JSON document for a Project (validated per options).
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;

        /// Serialize a Project to standards-compliant JSON text.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write a Project atomically to a file whose name ends in ".kicad_pro".
        /// `meta.filename` is set to the file name.  An existing file with a newer
        /// schema version is not overwritten unless options allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem that strict writing would report for this Project (an
        /// empty vector means the project is valid).
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Project&, const Project&) = default;

    private:
        explicit Project(detail::Blank) {}

        std::optional<Metadata> _metadata;
        std::optional<StringMap> _textVariables;
        std::optional<project::LibrarySettings> _libraries;
        std::optional<project::CvpcbSettings> _cvpcb;
        std::optional<project::SchematicSettings> _schematic;
        std::optional<project::ErcSettings> _erc;
        std::optional<project::NetSettings> _netSettings;
        std::optional<project::ComponentClassSettings> _componentClassSettings;
        std::optional<project::TuningProfiles> _tuningProfiles;
        std::optional<project::BoardSettings> _board;
        std::optional<project::PcbnewSettings> _pcbnew;
        Json _extra = Json::object();

        project::Legacy _legacyFields;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
