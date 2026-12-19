/// @file
/// Board export settings of the project file (`board.ipc2581`,
/// `board.idf_export`).  The conventions of Project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `board.ipc2581`
    struct Ipc2581Settings {
        std::optional<std::string> internalId;              ///< `internal_id`: the field holding a part's internal identifier.
        std::optional<std::string> manufacturerPartNumber;  ///< `mpn`: the field holding a part's manufacturer part number.
        std::optional<std::string> manufacturer;            ///< `mfg`: the field holding a part's manufacturer.
        std::optional<std::string> distributorPartNumber;   ///< `distpn`: the field holding a part's distributor part number.
        std::optional<std::string> dist;                    ///< `dist`: the field holding a part's distributor.
        std::optional<std::string> bomRevision;             ///< `bom_rev`: the revision of the bill of materials.
        std::optional<std::string> schematicRevision;       ///< `sch_revision`: the revision of the schematic.
        std::optional<std::string> mode;                    ///< `mode`: the mode of the file.
        std::optional<std::string> sections;                ///< `sections`: the sections the file has.
        std::optional<std::string> netNames;                ///< `net_names`: how nets are named.
        std::optional<std::string> referenceDesignator;     ///< `ref_des`: how components are named.
        std::optional<bool> customSections;                 ///< `custom_sections`: whether `sections` is used in place of what the mode has.
        Json extra = Json::object();                        ///< Members this library does not type, kept as read.

        friend bool operator==(const Ipc2581Settings&, const Ipc2581Settings&) = default;
    };

    /// `board.idf_export`
    struct IdfExportSettings {
        std::optional<std::int64_t> units;       ///< `units`: the code of the unit the files are in.
        std::optional<std::int64_t> originMode;  ///< `origin_mode`: the code of where coordinates are measured from.
        std::optional<double> userOriginX;       ///< `user_origin_x`: the x of an origin the user gives.
        std::optional<double> userOriginY;       ///< `user_origin_y`: the y of an origin the user gives.
        std::optional<bool> includeUnspecified;  ///< `include_unspecified`: whether footprints of no stated mounting type are included.
        std::optional<bool> includeDnp;          ///< `include_dnp`: whether footprints marked do not populate are included.
        /// `calculate_height_from_models`: whether a part's height is taken from its 3D models.
        std::optional<bool> calculateHeightFromModels;
        std::optional<std::string> partNumberField;  ///< `part_number_field`: the field holding a part's number.
        Json extra = Json::object();                 ///< Members this library does not type, kept as read.

        friend bool operator==(const IdfExportSettings&, const IdfExportSettings&) = default;
    };

}  // namespace qicad::project
