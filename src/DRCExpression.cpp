/// @file
/// Validation of design-rule expressions: the condition/assertion language
/// and constraint value expressions, which use the same numeric expression
/// language.
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Evaluation.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"

namespace qicad {

    namespace {

        // --- tokens --------------------------------------------------------------------

        /// What a Token is.
        enum class Tok {
            End,
            Number,
            Ident,
            String,
            Op
        };

        /// A word, number or sign of an expression.
        struct Token {
            Tok kind = Tok::End;
            std::string text;
            std::size_t column = 0;  ///< 1-based, within the expression.
            bool spaced = false;     ///< Whitespace precedes the token.
        };

        Error expressionError(std::size_t column, std::string detail) {
            return Error{ErrorCode::InvalidValue, "column " + std::to_string(column) + ": " + std::move(detail)};
        }

        bool isSpace(char ch) noexcept {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
        }

        bool isDigit(char ch) noexcept {
            return ch >= '0' && ch <= '9';
        }

        bool isIdentStart(char ch) noexcept {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        }

        bool isIdentChar(char ch) noexcept {
            return isIdentStart(ch) || isDigit(ch);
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
        bool hasTextVariable(std::string_view text) {
            for (auto open = text.find("${"); open != std::string_view::npos; open = text.find("${", open + 2)) {
                if (text.find('}', open + 2) != std::string_view::npos && !text.substr(open).starts_with("${Class:")) {
                    return true;
                }
            }
            return false;
        }

        Result<std::vector<Token>> tokenize(std::string_view text) {
            static constexpr std::array<std::string_view, 6> twoChar = {"&&", "||", "==", "!=", "<=", ">="};
            static constexpr std::string_view oneChar = "!+-*/<>().,";
            std::vector<Token> out;
            std::size_t i = 0;
            bool spaced = false;
            while (true) {
                while (i < text.size() && isSpace(text[i])) {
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
                if (isDigit(ch)) {
                    // Decimal and digit-leading: DIGITS [. DIGITS]; no exponent.
                    const std::size_t start = i;
                    while (i < text.size() && isDigit(text[i])) {
                        ++i;
                    }
                    if (i < text.size() && text[i] == '.') {
                        ++i;
                        while (i < text.size() && isDigit(text[i])) {
                            ++i;
                        }
                    }
                    t.kind = Tok::Number;
                    t.text = std::string(text.substr(start, i - start));
                } else if (ch == '.' && i + 1 < text.size() && isDigit(text[i + 1])) {
                    return std::unexpected(expressionError(t.column, "a number must begin with a digit (write 0.5, not .5)"));
                } else if (isIdentStart(ch)) {
                    const std::size_t start = i;
                    while (i < text.size() && isIdentChar(text[i])) {
                        ++i;
                    }
                    t.kind = Tok::Ident;
                    t.text = std::string(text.substr(start, i - start));
                } else if (ch == '\'') {
                    // No escapes: a string ends at the next single quote.
                    const std::size_t close = text.find('\'', i + 1);
                    if (close == std::string_view::npos) {
                        return std::unexpected(expressionError(t.column, "unterminated string"));
                    }
                    t.kind = Tok::String;
                    t.text = std::string(text.substr(i + 1, close - i - 1));
                    i = close + 1;
                } else if (ch == '$') {
                    // Text variables are expanded before parsing; the lexer has no `$`.
                    return std::unexpected(expressionError(t.column, text.substr(i).starts_with("${Class:")
                                                                         ? "unexpected \"$\": a ${Class:name} selector belongs inside a quoted argument of "
                                                                           "memberOfFootprint or a courtyard function"
                                                                         : "unexpected \"$\" (an unexpanded text variable?)"));
                } else {
                    t.kind = Tok::Op;
                    const std::string_view rest = text.substr(i);
                    for (const auto op : twoChar) {
                        if (rest.starts_with(op)) {
                            t.text = std::string(op);
                            break;
                        }
                    }
                    if (t.text.empty() && oneChar.find(ch) != std::string_view::npos) {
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
                        return std::unexpected(expressionError(t.column, detail));
                    }
                    i += t.text.size();
                }
                out.push_back(std::move(t));
            }
        }

        // --- units and types -----------------------------------------------------------

        /// A unit a number may be written in.
        struct Unit {
            std::string_view name;
            customRules::Dimension dimension;
            double scale;  ///< To mm, ps or degrees.
        };

        constexpr std::array<Unit, 6> units = {{
            {"mm", customRules::Dimension::Length, 1.0},
            {"mil", customRules::Dimension::Length, 0.0254},
            {"in", customRules::Dimension::Length, 25.4},
            {"deg", customRules::Dimension::Angle, 1.0},
            {"ps", customRules::Dimension::Time, 1.0},
            {"fs", customRules::Dimension::Time, 0.001},
        }};

        const Unit* findUnit(std::string_view name) {
            const auto it = std::ranges::find(units, name, &Unit::name);
            return it == units.end() ? nullptr : &*it;
        }

        std::string_view dimensionName(customRules::Dimension d) {
            switch (d) {
                case customRules::Dimension::None:
                    return "a plain number";
                case customRules::Dimension::Length:
                    return "a length";
                case customRules::Dimension::Time:
                    return "a time";
                case customRules::Dimension::Angle:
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

        Dims dimsOf(customRules::Dimension d) {
            switch (d) {
                case customRules::Dimension::Length:
                    return Dims{1, 0, 0};
                case customRules::Dimension::Time:
                    return Dims{0, 1, 0};
                case customRules::Dimension::Angle:
                    return Dims{0, 0, 1};
                case customRules::Dimension::None:
                    break;
            }
            return Dims{};
        }

        std::optional<customRules::Dimension> dimensionOf(const Dims& d) {
            for (const auto dimension :
                 {customRules::Dimension::None, customRules::Dimension::Length, customRules::Dimension::Time, customRules::Dimension::Angle}) {
                if (dimsOf(dimension) == d) {
                    return dimension;
                }
            }
            return std::nullopt;
        }

        std::string describe(const Dims& d) {
            if (const auto dimension = dimensionOf(d)) {
                return std::string(dimensionName(*dimension));
            }
            return "a quantity of length^" + std::to_string(d.length) + " time^" + std::to_string(d.time) + " angle^" + std::to_string(d.angle);
        }

        /// The static type of a subexpression.
        struct Term {
            /// What the term gives.
            enum class Kind {
                Number,
                String,
                Boolean,
                Null,
                Unknown
            } kind = Kind::Unknown;
            Dims dims;
            bool dimsKnown = true;        ///< False after unlike dimensions were combined.
            std::optional<double> value;  ///< Numbers whose value is known.
            bool loneNumber = false;      ///< One unscaled literal (parentheses and unary plus aside).
        };

        // --- the parser ----------------------------------------------------------------

        /// What an argument names.
        enum class Argument {
            Name,
            Footprint,
            Path,
            Pad
        };

        /// A function expressions may call, and what it takes.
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

        /// Parses an expression to check it: its names, its types and its units.
        class Parser {
        public:
            explicit Parser(std::vector<Token> tokens) : _tokens(std::move(tokens)) {}

            /// Parses the whole expression; std::nullopt after an error.
            std::optional<Term> run() {
                auto term = orExpr();
                if (term && peek().kind != Tok::End) {
                    fail(peek(), "unexpected " + describe(peek()));
                    return std::nullopt;
                }
                return term;
            }

            [[nodiscard]] bool empty() const { return _tokens.front().kind == Tok::End; }

            [[nodiscard]] const std::optional<Error>& error() const { return _error; }

            [[nodiscard]] customRules::ExpressionInfo& info() { return _info; }

            [[nodiscard]] bool usesUnits() const { return _usesUnits; }

            [[nodiscard]] bool usesTimeUnits() const { return _usesTimeUnits; }

            [[nodiscard]] bool infersUnits() const { return _infersUnits; }

            [[nodiscard]] bool mixesDimensions() const { return _mixesDimensions; }

        private:
            using Kind = Term::Kind;

            [[nodiscard]] const Token& peek(std::size_t ahead = 0) const { return _tokens[std::min(_position + ahead, _tokens.size() - 1)]; }

            const Token& next() {
                const Token& t = _tokens[_position];
                if (_position + 1 < _tokens.size()) {
                    ++_position;
                }
                return t;
            }

            [[nodiscard]] bool isOp(std::string_view op) const { return peek().kind == Tok::Op && peek().text == op; }

            bool accept(std::string_view op) {
                if (isOp(op)) {
                    next();
                    return true;
                }
                return false;
            }

            void fail(const Token& at, std::string detail) {
                if (!_error) {
                    _error = expressionError(at.column, std::move(detail));
                }
            }

            void warn(const Token& at, const std::string& detail) { _info.warnings.push_back("column " + std::to_string(at.column) + ": " + detail); }

            bool expect(std::string_view op) {
                if (accept(op)) {
                    return true;
                }
                fail(peek(), "expected \"" + std::string(op) + "\", found " + describe(peek()));
                return false;
            }

            static Term of(Kind kind) { return Term{kind, {}, true, std::nullopt, false}; }

            std::optional<Term> orExpr() {
                auto left = andExpr();
                while (left && accept("||")) {
                    if (!andExpr()) {
                        return std::nullopt;
                    }
                    left = of(Kind::Boolean);
                }
                return left;
            }

            std::optional<Term> andExpr() {
                auto left = comparison();
                while (left && accept("&&")) {
                    if (!comparison()) {
                        return std::nullopt;
                    }
                    left = of(Kind::Boolean);
                }
                return left;
            }

            [[nodiscard]] bool atComparison() const { return isOp("==") || isOp("!=") || isOp("<") || isOp("<=") || isOp(">") || isOp(">="); }

            /// Comparisons do not associate: `a < b < c` is invalid.
            std::optional<Term> comparison() {
                auto left = additive();
                if (!left || !atComparison()) {
                    return left;
                }
                const Token op = next();
                auto right = additive();
                if (!right) {
                    return std::nullopt;
                }
                if (atComparison()) {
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
                return a.kind == Kind::Number && b.kind == Kind::Number && a.dimsKnown && b.dimsKnown && !(a.dims == b.dims) && !a.dims.none() &&
                       !b.dims.none();
            }

            std::optional<Term> additive() {
                auto left = multiplicative();
                while (left && (isOp("+") || isOp("-"))) {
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
                out.dimsKnown = a.dimsKnown && b.dimsKnown;
                if (unlike(a, b)) {
                    _mixesDimensions = true;
                    warn(op, "\"" + op.text + "\" combines " + describe(a.dims) + " with " + describe(b.dims));
                    out.dimsKnown = false;
                    return out;
                }
                if (out.dimsKnown && !(a.dims == b.dims)) {
                    // A bare number next to a quantity: the evaluator infers a unit.
                    _infersUnits = true;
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
                while (left && (isOp("*") || isOp("/"))) {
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
                    out.dimsKnown = left->dimsKnown && right->dimsKnown;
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
                if (isOp("+") || isOp("-")) {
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
                        term->loneNumber = false;  // unary minus adds a synthetic operand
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
                        out.loneNumber = true;
                        if (peek().kind == Tok::Ident) {
                            if (const Unit* unit = findUnit(peek().text)) {
                                next();
                                _usesUnits = true;
                                _usesTimeUnits = _usesTimeUnits || unit->dimension == customRules::Dimension::Time;
                                out.dims = dimsOf(unit->dimension);
                                out.value = number * unit->scale;
                                out.loneNumber = false;
                            } else if (!peek().spaced) {
                                fail(peek(), "unknown unit \"" + peek().text + "\" (expected mm, mil, in, deg, fs or ps)");
                                return std::nullopt;
                            }
                        }
                        return out;
                    }
                    case Tok::String: {
                        next();
                        _info.hasTextVariables = _info.hasTextVariables || hasTextVariable(t.text);
                        // A ${Class:name} selector has its meaning only in a
                        // footprint-selector argument; elsewhere it is literal text.
                        return of(Kind::String);
                    }
                    case Tok::Ident: {
                        const bool isNull = lower(t.text) == "null";
                        if (!reference()) {
                            return std::nullopt;
                        }
                        return of(isNull ? Kind::Null : Kind::Unknown);
                    }
                    case Tok::Op:
                        if (accept("(")) {
                            auto inner = orExpr();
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
                _info.refersToB = _info.refersToB || name == "b";
                _info.refersToAb = _info.refersToAb || name == "ab";
                if (!accept(".")) {
                    return true;
                }
                if (peek().kind != Tok::Ident) {
                    fail(peek(), "expected a property or function name, found " + describe(peek()));
                    return false;
                }
                Token member = next();
                if (name == "l") {
                    if (lower(member.text) != "layer" || isOp("(") || isOp(".")) {
                        fail(member, "the layer under test is L or L.Layer");
                        return false;
                    }
                    return true;
                }
                if (lower(member.text) == "parent" && isOp(".")) {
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
                if (isOp(".")) {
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
                        auto arg = orExpr();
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

            std::vector<Token> _tokens;
            std::size_t _position = 0;
            std::optional<Error> _error;
            customRules::ExpressionInfo _info;
            bool _usesUnits = false;
            bool _usesTimeUnits = false;
            bool _infersUnits = false;
            bool _mixesDimensions = false;
        };

        // --- compiling and evaluating ---------------------------------------------------

        using Value = customRules::Value;

    }  // namespace

    /// A compiled subexpression.
    struct customRules::Condition::Node {
        /// What a node does with its children.
        enum class Op {
            Constant,
            Layer,     ///< `L`, `L.Layer`
            Object,    ///< `A`, `B`, `AB` without a member: undefined
            Property,  ///< OBJECT.name
            Call,      ///< OBJECT.name(children...)
            Not,
            Negate,
            And,
            Or,
            Add,
            Subtract,
            Multiply,
            Divide,
            Equal,
            NotEqual,
            Less,
            LessOrEqual,
            Greater,
            GreaterOrEqual,
        };

        /// The item a name is asked of.
        enum class Object {
            A,
            B,
            AB
        };

        Op op = Op::Constant;
        Value constant;
        Object object = Object::A;
        bool parent = false;
        std::string name;  ///< Lower case; a function's current spelling.
        std::vector<Node> children;
    };

    namespace {

        using Node = customRules::Condition::Node;

        /// Builds the tree of an expression checkExpression() accepted.
        class Compiler {
        public:
            explicit Compiler(std::vector<Token> tokens) : _tokens(std::move(tokens)) {}

            Node run() { return orExpr(); }

            [[nodiscard]] bool refersToB() const { return _refersToB; }

            [[nodiscard]] std::vector<std::string>& calledFunctions() { return _functions; }

            [[nodiscard]] std::vector<std::string>& usedProperties() { return _properties; }

            [[nodiscard]] std::vector<std::string>& calledSpellings() { return _spellings; }

        private:
            using Op = Node::Op;

            [[nodiscard]] const Token& peek() const { return _tokens[std::min(_position, _tokens.size() - 1)]; }

            const Token& next() {
                const Token& t = peek();
                if (_position + 1 < _tokens.size()) {
                    ++_position;
                }
                return t;
            }

            bool accept(std::string_view op) {
                if (peek().kind == Tok::Op && peek().text == op) {
                    next();
                    return true;
                }
                return false;
            }

            static Node binary(Op op, Node left, Node right) {
                Node out;
                out.op = op;
                out.children.push_back(std::move(left));
                out.children.push_back(std::move(right));
                return out;
            }

            Node orExpr() {
                Node left = andExpr();
                while (accept("||")) {
                    left = binary(Op::Or, std::move(left), andExpr());
                }
                return left;
            }

            Node andExpr() {
                Node left = comparison();
                while (accept("&&")) {
                    left = binary(Op::And, std::move(left), comparison());
                }
                return left;
            }

            Node comparison() {
                Node left = additive();
                static constexpr std::array<std::pair<std::string_view, Op>, 6> ops = {{
                    {"==", Op::Equal},
                    {"!=", Op::NotEqual},
                    {"<", Op::Less},
                    {"<=", Op::LessOrEqual},
                    {">", Op::Greater},
                    {">=", Op::GreaterOrEqual},
                }};
                for (const auto& [text, op] : ops) {
                    if (accept(text)) {
                        return binary(op, std::move(left), additive());
                    }
                }
                return left;
            }

            Node additive() {
                Node left = multiplicative();
                while (true) {
                    if (accept("+")) {
                        left = binary(Op::Add, std::move(left), multiplicative());
                    } else if (accept("-")) {
                        left = binary(Op::Subtract, std::move(left), multiplicative());
                    } else {
                        return left;
                    }
                }
            }

            Node multiplicative() {
                Node left = unary();
                while (true) {
                    if (accept("*")) {
                        left = binary(Op::Multiply, std::move(left), unary());
                    } else if (accept("/")) {
                        left = binary(Op::Divide, std::move(left), unary());
                    } else {
                        return left;
                    }
                }
            }

            Node unary() {
                const auto wrap = [](Op op, Node inner) {
                    Node out;
                    out.op = op;
                    out.children.push_back(std::move(inner));
                    return out;
                };
                if (accept("!")) {
                    return wrap(Op::Not, unary());
                }
                if (accept("-")) {
                    return wrap(Op::Negate, unary());
                }
                if (accept("+")) {
                    return unary();
                }
                return primary();
            }

            Node primary() {
                const Token t = next();
                Node out;
                switch (t.kind) {
                    case Tok::Number: {
                        double number = 0.0;
                        std::from_chars(t.text.data(), t.text.data() + t.text.size(), number);
                        if (peek().kind == Tok::Ident) {
                            if (const Unit* unit = findUnit(peek().text)) {
                                next();
                                // Lengths evaluate in nanometres, the unit of a bare number.
                                number *= unit->dimension == customRules::Dimension::Length ? unit->scale * 1e6 : unit->scale;
                            }
                        }
                        out.constant = Value::of(number);
                        return out;
                    }
                    case Tok::String:
                        out.constant = Value::of(t.text);
                        return out;
                    case Tok::Op:  // "(": the checker allows nothing else here
                    {
                        Node inner = orExpr();
                        accept(")");
                        return inner;
                    }
                    case Tok::Ident:
                        return reference(t);
                    case Tok::End:
                        break;
                }
                return out;
            }

            Node reference(const Token& objectToken) {
                const std::string object = lower(objectToken.text);
                Node out;
                if (object == "null") {
                    out.constant = Value::null();
                    return out;
                }
                if (object == "l") {
                    if (accept(".")) {
                        next();  // Layer
                    }
                    out.op = Op::Layer;
                    return out;
                }
                out.object = object == "a" ? Node::Object::A : object == "b" ? Node::Object::B : Node::Object::AB;
                _refersToB = _refersToB || out.object == Node::Object::B;
                if (!accept(".")) {
                    out.op = Op::Object;
                    return out;
                }
                std::string member = lower(next().text);
                if (member == "parent" && accept(".")) {
                    out.parent = true;
                    member = lower(next().text);
                }
                if (!accept("(")) {
                    out.op = Op::Property;
                    out.name = std::move(member);
                    const std::string used = (out.parent ? "parent." : "") + out.name;
                    if (std::ranges::find(_properties, used) == _properties.end()) {
                        _properties.push_back(used);
                    }
                    return out;
                }
                out.op = Op::Call;
                if (std::ranges::find(_spellings, member) == _spellings.end()) {
                    _spellings.push_back(member);
                }
                const auto& table = functions();
                const auto it = std::ranges::find(table, std::string_view(member), &Function::name);
                out.name = it != table.end() && !it->current.empty() ? lower(it->current) : std::move(member);
                if (std::ranges::find(_functions, out.name) == _functions.end()) {
                    _functions.push_back(out.name);
                }
                if (!accept(")")) {
                    do {
                        out.children.push_back(orExpr());
                    } while (accept(","));
                    accept(")");
                }
                return out;
            }

            std::vector<Token> _tokens;
            std::size_t _position = 0;
            bool _refersToB = false;
            std::vector<std::string> _functions;
            std::vector<std::string> _properties;
            std::vector<std::string> _spellings;
        };

        /// The number a value reads as: a number, or a string that is wholly a
        /// decimal number.
        std::optional<double> numeric(const Value& v) {
            if (v.kind == Value::Kind::Number) {
                return v.number;
            }
            if (v.kind != Value::Kind::String) {
                return std::nullopt;
            }
            std::string_view text = v.text;
            while (!text.empty() && isSpace(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && isSpace(text.back())) {
                text.remove_suffix(1);
            }
            if (text.starts_with('+')) {
                text.remove_prefix(1);
            }
            double number = 0.0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), number, std::chars_format::fixed);
            if (text.empty() || r.ec != std::errc{} || r.ptr != text.data() + text.size() || !std::isfinite(number)) {
                return std::nullopt;
            }
            return number;
        }

        /// The number a value coerces to: numeric() of it, else zero.
        double coerced(const Value& v) {
            return numeric(v).value_or(0.0);
        }

        bool truth(const Value& v) {
            const auto n = v.kind == Value::Kind::Number ? std::optional(v.number) : std::nullopt;
            return n && *n != 0.0;
        }

        /// Works out an expression for two items on a layer.
        struct Evaluator {
            const customRules::Subject& a;
            const customRules::Subject* b;
            std::string_view layer;

            [[nodiscard]] const customRules::Subject* subject(const Node& node) const {
                const customRules::Subject* s = node.object == Node::Object::A ? &a : node.object == Node::Object::B ? b : nullptr;
                return s && node.parent ? s->parent() : s;
            }

            [[nodiscard]] const customRules::Subject* other(const Node& node) const { return node.object == Node::Object::A ? b : &a; }

            /// `quotedRight` says the right operand is a quoted string: the
            /// equality matches it as a pattern, its `*` and `?` against the
            /// whole string, ignoring case.
            Value compare(Node::Op op, const Value& l, const Value& r, bool quotedRight) const {
                using Op = Node::Op;
                const bool equality = op == Op::Equal || op == Op::NotEqual;
                if (equality) {
                    if (l.kind == Value::Kind::Undefined || r.kind == Value::Kind::Undefined) {
                        return Value::of(false);
                    }
                    if (l.kind == Value::Kind::Null || r.kind == Value::Kind::Null) {
                        return Value::of((l.kind == r.kind) == (op == Op::Equal));
                    }
                    if (l.kind == Value::Kind::String && r.kind == Value::Kind::String) {
                        // Text of several parts equals one of them too, as a wildcard where the
                        // other has one.
                        const auto equals = [](const Value& whole, const std::string& other) {
                            const std::string wanted = lower(other);
                            if (lower(whole.text) == wanted) {
                                return true;
                            }
                            const bool wild = wanted.find_first_of("*?") != std::string::npos;
                            return std::ranges::any_of(whole.parts, [&](const std::string& part) {
                                return wild ? customRules::wildcardMatch(wanted, lower(part)) : lower(part) == wanted;
                            });
                        };
                        const bool same = !l.parts.empty()   ? equals(l, r.text)
                                          : !r.parts.empty() ? equals(r, l.text)
                                          : quotedRight      ? customRules::wildcardMatch(lower(r.text), lower(l.text))
                                                             : lower(l.text) == lower(r.text);
                        return Value::of(same == (op == Op::Equal));
                    }
                    const auto x = numeric(l);
                    const auto y = numeric(r);
                    if (!x || !y) {
                        return Value::of(op == Op::NotEqual);
                    }
                    return Value::of((*x == *y) == (op == Op::Equal));
                }
                const double x = coerced(l);
                const double y = coerced(r);
                switch (op) {
                    case Op::Less:
                        return Value::of(x < y);
                    case Op::LessOrEqual:
                        return Value::of(x <= y);
                    case Op::Greater:
                        return Value::of(x > y);
                    default:
                        return Value::of(x >= y);
                }
            }

            Value arithmetic(Node::Op op, const Value& l, const Value& r) const {
                using Op = Node::Op;
                const double x = coerced(l);
                const double y = coerced(r);
                const double out = op == Op::Add ? x + y : op == Op::Subtract ? x - y : op == Op::Multiply ? x * y : x / y;
                return std::isfinite(out) ? Value::of(out) : Value::undefined();
            }

            Value operator()(const Node& node) const {
                using Op = Node::Op;
                switch (node.op) {
                    case Op::Constant:
                        return node.constant;
                    case Op::Layer:
                        return Value::of(std::string(layer));
                    case Op::Object:
                        return Value::undefined();
                    case Op::Property: {
                        const auto* s = subject(node);
                        return s && node.object != Node::Object::AB ? s->property(node.name, layer) : Value::undefined();
                    }
                    case Op::Call: {
                        // *`AB` is the pair as a whole, of which only isCoupledDiffPair() is asked: of
                        // A, with B as the other item.
                        const bool pair = node.object == Node::Object::AB;
                        const auto* s = pair ? (node.parent || node.name != "iscoupleddiffpair" ? nullptr : &a) : subject(node);
                        if (!s) {
                            return Value::undefined();
                        }
                        std::vector<Value> arguments;
                        arguments.reserve(node.children.size());
                        for (const auto& child : node.children) {
                            arguments.push_back((*this)(child));
                        }
                        return s->call(node.name, arguments, layer, pair ? b : other(node));
                    }
                    case Op::Not: {
                        return Value::of(!truth((*this)(node.children[0])));
                    }
                    case Op::Negate:
                        return Value::of(-coerced((*this)(node.children[0])));
                    case Op::And:
                        return Value::of(truth((*this)(node.children[0])) && truth((*this)(node.children[1])));
                    case Op::Or:
                        return Value::of(truth((*this)(node.children[0])) || truth((*this)(node.children[1])));
                    case Op::Add:
                    case Op::Subtract:
                    case Op::Multiply:
                    case Op::Divide:
                        return arithmetic(node.op, (*this)(node.children[0]), (*this)(node.children[1]));
                    default:
                        // The right operand, when a quoted string, is a pattern.
                        return compare(node.op, (*this)(node.children[0]), (*this)(node.children[1]),
                                       node.children[1].op == Node::Op::Constant && node.children[1].constant.kind == Value::Kind::String);
                }
            }
        };

    }  // namespace

    Result<customRules::ExpressionInfo> customRules::checkExpression(std::string_view expression) {
        auto tokens = tokenize(expression);
        if (!tokens) {
            return std::unexpected(tokens.error());
        }
        Parser parser(std::move(*tokens));
        if (parser.empty()) {
            return customRules::ExpressionInfo{};  // blank: unconditional
        }
        if (!parser.run()) {
            return std::unexpected(*parser.error());
        }
        return std::move(parser.info());
    }

    Result<customRules::ValueInfo> customRules::analyzeValue(std::string_view expression) {
        auto tokens = tokenize(expression);
        if (!tokens) {
            return std::unexpected(tokens.error());
        }
        Parser parser(std::move(*tokens));
        if (parser.empty()) {
            return std::unexpected(expressionError(1, "the value is empty"));
        }
        const auto term = parser.run();
        if (!term) {
            return std::unexpected(*parser.error());
        }
        customRules::ValueInfo out;
        out.numeric = term->kind == Term::Kind::Number;
        out.usesUnits = parser.usesUnits();
        out.usesTimeUnits = parser.usesTimeUnits();
        out.infersUnits = parser.infersUnits();
        out.mixesDimensions = parser.mixesDimensions();
        out.hasTextVariables = parser.info().hasTextVariables;
        out.warnings = std::move(parser.info().warnings);
        if (out.numeric) {
            out.loneNumber = term->loneNumber;
            if (term->dimsKnown) {
                out.dimension = dimensionOf(term->dims);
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

    Result<customRules::ValueInfo> customRules::checkValue(customRules::ConstraintType type, std::string_view expression) {
        auto info = customRules::analyzeValue(expression);
        if (!info) {
            return info;
        }
        const auto kind = customRules::quantityKind(type);
        const auto reject = [](const std::string& detail) -> Result<customRules::ValueInfo> {
            return std::unexpected(Error{ErrorCode::InvalidValue, detail});
        };
        if (kind == customRules::QuantityKind::Unitless) {
            if (info->usesUnits) {
                return reject(std::string(to_string(type)) + " is unitless; its values cannot use units");
            }
            return info;
        }
        if (kind == customRules::QuantityKind::Angle) {
            // Bare numbers are degrees, and so is what `deg` is added to them.
            if (info->usesUnits && info->dimension != customRules::Dimension::Angle) {
                return reject(std::string(to_string(type)) + " is an angle; its values cannot use units other than deg");
            }
            if (!info->value && info->numeric && info->infersUnits && info->dimension == customRules::Dimension::Angle) {
                return reject("write every number of an angle with deg, or none of them");
            }
            return info;
        }
        if (info->usesTimeUnits && kind != customRules::QuantityKind::LengthOrTime) {
            return reject("time units (fs, ps) are accepted only by length, net_chain_length, stub_length and skew");
        }
        if (info->loneNumber) {
            return reject("missing units (a lone number needs a unit such as mm" +
                          std::string(kind == customRules::QuantityKind::LengthOrTime ? " or ps)" : ")"));
        }
        return info;
    }

    std::vector<std::string> customRules::valueDiagnostics(customRules::ConstraintType type, const customRules::ValueInfo& info) {
        std::vector<std::string> out = info.warnings;
        const auto kind = customRules::quantityKind(type);
        if (!info.numeric) {
            out.emplace_back("the value is not a number (a string, comparison, Boolean, property, function or null)");
            return out;
        }
        if (info.mixesDimensions) {
            return out;  // already explained
        }
        if (info.infersUnits) {
            out.emplace_back("a bare number is combined with a quantity that has units; its unit is inferred");
        }
        if (!info.dimension) {
            return out;
        }
        const customRules::Dimension d = *info.dimension;
        const bool length = kind == customRules::QuantityKind::Length || kind == customRules::QuantityKind::LengthOrTime;
        if (kind != customRules::QuantityKind::Unitless && kind != customRules::QuantityKind::Angle && d == customRules::Dimension::None) {
            out.emplace_back("the value has no unit; give every dimensional operand an explicit unit");
        } else if (length && d != customRules::Dimension::Length && !(kind == customRules::QuantityKind::LengthOrTime && d == customRules::Dimension::Time)) {
            out.push_back("the value is " + std::string(dimensionName(d)) + ", but " + std::string(to_string(type)) + " is " +
                          (kind == customRules::QuantityKind::LengthOrTime ? "a length or a time" : "a length"));
        }
        return out;
    }

    namespace {

        using Node = customRules::Condition::Node;

        /// The type restrictions a subexpression's positive `Type ==`
        /// comparisons place on `A` and on `B` when it is true: the literal
        /// values each item is constrained to, or nothing when no comparison
        /// restricts it.
        struct TypeGuards {
            std::optional<std::vector<std::string>> a;
            std::optional<std::vector<std::string>> b;
        };

        /// A conjunction that is true has both sides true: whichever side
        /// restricts an item, that restriction holds.
        TypeGuards mergeAnd(const TypeGuards& held, const TypeGuards& sibling) {
            return {held.a ? held.a : sibling.a, held.b ? held.b : sibling.b};
        }

        /// A disjunction that is true may be true through either side: an item
        /// is restricted only when both sides restrict it.
        TypeGuards mergeOr(const TypeGuards& held, const TypeGuards& sibling) {
            const auto both = [](const std::optional<std::vector<std::string>>& x,
                                 const std::optional<std::vector<std::string>>& y) -> std::optional<std::vector<std::string>> {
                if (!x || !y) {
                    return std::nullopt;
                }
                std::vector<std::string> out = *x;
                out.insert(out.end(), y->begin(), y->end());
                return out;
            };
            return {both(held.a, sibling.a), both(held.b, sibling.b)};
        }

        /// The type restrictions that hold when `node` is true.  A negation's
        /// inner expression being false restricts nothing.
        TypeGuards guardsWhenTrue(const Node& node) {
            if (node.children.size() == 2) {
                if (node.op == Node::Op::And) {
                    return mergeAnd(guardsWhenTrue(node.children[0]), guardsWhenTrue(node.children[1]));
                }
                if (node.op == Node::Op::Or) {
                    return mergeOr(guardsWhenTrue(node.children[0]), guardsWhenTrue(node.children[1]));
                }
                if (node.op == Node::Op::Equal) {
                    // `X.Type == 'value'`, in either operand order, and not
                    // through a parent.
                    const Node& lhs = node.children[0];
                    const Node& rhs = node.children[1];
                    const bool lhsIsType = lhs.op == Node::Op::Property && !lhs.parent && lhs.name == "type" && lhs.object != Node::Object::AB;
                    const bool rhsIsValue = rhs.op == Node::Op::Constant && rhs.constant.kind == customRules::Value::Kind::String;
                    const bool rhsIsType = rhs.op == Node::Op::Property && !rhs.parent && rhs.name == "type" && rhs.object != Node::Object::AB;
                    const bool lhsIsValue = lhs.op == Node::Op::Constant && lhs.constant.kind == customRules::Value::Kind::String;
                    const Node* type = lhsIsType ? &lhs : rhsIsType ? &rhs : nullptr;
                    const Node* value = type == &lhs ? &rhs : &lhs;
                    if (type && ((type == &lhs && rhsIsValue) || (type == &rhs && lhsIsValue))) {
                        TypeGuards out;
                        auto& slot = type->object == Node::Object::A ? out.a : out.b;
                        slot = std::vector<std::string>{value->constant.text};
                        return out;
                    }
                }
            }
            return {};
        }

        /// Visits `node` and everything under it with the type restrictions
        /// that hold where each node's value decides the expression's result:
        /// into a conjunction, the sibling's restrictions hold; a disjunction's
        /// other branch says nothing positive; and a negation restricts
        /// nothing.
        template <class Visit>
        void visitGuarded(const Node& node, const TypeGuards& held, const Visit& visit) {
            visit(node, held);
            if (node.op == Node::Op::And && node.children.size() == 2) {
                visitGuarded(node.children[0], mergeAnd(held, guardsWhenTrue(node.children[1])), visit);
                visitGuarded(node.children[1], mergeAnd(held, guardsWhenTrue(node.children[0])), visit);
                return;
            }
            for (const Node& child : node.children) {
                visitGuarded(child, held, visit);
            }
        }

        using Receiver = customRules::Condition::AreaCall::Receiver;

        Receiver receiverOf(const Node& node) {
            return node.object == Node::Object::A ? Receiver::A : node.object == Node::Object::B ? Receiver::B : Receiver::AB;
        }

        /// The restrictions of `held` on the item `receiver`, if any: a guard
        /// on `A` proves nothing about `B`, and `AB` has none.
        std::vector<std::string> guardsOn(const TypeGuards& held, Receiver receiver) {
            const std::optional<std::vector<std::string>>& guards = receiver == Receiver::B ? held.b : receiver == Receiver::A ? held.a : std::nullopt;
            return guards ? *guards : std::vector<std::string>{};
        }

    }  // namespace

    customRules::Condition::Condition() = default;

    customRules::Condition::Condition(std::shared_ptr<const Node> root, bool refersToB, std::vector<std::string> functions,
                                      std::vector<std::string> spellings, std::vector<std::string> properties)
        : _root(std::move(root))
        , _refersToB(refersToB)
        , _functions(std::move(functions))
        , _spellings(std::move(spellings))
        , _properties(std::move(properties)) {}

    Result<customRules::Condition> customRules::Condition::compile(std::string_view expression) {
        if (auto checked = checkExpression(expression); !checked) {
            return std::unexpected(checked.error());
        }
        auto tokens = tokenize(expression);
        if (tokens->front().kind == Tok::End) {
            return Condition{};
        }
        Compiler compiler(std::move(*tokens));
        auto root = std::make_shared<const Node>(compiler.run());
        return Condition{std::move(root), compiler.refersToB(), std::move(compiler.calledFunctions()), std::move(compiler.calledSpellings()),
                         std::move(compiler.usedProperties())};
    }

    customRules::Value customRules::Condition::evaluate(const Subject& a, const Subject* b, std::string_view layer) const {
        return _root ? Evaluator{a, b, layer}(*_root) : Value::of(true);
    }

    bool customRules::Condition::test(const Subject& a, const Subject* b, std::string_view layer) const {
        return truth(evaluate(a, b, layer));
    }

    bool customRules::Condition::unconditional() const noexcept {
        return !_root;
    }

    bool customRules::Condition::refersToB() const noexcept {
        return _refersToB;
    }

    const std::vector<std::string>& customRules::Condition::functions() const noexcept {
        return _functions;
    }

    const std::vector<std::string>& customRules::Condition::spelledFunctions() const noexcept {
        return _spellings;
    }

    const std::vector<std::string>& customRules::Condition::properties() const noexcept {
        return _properties;
    }

    std::vector<customRules::Condition::AreaCall> customRules::Condition::areaCalls() const {
        std::vector<customRules::Condition::AreaCall> out;
        if (!_root) {
            return out;
        }
        visitGuarded(*_root, {}, [&](const Node& node, const TypeGuards& held) {
            if (node.op != Node::Op::Call || (node.name != "intersectsarea" && node.name != "intersectskeepout")) {
                return;
            }
            AreaCall call;
            call.receiver = receiverOf(node);
            if (node.children.size() == 1 && node.children[0].op == Node::Op::Constant && node.children[0].constant.kind == Value::Kind::String) {
                call.selector = node.children[0].constant.text;
                call.selectorIsLiteral = true;
            }
            call.typeGuards = guardsOn(held, call.receiver);
            out.push_back(std::move(call));
        });
        return out;
    }

    std::vector<customRules::Condition::PropertyRead> customRules::Condition::propertyReads() const {
        std::vector<PropertyRead> out;
        if (!_root) {
            return out;
        }
        visitGuarded(*_root, {}, [&](const Node& node, const TypeGuards& held) {
            if (node.op != Node::Op::Property || node.parent) {
                return;
            }
            const Receiver receiver = receiverOf(node);
            out.push_back(PropertyRead{.name = node.name, .receiver = receiver, .typeGuards = guardsOn(held, receiver)});
        });
        return out;
    }

    bool customRules::wildcardMatch(std::string_view pattern, std::string_view text) {
        // Iterative matching with backtracking to the last `*`.
        std::size_t p = 0;
        std::size_t t = 0;
        std::size_t star = std::string_view::npos;
        std::size_t resume = 0;
        while (t < text.size()) {
            if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                ++p;
                ++t;
            } else if (p < pattern.size() && pattern[p] == '*') {
                star = p++;
                resume = t;
            } else if (star != std::string_view::npos) {
                p = star + 1;
                t = ++resume;
            } else {
                return false;
            }
        }
        while (p < pattern.size() && pattern[p] == '*') {
            ++p;
        }
        return p == pattern.size();
    }

}  // namespace qicad
