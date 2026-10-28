// Git integration preferences of the local project state file (`git`).  The
// conventions of Project.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"

namespace kicad::localState {

    /// `git`: Git integration preferences.  May contain sensitive local
    /// configuration; see WriteOptions::omitGitSettings.
    struct GitSettings {
        /// Every member other than `integration_disabled`: preference strings.
        StringMap preferences;
        std::optional<bool> integrationDisabled;
        Json extra = Json::object();

        friend bool operator==(const GitSettings&, const GitSettings&) = default;
    };

}  // namespace kicad::localState
