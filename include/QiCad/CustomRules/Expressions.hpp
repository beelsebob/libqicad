/// @file
/// Checking and analysing design-rule condition, assertion and value
/// expressions.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/CustomRules/Constraint.hpp"

namespace qicad::customRules {

    /// What a valid condition or assertion expression refers to.
    struct ExpressionInfo {
        /// The expression names `B` (including `B.Parent`).
        bool refersToB = false;
        /// The expression names the pair object `AB`.
        bool refersToAb = false;
        /// A string literal contains an unexpanded `${...}` text variable (other
        /// than a `${Class:name}` selector), so its meaning is not yet known.
        bool hasTextVariables = false;
        /// Findings KiCad accepts but a strict semantic validator may report,
        /// each starting "column N: ": function calls whose arguments do not
        /// match the documented signature, deprecated function spellings,
        /// comparisons or arithmetic with unlike units.
        std::vector<std::string> warnings;

        friend bool operator==(const ExpressionInfo&, const ExpressionInfo&) = default;
    };

    /// Check the syntax of a condition or assertion expression (the text of the
    /// quoted string, after the file's escapes are decoded) and its names (`A`,
    /// `B`, `AB`, `L`, `L.Layer`, `A.Parent`, `B.Parent`, registered functions,
    /// units).  Text variables must already be expanded: `$` is only valid
    /// inside a single-quoted string.  A `${Class:name}` selector selects
    /// footprints in an argument of memberOfFootprint or a courtyard function;
    /// in any other string it is literal text.  Function arguments are not checked, as KiCad does not check
    /// them statically; mismatches are listed in `warnings`.  An empty or blank
    /// expression is valid (unconditional).
    [[nodiscard]] Result<ExpressionInfo> checkExpression(std::string_view expression);

    /// What a value measures.
    enum class Dimension {
        None,    ///< A plain number.
        Length,  ///< Millimetres (mm, mil, in).
        Time,    ///< Picoseconds (fs, ps).
        Angle,   ///< Degrees (deg).
    };

    /// What a constraint value expression computes.
    struct ValueInfo {
        /// The result is numeric.  Strings, comparisons, Booleans, properties,
        /// functions, `null` and text variables are accepted but not numeric.
        bool numeric = false;
        /// The dimension of a numeric result; std::nullopt when it is not one of
        /// the four (e.g. a length squared) or cannot be told (unlike units were
        /// combined).
        std::optional<Dimension> dimension;
        /// The value in the dimension's unit; std::nullopt when it cannot be
        /// determined (not numeric, units inferred for a bare number, or the
        /// dimension is unknown).
        std::optional<double> value;
        /// Some number carries a unit; some carries a time unit (fs, ps).
        bool usesUnits = false;
        bool usesTimeUnits = false;  ///< Whether some number carries a time unit (fs, ps).
        /// A bare number is added to or subtracted from a quantity with units,
        /// so the evaluator infers its unit (not reliably).
        bool infersUnits = false;
        /// Quantities with unlike units are added, subtracted or compared.
        bool mixesDimensions = false;
        /// The whole expression is one unscaled number such as `0`, `1.5`, `(1)`
        /// or `+1`.  Unary minus adds an operand, so `-1` is not a lone number.
        bool loneNumber = false;
        /// As ExpressionInfo::hasTextVariables.
        bool hasTextVariables = false;
        /// As ExpressionInfo::warnings.
        std::vector<std::string> warnings;

        friend bool operator==(const ValueInfo&, const ValueInfo&) = default;
    };

    /// Analyse a value expression such as "0.2mm", "5mil", "1.5mm + 2mm" or
    /// "(1mm + 2mm) * 2": numbers start with a digit and have no exponent; units
    /// are mm, mil, in, deg, fs and ps (lower case).  Fails only on syntax errors
    /// and unknown names.
    [[nodiscard]] Result<ValueInfo> analyzeValue(std::string_view expression);

    /// Check a value expression for a numeric constraint type as KiCad's reader
    /// does: unitless types refuse every unit, an angle's takes only `deg`, only length, net_chain_length,
    /// stub_length and skew accept time units, and the other types refuse a lone
    /// unscaled number ("missing units").  No final dimension is enforced.
    [[nodiscard]] Result<ValueInfo> checkValue(ConstraintType type, std::string_view expression);

    /// Semantic findings for a value KiCad accepts: a non-numeric result, an
    /// inferred unit, a value without a unit (any general-evaluator type), a
    /// value with the wrong dimension for a length or time constraint, and the
    /// expression's own warnings.
    [[nodiscard]] std::vector<std::string> valueDiagnostics(ConstraintType type, const ValueInfo& info);

}  // namespace qicad::customRules
