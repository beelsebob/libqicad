// Choosing placed symbols by their fields, and changing those fields: the
// structured predicates and transforms Schematic::modifySymbols() takes, what
// they read (SymbolUse), and the text forms `qicad modifySymbols` reads.  The
// conventions of Schematic.hpp apply.
//
// A placed symbol is looked at on each use of its sheet, as the same symbol
// can read differently on each: a field's value is its property's text (the
// first property of that name) with its text variables expanded as that use
// shows them (Environment::shownText() in its scope), and a field the symbol
// does not have reads as the empty string.  Each use's `Reference` is the
// reference recorded for it, which the `Reference` property only caches for
// the first.  The literal comparisons and `$$(...)` read the text as stored
// instead, variables unexpanded (and `Reference` still the use's own).
// Design variants' field values are neither read nor changed.
//
// The text forms:
//
//     Value == '100nF' && Reference ~~ 'C.*' && Reference != 'C12'
//     [Value = '1µF', 'Modification Count' = 1 + $('Modification Count')]
//
// A predicate compares fields with `==`, `!=`, `~~` (matches a regular
// expression) and `!~` (does not), or as stored with `===`, `!==`, `~~~` and
// `!~~`, combined with `&&`, `||`, `!` and parentheses; `!` binds tighter
// than `&&`, which binds tighter than `||`.  The left of a comparison names a
// field, bare (`Value`), quoted (`'Modification Count'`) or as `$(...)`, and
// its right is a quoted string or a number, compared as written.
//
// A transform is a bracketed, comma-separated list of `FIELD = EXPRESSION`; a
// single one may leave its brackets off.  Every expression is evaluated
// against the symbol as it was, before any field is set, so `[A = $(B), B =
// $(A)]` swaps them, and no field may be set twice.  An expression is a
// quoted string, a number, a field's value `$(FIELD)`, or as stored
// `$$(FIELD)` (FIELD bare or quoted), `+`, `-`, `*` and `/` (binding as
// usual, and `-` also negating), parentheses, or a function applied as
// `NAME(ARGUMENT, ...)`.
//
// Strings are quoted with `'` or `"`; within one, a backslash before its quote
// or another backslash stands for that (`'it\'s'`), and any other is kept, as
// regular expressions have them (`'C\d+'`).  Bare names are letters, digits
// and `_`, not starting with a digit.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"

namespace qicad {

    struct Environment;

}  // namespace qicad

namespace qicad::schematic {

    struct SymbolInstanceItem;

    // --- what is read ----------------------------------------------------------------

    /// A placed symbol on one use of its sheet: what predicates and expressions
    /// read.
    struct SymbolUse {
        SymbolUse() = default;

        explicit SymbolUse(const SymbolInstanceItem& symbol, std::string sheetPath = {}, std::string project = {}, const Environment* environment = nullptr)
            : symbol(&symbol), sheetPath(std::move(sheetPath)), project(std::move(project)), environment(environment) {}

        const SymbolInstanceItem* symbol = nullptr;
        /// The use's instance path (SchematicSheet::path): the reference the
        /// symbol records for it is its `Reference`.  Empty, or with none
        /// recorded, the `Reference` property's own text is.
        std::string sheetPath;
        /// The project whose record of the use is read first; else the first
        /// recorded, in any project.
        std::string project;
        /// What expands its fields' text variables (Environment::shownText()):
        /// one in the symbol's scope on the use, as Schematic::modifySymbols()
        /// makes.  Null for none, when values read as stored.
        const Environment* environment = nullptr;

        /// The value of field `name` on this use, as stored when `literal`, else
        /// expanded; empty when the symbol has no such field.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const;
    };

    // --- predicates ------------------------------------------------------------------

    /// How a FieldPredicate compares a field's value with its own.
    enum class FieldComparison {
        Equal,       ///< `==`: the same text.
        NotEqual,    ///< `!=`: different text.
        Matches,     ///< `~~`: the whole value matches the ECMAScript regular expression.
        NotMatches,  ///< `!~`: it does not.
    };

    /// Whether field `field` compares with `value` as `comparison` says.
    struct FieldPredicate {
        FieldComparison comparison = FieldComparison::Equal;
        std::string field;
        /// The text compared with, or for Matches and NotMatches the pattern.
        std::string value;
        /// Whether the field's text is compared as stored (`===`, `!==`, `~~~`,
        /// `!~~`) rather than expanded.
        bool literal = false;

