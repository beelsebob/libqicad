// Choosing placed symbols by their fields, and changing those fields: the
// expressions Schematic::modifySymbols() takes, as predicates and in
// transforms, what they read (SymbolUse), and the text forms `qicad
// modifySymbols` reads.  The conventions of Schematic.hpp apply.
//
// A placed symbol is looked at on each use of its sheet, as the same symbol
// can read differently on each: a field's value is its property's text (the
// first property of that name) with its text variables expanded as that use
// shows them (Environment::shownText() in its scope), and a field the symbol
// does not have reads as the empty string.  Each use's `Reference` is the
// reference recorded for it, which the `Reference` property only caches for
// the first.  `$$(...)` and the literal comparisons read the text as stored
// instead, variables unexpanded (and `Reference` still the use's own).
// Design variants' field values are neither read nor changed.
//
// The text forms are of one expression language:
//
//     $(Value) == '100nF' && $(Reference) ~~ 'C.*' && $(Reference) != 'C12'
//     [$(Value) = '1µF', $('Modification Count') = 1 + $('Modification Count')]
//
// An expression is text or true or false.  Text is a quoted string, a
// number (as written: `4.50` is not `4.5`), a field's value `$(FIELD)` or as
// stored `$$(FIELD)` (FIELD a name, or quoted), text joined by `concat(...)`,
// or arithmetic on text with `+`, `-`, `*` and `/` (and `-` negating).  True
// or false is a comparison of two texts, by `==`, `!=`, `~~` (matches a
// regular expression) and `!~` (does not), or with every field in either
// read as stored, by `===`, `!==`, `~~~` and `!~~`; or true and false
// combined by `&&`, `||` and `!`.  Loosest first: `||`, `&&`, `!`, the
// comparisons, `+` and `-`, `*` and `/`, then negation; parentheses group.
// Each operator and function takes only the type it says, and text is never
// true or false, nor the other way, so a comparison cannot be text.
//
// A predicate is an expression that is true or false.  A transform is a
// statement `$(FIELD) = EXPRESSION`, whose expression is text, or a
// bracketed, comma-separated list of them.  Every expression is evaluated
// against the symbol as it was, before any field is set, so `[$(A) = $(B),
// $(B) = $(A)]` swaps them, and no field may be set twice.
//
// Strings are quoted with `'` or `"`; within one, a backslash before its quote
// or another backslash stands for that (`'it\'s'`), and any other is kept, as
// regular expressions have them (`'C\d+'`).  Names are letters, digits and
// `_`, not starting with a digit.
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

    // --- expressions -----------------------------------------------------------------

    /// What an expression gives.
    enum class SymbolValueType {
        Text,
        Boolean,  ///< True or false.
    };

    /// The value of an expression.
    using SymbolValue = std::variant<std::string, bool>;

    /// A value as written: text.
    struct ConstantExpression {
        std::string value;

        friend bool operator==(const ConstantExpression&, const ConstantExpression&) = default;
    };

    /// The value of field `field` (SymbolUse::field()), text: `$(...)`, or as
    /// stored `$$(...)`.
    struct FieldValueExpression {
        std::string field;
        bool literal = false;

        friend bool operator==(const FieldValueExpression&, const FieldValueExpression&) = default;
    };

    struct FunctionApplicationExpression;

    /// A value computed from a placed symbol's fields.
    using SymbolExpression = std::variant<ConstantExpression, FieldValueExpression, Indirect<FunctionApplicationExpression>>;

    /// An expression that is true or false: a test of a placed symbol on one use
    /// of its sheet.
    using SymbolPredicate = SymbolExpression;

    /// `function` applied to the values of `arguments`.  The functions, which
    /// the operators of the text form name:
    ///
    ///  * `+`, `-`, `*` and `/` take two numbers, and `-` also one, which it
    ///    negates, giving text.  A number is decimal, as `12`, `-0.5` or `1e3`,
    ///    and the empty string counts as 0, so that a field not yet set can be
    ///    counted from; other text fails.  Integers are added, subtracted,
    ///    multiplied and divided exactly when the answer is an integer; other
    ///    answers are written as briefly as gives back the same double.
    ///  * `concat` joins any number of texts.
    ///  * `==`, `!=`, `~~` and `!~` compare two texts, giving true or false:
    ///    equal, not equal, the whole of the first matches the ECMAScript
    ///    regular expression the second is, or it does not.  `===`, `!==`,
    ///    `~~~` and `!~~` compare them as those do, with every field in either
    ///    read as stored.
    ///  * `&&` and `||` take any number of trues and falses: true when all are
    ///    (so when there are none), or when any is (so never when there are
    ///    none), looking at no more than they need.  `!` takes one, and gives
    ///    the other.
    ///
    /// Others fail with ErrorCode::InvalidArgument, as do wrong numbers or
    /// types of arguments (typeOf()), text that is not a number, and division
    /// by zero; a pattern that is not a regular expression fails with
    /// ErrorCode::InvalidValue.
    struct FunctionApplicationExpression {
        std::string function;
        std::vector<SymbolExpression> arguments;

        friend bool operator==(const FunctionApplicationExpression&, const FunctionApplicationExpression&) = default;
    };

    // --- transforms ------------------------------------------------------------------

    /// Sets field `field` to the value of `value`, which is to be text, adding
    /// the field when the symbol has none by that name.  A new field is hidden,
    /// at the symbol's position, unrotated, in the default font (1.27 mm), and
    /// follows the others.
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

    /// What `expression` gives.  Fails with ErrorCode::InvalidArgument, saying
    /// what is wrong, for a function that does not exist, or is given the wrong
    /// number or types of arguments.
    [[nodiscard]] Result<SymbolValueType> typeOf(const SymbolExpression& expression);

    /// A predicate made ready to test uses with.
    using SymbolTest = std::function<Result<bool>(const SymbolUse&)>;

    /// `predicate` made ready to test uses with, the regular expressions written
    /// in it compiled.  Fails as typeOf() does, and with
    /// ErrorCode::InvalidArgument when it is not true or false; and with
    /// ErrorCode::InvalidValue for a pattern written in it that is not a
    /// regular expression.  The test fails as evaluate() does.
    [[nodiscard]] Result<SymbolTest> compile(const SymbolPredicate& predicate);

    /// Whether `use` passes `predicate`; fails as compile() and the test do.
    /// To test many, compile() once.
    [[nodiscard]] Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use);

    /// The value of `expression` on `use`.  Fails as typeOf() does, and as
    /// FunctionApplicationExpression says.
    [[nodiscard]] Result<SymbolValue> evaluate(const SymbolExpression& expression, const SymbolUse& use);

    /// The fields `transform` sets on `use`, and their values, in order, all
    /// evaluated against `use`.  Fails, with the field and reason, when an
    /// expression cannot be evaluated or is not text; and with
    /// ErrorCode::InvalidArgument when a field has no name or is set twice.
    [[nodiscard]] Result<std::vector<FieldAssignment>> assignments(const SymbolTransform& transform, const SymbolUse& use);

    /// The symbol of `use` with `transform`'s assignments() made.  (Not
    /// `apply`, which would meet std::apply by argument-dependent lookup.)
    /// `Reference` sets the reference recorded for `use.sheetPath` (each record
    /// of it, in any project, or a new one under `use.project` when the symbol
    /// records only other uses), and the property too when the symbol records
    /// no other use, as it may be another's (Schematic::modifySymbols() keeps
    /// it that of the first).  With no sheet path it sets the property, and the
    /// record of the one use the symbol records, failing with
    /// ErrorCode::InvalidArgument when it records more than one.
    [[nodiscard]] Result<SymbolInstanceItem> transformed(const SymbolTransform& transform, const SymbolUse& use);

    /// Reads a predicate's text form.  Fails with ErrorCode::InvalidSyntax,
    /// saying where and what was expected, and with ErrorCode::InvalidArgument
    /// where it is of the wrong type, or for a function that does not exist or
    /// takes other arguments.
    [[nodiscard]] Result<SymbolPredicate> parseSymbolPredicate(std::string_view text);

    /// Reads a transform's text form.  Fails as parseSymbolPredicate() does, and
    /// with ErrorCode::InvalidArgument for a field set twice.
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
