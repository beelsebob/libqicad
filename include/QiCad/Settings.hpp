/// @file
/// Board and schematic settings by name.
///
/// A board or schematic is configured partly in its own file and partly in its
/// project's, as `docs/Project File Format.md` ("Where board and schematic
/// settings are stored") divides them.  Board::settings() and
/// Schematic::settings() gather both under one set of names, each the path to
/// the setting in the file that owns it, its members joined with `.`:
///
///   setup.pad_to_mask_clearance                   the board's `setup` (.kicad_pcb)
///   title_block.rev                               the board's or schematic's title block
///   board.design_settings.rules.min_clearance     the project's `board` group (.kicad_pro)
///   schematic.connection_grid_size                the project's `schematic` group
///   erc.rule_severities.pin_not_connected         one entry of a map
///
/// A setting is changed in the file that owns it: Board::setSetting() changes
/// the board, or the project given it, and never moves a setting between them.
/// The per-user files (`.kicad_prl`, the user's application preferences) are
/// not among them.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad {

    /// The file a setting is stored in.
    enum class SettingFile {
        Board,      ///< The `.kicad_pcb`.
        Schematic,  ///< The `.kicad_sch`.
        Project,    ///< The `.kicad_pro`.
    };

    /// The values a setting takes, as JSON.
    enum class SettingType {
        Boolean,  ///< true or false.
        Integer,  ///< A whole number.
        Real,     ///< Any number.
        String,   ///< A string.
        Point,    ///< `[X, Y]`, two numbers.
        Colour,   ///< A string naming a colour: `rgba(R, G, B, A)`, `#RRGGBBAA`, ... as the file holds it.
        Value,    ///< Any JSON value: a list or a group of members, as the file holds it.
    };

    /// What the file is called, for a person to read.
    [[nodiscard]] std::string_view to_string(SettingFile file) noexcept;
    /// What the type is called, for a person to read.
    [[nodiscard]] std::string_view to_string(SettingType type) noexcept;

    /// What a setting is.
    struct SettingDescription {
        /// Its name, the path to it in its file (see above).  In a description
        /// from settingDescriptions(), a `*` stands for an entry of a map or list
        /// (`text_variables.*`, `layers.*.type`), each setting of which is named
        /// by putting the entry's key or name, dots and all, in its place; and a
        /// `#` for an entry of a list by its place in it, from 1
        /// (`board.design_settings.via_dimensions.#.drill`).  Where a name ends
        /// in one, entries may be added: a new key, or the number after the
        /// last; and any entry of a list or map in the project may be removed,
        /// by unsetting the entry itself (`...via_dimensions.2`).
        std::string name;
        /// The members of `name`, in order: those it is joined from, a map's
        /// key, dots and all, being one (`text_variables`, `A.B`).
        std::vector<std::string> path;
        SettingFile file = SettingFile::Project;  ///< The file it is in.
        SettingType type = SettingType::Value;    ///< The type of its value.
        /// The unit of a number: `mm`, `mils`, `degrees`, `nm`, `mm²`; empty for
        /// none.
        std::string unit;
        /// What it does, in a line.
        std::string description;
        /// What an absent setting means, where the documentation says.
        std::optional<Json> defaultValue;
        /// The values a string setting may have, when they are few; empty when
        /// it may have any.
        std::vector<std::string> choices;
        /// For a setting of an entry of a map or list, the pattern its name fits.
        /// It has `*` or `#`, as `layers.*.type`; it is empty for any other setting.
        std::string pattern;
        /// What a setting with `choices` is, its values being of a kind of their
        /// own (`severity`, `layer type`, `line style`); empty for any other.
        std::string kind = {};
        /// What each of `choices` is stored as, for a setting that stores a
        /// number for each (`line_style`: -1 for `default`, 0 for `solid`, ...);
        /// empty where a choice is stored as its name.
        std::vector<Json> choiceValues = {};
        /// Whether a value `choices` does not list may be given too: they are
        /// then the names the project has (its net classes, its tuning
        /// profiles), not all a setting may name.
        bool openChoices = false;

        /// What its values are: its kind, or else its type (`severity`, `real`).
        [[nodiscard]] std::string typeName() const { return kind.empty() ? std::string(to_string(type)) : kind; }

        friend bool operator==(const SettingDescription&, const SettingDescription&) = default;
    };

    /// A setting and its value.
    struct Setting {
        SettingDescription description;  ///< What the setting is.
        /// The value stored; none when the setting is absent (or there is no
        /// project to hold it).
        std::optional<Json> value;

        /// What the setting is in effect: its value, else its default.
        [[nodiscard]] std::optional<Json> effectiveValue() const { return value ? value : description.defaultValue; }

        friend bool operator==(const Setting&, const Setting&) = default;
    };

    /// The value of a setting of `type` written as `text`: `true`, `false`,
    /// `yes` or `no` for a Boolean; a number for a number; the text itself for a
    /// String; `X,Y` (or JSON) for a Point; and JSON for a Value.  Fails with
    /// ErrorCode::InvalidValue when the text is not one.
    [[nodiscard]] Result<Json> parseSettingValue(SettingType type, std::string_view text);

    /// Reads `text` as a value of `description`: one of its choices by name,
    /// else as parseSettingValue() reads its type.
    [[nodiscard]] Result<Json> parseSettingValue(const SettingDescription& description, std::string_view text);

    /// The name of the choice `value` is, if it is one of `description`'s.
    [[nodiscard]] std::optional<std::string> choiceName(const SettingDescription& description, const Json& value);

    /// A friendly name for the setting or group `name`, if it has one.  It is
    /// given by its pattern (`layers.*.type`, `net_settings.classes`) or, for
    /// one a pattern covers with a name of its own, by that
    /// (`setup.pcbplotparams`); none where there is none, as for a key (a
    /// layer's, a net class's) itself.
    [[nodiscard]] std::optional<std::string_view> settingLabel(std::string_view name);

    class Project;

    /// Gives a setting that names an entry of the project (`net class`,
    /// `tuning profile`) the names the project has as its `choices`; any
    /// other is left as it is.  Settings listed or read have them already.
    void addProjectChoices(SettingDescription& description, const Project* project);

    /// `value` as it is stored: the name of a choice stored as a number, as
    /// its number; anything else as it is.
    [[nodiscard]] std::optional<Json> storedChoice(const SettingDescription& description, const std::optional<Json>& value);

    /// `value` as parseSettingValue() would read it back: a string as itself,
    /// anything else as compact JSON.
    [[nodiscard]] std::string settingText(const Json& value);

}  // namespace qicad
