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
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/board_defaults.hpp"
#include "kicad/project/board_export_settings.hpp"
#include "kicad/project/board_settings.hpp"
#include "kicad/project/board_view_settings.hpp"
#include "kicad/project/component_class_settings.hpp"
#include "kicad/project/design_settings.hpp"
#include "kicad/project/erc_settings.hpp"
#include "kicad/project/legacy_entry.hpp"
#include "kicad/project/library_settings.hpp"
#include "kicad/project/net_settings.hpp"
#include "kicad/project/pcbnew_settings.hpp"
#include "kicad/project/schematic_settings.hpp"
#include "kicad/project/tuning_profiles.hpp"
#include "kicad/project/versions.hpp"

namespace kicad {

    /// A `.kicad_pro` document.
    struct Project {
        std::optional<Meta> meta;
        std::optional<std::vector<project::LegacyEntry>> sheets;  ///< Legacy; retain, need not create.
        std::optional<std::vector<project::LegacyEntry>> boards;  ///< Legacy; retain, need not create.
        std::optional<StringMap> text_variables;
        std::optional<project::LibrarySettings> libraries;
        std::optional<project::CvpcbSettings> cvpcb;
        std::optional<project::SchematicSettings> schematic;
        std::optional<project::ErcSettings> erc;
        std::optional<project::NetSettings> net_settings;
        std::optional<project::ComponentClassSettings> component_class_settings;
        std::optional<project::TuningProfiles> tuning_profiles;
        std::optional<Json> time_domain_parameters;  ///< Obsolete; retained verbatim.
        std::optional<project::BoardSettings> board;
        std::optional<project::PcbnewSettings> pcbnew;
        Json extra = Json::object();

        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        [[nodiscard]] static Project make_new();

        friend bool operator==(const Project&, const Project&) = default;
    };

}  // namespace kicad
