// Choosing placed symbols by their fields, and changing those fields: the
// expressions and transforms of Schematic/SymbolModification.hpp,
// their text forms, and the Schematic members that use them.
//
// None of this is in the format documents: it is the library's own, and so
// are its conventions (missing fields read as empty, new fields hidden at the
// symbol's position, a use's reference read and recorded as annotation does,
// numbers as below).
#include "QiCad/Schematic/SymbolModification.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/ProjectSheets.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"

namespace qicad {

    namespace schematic {

        namespace {

            // --- fields ------------------------------------------------------------

            /// The text of `symbol`'s first property named `name`, or the empty
            /// string; a view into the symbol.
            std::string_view fieldText(const SymbolInstanceItem& symbol, std::string_view name) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                return found == symbol.properties.end() ? std::string_view() : std::string_view(found->text.text);
            }

            /// The text of `symbol`'s first property named `name`; none without one.
            std::optional<std::string> propertyText(const SymbolInstanceItem& symbol, std::string_view name) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                return found == symbol.properties.end() ? std::nullopt : std::optional(found->text.text);
            }

            /// The default font size of a new field, in millimetres (our convention).
            constexpr double newFieldSize = 1.27;

            /// Sets the text of `symbol`'s first property named `name`, which is
            /// not empty, to `value`, adding the property as FieldTransform says
            /// when there is none.
            void setProperty(SymbolInstanceItem& symbol, const std::string& name, std::string value) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                if (found != symbol.properties.end()) {
                    found->text.text = std::move(value);
                    return;
                }
                Property field;
                field.name = name;
                field.position = geo::RigidTransform(symbol.position().position);
                field.text.text = std::move(value);
                field.text.font.height = newFieldSize;
                field.text.font.width = newFieldSize;
                field.hide = true;
                symbol.properties.push_back(std::move(field));
            }

            /// Sets the reference of `use`'s symbol, `symbol`, as transformed() says.
            Result<void> setReference(SymbolInstanceItem& symbol, const SymbolUse& use, const std::string& value) {
                std::size_t uses = 0;
                bool recorded = false;
                for (auto& project : symbol.instances) {
                    for (auto& instance : project.paths) {
                        if (use.sheetPath.empty() || instance.path == use.sheetPath) {
                            instance.reference = value;
                            recorded = true;
                        }
                        uses += use.sheetPath.empty() || instance.path != use.sheetPath ? 1 : 0;
                    }
                }
                if (use.sheetPath.empty()) {
                    if (uses > 1) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("the symbol records {} uses of its sheet, which should each have their own reference, so give the use", uses)});
                    }
                    setProperty(symbol, "Reference", value);
                    return {};
                }
                if (uses == 0) {
                    setProperty(symbol, "Reference", value);
                } else if (!recorded) {
                    // Its other uses are recorded, so this one is too.
                    auto own = std::ranges::find(symbol.instances, use.project, &InstanceProject<SymbolSheetInstance>::name);
                    if (own == symbol.instances.end()) {
                        own = symbol.instances.insert(symbol.instances.end(), InstanceProject<SymbolSheetInstance>{.name = use.project});
                    }
                    own->paths.push_back(SymbolSheetInstance{.path = use.sheetPath, .reference = value});
                }
                return {};
            }

            /// How a symbol is named in an error: by `reference`, else its UUID.
            std::string named(const SymbolInstanceItem& symbol, std::string_view reference) {
                if (!reference.empty()) {
                    return std::string(reference);
                }
                return symbol.uuid() ? "the symbol " + symbol.uuid()->str() : std::string("a symbol without a reference or UUID");
            }

            // --- numbers -----------------------------------------------------------

            /// A value read as a number: exactly, when it is an integer that fits.
            struct Number {
                std::optional<std::int64_t> integer;
                double value = 0.0;
            };

            /// `text` as a number: one decimal literal, with an optional leading `-`
            /// and exponent; the empty string is 0.  Nothing for other text.
            std::optional<Number> numberOf(std::string_view text) {
                if (text.empty()) {
                    return Number{0, 0.0};
                }
                const std::size_t digits = text.starts_with('-') ? 1 : 0;
                if (text.size() == digits || !(std::isdigit(static_cast<unsigned char>(text[digits])) != 0 || text[digits] == '.')) {
                    return std::nullopt;  // not "inf", "nan" or "+1"
                }
                const char* const first = text.data();
                const char* const last = first + text.size();
                std::int64_t integer = 0;
                if (const auto [end, error] = std::from_chars(first, last, integer); error == std::errc{} && end == last) {
                    return Number{integer, static_cast<double>(integer)};
                }
                double value = 0.0;
                if (const auto [end, error] = std::from_chars(first, last, value, std::chars_format::general);
                    error == std::errc{} && end == last && std::isfinite(value)) {
                    return Number{std::nullopt, value};
                }
                return std::nullopt;
            }

            /// Integral doubles below this in magnitude are written as integers.
            constexpr double integralLimit = 1.0e15;

            /// `value` as text: an integer without a decimal point, any other number
            /// as briefly as reads back as the same double.
            std::string written(double value) {
                if (value == 0.0) {
                    return "0";  // not "-0"
                }
                if (std::trunc(value) == value && std::abs(value) < integralLimit) {
                    return std::to_string(static_cast<std::int64_t>(value));
                }
                char buffer[64];
                const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
                return std::string(buffer, end);
            }

            /// `a` `op` `b` for `+`, `-`, `*` or `/`, if the answer is an integer
            /// that fits.
            std::optional<std::int64_t> exactly(std::string_view op, std::int64_t a, std::int64_t b) {
                constexpr std::int64_t most = std::numeric_limits<std::int64_t>::max();
                constexpr std::int64_t least = std::numeric_limits<std::int64_t>::min();
                if (op == "+") {
                    return (b > 0 && a > most - b) || (b < 0 && a < least - b) ? std::nullopt : std::optional(a + b);
                }
                if (op == "-") {
                    return (b < 0 && a > most + b) || (b > 0 && a < least + b) ? std::nullopt : std::optional(a - b);
                }
                if (op == "*") {
                    if (a == 0 || b == 0) {
                        return 0;
                    }
                    const bool overflows = a > 0 ? (b > 0 ? a > most / b : b < least / a) : (b > 0 ? a < least / b : b < most / a);
                    return overflows ? std::nullopt : std::optional(a * b);
                }
                if (b == 0 || (a == least && b == -1) || a % b != 0) {
                    return std::nullopt;
                }
                return a / b;
            }

            // --- functions ---------------------------------------------------------

            constexpr std::size_t any = std::numeric_limits<std::size_t>::max();

            /// What a function takes and gives.
            struct Signature {
                SymbolValueType takes = SymbolValueType::Text;
                SymbolValueType gives = SymbolValueType::Text;
                std::size_t least = 0;
                std::size_t most = any;
            };

            /// How a comparison compares.
            struct Comparison {
                bool pattern = false;  ///< By regular expression, else as text.
                bool positive = true;  ///< True when they match, else when not.
                bool stored = false;   ///< With fields read as stored.
            };

            std::optional<Comparison> comparisonOf(std::string_view function) {
                static constexpr std::pair<std::string_view, Comparison> all[] = {
                    {"==", {false, true, false}}, {"!=", {false, false, false}}, {"~~", {true, true, false}}, {"!~", {true, false, false}},
                    {"===", {false, true, true}}, {"!==", {false, false, true}}, {"~~~", {true, true, true}}, {"!~~", {true, false, true}},
                };
                const auto* const found = std::ranges::find(all, function, &std::pair<std::string_view, Comparison>::first);
                return found == std::ranges::end(all) ? std::nullopt : std::optional(found->second);
            }

            bool isArithmetic(std::string_view function) {
                return function == "+" || function == "-" || function == "*" || function == "/";
            }

            std::optional<Signature> signatureOf(std::string_view function) {
                using enum SymbolValueType;
                if (function == "concat") {
                    return Signature{Text, Text, 0, any};
                }
                if (isArithmetic(function)) {
                    return Signature{Text, Text, function == "-" ? 1U : 2U, 2};
                }
                if (comparisonOf(function)) {
                    return Signature{Text, Boolean, 2, 2};
                }
                if (function == "&&" || function == "||") {
                    return Signature{Boolean, Boolean, 0, any};
                }
                if (function == "!") {
                    return Signature{Boolean, Boolean, 1, 1};
                }
                return std::nullopt;
            }

            std::string_view typeName(SymbolValueType type) {
                return type == SymbolValueType::Text ? "text" : "true or false";
            }

            /// What `function` gives applied to arguments of `types`, or what is
            /// wrong, setting `culprit` to the argument at fault, if one is.
            /// `shown(i)` names argument i in messages.
            Result<SymbolValueType> applicationType(std::string_view function, const std::vector<SymbolValueType>& types,
                                                    const std::function<std::string(std::size_t)>& shown, std::size_t& culprit) {
                culprit = any;
                const auto signature = signatureOf(function);
                if (!signature) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("there is no function {}: there is concat, besides the operators", function)});
                }
                if (types.size() < signature->least || types.size() > signature->most) {
                    const std::string takes = function == "-" ? "two arguments, or one to negate" : function == "!" ? "one argument" : "two arguments";
                    return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} takes {}, not {}", function, takes, types.size())});
                }
                for (std::size_t i = 0; i < types.size(); ++i) {
                    if (types[i] != signature->takes) {
                        culprit = i;
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("{} takes {}, but {} is {}", function, typeName(signature->takes), shown(i), typeName(types[i]))});
                    }
                }
                return signature->gives;
            }

            /// Text function `function` applied to `values`, which applicationType()
            /// has passed.
            Result<std::string> call(std::string_view function, const std::vector<std::string>& values) {
                if (function == "concat") {
                    std::string out;
                    for (const auto& value : values) {
                        out += value;
                    }
                    return out;
                }
                std::vector<Number> numbers;
                for (const auto& value : values) {
                    const auto number = numberOf(value);
                    if (!number) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} takes numbers, and '{}' is not one", function, value)});
                    }
                    numbers.push_back(*number);
                }
                if (numbers.size() == 1) {
                    const Number& a = numbers.front();
                    return a.integer && *a.integer != std::numeric_limits<std::int64_t>::min() ? std::to_string(-*a.integer) : written(-a.value);
                }
                const Number& a = numbers[0];
                const Number& b = numbers[1];
                if (function == "/" && b.value == 0.0) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("'{}' / '{}' divides by zero", values[0], values[1])});
                }
                if (a.integer && b.integer) {
                    if (const auto exact = exactly(function, *a.integer, *b.integer)) {
                        return std::to_string(*exact);
                    }
                }
                const double answer = function == "+"   ? a.value + b.value
                                      : function == "-" ? a.value - b.value
                                      : function == "*" ? a.value * b.value
                                                        : a.value / b.value;
                if (!std::isfinite(answer)) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("'{}' {} '{}' is too large to be written", values[0], function, values[1])});
                }
                return written(answer);
            }

            // --- evaluation --------------------------------------------------------

            /// An expression made ready to evaluate: `stored` when its fields are
            /// to be read as stored.
            using Evaluator = std::function<Result<SymbolValue>(const SymbolUse& use, bool stored)>;

            Result<std::regex> patternOf(const std::string& text) {
                try {
                    return std::regex(text, std::regex::ECMAScript);
                } catch (const std::regex_error& error) {
                    return std::unexpected(Error{ErrorCode::InvalidValue, std::format("'{}' is not a regular expression: {}", text, error.what())});
                }
            }

            /// `expression`, which typeOf() has passed, made ready to evaluate:
            /// its constant patterns compiled.
            Result<Evaluator> compiled(const SymbolExpression& expression) {
                return qicad::visit(
                    [](const auto& e) -> Result<Evaluator> {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, ConstantExpression>) {
                            return Evaluator([value = e.value](const SymbolUse&, bool) -> Result<SymbolValue> { return value; });
                        } else if constexpr (std::is_same_v<E, FieldValueExpression>) {
                            return Evaluator([field = e.field, literal = e.literal](const SymbolUse& use, bool stored) -> Result<SymbolValue> {
                                return use.field(field, literal || stored);
                            });
                        } else {
                            std::vector<Evaluator> arguments;
                            arguments.reserve(e.arguments.size());
                            for (const auto& argument : e.arguments) {
                                auto each = compiled(argument);
                                if (!each) {
                                    return each;
                                }
                                arguments.push_back(std::move(*each));
                            }
                            if (e.function == "&&" || e.function == "||") {
                                const bool all = e.function == "&&";
                                return Evaluator([arguments = std::move(arguments), all](const SymbolUse& use, bool stored) -> Result<SymbolValue> {
                                    for (const auto& argument : arguments) {
                                        auto value = argument(use, stored);
                                        if (!value) {
                                            return value;
                                        }
                                        if (std::get<bool>(*value) != all) {
                                            return !all;
                                        }
                                    }
                                    return all;
                                });
                            }
                            if (e.function == "!") {
                                return Evaluator([operand = std::move(arguments.front())](const SymbolUse& use, bool stored) -> Result<SymbolValue> {
                                    auto value = operand(use, stored);
                                    if (!value) {
                                        return value;
                                    }
                                    return !std::get<bool>(*value);
                                });
                            }
                            if (const auto comparison = comparisonOf(e.function)) {
                                std::optional<std::regex> constant;
                                if (const auto* pattern = std::get_if<ConstantExpression>(&e.arguments[1]); pattern && comparison->pattern) {
                                    auto made = patternOf(pattern->value);
                                    if (!made) {
                                        return std::unexpected(std::move(made.error()));
                                    }
                                    constant = std::move(*made);
                                }
                                return Evaluator([arguments = std::move(arguments), how = *comparison, constant = std::move(constant)](
                                                     const SymbolUse& use, bool stored) -> Result<SymbolValue> {
                                    std::string sides[2];
                                    for (std::size_t i = 0; i < 2; ++i) {
                                        auto value = arguments[i](use, stored || how.stored);
                                        if (!value) {
                                            return value;
                                        }
                                        sides[i] = std::get<std::string>(std::move(*value));
                                    }
                                    if (!how.pattern) {
                                        return (sides[0] == sides[1]) == how.positive;
                                    }
                                    if (constant) {
                                        return std::regex_match(sides[0], *constant) == how.positive;
                                    }
                                    auto pattern = patternOf(sides[1]);
                                    if (!pattern) {
                                        return std::unexpected(std::move(pattern.error()));
                                    }
                                    return std::regex_match(sides[0], *pattern) == how.positive;
                                });
                            }
                            return Evaluator(
                                [function = e.function, arguments = std::move(arguments)](const SymbolUse& use, bool stored) -> Result<SymbolValue> {
                                    std::vector<std::string> values;
                                    values.reserve(arguments.size());
                                    for (const auto& argument : arguments) {
                                        auto value = argument(use, stored);
                                        if (!value) {
                                            return value;
                                        }
                                        values.push_back(std::get<std::string>(std::move(*value)));
                                    }
                                    return call(function, values);
                                });
                        }
                    },
                    expression);
            }

            /// `expression` made ready to evaluate, if it is of type `type`;
            /// `what` names it in messages.
            Result<Evaluator> compiledAs(const SymbolExpression& expression, SymbolValueType type, std::string_view what) {
                const auto found = typeOf(expression);
                if (!found) {
                    return std::unexpected(found.error());
                }
                if (*found != type) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("{} must be {}, but it is {}", what, typeName(type), typeName(*found))});
                }
                return compiled(expression);
            }

            // --- transforms --------------------------------------------------------

            /// The field transforms of `transform`, in order.
            void flatten(const SymbolTransform& transform, std::vector<const FieldTransform*>& out) {
                qicad::visit(
                    [&out](const auto& t) {
                        if constexpr (std::is_same_v<std::decay_t<decltype(t)>, FieldTransform>) {
                            out.push_back(&t);
                        } else {
                            for (const auto& each : t.transforms) {
                                flatten(each, out);
                            }
                        }
                    },
                    transform);
            }

            // --- text forms --------------------------------------------------------

            enum class TokenKind {
                End,
                Name,
                String,
                Number,
                Symbol,  ///< An operator or punctuation, spelled in `text`.
            };

            struct Token {
                TokenKind kind = TokenKind::End;
                std::string text;
                /// Where it starts, in bytes from the start of the text.
                std::size_t offset = 0;
            };

            /// An expression read, and where its text is.
            struct Parsed {
                SymbolExpression expression;
                SymbolValueType type = SymbolValueType::Text;
                /// Its text's start and end, in bytes from the start of the text.
                std::size_t begin = 0;
                std::size_t end = 0;
            };

            /// Reads the text forms of predicates and transforms (see
            /// Schematic/SymbolModification.hpp), checking their types as it goes.
            class Parser {
            public:
                explicit Parser(std::string_view text) : _text(text) {}

                Result<SymbolPredicate> predicate() {
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto out = expression();
                    if (!out) {
                        return std::unexpected(std::move(out.error()));
                    }
                    if (_token.kind != TokenKind::End) {
                        return std::unexpected(
                            expected(isSymbol("=") ? "an operator or the end (== compares; = sets a field, in a transform)" : "an operator or the end"));
                    }
                    if (out->type != SymbolValueType::Boolean) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("at column {}: a predicate must be true or false, but {} is text: compare it, with ==, "
                                                                    "!=, ~~ or !~, or as stored ===, !==, ~~~ or !~~",
                                                                    column(out->begin), source(*out))});
                    }
                    return std::move(out->expression);
                }

                Result<SymbolTransform> transform() {
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    Result<SymbolTransform> out;
                    if (isSymbol("[")) {
                        MultiTransform all;
                        std::set<std::string, std::less<>> named;
                        do {
                            if (auto read = next(); !read) {
                                return std::unexpected(read.error());
                            }
                            const std::size_t at = _token.offset;
                            auto each = statement();
                            if (each && !named.insert(each->field).second) {
                                return std::unexpected(Error{
                                    ErrorCode::InvalidArgument, std::format("at column {}: {} is set twice: every change reads the "
                                                                            "symbol as it was, so set each field once",
                                                                            column(at), each->field)});
                            }
                            if (!each) {
                                return std::unexpected(std::move(each.error()));
                            }
                            all.transforms.emplace_back(std::move(*each));
                        } while (isSymbol(","));
                        if (!isSymbol("]")) {
                            return std::unexpected(expected(", or ]"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        out = SymbolTransform(std::move(all));
                    } else {
                        auto one = statement();
                        if (!one) {
                            return std::unexpected(std::move(one.error()));
                        }
                        out = SymbolTransform(std::move(*one));
                    }
                    if (_token.kind != TokenKind::End) {
                        return std::unexpected(expected(_token.kind == TokenKind::Symbol && _token.text == "," ? "the end (a list of changes is bracketed)"
                                                                                                               : "an operator or the end"));
                    }
                    return out;
                }

            private:
                /// `$(FIELD) = EXPRESSION`.
                Result<FieldTransform> statement() {
                    const Token at = _token;
                    if (at.kind == TokenKind::Name || at.kind == TokenKind::String) {
                        const std::string written = at.kind == TokenKind::Name ? at.text : std::format("'{}'", at.text);
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax,
                            std::format("at column {}: a field to set is written $({}), not {}", column(at.offset), written, written)});
                    }
                    if (isSymbol("$$")) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax, std::format("at column {}: a field to set is written $(...): $$(...) only "
                                                                  "reads one as stored, and every field is set as stored",
                                                                  column(at.offset))});
                    }
                    if (!isSymbol("$")) {
                        return std::unexpected(expected("$(FIELD), the field to set"));
                    }
                    bool literal = false;
                    auto name = field(literal);
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    if (!isSymbol("=")) {
                        return std::unexpected(expected(isSymbol("==") || isSymbol("===") ? "= (== compares)" : "="));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto value = expression();
                    if (!value) {
                        return std::unexpected(std::move(value.error()));
                    }
                    if (value->type != SymbolValueType::Text) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("at column {}: a field is set to text, but {} is true or false", column(value->begin), source(*value))});
                    }
                    return FieldTransform{std::move(*name), std::move(value->expression)};
                }

                // --- expressions, loosest first

                Result<Parsed> expression() {
                    return chain("||", [this] { return conjunction(); });
                }

                Result<Parsed> conjunction() {
                    return chain("&&", [this] { return negation(); });
                }

                /// `operand (OPERATOR operand)...`, as one application of OPERATOR
                /// to all the operands when there are several.
                template <class Operand>
                Result<Parsed> chain(std::string_view op, Operand operand) {
                    auto first = operand();
                    if (!first || !isSymbol(op)) {
                        return first;
                    }
                    const std::size_t begin = first->begin;
                    std::vector<Parsed> all;
                    all.push_back(std::move(*first));
                    while (isSymbol(op)) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto each = operand();
                        if (!each) {
                            return each;
                        }
                        all.push_back(std::move(*each));
                    }
                    return applied(std::string(op), std::move(all), begin);
                }

                Result<Parsed> negation() {
                    if (!isSymbol("!")) {
                        return comparison();
                    }
                    const std::size_t begin = _token.offset;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto operand = negation();
                    if (!operand) {
                        return operand;
                    }
                    std::vector<Parsed> one;
                    one.push_back(std::move(*operand));
                    return applied("!", std::move(one), begin);
                }

                Result<Parsed> comparison() {
                    return binary({"==", "!=", "~~", "!~", "===", "!==", "~~~", "!~~"}, [this] { return sum(); });
                }

                Result<Parsed> sum() {
                    return binary({"+", "-"}, [this] { return product(); });
                }

                Result<Parsed> product() {
                    return binary({"*", "/"}, [this] { return negative(); });
                }

                /// `operand (OPERATOR operand)...`, left to right.
                template <class Operand>
                Result<Parsed> binary(std::initializer_list<std::string_view> ops, Operand operand) {
                    auto left = operand();
                    while (left && _token.kind == TokenKind::Symbol && std::ranges::find(ops, std::string_view(_token.text)) != ops.end()) {
                        std::string op = _token.text;
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto right = operand();
                        if (!right) {
                            return right;
                        }
                        const std::size_t begin = left->begin;
                        std::vector<Parsed> both;
                        both.push_back(std::move(*left));
                        both.push_back(std::move(*right));
                        left = applied(std::move(op), std::move(both), begin);
                    }
                    return left;
                }

                Result<Parsed> negative() {
                    if (!isSymbol("-")) {
                        return primary();
                    }
                    const std::size_t begin = _token.offset;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (_token.kind == TokenKind::Number) {
                        // A negative number, as written.
                        std::string written = "-" + _token.text;
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{ConstantExpression{std::move(written)}, SymbolValueType::Text, begin, _end};
                    }
                    auto operand = negative();
                    if (!operand) {
                        return operand;
                    }
                    std::vector<Parsed> one;
                    one.push_back(std::move(*operand));
                    return applied("-", std::move(one), begin);
                }

                Result<Parsed> primary() {
                    const Token at = _token;
                    if (at.kind == TokenKind::String || at.kind == TokenKind::Number) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{ConstantExpression{at.text}, SymbolValueType::Text, at.offset, _end};
                    }
                    if (isSymbol("$") || isSymbol("$$")) {
                        bool literal = false;
                        auto name = field(literal);
                        if (!name) {
                            return std::unexpected(std::move(name.error()));
                        }
                        return Parsed{FieldValueExpression{std::move(*name), literal}, SymbolValueType::Text, at.offset, _end};
                    }
                    if (isSymbol("(")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto inner = expression();
                        if (!inner) {
                            return inner;
                        }
                        if (!isSymbol(")")) {
                            return std::unexpected(expected("an operator or )"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        inner->begin = at.offset;
                        inner->end = _end;
                        return inner;
                    }
                    if (at.kind == TokenKind::Name) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        if (!isSymbol("(")) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidSyntax, std::format("at column {}: {} is not a value: a field's value is written $({}), and text is quoted",
                                                                      column(at.offset), at.text, at.text)});
                        }
                        return application(at);
                    }
                    return std::unexpected(expected("a value: a quoted string, a number, $(FIELD), $$(FIELD), a function or ("));
                }

                /// The function named by `name` applied to its arguments, from its `(`.
                Result<Parsed> application(const Token& name) {
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    std::vector<Parsed> arguments;
                    if (!isSymbol(")")) {
                        while (true) {
                            auto argument = expression();
                            if (!argument) {
                                return argument;
                            }
                            arguments.push_back(std::move(*argument));
                            if (!isSymbol(",")) {
                                break;
                            }
                            if (auto read = next(); !read) {
                                return std::unexpected(read.error());
                            }
                        }
                        if (!isSymbol(")")) {
                            return std::unexpected(expected(", or )"));
                        }
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    return applied(name.text, std::move(arguments), name.offset);
                }

                /// `function` applied to `operands`, the whole starting at `begin`
                /// and ending at the last token read, if their types allow.
                Result<Parsed> applied(std::string function, std::vector<Parsed> operands, std::size_t begin) {
                    std::vector<SymbolValueType> types;
                    types.reserve(operands.size());
                    for (const auto& each : operands) {
                        types.push_back(each.type);
                    }
                    std::size_t culprit = any;
                    const auto type = applicationType(function, types, [this, &operands](std::size_t i) { return std::string(source(operands[i])); }, culprit);
                    if (!type) {
                        const std::size_t at = culprit < operands.size() ? operands[culprit].begin : begin;
                        return std::unexpected(Error{type.error().code, std::format("at column {}: {}", column(at), type.error().message)});
                    }
                    FunctionApplicationExpression out{std::move(function), {}};
                    out.arguments.reserve(operands.size());
                    for (auto& each : operands) {
                        out.arguments.push_back(std::move(each.expression));
                    }
                    return Parsed{SymbolExpression(std::move(out)), *type, begin, _end};
                }

                /// The name in `$(...)`, or in `$$(...)`, which sets `literal`; the
                /// current token is the `$` or `$$`.
                Result<std::string> field(bool& literal) {
                    literal = isSymbol("$$");
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (!isSymbol("(")) {
                        return std::unexpected(expected(literal ? "( after $$" : "( after $"));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (_token.kind != TokenKind::Name && _token.kind != TokenKind::String) {
                        return std::unexpected(expected("a field's name, or quoted"));
                    }
                    if (_token.text.empty()) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, std::format("at column {}: a field name cannot be empty", column(_token.offset))});
                    }
                    std::string name = _token.text;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (!isSymbol(")")) {
                        return std::unexpected(expected(")"));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    return name;
                }

                /// The text `parsed` was read from.
                [[nodiscard]] std::string_view source(const Parsed& parsed) const { return _text.substr(parsed.begin, parsed.end - parsed.begin); }

                [[nodiscard]] bool isSymbol(std::string_view text) const { return _token.kind == TokenKind::Symbol && _token.text == text; }

                /// The column, counted in characters from 1, of byte `offset`.
                [[nodiscard]] std::size_t column(std::size_t offset) const {
                    return 1 + static_cast<std::size_t>(std::ranges::count_if(_text.substr(0, offset), [](char c) {
                               return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U;  // not a UTF-8 continuation byte
                           }));
                }

                /// That `what` was expected where the current token is.
                [[nodiscard]] Error expected(std::string_view what) const {
                    std::string found;
                    switch (_token.kind) {
                        case TokenKind::End:
                            found = "the end";
                            break;
                        case TokenKind::String:
                            found = std::format("'{}'", _token.text);
                            break;
                        default:
                            found = _token.text;
                            break;
                    }
                    return Error{ErrorCode::InvalidSyntax, std::format("at column {}: expected {}, found {}", column(_token.offset), what, found)};
                }

                /// Reads the next token.
                Result<void> next() {
                    _end = _at;
                    while (_at < _text.size() && std::isspace(static_cast<unsigned char>(_text[_at])) != 0) {
                        ++_at;
                    }
                    _token = Token{TokenKind::End, {}, _at};
                    if (_at == _text.size()) {
                        return {};
                    }
                    const char c = _text[_at];
                    const auto isNameStart = [](char ch) {
                        return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_' || static_cast<unsigned char>(ch) >= 0x80;
                    };
                    const auto isDigit = [](char ch) {
                        return std::isdigit(static_cast<unsigned char>(ch)) != 0;
                    };
                    if (c == '\'' || c == '"') {
                        std::string text;
                        for (++_at; _at < _text.size() && _text[_at] != c; ++_at) {
                            // Other backslashes are kept, as regular expressions have them.
                            if (_text[_at] == '\\' && _at + 1 < _text.size() && (_text[_at + 1] == c || _text[_at + 1] == '\\')) {
                                ++_at;
                            }
                            text += _text[_at];
                        }
                        if (_at == _text.size()) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, std::format("at column {}: the string is not closed with {}", column(_token.offset), c)});
                        }
                        ++_at;
                        _token.kind = TokenKind::String;
                        _token.text = std::move(text);
                        return {};
                    }
                    if (isNameStart(c)) {
                        const std::size_t start = _at;
                        while (_at < _text.size() && (isNameStart(_text[_at]) || isDigit(_text[_at]))) {
                            ++_at;
                        }
                        _token.kind = TokenKind::Name;
                        _token.text = std::string(_text.substr(start, _at - start));
                        return {};
                    }
                    if (isDigit(c) || (c == '.' && _at + 1 < _text.size() && isDigit(_text[_at + 1]))) {
                        const std::size_t start = _at;
                        while (_at < _text.size() && isDigit(_text[_at])) {
                            ++_at;
                        }
                        if (_at < _text.size() && _text[_at] == '.') {
                            ++_at;
                            while (_at < _text.size() && isDigit(_text[_at])) {
                                ++_at;
                            }
                        }
                        if (_at < _text.size() && (_text[_at] == 'e' || _text[_at] == 'E')) {
                            std::size_t exponent = _at + 1;
                            if (exponent < _text.size() && (_text[exponent] == '+' || _text[exponent] == '-')) {
                                ++exponent;
                            }
                            if (exponent < _text.size() && isDigit(_text[exponent])) {
                                _at = exponent;
                                while (_at < _text.size() && isDigit(_text[_at])) {
                                    ++_at;
                                }
                            }
                        }
                        if (_at < _text.size() && isNameStart(_text[_at])) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidSyntax,
                                std::format("at column {}: {} is not a number: quote text, as '{}'", column(start), takeWord(start), takeWord(start))});
                        }
                        _token.kind = TokenKind::Number;
                        _token.text = std::string(_text.substr(start, _at - start));
                        return {};
                    }
                    // The longest first.
                    for (const std::string_view symbol : {"===", "!==", "~~~", "!~~", "==", "!=", "~~", "!~", "&&", "||", "$$"}) {
                        if (_text.substr(_at).starts_with(symbol)) {
                            _at += symbol.size();
                            _token.kind = TokenKind::Symbol;
                            _token.text = std::string(symbol);
                            return {};
                        }
                    }
                    if (std::string_view("!()[],=+-*/$").find(c) != std::string_view::npos) {
                        ++_at;
                        _token.kind = TokenKind::Symbol;
                        _token.text = std::string(1, c);
                        return {};
                    }
                    return std::unexpected(Error{ErrorCode::InvalidSyntax, std::format("at column {}: unexpected {}", column(_at), takeWord(_at))});
                }

                /// The text from `start` to the next space, for messages.
                [[nodiscard]] std::string takeWord(std::size_t start) const {
                    std::size_t end = start + 1;
                    while (end < _text.size() && std::isspace(static_cast<unsigned char>(_text[end])) == 0) {
                        ++end;
                    }
                    return std::string(_text.substr(start, end - start));
                }

                std::string_view _text;
                std::size_t _at = 0;
                /// Where the token before the current one ends.
                std::size_t _end = 0;
                Token _token;
            };

        }  // namespace

        std::string SymbolUse::field(std::string_view name, bool literal) const {
            std::string text;
            const SymbolSheetInstance* recorded = nullptr;
            if (name == "Reference" && !sheetPath.empty()) {
                // As annotation reads it: this project's record, else the first.
                for (const auto& each : symbol->instances) {
                    for (const auto& instance : each.paths) {
                        if (instance.path == sheetPath && (recorded == nullptr || each.name == project)) {
                            recorded = &instance;
                        }
                    }
                }
            }
            text = recorded != nullptr && recorded->reference ? *recorded->reference : std::string(fieldText(*symbol, name));
            return literal || environment == nullptr ? text : environment->shownText(text);
        }

        Result<SymbolValueType> typeOf(const SymbolExpression& expression) {
            return qicad::visit(
                [](const auto& e) -> Result<SymbolValueType> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, FunctionApplicationExpression>) {
                        std::vector<SymbolValueType> types;
                        types.reserve(e.arguments.size());
                        for (const auto& argument : e.arguments) {
                            auto type = typeOf(argument);
                            if (!type) {
                                return type;
                            }
                            types.push_back(*type);
                        }
                        std::size_t culprit = any;
                        return applicationType(e.function, types, [](std::size_t i) { return std::format("argument {}", i + 1); }, culprit);
                    } else {
                        return SymbolValueType::Text;
                    }
                },
                expression);
        }

        Result<SymbolTest> compile(const SymbolPredicate& predicate) {
            auto made = compiledAs(predicate, SymbolValueType::Boolean, "a predicate");
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            return SymbolTest([evaluator = std::move(*made)](const SymbolUse& use) -> Result<bool> {
                auto value = evaluator(use, false);
                if (!value) {
                    return std::unexpected(std::move(value.error()));
                }
                return std::get<bool>(*value);
            });
        }

        Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use) {
            auto test = compile(predicate);
            if (!test) {
                return std::unexpected(std::move(test.error()));
            }
            return (*test)(use);
        }

        Result<SymbolValue> evaluate(const SymbolExpression& expression, const SymbolUse& use) {
            if (const auto type = typeOf(expression); !type) {
                return std::unexpected(type.error());
            }
            auto made = compiled(expression);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            return (*made)(use, false);
        }

        Result<std::vector<FieldAssignment>> assignments(const SymbolTransform& transform, const SymbolUse& use) {
            std::vector<const FieldTransform*> all;
            flatten(transform, all);
            std::vector<FieldAssignment> out;
            out.reserve(all.size());
            std::set<std::string_view> named;
            for (const FieldTransform* each : all) {
                if (each->field.empty()) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "a field must have a name"});
                }
                if (!named.insert(each->field).second) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument,
                        std::format("{} is set twice: every change reads the symbol as it was, so set each field once", each->field)});
                }
                auto evaluator = compiledAs(each->value, SymbolValueType::Text, "its value");
                auto value = evaluator ? (*evaluator)(use, false) : Result<SymbolValue>(std::unexpected(evaluator.error()));
                if (!value) {
                    return std::unexpected(Error{value.error().code, std::format("setting {}: {}", each->field, value.error().message)});
                }
                out.push_back({each->field, std::get<std::string>(std::move(*value))});
            }
            return out;
        }

        Result<SymbolInstanceItem> transformed(const SymbolTransform& transform, const SymbolUse& use) {
            auto made = assignments(transform, use);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            SymbolInstanceItem out = *use.symbol;
            for (auto& [field, value] : *made) {
                if (field != "Reference") {
                    setProperty(out, field, std::move(value));
                } else if (auto set = setReference(out, use, value); !set) {
                    return std::unexpected(Error{set.error().code, "setting Reference: " + set.error().message});
                }
            }
            return out;
        }

        Result<SymbolPredicate> parseSymbolPredicate(std::string_view text) {
            return Parser(text).predicate();
        }

        Result<SymbolTransform> parseSymbolTransform(std::string_view text) {
            return Parser(text).transform();
        }

    }  // namespace schematic

    namespace {

        using schematic::FieldAssignment;
        using schematic::SymbolInstanceItem;
        using schematic::SymbolUse;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// Which of `project`'s pages `scope` takes.
        Result<std::vector<bool>> pagesInScope(const detail::ProjectSheets& project, const schematic::SymbolScope& scope) {
            using Extent = schematic::SymbolScope::Extent;
            std::vector<bool> out(project.pages.size(), scope.extent == Extent::Project);
            if (scope.extent == Extent::Project) {
                return out;
            }
            std::set<const Schematic*> documents;
            if (scope.files.empty()) {
                documents.insert(project.schematic);
            }
            for (const auto& path : scope.files) {
                const auto found = std::ranges::find_if(project.files, [&](const detail::ProjectSheets::File& file) {
                    if (file.path) {
                        return detail::sameFile(*file.path, path);
                    }
                    return project.environment.schematicPath && detail::sameFile(*project.environment.schematicPath, path);
                });
                if (found == project.files.end()) {
                    return failure(ErrorCode::InvalidArgument, std::format("{} is not a sheet of the project", path.string()));
                }
                documents.insert(found->document);
            }
            for (std::size_t page = 0; page < project.pages.size(); ++page) {
                out[page] = documents.contains(project.pages[page].document);
            }
            if (scope.extent == Extent::Hierarchy) {
                // A parent is before its descendants.
                for (std::size_t page = 0; page < project.pages.size(); ++page) {
                    if (project.pages[page].parent && out[*project.pages[page].parent]) {
                        out[page] = true;
                    }
                }
            }
            return out;
        }

        /// Records `reference` for the use of `symbol`'s sheet at `path`, as
        /// annotation does: under the project, where the first record of the use
        /// read is then its.
        void record(const detail::ProjectSheets& project, SymbolInstanceItem& symbol, const std::string& path, const std::string& reference) {
            auto& projects = symbol.instances;
            const auto isUse = [&path](const schematic::SymbolSheetInstance& instance) {
                return instance.path == path;
            };
            const auto [own, at] = project.recordOf(projects, path, isUse);
            projects[own].paths[at].reference = reference;
            const auto first = std::ranges::find_if(projects, [&isUse](const auto& each) { return std::ranges::any_of(each.paths, isUse); });
            const auto there = projects.begin() + static_cast<std::ptrdiff_t>(own);
            if (first < there) {
                std::rotate(first, there, there + 1);
            }
        }

        /// A use of a placed symbol's sheet on which it passed the predicate.
        struct ChosenUse {
            std::size_t page = 0;
            /// Its reference there, as stored.
            std::string reference;
            /// What the transform sets there.
            std::vector<FieldAssignment> assignments;
        };

        /// A placed symbol that passed the predicate, and where.
        struct ChosenSymbol {
            std::size_t file = 0;
            std::size_t item = 0;
            /// In page order.
            std::vector<ChosenUse> uses;
        };

        /// Replaces the placed symbols of `document` at the indices of
        /// `replacements` with theirs, by filterSymbols() and mapSymbols().
        Result<std::size_t> replaceSymbols(Schematic& document, std::map<std::size_t, SymbolInstanceItem>& replacements) {
            std::set<const SymbolInstanceItem*> targets;
            for (const auto& entry : replacements) {
                targets.insert(&qicad::get<SymbolInstanceItem>(document.items()[entry.first]));
            }
            // Both in document order.
            auto next = replacements.begin();
            return document.mapSymbols([&next](const SymbolInstanceItem& /*symbol*/) { return std::move((next++)->second); },
                                       document.filterSymbols([&targets](const SymbolInstanceItem& symbol) { return targets.contains(&symbol); }));
        }

    }  // namespace

    Result<std::size_t> Schematic::mapSymbols(const SymbolMap& transform) {
        return mapSymbols(transform, filterSymbols([](const schematic::SymbolInstanceItem& /*symbol*/) { return true; }));
    }

    Result<std::size_t> Schematic::_mapSymbols(const SymbolMap& transform, const std::vector<const schematic::SymbolInstanceItem*>& symbols) {
        // Each symbol is found by where it is held, as it is not to be a copy.
        std::map<const schematic::SymbolInstanceItem*, ItemId> idOf;
        const auto& list = items();
        const auto& ids = itemIds();
        for (std::size_t at = 0; at < list.size(); ++at) {
            if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&list[at])) {
                idOf.emplace(symbol, ids[at]);
            }
        }
        std::vector<ItemId> chosen;
        chosen.reserve(symbols.size());
        std::set<ItemId> seen;
        for (const schematic::SymbolInstanceItem* symbol : symbols) {
            const auto found = idOf.find(symbol);
            if (found == idOf.end()) {
                return failure(ErrorCode::InvalidArgument, std::format("{} is not a placed symbol of this schematic (a copy of one is not)",
                                                                       schematic::named(*symbol, schematic::fieldText(*symbol, "Reference"))));
            }
            if (seen.insert(found->second).second) {
                chosen.push_back(found->second);
            }
        }
        std::size_t changed = 0;
        auto done = transaction("Modify symbols", [&](Mutable<Schematic>& m) -> Result<void> {
            for (const ItemId id : chosen) {
                const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(*m.document().find(id));
                schematic::SymbolInstanceItem replacement = transform(symbol);
                if (replacement == symbol) {
                    continue;
                }
                if (auto replaced = m.replaceItem(id, schematic::Item(schematic::SymbolInstanceItemPtr(std::move(replacement)))); !replaced) {
                    return replaced;
                }
                ++changed;
            }
            return {};
        });
        if (!done) {
            return std::unexpected(std::move(done.error()));
        }
        return changed;
    }

    Result<schematic::SymbolModificationReport> Schematic::modifySymbols(const Environment& environment, const schematic::SymbolPredicate& predicate,
                                                                         const schematic::SymbolTransform& transform, const schematic::SymbolScope& scope) {
        auto test = schematic::compile(predicate);
        if (!test) {
            return std::unexpected(std::move(test.error()));
        }
        auto read = detail::ProjectSheets::read(*this, environment);
        if (!read) {
            return std::unexpected(std::move(read.error()));
        }
        const detail::ProjectSheets& project = *read;
        const auto inScope = pagesInScope(project, scope);
        if (!inScope) {
            return std::unexpected(inScope.error());
        }
        schematic::SymbolModificationReport report;
        report.warnings = project.warnings;

        // Every use in scope is tested, and the transform evaluated on those
        // that pass, before anything changes.  A sheet placed twice with one
        // UUID is one use of its symbols.
        std::vector<ChosenSymbol> chosen;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> chosenAt;
        std::set<std::pair<const Schematic*, std::string>> seen;
        for (std::size_t page = 0; page < project.pages.size(); ++page) {
            const detail::SchematicPage& here = project.pages[page];
            if (!(*inScope)[page] || !seen.emplace(here.document, here.sheet.path).second) {
                continue;
            }
            const Environment sheetScope = detail::inSheetScope(project.environment, project.pages, page);
            const detail::SheetStatus status = detail::sheetStatus(project.pages, page, project.environment.variant);
            const std::size_t file = project.fileOf.at(here.document);
            const auto& list = here.document->items();
            for (std::size_t item = 0; item < list.size(); ++item) {
                const auto* symbol = qicad::getIf<SymbolInstanceItem>(&list[item]);
                if (symbol == nullptr) {
                    continue;
                }
                const Environment symbolScope = detail::inSymbolScope(sheetScope, *here.document, *symbol, here.sheet.path, status);
                const SymbolUse use(*symbol, here.sheet.path, project.projectName, &symbolScope);
                const auto passes = (*test)(use);
                if (!passes) {
                    return failure(passes.error().code, std::format("{} on {}: testing it: {}", schematic::named(*symbol, use.field("Reference", true)),
                                                                    here.sheetPath, passes.error().message));
                }
                if (!*passes) {
                    continue;
                }
                ChosenUse passed{page, use.field("Reference", true), {}};
                auto made = schematic::assignments(transform, use);
                if (!made) {
                    return failure(made.error().code,
                                   std::format("{} on {}: {}", schematic::named(*symbol, passed.reference), here.sheetPath, made.error().message));
                }
                passed.assignments = std::move(*made);
                const auto [at, added] = chosenAt.try_emplace({file, item}, chosen.size());
                if (added) {
                    chosen.push_back({file, item, {}});
                }
                chosen[at->second].uses.push_back(std::move(passed));
            }
        }
        report.matched = chosen.size();

        // What each is to be, by file and item.
        const std::vector<std::size_t> order = detail::pageNumberOrder(project.pages);
        std::vector<std::size_t> place(order.size());
        for (std::size_t at = 0; at < order.size(); ++at) {
            place[order[at]] = at;
        }
        std::map<std::size_t, std::map<std::size_t, SymbolInstanceItem>> replacements;
        for (const ChosenSymbol& each : chosen) {
            const Schematic& document = *project.files[each.file].document;
            const auto& original = qicad::get<SymbolInstanceItem>(document.items()[each.item]);
            SymbolInstanceItem changed = original;
            const ChosenUse& first = each.uses.front();
            const auto note = [&](const ChosenUse& use, const std::string& field, std::optional<std::string> before, const std::string& after) {
                const detail::SchematicPage& page = project.pages[use.page];
                report.changes.push_back(
                    {project.files[each.file].path, original.uuid(), page.sheet.path, page.sheetPath, use.reference, field, std::move(before), after});
            };
            std::optional<std::size_t> reference;
            for (std::size_t n = 0; n < first.assignments.size(); ++n) {
                const auto& [field, value] = first.assignments[n];
                if (field == "Reference") {
                    reference = n;
                    continue;
                }
                for (const ChosenUse& other : each.uses) {
                    if (other.assignments[n].value != value) {
                        return failure(ErrorCode::InvalidArgument,
                                       std::format("{}: {} would be '{}' on {} and '{}' on {}, but it is one field, shared by every use of the sheet",
                                                   schematic::named(original, first.reference), field, value, project.pages[first.page].sheetPath,
                                                   other.assignments[n].value, project.pages[other.page].sheetPath));
                    }
                }
                auto before = schematic::propertyText(changed, field);
                if (before != value) {
                    schematic::setProperty(changed, field, value);
                    note(first, field, std::move(before), value);
                }
            }
            const auto differs = [&reference](const ChosenUse& use) {
                return use.assignments[*reference].value != use.reference;
            };
            if (reference && std::ranges::any_of(each.uses, differs)) {
                // The symbol records every use of it then, as annotation leaves
                // it, and its property is that of the first by page number.
                for (const ChosenUse& use : each.uses) {
                    if (differs(use)) {
                        note(use, "Reference", use.reference, use.assignments[*reference].value);
                    }
                }
                std::set<std::string> paths;
                std::optional<std::size_t> firstPage;
                std::string firstReference;
                for (std::size_t page = 0; page < project.pages.size(); ++page) {
                    const std::string& path = project.pages[page].sheet.path;
                    if (project.pages[page].document != &document || !paths.insert(path).second) {
                        continue;
                    }
                    std::string after = SymbolUse(original, path, project.projectName).field("Reference", true);
                    for (const ChosenUse& use : each.uses) {
                        if (project.pages[use.page].sheet.path == path) {
                            after = use.assignments[*reference].value;
                        }
                    }
                    record(project, changed, path, after);
                    if (!firstPage || place[page] < place[*firstPage]) {
                        firstPage = page;
                        firstReference = std::move(after);
                    }
                }
                schematic::setProperty(changed, "Reference", std::move(firstReference));
            }
            if (changed != original) {
                replacements[each.file].emplace(each.item, std::move(changed));
                ++report.changed;
            }
        }

        // The other sheets' documents are copied and changed before this one,
        // and only then put in the cache, so that a failure changes nothing.
        decltype(replacements)::iterator own = replacements.end();
        for (auto at = replacements.begin(); at != replacements.end(); ++at) {
            const detail::ProjectSheets::File& file = project.files[at->first];
            if (file.document == this) {
                own = at;
                continue;
            }
            if (!file.path) {
                continue;
            }
            auto document = std::make_shared<Schematic>(*file.document);
            if (auto done = replaceSymbols(*document, at->second); !done) {
                return std::unexpected(std::move(done.error()));
            }
            report.sheets.push_back({*file.path, std::move(document)});
        }
        if (own != replacements.end()) {
            if (auto done = replaceSymbols(*this, own->second); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }
        for (const auto& sheet : report.sheets) {
            project.environment.schematicCache->set(sheet.path, sheet.schematic);
        }
        return report;
    }

}  // namespace qicad
