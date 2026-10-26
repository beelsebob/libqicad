// Net classes and net settings of the project file (`net_settings`).  The
// conventions of project.hpp apply.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::project {

    struct NetClass {
        std::string name;  ///< Required.  The class named "Default" is the fallback.
        std::optional<std::int64_t> priority;
        std::optional<std::string> schematic_color;
        std::optional<std::string> pcb_color;
        std::optional<double> clearance;          ///< mm
        std::optional<double> track_width;        ///< mm
        std::optional<double> via_diameter;       ///< mm
        std::optional<double> via_drill;          ///< mm
        std::optional<double> microvia_diameter;  ///< mm
        std::optional<double> microvia_drill;     ///< mm
        std::optional<double> diff_pair_width;    ///< mm
        std::optional<double> diff_pair_gap;      ///< mm
        std::optional<double> diff_pair_via_gap;  ///< mm
        std::optional<double> wire_width;         ///< mils
        std::optional<double> bus_width;          ///< mils
        std::optional<std::int64_t> line_style;
        std::optional<std::string> tuning_profile;
        Json extra = Json::object();

        friend bool operator==(const NetClass&, const NetClass&) = default;
    };

    /// `net_settings.netclass_patterns[]`
    struct NetClassPattern {
        std::optional<std::string> pattern;
        std::optional<std::string> netclass;
        Json extra = Json::object();

        friend bool operator==(const NetClassPattern&, const NetClassPattern&) = default;
    };

    /// `net_settings`.  The four name-to-value maps (`net_colors`,
    /// `netclass_assignments`, `net_chain_classes`, `net_chain_netclasses`) may be
    /// written as `null`, meaning empty.  Such a map is read as an empty map and
    /// its member name recorded in `null_maps`; while it stays empty it is written
    /// back as `null`, and once it has entries it is written as an object.
    struct NetSettings {
        static constexpr std::array<std::string_view, 4> nullable_maps = {"net_colors", "netclass_assignments", "net_chain_classes", "net_chain_netclasses"};

        std::optional<Meta> meta;
        std::optional<std::vector<NetClass>> classes;  ///< Names must be unique.
        std::optional<StringMap> net_colors;           ///< Net name -> colour string.
        /// Net or hierarchical net name -> net-class names.
        std::optional<std::map<std::string, StringList>> netclass_assignments;
        std::optional<std::vector<NetClassPattern>> netclass_patterns;
        std::optional<StringMap> net_chain_classes;     ///< Net chain -> component-class name.
        std::optional<StringMap> net_chain_netclasses;  ///< Net chain -> net-class name.
        /// Map members read as `null` (each one of nullable_maps).
        std::set<std::string> null_maps;
        Json extra = Json::object();

        friend bool operator==(const NetSettings&, const NetSettings&) = default;
    };

}  // namespace kicad::project