        friend bool operator==(const FieldPredicate&, const FieldPredicate&) = default;
    };

    struct AndPredicate;
    struct OrPredicate;
    struct NotPredicate;

    /// A test of a placed symbol on one use of its sheet.
    using SymbolPredicate = std::variant<FieldPredicate, Indirect<AndPredicate>, Indirect<OrPredicate>, Indirect<NotPredicate>>;

    /// True when every operand is (so when there are none).
    struct AndPredicate {
        std::vector<SymbolPredicate> operands;

        friend bool operator==(const AndPredicate&, const AndPredicate&) = default;
    };

    /// True when any operand is (so never when there are none).
    struct OrPredicate {
        std::vector<SymbolPredicate> operands;

        friend bool operator==(const OrPredicate&, const OrPredicate&) = default;
    };

    /// True when its operand is not.
    struct NotPredicate {
        SymbolPredicate operand;

        friend bool operator==(const NotPredicate&, const NotPredicate&) = default;
    };

    // --- expressions -----------------------------------------------------------------

    /// A value as written.
    struct ConstantExpression {
        std::string value;

        friend bool operator==(const ConstantExpression&, const ConstantExpression&) = default;
    };

    /// The value of field `field` (SymbolUse::field()): `$(...)`, or as stored
    /// `$$(...)`.
    struct FieldValueExpression {
        std::string field;
        bool literal = false;

        friend bool operator==(const FieldValueExpression&, const FieldValueExpression&) = default;
    };

    struct FunctionApplicationExpression;

    /// A value computed from a placed symbol's fields.  Every value is text;
    /// arithmetic reads its operands as numbers.
    using SymbolExpression = std::variant<ConstantExpression, FieldValueExpression, Indirect<FunctionApplicationExpression>>;

    /// `function` applied to the values of `arguments`.  The functions:
    ///
    ///  * `+`, `-`, `*` and `/` take two numbers, and `-` also one, which it
    ///    negates.  A number is decimal, as `12`, `-0.5` or `1e3`, and the
    ///    empty string counts as 0, so that a field not yet set can be counted
    ///    from; other text fails.  Integers are added, subtracted, multiplied
    ///    and divided exactly when the answer is an integer; other answers are
    ///    written as briefly as gives back the same double.
    ///  * `concat` joins the text of any number of values.
    ///
    /// Others fail with ErrorCode::InvalidArgument, as do wrong numbers of
    /// arguments, text that is not a number, and division by zero.
    struct FunctionApplicationExpression {
        std::string function;
        std::vector<SymbolExpression> arguments;

        friend bool operator==(const FunctionApplicationExpression&, const FunctionApplicationExpression&) = default;
    };

    // --- transforms ------------------------------------------------------------------

    /// Sets field `field` to the value of `value`, adding the field when the
    /// symbol has none by that name.  A new field is hidden, at the symbol's
    /// position, unrotated, in the default font (1.27 mm), and follows the
    /// others.
    ///
    /// Every field but `Reference` is one for every use of the symbol's sheet.
    /// `Reference` sets the reference recorded for the use (see transformed()).
    struct FieldTransform {
        std::string field;
        SymbolExpression value;

        friend bool operator==(const FieldTransform&, const FieldTransform&) = default;
    };

    struct MultiTransform;

    /// A change to a placed symbol.
    using SymbolTransform = std::variant<FieldTransform, Indirect<MultiTransform>>;

    /// Makes all of `transforms`, each evaluated against the symbol as it was
    /// before any of them.  No field may be set twice.
    struct MultiTransform {
        std::vector<SymbolTransform> transforms;

        friend bool operator==(const MultiTransform&, const MultiTransform&) = default;
    };

    /// A field, and the value a transform gives it.
    struct FieldAssignment {
        std::string field;
        std::string value;

        friend bool operator==(const FieldAssignment&, const FieldAssignment&) = default;
    };

    // --- using them ------------------------------------------------------------------

