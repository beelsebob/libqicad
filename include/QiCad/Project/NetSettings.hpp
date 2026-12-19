/// @file
/// Net classes and net settings of the project file (`net_settings`).  The
/// conventions of Project.hpp apply.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// One element of `classes`: a net class.  A setting it leaves out is taken from a class of lower
    /// priority, in the end "Default".
    struct NetClass {
        std::string name;                              ///< Required.  The class named "Default" is the fallback.
        std::optional<std::int64_t> priority;          ///< `priority`: which class's settings count for a net in several.
        std::optional<std::string> schematicColor;     ///< `schematic_color`: the colour of its wires in a schematic.
        std::optional<std::string> pcbColor;           ///< `pcb_color`: the colour of its tracks on a board.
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
        std::optional<std::int64_t> lineStyle;         ///< `line_style`: the code of how its wires are drawn.
        std::optional<std::string> tuningProfile;      ///< `tuning_profile`: the tuning profile its tracks follow.
        Json extra = Json::object();                   ///< Members this library does not type, kept as read.

        friend bool operator==(const NetClass&, const NetClass&) = default;
    };

    /// `net_settings.netclass_patterns[]`
    struct NetClassPattern {
        NetClassPattern() = default;
        /// Put the nets that `text` matches in the class `netclass`.
        NetClassPattern(std::string text, std::string netclass, Json extra = Json::object());

        /// The pattern as written.  A net matches when it matches this text as a
        /// wildcard (`*`, `?`) or as a regular expression.
        std::string patternText;
        std::regex pattern;           ///< Compiled from patternText; matched against whole net names.
        std::string netclass;         ///< The class the nets it matches are in.
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        /// The regex matching patternText as a wildcard, in which only `*` and `?` are
        /// special, or as a regular expression in KiCad's advanced dialect when it is one,
        /// braces that do not form a numeric repetition count literal; matched against a
        /// net's whole name as the board holds it, `{slash}` and all.  *Patterns spelling a
        /// bus are not expanded to its members.
        static std::regex compile(const std::string& text);

        friend bool operator==(const NetClassPattern& a, const NetClassPattern& b) {
            return a.patternText == b.patternText && a.netclass == b.netclass && a.extra == b.extra;
        }
    };

    /// `net_settings`.  The four name-to-value maps (`net_colors`,
    /// `netclass_assignments`, `net_chain_classes`, `net_chain_netclasses`) may be
    /// written as `null`, meaning empty.  Such a map is read as an empty map and
    /// its member name recorded in `null_maps`; while it stays empty it is written
    /// back as `null`, and once it has entries it is written as an object.
    struct NetSettings {
        /// The maps that may be written as `null`.
        static constexpr std::array<std::string_view, 4> nullableMaps = {"net_colors", "netclass_assignments", "net_chain_classes", "net_chain_netclasses"};

        std::optional<Metadata> metadata;  ///< `meta`: the version of the schema it is in.
        std::vector<NetClass> classes;     ///< Names must be unique.
        /// Net name -> colour, written as `rgba(R, G, B, A)` (R, G, B 0-255; A 0-1).
        std::map<std::string, Color4f> netColors;
        /// Net or hierarchical net name -> net-class names.
        std::map<std::string, StringList> netclassAssignments;
        /// `netclass_patterns`: the classes nets are in by the pattern their names match, in order.
        std::vector<NetClassPattern> netclassPatterns;
        StringMap netChainClasses;     ///< Net chain -> component-class name.
        StringMap netChainNetclasses;  ///< Net chain -> net-class name.
        /// Map members read as `null` (each one of nullableMaps).
        std::set<std::string> nullMaps;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const NetSettings&, const NetSettings&) = default;
    };

}  // namespace qicad::project
