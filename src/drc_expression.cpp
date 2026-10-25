// Validation of design-rule expressions: the condition/assertion language
// and the arithmetic of constraint value expressions.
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

Result<std::vector<Token>> tokenize(std::string_view text) {
    static constexpr std::array<std::string_view, 6> two_char = {"&&", "||", "==", "!=", "<=", ">="};
    static constexpr std::string_view one_char = "!+-*/%<>().,";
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
        if (is_digit(ch) || (ch == '.' && i + 1 < text.size() && is_digit(text[i + 1]))) {
            // digits [. digits] | . digits, then an optional exponent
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
            if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
                std::size_t j = i + 1;
                if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                    ++j;
                }
                if (j < text.size() && is_digit(text[j])) {
                    while (j < text.size() && is_digit(text[j])) {
                        ++j;
                    }
                    i = j;
                }
            }
            t.kind = Tok::Number;
            t.text = std::string(text.substr(start, i - start));
        } else if (is_ident_start(ch)) {
            const std::size_t start = i;
            while (i < text.size() && is_ident_char(text[i])) {
                ++i;
            }
            t.kind = Tok::Ident;
            t.text = std::string(text.substr(start, i - start));
        } else if (ch == '\'') {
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
                }
                return std::unexpected(expression_error(t.column, detail));
            }
            i += t.text.size();
        }
        out.push_back(std::move(t));
    }
}

/// Millimetres per unit, for the units a value may carry.
std::optional<double> unit_scale(std::string_view unit) {
    if (unit == "mm") {
        return 1.0;
    }
    if (unit == "mil") {
        return 0.0254;
    }
    if (unit == "in") {
        return 25.4;
    }
    return std::nullopt;
}

/// Shared token cursor.
class Cursor {
public:
    explicit Cursor(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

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
    [[nodiscard]] bool is_op(std::string_view op, std::size_t ahead = 0) const {
        return peek(ahead).kind == Tok::Op && peek(ahead).text == op;
    }
    bool accept(std::string_view op) {
        if (is_op(op)) {
            next();
            return true;
        }
        return false;
    }

    /// Records the first error; always returns false.
    bool fail(const Token& at, std::string detail) {
        if (!error_) {
            error_ = expression_error(at.column, std::move(detail));
        }
        return false;
    }
    bool expect(std::string_view op) {
        if (accept(op)) {
            return true;
        }
        return fail(peek(), "expected \"" + std::string(op) + "\", found " + describe(peek()));
    }

    /// Consumes a unit directly after a number, if there is one.
    std::optional<double> unit() {
        if (peek().kind != Tok::Ident) {
            return 1.0;
        }
        if (const auto scale = unit_scale(peek().text)) {
            next();
            return scale;
        }
        if (!peek().spaced) {
            fail(peek(), "unknown unit \"" + peek().text + "\" (expected mm, mil or in)");
            return std::nullopt;
        }
        return 1.0; // a separate word; the grammar decides
    }

    [[nodiscard]] std::optional<Error>& error() { return error_; }

private:
    std::vector<Token> tokens_;
    std::size_t pos_ = 0;
    std::optional<Error> error_;
};

// --- conditions and assertions -------------------------------------------------

constexpr std::array<std::string_view, 34> member_functions = {
    "enclosedbyarea",       "existsonlayer",
    "fromto",               "getfield",
    "customproperty",       "hascustomproperty",
    "hascomponentclass",    "hasexactnetclass",
    "hasnetclass",          "indiffpair",
    "innetchain",           "hasnetchain",
    "innetchainclass",      "insidearea",
    "insidecourtyard",      "insidefrontcourtyard",
    "insidebackcourtyard",  "intersectsarea",
    "intersectskeepout",    "intersectscourtyard",
    "intersectsfrontcourtyard", "intersectsbackcourtyard",
    "isblindburiedvia",     "isblindvia",
    "isburiedvia",          "iscoupleddiffpair",
    "ismicrovia",           "isplated",
    "isstackedvia",         "memberofgroup",
    "memberoffootprint",    "memberofsheet",
    "memberofsheetorchildren",
    "memberof", // older spelling of memberOfGroup
};

bool is_member_function(std::string_view lowered) {
    return std::ranges::find(member_functions, lowered) != member_functions.end();
}

class ConditionParser {
public:
    explicit ConditionParser(std::vector<Token> tokens) : c_(std::move(tokens)) {}

