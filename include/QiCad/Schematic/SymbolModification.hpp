/// @file
/// Choosing placed symbols by their fields and attributes, and changing those,
/// or replacing the symbols: the language of placed symbols (symbolLanguage()),
/// of the expression language of QiCad/Modification.hpp, which
/// Schematic::modifyItems() reads them in (as Schematic/ItemModification.hpp
/// says), what it reads (SymbolUse), and the text forms of that language.  The
/// conventions of Schematic.hpp apply.
///
/// A placed symbol is looked at on each use of its sheet, as the same symbol
/// can read differently on each: a field's value is its property's text (the
/// first property of that name) with its text variables expanded as that use
/// shows them (Environment::shownText() in its scope), and a field the symbol
/// does not have reads as the empty string.  Each use's `Reference` is the
/// reference recorded for it, which the `Reference` property only caches for
/// the first.  `$$(...)` and the literal comparisons read the text as stored
/// instead, variables unexpanded (and `Reference` still the use's own).
/// Design variants' field values are neither read nor changed.
///
/// The language of placed symbols gives the attributes SymbolAttribute lists,
/// and the function `connectedNets`:
///
///  * `connectedNets` takes nothing, and gives the names of the nets the
///    symbol's pins are on, on its use (SymbolUse::connectivity): those of
///    its own unit's pins as it is placed, each once, in the order of its
///    pins.  A pin alone on its net is on one too, named so
///    (`unconnected-(R1-Pad1)`), as the netlist has it.  It fails for a
///    use given no connectivity, or one with no sheet of its path.
///
/// Every expression is evaluated against the symbol as it was, before anything
/// is set; a transform's statements do as follows.
///
/// `FIELD = VALUE` sets the field to the value, text or a number (written as
/// `string` writes it), adding the field when the symbol has none by that
/// name.  A new field is hidden, at the symbol's
/// position, unrotated, in the default font (1.27 mm), and follows the
/// others.
///
/// `FIELD = null` resets the field from the symbol's definition (the new one,
/// when the transform replaces the symbol): its text, effects and
/// visibility become the definition's field's, and its position the
/// definition's, placed as the symbol is (see symbolAttribute()); a field
/// the definition does not have is removed.  `Reference` and `Value` may
/// not be reset, and a symbol with no definition cannot be.
///
/// Every field but `Reference` is one for every use of the symbol's sheet.
/// `Reference` sets the reference recorded for the use (see transformed()).
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"

namespace qicad {

    struct Environment;
    class Symbol;

}  // namespace qicad

namespace qicad::schematic {

    struct Connectivity;

    /// @name The language
    ///
    /// Its names, from QiCad/Modification.hpp, as they were before it was shared.
    /// @{

    /// See modification::ValueType.
    using SymbolValueType = modification::ValueType;
    using modification::Number;
    /// See modification::NullValue.
    using SymbolNull = modification::NullValue;
    /// See modification::ArrayValue.
    using SymbolArray = modification::ArrayValue;
    /// See modification::FunctionValue.
    using SymbolFunction = modification::FunctionValue;
    /// See modification::Value.
    using SymbolValue = modification::Value;
    using modification::ArrayExpression;
    using modification::AttributeValueExpression;
    using modification::ConstantExpression;
    using modification::FieldValueExpression;
    using modification::FunctionApplicationExpression;
    using modification::FunctionExpression;
    using modification::ParameterExpression;
    /// See modification::Expression.
    using SymbolExpression = modification::Expression;
    /// See modification::Predicate.
    using SymbolPredicate = modification::Predicate;
    using modification::AttributeTransform;
    using modification::FieldTransform;
    using modification::MultiTransform;
    /// See modification::Transform.
    using SymbolTransform = modification::Transform;
    using modification::AttributeAssignment;
    using modification::FieldAssignment;
    /// See modification::Assignments.
    using SymbolAssignments = modification::Assignments;
    /// See modification::Attribute.
    using SymbolAttribute = modification::Attribute;
    using modification::inferredUnit;
    using modification::numberString;
    using modification::parseQuantity;
    using modification::Quantity;
    using modification::rkmString;
    using modification::rounded;
    using modification::Rounding;
    using modification::siString;
    using modification::standardValue;
    using modification::standardValueByRatio;

    /// The language of placed symbols: `@type` (`SymbolInstance`, which
    /// cannot be set), the attributes SymbolAttribute lists, `connectedNets`,
    /// `Reference` and `Value` required, and `@symbol`, `@library` and
    /// `@name` set one at a time, as each replaces the symbol.
    [[nodiscard]] const modification::Language& symbolLanguage();
    /// @}

    /// @name What is read
    /// @{

    /// A placed symbol on one use of its sheet: what predicates and expressions
    /// read.
    struct SymbolUse : modification::Subject {
        SymbolUse() = default;

