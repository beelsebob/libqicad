// Component-class settings of the project file (`component_class_settings`).
// The conventions of project.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::project {

    enum class ConditionsOperator {
        All,  ///< "ALL"
        Any,  ///< "ANY"
    };

    enum class ConditionKind {
        Reference,       ///< "REFERENCE"
        Footprint,       ///< "FOOTPRINT"
        Side,            ///< "SIDE"
        Rotation,        ///< "ROTATION"
        FootprintField,  ///< "FOOTPRINT_FIELD"
        Custom,          ///< "CUSTOM"
        SheetName,       ///< "SHEET_NAME"
    };

    [[nodiscard]] std::string_view to_string(ConditionKind kind) noexcept;

    /// One member of an assignment's `conditions` object.  The member name is
    /// the kind, optionally followed by "-" and a decimal suffix used to
    /// distinguish duplicate kinds (e.g. "REFERENCE-1").
    struct ComponentClassCondition {
        ConditionKind kind = ConditionKind::Reference;
        std::string suffix;  ///< Empty, or one or more decimal digits.
        std::optional<std::string> primary;
        std::optional<std::string> secondary;
        Json extra = Json::object();

        /// The JSON member name for this condition.
        [[nodiscard]] std::string key() const;

        friend bool operator==(const ComponentClassCondition&, const ComponentClassCondition&) = default;
    };

    struct ComponentClassAssignment {
        std::optional<std::string> component_class;
        std::optional<ConditionsOperator> conditions_operator;
        /// Member keys (see ComponentClassCondition::key) must be unique.
        std::optional<std::vector<ComponentClassCondition>> conditions;
        Json extra = Json::object();

        friend bool operator==(const ComponentClassAssignment&, const ComponentClassAssignment&) = default;
    };

    struct SheetComponentClasses {
        std::optional<bool> enabled;
        Json extra = Json::object();

        friend bool operator==(const SheetComponentClasses&, const SheetComponentClasses&) = default;
    };

    struct ComponentClassSettings {
        std::optional<Meta> meta;
        std::optional<SheetComponentClasses> sheet_component_classes;
        std::optional<std::vector<ComponentClassAssignment>> assignments;
        Json extra = Json::object();

        friend bool operator==(const ComponentClassSettings&, const ComponentClassSettings&) = default;
    };

}  // namespace kicad::project
