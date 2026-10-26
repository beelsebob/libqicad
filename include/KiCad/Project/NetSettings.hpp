// Net classes and net settings of the project file (`net_settings`).  The
// conventions of Project.hpp apply.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Common.hpp"

namespace kicad::project {

    struct NetClass {
        std::string name;  ///< Required.  The class named "Default" is the fallback.
        std::optional<std::int64_t> priority;
        std::optional<std::string> schematicColor;
        std::optional<std::string> pcbColor;
        std::optional<double> clearance;               ///< mm
        std::optional<double> trackWidth;              ///< mm
        std::optional<double> viaDiameter;             ///< mm
        std::optional<double> viaDrill;                ///< mm
        std::optional<double> microviaDiameter;        ///< mm
        std::optional<double> microviaDrill;           ///< mm
        std::optional<double> differentialPairWidth;   ///< mm
        std::optional<double> differentialPairGap;     ///< mm
        std::optional<double> differentialPairViaGap;  ///< mm
        std::optional<double> wireWidth;               ///< mils
        std::optional<double> busWidth;                ///< mils
        std::optional<std::int64_t> lineStyle;
        std::optional<std::string> tuningProfile;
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
        static constexpr std::array<std::string_view, 4> nullableMaps = {"net_colors", "netclass_assignments", "net_chain_classes", "net_chain_netclasses"};

        std::optional<Metadata> metadata;
        std::vector<NetClass> classes;       ///< Names must be unique.
        std::optional<StringMap> netColors;  ///< Net name -> colour string.
        /// Net or hierarchical net name -> net-class names.
        std::optional<std::map<std::string, StringList>> netclassAssignments;
        std::vector<NetClassPattern> netclassPatterns;
        std::optional<StringMap> netChainClasses;     ///< Net chain -> component-class name.
        std::optional<StringMap> netChainNetclasses;  ///< Net chain -> net-class name.
        /// Map members read as `null` (each one of nullableMaps).
        std::set<std::string> nullMaps;
        Json extra = Json::object();

        friend bool operator==(const NetSettings&, const NetSettings&) = default;
    };

}  // namespace kicad::project