        /// `theSymbol` as a subject, on the use of its sheet at `theSheetPath`, as `theProject` records it.
        explicit SymbolUse(const SymbolInstanceItem& theSymbol, std::string theSheetPath = {}, std::string theProject = {},
                           const Environment* theEnvironment = nullptr)
            : symbol(&theSymbol), sheetPath(std::move(theSheetPath)), project(std::move(theProject)), environment(theEnvironment) {}

        const SymbolInstanceItem* symbol = nullptr;  ///< The symbol looked at.
        /// The use's instance path (SchematicSheet::path): the reference the
        /// symbol records for it is its `Reference`.  Empty, or with none
        /// recorded, the `Reference` property's own text is.
        std::string sheetPath;
        /// The project whose record of the use is read first; else the first
        /// recorded, in any project.
        std::string project;
        /// What expands its fields' text variables (Environment::shownText()):
        /// one in the symbol's scope on the use, as Schematic::modifyItems()
        /// makes.  Null for none, when values read as stored.
        const Environment* environment = nullptr;
        /// The nets of the hierarchy the use is in (Schematic::connectivity()),
        /// which the function `connectedNets` reads, and the symbol's index
        /// among its document's items, by which they know its pins.
        /// Schematic::modifyItems() gives them when an expression calls
        /// `connectedNets`.  Null for none, when `connectedNets` fails.
        const Connectivity* connectivity = nullptr;
        std::size_t item = 0;  ///< The symbol's index among its document's items; see `connectivity`.
        /// The definition the symbol uses (Schematic::librarySymbol()), which
        /// the attributes `@showsPinNumbers`, `@showsPinNames` and
        /// `@pinNamePositionOffset` read, and `null` resets fields and flags
        /// from.  Schematic::modifyItems() gives it.  Null for none, when
        /// those fail.
        const Symbol* definition = nullptr;

        /// The value of field `name` on this use, as stored when `literal`, else
        /// expanded; empty when the symbol has no such field.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;

        /// The value of attribute `attribute` (see SymbolAttribute) on this use.
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;

        /// The language of placed symbols (symbolLanguage()).
        [[nodiscard]] const modification::Language* language() const override;
    };
    /// @}

    /// @name Using them
    ///
    /// These read and change placed symbols in the language of placed symbols
    /// (symbolLanguage()), as those of QiCad/Modification.hpp do.
    /// @{

    /// Attribute `attribute` (named without its `@`) of a placed symbol: its
    /// type, whether it can be set, and whether to null; none for an attribute
    /// that does not exist.
    ///
    /// The attributes of a placed symbol, which `@NAME` reads and
    /// `@NAME = VALUE` sets (our own names, of members of the placed symbol
    /// and of its definition, as `docs/Schematic File Format.md` describes
    /// them):
    ///
    ///  * `@symbol` (text), the library ID the symbol is of, `LIBRARY:NAME`;
    ///    `@library` and `@name` (text), its two parts.  Setting any replaces
    ///    the symbol: see transformed().  At most one of them may be set.
    ///  * `@sheetPath` (text), the use's instance path; it cannot be set.
    ///  * `@unit` (a number), the unit shown on the use: the one recorded for
    ///    it, else the symbol's own.  Like `Reference`, it is set for the use.
    ///  * `@bodyStyle` (a number): 1 normal, 2 the De Morgan alternative.
    ///  * `@positionX` and `@positionY` (numbers, millimetres, y down), where
    ///    the symbol is; `@orientation` (a number, degrees), its rotation,
    ///    anticlockwise on the page, set as given (the format holds only 0,
    ///    90, 180 and 270 in a strict file, which an application may require); `@mirrorX` and `@mirrorY`
    ///    (true or false), its reflections, in that order after the rotation
    ///    (`mirrorX` turning it upside down, `mirrorY` left to right).  Its
    ///    fields' positions move with it, their angles kept (the format turns
    ///    them as they are drawn).
    ///  * `@excludeFromSimulation`, `@excludeFromBoM`, `@excludeFromBoard`,
    ///    `@excludeFromPositionFiles` and `@doNotPopulate` (true or false), its
    ///    flags.
    ///  * `@showsPinNumbers` and `@showsPinNames` (true or false), and
    ///    `@pinNamePositionOffset` (a number, millimetres; 0.508 when the
    ///    definition gives none, our convention), of its definition.  Setting
    ///    one gives the symbol a definition of its own when others share it
    ///    (see Schematic::modifyItems()).
    ///
    /// Only those the definition gives may be set to `null`, which resets
    /// them to what it (the new one, when the transform replaces the symbol)
    /// says: the four `@excludeFrom...` flags, and the pin display (already the
    /// definition's, unless the symbol is replaced).
    [[nodiscard]] std::optional<SymbolAttribute> symbolAttribute(std::string_view attribute);

