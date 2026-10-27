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
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Project/BoardDefaults.hpp"
#include "KiCad/Project/BoardExportSettings.hpp"
#include "KiCad/Project/BoardSettings.hpp"
#include "KiCad/Project/BoardViewSettings.hpp"
#include "KiCad/Project/ComponentClassSettings.hpp"
#include "KiCad/Project/DesignSettings.hpp"
#include "KiCad/Project/ERCSettings.hpp"
#include "KiCad/Project/Legacy.hpp"
#include "KiCad/Project/LibrarySettings.hpp"
#include "KiCad/Project/NetSettings.hpp"
#include "KiCad/Project/PcbnewSettings.hpp"
#include "KiCad/Project/SchematicSettings.hpp"
#include "KiCad/Project/TuningProfiles.hpp"
#include "KiCad/Project/Versions.hpp"

namespace kicad {

    /// A `.kicad_pro` document.
    class Project {
    public:
        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        Project();

        /// Copying is explicit (`Project copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Project(const Project&) = default;
        Project(Project&&) noexcept = default;
        Project& operator=(const Project&) = delete;
        Project& operator=(Project&&) noexcept = default;
        ~Project() = default;

        [[nodiscard]] const std::optional<Metadata>& metadata() const noexcept { return _metadata; }

        [[nodiscard]] std::optional<Metadata>& metadata() noexcept { return _metadata; }

        void setMetadata(std::optional<Metadata> value) { _metadata = std::move(value); }

        [[nodiscard]] const std::optional<StringMap>& textVariables() const noexcept { return _textVariables; }

        [[nodiscard]] std::optional<StringMap>& textVariables() noexcept { return _textVariables; }

        void setTextVariables(std::optional<StringMap> value) { _textVariables = std::move(value); }

        [[nodiscard]] const std::optional<project::LibrarySettings>& librarySettings() const noexcept { return _librarySettings; }

        [[nodiscard]] std::optional<project::LibrarySettings>& librarySettings() noexcept { return _librarySettings; }

        void setLibrarySettings(std::optional<project::LibrarySettings> value) { _librarySettings = std::move(value); }

        [[nodiscard]] const std::optional<project::CvpcbSettings>& cvpcbSettings() const noexcept { return _cvpcbSettings; }

        [[nodiscard]] std::optional<project::CvpcbSettings>& cvpcbSettings() noexcept { return _cvpcbSettings; }

        void setCvpcbSettings(std::optional<project::CvpcbSettings> value) { _cvpcbSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::SchematicSettings>& schematicSettings() const noexcept { return _schematicSettings; }

        [[nodiscard]] std::optional<project::SchematicSettings>& schematicSettings() noexcept { return _schematicSettings; }

        void setSchematicSettings(std::optional<project::SchematicSettings> value) { _schematicSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::ErcSettings>& ercSettings() const noexcept { return _ercSettings; }

        [[nodiscard]] std::optional<project::ErcSettings>& ercSettings() noexcept { return _ercSettings; }

        void setErcSettings(std::optional<project::ErcSettings> value) { _ercSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::NetSettings>& netSettings() const noexcept { return _netSettings; }

        [[nodiscard]] std::optional<project::NetSettings>& netSettings() noexcept { return _netSettings; }

        void setNetSettings(std::optional<project::NetSettings> value) { _netSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::ComponentClassSettings>& componentClassSettings() const noexcept { return _componentClassSettings; }

        [[nodiscard]] std::optional<project::ComponentClassSettings>& componentClassSettings() noexcept { return _componentClassSettings; }

        void setComponentClassSettings(std::optional<project::ComponentClassSettings> value) { _componentClassSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::TuningProfiles>& tuningProfiles() const noexcept { return _tuningProfiles; }

        [[nodiscard]] std::optional<project::TuningProfiles>& tuningProfiles() noexcept { return _tuningProfiles; }

        void setTuningProfiles(std::optional<project::TuningProfiles> value) { _tuningProfiles = std::move(value); }

        [[nodiscard]] const std::optional<project::BoardSettings>& boardSettings() const noexcept { return _boardSettings; }

        [[nodiscard]] std::optional<project::BoardSettings>& boardSettings() noexcept { return _boardSettings; }

        void setBoardSettings(std::optional<project::BoardSettings> value) { _boardSettings = std::move(value); }

        [[nodiscard]] const std::optional<project::PcbnewSettings>& pcbnewSettings() const noexcept { return _pcbnewSettings; }

        [[nodiscard]] std::optional<project::PcbnewSettings>& pcbnewSettings() noexcept { return _pcbnewSettings; }

        void setPcbnewSettings(std::optional<project::PcbnewSettings> value) { _pcbnewSettings = std::move(value); }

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
        std::optional<project::LibrarySettings> _librarySettings;
        std::optional<project::CvpcbSettings> _cvpcbSettings;
        std::optional<project::SchematicSettings> _schematicSettings;
        std::optional<project::ErcSettings> _ercSettings;
        std::optional<project::NetSettings> _netSettings;
        std::optional<project::ComponentClassSettings> _componentClassSettings;
        std::optional<project::TuningProfiles> _tuningProfiles;
        std::optional<project::BoardSettings> _boardSettings;
        std::optional<project::PcbnewSettings> _pcbnewSettings;
        Json _extra = Json::object();

        project::Legacy _legacyFields;

        friend struct detail::DocumentAccess;
    };

    using ProjectPtr = std::shared_ptr<Project>;

}  // namespace kicad
