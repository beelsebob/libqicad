// Legacy project-manager entries of the project file (`sheets`, `boards`).  The
// conventions of project.hpp apply.
#pragma once

#include <string>

#include "kicad/common.hpp"

namespace kicad::project {

    /// Legacy project-manager entry (`sheets[]`, `boards[]`): `[uuid, name]`.
    struct LegacyEntry {
        Uuid uuid;
        std::string name;

        friend bool operator==(const LegacyEntry&, const LegacyEntry&) = default;
    };

}  // namespace kicad::project
