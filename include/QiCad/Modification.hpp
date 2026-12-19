/// @file
/// The expression language that chooses items by their fields and attributes
/// and changes them: Schematic::modifyItems() and Board::modifyItems() read it
/// with a Language of their own, which names the attributes `@NAME` reads and sets and
/// the functions besides those of the language itself, and evaluate it against a
/// Subject, the item as one use of it shows it.  Schematic/ItemModification.hpp
/// and Board/ItemModification.hpp give the languages of their items.
///
/// A field's value is text, as the subject shows it with its text variables
/// expanded, or as stored for `$$(...)` and the literal comparisons; a field the
/// subject does not have reads as the empty string.
///
/// The text forms are of one expression language:
///
///     $(Value) == '100nF' && $(Reference) ~~ 'C.*' && $(Reference) != 'C12'
///     [Value = '1µF', Modification Count = 1 if $(Modification Count) == '' else number($(Modification Count)) + 1]
///     [@symbol = 'Device:C_Small', @orientation = 90, Footprint = null]
///
/// A value is text, true or false, a number, an array, a function or null:
///
///  * Text is a quoted string, a field's value `$(FIELD)` or as stored
///    `$$(FIELD)`, or texts joined by `++`.
///  * `@NAME` is one of the item's attributes, which its Language names,
///    each text, true or false, a number or an array; some read as null
///    when the item has no value for them (Attribute::optional).  Some
///    attributes give another item, an object (Language::objects), whose
///    fields and attributes follow a `.`: `@owner.$(Reference)`,
///    `@owner.$$(Value)` and `@owner.@positionX` read those of a field's
///    owner, as null (or, a field, the empty string) when there is none.
///  * True or false is `true` or `false`; a comparison of two values by `==`,
///    `!=`, `~~` (the first matches the regular expression the second is) or
///    `!~` (does not), or with every field in either read as stored by `===`,
///    `!==`, `~~~` or `!~~`; a comparison of two numbers by `<`, `<=`, `>` or
///    `>=`; or trues and falses combined by `&&`, `||` and `!`.
///  * A number is written in decimal (`4.7`, `1e-6`), or worked out from others
///    with `+`, `-`, `*` and `/`, and `-` negating.  It is a value and the place
///    of its last digit (Number), which arithmetic keeps track of: `1.00` is 1
///    to hundredths, and `1.00 * 3` 3 to hundredths.
///  * `X if CONDITION else Y` is X when CONDITION is true, else Y.  When X and Y
///    differ in type, it has the type of the one chosen, which is checked where
///    it is used as it is worked out: `1 if C else 'x'` may be added to only
///    when C is true.
///  * An array is written `[VALUE, ...]`, its values of any types, and
///    `ARRAY[N]` is its element numbered N, counting from 0: `[4, 'a'][1]` is
///    `'a'`.  `filter` and `map` make arrays from others.
///  * A function is written `{PARAMETER, ... -> VALUE}`, as `{element ->
///    isNumeric(element)}` or `{sum, element -> sum + element}`: within VALUE,
///    each PARAMETER is the value the function is called with in its place.
///    `filter`, `map` and `containsMatching` take functions of one parameter,
///    and call them on each element of an array; `foldl` and `foldr` take
///    functions of two, and fold an array with them.
///  * An element of an array, and a parameter, is of the type of the value it
///    holds, which is checked where it is used as it is worked out, as for `if`.
///  * Functions of the language, written `NAME(ARGUMENT, ...)`, read and write
///    numbers in SI and RKM notation, and look through arrays: see
///    FunctionApplicationExpression.
///  * `null` is no value: a transform sets a field or attribute to it, to
///    reset or remove it (as its language's user says), and an attribute the
///    item has no value for reads as it.  `==` finds null equal to null
///    alone, and `!=` the reverse; no other function takes it.
///
/// Where true or false is wanted, text is taken as one: true when, trimmed and
/// in lower case, it is `true` or `1`, false when `false` or `0`; other text
/// fails there.  Where text is wanted, a number is taken as text, written as
/// `string(...)` writes it.  There are no other conversions: `number(...)`
/// reads text as a number, and `string(...)` writes true or false as text.  But
/// `==` finds text equal to a number when it reads as that number with its SI
/// prefix or without it: `'100µF' == 100` and `'100µF' == 0.0001` are both true.
/// Arrays and functions are taken as nothing else, nor written as text.
///
/// A number's value is a double, which holds most decimals only nearly, so its
/// digits past its place are taken for that error: a number is written rounded
/// to its place, `0.1 + 0.2` as `0.3`, and `==` finds two numbers equal when
/// they agree to one decimal place past the finer of them: `29.9 ==
/// 29.89999999999965`, `'30R0' == 29.99999999999951`, `0.1 + 0.2 - 0.3 == 0`,
/// but not `29.9 == '30R0'` nor `'1k' == 1020`.  See
/// FunctionApplicationExpression.
///
/// Loosest first: `if` and `else` (whose last part may be another), `||`, `&&`,
/// the comparisons, `++`, `+` and `-`, `*` and `/`, `!` and negation, then
/// `[N]`; parentheses group.  So `!$(A) == 'x'` is `(!$(A)) == 'x'`, and
/// `-A[0]` is `-(A[0])`.
///
/// A predicate is an expression that is true or false, or text taken as one.
/// A transform is a statement `FIELD = EXPRESSION`, whose expression is text, a
/// number or null, or `@ATTRIBUTE = EXPRESSION`, whose expression is of the
/// attribute's type or null, or a bracketed, comma-separated list of them.
/// Every expression is evaluated against the item as it was, before anything
/// is set, so `[A = $(B), B = $(A)]` swaps them, and nothing may be set twice.
///
/// A field's name, before `=` and in `$(...)`, is as it is, spaces and all, up
/// to the `=` (or `,` or `]`) or `)`, trimmed; or quoted, as it must be to hold
/// those, or to start with `@` before `=`.  A name of one word (letters, digits
/// and `_`) may be written without the parentheses, right after the `$` or
/// `$$`: `$Reference` is `$(Reference)`.  An attribute's name follows its `@`
/// directly, letters and digits, or in parentheses: `@(name)` is `@name`.  Strings are quoted with `'` or `"`; within one, a backslash before
/// its quote or another backslash stands for that (`'it\'s'`), and any other is
/// kept, as regular expressions have them (`'C\d+'`).  Functions' and
/// parameters' names and `true`, `false`, `if` and `else` are words: letters,
/// digits and `_`, not starting with a digit.  A parameter may not be named
/// `true`, `false`, `null`, `if` or `else`, nor two of one function's alike.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::modification {

    class Subject;
    struct Language;

    /// @name Expressions
    /// @{

    /// What an expression gives.
    enum class ValueType {
        Text,      ///< Text.
        Boolean,   ///< True or false.
        Number,    ///< A Number.
        Array,     ///< ArrayValue.
        Function,  ///< FunctionValue.
        Null,      ///< NullValue: `null`.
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
        double value = 0.0;  ///< The number itself.
        int place = 0;       ///< The decimal place it is precise to, as a power of ten: -2 for hundredths, 3 for thousands.

        /// `value` as precise as the function `string` would write it, to 12
        /// significant digits at most: 4700 to units, 0.25 to hundredths, 1e6 to
        /// millions.
        [[nodiscard]] static Number of(double value);

        friend bool operator==(const Number&, const Number&) = default;
    };

    struct ArrayValue;
    struct FunctionValue;

    /// `null`: no value, which a transform sets a field or attribute to, to
    /// reset or remove it as the language's user says (see FieldTransform and
    /// AttributeTransform), and what an attribute the item has no value for
    /// reads as (Attribute::optional).  Only `==` and `!=` take it.
    struct NullValue {
        friend bool operator==(const NullValue&, const NullValue&) = default;
    };

    /// The value of an expression.
    using Value = std::variant<std::string, bool, Number, Indirect<ArrayValue>, Indirect<FunctionValue>, NullValue>;

    /// An array: values in order, of any types, arrays and functions too.
    struct ArrayValue {
        std::vector<Value> elements;  ///< The values.

        friend bool operator==(const ArrayValue&, const ArrayValue&) = default;
    };

    /// A value as written.
    struct ConstantExpression {
        ConstantExpression() = default;

        /// The text `text`.
        explicit ConstantExpression(std::string text) : value(std::move(text)) {}

        /// The text `text`.
        explicit ConstantExpression(const char* text) : value(std::string(text)) {}

        /// True or false.
        explicit ConstantExpression(bool truth) : value(truth) {}

        /// Number::of(number).
        explicit ConstantExpression(double number) : value(Number::of(number)) {}

        /// The number `number`.
        explicit ConstantExpression(Number number) : value(number) {}

        /// The value `null`.
        explicit ConstantExpression(NullValue null) : value(null) {}

        Value value;  ///< The value.

        friend bool operator==(const ConstantExpression&, const ConstantExpression&) = default;
    };

    /// The value of field `field` (Subject::field()), text: `$(...)`, or as
    /// stored `$$(...)`.  Read of the item, or when `through` names object
    /// attributes, of the item the last gives of the one before it, as
    /// `@owner.$(Reference)` (Subject::object()).
    struct FieldValueExpression {
        std::string field;     ///< The field's name.
        bool literal = false;  ///< Whether it is read as stored, its text variables unexpanded.
        /// The object attributes it is read through, without their `@`; none to read it of the item.
        std::vector<std::string> through = {};

        friend bool operator==(const FieldValueExpression&, const FieldValueExpression&) = default;
    };

    /// The value of the item's attribute `attribute`, named without its `@`
    /// (see Language::attributes): `@NAME`.
    struct AttributeValueExpression {
        std::string attribute;  ///< The attribute's name.
        /// As FieldValueExpression::through: `@owner.@positionX`.
        std::vector<std::string> through = {};

        friend bool operator==(const AttributeValueExpression&, const AttributeValueExpression&) = default;
    };

    /// The value of parameter `name` of the function (FunctionExpression) it is
    /// written in, or of one that function is written in: the name as it is.
    struct ParameterExpression {
        std::string name;  ///< The parameter's name.

        friend bool operator==(const ParameterExpression&, const ParameterExpression&) = default;
    };

    struct FunctionApplicationExpression;
    struct ArrayExpression;
    struct FunctionExpression;

    /// A value computed from an item's fields and attributes.
    using Expression = std::variant<ConstantExpression, FieldValueExpression, ParameterExpression, Indirect<FunctionApplicationExpression>,
                                    Indirect<ArrayExpression>, Indirect<FunctionExpression>, AttributeValueExpression>;

    /// An expression that is true or false, or text taken as one: a test of an
    /// item (Subject).
    using Predicate = Expression;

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
    ///    compared with nothing else, and functions with nothing.  Null equals
    ///    null, and nothing else (so `@clearance == null` is whether a
    ///    footprint has no clearance of its own).  Others are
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
    ///    differ in type, so may what it gives (ValueType::Dynamic), and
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
    ///    field's value; when it has none, or is not a number, the unit the
    ///    item's kind gives that field (inferredUnit()), else ''.  Given none,
    ///    it gives the unit of the field holding the quantity the item's kind
    ///    is chosen by (inferredUnit()), else Value's.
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
    ///
    /// A language may add functions of its own (LanguageFunction).  Others fail with ErrorCode::InvalidArgument, as do wrong numbers or
    /// types of arguments (typeOf()), text that is wanted as true or false or a
    /// number and is not one, and the failures above; a pattern that is not a
    /// regular expression fails with ErrorCode::InvalidValue.
    struct FunctionApplicationExpression {
        std::string function;               ///< The function's name.
        std::vector<Expression> arguments;  ///< What it is applied to, in order.

        friend bool operator==(const FunctionApplicationExpression&, const FunctionApplicationExpression&) = default;
    };

    /// An array of the values of `elements`, in order: `[ELEMENT, ...]`.
    struct ArrayExpression {
        std::vector<Expression> elements;  ///< Its elements.

        friend bool operator==(const ArrayExpression&, const ArrayExpression&) = default;
    };

    /// A function of `parameters`, one or more, each named differently, giving
    /// the value of `body`: `{PARAMETER, ... -> BODY}`.  The body reads the
    /// parameters, and those of the functions this one is written in, by
    /// ParameterExpression, the innermost of a name hiding the others; and the
    /// use's fields as any expression does.  Its value is a FunctionValue,
    /// which `filter`, `map`, `containsMatching`, `foldl` and `foldr` call.
    struct FunctionExpression {
        std::vector<std::string> parameters;  ///< The names of its parameters.
        Expression body;                      ///< What it gives.

        friend bool operator==(const FunctionExpression&, const FunctionExpression&) = default;
    };

    /// A function, as a value: a FunctionExpression's parameters and body, and
    /// the values the parameters of the functions it is written in had where it
    /// was worked out, outermost first.
    struct FunctionValue {
        std::vector<std::string> parameters;               ///< The names of its parameters.
        Expression body;                                   ///< What it gives.
        std::vector<std::pair<std::string, Value>> bound;  ///< The values of the outer functions' parameters, by name.

        friend bool operator==(const FunctionValue&, const FunctionValue&) = default;
    };
    /// @}

    /// @name Numbers
    /// @{

    /// A number read in SI or RKM notation, and the unit after it.
    struct Quantity {
        double value = 0.0;  ///< The number.
        std::string unit;    ///< The text after the number; empty for none.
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

    /// The unit the function `inferredUnit` gives field `field` of `subject`,
    /// read as stored when `literal`: that of the field's value
    /// (parseQuantity()), else the one the item's kind gives the field, else ''.
    ///
    /// The kind is told by the letters the item's Reference field starts with, read as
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
    [[nodiscard]] std::string inferredUnit(const Subject& subject, std::string_view field, bool literal = false);

    /// The unit the function `inferredUnit` gives given no field: inferredUnit()
    /// of the field holding the quantity the item's kind is chosen by, if it
    /// has one and that gives a unit, else of Value.  Those fields, by kind
    /// (our own table): R and RT, Resistance; C, Capacitance; L, Inductance;
    /// F, Current; BT, Capacity; Y, Frequency.
    [[nodiscard]] std::string inferredUnit(const Subject& subject);

    /// The field holding the quantity an item of the kind its reference
    /// `reference` tells (by its letters, as inferredUnit() reads them) is
    /// chosen by, from the table of inferredUnit(subject): `Capacitance` for
    /// `C12`, `Resistance` for `R3`; empty for kinds with none.
    [[nodiscard]] std::string_view quantityField(std::string_view reference);
    /// @}

    /// @name What is read
    /// @{

    /// The item an expression reads: its fields and attributes, as one use of
    /// it shows them.  Each language reads its own kind (schematic::SymbolUse).
    class Subject {
    public:
        virtual ~Subject() = default;

        /// The value of field `name`, as stored when `literal`, else with its
        /// text variables expanded; empty when the item has no such field.
        [[nodiscard]] virtual std::string field(std::string_view name, bool literal = false) const = 0;

        /// The value of attribute `attribute` (named without its `@`), one its
        /// language has, of the type the language gives it: null for one the
        /// item's own language (language()) does not have.
        [[nodiscard]] virtual Result<Value> attribute(std::string_view attribute) const = 0;

        /// The language of the item's own kind, when the expressions read it
        /// in a wider one (merged()), as Schematic::modifyItems() reads every
        /// kind of item in one: the attributes, functions and fields it has.
        /// Null when it has all the expressions' language names.
        ///
        /// An item lacks what its own language does not name.  It reads an
        /// attribute it lacks as null, and its fields, when it has none, as
        /// the empty string; a predicate that fails on it and reads something
        /// it lacks (an attribute, a function, or a field when it has none) is
        /// false for it (compile()); and a transform cannot set what it lacks
        /// (assignments()).
        [[nodiscard]] virtual const Language* language() const { return nullptr; }

        /// The item object attribute `name` gives (Language::objects), as
        /// `@owner` gives a field's owner; null when it gives none, when what
        /// is read of it is null, or the empty string for a field.
        [[nodiscard]] virtual const Subject* object(std::string_view name) const {
            (void)name;
            return nullptr;
        }

    protected:
        Subject() = default;
        Subject(const Subject&) = default;
        Subject(Subject&&) = default;
        Subject& operator=(const Subject&) = default;
        Subject& operator=(Subject&&) = default;
    };
    /// @}

    /// @name Transforms
    /// @{

    /// Sets field `field` to the value of `value`, which is to be text or a
    /// number (written as `string` writes it), or null; what that does, the
    /// language's user says.
    struct FieldTransform {
        std::string field;  ///< The field's name.
        Expression value;   ///< What gives its value.

        friend bool operator==(const FieldTransform&, const FieldTransform&) = default;
    };

    /// Sets attribute `attribute` to the value of `value`, which is to be of
    /// the attribute's type, or null where the language allows it.
    struct AttributeTransform {
        /// Without its `@`.
        std::string attribute;
        Expression value;  ///< What gives its value.

        friend bool operator==(const AttributeTransform&, const AttributeTransform&) = default;
    };

    struct MultiTransform;

    /// A change to an item.
    using Transform = std::variant<FieldTransform, AttributeTransform, Indirect<MultiTransform>>;

    /// Makes all of `transforms`, each evaluated against the item as it was
    /// before any of them.  No field or attribute may be set twice.
    struct MultiTransform {
        std::vector<Transform> transforms;  ///< The changes.

        friend bool operator==(const MultiTransform&, const MultiTransform&) = default;
    };

    /// A field, and the value a transform gives it; none for null.
    struct FieldAssignment {
        std::string field;                 ///< The field's name.
        std::optional<std::string> value;  ///< Its value; none to reset or remove it.

        friend bool operator==(const FieldAssignment&, const FieldAssignment&) = default;
    };

    /// An attribute (without its `@`), and the value a transform gives it: of
    /// its type (text taken as true or false, numbers written as text, where
    /// those are wanted), or NullValue.
    struct AttributeAssignment {
        std::string attribute;  ///< The attribute's name.
        Value value;            ///< Its value.

        friend bool operator==(const AttributeAssignment&, const AttributeAssignment&) = default;
    };

    /// What a transform sets, each in the transform's order.
    struct Assignments {
        std::vector<FieldAssignment> fields;          ///< The fields set.
        std::vector<AttributeAssignment> attributes;  ///< The attributes set.

        friend bool operator==(const Assignments&, const Assignments&) = default;
    };
    /// @}

    /// @name Languages
    /// @{

    /// An attribute: its type, whether it can be set, whether it can be set to
    /// null, and whether it reads as null when the item has no value for it.
    struct Attribute {
        ValueType type = ValueType::Text;  ///< The type of its value.
        bool settable = true;              ///< Whether a transform can set it.
        bool nullable = false;             ///< Whether a transform can set it to null.
        /// Whether it reads as null when the item has none (as a footprint's
        /// clearance it does not override): then what reads it is checked
        /// as it is worked out, as for an `if` whose values differ in type
        /// (ValueType::Dynamic).
        bool optional = false;
        /// For an array: the type of its elements, each taken as one as a
        /// value set to the attribute is (text, a number written as text).
        ValueType elements = ValueType::Text;

        friend bool operator==(const Attribute&, const Attribute&) = default;
    };

    /// An attribute of a language, by name (without its `@`).
    struct NamedAttribute {
        std::string name;     ///< The attribute's name.
        Attribute attribute;  ///< The attribute.
    };

    /// Attributes of which a transform may set only one, as each does the same
    /// thing (`effect`, as `replace the symbol`), in the order messages list
    /// them.
    struct ExclusiveAttributes {
        std::vector<std::string> attributes;  ///< The attributes' names.
        std::string effect;                   ///< What each of them does.
    };

    /// A function a language has besides those of the language itself, written
    /// `NAME(ARGUMENT, ...)`.
    struct LanguageFunction {
        std::string name;  ///< The function's name.
        /// The types of its arguments, the last for any after it; it takes from
        /// `least` to `most` of them.
        std::vector<ValueType> takes;
        std::size_t least = 0;              ///< The fewest arguments it takes.
        std::size_t most = 0;               ///< The most arguments it takes.
        ValueType gives = ValueType::Text;  ///< The type of its value.
        /// Its value on `subject`, given `values` of the types it takes,
        /// checked but not converted (where text is taken, a number may be
        /// given; where true or false, text), reading fields as stored when
        /// `stored`.  Its name must not be one of the language's own.
        std::function<Result<Value>(const Subject& subject, const std::vector<Value>& values, bool stored)> call;
    };

    struct Language;

    /// An attribute that gives another item, an object.  Its fields and
    /// attributes are read after a `.`, as `@owner.$(Reference)` and
    /// `@owner.@positionX`, in that item's language, which `language` gives.
    ///
    /// It is not a value of its own, and cannot be set.
    struct ObjectAttribute {
        std::string name;  ///< The attribute's name, without its `@`.
        /// What gives the language of the other item.
        std::function<const Language&()> language;
    };

    /// What one kind of item gives the language: its attributes, its own
    /// functions, the fields that may not be set to null, and the attributes
    /// set only one at a time.
    struct Language {
        /// The item, as messages name it: `symbol`.
        std::string subject;
        std::vector<NamedAttribute> attributes;   ///< Its items' attributes.
        std::vector<LanguageFunction> functions;  ///< The functions it adds.
        /// Fields every item has, which may not be set to null.
        std::vector<std::string> requiredFields;
        std::vector<ExclusiveAttributes> exclusive;  ///< The attributes of which a transform may set only one.
        /// Whether its items have fields, which `$(FIELD)` reads and
        /// `FIELD = VALUE` sets.
        bool fields = true;
        /// Its attributes that give other items (Subject::object()).
        std::vector<ObjectAttribute> objects;

        /// Object attribute `name`; null when there is none.
        [[nodiscard]] const ObjectAttribute* object(std::string_view name) const;

        /// Attribute `name` (without its `@`); none when there is none.
        [[nodiscard]] std::optional<Attribute> attribute(std::string_view name) const;

        /// Function `name` of this language; null when there is none.
        [[nodiscard]] const LanguageFunction* function(std::string_view name) const;
    };

    /// One language for items of every one of `languages`' kinds, as
    /// `subject` (`item`): every attribute of any, each reading as null on
    /// items that lack it (Attribute::optional), settable and nullable when
    /// it is in any; every function of any (the first of a name); the
    /// required fields and exclusive attributes of all; every object
    /// attribute of any, read in the languages of all that have it, merged;
    /// and fields when any has them.  An attribute named alike in two must be of one type, and
    /// of one element type, which a failed assertion says.  What each item
    /// has is its own language's (Subject::language()).
    [[nodiscard]] Language merged(std::string subject, const std::vector<const Language*>& languages);
    /// @}

    /// @name Using them
    ///
    /// Each takes the Language the expression is of, which what it makes (a
    /// Test) keeps a reference to: it must outlive that.
    /// @{

    /// What `expression` gives, Dynamic when that is decided only as it is
    /// worked out.  Fails with ErrorCode::InvalidArgument, saying what is wrong,
    /// for a function or attribute that does not exist, a function given the
    /// wrong number or types of arguments, and for a parameter that no function
    /// it is written in has, or a function with no parameters, one without a
    /// name, or two alike.
    [[nodiscard]] Result<ValueType> typeOf(const Expression& expression, const Language& language);

    /// A predicate made ready to test subjects with.
    using Test = std::function<Result<bool>(const Subject&)>;

    /// `predicate` made ready to test subjects with, the regular expressions
    /// written in it compiled.  Fails as typeOf() does, and with
    /// ErrorCode::InvalidArgument when it is a number; and with
    /// ErrorCode::InvalidValue for a pattern written in it that is not a
    /// regular expression.  The test fails as evaluate() does, but gives
    /// false instead on a subject that lacks something the predicate reads
    /// (Subject::language()): so `@length > 10` passes over a junction.
    [[nodiscard]] Result<Test> compile(const Predicate& predicate, const Language& language);

    /// Whether `subject` passes `predicate`; fails as compile() and the test
    /// do.  To test many, compile() once.
    [[nodiscard]] Result<bool> matches(const Predicate& predicate, const Subject& subject, const Language& language);

    /// The value of `expression` on `subject`.  Fails as typeOf() does, and as
    /// FunctionApplicationExpression says.
    [[nodiscard]] Result<Value> evaluate(const Expression& expression, const Subject& subject, const Language& language);

    /// The fields and attributes `transform` sets on `subject`, and their
    /// values, in order, all evaluated against `subject`.  Fails, with the
    /// field or attribute and reason, when an expression cannot be evaluated or
    /// is of the wrong type (a field's true or false), or is null where that is
    /// not allowed; and with ErrorCode::InvalidArgument when a field has no
    /// name, an attribute does not exist or cannot be set, either is set twice,
    /// or more than one of some exclusive attributes is set.  Whether an
    /// attribute exists, can be set and to null, and what type it takes, is
    /// as the subject's own language says, when it has one
    /// (Subject::language()); so is whether it has fields.
    [[nodiscard]] Result<Assignments> assignments(const Transform& transform, const Subject& subject, const Language& language);

    /// `value` where text is wanted: text as it is, a number as the function
    /// `string` writes it, true or false as `true` or `false`, and null as
    /// `null`; an array or function as messages show it.
    [[nodiscard]] std::string textOf(const Value& value);

    /// Whether `expression` calls function `function` anywhere in it (as a
    /// language's user may need to know, to give its subjects what it reads).
    [[nodiscard]] bool calls(const Expression& expression, std::string_view function);

    /// Whether any expression of `transform` calls function `function`.
    [[nodiscard]] bool calls(const Transform& transform, std::string_view function);

    /// Whether `expression` reads attribute `attribute` (named without its
    /// `@`) anywhere in it.
    [[nodiscard]] bool reads(const Expression& expression, std::string_view attribute);

    /// Whether any expression of `transform` reads attribute `attribute`.
    [[nodiscard]] bool reads(const Transform& transform, std::string_view attribute);

    /// Reads a predicate's text form.  Fails with ErrorCode::InvalidSyntax,
    /// saying where and what was expected, and with ErrorCode::InvalidArgument
    /// where it is of the wrong type, or for a function or attribute that does
    /// not exist or takes other arguments.
    [[nodiscard]] Result<Predicate> parsePredicate(std::string_view text, const Language& language);

    /// Reads a transform's text form.  Fails as parsePredicate() does, and with
    /// ErrorCode::InvalidArgument for a field or attribute set twice.
    [[nodiscard]] Result<Transform> parseTransform(std::string_view text, const Language& language);
    /// @}

}  // namespace qicad::modification
