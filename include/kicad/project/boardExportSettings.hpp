// Board export settings of the project file (`board.ipc2581`,
// `board.idf_export`).  The conventions of Project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `board.ipc2581`
    struct Ipc2581Settings {
        std::optional<std::string> internalId;
        std::optional<std::string> mpn;
        std::optional<std::string> mfg;
        std::optional<std::string> distpn;
        std::optional<std::string> dist;
        std::optional<std::string> bomRev;
        std::optional<std::string> schRevision;
        std::optional<std::string> mode;
        std::optional<std::string> sections;
        std::optional<std::string> netNames;
        std::optional<std::string> refDes;
        std::optional<bool> customSections;
        Json extra = Json::object();

        friend bool operator==(const Ipc2581Settings&, const Ipc2581Settings&) = default;
    };

    /// `board.idf_export`
    struct IdfExportSettings {
        std::optional<std::int64_t> units;
        std::optional<std::int64_t> originMode;
        std::optional<double> userOriginX;
        std::optional<double> userOriginY;
        std::optional<bool> includeUnspecified;
        std::optional<bool> includeDnp;
        std::optional<bool> calculateHeightFromModels;
        std::optional<std::string> partNumberField;
        Json extra = Json::object();

        friend bool operator==(const IdfExportSettings&, const IdfExportSettings&) = default;
    };

}  // namespace kicad::project
