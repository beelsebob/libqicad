// Validation of design-rule expressions: the condition/assertion language
// and constraint value expressions, which use the same numeric expression
// language.
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kicad/custom_rules.hpp"

namespace kicad {

namespace {

// --- tokens --------------------------------------------------------------------

enum class Tok { End, Number, Ident, String, Variable, Op };

struct Token {
    Tok kind = Tok::End;
    std::string text;
    std::size_t column = 0; ///< 1-based, within the expression.
    bool spaced = false;    ///< Whitespace precedes the token.
};

Error expression_error(std::size_t column, std::string detail) {
    return Error{ErrorCode::InvalidValue, "column " + std::to_string(column) + ": " + std::move(detail)};
}

bool is_space(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
}
bool is_digit(char ch) noexcept { return ch >= '0' && ch <= '9'; }
bool is_ident_start(char ch) noexcept { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
bool is_ident_char(char ch) noexcept { return is_ident_start(ch) || is_digit(ch); }

std::string lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](char ch) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    });
    return out;
}

std::string describe(const Token& t) {
    switch (t.kind) {
    case Tok::End: return "the end of the expression";
    case Tok::String: return "the string '" + t.text + "'";
    case Tok::Variable: return "the text variable " + t.text;
    default: return "\"" + t.text + "\"";
    }
}

/// `${Class:name}` is the component-class selector, not a text variable.
bool is_class_selector(std::string_view variable) { return variable.starts_with("${Class:"); }

Result<std::vector<Token>> tokenize(std::string_view text) {
    static constexpr std::array<std::string_view, 6> two_char = {"&&", "||", "==", "!=", "<=", ">="};
    static constexpr std::string_view one_char = "!+-*/<>().,";
    std::vector<Token> out;
    std::size_t i = 0;
    bool spaced = false;
    while (true) {
        while (i < text.size() && is_space(text[i])) {
            ++i;
            spaced = true;
        }
        Token t;
        t.column = i + 1;
        t.spaced = spaced;
        spaced = false;
        if (i >= text.size()) {
            out.push_back(std::move(t));
            return out;
        }
        const char ch = text[i];
        if (is_digit(ch)) {
            // Decimal and digit-leading: DIGITS [. DIGITS]; no exponent.
            const std::size_t start = i;
            while (i < text.size() && is_digit(text[i])) {
                ++i;
            }
            if (i < text.size() && text[i] == '.') {
                ++i;
                while (i < text.size() && is_digit(text[i])) {
                    ++i;
                }
            }
            t.kind = Tok::Number;
            t.text = std::string(text.substr(start, i - start));
        } else if (ch == '.' && i + 1 < text.size() && is_digit(text[i + 1])) {
            return std::unexpected(expression_error(t.column, "a number must begin with a digit (write 0.5, not .5)"));
        } else if (is_ident_start(ch)) {
            const std::size_t start = i;
            while (i < text.size() && is_ident_char(text[i])) {
                ++i;
            }
            t.kind = Tok::Ident;
            t.text = std::string(text.substr(start, i - start));
        } else if (ch == '\'') {
            // No escapes: a string ends at the next single quote.
            const std::size_t close = text.find('\'', i + 1);
            if (close == std::string_view::npos) {
                return std::unexpected(expression_error(t.column, "unterminated string"));
            }
            t.kind = Tok::String;
            t.text = std::string(text.substr(i + 1, close - i - 1));
            i = close + 1;
        } else if (ch == '$' && i + 1 < text.size() && text[i + 1] == '{') {
            const std::size_t close = text.find('}', i + 2);
            if (close == std::string_view::npos) {
                return std::unexpected(expression_error(t.column, "unterminated text variable \"${\""));
            }
            t.kind = Tok::Variable;
            t.text = std::string(text.substr(i, close - i + 1));
            i = close + 1;
        } else {
            t.kind = Tok::Op;
            const std::string_view rest = text.substr(i);
            for (const auto op : two_char) {
                if (rest.starts_with(op)) {
                    t.text = std::string(op);
                    break;
                }
            }
            if (t.text.empty() && one_char.find(ch) != std::string_view::npos) {
                t.text = std::string(1, ch);
            }
            if (t.text.empty()) {
                std::string detail = "unexpected character \"" + std::string(1, ch) + "\"";
                if (ch == '"') {
                    detail += " (expression strings use single quotes)";
                } else if (ch == '=' || ch == '&' || ch == '|') {
                    detail += " (did you mean \"" + std::string(2, ch) + "\"?)";
                } else if (ch == '%') {
                    detail += " (there is no remainder operator)";
                }
                return std::unexpected(expression_error(t.column, detail));
            }
            i += t.text.size();
        }
        out.push_back(std::move(t));
    }
}

