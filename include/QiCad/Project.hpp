/// @file
/// Data model of the portable KiCad project file (`*.kicad_pro`).
///
/// Conventions used throughout the model:
///  * Every member the format declares optional is a std::optional; an absent
///    value has the application's default meaning and is not written.  A list
///    whose default is empty is a plain vector instead: empty when absent, and
///    not written when empty.
///  * Every object carries `extra`, a JSON object holding members this library
///    does not interpret.  They are written back unchanged so that documents
///    from newer producers survive a read/write cycle.  Typed members take
///    precedence over an `extra` member of the same name when writing.
///  * Lengths are millimetres unless the member says otherwise; delays are
///    picoseconds.
#pragma once

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Project/BoardDefaults.hpp"
#include "QiCad/Project/BoardExportSettings.hpp"
#include "QiCad/Project/BoardSettings.hpp"
#include "QiCad/Project/BoardViewSettings.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/DesignSettings.hpp"
#include "QiCad/Project/ERCSettings.hpp"
#include "QiCad/Project/Legacy.hpp"
#include "QiCad/Project/LibrarySettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Project/PcbnewSettings.hpp"
#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Project/TuningProfiles.hpp"
#include "QiCad/Project/Versions.hpp"
#include "QiCad/Project/Workspace.hpp"

namespace qicad {

    namespace project {

        /// The content of a Project: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            std::optional<Metadata> metadata;                             ///< `meta`: the version of the schema it is in.
            std::optional<StringMap> textVariables;                       ///< `text_variables`: its text variables, by name.
            std::optional<project::LibrarySettings> librarySettings;      ///< `libraries`: the libraries pinned to the top of the choosers.
            std::optional<project::CvpcbSettings> cvpcbSettings;          ///< `cvpcb`: what CvPcb keeps.
            std::optional<project::SchematicSettings> schematicSettings;  ///< `schematic`: what every schematic of the project shares.
            /// `erc`: electrical rule checking: severities, exclusions and the pin conflict map.
            std::optional<project::ErcSettings> ercSettings;
            std::optional<project::NetSettings> netSettings;  ///< `net_settings`: net classes, and which nets are in them.
            /// `component_class_settings`: what puts footprints in component classes.
            std::optional<project::ComponentClassSettings> componentClassSettings;
            /// `tuning_profiles`: the tracks that give a wanted impedance or delay.
            std::optional<project::TuningProfiles> tuningProfiles;
            /// `board`: what the board shares with the project: design rules, defaults and views.
            std::optional<project::BoardSettings> boardSettings;
            std::optional<project::PcbnewSettings> pcbnewSettings;  ///< `pcbnew`: what the board editor keeps.
            std::optional<project::Workspace> workspace;            ///< `workspace`: the workspace its libraries are from.
            Json extra = Json::object();                            ///< Members this library does not type, kept as read.
            /// Members kept only for older files: read and written back as the
            /// format requires, but not to be created by new code.  The leading
            /// underscore marks them as legacy.
            project::Legacy _legacy;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace project

    struct Environment;

    /// What a net's classes make of it together: Project::effectiveNetClass().
    struct EffectiveNetClass {
        /// The classes the net belongs to, highest priority first: Project::netClasses().
        std::vector<NetClass> classes;
        /// Its display name: Project::effectiveNetClassName().
        std::string name;
        /// Each setting from the first of `classes` that has it.  A required one none
        /// of them has comes from `Default` (when the project defines it); a colour or
        /// line style none of them has is left unset.  Named `name`; `priority` and
        /// `extra` are not resolved and are left empty.
        project::NetClass settings;
        /// The class each resolved setting came from, by the setting's key in the
        /// project file (`clearance`, `track_width`, `diff_pair_gap`, `pcb_color`, ...).
        /// A setting left unset has no entry.  `Default` appears here, and not in
        /// `classes`, where it only filled in.
        std::map<std::string, NetClass, std::less<>> from;

        /// Whether `Default` supplied a setting without being one of `classes`.
        [[nodiscard]] bool filledFromDefault() const {
            return std::ranges::find(classes, NetClass{"Default"}) == classes.end() &&
                   std::ranges::find(from, NetClass{"Default"}, [](const auto& entry) { return entry.second; }) != from.end();
        }
    };

    /// A `.kicad_pro` document.
    class Project : public Document<Project, project::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Project(project::Content content) : Document(std::move(content)) {}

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

        /// See project::Content::metadata.
        [[nodiscard]] const std::optional<Metadata>& metadata() const noexcept { return content().metadata; }

