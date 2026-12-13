// Choosing placed symbols by their fields and attributes, and changing those,
// or replacing the symbols: the expressions Schematic::modifySymbols() takes,
// as a predicate and in a transform, what they read (SymbolUse), and the text
// forms `qicad modifySymbols` reads.  The conventions of Schematic.hpp apply.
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
//     [Value = '1µF', Modification Count = 1 if $(Modification Count) == '' else number($(Modification Count)) + 1]
//     [@symbol = 'Device:C_Small', @orientation = 90, Footprint = null]
//
// A value is text, true or false, a number, an array, a function or null:
//
//  * Text is a quoted string, a field's value `$(FIELD)` or as stored
//    `$$(FIELD)`, or texts joined by `++`.
//  * `@NAME` is one of the symbol's attributes (AttributeTransform): its
//    library ID, unit, position, flags and others, each text, true or false,
//    or a number.
//  * True or false is `true` or `false`; a comparison of two values by `==`,
//    `!=`, `~~` (the first matches the regular expression the second is) or
//    `!~` (does not), or with every field in either read as stored by `===`,
//    `!==`, `~~~` or `!~~`; a comparison of two numbers by `<`, `<=`, `>` or
//    `>=`; or trues and falses combined by `&&`, `||` and `!`.
//  * A number is written in decimal (`4.7`, `1e-6`), or worked out from others
//    with `+`, `-`, `*` and `/`, and `-` negating.  It is a value and the place
//    of its last digit (Number), which arithmetic keeps track of: `1.00` is 1
//    to hundredths, and `1.00 * 3` 3 to hundredths.
//  * `X if CONDITION else Y` is X when CONDITION is true, else Y.  When X and Y
//    differ in type, it has the type of the one chosen, which is checked where
//    it is used as it is worked out: `1 if C else 'x'` may be added to only
//    when C is true.
//  * An array is written `[VALUE, ...]`, its values of any types, and
//    `ARRAY[N]` is its element numbered N, counting from 0: `[4, 'a'][1]` is
//    `'a'`.  `filter` and `map` make arrays from others.
//  * A function is written `{PARAMETER, ... -> VALUE}`, as `{element ->
//    isNumeric(element)}` or `{sum, element -> sum + element}`: within VALUE,
//    each PARAMETER is the value the function is called with in its place.
//    `filter`, `map` and `containsMatching` take functions of one parameter,
//    and call them on each element of an array; `foldl` and `foldr` take
//    functions of two, and fold an array with them.
//  * An element of an array, and a parameter, is of the type of the value it
//    holds, which is checked where it is used as it is worked out, as for `if`.
//  * Functions of the language, written `NAME(ARGUMENT, ...)`, read and write
//    numbers in SI and RKM notation, and look through arrays: see
//    FunctionApplicationExpression.
//  * `null` is no value, which only a transform takes, to reset a field or
//    attribute from the symbol's definition.  No function takes it, and `==`
//    compares nothing with it.
//
// Where true or false is wanted, text is taken as one: true when, trimmed and
// in lower case, it is `true` or `1`, false when `false` or `0`; other text
// fails there.  Where text is wanted, a number is taken as text, written as
// `string(...)` writes it.  There are no other conversions: `number(...)`
// reads text as a number, and `string(...)` writes true or false as text.  But
// `==` finds text equal to a number when it reads as that number with its SI
// prefix or without it: `'100µF' == 100` and `'100µF' == 0.0001` are both true.
// Arrays and functions are taken as nothing else, nor written as text.
//
// A number's value is a double, which holds most decimals only nearly, so its
// digits past its place are taken for that error: a number is written rounded
// to its place, `0.1 + 0.2` as `0.3`, and `==` finds two numbers equal when
// they agree to one decimal place past the finer of them: `29.9 ==
// 29.89999999999965`, `'30R0' == 29.99999999999951`, `0.1 + 0.2 - 0.3 == 0`,
// but not `29.9 == '30R0'` nor `'1k' == 1020`.  See
// FunctionApplicationExpression.
//
// Loosest first: `if` and `else` (whose last part may be another), `||`, `&&`,
// the comparisons, `++`, `+` and `-`, `*` and `/`, `!` and negation, then
// `[N]`; parentheses group.  So `!$(A) == 'x'` is `(!$(A)) == 'x'`, and
// `-A[0]` is `-(A[0])`.
//
// A predicate is an expression that is true or false, or text taken as one.
// A transform is a statement `FIELD = EXPRESSION`, whose expression is text, a
// number or null, or `@ATTRIBUTE = EXPRESSION`, whose expression is of the
// attribute's type or null, or a bracketed, comma-separated list of them.
// Every expression is evaluated against the symbol as it was, before anything
// is set, so `[A = $(B), B = $(A)]` swaps them, and nothing may be set twice.
//
// A field's name, before `=` and in `$(...)`, is as it is, spaces and all, up
// to the `=` (or `,` or `]`) or `)`, trimmed; or quoted, as it must be to hold
// those, or to start with `@` before `=`.  An attribute's name follows its `@`
// directly, letters and digits.  Strings are quoted with `'` or `"`; within one, a backslash before
// its quote or another backslash stands for that (`'it\'s'`), and any other is
// kept, as regular expressions have them (`'C\d+'`).  Functions' and
// parameters' names and `true`, `false`, `if` and `else` are words: letters,
// digits and `_`, not starting with a digit.  A parameter may not be named
// `true`, `false`, `null`, `if` or `else`, nor two of one function's alike.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"

