// Data model of the portable KiCad project file (`*.kicad_pro`).
//
// Conventions used throughout the model:
//  * Every member the format declares optional is a std::optional; an absent
//    value has the application's default meaning and is not written.
//  * Every object carries `extra`, a JSON object holding members this library
//    does not interpret.  They are written back unchanged so that documents
//    from newer producers survive a read/write cycle.  Typed members take
//    precedence over an `extra` member of the same name when writing.
//  * Lengths are millimetres unless the member says otherwise; delays are
//    picoseconds.
#pragma once

#include <optional>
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
#include "kicad/project/legacyEntry.hpp"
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

        [[nodiscard]] const std::optional<Meta>& meta() const noexcept { return _meta; }

        [[nodiscard]] std::optional<Meta>& meta() noexcept { return _meta; }

        void setMeta(std::optional<Meta> value) { _meta = std::move(value); }

        /// Legacy; retain, need not create.
        [[nodiscard]] const std::optional<std::vector<project::LegacyEntry>>& sheets() const noexcept { return _sheets; }

        [[nodiscard]] std::optional<std::vector<project::LegacyEntry>>& sheets() noexcept { return _sheets; }

        void setSheets(std::optional<std::vector<project::LegacyEntry>> value) { _sheets = std::move(value); }

        /// Legacy; retain, need not create.
        [[nodiscard]] const std::optional<std::vector<project::LegacyEntry>>& boards() const noexcept { return _boards; }

        [[nodiscard]] std::optional<std::vector<project::LegacyEntry>>& boards() noexcept { return _boards; }

        void setBoards(std::optional<std::vector<project::LegacyEntry>> value) { _boards = std::move(value); }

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

        /// Obsolete; retained verbatim.
        [[nodiscard]] const std::optional<Json>& timeDomainParameters() const noexcept { return _timeDomainParameters; }

        [[nodiscard]] std::optional<Json>& timeDomainParameters() noexcept { return _timeDomainParameters; }

        void setTimeDomainParameters(std::optional<Json> value) { _timeDomainParameters = std::move(value); }

        [[nodiscard]] const std::optional<project::BoardSettings>& board() const noexcept { return _board; }

        [[nodiscard]] std::optional<project::BoardSettings>& board() noexcept { return _board; }

        void setBoard(std::optional<project::BoardSettings> value) { _board = std::move(value); }

        [[nodiscard]] const std::optional<project::PcbnewSettings>& pcbnew() const noexcept { return _pcbnew; }

        [[nodiscard]] std::optional<project::PcbnewSettings>& pcbnew() noexcept { return _pcbnew; }

        void setPcbnew(std::optional<project::PcbnewSettings> value) { _pcbnew = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        friend bool operator==(const Project&, const Project&) = default;

    private:
        explicit Project(detail::Blank) {}

        std::optional<Meta> _meta;
        std::optional<std::vector<project::LegacyEntry>> _sheets;
        std::optional<std::vector<project::LegacyEntry>> _boards;
        std::optional<StringMap> _textVariables;
        std::optional<project::LibrarySettings> _libraries;
        std::optional<project::CvpcbSettings> _cvpcb;
        std::optional<project::SchematicSettings> _schematic;
        std::optional<project::ErcSettings> _erc;
        std::optional<project::NetSettings> _netSettings;
        std::optional<project::ComponentClassSettings> _componentClassSettings;
        std::optional<project::TuningProfiles> _tuningProfiles;
        std::optional<Json> _timeDomainParameters;
        std::optional<project::BoardSettings> _board;
        std::optional<project::PcbnewSettings> _pcbnew;
        Json _extra = Json::object();

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