    Result<DrcExpressionInfo> run() {
        if (c_.peek().kind == Tok::End) {
            return info_; // blank: unconditional
        }
        if (or_expr() && c_.peek().kind != Tok::End) {
            c_.fail(c_.peek(), "unexpected " + describe(c_.peek()));
        }
        if (c_.error()) {
            return std::unexpected(*c_.error());
        }
        return info_;
    }

private:
    bool or_expr() {
        if (!and_expr()) {
            return false;
        }
        while (c_.accept("||")) {
            if (!and_expr()) {
                return false;
            }
        }
        return true;
    }

    bool and_expr() {
        if (!comparison()) {
            return false;
        }
        while (c_.accept("&&")) {
            if (!comparison()) {
                return false;
            }
        }
        return true;
    }

    bool comparison() {
        if (!additive()) {
            return false;
        }
        while (c_.accept("==") || c_.accept("!=") || c_.accept("<=") || c_.accept(">=") || c_.accept("<") ||
               c_.accept(">")) {
            if (!additive()) {
                return false;
            }
        }
        return true;
    }

    bool additive() {
        if (!multiplicative()) {
            return false;
        }
        while (c_.accept("+") || c_.accept("-")) {
            if (!multiplicative()) {
                return false;
            }
        }
        return true;
    }

    bool multiplicative() {
        if (!unary()) {
            return false;
        }
        while (c_.accept("*") || c_.accept("/") || c_.accept("%")) {
            if (!unary()) {
                return false;
            }
        }
        return true;
    }

    bool unary() {
        if (c_.accept("!") || c_.accept("+") || c_.accept("-")) {
            return unary();
        }
        return primary();
    }

    bool primary() {
        const Token& t = c_.peek();
        switch (t.kind) {
        case Tok::Number:
            c_.next();
            return c_.unit().has_value();
        case Tok::String:
            c_.next();
            return true;
        case Tok::Variable:
            c_.next();
            info_.has_text_variables = true;
            return true;
        case Tok::Ident:
            return reference();
        case Tok::Op:
            if (c_.accept("(")) {
                return or_expr() && c_.expect(")");
            }
            return c_.fail(t, "expected a value, found " + describe(t));
        case Tok::End:
            return c_.fail(t, "expected a value, found the end of the expression");
        }
        return false;
    }

    /// `null`, `L`, or `OBJECT.member` with OBJECT one of A, B, AB, L (and
    /// A.Parent / B.Parent), and member a property or a function call.
    bool reference() {
        const Token object = c_.next();
        const std::string name = lower(object.text);
        if (name == "null") {
            return true;
        }
        if (name != "a" && name != "b" && name != "ab" && name != "l") {
            return c_.fail(object, "unknown name \"" + object.text + "\" (expected A, B, AB, L or null)");
        }
        if (name == "b" || name == "ab") {
            info_.refers_to_b = true;
        }
        if (!c_.is_op(".")) {
            if (name == "l") {
                return true; // the layer under test
            }
            return c_.fail(c_.peek(), "\"" + object.text + "\" must be followed by \".\" and a property or function");
        }
        c_.next();
        if (c_.peek().kind != Tok::Ident) {
            return c_.fail(c_.peek(), "expected a property or function name, found " + describe(c_.peek()));
        }
        Token member = c_.next();
        if (lower(member.text) == "parent" && c_.is_op(".")) {
            if (name != "a" && name != "b") {
                return c_.fail(member, "only A.Parent and B.Parent select a parent");
            }
            c_.next();
            if (c_.peek().kind != Tok::Ident) {
                return c_.fail(c_.peek(), "expected a property or function name, found " + describe(c_.peek()));
            }
            member = c_.next();
            if (lower(member.text) == "parent") {
                return c_.fail(member, "Parent may appear only once");
            }
        }
        if (c_.accept("(")) {
            if (!is_member_function(lower(member.text))) {
                return c_.fail(member, "unknown function \"" + member.text + "\"");
            }
            if (!c_.accept(")")) {
                do {
                    if (!or_expr()) {
                        return false;
                    }
                } while (c_.accept(","));
                if (!c_.expect(")")) {
                    return false;
                }
            }
        }
        if (c_.is_op(".")) {
            return c_.fail(c_.peek(), "only A.Parent and B.Parent may be followed by another member");
        }
        return true;
    }