// --- units and types -----------------------------------------------------------

struct Unit {
    std::string_view name;
    DrcDimension dimension;
    double scale; ///< To mm, ps or degrees.
};

constexpr std::array<Unit, 6> units = {{
    {"mm", DrcDimension::Length, 1.0},
    {"mil", DrcDimension::Length, 0.0254},
    {"in", DrcDimension::Length, 25.4},
    {"deg", DrcDimension::Angle, 1.0},
    {"ps", DrcDimension::Time, 1.0},
    {"fs", DrcDimension::Time, 0.001},
}};

const Unit* find_unit(std::string_view name) {
    const auto it = std::ranges::find(units, name, &Unit::name);
    return it == units.end() ? nullptr : &*it;
}

std::string_view dimension_name(DrcDimension d) {
    switch (d) {
    case DrcDimension::None: return "a plain number";
    case DrcDimension::Length: return "a length";
    case DrcDimension::Time: return "a time";
    case DrcDimension::Angle: return "an angle";
    }
    return "";
}

/// Exponents of length, time and angle.
struct Dims {
    int length = 0;
    int time = 0;
    int angle = 0;

    friend bool operator==(const Dims&, const Dims&) = default;
    [[nodiscard]] bool none() const { return length == 0 && time == 0 && angle == 0; }
    [[nodiscard]] Dims plus(const Dims& o, int sign) const {
        return Dims{length + sign * o.length, time + sign * o.time, angle + sign * o.angle};
    }
};

Dims dims_of(DrcDimension d) {
    switch (d) {
    case DrcDimension::Length: return Dims{1, 0, 0};
    case DrcDimension::Time: return Dims{0, 1, 0};
    case DrcDimension::Angle: return Dims{0, 0, 1};
    case DrcDimension::None: break;
    }
    return Dims{};
}

std::optional<DrcDimension> dimension_of(const Dims& d) {
    for (const auto dimension : {DrcDimension::None, DrcDimension::Length, DrcDimension::Time, DrcDimension::Angle}) {
        if (dims_of(dimension) == d) {
            return dimension;
        }
    }
    return std::nullopt;
}

std::string describe(const Dims& d) {
    if (const auto dimension = dimension_of(d)) {
        return std::string(dimension_name(*dimension));
    }
    return "a quantity of length^" + std::to_string(d.length) + " time^" + std::to_string(d.time) + " angle^" +
           std::to_string(d.angle);
}

/// The static type of a subexpression.
struct Term {
    enum class Kind { Number, String, Boolean, Unknown } kind = Kind::Unknown;
    Dims dims;
    std::optional<double> value; ///< Numbers whose value is known.
    bool single_number = false;  ///< A literal, optionally signed.
};

// --- the parser ----------------------------------------------------------------

struct Function {
    std::string_view name; ///< Lower case.
    std::size_t arguments;
};

/// The function registry, with the older `memberOf` spelling, and the
/// `inside*` names the specification lists as built-in functions.
constexpr std::array<Function, 34> functions = {{
    {"existsonlayer", 1},       {"isplated", 0},
    {"enclosedbyarea", 1},      {"intersectsarea", 1},
    {"intersectskeepout", 1},   {"intersectscourtyard", 1},
    {"intersectsfrontcourtyard", 1}, {"intersectsbackcourtyard", 1},
    {"ismicrovia", 0},          {"isblindvia", 0},
    {"isburiedvia", 0},         {"isblindburiedvia", 0},
    {"isstackedvia", 0},        {"memberofgroup", 1},
    {"memberoffootprint", 1},   {"memberofsheet", 1},
    {"memberofsheetorchildren", 1}, {"fromto", 2},
    {"iscoupleddiffpair", 0},   {"indiffpair", 1},
    {"innetchain", 1},          {"hasnetchain", 0},
    {"innetchainclass", 1},     {"getfield", 1},
    {"hasnetclass", 1},         {"hasexactnetclass", 1},
    {"hascomponentclass", 1},   {"customproperty", 1},
    {"hascustomproperty", 1},   {"memberof", 1},
    {"insidearea", 1},          {"insidecourtyard", 1},
    {"insidefrontcourtyard", 1}, {"insidebackcourtyard", 1},
}};

