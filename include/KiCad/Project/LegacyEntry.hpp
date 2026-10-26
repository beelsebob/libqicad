// Legacy project-manager entries of the project file (`sheets`, `boards`).  The
// conventions of Project.hpp apply.
#pragma once

#include <string>

#include "KiCad/Common.hpp"

namespace kicad::project {

    /// Legacy project-manager entry (`sheets[]`, `boards[]`): `[uuid, name]`.
    struct LegacyEntry {
        Uuid uuid;
        std::string name;

        friend bool operator==(const LegacyEntry&, const LegacyEntry&) = default;
    };

}  // namespace kicad::project
