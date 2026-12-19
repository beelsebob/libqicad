/// @file
/// PCB-editor settings of the project file (`pcbnew`).  The conventions of
/// Project.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `find_by_properties`: what the search by properties keeps.
    struct FindByProperties {
        StringList recentQueries;     ///< `recent_queries`: the queries made last.
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const FindByProperties&, const FindByProperties&) = default;
    };

    /// `pcbnew.last_paths` (convenience state only).
    struct PcbnewLastPaths {
        std::optional<std::string> netlist;      ///< `netlist`: the netlist last read.
        std::optional<std::string> idf;          ///< `idf`: the IDF file last written.
        std::optional<std::string> vrml;         ///< `vrml`: the VRML file last written.
        std::optional<std::string> specctraDsn;  ///< `specctra_dsn`: the Specctra DSN file last written.
        std::optional<std::string> plot;         ///< `plot`: where plots were last written.
        std::optional<std::string> step;         ///< `step`: the STEP file last written.
        Json extra = Json::object();             ///< Members this library does not type, kept as read.

        friend bool operator==(const PcbnewLastPaths&, const PcbnewLastPaths&) = default;
    };

    /// `pcbnew`: what the board editor keeps.
    struct PcbnewSettings {
        std::optional<std::string> pageLayoutDescriptionFile;  ///< `page_layout_descr_file`: the worksheet its pages are drawn on.
        std::optional<FindByProperties> findByProperties;      ///< `find_by_properties`: what the search by properties keeps.
        std::optional<PcbnewLastPaths> lastPaths;              ///< `last_paths`: the files last read and written.
        Json extra = Json::object();                           ///< Members this library does not type, kept as read.

        friend bool operator==(const PcbnewSettings&, const PcbnewSettings&) = default;
    };

}  // namespace qicad::project