    /// `predicate` made ready to test uses with, its regular expressions
    /// compiled.  Fails with ErrorCode::InvalidValue for a pattern that is not
    /// a regular expression.
    [[nodiscard]] Result<std::function<bool(const SymbolUse&)>> compile(const SymbolPredicate& predicate);

    /// Whether `use` passes `predicate`; fails as compile().  To test many,
    /// compile() once.
    [[nodiscard]] Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use);

    /// The value of `expression` on `use`.
    [[nodiscard]] Result<std::string> evaluate(const SymbolExpression& expression, const SymbolUse& use);

    /// The fields `transform` sets on `use`, and their values, in order, all
    /// evaluated against `use`.  Fails, with the field and reason, when an
    /// expression cannot be evaluated; and with ErrorCode::InvalidArgument
    /// when a field has no name or is set twice.
    [[nodiscard]] Result<std::vector<FieldAssignment>> assignments(const SymbolTransform& transform, const SymbolUse& use);

    /// The symbol of `use` with `transform`'s assignments() made.  (Not
    /// `apply`, which would meet std::apply by argument-dependent lookup.)  `Reference`
    /// sets the reference recorded for `use.sheetPath` (each record of it, in
    /// any project, or a new one under `use.project` when the symbol records
    /// only other uses), and the property too when the symbol records no other
    /// use, as it may be another's (Schematic::modifySymbols() keeps it that
    /// of the first).  With no sheet path it sets the property, and the record
    /// of the one use the symbol records, failing with
    /// ErrorCode::InvalidArgument when it records more than one.
    [[nodiscard]] Result<SymbolInstanceItem> transformed(const SymbolTransform& transform, const SymbolUse& use);

    /// Reads a predicate's text form.  Fails with ErrorCode::InvalidSyntax,
    /// saying where and what was expected.
    [[nodiscard]] Result<SymbolPredicate> parseSymbolPredicate(std::string_view text);

    /// Reads a transform's text form.  Fails with ErrorCode::InvalidSyntax,
    /// saying where and what was expected, and with ErrorCode::InvalidArgument
    /// for a function that does not exist or takes other arguments, or a field
    /// set twice.
    [[nodiscard]] Result<SymbolTransform> parseSymbolTransform(std::string_view text);

    // --- across a project ------------------------------------------------------------

    /// The placed symbols Schematic::modifySymbols() looks at: those on the
    /// pages chosen, each on every use of its sheet among them.
    struct SymbolScope {
        enum class Extent {
            /// The documents of `files`, on every use of each.
            Files,
            /// Those, and the documents of the sheets below each use of them.
            Hierarchy,
            /// Every sheet of the project, below all its top-level sheets.
            Project,
        };

        Extent extent = Extent::Files;
        /// For Files and Hierarchy: schematic files of the project, as read
        /// (SchematicSheet::filePath), or `Environment::schematicPath` for the
        /// schematic itself.  None for the schematic itself alone.
        std::vector<std::filesystem::path> files;

        friend bool operator==(const SymbolScope&, const SymbolScope&) = default;
    };

    /// A field that Schematic::modifySymbols() changed.
    struct FieldChange {
        /// The file of the document holding the symbol; none for the schematic
        /// itself.
        std::optional<std::filesystem::path> file;
        /// The symbol's UUID, if it has one.
        std::optional<Uuid> uuid;
        /// The use it is told by: for `Reference`, the use whose reference
        /// changed; for another field, shared by every use, the first (in page
        /// order) that passed the predicate.  Its instance path, its path as
        /// people read it, and the symbol's reference there before the change.
        std::string sheetPath;
        std::string sheetName;
        std::string reference;
        std::string field;
        /// None when the symbol had no such field.
        std::optional<std::string> before;
        std::string after;

        friend bool operator==(const FieldChange&, const FieldChange&) = default;
    };

    /// What Schematic::modifySymbols() did.
    struct SymbolModificationReport {
        /// How many placed symbols passed the predicate on some use in scope.
        std::size_t matched = 0;
        /// How many of those changed.
        std::size_t changed = 0;
        /// Each field changed: symbol by symbol, in the order of the first use
        /// each passed on (page order, then document order); each symbol's
        /// shared fields in the transform's order, then its references.
        std::vector<FieldChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        /// Such as oddities in the project's list of top-level sheets.
        std::vector<Error> warnings;
    };

}  // namespace qicad::schematic
