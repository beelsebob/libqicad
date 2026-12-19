/// @file
/// A full-screen menu of the settings of a board or schematic and its project,
/// for `qicad boardSetting interact` and `qicad schematicSetting interact`:
/// the settings level by level as `ls` lists them, each edited in place.  The
/// menu reads keys from a KeySource and draws on a Screen, so that it can be
/// driven by a script as well as by the terminal (MenuTerminal, Terminal.hpp).
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Settings.hpp"
#include "Terminal.hpp"

namespace qicad::tool {

    /// What the menu edits: the settings of a document and its project.
    struct SettingsSource {
        /// What is being edited, for the menu's title.
        std::string title;
        /// What settings there are, as Board::settingDescriptions() says: those
        /// whose names end in `*` say where entries may be added.
        std::vector<SettingDescription> descriptions;
        /// Every setting, as Board::settings() lists them.
        std::function<std::vector<Setting>()> settings;
        /// Sets one, or with no value unsets it, as Board::setSetting() does.
        std::function<Result<void>(const std::string& name, const std::optional<Json>& value)> set;
        /// Undoes or redoes the last change to the file `file`.
        std::function<bool(SettingFile file)> undo;
        std::function<bool(SettingFile file)> redo;
        /// Whether anything differs from what was last saved.
        std::function<bool()> modified;
        /// Writes what differs; says what was written.
        std::function<Result<std::string>()> save;
        /// Completes the description of a setting not yet there, an entry
        /// being added: the names of net classes, say, it may be given.  None
        /// leaves it as it is.
        std::function<void(SettingDescription&)> complete = {};
    };

    /// Runs the menu on `source` until it is quit or the keys end.  Returns
    /// whether it was left with changes not saved.
    bool runSettingsMenu(SettingsSource& source, KeySource& keys, Screen& screen);

}  // namespace qicad::tool