class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    /// Parses the whole expression; std::nullopt after an error.
    std::optional<Term> run() {
        auto term = or_expr();
        if (term && peek().kind != Tok::End) {
            fail(peek(), "unexpected " + describe(peek()));
            return std::nullopt;
        }
        return term;
    }

    [[nodiscard]] bool empty() const { return tokens_.front().kind == Tok::End; }
    [[nodiscard]] const std::optional<Error>& error() const { return error_; }
    [[nodiscard]] const DrcExpressionInfo& info() const { return info_; }
    [[nodiscard]] bool uses_units() const { return uses_units_; }
    [[nodiscard]] bool infers_units() const { return infers_units_; }

private:
    using Kind = Term::Kind;

    [[nodiscard]] const Token& peek(std::size_t ahead = 0) const {
        return tokens_[std::min(pos_ + ahead, tokens_.size() - 1)];
    }
    const Token& next() {
        const Token& t = tokens_[pos_];
        if (pos_ + 1 < tokens_.size()) {
            ++pos_;
        }
        return t;
    }
    [[nodiscard]] bool is_op(std::string_view op) const { return peek().kind == Tok::Op && peek().text == op; }
    bool accept(std::string_view op) {
        if (is_op(op)) {
            next();
            return true;
        }
        return false;
    }
    void fail(const Token& at, std::string detail) {
        if (!error_) {
            error_ = expression_error(at.column, std::move(detail));
        }
    }
    bool expect(std::string_view op) {
        if (accept(op)) {
            return true;
        }
        fail(peek(), "expected \"" + std::string(op) + "\", found " + describe(peek()));
        return false;
    }

    static Term boolean() { return Term{Kind::Boolean, {}, std::nullopt, false}; }
    static Term unknown() { return Term{}; }

    std::optional<Term> or_expr() {
        auto left = and_expr();
        while (left && accept("||")) {
            if (!and_expr()) {
                return std::nullopt;
            }
            left = boolean();
        }
        return left;
    }

    std::optional<Term> and_expr() {
        auto left = comparison();
        while (left && accept("&&")) {
            if (!comparison()) {
                return std::nullopt;
            }
            left = boolean();
        }
        return left;
    }

    [[nodiscard]] bool at_comparison() const {
        return is_op("==") || is_op("!=") || is_op("<") || is_op("<=") || is_op(">") || is_op(">=");
    }

    /// Comparisons do not associate: `a < b < c` is invalid.
    std::optional<Term> comparison() {
        auto left = additive();
        if (!left || !at_comparison()) {
            return left;
        }
        const Token op = next();
        auto right = additive();
        if (!right) {
            return std::nullopt;
        }
        if (at_comparison()) {
            fail(peek(), "comparisons cannot be chained; use && or parentheses");
            return std::nullopt;
        }
        if (left->kind == Kind::Number && right->kind == Kind::Number && !(left->dims == right->dims) &&
            !left->dims.none() && !right->dims.none()) {
            fail(op, "\"" + op.text + "\" compares " + describe(left->dims) + " with " + describe(right->dims));
            return std::nullopt;
        }
        return boolean();
    }

    std::optional<Term> additive() {
        auto left = multiplicative();
        while (left && (is_op("+") || is_op("-"))) {
            const Token op = next();
            auto right = multiplicative();
            if (!right) {
                return std::nullopt;
            }
            left = add(op, *left, *right);
        }
        return left;
    }

    std::optional<Term> add(const Token& op, const Term& a, const Term& b) {
        if (a.kind != Kind::Number || b.kind != Kind::Number) {
            return unknown();
        }
        Term out{Kind::Number, a.dims, std::nullopt, false};
        if (!(a.dims == b.dims)) {
            if (!a.dims.none() && !b.dims.none()) {
                fail(op, "\"" + op.text + "\" combines " + describe(a.dims) + " with " + describe(b.dims));
                return std::nullopt;
            }
            // A bare number takes the unit the evaluator infers.
            infers_units_ = true;
            out.dims = a.dims.none() ? b.dims : a.dims;
            return out;
        }
        if (a.value && b.value) {
            out.value = op.text == "+" ? *a.value + *b.value : *a.value - *b.value;
        }
        return out;
    }

    std::optional<Term> multiplicative() {
        auto left = unary();
        while (left && (is_op("*") || is_op("/"))) {
            const Token op = next();
            auto right = unary();
            if (!right) {
                return std::nullopt;
            }
            if (left->kind != Kind::Number || right->kind != Kind::Number) {
                left = unknown();
                continue;
            }
            const bool times = op.text == "*";
            Term out{Kind::Number, left->dims.plus(right->dims, times ? 1 : -1), std::nullopt, false};
            if (left->value && right->value) {
                out.value = times ? *left->value * *right->value : *left->value / *right->value;
                if (!std::isfinite(*out.value)) {
                    fail(op, "the value is not finite (division by zero?)");
                    return std::nullopt;
                }
            }
            left = out;
        }
        return left;
    }

    std::optional<Term> unary() {
        if (accept("!")) {
            if (!unary()) {
                return std::nullopt;
            }
            return boolean();
        }
        if (is_op("+") || is_op("-")) {
            const bool negate = next().text == "-";
            auto term = unary();
            if (term && term->kind == Kind::Number && negate && term->value) {
                term->value = -*term->value;
            }
            if (term && term->kind != Kind::Number) {
                term = unknown();
            }
            return term;
        }
        return primary();
    }

    std::optional<Term> primary() {
        const Token t = peek();
        switch (t.kind) {
        case Tok::Number: {
            next();
            double number = 0.0;
            const auto r = std::from_chars(t.text.data(), t.text.data() + t.text.size(), number);
            if (r.ec != std::errc{} || !std::isfinite(number)) {
                fail(t, "number " + t.text + " is not representable");
                return std::nullopt;
            }
            Term out{Kind::Number, {}, number, true};
            if (peek().kind == Tok::Ident) {
                if (const Unit* unit = find_unit(peek().text)) {
                    next();
                    uses_units_ = true;
                    out.dims = dims_of(unit->dimension);
                    out.value = number * unit->scale;
                } else if (!peek().spaced) {
                    fail(peek(), "unknown unit \"" + peek().text + "\" (expected mm, mil, in, deg, fs or ps)");
                    return std::nullopt;
                }
            }
            return out;
        }
        case Tok::String:
            next();
            return Term{Kind::String, {}, std::nullopt, false};
        case Tok::Variable:
            next();
            if (!is_class_selector(t.text)) {
                info_.has_text_variables = true;
            }
            return unknown();
        case Tok::Ident:
            if (!reference()) {
                return std::nullopt;
            }
            return unknown();
        case Tok::Op:
            if (accept("(")) {
                auto inner = or_expr();
                if (!inner || !expect(")")) {
                    return std::nullopt;
                }
                inner->single_number = false;
                return inner;
            }
            fail(t, "expected a value, found " + describe(t));
            return std::nullopt;
        case Tok::End:
            fail(t, "expected a value, found the end of the expression");
            return std::nullopt;
        }
        return std::nullopt;
    }

    /// `null`; `A`, `B`, `AB` (undefined scalars without a member); `L` or
    /// `L.Layer`; or OBJECT.member where OBJECT is A, B, AB, A.Parent or
    /// B.Parent and member is a property or a registered function call.
    bool reference() {
        const Token object = next();
        const std::string name = lower(object.text);
        if (name == "null") {
            return true;
        }
        if (name != "a" && name != "b" && name != "ab" && name != "l") {
            fail(object, "unknown name \"" + object.text + "\" (expected A, B, AB, L or null)");
            return false;
        }
        info_.refers_to_b = info_.refers_to_b || name == "b";
        info_.refers_to_ab = info_.refers_to_ab || name == "ab";
        if (!accept(".")) {
            return true;
        }
        if (peek().kind != Tok::Ident) {
            fail(peek(), "expected a property or function name, found " + describe(peek()));
            return false;
        }
        Token member = next();
        if (name == "l") {
            if (lower(member.text) != "layer" || is_op("(") || is_op(".")) {
                fail(member, "the layer under test is L or L.Layer");
                return false;
            }
            return true;
        }
        if (lower(member.text) == "parent" && is_op(".")) {
            if (name == "ab") {
                fail(member, "only A.Parent and B.Parent select a parent");
                return false;
            }
            next();
            if (peek().kind != Tok::Ident) {
                fail(peek(), "expected a property or function name, found " + describe(peek()));
                return false;
            }
            member = next();
            if (lower(member.text) == "parent") {
                fail(member, "Parent is the only navigation member and may appear once");
                return false;
            }
        }
        if (accept("(")) {
            if (!call(member)) {
                return false;
            }
        }
        if (is_op(".")) {
            fail(peek(), "Parent is the only navigation member");
            return false;
        }
        return true;
    }

    bool call(const Token& member) {
        const std::string name = lower(member.text);
        const auto it = std::ranges::find(functions, std::string_view(name), &Function::name);
        if (it == functions.end()) {
            fail(member, "unknown function \"" + member.text + "\"");
            return false;
        }
        std::size_t count = 0;
        if (!accept(")")) {
            do {
                if (!or_expr()) {
                    return false;
                }
                ++count;
            } while (accept(","));
            if (!expect(")")) {
                return false;
            }
        }
        if (count != it->arguments) {
            fail(member, member.text + "() takes " + std::to_string(it->arguments) + " argument(s), found " +
                             std::to_string(count));
            return false;
        }
        return true;
    }

    std::vector<Token> tokens_;
    std::size_t pos_ = 0;
    std::optional<Error> error_;
    DrcExpressionInfo info_;
    bool uses_units_ = false;
    bool infers_units_ = false;
};

} // namespace

