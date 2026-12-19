/// @file
/// Evaluating design-rule conditions against the items they test.  The
/// conventions of CustomRules.hpp apply.
#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::customRules {

    /// A value an expression computes.  Lengths are nanometres (a bare
    /// number's unit: `1mm` is 1e6, `1mil` is 25400), angles degrees and
    /// times picoseconds.  Booleans are the numbers 1 and 0.
    struct Value {
        /// What kind of value it is.
        enum class Kind {
            Undefined,  ///< A missing or inapplicable property, or an unsupported function.
            Null,       ///< `null`, or an absent optional numeric property.
            Number,     ///< A number.
            String,     ///< Text.
        };

        Kind kind = Kind::Undefined;  ///< What kind of value it is.
        double number = 0.0;          ///< The number, for Kind::Number.
        std::string text;             ///< The text, for Kind::String.
        /// For text that names several things joined, as a net's effective class does
        /// (`HighSpeed,Power`), each of them: text compared with it for equality equals it
        /// if it equals one of them, as a wildcard where it has `*` or `?`, or the whole.
        std::vector<std::string> parts{};

        /// A value that is missing or does not apply.
        [[nodiscard]] static Value undefined() { return {}; }

        /// The value `null`.
        [[nodiscard]] static Value null() { return {Kind::Null, 0.0, {}}; }

        /// A number.
        [[nodiscard]] static Value of(double number) { return {Kind::Number, number, {}}; }

        /// A Boolean: 1 or 0.
        [[nodiscard]] static Value of(bool truth) { return {Kind::Number, truth ? 1.0 : 0.0, {}}; }

        /// A text.
        [[nodiscard]] static Value of(std::string text) { return {Kind::String, 0.0, std::move(text)}; }

        /// A text that names several things joined, each of them in `parts`.
        [[nodiscard]] static Value of(std::string text, std::vector<std::string> parts) { return {Kind::String, 0.0, std::move(text), std::move(parts)}; }

        friend bool operator==(const Value&, const Value&) = default;
    };

    /// An item a condition names as `A` or `B`.  Property and function names
    /// arrive in lower case, with the underscores written (`pad_type` for
    /// the display name "Pad Type"; `netname`, `netclass` and
    /// `componentclass` are compact names, not "net_name" and the like), and
    /// deprecated function spellings as their current names
    /// (`intersectskeepout` for `insideArea`).  Either gives
    /// Value::undefined() for a name the item does not have.
    class Subject {
    public:
        virtual ~Subject() = default;

        /// The property `name` on the layer under test.
        [[nodiscard]] virtual Value property(std::string_view name, std::string_view layer) const = 0;

        /// The member function `name` called with `arguments`; `other` is the
        /// other item of the pair, if any (for the `A`/`B` courtyard
        /// selectors).
        [[nodiscard]] virtual Value call(std::string_view name, std::span<const Value> arguments, std::string_view layer, const Subject* other) const = 0;

        /// `.Parent`: the footprint the item is in, if any.
        [[nodiscard]] virtual const Subject* parent() const { return nullptr; }
    };

    /// A compiled condition or assertion expression.  Copies share the
    /// compiled form.
    ///
    /// Evaluation (the specification's, with conventions of this library
    /// where it is silent, marked *):
    ///  * Names are case-insensitive.  String equality ignores case; a quoted
    ///    string on the right of `==` or `!=` is a pattern: `*` and `?` match
    ///    the whole string.  Pattern-taking function arguments match through
    ///    the Subject, which interprets them.
    ///  * Undefined and null coerce to the number and the Boolean zero, so
    ///    `!undefined` is true and an undefined condition is false.  Both
    ///    `undefined == X` and `undefined != X` are false.  `null == null`
    ///    and `X == null` for an absent optional property are true.
    ///  * Ordered comparisons and arithmetic coerce their operands to
    ///    numbers; text coerces to zero.  *Text that reads wholly as a
    ///    decimal number coerces to that number, and equals it; other text
    ///    and a number are unequal.
    ///  * A bare number is in nanometres when it is a length.
    ///  * `A`, `B` and `AB` without a member, and every `AB.` function, are
    ///    undefined.  `L` and `L.Layer` are the layer under test.
    class Condition {
    public:
        /// The unconditional condition (always true).
        Condition();

        /// Compile `expression` (see checkExpression() for what is valid).  A
        /// blank expression is unconditional.
        [[nodiscard]] static Result<Condition> compile(std::string_view expression);

        /// Whether the condition holds for `a` and, for a pair test, `b`
        /// (null for a single-item test, when `B` is undefined) on `layer`.
        [[nodiscard]] bool test(const Subject& a, const Subject* b, std::string_view layer) const;

        /// The value of the expression for `a` and `b` on `layer`.
        [[nodiscard]] Value evaluate(const Subject& a, const Subject* b, std::string_view layer) const;

        /// Whether the expression was blank.
        [[nodiscard]] bool unconditional() const noexcept;

        /// Whether the expression names `B` (or `B.Parent`).
        [[nodiscard]] bool refersToB() const noexcept;

        /// The functions the expression calls (current spellings, lower case,
        /// each once).
        [[nodiscard]] const std::vector<std::string>& functions() const noexcept;

        /// The functions the expression calls as it spells them (lower case, each
        /// once): an older spelling is not its current one.
        [[nodiscard]] const std::vector<std::string>& spelledFunctions() const noexcept;

        /// The item properties the expression reads, lower case, each once, those
        /// of a parent as `parent.NAME`.
        [[nodiscard]] const std::vector<std::string>& properties() const noexcept;

        /// One area selector call of the expression: `intersectsArea`, or
        /// `intersectsKeepout` under any of its spellings (`insideArea` is a
        /// deprecated one of them).  A compatibility check reads it to see what
        /// the call's receiver and selector establish.
        struct AreaCall {
            /// The item the call is on.
            enum class Receiver {
                A,  ///< The first item.
                B,  ///< The second item.
                AB  ///< Undefined here, as every `AB.` function is; kept so a check can report the call.
            };
            Receiver receiver = Receiver::A;  ///< Which of the two items it is called on.
            /// The selector argument's text, when the argument is a plain string
            /// literal.  A pattern's `*` and `?` still match several names.
            std::string selector{};
            /// Whether the selector argument is a plain string literal.
            bool selectorIsLiteral = false;
            /// The values of the positive `Type ==` comparisons that hold for
            /// the call's own receiver whenever the call's value decides the
            /// expression's result, as written: the receiver is one of them
            /// wherever the call matters.  Empty when no comparison restricts
            /// it; a guard on the other item never appears here.
            std::vector<std::string> typeGuards{};
        };

        /// The area selector calls of the expression, in the order it writes
        /// them.
        [[nodiscard]] std::vector<AreaCall> areaCalls() const;

        /// One read of an item property, not through a parent, with what the
        /// expression establishes about the type of the item it is read on.
        /// A compatibility check reads it where a property is documented for
        /// some types of item only.
        struct PropertyRead {
            /// The property, lower case.
            std::string name{};
            /// The item it is read on.
            AreaCall::Receiver receiver = AreaCall::Receiver::A;
            /// As AreaCall::typeGuards, for the item the property is read on:
            /// the item is one of these types wherever the read matters.
            std::vector<std::string> typeGuards{};
        };

        /// The property reads of the expression, not through a parent, in the
        /// order it writes them, each time it writes one.
        [[nodiscard]] std::vector<PropertyRead> propertyReads() const;

        struct Node;

    private:
        explicit Condition(std::shared_ptr<const Node> root, bool refersToB, std::vector<std::string> functions, std::vector<std::string> spellings,
                           std::vector<std::string> properties);

        std::shared_ptr<const Node> _root;
        bool _refersToB = false;
        std::vector<std::string> _functions;
        std::vector<std::string> _spellings;
        std::vector<std::string> _properties;
    };

    /// Wildcard matching as pattern-taking functions use it: `*` matches any
    /// sequence and `?` one character; everything else, case included, must
    /// be equal.
    [[nodiscard]] bool wildcardMatch(std::string_view pattern, std::string_view text);

}  // namespace qicad::customRules