        /// See project::Content::textVariables.
        [[nodiscard]] const std::optional<StringMap>& textVariables() const noexcept { return content().textVariables; }

        /// `text` with its text variables (`${NAME}`) expanded, and then, when
        /// `environment.expandEnvironmentVariables` is set, its environment
        /// variables (`${NAME}`, `$(NAME)`, `$NAME`, and `%NAME%` on Windows).
        /// Text variables are looked up in
        /// `environment.textVariables`, then this project's
        /// `text_variables` (`environment.project` is not used).  Unresolved references are kept verbatim; `\${` and `\@{`
        /// give a literal `${` and `@{`; `@{...}` arithmetic is not evaluated,
        /// though references inside it are expanded.
        [[nodiscard]] std::string expandTextVariables(std::string_view text, const Environment& environment) const;

        /// The file this project was read from, made absolute and normal, if
        /// any.  It is not part of the content: it is neither compared nor
        /// recorded as a change.
        [[nodiscard]] const std::optional<std::filesystem::path>& path() const noexcept { return _path; }

        /// Set the file this project stands for, as `path()` reports it.
        void setPath(std::optional<std::filesystem::path> path);

        /// A basic environment for this project's documents: `project` is this
        /// project (which must outlive it), `textVariables` holds this
        /// project's `text_variables` (when present), and `projectPath` is
        /// `path()`, with every other member left at its default.
        [[nodiscard]] Environment environment() const;

        /// See project::Content::librarySettings.
        [[nodiscard]] const std::optional<project::LibrarySettings>& librarySettings() const noexcept { return content().librarySettings; }

        /// See project::Content::cvpcbSettings.
        [[nodiscard]] const std::optional<project::CvpcbSettings>& cvpcbSettings() const noexcept { return content().cvpcbSettings; }

        /// See project::Content::schematicSettings.
        [[nodiscard]] const std::optional<project::SchematicSettings>& schematicSettings() const noexcept { return content().schematicSettings; }

        /// See project::Content::ercSettings.
        [[nodiscard]] const std::optional<project::ErcSettings>& ercSettings() const noexcept { return content().ercSettings; }

        /// See project::Content::netSettings.
        [[nodiscard]] const std::optional<project::NetSettings>& netSettings() const noexcept { return content().netSettings; }

        /// The net classes in `net_settings` (empty when it is absent).
        [[nodiscard]] std::span<const project::NetClass> netClasses() const noexcept {
            return netSettings() ? std::span<const project::NetClass>(netSettings()->classes) : std::span<const project::NetClass>();
        }

        /// The explicit net -> net-class assignments in `net_settings` (empty
        /// when it is absent).
        [[nodiscard]] const std::map<std::string, StringList>& netClassAssignments() const noexcept {
            static const std::map<std::string, StringList> none;
            return netSettings() ? netSettings()->netclassAssignments : none;
        }

        /// The net-class patterns in `net_settings` (empty when it is absent).
        [[nodiscard]] std::span<const project::NetClassPattern> netClassPatterns() const noexcept {
            return netSettings() ? std::span<const project::NetClassPattern>(netSettings()->netclassPatterns) : std::span<const project::NetClassPattern>();
        }

        /// See project::Content::componentClassSettings.
        [[nodiscard]] const std::optional<project::ComponentClassSettings>& componentClassSettings() const noexcept { return content().componentClassSettings; }

        /// See project::Content::tuningProfiles.
        [[nodiscard]] const std::optional<project::TuningProfiles>& tuningProfiles() const noexcept { return content().tuningProfiles; }

        /// See project::Content::boardSettings.
        [[nodiscard]] const std::optional<project::BoardSettings>& boardSettings() const noexcept { return content().boardSettings; }

        /// See project::Content::pcbnewSettings.
        [[nodiscard]] const std::optional<project::PcbnewSettings>& pcbnewSettings() const noexcept { return content().pcbnewSettings; }

        /// See project::Content::workspace.
        [[nodiscard]] const std::optional<project::Workspace>& workspace() const noexcept { return content().workspace; }

        /// See project::Content::extra.
        [[nodiscard]] const Json& extra() const noexcept { return content().extra; }

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const project::Legacy& _legacy() const noexcept { return content()._legacy; }

        /// @name Net classes
        /// @{

        /// Every net class `net` belongs to under `net_settings`: those its explicit
        /// assignments name and those whose patterns it matches, once each, in priority
        /// order (highest priority first, ties by name).  A net no class is given to
        /// belongs to `Default` alone.  `Default` is not among them merely because it
        /// supplies a setting none of the others has: membership agrees with
        /// Board::nets(NetClass, Project) and Board::items(NetClass, Project).  Each
        /// names a class in netClasses(), but for `Default` when the project defines
        /// none and a class an assignment or pattern names without defining it.
        [[nodiscard]] std::vector<NetClass> netClasses(const NetName& net) const;

