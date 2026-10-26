// Git integration preferences of the local project state file (`git`).  The
// conventions of project.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"

namespace kicad::local_state {

    /// `git`: Git integration preferences.  May contain sensitive local
    /// configuration; see WriteOptions::omit_git_settings.
    struct GitSettings {
        /// Every member other than `integration_disabled`: preference strings.
        StringMap preferences;
        std::optional<bool> integration_disabled;
        Json extra = Json::object();

        friend bool operator==(const GitSettings&, const GitSettings&) = default;
    };

}  // namespace kicad::local_state
