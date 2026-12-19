/// @file
/// Git integration preferences of the local project state file (`git`).  The
/// conventions of Project.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::localState {

    /// `git`: Git integration preferences.  May contain sensitive local
    /// configuration; see WriteOptions::omitGitSettings.
    struct GitSettings {
        /// Every member other than `integration_disabled`: preference strings.
        StringMap preferences;
        std::optional<bool> integrationDisabled;  ///< `integration_disabled`: whether Git integration is switched off.
        Json extra = Json::object();              ///< Members this library does not type, kept as read.

        friend bool operator==(const GitSettings&, const GitSettings&) = default;
    };

}  // namespace qicad::localState