        /// The net's highest-priority class, netClasses(net).front(): the one to show
        /// as the net's class, and the first its settings come from.
        [[nodiscard]] NetClass primaryNetClass(const NetName& net) const;

        /// The name of the net's effective class, as KiCad shows it and as
        /// `${NET_CLASS(PAD-NUMBER)}` expands: the names of netClasses(net) joined with
        /// commas, `Default` appended where it supplies a required setting none of
        /// them has.  It is a display name, not a class: for a class, use
        /// primaryNetClass() or netClasses().
        [[nodiscard]] std::string effectiveNetClassName(const NetName& net) const;

        /// The net's settings as its classes resolve them, and the class each came
        /// from, under `net_settings`.  Without net settings, `Default` alone, with
        /// nothing resolved.
        [[nodiscard]] EffectiveNetClass effectiveNetClass(const NetName& net) const;

        /// The colour of a net: its own in `net_colors`, else its net class's `pcb_color`;
        /// a fully transparent one counts as none.  Red, green and blue are from 0 to 255.
        [[nodiscard]] std::optional<Color4f> netColour(const NetName& net) const;
        /// @}

        /// @name Reading and writing
        /// @{

        /// Parse JSON text (comments permitted) into a Project, strictly.
        [[nodiscard]] static Result<Project> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Project>> parse(std::string_view text, const ReadOptions& options);

        /// Interpret an already-parsed JSON document as a Project.
        [[nodiscard]] static Result<ReadResult<Project>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_pro".
        [[nodiscard]] static Result<Project> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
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

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        friend bool operator==(const Project& a, const Project& b) { return static_cast<const Document&>(a) == static_cast<const Document&>(b); }
        /// @}

    private:
        std::optional<std::filesystem::path> _path;
    };

    /// Changes a Project within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Project> : public detail::MutableBase<Project> {
    public:
        using MutableBase::MutableBase;

        /// Set project::Content::metadata.
        void setMetadata(std::optional<Metadata> value) { set(&project::Content::metadata, std::move(value)); }

        /// Set project::Content::textVariables.
        void setTextVariables(std::optional<StringMap> value) { set(&project::Content::textVariables, std::move(value)); }

        /// Set project::Content::librarySettings.
        void setLibrarySettings(std::optional<project::LibrarySettings> value) { set(&project::Content::librarySettings, std::move(value)); }

        /// Set project::Content::cvpcbSettings.
        void setCvpcbSettings(std::optional<project::CvpcbSettings> value) { set(&project::Content::cvpcbSettings, std::move(value)); }

        /// Set project::Content::schematicSettings.
        void setSchematicSettings(std::optional<project::SchematicSettings> value) { set(&project::Content::schematicSettings, std::move(value)); }

        /// Set project::Content::ercSettings.
        void setErcSettings(std::optional<project::ErcSettings> value) { set(&project::Content::ercSettings, std::move(value)); }

        /// Set project::Content::netSettings.
        void setNetSettings(std::optional<project::NetSettings> value) { set(&project::Content::netSettings, std::move(value)); }

        /// Set project::Content::componentClassSettings.
        void setComponentClassSettings(std::optional<project::ComponentClassSettings> value) {
            set(&project::Content::componentClassSettings, std::move(value));
        }

        /// Set project::Content::tuningProfiles.
        void setTuningProfiles(std::optional<project::TuningProfiles> value) { set(&project::Content::tuningProfiles, std::move(value)); }

        /// Set project::Content::boardSettings.
        void setBoardSettings(std::optional<project::BoardSettings> value) { set(&project::Content::boardSettings, std::move(value)); }

        /// Set project::Content::pcbnewSettings.
        void setPcbnewSettings(std::optional<project::PcbnewSettings> value) { set(&project::Content::pcbnewSettings, std::move(value)); }

        /// Set project::Content::workspace.
        void setWorkspace(std::optional<project::Workspace> value) { set(&project::Content::workspace, std::move(value)); }

        /// Set project::Content::extra.
        void setExtra(Json value) { set(&project::Content::extra, std::move(value)); }

        /// Replace the members kept from older files.
        void _setLegacy(project::Legacy value) { set(&project::Content::_legacy, std::move(value)); }
    };

    /// A shared Project.
    using ProjectPtr = std::shared_ptr<Project>;

}  // namespace qicad
