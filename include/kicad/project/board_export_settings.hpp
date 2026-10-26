// Board export settings of the project file (`board.ipc2581`,
// `board.idf_export`).  The conventions of project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `board.ipc2581`
    struct Ipc2581Settings {
        std::optional<std::string> internal_id;
        std::optional<std::string> mpn;
        std::optional<std::string> mfg;
        std::optional<std::string> distpn;
        std::optional<std::string> dist;
        std::optional<std::string> bom_rev;
        std::optional<std::string> sch_revision;
        std::optional<std::string> mode;
        std::optional<std::string> sections;
        std::optional<std::string> net_names;
        std::optional<std::string> ref_des;
        std::optional<bool> custom_sections;
        Json extra = Json::object();

        friend bool operator==(const Ipc2581Settings&, const Ipc2581Settings&) = default;
    };

    /// `board.idf_export`
    struct IdfExportSettings {
        std::optional<std::int64_t> units;
        std::optional<std::int64_t> origin_mode;
        std::optional<double> user_origin_x;
        std::optional<double> user_origin_y;
        std::optional<bool> include_unspecified;
        std::optional<bool> include_dnp;
        std::optional<bool> calculate_height_from_models;
        std::optional<std::string> part_number_field;
        Json extra = Json::object();

        friend bool operator==(const IdfExportSettings&, const IdfExportSettings&) = default;
    };

}  // namespace kicad::project