    Cursor c_;
    DrcExpressionInfo info_;
};

// --- value expressions ---------------------------------------------------------

/// A value, or unknown (contains a text variable).
struct Value {
    std::optional<DrcQuantity> q;
};

class ValueParser {
public:
    explicit ValueParser(std::vector<Token> tokens) : c_(std::move(tokens)) {}

    Result<std::optional<DrcQuantity>> run() {
        if (c_.peek().kind == Tok::End) {
            return std::unexpected(expression_error(1, "the value is empty"));
        }
        const Token& start = c_.peek();
        auto v = additive();
        if (v && c_.peek().kind != Tok::End) {
            c_.fail(c_.peek(), "unexpected " + describe(c_.peek()));
        }
        if (c_.error()) {
            return std::unexpected(*c_.error());
        }
        if (v->q && v->q->length_power != 0 && v->q->length_power != 1) {
            return std::unexpected(expression_error(start.column, "the value is neither a length nor a plain number"));
        }
        return v->q;
    }

private:
    std::optional<Value> additive() {
        auto left = multiplicative();
        while (left && (c_.is_op("+") || c_.is_op("-"))) {
            const Token op = c_.next();
            auto right = multiplicative();
            if (!right) {
                return std::nullopt;
            }
            left = combine(op, *left, *right);
        }
        return left;
    }

    std::optional<Value> multiplicative() {
        auto left = unary();
        while (left && (c_.is_op("*") || c_.is_op("/") || c_.is_op("%"))) {
            const Token op = c_.next();
            auto right = unary();
            if (!right) {
                return std::nullopt;
            }
            left = combine(op, *left, *right);
        }
        return left;
    }

    std::optional<Value> unary() {
        if (c_.accept("+")) {
            return unary();
        }
        if (c_.accept("-")) {
            auto v = unary();
            if (v && v->q) {
                v->q->value = -v->q->value;
            }
            return v;
        }
        return primary();
    }

    std::optional<Value> primary() {
        const Token t = c_.peek();
        if (t.kind == Tok::Number) {
            c_.next();
            double number = 0.0;
            const auto r = std::from_chars(t.text.data(), t.text.data() + t.text.size(), number);
            if (r.ec != std::errc{} || !std::isfinite(number)) {
                c_.fail(t, "number " + t.text + " is not representable");
                return std::nullopt;
            }
            const bool has_unit = c_.peek().kind == Tok::Ident && unit_scale(c_.peek().text).has_value();
            const auto scale = c_.unit();
            if (!scale) {
                return std::nullopt;
            }
            return Value{DrcQuantity{number * *scale, has_unit ? 1 : 0}};
        }
        if (t.kind == Tok::Variable) {
            c_.next();
            return Value{};
        }
        if (c_.accept("(")) {
            auto v = additive();
            if (!v || !c_.expect(")")) {
                return std::nullopt;
            }
            return v;
        }
        c_.fail(t, "expected a number, found " + describe(t));
        return std::nullopt;
    }

    std::optional<Value> combine(const Token& op, const Value& a, const Value& b) {
        if (!a.q || !b.q) {
            return Value{};
        }
        DrcQuantity out{};
        const char o = op.text[0];
        if (o == '*' || o == '/') {
            out.length_power = a.q->length_power + (o == '*' ? b.q->length_power : -b.q->length_power);
            out.value = o == '*' ? a.q->value * b.q->value : a.q->value / b.q->value;
        } else {
            if (a.q->length_power != b.q->length_power) {
                c_.fail(op, "\"" + op.text + "\" combines a length with a plain number");
                return std::nullopt;
            }
            out.length_power = a.q->length_power;
            out.value = o == '+'   ? a.q->value + b.q->value
                        : o == '-' ? a.q->value - b.q->value
                                   : std::fmod(a.q->value, b.q->value);
        }
        if (!std::isfinite(out.value)) {
            c_.fail(op, "the value is not finite (division by zero?)");
            return std::nullopt;
        }
        return Value{out};
    }

    Cursor c_;
};

} // namespace

Result<DrcExpressionInfo> check_drc_expression(std::string_view expression) {
    auto tokens = tokenize(expression);
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    return ConditionParser(std::move(*tokens)).run();
}

Result<std::optional<DrcQuantity>> evaluate_drc_value(std::string_view expression) {
    auto tokens = tokenize(expression);
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    return ValueParser(std::move(*tokens)).run();
}

} // namespace kicad
