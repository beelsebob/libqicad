// PCB-editor settings of the project file (`pcbnew`).  The conventions of
// project.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad::project {

    struct FindByProperties {
        std::optional<StringList> recent_queries;
        Json extra = Json::object();

        friend bool operator==(const FindByProperties&, const FindByProperties&) = default;
    };

    /// `pcbnew.last_paths` (convenience state only).
    struct PcbnewLastPaths {
        std::optional<std::string> netlist;
        std::optional<std::string> idf;
        std::optional<std::string> vrml;
        std::optional<std::string> specctra_dsn;
        std::optional<std::string> plot;
        std::optional<std::string> step;
        Json extra = Json::object();

        friend bool operator==(const PcbnewLastPaths&, const PcbnewLastPaths&) = default;
    };

    struct PcbnewSettings {
        std::optional<std::string> page_layout_descr_file;
        std::optional<FindByProperties> find_by_properties;
        std::optional<PcbnewLastPaths> last_paths;
        Json extra = Json::object();

        friend bool operator==(const PcbnewSettings&, const PcbnewSettings&) = default;
    };

}  // namespace kicad::project