Result<DrcExpressionInfo> check_drc_expression(std::string_view expression) {
    auto tokens = tokenize(expression);
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    Parser parser(std::move(*tokens));
    if (parser.empty()) {
        return DrcExpressionInfo{}; // blank: unconditional
    }
    if (!parser.run()) {
        return std::unexpected(*parser.error());
    }
    return parser.info();
}

Result<DrcValueInfo> analyze_drc_value(std::string_view expression) {
    auto tokens = tokenize(expression);
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    Parser parser(std::move(*tokens));
    if (parser.empty()) {
        return std::unexpected(expression_error(1, "the value is empty"));
    }
    const auto term = parser.run();
    if (!term) {
        return std::unexpected(*parser.error());
    }
    DrcValueInfo out;
    out.uses_units = parser.uses_units();
    out.infers_units = parser.infers_units();
    out.has_text_variables = parser.info().has_text_variables;
    if (term->kind == Term::Kind::Number) {
        out.dimension = dimension_of(term->dims);
        if (!out.dimension) {
            return std::unexpected(expression_error(1, "the value is " + describe(term->dims)));
        }
        out.value = term->value;
        out.single_number = term->single_number;
    }
    return out;
}

Result<DrcValueInfo> check_drc_value(DrcConstraintType type, std::string_view expression) {
    auto info = analyze_drc_value(expression);
    if (!info) {
        return info;
    }
    const auto kind = quantity_kind(type);
    const auto reject = [&](const std::string& detail) -> Result<DrcValueInfo> {
        return std::unexpected(Error{ErrorCode::InvalidValue, detail});
    };
    if (kind == DrcQuantityKind::Unitless && info->uses_units) {
        return reject(std::string(to_string(type)) + " is unitless; its values cannot use units");
    }
    if (!info->dimension) {
        return reject("the value is not a number of known dimension (a string, comparison, property, function, "
                      "null or text variable)");
    }
    const DrcDimension d = *info->dimension;
    switch (kind) {
    case DrcQuantityKind::Unitless:
        break;
    case DrcQuantityKind::General:
        if (d != DrcDimension::None && d != DrcDimension::Length) {
            return reject("the value is " + std::string(dimension_name(d)) + "; expected a length or a plain number");
        }
        break;
    case DrcQuantityKind::Length:
    case DrcQuantityKind::LengthOrTime: {
        const bool time = kind == DrcQuantityKind::LengthOrTime;
        if (d == DrcDimension::None) {
            return reject(info->single_number ? "missing units (expected mm, mil or in" +
                                                    std::string(time ? ", or fs or ps for a time)" : ")")
                                              : "the value is a plain number; expected " +
                                                    std::string(time ? "a length or a time" : "a length"));
        }
        if (d != DrcDimension::Length && !(time && d == DrcDimension::Time)) {
            return reject("the value is " + std::string(dimension_name(d)) + "; " + std::string(to_string(type)) +
                          " needs " + std::string(time ? "a length or a time" : "a length"));
        }
        break;
    }
    }
    return info;
}

} // namespace kicad
