/// @file
/// Component-class settings of the project file (`component_class_settings`).
/// The conventions of Project.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// Whether a footprint must meet every condition or any one.
    enum class ConditionsOperator {
        All,  ///< "ALL"
        Any,  ///< "ANY"
    };

    /// What a condition compares.
    enum class ConditionKind {
        Reference,       ///< "REFERENCE"
        Footprint,       ///< "FOOTPRINT"
        Side,            ///< "SIDE"
        Rotation,        ///< "ROTATION"
        FootprintField,  ///< "FOOTPRINT_FIELD"
        Custom,          ///< "CUSTOM"
        SheetName,       ///< "SHEET_NAME"
    };

    /// The name a file spells it with: `REFERENCE` and so on.
    [[nodiscard]] std::string_view to_string(ConditionKind kind) noexcept;

    /// One member of an assignment's `conditions` object.  The member name is
    /// the kind, optionally followed by "-" and a decimal suffix used to
    /// distinguish duplicate kinds (e.g. "REFERENCE-1").
    struct ComponentClassCondition {
        ConditionKind kind = ConditionKind::Reference;  ///< What it compares.
        std::string suffix;                             ///< Empty, or one or more decimal digits.
        std::optional<std::string> primary;             ///< `primary`: what it is compared with, or for FootprintField the field's name.
        std::optional<std::string> secondary;           ///< `secondary`: for FootprintField, the value the field must have.
        Json extra = Json::object();                    ///< Members this library does not type, kept as read.

        /// The JSON member name for this condition.
        [[nodiscard]] std::string key() const;

        friend bool operator==(const ComponentClassCondition&, const ComponentClassCondition&) = default;
    };

    /// One element of `assignments`: the footprints that are put in a component class.
    struct ComponentClassAssignment {
        std::optional<std::string> componentClass;  ///< `component_class`: the class they are put in.
        /// `conditions_operator`: whether they must meet every condition or any one.
        std::optional<ConditionsOperator> conditionsOperator;
        /// Member keys (see ComponentClassCondition::key) must be unique.
        std::vector<ComponentClassCondition> conditions;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const ComponentClassAssignment&, const ComponentClassAssignment&) = default;
    };

    /// `sheet_component_classes`: a component class for each sheet.
    struct SheetComponentClasses {
        std::optional<bool> enabled;  ///< `enabled`: whether each footprint is put in a class named for its sheet.
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const SheetComponentClasses&, const SheetComponentClasses&) = default;
    };

    /// `component_class_settings`: what puts footprints in component classes.
    struct ComponentClassSettings {
        std::optional<Metadata> metadata;                            ///< `meta`: the version of the schema it is in.
        std::optional<SheetComponentClasses> sheetComponentClasses;  ///< `sheet_component_classes`: a component class for each sheet.
        std::vector<ComponentClassAssignment> assignments;           ///< `assignments`: the footprints put in classes by conditions.
        Json extra = Json::object();                                 ///< Members this library does not type, kept as read.

        friend bool operator==(const ComponentClassSettings&, const ComponentClassSettings&) = default;
    };

}  // namespace qicad::project
