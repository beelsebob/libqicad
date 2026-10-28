// PCB-editor settings of the project file (`pcbnew`).  The conventions of
// Project.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"

namespace kicad::project {

    struct FindByProperties {
        StringList recentQueries;
        Json extra = Json::object();

        friend bool operator==(const FindByProperties&, const FindByProperties&) = default;
    };

    /// `pcbnew.last_paths` (convenience state only).
    struct PcbnewLastPaths {
        std::optional<std::string> netlist;
        std::optional<std::string> idf;
        std::optional<std::string> vrml;
        std::optional<std::string> specctraDsn;
        std::optional<std::string> plot;
        std::optional<std::string> step;
        Json extra = Json::object();

        friend bool operator==(const PcbnewLastPaths&, const PcbnewLastPaths&) = default;
    };

    struct PcbnewSettings {
        std::optional<std::string> pageLayoutDescriptionFile;
        std::optional<FindByProperties> findByProperties;
        std::optional<PcbnewLastPaths> lastPaths;
        Json extra = Json::object();

        friend bool operator==(const PcbnewSettings&, const PcbnewSettings&) = default;
    };

}  // namespace kicad::project
