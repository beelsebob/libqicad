// Legacy project-manager entries of the project file (`sheets`, `boards`).  The
// conventions of Project.hpp apply.
#pragma once

#include <string>

#include "QiCad/Common.hpp"

namespace qicad::project {

    /// Legacy project-manager entry (`sheets[]`, `boards[]`): `[uuid, name]`.
    struct LegacyEntry {
        Uuid uuid;
        std::string name;

        friend bool operator==(const LegacyEntry&, const LegacyEntry&) = default;
    };

}  // namespace qicad::project