    /// What `expression` gives, Dynamic when that is decided only as it is
    /// worked out.  Fails with ErrorCode::InvalidArgument, saying
    /// what is wrong, for a function that does not exist, or is given the wrong
    /// number or types of arguments, and for a parameter that no function it is
    /// written in has, or a function with no parameters, one without a name, or
    /// two alike.  It does not look at the connectivity `connectedNets` needs.
    [[nodiscard]] Result<SymbolValueType> typeOf(const SymbolExpression& expression);

    /// A predicate made ready to test uses with.
    using SymbolTest = modification::Test;

    /// `predicate` made ready to test uses with, the regular expressions written
    /// in it compiled.  Fails as typeOf() does, and with
    /// ErrorCode::InvalidArgument when it is a number; and with
    /// ErrorCode::InvalidValue for a pattern written in it that is not a
    /// regular expression.  The test fails as evaluate() does.
    [[nodiscard]] Result<SymbolTest> compile(const SymbolPredicate& predicate);

    /// Whether `use` passes `predicate`; fails as compile() and the test do.
    /// To test many, compile() once.
    [[nodiscard]] Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use);

    /// The value of `expression` on `use`.  Fails as typeOf() does, and as
    /// FunctionApplicationExpression says.
    [[nodiscard]] Result<SymbolValue> evaluate(const SymbolExpression& expression, const SymbolUse& use);

    /// The fields and attributes `transform` sets on `use`, and their values,
    /// in order, all evaluated against `use`.  Fails, with the field or
    /// attribute and reason, when an expression cannot be evaluated or is of
    /// the wrong type (a field's true or false); and with
    /// ErrorCode::InvalidArgument when a field has no name, an attribute does
    /// not exist or cannot be set, or either is set twice, or more than one of
    /// `@symbol`, `@library` and `@name` is set.
    [[nodiscard]] Result<SymbolAssignments> assignments(const SymbolTransform& transform, const SymbolUse& use);

    /// Finds the effective definition of a library ID, `LIBRARY:NAME`, for a
    /// symbol that replaces another: as SymbolLibraries::find() does.
    using SymbolDefinitions = std::function<Result<std::shared_ptr<const Symbol>>(std::string_view libraryId)>;

    /// A placed symbol transformed, and the definition it is to use when that
    /// is not the one it used (SymbolUse::definition): one from its library,
    /// when it was replaced, or its own changed, with its pin display set.
    /// The definition's library ID is the symbol's; where it is cached, and
    /// under what name (`lib_name`), Schematic::modifyItems() decides.
    struct TransformedSymbol {
        SymbolInstanceItem symbol;                 ///< The symbol.
        std::shared_ptr<const Symbol> definition;  ///< The definition it is to use; null for the one it used.
    };

    /// The symbol of `use` with `transform`'s assignments() made.  (Not
    /// `apply`, which would meet std::apply by argument-dependent lookup.)
    ///
    /// Replacing the symbol (setting `@symbol`, `@library` or `@name`) finds
    /// its new definition with `definitions`, and keeps its placement, flags
    /// and fields; the fields the new definition has and the symbol did not
    /// are added from it, placed as the symbol is.  Its pins become the new
    /// definition's of its body style, of every unit, each numbered pin once
    /// in the definition's order: one keeps the identity (UUID) and alternate
    /// of the symbol's pin of its number (the alternate only when the new pin
    /// has it), the first unmatched new pin taking the first unmatched old
    /// identity, as `docs/Schematic File Format.md` allows; the rest are new.
    /// Wires are not moved: what meets the new pins is what they connect to.
    /// Its unit and body style are kept, or set, and must be the new
    /// definition's.  Setting `@bodyStyle` alone remakes the pins so too.
    /// Fails with ErrorCode::InvalidArgument when `definitions` is empty or
    /// cannot find it, or a unit or body style is not the definition's.
    ///
    /// `Reference` sets the reference recorded for `use.sheetPath` (each record
    /// of it, in any project, or a new one under `use.project` when the symbol
    /// records only other uses), and the property too when the symbol records
    /// no other use, as it may be another's (Schematic::modifyItems() keeps
    /// it that of the first).  With no sheet path it sets the property, and the
    /// record of the one use the symbol records, failing with
    /// ErrorCode::InvalidArgument when it records more than one.
    [[nodiscard]] Result<TransformedSymbol> transformed(const SymbolTransform& transform, const SymbolUse& use,
                                                        const SymbolDefinitions& definitions = {});

    /// Reads a predicate's text form.  Fails with ErrorCode::InvalidSyntax,
    /// saying where and what was expected, and with ErrorCode::InvalidArgument
    /// where it is of the wrong type, or for a function that does not exist or
    /// takes other arguments.
    [[nodiscard]] Result<SymbolPredicate> parseSymbolPredicate(std::string_view text);

    /// Reads a transform's text form.  Fails as parseSymbolPredicate() does, and
    /// with ErrorCode::InvalidArgument for a field set twice.
    [[nodiscard]] Result<SymbolTransform> parseSymbolTransform(std::string_view text);
    /// @}

}  // namespace qicad::schematic
