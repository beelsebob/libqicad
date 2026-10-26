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

        enum class Tok {
            End,
            Number,
            Ident,
            String,
            Op
        };

        struct Token {
            Tok kind = Tok::End;
            std::string text;
            std::size_t column = 0;  ///< 1-based, within the expression.
            bool spaced = false;     ///< Whitespace precedes the token.
        };

        Error expression_error(std::size_t column, std::string detail) {
            return Error{ErrorCode::InvalidValue, "column " + std::to_string(column) + ": " + std::move(detail)};
        }

        bool is_space(char ch) noexcept {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
        }

        bool is_digit(char ch) noexcept {
            return ch >= '0' && ch <= '9';
        }

        bool is_ident_start(char ch) noexcept {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        }

        bool is_ident_char(char ch) noexcept {
            return is_ident_start(ch) || is_digit(ch);
        }

        std::string lower(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
            return out;
        }

        std::string describe(const Token& t) {
            switch (t.kind) {
                case Tok::End:
                    return "the end of the expression";
                case Tok::String:
                    return "the string '" + t.text + "'";
                default:
                    return "\"" + t.text + "\"";
            }
        }

        /// Whether string text holds an (unexpanded) `${...}` text variable other
        /// than a `${Class:name}` component-class selector.
        bool has_text_variable(std::string_view text) {
            for (auto open = text.find("${"); open != std::string_view::npos; open = text.find("${", open + 2)) {
                if (text.find('}', open + 2) != std::string_view::npos && !text.substr(open).starts_with("${Class:")) {
                    return true;
                }
            }
            return false;
        }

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
                } else if (ch == '$') {
                    // Text variables are expanded before parsing; the lexer has no `$`.
                    return std::unexpected(expression_error(t.column, text.substr(i).starts_with("${Class:")
                                                                          ? "unexpected \"$\": a ${Class:name} selector belongs inside a quoted argument of "
                                                                            "memberOfFootprint or a courtyard function"
                                                                          : "unexpected \"$\" (an unexpanded text variable?)"));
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
            custom_rules::Dimension dimension;
            double scale;  ///< To mm, ps or degrees.
        };

        constexpr std::array<Unit, 6> units = {{
            {"mm", custom_rules::Dimension::Length, 1.0},
            {"mil", custom_rules::Dimension::Length, 0.0254},
            {"in", custom_rules::Dimension::Length, 25.4},
            {"deg", custom_rules::Dimension::Angle, 1.0},
            {"ps", custom_rules::Dimension::Time, 1.0},
            {"fs", custom_rules::Dimension::Time, 0.001},
        }};

        const Unit* find_unit(std::string_view name) {
            const auto it = std::ranges::find(units, name, &Unit::name);
            return it == units.end() ? nullptr : &*it;
        }

        std::string_view dimension_name(custom_rules::Dimension d) {
            switch (d) {
                case custom_rules::Dimension::None:
                    return "a plain number";
                case custom_rules::Dimension::Length:
                    return "a length";
                case custom_rules::Dimension::Time:
                    return "a time";
                case custom_rules::Dimension::Angle:
                    return "an angle";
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

            [[nodiscard]] Dims plus(const Dims& o, int sign) const { return Dims{length + sign * o.length, time + sign * o.time, angle + sign * o.angle}; }
        };

        Dims dims_of(custom_rules::Dimension d) {
            switch (d) {
                case custom_rules::Dimension::Length:
                    return Dims{1, 0, 0};
                case custom_rules::Dimension::Time:
                    return Dims{0, 1, 0};
                case custom_rules::Dimension::Angle:
                    return Dims{0, 0, 1};
                case custom_rules::Dimension::None:
                    break;
            }
            return Dims{};
        }

        std::optional<custom_rules::Dimension> dimension_of(const Dims& d) {
            for (const auto dimension :
                 {custom_rules::Dimension::None, custom_rules::Dimension::Length, custom_rules::Dimension::Time, custom_rules::Dimension::Angle}) {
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
            return "a quantity of length^" + std::to_string(d.length) + " time^" + std::to_string(d.time) + " angle^" + std::to_string(d.angle);
        }

        /// The static type of a subexpression.
        struct Term {
            enum class Kind {
                Number,
                String,
                Boolean,
                Null,
                Unknown
            } kind = Kind::Unknown;
            Dims dims;
            bool dims_known = true;       ///< False after unlike dimensions were combined.
            std::optional<double> value;  ///< Numbers whose value is known.
            bool lone_number = false;     ///< One unscaled literal (parentheses and unary plus aside).
        };

        // --- the parser ----------------------------------------------------------------

        enum class Argument {
            Name,
            Footprint,
            Path,
            Pad
        };

        struct Function {
            std::string_view name;     ///< Lower case.
            std::string_view current;  ///< Current spelling of a deprecated alias.
            std::vector<Argument> arguments;
        };

        /// The documented signatures, and the deprecated spellings.
        const std::vector<Function>& functions() {
            using A = Argument;
            static const std::vector<Function> table = {
                {"existsonlayer", {}, {A::Name}},
                {"isplated", {}, {}},
                {"enclosedbyarea", {}, {A::Name}},
                {"intersectsarea", {}, {A::Name}},
                {"intersectskeepout", {}, {A::Name}},
                {"intersectscourtyard", {}, {A::Footprint}},
                {"intersectsfrontcourtyard", {}, {A::Footprint}},
                {"intersectsbackcourtyard", {}, {A::Footprint}},
                {"ismicrovia", {}, {}},
                {"isblindvia", {}, {}},
                {"isburiedvia", {}, {}},
                {"isblindburiedvia", {}, {}},
                {"isstackedvia", {}, {}},
                {"memberofgroup", {}, {A::Name}},
                {"memberoffootprint", {}, {A::Footprint}},
                {"memberofsheet", {}, {A::Path}},
                {"memberofsheetorchildren", {}, {A::Path}},
                {"fromto", {}, {A::Pad, A::Pad}},
                {"iscoupleddiffpair", {}, {}},
                {"indiffpair", {}, {A::Name}},
                {"innetchain", {}, {A::Name}},
                {"hasnetchain", {}, {}},
                {"innetchainclass", {}, {A::Name}},
                {"getfield", {}, {A::Name}},
                {"hasnetclass", {}, {A::Name}},
                {"hasexactnetclass", {}, {A::Name}},
                {"hascomponentclass", {}, {A::Name}},
                {"customproperty", {}, {A::Name}},
                {"hascustomproperty", {}, {A::Name}},
                {"memberof", "memberOfGroup", {A::Name}},
                {"insidearea", "intersectsKeepout", {A::Name}},
                {"insidecourtyard", "intersectsCourtyard", {A::Footprint}},
                {"insidefrontcourtyard", "intersectsFrontCourtyard", {A::Footprint}},
                {"insidebackcourtyard", "intersectsBackCourtyard", {A::Footprint}},
            };
            return table;
        }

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

            [[nodiscard]] custom_rules::ExpressionInfo& info() { return info_; }

            [[nodiscard]] bool uses_units() const { return uses_units_; }

            [[nodiscard]] bool uses_time_units() const { return uses_time_units_; }

            [[nodiscard]] bool infers_units() const { return infers_units_; }

            [[nodiscard]] bool mixes_dimensions() const { return mixes_dimensions_; }

        private:
            using Kind = Term::Kind;

            [[nodiscard]] const Token& peek(std::size_t ahead = 0) const { return tokens_[std::min(pos_ + ahead, tokens_.size() - 1)]; }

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

            void warn(const Token& at, const std::string& detail) { info_.warnings.push_back("column " + std::to_string(at.column) + ": " + detail); }

            bool expect(std::string_view op) {
                if (accept(op)) {
                    return true;
                }
                fail(peek(), "expected \"" + std::string(op) + "\", found " + describe(peek()));
                return false;
            }

            static Term of(Kind kind) { return Term{kind, {}, true, std::nullopt, false}; }

            std::optional<Term> or_expr() {
                auto left = and_expr();
                while (left && accept("||")) {
                    if (!and_expr()) {
                        return std::nullopt;
                    }
                    left = of(Kind::Boolean);
                }
                return left;
            }

            std::optional<Term> and_expr() {
                auto left = comparison();
                while (left && accept("&&")) {
                    if (!comparison()) {
                        return std::nullopt;
                    }
                    left = of(Kind::Boolean);
                }
                return left;
            }

            [[nodiscard]] bool at_comparison() const { return is_op("==") || is_op("!=") || is_op("<") || is_op("<=") || is_op(">") || is_op(">="); }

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
                if (unlike(*left, *right)) {
                    warn(op, "\"" + op.text + "\" compares " + describe(left->dims) + " with " + describe(right->dims));
                }
                return of(Kind::Boolean);
            }

            /// Two numbers whose units are of different dimensions.
            static bool unlike(const Term& a, const Term& b) {
                return a.kind == Kind::Number && b.kind == Kind::Number && a.dims_known && b.dims_known && !(a.dims == b.dims) && !a.dims.none() &&
                       !b.dims.none();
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

            Term add(const Token& op, const Term& a, const Term& b) {
                if (a.kind != Kind::Number || b.kind != Kind::Number) {
                    return of(Kind::Unknown);
                }
                Term out = of(Kind::Number);
                out.dims = a.dims;
                out.dims_known = a.dims_known && b.dims_known;
                if (unlike(a, b)) {
                    mixes_dimensions_ = true;
                    warn(op, "\"" + op.text + "\" combines " + describe(a.dims) + " with " + describe(b.dims));
                    out.dims_known = false;
                    return out;
                }
                if (out.dims_known && !(a.dims == b.dims)) {
                    // A bare number next to a quantity: the evaluator infers a unit.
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
                        left = of(Kind::Unknown);
                        continue;
                    }
                    const bool times = op.text == "*";
                    Term out = of(Kind::Number);
                    out.dims = left->dims.plus(right->dims, times ? 1 : -1);
                    out.dims_known = left->dims_known && right->dims_known;
                    if (left->value && right->value) {
                        out.value = times ? *left->value * *right->value : *left->value / *right->value;
                        if (!std::isfinite(*out.value)) {
                            warn(op, "the value is not finite (division by zero?)");
                            out.value.reset();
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
                    return of(Kind::Boolean);
                }
                if (is_op("+") || is_op("-")) {
                    const bool negate = next().text == "-";
                    auto term = unary();
                    if (!term) {
                        return std::nullopt;
                    }
                    if (term->kind != Kind::Number) {
                        return of(Kind::Unknown);
                    }
                    if (negate && term->value) {
                        term->value = -*term->value;
                    }
                    if (negate) {
                        term->lone_number = false;  // unary minus adds a synthetic operand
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
                        Term out = of(Kind::Number);
                        out.value = number;
                        out.lone_number = true;
                        if (peek().kind == Tok::Ident) {
                            if (const Unit* unit = find_unit(peek().text)) {
                                next();
                                uses_units_ = true;
                                uses_time_units_ = uses_time_units_ || unit->dimension == custom_rules::Dimension::Time;
                                out.dims = dims_of(unit->dimension);
                                out.value = number * unit->scale;
                                out.lone_number = false;
                            } else if (!peek().spaced) {
                                fail(peek(), "unknown unit \"" + peek().text + "\" (expected mm, mil, in, deg, fs or ps)");
                                return std::nullopt;
                            }
                        }
                        return out;
                    }
                    case Tok::String: {
                        next();
                        info_.has_text_variables = info_.has_text_variables || has_text_variable(t.text);
                        // A ${Class:name} selector has its meaning only in a
                        // footprint-selector argument; elsewhere it is literal text.
                        return of(Kind::String);
                    }
                    case Tok::Ident: {
                        const bool is_null = lower(t.text) == "null";
                        if (!reference()) {
                            return std::nullopt;
                        }
                        return of(is_null ? Kind::Null : Kind::Unknown);
                    }
                    case Tok::Op:
                        if (accept("(")) {
                            auto inner = or_expr();
                            if (!inner || !expect(")")) {
                                return std::nullopt;
                            }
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

            /// The function name must be registered.  Its arguments are not checked
            /// statically by KiCad, so mismatches are only warnings.
            bool call(const Token& member) {
                const std::string name = lower(member.text);
                const auto& table = functions();
                const auto it = std::ranges::find(table, std::string_view(name), &Function::name);
                if (it == table.end()) {
                    fail(member, "unknown function \"" + member.text + "\"");
                    return false;
                }
                if (!it->current.empty()) {
                    warn(member, member.text + "() is a deprecated spelling of " + std::string(it->current) + "()");
                }
                std::vector<std::pair<Token, Term>> args;
                if (!accept(")")) {
                    do {
                        const Token at = peek();
                        auto arg = or_expr();
                        if (!arg) {
                            return false;
                        }
                        args.emplace_back(at, *arg);
                    } while (accept(","));
                    if (!expect(")")) {
                        return false;
                    }
                }
                if (args.size() != it->arguments.size()) {
                    warn(member, member.text + "() takes " + std::to_string(it->arguments.size()) + " argument(s), found " + std::to_string(args.size()));
                }
                for (std::size_t i = 0; i < args.size() && i < it->arguments.size(); ++i) {
                    const auto& [at, arg] = args[i];
                    if (arg.kind == Kind::Number || arg.kind == Kind::Boolean || arg.kind == Kind::Null) {
                        warn(at, member.text + "() expects a name, found " +
                                     (arg.kind == Kind::Number    ? std::string("a number")
                                      : arg.kind == Kind::Boolean ? std::string("a Boolean")
                                                                  : std::string("null")));
                    }
                }
                return true;
            }

            std::vector<Token> tokens_;
            std::size_t pos_ = 0;
            std::optional<Error> error_;
            custom_rules::ExpressionInfo info_;
            bool uses_units_ = false;
            bool uses_time_units_ = false;
            bool infers_units_ = false;
            bool mixes_dimensions_ = false;
        };

    }  // namespace

    Result<custom_rules::ExpressionInfo> custom_rules::check_expression(std::string_view expression) {
        auto tokens = tokenize(expression);
        if (!tokens) {
            return std::unexpected(tokens.error());
        }
        Parser parser(std::move(*tokens));
        if (parser.empty()) {
            return custom_rules::ExpressionInfo{};  // blank: unconditional
        }
        if (!parser.run()) {
            return std::unexpected(*parser.error());
        }
        return std::move(parser.info());
    }

    Result<custom_rules::ValueInfo> custom_rules::analyze_value(std::string_view expression) {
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
        custom_rules::ValueInfo out;
        out.numeric = term->kind == Term::Kind::Number;
        out.uses_units = parser.uses_units();
        out.uses_time_units = parser.uses_time_units();
        out.infers_units = parser.infers_units();
        out.mixes_dimensions = parser.mixes_dimensions();
        out.has_text_variables = parser.info().has_text_variables;
        out.warnings = std::move(parser.info().warnings);
        if (out.numeric) {
            out.lone_number = term->lone_number;
            if (term->dims_known) {
                out.dimension = dimension_of(term->dims);
                if (!out.dimension) {
                    out.warnings.push_back("the value is " + describe(term->dims));
                }
            }
            if (out.dimension) {
                out.value = term->value;
            }
        }
        return out;
    }

    Result<custom_rules::ValueInfo> custom_rules::check_value(custom_rules::ConstraintType type, std::string_view expression) {
        auto info = custom_rules::analyze_value(expression);
        if (!info) {
            return info;
        }
        const auto kind = custom_rules::quantity_kind(type);
        const auto reject = [](const std::string& detail) -> Result<custom_rules::ValueInfo> {
            return std::unexpected(Error{ErrorCode::InvalidValue, detail});
        };
        if (kind == custom_rules::QuantityKind::Unitless) {
            if (info->uses_units) {
                return reject(std::string(to_string(type)) + " is unitless; its values cannot use units");
            }
            return info;
        }
        if (info->uses_time_units && kind != custom_rules::QuantityKind::LengthOrTime) {
            return reject("time units (fs, ps) are accepted only by length, net_chain_length, stub_length and skew");
        }
        if (info->lone_number) {
            return reject("missing units (a lone number needs a unit such as mm" +
                          std::string(kind == custom_rules::QuantityKind::LengthOrTime ? " or ps)" : ")"));
        }
        return info;
    }

    std::vector<std::string> custom_rules::value_diagnostics(custom_rules::ConstraintType type, const custom_rules::ValueInfo& info) {
        std::vector<std::string> out = info.warnings;
        const auto kind = custom_rules::quantity_kind(type);
        if (!info.numeric) {
            out.emplace_back("the value is not a number (a string, comparison, Boolean, property, function or null)");
            return out;
        }
        if (info.mixes_dimensions) {
            return out;  // already explained
        }
        if (info.infers_units) {
            out.emplace_back("a bare number is combined with a quantity that has units; its unit is inferred");
        }
        if (!info.dimension) {
            return out;
        }
        const custom_rules::Dimension d = *info.dimension;
        const bool length = kind == custom_rules::QuantityKind::Length || kind == custom_rules::QuantityKind::LengthOrTime;
        if (kind != custom_rules::QuantityKind::Unitless && d == custom_rules::Dimension::None) {
            out.emplace_back("the value has no unit; give every dimensional operand an explicit unit");
        } else if (length && d != custom_rules::Dimension::Length &&
                   !(kind == custom_rules::QuantityKind::LengthOrTime && d == custom_rules::Dimension::Time)) {
            out.push_back("the value is " + std::string(dimension_name(d)) + ", but " + std::string(to_string(type)) + " is " +
                          (kind == custom_rules::QuantityKind::LengthOrTime ? "a length or a time" : "a length"));
        }
        return out;
    }

}  // namespace kicad
