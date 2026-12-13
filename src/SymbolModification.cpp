// Choosing placed symbols by their fields, and changing those fields: the
// predicates, expressions and transforms of Schematic/SymbolModification.hpp,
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

            /// Whether `function` is one of the arithmetic functions.
            bool isArithmetic(std::string_view function) {
                return function == "+" || function == "-" || function == "*" || function == "/";
            }

            /// What is wrong with applying `function` to `count` arguments, if anything.
            std::optional<Error> checkCall(std::string_view function, std::size_t count) {
                if (function == "concat") {
                    return std::nullopt;
                }
                if (!isArithmetic(function)) {
                    return Error{ErrorCode::InvalidArgument, std::format("there is no function {}: there are +, -, *, / and concat", function)};
                }
                if (count == 2 || (count == 1 && function == "-")) {
                    return std::nullopt;
                }
                return Error{
                    ErrorCode::InvalidArgument, std::format("{} takes two arguments{}, not {}", function, function == "-" ? ", or one to negate" : "", count)};
            }

            /// `function` applied to `values`, which checkCall() has passed.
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

            // --- predicates --------------------------------------------------------

            using Test = std::function<bool(const SymbolUse&)>;

            Result<Test> compiled(const SymbolPredicate& predicate);

            Result<Test> compiledField(const FieldPredicate& predicate) {
                std::string field = predicate.field;
                const bool literal = predicate.literal;
                switch (predicate.comparison) {
                    case FieldComparison::Equal:
                    case FieldComparison::NotEqual: {
                        const bool equal = predicate.comparison == FieldComparison::Equal;
                        return Test([field = std::move(field), value = predicate.value, equal, literal](const SymbolUse& use) {
                            return (use.field(field, literal) == value) == equal;
                        });
                    }
                    case FieldComparison::Matches:
                    case FieldComparison::NotMatches: {
                        const bool match = predicate.comparison == FieldComparison::Matches;
                        std::regex pattern;
                        try {
                            pattern = std::regex(predicate.value, std::regex::ECMAScript);
                        } catch (const std::regex_error& error) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidValue, std::format("'{}' is not a regular expression: {}", predicate.value, error.what())});
                        }
                        return Test([field = std::move(field), pattern = std::move(pattern), match, literal](const SymbolUse& use) {
                            const std::string text = use.field(field, literal);
                            return std::regex_match(text, pattern) == match;
                        });
                    }
                }
                return std::unexpected(Error{ErrorCode::InvalidArgument, "unknown field comparison"});
            }

            /// The operands of an AndPredicate or OrPredicate, compiled.
            Result<std::vector<Test>> compiledAll(const std::vector<SymbolPredicate>& operands) {
                std::vector<Test> out;
                out.reserve(operands.size());
                for (const auto& operand : operands) {
                    auto test = compiled(operand);
                    if (!test) {
                        return std::unexpected(std::move(test.error()));
                    }
                    out.push_back(std::move(*test));
                }
                return out;
            }

            Result<Test> compiled(const SymbolPredicate& predicate) {
                return qicad::visit(
                    [](const auto& p) -> Result<Test> {
                        using P = std::decay_t<decltype(p)>;
                        if constexpr (std::is_same_v<P, FieldPredicate>) {
                            return compiledField(p);
                        } else if constexpr (std::is_same_v<P, NotPredicate>) {
                            auto operand = compiled(p.operand);
                            if (!operand) {
                                return std::unexpected(std::move(operand.error()));
                            }
                            return Test([operand = std::move(*operand)](const SymbolUse& use) { return !operand(use); });
                        } else {
                            auto operands = compiledAll(p.operands);
                            if (!operands) {
                                return std::unexpected(std::move(operands.error()));
                            }
                            constexpr bool all = std::is_same_v<P, AndPredicate>;
                            return Test([operands = std::move(*operands)](const SymbolUse& use) {
                                const auto passes = [&use](const Test& test) {
                                    return test(use);
                                };
                                return all ? std::ranges::all_of(operands, passes) : std::ranges::any_of(operands, passes);
                            });
                        }
                    },
                    predicate);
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

            /// Reads the text forms of predicates and transforms (see
            /// Schematic/SymbolModification.hpp).
            class Parser {
            public:
                explicit Parser(std::string_view text) : _text(text) {}

                Result<SymbolPredicate> predicate() {
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto out = disjunction();
                    if (!out) {
                        return out;
                    }
                    if (_token.kind != TokenKind::End) {
                        return std::unexpected(expected("&&, || or the end"));
                    }
                    return out;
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
                            auto each = assignment();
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
                        auto one = assignment();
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
                // --- predicates

                Result<SymbolPredicate> disjunction() {
                    return chain<OrPredicate>("||", [this] { return conjunction(); });
                }

                Result<SymbolPredicate> conjunction() {
                    return chain<AndPredicate>("&&", [this] { return negation(); });
                }

                /// `operand (OPERATOR operand)...`, as a P of the operands when there
                /// are several.
                template <class P, class Operand>
                Result<SymbolPredicate> chain(std::string_view op, Operand operand) {
                    auto first = operand();
                    if (!first || !isSymbol(op)) {
                        return first;
                    }
                    P all;
                    all.operands.push_back(std::move(*first));
                    while (isSymbol(op)) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto each = operand();
                        if (!each) {
                            return each;
                        }
                        all.operands.push_back(std::move(*each));
                    }
                    return SymbolPredicate(std::move(all));
                }

                Result<SymbolPredicate> negation() {
                    if (isSymbol("!")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto operand = negation();
                        if (!operand) {
                            return operand;
                        }
                        return SymbolPredicate(NotPredicate{std::move(*operand)});
                    }
                    if (isSymbol("(")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto inner = disjunction();
                        if (!inner) {
                            return inner;
                        }
                        if (!isSymbol(")")) {
                            return std::unexpected(expected("&&, || or )"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return inner;
                    }
                    return comparison();
                }

                Result<SymbolPredicate> comparison() {
                    if (isSymbol("$$")) {
                        return std::unexpected(expected("a field name, bare, quoted or as $(...) (to compare as stored, use ===, !==, ~~~ or !~~)"));
                    }
                    auto name = field(nullptr);
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    FieldPredicate out{.field = std::move(*name)};
                    static constexpr std::pair<std::string_view, FieldComparison> comparisons[] = {
                        {"==", FieldComparison::Equal},      {"!=", FieldComparison::NotEqual},   {"~~", FieldComparison::Matches},
                        {"!~", FieldComparison::NotMatches}, {"===", FieldComparison::Equal},     {"!==", FieldComparison::NotEqual},
                        {"~~~", FieldComparison::Matches},   {"!~~", FieldComparison::NotMatches}};
                    const auto* const found = std::ranges::find_if(comparisons, [this](const auto& each) { return isSymbol(each.first); });
                    if (found == std::ranges::end(comparisons)) {
                        return std::unexpected(expected(isSymbol("=") ? "a comparison: ==, or === to compare as stored (= sets a field)"
                                                                      : "a comparison: ==, !=, ~~ or !~, or as stored ===, !==, ~~~ or !~~"));
                    }
                    out.comparison = found->second;
                    out.literal = found->first.size() == 3;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    std::string sign;
                    if (isSymbol("-")) {
                        sign = "-";
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        if (_token.kind != TokenKind::Number) {
                            return std::unexpected(expected("a number"));
                        }
                    }
                    if (_token.kind != TokenKind::String && _token.kind != TokenKind::Number) {
                        return std::unexpected(
                            expected(_token.kind == TokenKind::Name ? "a quoted string (fields are compared with values)" : "a quoted string or a number"));
                    }
                    out.value = sign + _token.text;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    return SymbolPredicate(std::move(out));
                }

                // --- transforms

                Result<FieldTransform> assignment() {
                    auto name = field(nullptr);
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    if (!isSymbol("=")) {
                        return std::unexpected(expected(isSymbol("==") || isSymbol("===") ? "= (== compares)" : "="));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto value = sum();
                    if (!value) {
                        return std::unexpected(std::move(value.error()));
                    }
                    return FieldTransform{std::move(*name), std::move(*value)};
                }

                /// `term (+|- term)...`, left to right.
                Result<SymbolExpression> sum() {
                    return binary({"+", "-"}, [this] { return product(); });
                }

                Result<SymbolExpression> product() {
                    return binary({"*", "/"}, [this] { return unary(); });
                }

                template <class Operand>
                Result<SymbolExpression> binary(std::initializer_list<std::string_view> ops, Operand operand) {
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
                        left = SymbolExpression(FunctionApplicationExpression{std::move(op), {std::move(*left), std::move(*right)}});
                    }
                    return left;
                }

                Result<SymbolExpression> unary() {
                    if (!isSymbol("-")) {
                        return primary();
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto operand = unary();
                    if (!operand) {
                        return operand;
                    }
                    return SymbolExpression(FunctionApplicationExpression{"-", {std::move(*operand)}});
                }

                Result<SymbolExpression> primary() {
                    const Token at = _token;
                    if (at.kind == TokenKind::String || at.kind == TokenKind::Number) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return SymbolExpression(ConstantExpression{at.text});
                    }
                    if (isSymbol("$") || isSymbol("$$")) {
                        bool literal = false;
                        auto name = field(&literal);
                        if (!name) {
                            return std::unexpected(std::move(name.error()));
                        }
                        return SymbolExpression(FieldValueExpression{std::move(*name), literal});
                    }
                    if (isSymbol("(")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto inner = sum();
                        if (!inner) {
                            return inner;
                        }
                        if (!isSymbol(")")) {
                            return std::unexpected(expected("an operator or )"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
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
                    return std::unexpected(expected("a value: a quoted string, a number, $(FIELD), $$(FIELD) or a function"));
                }

                /// The arguments of the function named by `name`, from its `(`.
                Result<SymbolExpression> application(const Token& name) {
                    FunctionApplicationExpression out{name.text, {}};
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (!isSymbol(")")) {
                        while (true) {
                            auto argument = sum();
                            if (!argument) {
                                return argument;
                            }
                            out.arguments.push_back(std::move(*argument));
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
                    if (const auto problem = checkCall(out.function, out.arguments.size())) {
                        return std::unexpected(Error{problem->code, std::format("at column {}: {}", column(name.offset), problem->message)});
                    }
                    return SymbolExpression(std::move(out));
                }

                // --- both

                /// A field's name: bare, quoted, or in `$(...)`, which the current
                /// token starts; or, where `literal` is given, in `$$(...)`, which
                /// sets it.
                Result<std::string> field(bool* literal) {
                    const bool stored = isSymbol("$$");
                    if (stored && literal == nullptr) {
                        return std::unexpected(expected("a field name, bare, quoted or as $(...)"));
                    }
                    if (literal != nullptr) {
                        *literal = stored;
                    }
                    const bool wrapped = stored || isSymbol("$");
                    if (wrapped) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        if (!isSymbol("(")) {
                            return std::unexpected(expected(stored ? "( after $$" : "( after $"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                    }
                    if (_token.kind != TokenKind::Name && _token.kind != TokenKind::String) {
                        return std::unexpected(expected("a field name"));
                    }
                    if (_token.text.empty()) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, std::format("at column {}: a field name cannot be empty", column(_token.offset))});
                    }
                    std::string name = _token.text;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    if (wrapped) {
                        if (!isSymbol(")")) {
                            return std::unexpected(expected(")"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                    }
                    return name;
                }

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

        Result<std::function<bool(const SymbolUse&)>> compile(const SymbolPredicate& predicate) {
            return compiled(predicate);
        }

        Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use) {
            auto test = compiled(predicate);
            if (!test) {
                return std::unexpected(std::move(test.error()));
            }
            return (*test)(use);
        }

        Result<std::string> evaluate(const SymbolExpression& expression, const SymbolUse& use) {
            return qicad::visit(
                [&use](const auto& e) -> Result<std::string> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, ConstantExpression>) {
                        return e.value;
                    } else if constexpr (std::is_same_v<E, FieldValueExpression>) {
                        return use.field(e.field, e.literal);
                    } else {
                        if (const auto problem = checkCall(e.function, e.arguments.size())) {
                            return std::unexpected(*problem);
                        }
                        std::vector<std::string> values;
                        values.reserve(e.arguments.size());
                        for (const auto& argument : e.arguments) {
                            auto value = evaluate(argument, use);
                            if (!value) {
                                return value;
                            }
                            values.push_back(std::move(*value));
                        }
                        return call(e.function, values);
                    }
                },
                expression);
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
                auto value = evaluate(each->value, use);
                if (!value) {
                    return std::unexpected(Error{value.error().code, std::format("setting {}: {}", each->field, value.error().message)});
                }
                out.push_back({each->field, std::move(*value)});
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
                if (!(*test)(use)) {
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