namespace qicad {

    struct Environment;
    class Symbol;

}  // namespace qicad

namespace qicad::schematic {

    struct Connectivity;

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
        /// The nets of the hierarchy the use is in (Schematic::connectivity()),
        /// which the function `connectedNets` reads, and the symbol's index
        /// among its document's items, by which they know its pins.
        /// Schematic::modifySymbols() gives them when an expression calls
        /// `connectedNets`.  Null for none, when `connectedNets` fails.
        const Connectivity* connectivity = nullptr;
        std::size_t item = 0;
        /// The definition the symbol uses (Schematic::librarySymbol()), which
        /// the attributes `@showsPinNumbers`, `@showsPinNames` and
        /// `@pinNamePositionOffset` read, and `null` resets fields and flags
        /// from.  Schematic::modifySymbols() gives it.  Null for none, when
        /// those fail.
        const Symbol* definition = nullptr;

        /// The value of field `name` on this use, as stored when `literal`, else
        /// expanded; empty when the symbol has no such field.
        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const;
    };

    // --- expressions -----------------------------------------------------------------

    /// What an expression gives.
    enum class SymbolValueType {
        Text,
        Boolean,  ///< True or false.
        Number,
        Array,     ///< SymbolArray.
        Function,  ///< SymbolFunction.
        Null,      ///< SymbolNull: `null`.
        /// Decided as it is worked out: an `if` whose values differ in type, an
        /// element of an array, or a function's parameter.
        Dynamic,
    };

    /// A number: its value, and the place of its last digit, as a power of ten,
    /// where the decimal it stands for ends.  `4k7` is 4700 to hundreds (place
    /// 2), `30R0` 30 to tenths (place -1).  The value's digits past the place
    /// are taken for the error arithmetic on doubles leaves.
    ///
    /// Read from text, a number is as precise as it is written; worked out, as
    /// precise as the decimal arithmetic would give: a sum or difference to the
    /// finer place of the two, a product to the sum of their places (`4k7 *
    /// 1.5` to tens).  A quotient seldom ends, so it, and every number, is
    /// precise to 12 significant digits at most (our convention: more than
    /// values are written with, with room for the error of many operations).
    struct Number {
        double value = 0.0;
        int place = 0;

        /// `value` as precise as the function `string` would write it, to 12
        /// significant digits at most: 4700 to units, 0.25 to hundredths, 1e6 to
        /// millions.
        [[nodiscard]] static Number of(double value);

        friend bool operator==(const Number&, const Number&) = default;
    };

    struct SymbolArray;
    struct SymbolFunction;

    /// `null`: no value, which a transform sets a field or attribute to to
    /// reset it from the symbol's definition (see FieldTransform and
    /// AttributeTransform).  Nothing else takes it.
    struct SymbolNull {
        friend bool operator==(const SymbolNull&, const SymbolNull&) = default;
    };

    /// The value of an expression.
    using SymbolValue = std::variant<std::string, bool, Number, Indirect<SymbolArray>, Indirect<SymbolFunction>, SymbolNull>;

    /// An array: values in order, of any types, arrays and functions too.
    struct SymbolArray {
        std::vector<SymbolValue> elements;

        friend bool operator==(const SymbolArray&, const SymbolArray&) = default;
    };

    /// A value as written.
    struct ConstantExpression {
        ConstantExpression() = default;

        explicit ConstantExpression(std::string text) : value(std::move(text)) {}

        explicit ConstantExpression(const char* text) : value(std::string(text)) {}

        explicit ConstantExpression(bool truth) : value(truth) {}

        /// Number::of(number).
        explicit ConstantExpression(double number) : value(Number::of(number)) {}

        explicit ConstantExpression(Number number) : value(number) {}

        explicit ConstantExpression(SymbolNull null) : value(null) {}

        SymbolValue value;

        friend bool operator==(const ConstantExpression&, const ConstantExpression&) = default;
    };

    /// The value of field `field` (SymbolUse::field()), text: `$(...)`, or as
    /// stored `$$(...)`.
    struct FieldValueExpression {
        std::string field;
        bool literal = false;

        friend bool operator==(const FieldValueExpression&, const FieldValueExpression&) = default;
    };

    /// The value of the symbol's attribute `attribute`, named without its `@`
    /// (see symbolAttributeType()): `@NAME`.
    struct AttributeValueExpression {
        std::string attribute;

        friend bool operator==(const AttributeValueExpression&, const AttributeValueExpression&) = default;
    };

    /// The value of parameter `name` of the function (FunctionExpression) it is
    /// written in, or of one that function is written in: the name as it is.
    struct ParameterExpression {
        std::string name;

        friend bool operator==(const ParameterExpression&, const ParameterExpression&) = default;
    };

    struct FunctionApplicationExpression;
    struct ArrayExpression;
    struct FunctionExpression;

    /// A value computed from a placed symbol's fields.
    using SymbolExpression = std::variant<ConstantExpression, FieldValueExpression, ParameterExpression, Indirect<FunctionApplicationExpression>,
                                          Indirect<ArrayExpression>, Indirect<FunctionExpression>, AttributeValueExpression>;

    /// An expression that is true or false, or text taken as one: a test of a
    /// placed symbol on one use of its sheet.
    using SymbolPredicate = SymbolExpression;

    /// `function` applied to the values of `arguments`, each converted to the
    /// type the function takes as the top of this file says.  The functions,
    /// which the operators of the text form name:
    ///
    ///  * `+`, `-`, `*` and `/` take two numbers, and `-` also one, which it
    ///    negates, each as precise as Number says.  An answer too large for a
    ///    double fails, as does division by zero.
    ///  * `++` joins any number of texts.
    ///  * `==` and `!=` compare two values.  Two numbers are equal when the
    ///    decimals they stand for, each rounded to its place, are, or when they
    ///    agree to one decimal place past the finer of their places, to within
    ///    half a unit there.  So numbers that differ in a digit written are not
    ///    equal (1 is not 1.04, `1k` not 1020), but those that differ only in
    ///    the error past their places are (0.1 + 0.2 is 0.3, and
    ///    29.9999999999957 is 30.0000000000036, as both are precise to 12
    ///    significant digits).  A number and text are equal when the text reads as the number so (as
    ///    `number` reads it), or would were its prefix part of its unit (so
    ///    `'4k7'` is 4700 and 4.7, and text that is not a number equals none).
    ///    True or false is compared with true or false (text taken as one), but
    ///    never with a number.  Two arrays are equal when they have as many
    ///    elements, each equal to the other's at its place; an array is
    ///    compared with nothing else, and functions with nothing.  Others are
    ///    compared as text.  `~~` and
    ///    `!~` match the whole of one text against the ECMAScript regular
    ///    expression another is.  `===`, `!==`, `~~~` and `!~~` do as those do,
    ///    with every field in either argument read as stored.  `<`, `<=`, `>`
    ///    and `>=` compare two numbers, those that `==` finds equal as equal.
    ///  * `&&` and `||` take any number of trues and falses: true when all are
    ///    (so when there are none), or when any is (so never when there are
    ///    none), looking at no more than they need.  `!` takes one, and gives
    ///    the other.
    ///  * `if` takes a condition and two values, and gives the first when the
    ///    condition is true, else the second, looking at no other.  When the two
    ///    differ in type, so may what it gives (SymbolValueType::Dynamic), and
    ///    what takes it checks it as it is worked out.
    ///  * `number` reads text in SI notation: an optional sign; digits, in
    ///    groups of three after a `,` (`1,000.5`, but not `4,7`); an optional
    ///    fraction and exponent; then, after optional spaces, an optional SI
    ///    prefix (`f`, `p`, `n`, `u` or `µ`, `m`, `k` or `K`, `M`, `G` or `T`)
    ///    and a unit, which is any other text: `100mF` is 0.1, `1e6pΩ` 1e-6.
    ///    In RKM notation a prefix or a one-letter unit is the decimal point:
    ///    `4k7` is 4700, `3V3` 3.3, and `R47` (a prefix or R first) 0.47.
    ///    Ohms are read as `Ω` (U+03A9), however written: `R`, as RKM notation
    ///    writes them, `Ohm` or `Ohms` in any case, or the ohm sign (U+2126):
    ///    `10kOhm` is 10000 Ω, `100 ohms` 100 Ω.  Other text, empty text and
    ///    spaces too, fails.
    ///  * `isNumeric` takes what `number` takes, and gives true or false:
    ///    whether `number` reads it.  A number is, as `number` writes it and
    ///    reads it back; text is when SI or RKM notation says so.
    ///  * `unit` gives the unit `number` reads past the number and prefix: ''
    ///    for `100`, `F` for `100mF`, `Poop` for `56nPoop`, `V` for `3V3`, `Ω`
    ///    for `2R2` and `4.7kOhm`.
    ///  * `inferredUnit` takes a field's name, and gives the unit of that
    ///    field's value on the use; when it has none, or is not a number, the
    ///    unit the symbol's kind gives that field (inferredUnit()), else ''.
    ///    Given none, it gives the unit of the field holding the quantity the
    ///    symbol's kind is chosen by (inferredUnit()), else Value's.
    ///  * `string` writes any value as text: true or false as `true` or
    ///    `false`, and a number rounded to its place, without zeros after its
    ///    last digit but those before the decimal point: in decimal (`4700`,
    ///    `0.5`), or in scientific notation (`1e6`, `1.5e-7`) when decimal would
    ///    need more than five zeros besides its digits.  So `0.1 + 0.2` is
    ///    written `0.3`, and `1.00` `1`.  It writes no array or function.
    ///  * `siString` takes a number, rounded to its place, and optionally a unit ('' unless given)
    ///    and whether micro is written as plain `u` (false unless given, for
    ///    `µ`), and writes the number in SI notation: with the prefix, `f` to
    ///    `T`, that leaves 1 to 999 before it, then the unit, ohms written
    ///    `Ω` as `number` reads them.  siString(1000) is `1k`, siString(4.7e-6,
    ///    'F') `4.7µF`, siString(1000, 'Ohm') `1kΩ`.
    ///  * `rkm` takes a number, rounded to its place, and a unit, and
    ///    optionally whether micro is
    ///    written as plain `u`, and writes the number in RKM notation: as
    ///    siString does, without the unit, the prefix standing for the decimal
    ///    point, or without a prefix the unit's first letter (`R` for `Ω`).
    ///    rkm(4700, 'Ω') is `4k7`, rkm(2.2, 'Ω') `2R2`, rkm(100, 'Ω') `100R`,
    ///    rkm(3.3, 'V') `3V3`; ohms are `R` however the unit writes them, as
    ///    rkm(2.2, 'Ohm') `2R2`.  A fraction with neither prefix nor unit fails.
    ///  * `round`, `floor` and `ceil` take a number, and optionally a whole
    ///    number of decimal places (0 unless given; negative for tens and
    ///    above), and round the number there: to the nearest, halves away from
    ///    zero, down or up (rounded()).  round(2.675, 2) is 2.68, as 2.675 is
    ///    the decimal the number stands for.
    ///  * `e3`, `e6`, `e12`, `e24`, `e48`, `e96` and `e192` take a number, and
    ///    give the nearest value of the IEC 60063 series E3 to E192 (and its
    ///    powers of ten) to it; `floorE3` to `floorE192` the greatest no greater
    ///    than it, and `ceilE3` to `ceilE192` the least no less
    ///    (standardValue()).  e12(5140) is 4700, ceilE12(4701) 5600.
    ///  * `e3Exp`, `e6Exp`, `e12Exp`, `e24Exp`, `e48Exp`, `e96Exp` and
    ///    `e192Exp` take a number, and give the value of the series nearest it
    ///    by ratio (standardValueByRatio()): so the point between two values
    ///    where they turn from one to the other is their geometric mean, not
    ///    their arithmetic one as for `e12` and the rest.  e12Exp(5140) is
    ///    5600, as 5140 is above √(4700 × 5600), about 5130.
    ///  * `[]`, which `ARRAY[N]` names, takes an array and a number, and gives
    ///    the array's element of that number, counting from 0: `[4, 5][1]` is
    ///    5.  A number that is not an element's, as one past the last, or a
    ///    fraction, fails.
    ///  * `filter`, `map` and `containsMatching` take an array and a function
    ///    of one parameter, and call the function on each element in turn:
    ///    `filter` gives an array of the elements it gives true for, in order;
    ///    `map` an array of what it gives for each; `containsMatching` whether
    ///    it gives true for any, calling it on none after the first it does.
    ///    But for `map`'s, the function must give true or false (text taken as
    ///    one).
    ///  * `any`, `all` and `none` take an array of trues and falses (text taken
    ///    as one), and give whether any is true, all are (so when there are
    ///    none), or none is.  Any element that is not true or false fails,
    ///    wherever it is.
    ///  * `contains` takes an array and a value of any type, and gives whether
    ///    an element equals the value, as `==` finds it.  An element `==` would
    ///    not compare with the value, as true or false with a number, is not
    ///    equal to it.
    ///  * `foldl` and `foldr` take an array and a function of two parameters,
    ///    and fold the array with it: `foldl` from its first element, calling
    ///    the function with the value so far and the next element, so that
    ///    foldl([a, b, c], f) is f(f(a, b), c); `foldr` from its last, calling
    ///    it with the element before and the value so far, so that foldr([a, b,
    ///    c], f) is f(a, f(b, c)).  An array of one element gives that element,
    ///    and an empty one fails.
    ///  * `length` takes an array, and gives how many elements it has.
    ///  * `concat` takes an array and a separator, and joins the elements, text
    ///    or numbers (written as `string` writes them), as one text, the
    ///    separator between each two: concat(['a', 1], ', ') is `a, 1`.  An
    ///    element that is true or false, an array or a function fails.
    ///  * `connectedNets` takes nothing, and gives the names of the nets the
    ///    symbol's pins are on, on its use (SymbolUse::connectivity): those of
    ///    its own unit's pins as it is placed, each once, in the order of its
    ///    pins.  A pin alone on its net is on one too, named so
    ///    (`unconnected-(R1-Pad1)`), as the netlist has it.  It fails for a
    ///    use given no connectivity, or one with no sheet of its path.
    ///
    /// Others fail with ErrorCode::InvalidArgument, as do wrong numbers or
    /// types of arguments (typeOf()), text that is wanted as true or false or a
    /// number and is not one, and the failures above; a pattern that is not a
    /// regular expression fails with ErrorCode::InvalidValue.
    struct FunctionApplicationExpression {
        std::string function;
        std::vector<SymbolExpression> arguments;

        friend bool operator==(const FunctionApplicationExpression&, const FunctionApplicationExpression&) = default;
    };

    /// An array of the values of `elements`, in order: `[ELEMENT, ...]`.
    struct ArrayExpression {
        std::vector<SymbolExpression> elements;

        friend bool operator==(const ArrayExpression&, const ArrayExpression&) = default;
    };

    /// A function of `parameters`, one or more, each named differently, giving
    /// the value of `body`: `{PARAMETER, ... -> BODY}`.  The body reads the
    /// parameters, and those of the functions this one is written in, by
    /// ParameterExpression, the innermost of a name hiding the others; and the
    /// use's fields as any expression does.  Its value is a SymbolFunction,
    /// which `filter`, `map`, `containsMatching`, `foldl` and `foldr` call.
    struct FunctionExpression {
        std::vector<std::string> parameters;
        SymbolExpression body;

        friend bool operator==(const FunctionExpression&, const FunctionExpression&) = default;
    };

    /// A function, as a value: a FunctionExpression's parameters and body, and
    /// the values the parameters of the functions it is written in had where it
    /// was worked out, outermost first.
    struct SymbolFunction {
        std::vector<std::string> parameters;
        SymbolExpression body;
        std::vector<std::pair<std::string, SymbolValue>> bound;

        friend bool operator==(const SymbolFunction&, const SymbolFunction&) = default;
    };

    // --- transforms ------------------------------------------------------------------

    /// Sets field `field` to the value of `value`, which is to be text or a
    /// number (written as `string` writes it), adding the field when the
    /// symbol has none by that name.  A new field is hidden, at the symbol's
    /// position, unrotated, in the default font (1.27 mm), and follows the
    /// others.
    ///
    /// Or `null` resets the field from the symbol's definition (the new one,
    /// when the transform replaces the symbol): its text, effects and
    /// visibility become the definition's field's, and its position the
    /// definition's, placed as the symbol is (see SymbolAttribute); a field
    /// the definition does not have is removed.  `Reference` and `Value` may
    /// not be reset, and a symbol with no definition cannot be.
    ///
    /// Every field but `Reference` is one for every use of the symbol's sheet.
    /// `Reference` sets the reference recorded for the use (see transformed()).
    struct FieldTransform {
        std::string field;
        SymbolExpression value;

        friend bool operator==(const FieldTransform&, const FieldTransform&) = default;
    };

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
    ///    (see Schematic::modifySymbols()).
    ///
    /// Only those the definition gives may be set to `null`, which resets
    /// them to what it (the new one, when the transform replaces the symbol)
    /// says: the four `@excludeFrom...` flags, and the pin display (already the
    /// definition's, unless the symbol is replaced).
    struct AttributeTransform {
        /// Without its `@`.
        std::string attribute;
        SymbolExpression value;

        friend bool operator==(const AttributeTransform&, const AttributeTransform&) = default;
    };

    /// The type of attribute `attribute` (named without its `@`), and whether
    /// it can be set; none for an attribute that does not exist.
    struct SymbolAttribute {
        SymbolValueType type = SymbolValueType::Text;
        bool settable = true;
    };

    [[nodiscard]] std::optional<SymbolAttribute> symbolAttribute(std::string_view attribute);

    struct MultiTransform;

    /// A change to a placed symbol.
    using SymbolTransform = std::variant<FieldTransform, AttributeTransform, Indirect<MultiTransform>>;

    /// Makes all of `transforms`, each evaluated against the symbol as it was
    /// before any of them.  No field or attribute may be set twice.
    struct MultiTransform {
        std::vector<SymbolTransform> transforms;

        friend bool operator==(const MultiTransform&, const MultiTransform&) = default;
    };

    /// A field, and the value a transform gives it; none to reset it (`null`).
    struct FieldAssignment {
        std::string field;
        std::optional<std::string> value;

        friend bool operator==(const FieldAssignment&, const FieldAssignment&) = default;
    };

    /// An attribute (without its `@`), and the value a transform gives it:
    /// text, true or false, a number, or SymbolNull.
    struct AttributeAssignment {
        std::string attribute;
        SymbolValue value;

        friend bool operator==(const AttributeAssignment&, const AttributeAssignment&) = default;
    };

    /// What a transform sets, each in the transform's order.
    struct SymbolAssignments {
        std::vector<FieldAssignment> fields;
        std::vector<AttributeAssignment> attributes;

        friend bool operator==(const SymbolAssignments&, const SymbolAssignments&) = default;
    };

    // --- numbers ---------------------------------------------------------------------

    /// A number read in SI or RKM notation, and the unit after it.
    struct Quantity {
        double value = 0.0;
        std::string unit;
        /// Of its last digit, as Number's: as it is written, but to 12
        /// significant digits at most.
        int place = 0;

        friend bool operator==(const Quantity&, const Quantity&) = default;
    };

    /// `text` as the functions `number` and `unit` read it (see
    /// FunctionApplicationExpression); none for text that is not a number.
    [[nodiscard]] std::optional<Quantity> parseQuantity(std::string_view text);

    /// `number`, which is finite, as the function `string` writes it: rounded
    /// to its place.
    [[nodiscard]] std::string numberString(Number number);

    /// `value`, which is finite, as the function `string` writes a number, but
    /// to the last digit that reads back as the same double.
    [[nodiscard]] std::string numberString(double value);

    /// `number`, which is finite, as the function `siString` writes it.
    [[nodiscard]] std::string siString(Number number, std::string_view unit = {}, bool plainMicro = false);

    /// `value`, which is finite, as the function `siString` writes a number,
    /// but to the last digit that reads back as the same double.
    [[nodiscard]] std::string siString(double value, std::string_view unit = {}, bool plainMicro = false);

    /// `number`, which is finite, as the function `rkm` writes it.  Fails with
    /// ErrorCode::InvalidArgument for a fraction with neither prefix nor unit
    /// to stand for its decimal point.
    [[nodiscard]] Result<std::string> rkmString(Number number, std::string_view unit, bool plainMicro = false);

    /// `value`, which is finite, as the function `rkm` writes a number, but to
    /// the last digit that reads back as the same double; fails as that does.
    [[nodiscard]] Result<std::string> rkmString(double value, std::string_view unit, bool plainMicro = false);

    /// Which way a number is rounded.
    enum class Rounding {
        Nearest,  ///< Halves away from zero.
        Down,     ///< Toward minus infinity.
        Up,       ///< Toward infinity.
    };

    /// `number`, which is finite, rounded `how` to `places` decimal places
    /// (negative for tens and above): the decimal it stands for, rounded to its
    /// place, rounded again.  The answer is as precise as that place, or as
    /// `number`, were it less.  The functions `round`, `floor` and `ceil`.
    [[nodiscard]] Number rounded(Number number, Rounding how, int places = 0);

    /// A value of the IEC 60063 series E`series` (3, 6, 12, 24, 48, 96 or 192),
    /// at any power of ten, near `number`, which is finite: the nearest, by
    /// difference (halves up), the greatest no greater, or the least no less,
    /// as `how` says, in the decimal `number` stands for.  The answer is
    /// precise to the series' last digit (2 to E24, 3 beyond); 0 gives 0, and
    /// a negative number the negative of a value, so that Down is still toward
    /// minus infinity.  The functions `e3`, `floorE3`, `ceilE3` and the rest.
    /// Fails with ErrorCode::InvalidArgument for another series.
    [[nodiscard]] Result<Number> standardValue(Number number, int series, Rounding how = Rounding::Nearest);

    /// The value of the IEC 60063 series E`series` nearest `number`, which is
    /// finite, by ratio: of the two around it, the one it is the smaller
    /// multiple of (the greater when it is as much a multiple of each), as the
    /// functions `e3Exp` to `e192Exp` give.  Otherwise as standardValue() with
    /// Rounding::Nearest.
    [[nodiscard]] Result<Number> standardValueByRatio(Number number, int series);

    /// The unit the function `inferredUnit` gives field `field` on `use`, read
    /// as stored when `literal`: that of the field's value (parseQuantity()),
    /// else the one the symbol's kind gives the field, else ''.
    ///
    /// The kind is told by the letters the use's reference starts with, read as
    /// IEEE 315-1975's class designation letters, and gives units to some
    /// fields, by name, ignoring case (our own table):
    ///
    ///  * C, capacitor: Value and Capacitance F; Voltage, Rated Voltage and
    ///    Maximum Voltage V.
    ///  * R, resistor, and RT, thermistor: Value and Resistance Ω; Power and
    ///    Power Dissipation W.
    ///  * L, inductor: Value and Inductance H; Current, Rated Current and
    ///    Saturation Current A; DC Resistance Ω.
    ///  * F, fuse: Value, Current and Rated Current A; Voltage and Rated
    ///    Voltage V.
    ///  * BT, battery: Value and Voltage V; Capacity Ah.
    ///  * Y, crystal: Value and Frequency Hz; Load Capacitance F.
    ///  * D and CR, diode: Voltage, Reverse Voltage and Forward Voltage V;
    ///    Current and Forward Current A.
    ///  * VR, voltage regulator (as a Zener diode): Value and Voltage V; Power W.
    [[nodiscard]] std::string inferredUnit(const SymbolUse& use, std::string_view field, bool literal = false);

    /// The unit the function `inferredUnit` gives given no field: inferredUnit()
    /// of the field holding the quantity the symbol's kind is chosen by, if it
    /// has one and that gives a unit, else of Value.  Those fields, by kind
    /// (our own table): R and RT, Resistance; C, Capacitance; L, Inductance;
    /// F, Current; BT, Capacity; Y, Frequency.
    [[nodiscard]] std::string inferredUnit(const SymbolUse& use);

    // --- using them ------------------------------------------------------------------

    /// What `expression` gives, Dynamic when that is decided only as it is
    /// worked out.  Fails with ErrorCode::InvalidArgument, saying
    /// what is wrong, for a function that does not exist, or is given the wrong
    /// number or types of arguments, and for a parameter that no function it is
    /// written in has, or a function with no parameters, one without a name, or
    /// two alike.  It does not look at the connectivity `connectedNets` needs.
    [[nodiscard]] Result<SymbolValueType> typeOf(const SymbolExpression& expression);

    /// A predicate made ready to test uses with.
    using SymbolTest = std::function<Result<bool>(const SymbolUse&)>;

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
    /// under what name (`lib_name`), Schematic::modifySymbols() decides.
    struct TransformedSymbol {
        SymbolInstanceItem symbol;
        std::shared_ptr<const Symbol> definition;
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
    /// no other use, as it may be another's (Schematic::modifySymbols() keeps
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

    /// A field or attribute that Schematic::modifySymbols() changed.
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
        /// A field's name, or an attribute's with its `@` (`@symbol`).
        std::string field;
        /// As text (true or false as `true` or `false`, numbers as `string`
        /// writes them); none for a field the symbol had not, or has no more.
        std::optional<std::string> before;
        std::optional<std::string> after;

        friend bool operator==(const FieldChange&, const FieldChange&) = default;
    };

    /// What Schematic::modifySymbols() did.
    struct SymbolModificationReport {
        /// How many placed symbols passed the predicate on some use in scope.
        std::size_t matched = 0;
        /// How many of those changed.
        std::size_t changed = 0;
        /// Each field and attribute changed: symbol by symbol, in the order of
        /// the first use each passed on (page order, then document order);
        /// each symbol's shared attributes in the order SymbolAttribute lists
        /// them, its fields in its order (those added after), then its units
        /// and references, use by use.
        std::vector<FieldChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        /// Such as oddities in the project's list of top-level sheets.
        std::vector<Error> warnings;
    };

}  // namespace qicad::schematic
