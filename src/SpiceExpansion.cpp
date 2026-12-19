/// @file
/// SPICE expressions evaluated, and element lines expanded through the
/// subcircuits they call.  The semantics are ngspice's (its manual, its
/// source and its results), but for those SpiceExpander lists.
#include "Detail/SpiceExpansion.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <numbers>

#include "Detail/Netlist.hpp"

namespace qicad::detail {

    namespace {

        using simulation::Element;
        using simulation::Node;

        bool isDigit(char c) { return c >= '0' && c <= '9'; }
        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
        bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }
        bool startsName(char c) { return isLetter(c) || c == '_'; }
        bool inName(char c) { return startsName(c) || isDigit(c) || c == '.'; }

        std::string_view trimmed(std::string_view text) {
            while (!text.empty() && isSpace(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && isSpace(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        Error invalid(std::string message) { return Error{ErrorCode::InvalidValue, std::move(message)}; }

        std::string joined(const std::vector<std::string>& words, std::size_t from) {
            std::string out;
            for (std::size_t i = from; i < words.size(); ++i) {
                out += (out.empty() ? "" : " ") + words[i];
            }
            return out;
        }

        /// The length of the digits, fraction and exponent at `p`; 0 when no
        /// number starts there.
        std::size_t numberLength(std::string_view text, std::size_t p) {
            std::size_t i = p;
            bool digits = false;
            for (; i < text.size() && isDigit(text[i]); ++i) {
                digits = true;
            }
            if (i < text.size() && text[i] == '.') {
                for (++i; i < text.size() && isDigit(text[i]); ++i) {
                    digits = true;
                }
            }
            if (!digits) {
                return 0;
            }
            if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
                std::size_t j = i + 1;
                if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                    ++j;
                }
                if (j < text.size() && isDigit(text[j])) {
                    while (j < text.size() && isDigit(text[j])) {
                        ++j;
                    }
                    i = j;
                }
            }
            return i - p;
        }

        /// `digits`, a decimal number, scaled by the scale factor `letters`
        /// start with; `mil` is an inch's thousandth when `mils`.
        double scaled(std::string_view digits, std::string_view letters, bool mils) {
            const std::string lowered = asciiLowered(letters.substr(0, 3));
            int power = 0;
            double factor = 1.0;
            if (lowered == "meg") {
                power = 6;
            } else if (mils && lowered == "mil") {
                power = -6;
                factor = 25.4;
            } else if (!lowered.empty()) {
                static constexpr std::pair<char, int> scales[] = {{'t', 12}, {'g', 9},  {'k', 3},   {'m', -3},  {'u', -6},
                                                                  {'n', -9}, {'p', -12}, {'f', -15}, {'a', -18}};
                for (const auto& [letter, exponent] : scales) {
                    if (lowered[0] == letter) {
                        power = exponent;
                    }
                }
            }
            // Read with its exponents as one, so `4.7k` is 4700 exactly.
            std::string text(digits);
            const std::size_t e = text.find_first_of("eE");
            if (e != std::string::npos) {
                power += static_cast<int>(std::clamp(std::strtol(text.c_str() + e + 1, nullptr, 10), -9999L, 9999L));
                text.resize(e);
            }
            return factor * std::strtod((text + "e" + std::to_string(power)).c_str(), nullptr);
        }

        /// The value of `text` when it is one number, perhaps signed, only
        /// letters after it.
        std::optional<double> bareNumber(std::string_view text) {
            const std::size_t sign = !text.empty() && (text[0] == '+' || text[0] == '-') ? 1 : 0;
            const std::size_t length = numberLength(text, sign);
            const std::string_view letters = text.substr(std::min(text.size(), sign + length));
            if (length == 0 || !std::ranges::all_of(letters, isLetter)) {
                return std::nullopt;
            }
            const double out = scaled(text.substr(sign, length), letters, true);
            return text[0] == '-' ? -out : out;
        }

        // --- reading -------------------------------------------------------------

        /// `text` as statements: comments and blank lines left out, `+` lines
        /// joined to those they continue.
        std::vector<std::string> statements(std::string_view text) {
            std::vector<std::string> out;
            std::size_t start = 0;
            while (start < text.size()) {
                const std::size_t end = std::min(text.find('\n', start), text.size());
                std::string_view line = text.substr(start, end - start);
                start = end + 1;
                for (std::size_t i = 0; i < line.size(); ++i) {
                    const bool apart = i == 0 || isSpace(line[i - 1]);
                    if (line[i] == ';' || (apart && (line[i] == '$' || line.substr(i).starts_with("//")))) {
                        line = line.substr(0, i);
                        break;
                    }
                }
                line = trimmed(line);
                if (line.empty() || line[0] == '*') {
                    continue;
                }
                if (line[0] != '+') {
                    out.emplace_back(line);
                } else if (!out.empty()) {
                    out.back() += " " + std::string(line.substr(1));
                }
            }
            return out;
        }

        /// A statement's words, split at white space outside braces, quotes
        /// and parentheses opened within a word, with none around a `=`.
        std::vector<std::string> words(std::string_view statement) {
            std::vector<std::string> out;
            std::string word;
            int depth = 0;
            char quote = 0;
            for (std::size_t i = 0; i < statement.size(); ++i) {
                const char c = statement[i];
                if (quote != 0) {
                    quote = c == quote ? '\0' : quote;
                    word += c;
                    continue;
                }
                if (c == '\'' || c == '"') {
                    quote = c;
                } else if (c == '{' || (c == '(' && (depth > 0 || !word.empty()))) {
                    ++depth;
                } else if ((c == '}' || c == ')') && depth > 0) {
                    --depth;
                }
                if (depth > 0 || !isSpace(c)) {
                    if (c == '=' && depth == 0 && word.empty() && !out.empty()) {
                        word = std::move(out.back());
                        out.pop_back();
                    }
                    word += c;
                    continue;
                }
                // (A `=` still wants its value.)
                if (!word.empty() && word.back() != '=') {
                    out.push_back(std::move(word));
                    word.clear();
                }
            }
            if (!word.empty()) {
                out.push_back(std::move(word));
            }
            return out;
        }

        /// The place of a word's assigning `=`, outside braces, quotes and
        /// parentheses; npos for none.
        std::size_t assignmentAt(std::string_view word) {
            std::size_t i = 0;
            while (i < word.size() && (inName(word[i]) || word[i] == ':')) {
                ++i;
            }
            const bool assigns = i > 0 && i < word.size() && word[i] == '=' && word.substr(i, 2) != "==";
            return assigns ? i : std::string_view::npos;
        }

        /// The `NAME=VALUE` words from `first` on, names lowercase, a
        /// `params:` before them passed over.
        std::vector<std::pair<std::string, std::string>> assignments(const std::vector<std::string>& line, std::size_t first) {
            std::vector<std::pair<std::string, std::string>> out;
            for (std::size_t i = first; i < line.size(); ++i) {
                std::string_view word = line[i];
                if (asciiLowered(word.substr(0, 7)) == "params:") {
                    word.remove_prefix(7);
                }
                if (const std::size_t equals = assignmentAt(word); equals != std::string_view::npos) {
                    out.emplace_back(asciiLowered(word.substr(0, equals)), std::string(word.substr(equals + 1)));
                }
            }
            return out;
        }

        /// The first of a statement's words that is a parameter's.
        std::size_t firstAssignment(const std::vector<std::string>& line, std::size_t from) {
            while (from < line.size() && assignmentAt(line[from]) == std::string::npos && asciiLowered(std::string_view(line[from]).substr(0, 7)) != "params:") {
                ++from;
            }
            return from;
        }

        /// A `.model`'s words: its parentheses and commas separate.
        std::pair<std::string, SpiceScope::Model> modelOf(std::string_view statement) {
            std::string text(statement);
            int braces = 0;
            for (char& c : text) {
                braces += c == '{' ? 1 : c == '}' ? -1 : 0;
                if (braces <= 0 && (c == '(' || c == ')' || c == ',')) {
                    c = ' ';
                }
            }
            const std::vector<std::string> line = words(text);
            SpiceScope::Model model;
            if (line.size() > 2) {
                model.type = asciiLowered(line[2]);
            }
            for (auto& [name, value] : assignments(line, 3)) {
                model.parameters[name] = std::move(value);
            }
            return {line.size() > 1 ? asciiLowered(line[1]) : std::string(), std::move(model)};
        }

        /// `.func NAME(A, B) {BODY}`, the body perhaps quoted, bare or after
        /// a `=`.
        std::optional<std::pair<std::string, SpiceScope::Function>> functionOf(std::string_view statement) {
            const std::size_t open = statement.find('(');
            const std::size_t close = statement.find(')', open);
            const std::size_t space = statement.find_first_of(" \t");
            if (close == std::string_view::npos || space > open) {
                return std::nullopt;
            }
            SpiceScope::Function function;
            std::string_view list = statement.substr(open + 1, close - open - 1);
            while (!trimmed(list).empty()) {
                const std::size_t comma = std::min(list.find(','), list.size());
                function.parameters.push_back(asciiLowered(trimmed(list.substr(0, comma))));
                list.remove_prefix(std::min(comma + 1, list.size()));
            }
            std::string_view body = trimmed(statement.substr(close + 1));
            if (body.starts_with('=')) {
                body = trimmed(body.substr(1));
            }
            function.body = body;
            return std::pair(asciiLowered(trimmed(statement.substr(space, open - space))), std::move(function));
        }

        /// Reads statements from `next` into `scope`: a file's, or a
        /// subcircuit's (`of`) to its `.ends`.
        void readScope(const std::vector<std::string>& lines, std::size_t& next, SpiceScope& scope, SpiceSubcircuit* of) {
            while (next < lines.size()) {
                const std::string& text = lines[next++];
                if (text[0] != '.') {
                    if (of) {
                        of->elements.push_back(words(text));
                    }
                    continue;
                }
                const std::vector<std::string> line = words(text);
                const std::string directive = asciiLowered(line[0]);
                if (directive == ".subckt") {
                    auto nested = std::make_unique<SpiceSubcircuit>();
                    nested->name = line.size() > 1 ? line[1] : std::string();
                    nested->enclosing = of;
                    const std::size_t first = firstAssignment(line, 2);
                    for (std::size_t i = 2; i < first; ++i) {
                        nested->ports.push_back(asciiLowered(line[i]));
                    }
                    for (auto& [name, value] : assignments(line, first)) {
                        nested->scope.parameters[name] = std::move(value);
                    }
                    readScope(lines, next, nested->scope, nested.get());
                    const std::string key = asciiLowered(nested->name);
                    scope.subcircuits.try_emplace(key, std::move(nested));
                } else if (directive.starts_with(".ends")) {
                    if (of) {
                        return;
                    }
                } else if (directive.starts_with(".param")) {
                    for (auto& [name, value] : assignments(line, 1)) {
                        scope.parameters[name] = std::move(value);
                    }
                } else if (directive == ".model") {
                    auto [name, model] = modelOf(text);
                    scope.models.try_emplace(name, std::move(model));
                } else if (directive == ".func") {
                    if (auto function = functionOf(text)) {
                        scope.functions.try_emplace(function->first, std::move(function->second));
                    }
                } else if (directive == ".global") {
                    for (std::size_t i = 1; i < line.size(); ++i) {
                        scope.globals.insert(asciiLowered(line[i]));
                    }
                } else if (of && (directive == ".if" || directive.starts_with(".inc") || directive == ".lib") && of->unsupported.empty()) {
                    of->unsupported = line[0];
                }
            }
        }

        // --- values ----------------------------------------------------------------

        /// Where names are looked up: the sources, or a call of a subcircuit
        /// or a function, then its caller.
        struct Frame {
            std::vector<const SpiceScope*> scopes;
            const Frame* caller = nullptr;
            /// A call's parameters, evaluated in the caller.
            std::map<std::string, std::string> arguments;
            /// Those evaluated so far, and those being evaluated.
            mutable std::map<std::string, std::optional<double>> values;
            mutable std::set<std::string> evaluating;
            /// How deep in calls of functions it is.
            int depth = 0;
            /// How many functions have been called, from the sources' frame
            /// (the outermost) on.
            mutable std::size_t calls = 0;

            /// Counts one more: false once there are too many, as functions
            /// calling each other many times over make.
            bool mayCall() const {
                const Frame* outermost = this;
                while (outermost->caller) {
                    outermost = outermost->caller;
                }
                return ++outermost->calls <= 1000000;
            }
        };

        std::optional<double> evaluated(std::string_view text, const Frame& frame);

        std::optional<double> parameterValue(const std::string& name, const Frame* frame) {
            for (; frame; frame = frame->caller) {
                if (const auto found = frame->values.find(name); found != frame->values.end()) {
                    return found->second;
                }
                // One defined by its own name means the caller's.
                if (frame->evaluating.contains(name)) {
                    continue;
                }
                const std::string* text = nullptr;
                const Frame* within = frame;
                for (const SpiceScope* scope : frame->scopes) {
                    if (const auto found = scope->parameters.find(name); found != scope->parameters.end()) {
                        text = &found->second;
                        break;
                    }
                }
                // (Only those it declares are a call's.)
                if (const auto found = frame->arguments.find(name); text && found != frame->arguments.end()) {
                    text = &found->second;
                    within = frame->caller;
                }
                if (text) {
                    frame->evaluating.insert(name);
                    const auto value = evaluated(*text, *within);
                    frame->evaluating.erase(name);
                    return frame->values[name] = value;
                }
            }
            return name == "pi" ? std::optional(std::numbers::pi) : std::nullopt;
        }

        const SpiceScope::Function* functionNamed(const std::string& name, const Frame* frame) {
            for (; frame; frame = frame->caller) {
                for (const SpiceScope* scope : frame->scopes) {
                    if (const auto found = scope->functions.find(name); found != scope->functions.end()) {
                        return &found->second;
                    }
                }
            }
            return nullptr;
        }

        constexpr int deepest = 64;

        /// ngspice's expression grammar, by recursive descent.  A part with
        /// no value gives the whole none.
        class Expression {
        public:
            Expression(std::string_view text, const Frame& frame) : _text(text), _frame(frame) {}

            std::optional<double> value() {
                const double out = ternary();
                spaces();
                return _failed || _at != _text.size() || !std::isfinite(out) ? std::nullopt : std::optional(out);
            }

        private:
            std::string_view _text;
            const Frame& _frame;
            std::size_t _at = 0;
            int _nesting = 0;
            bool _failed = false;

            double fail() {
                _failed = true;
                _at = _text.size();
                return 0.0;
            }

            void spaces() {
                while (_at < _text.size() && isSpace(_text[_at])) {
                    ++_at;
                }
            }

            bool take(std::string_view token) {
                spaces();
                if (!_text.substr(_at).starts_with(token)) {
                    return false;
                }
                _at += token.size();
                return true;
            }

            double ternary() {
                if (++_nesting > 200) {
                    return fail();
                }
                double out = disjunction();
                if (take("?")) {
                    const double yes = ternary();
                    if (!take(":")) {
                        return fail();
                    }
                    const double no = ternary();
                    out = out != 0.0 ? yes : no;
                }
                --_nesting;
                return out;
            }

            double disjunction() {
                double out = conjunction();
                while (take("||")) {
                    const double other = conjunction();
                    out = out != 0.0 || other != 0.0 ? 1.0 : 0.0;
                }
                return out;
            }

            double conjunction() {
                double out = comparison();
                while (take("&&")) {
                    const double other = comparison();
                    out = out != 0.0 && other != 0.0 ? 1.0 : 0.0;
                }
                return out;
            }

            double comparison() {
                double out = sum();
                while (true) {
                    // (Longer operators first.)
                    if (take("==")) {
                        out = out == sum();
                    } else if (take("!=") || take("<>")) {
                        out = out != sum();
                    } else if (take("<=")) {
                        out = out <= sum();
                    } else if (take(">=")) {
                        out = out >= sum();
                    } else if (take("<")) {
                        out = out < sum();
                    } else if (take(">")) {
                        out = out > sum();
                    } else {
                        return out;
                    }
                }
            }

            double sum() {
                double out = product();
                while (true) {
                    if (take("+")) {
                        out += product(true);
                    } else if (take("-")) {
                        out -= product(true);
                    } else {
                        return out;
                    }
                }
            }

            double product(bool operand = false) {
                double out = unary(operand);
                while (true) {
                    if (take("*")) {
                        out *= unary(true);
                    } else if (take("/")) {
                        out /= unary(true);
                    } else if (take("%")) {
                        out = std::fmod(out, unary(true));
                    } else if (take("\\")) {
                        out = std::trunc(std::fabs(out / unary(true)));
                    } else {
                        return out;
                    }
                }
            }

            /// `operand`: after an operator, where a number's sign is its own
            /// (`2*-3^2` is 18, but `-3^2` is -9).
            double unary(bool operand) {
                if (++_nesting > 200) {
                    return fail();
                }
                double out = 0.0;
                if (take("-")) {
                    spaces();
                    out = operand && numberLength(_text, _at) != 0 ? power(-1.0) : -unary(false);
                } else if (take("+")) {
                    out = unary(false);
                } else if (take("!")) {
                    out = unary(false) == 0.0 ? 1.0 : 0.0;
                } else {
                    out = power(1.0);
                }
                --_nesting;
                return out;
            }

            double power(double sign) {
                double out = sign * atom();
                while (take("**") || take("^")) {
                    const double exponent = take("-") ? -atom() : atom();
                    out = std::pow(std::fabs(out), exponent);
                }
                return out;
            }

            double atom() {
                spaces();
                if (take("(") || take("{")) {
                    const bool brace = _text[_at - 1] == '{';
                    const double out = ternary();
                    return take(brace ? "}" : ")") ? out : fail();
                }
                if (const std::size_t length = numberLength(_text, _at)) {
                    const std::string_view digits = _text.substr(_at, length);
                    _at += length;
                    const std::size_t from = _at;
                    while (_at < _text.size() && isLetter(_text[_at])) {
                        ++_at;
                    }
                    return scaled(digits, _text.substr(from, _at - from), false);
                }
                if (_at == _text.size() || !startsName(_text[_at])) {
                    return fail();
                }
                const std::size_t from = _at;
                while (_at < _text.size() && inName(_text[_at])) {
                    ++_at;
                }
                const std::string name = asciiLowered(_text.substr(from, _at - from));
                if (take("(")) {
                    return call(name);
                }
                const auto value = parameterValue(name, &_frame);
                return value ? *value : fail();
            }

            double call(const std::string& name) {
                std::vector<double> x;
                if (!take(")")) {
                    do {
                        x.push_back(ternary());
                    } while (!_failed && take(","));
                    if (!take(")")) {
                        return fail();
                    }
                }
                if (_failed) {
                    return 0.0;
                }
                if (const auto* function = functionNamed(name, &_frame)) {
                    if (function->parameters.size() != x.size() || _frame.depth >= deepest || !_frame.mayCall()) {
                        return fail();
                    }
                    Frame inner;
                    inner.caller = &_frame;
                    inner.depth = _frame.depth + 1;
                    for (std::size_t i = 0; i < x.size(); ++i) {
                        inner.values[function->parameters[i]] = x[i];
                    }
                    const auto value = evaluated(function->body, inner);
                    return value ? *value : fail();
                }
                // (The random ones have no one value.)
                using Unary = double (*)(double);
                static const std::map<std::string, Unary> unaries = {
                    {"sqr", [](double v) { return v * v; }},
                    {"sqrt", [](double v) { return std::sqrt(v); }},
                    {"sin", [](double v) { return std::sin(v); }},
                    {"cos", [](double v) { return std::cos(v); }},
                    {"tan", [](double v) { return std::tan(v); }},
                    {"exp", [](double v) { return std::exp(v); }},
                    {"ln", [](double v) { return std::log(v); }},
                    {"log", [](double v) { return std::log(v); }},
                    {"log10", [](double v) { return std::log10(v); }},
                    {"abs", [](double v) { return std::fabs(v); }},
                    {"int", [](double v) { return std::trunc(v); }},
                    {"nint", [](double v) { return std::nearbyint(v); }},
                    {"ceil", [](double v) { return std::ceil(v); }},
                    {"floor", [](double v) { return std::floor(v); }},
                    {"sgn", [](double v) { return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0; }},
                    {"sinh", [](double v) { return std::sinh(v); }},
                    {"cosh", [](double v) { return std::cosh(v); }},
                    {"tanh", [](double v) { return std::tanh(v); }},
                    {"asin", [](double v) { return std::asin(v); }},
                    {"acos", [](double v) { return std::acos(v); }},
                    {"atan", [](double v) { return std::atan(v); }},
                    {"arctan", [](double v) { return std::atan(v); }},
                    {"asinh", [](double v) { return std::asinh(v); }},
                    {"acosh", [](double v) { return std::acosh(v); }},
                    {"atanh", [](double v) { return std::atanh(v); }},
                };
                if (x.size() == 1) {
                    if (const auto found = unaries.find(name); found != unaries.end()) {
                        return found->second(x[0]);
                    }
                } else if (x.size() == 2) {
                    if (name == "pow") {
                        return std::pow(x[0], x[1]);
                    }
                    if (name == "pwr") {
                        return std::pow(std::fabs(x[0]), x[1]);
                    }
                    if (name == "min") {
                        return std::min(x[0], x[1]);
                    }
                    if (name == "max") {
                        return std::max(x[0], x[1]);
                    }
                } else if (x.size() == 3 && name == "ternary_fcn") {
                    return x[0] != 0.0 ? x[1] : x[2];
                }
                return fail();
            }
        };

        /// `text` without the braces or quotes round the whole of it.
        std::string_view unwrapped(std::string_view text) {
            text = trimmed(text);
            if (text.size() >= 2 && text.front() == '\'' && text.find('\'', 1) == text.size() - 1) {
                return trimmed(text.substr(1, text.size() - 2));
            }
            if (text.size() >= 2 && text.front() == '{' && text.find('}') == text.size() - 1) {
                return trimmed(text.substr(1, text.size() - 2));
            }
            return text;
        }

        std::optional<double> evaluated(std::string_view text, const Frame& frame) {
            const std::string_view inside = unwrapped(text);
            if (inside.data() == trimmed(text).data()) {
                if (const auto number = bareNumber(inside)) {
                    return number;
                }
            }
            return Expression(inside, frame).value();
        }

        std::string numberText(double value) { return std::format("{}", value); }

        // --- expansion ---------------------------------------------------------------

        /// The most elements a component may have: subcircuits calling each
        /// other many times over stop there.
        constexpr std::size_t mostElements = 200000;

        /// How long the functions inlined may make an element's text: a call
        /// beyond is left as it is written.
        constexpr std::size_t mostText = 100000;

        /// Expands subcircuits into their elements.
        class Expansion {
        public:
            Expansion(const Frame& sources, std::vector<Element>& out) : _sources(sources), _out(out) {}

            Result<void> line(const SpiceExpander::Line& line) {
                Context context{nullptr, _sources, line.path, {}, 1.0, 0};
                for (std::size_t i = 0; i < line.nets.size(); ++i) {
                    context.nodes.try_emplace(asciiLowered(line.nets[i]), line.nodes[i]);
                }
                const std::vector<std::string> rest = statements(line.rest);
                if (rest.size() > 1) {
                    return std::unexpected(invalid("its raw SPICE is more than one statement"));
                }
                std::vector<std::string> statement{line.name};
                statement.insert(statement.end(), line.nets.begin(), line.nets.end());
                for (auto& word : words(rest.empty() ? std::string() : rest.front())) {
                    statement.push_back(std::move(word));
                }
                return element(statement, line.path, context, &line.nodes);
            }

        private:
            /// Where an element is: the body of a call of `definition`, or
            /// (null) the netlist itself.
            struct Context {
                const SpiceSubcircuit* definition;
                const Frame& frame;
                std::string path;
                /// What the ports, or the component's nets, are.
                std::map<std::string, Node> nodes;
                /// The product of the enclosing calls' `m`, when constant.
                std::optional<double> multiplicity;
                int depth;
            };

            const Frame& _sources;
            std::vector<Element>& _out;
            /// How much text the functions inlined in an element's have made.
            mutable std::size_t _inlined = 0;

            // Subcircuits and models are looked for in the definitions an
            // element is written in, then the sources.

            const SpiceSubcircuit* subcircuit(const std::string& name, const Context& context) const {
                for (const auto* d = context.definition; d; d = d->enclosing) {
                    if (const auto found = d->scope.subcircuits.find(name); found != d->scope.subcircuits.end()) {
                        return found->second.get();
                    }
                }
                for (const SpiceScope* scope : _sources.scopes) {
                    if (const auto found = scope->subcircuits.find(name); found != scope->subcircuits.end()) {
                        return found->second.get();
                    }
                }
                return nullptr;
            }

            const SpiceScope::Model* model(std::string_view word, const Context& context) const {
                const std::string name = asciiLowered(word);
                for (const auto* d = context.definition; d; d = d->enclosing) {
                    if (const auto found = d->scope.models.find(name); found != d->scope.models.end()) {
                        return &found->second;
                    }
                }
                for (const SpiceScope* scope : _sources.scopes) {
                    if (const auto found = scope->models.find(name); found != scope->models.end()) {
                        return &found->second;
                    }
                }
                return nullptr;
            }

            Node node(std::string_view word, const Context& context) const {
                const std::string name = asciiLowered(word);
                if (const auto found = context.nodes.find(name); found != context.nodes.end()) {
                    return found->second;
                }
                if (name == "0" || name == "gnd") {
                    return {Node::Kind::Ground, 0, "0"};
                }
                const bool global = std::ranges::any_of(_sources.scopes, [&](const SpiceScope* scope) { return scope->globals.contains(name); });
                return {Node::Kind::Internal, 0, context.definition && !global ? context.path + "." + name : std::string(word)};
            }

            /// The path of the element `name` names beside this one.
            static std::string elementPath(std::string_view name, const Context& context) {
                if (!context.definition) {
                    return std::string(name);
                }
                for (const auto& other : context.definition->elements) {
                    if (asciiLowered(other.front()) == asciiLowered(name)) {
                        return context.path + "." + other.front();
                    }
                }
                return context.path + "." + std::string(name);
            }

            // --- text ----------------------------------------------------------------

            /// An expression that has no one value, its parameters replaced
            /// by theirs, nodes in `V()` and elements in `I()` renamed.
            std::string expression(std::string_view text, const Context& context, const std::map<std::string, std::string>& arguments = {}, int depth = 0) const {
                std::string out;
                _inlined += text.size();
                std::size_t i = 0;
                while (i < text.size()) {
                    if (const std::size_t length = numberLength(text, i)) {
                        std::size_t end = i + length;
                        while (end < text.size() && inName(text[end])) {
                            ++end;
                        }
                        out += text.substr(i, end - i);
                        i = end;
                        continue;
                    }
                    if (!startsName(text[i])) {
                        out += text[i++];
                        continue;
                    }
                    std::size_t end = i;
                    while (end < text.size() && inName(text[end])) {
                        ++end;
                    }
                    const std::string_view word = text.substr(i, end - i);
                    const std::string name = asciiLowered(word);
                    i = end;
                    std::size_t next = end;
                    while (next < text.size() && isSpace(text[next])) {
                        ++next;
                    }
                    if (next == text.size() || text[next] != '(') {
                        const bool assigned = next < text.size() && text[next] == '=' && !text.substr(next).starts_with("==");
                        if (const auto argument = arguments.find(name); argument != arguments.end() && !assigned) {
                            out += argument->second;
                            _inlined += argument->second.size();
                        } else if (const auto value = assigned ? std::nullopt : parameterValue(name, &context.frame)) {
                            out += numberText(*value);
                        } else {
                            out += word;
                        }
                        continue;
                    }
                    // Its arguments, to the closing parenthesis.
                    std::vector<std::string_view> parts;
                    std::size_t from = next + 1;
                    int level = 1;
                    std::size_t p = from;
                    for (; p < text.size() && level > 0; ++p) {
                        level += text[p] == '(' ? 1 : text[p] == ')' ? -1 : 0;
                        if ((level == 1 && text[p] == ',') || level == 0) {
                            parts.push_back(text.substr(from, p - from));
                            from = p + 1;
                        }
                    }
                    if (level > 0) {
                        out += word;
                        continue;
                    }
                    i = p;
                    const bool voltage = name == "v";
                    const bool current = name == "i";
                    const auto* function = voltage || current ? nullptr : functionNamed(name, &context.frame);
                    if (function && function->parameters.size() == parts.size() && depth < deepest && _inlined < mostText) {
                        std::map<std::string, std::string> inner;
                        for (std::size_t k = 0; k < parts.size(); ++k) {
                            inner[function->parameters[k]] = "(" + std::string(trimmed(expression(parts[k], context, arguments, depth + 1))) + ")";
                        }
                        out += "(" + expression(unwrapped(function->body), context, inner, depth + 1) + ")";
                        continue;
                    }
                    out += std::string(word) + "(";
                    for (std::size_t k = 0; k < parts.size(); ++k) {
                        const std::string_view part = trimmed(parts[k]);
                        out += k ? "," : "";
                        out += voltage ? node(part, context).name : current ? elementPath(part, context) : expression(part, context, arguments, depth);
                    }
                    out += ")";
                }
                return out;
            }

            /// A value or word, its braced and quoted expressions (and a
            /// bare parameter's name) as their values.
            std::string substituted(std::string_view word, const Context& context) const {
                std::string out;
                std::size_t i = 0;
                while (i < word.size()) {
                    const char close = word[i] == '{' ? '}' : word[i] == '\'' ? '\'' : '\0';
                    std::size_t end = close ? i + 1 : std::string_view::npos;
                    for (int level = 1; end < word.size(); ++end) {
                        level += close == '}' && word[end] == '{' ? 1 : word[end] == close ? -1 : 0;
                        if (level == 0) {
                            break;
                        }
                    }
                    if (end >= word.size()) {
                        out += word[i++];
                        continue;
                    }
                    const std::string_view inside = word.substr(i + 1, end - i - 1);
                    const auto value = Expression(inside, context.frame).value();
                    out += value ? numberText(*value) : "{" + expression(inside, context) + "}";
                    i = end + 1;
                }
                if (out == word && !word.empty() && startsName(word[0]) && std::ranges::all_of(word, inName) && !model(word, context)) {
                    if (const auto value = parameterValue(asciiLowered(word), &context.frame)) {
                        return numberText(*value);
                    }
                }
                return out;
            }

            std::string textFrom(const std::vector<std::string>& words, std::size_t first, const Context& context) const {
                std::vector<std::string> out;
                for (std::size_t i = first; i < words.size(); ++i) {
                    const std::size_t equals = assignmentAt(words[i]);
                    const std::size_t value = equals == std::string::npos ? 0 : equals + 1;
                    out.push_back(words[i].substr(0, value) + substituted(std::string_view(words[i]).substr(value), context));
                }
                return joined(out, 0);
            }

            // --- elements --------------------------------------------------------------

            /// A statement's element, at `path`.  `given`: the nodes of a
            /// line of the netlist itself, its first words after its name.
            Result<void> element(const std::vector<std::string>& line, const std::string& path, const Context& context, const std::vector<Node>* given) {
                if (_out.size() >= mostElements) {
                    return std::unexpected(invalid(path + ": the model has too many elements"));
                }
                const std::string& name = line.front();
                const char letter = name[0] >= 'a' && name[0] <= 'z' ? static_cast<char>(name[0] - 'a' + 'A') : name[0];
                if (letter == 'X') {
                    return call(line, path, context, given);
                }
                if (!isLetter(letter)) {
                    return std::unexpected(invalid(path + " is no SPICE element"));
                }
                _inlined = 0;
                Element out;
                out.letter = letter;
                out.path = path;
                const std::size_t known = given ? given->size() : 0;
                // Its first `count` words as nodes; those after them.
                const auto take = [&](std::size_t count) {
                    out.nodes.clear();
                    std::size_t i = 1;
                    for (; i < line.size() && out.nodes.size() < count; ++i) {
                        if (i <= known) {
                            out.nodes.push_back((*given)[i - 1]);
                            continue;
                        }
                        if (assignmentAt(line[i]) != std::string::npos) {
                            break;
                        }
                        // (Parentheses and commas only separate nodes.)
                        std::string_view word = line[i];
                        while (!word.empty()) {
                            const std::size_t from = word.find_first_not_of("(), \t");
                            if (from == std::string_view::npos) {
                                break;
                            }
                            const std::size_t end = std::min(word.find_first_of("(), \t", from), word.size());
                            out.nodes.push_back(node(word.substr(from, end - from), context));
                            word.remove_prefix(end);
                        }
                    }
                    return i;
                };
                const auto tooFew = [&] { return std::unexpected(invalid(path + " has too few nodes")); };
                std::size_t next = 1;
                switch (letter) {
                    case 'K': {
                        // The inductors coupled, then the coupling.
                        while (next + 1 < line.size() && assignmentAt(line[next + 1]) == std::string::npos) {
                            out.references.push_back(elementPath(line[next++], context));
                        }
                        if (next < line.size()) {
                            out.value = evaluated(std::string_view(line[next]).substr(assignmentAt(line[next]) + 1), context.frame);
                        }
                        break;
                    }
                    case 'A': next = codeModelNodes(line, context, given, out); break;
                    case 'R':
                    case 'C':
                    case 'L':
                    case 'V':
                    case 'I':
                    case 'B': next = take(2); break;
                    case 'F':
                    case 'H':
                    case 'W': {
                        next = take(2);
                        const bool polynomial = next < line.size() && asciiLowered(std::string_view(line[next]).substr(0, 4)) == "poly";
                        if (!polynomial && next < line.size() && assignmentAt(line[next]) == std::string::npos) {
                            out.references.push_back(elementPath(line[next], context));
                        }
                        break;
                    }
                    case 'E':
                    case 'G': {
                        next = take(2);
                        if (next < line.size() && !controlledByText(line[next])) {
                            next = take(4);
                        }
                        break;
                    }
                    case 'T':
                    case 'O':
                    case 'S':
                    case 'Y': next = take(4); break;
                    case 'U': next = take(3); break;
                    default: {
                        // As many as come before the model they name, some of
                        // them optional.
                        const std::size_t least = letter == 'D' ? 2 : letter == 'Q' || letter == 'J' || letter == 'Z' || letter == 'M' ? 3 : 1;
                        const std::size_t usual = letter == 'M' ? 4 : least;
                        const std::size_t end = firstAssignment(line, known + 1);
                        std::size_t at = std::max(least, known) + 1;
                        while (at < end && !model(line[at], context)) {
                            ++at;
                        }
                        const bool fixed = letter == 'D' || letter == 'Q' || letter == 'J' || letter == 'Z' || letter == 'M';
                        next = take(at < end ? at - 1 : given ? known : fixed ? usual : end > 2 ? end - 2 : 0);
                        break;
                    }
                }
                if ((letter != 'K' && letter != 'A' && out.nodes.size() < 2) || (letter == 'K' && out.references.size() < 2)) {
                    return tooFew();
                }

                // What follows the nodes.
                if (letter == 'B') {
                    const std::string rest = joined(line, next);
                    out.text = expression(rest, context);
                } else if (letter == 'K') {
                    out.text = joined(out.references, 0) + (next < line.size() ? " " + textFrom(line, next, context) : "");
                } else if (letter == 'A') {
                    out.text += (next < line.size() ? " " : "") + textFrom(line, next, context);
                } else if (!out.references.empty()) {
                    out.text = out.references.front() + (next + 1 < line.size() ? " " + textFrom(line, next + 1, context) : "");
                } else if ((letter == 'E' || letter == 'G') && out.nodes.size() == 2) {
                    out.text = controllingText(line, next, context);
                } else {
                    out.text = textFrom(line, next, context);
                }
                if (letter != 'B') {
                    for (const auto& [parameter, text] : assignments(line, next)) {
                        out.parameters.push_back({parameter, text, evaluated(text, context.frame)});
                    }
                }
                const SpiceScope::Model* declared = nullptr;
                for (std::size_t i = next; i < line.size() && !declared && letter != 'B' && letter != 'V' && letter != 'I'; ++i) {
                    if (assignmentAt(line[i]) == std::string::npos && (declared = model(line[i], context))) {
                        out.modelName = line[i];
                    }
                }
                const bool passive = letter == 'R' || letter == 'L' || letter == 'C';
                // The first word after the nodes names the model of those
                // always having one, declared here or not.
                if (out.modelName.empty() && !passive && std::string_view("DQJZMSWOUPNYA").find(letter) != std::string_view::npos) {
                    const std::size_t at = letter == 'W' ? next + 1 : next;
                    if (at < line.size() && assignmentAt(line[at]) == std::string::npos) {
                        out.modelName = line[at];
                    }
                }
                if (passive) {
                    out.value = passiveValue(letter, line, next, declared, context, out.parameters);
                } else if (context.multiplicity != 1.0 && letter != 'K') {
                    const auto own = std::ranges::find(out.parameters, "m", &simulation::Parameter::name);
                    const std::optional<double> m = own == out.parameters.end() ? std::optional(1.0) : own->value;
                    const std::optional<double> product = m && context.multiplicity ? std::optional(*m * *context.multiplicity) : std::nullopt;
                    simulation::Parameter combined{"m", product ? numberText(*product) : std::string(), product};
                    if (own == out.parameters.end()) {
                        out.parameters.push_back(std::move(combined));
                    } else {
                        *own = std::move(combined);
                    }
                }
                _out.push_back(std::move(out));
                return {};
            }

            /// Whether a controlled source's word after its output nodes
            /// starts an expression or a polynomial, not its control nodes.
            static bool controlledByText(std::string_view word) {
                const std::string lowered = asciiLowered(word);
                for (const std::string_view keyword : {"poly", "value", "table", "laplace", "freq", "pwl"}) {
                    if (lowered.starts_with(keyword) && (lowered.size() == keyword.size() || !inName(lowered[keyword.size()]))) {
                        return true;
                    }
                }
                return assignmentAt(word) != std::string::npos || word.starts_with('{') || word.starts_with('\'');
            }

            /// The text of a source controlled so: a polynomial's nodes
            /// renamed; else as any other's.
            std::string controllingText(const std::vector<std::string>& line, std::size_t next, const Context& context) const {
                const std::string first = next < line.size() ? asciiLowered(line[next]) : std::string();
                if (!first.starts_with("poly")) {
                    return textFrom(line, next, context);
                }
                // `POLY(2)`, or `POLY (2)`.
                std::size_t i = next + 1;
                std::string_view order = std::string_view(first).substr(4);
                if (order.empty() && i < line.size()) {
                    order = line[i++];
                }
                const std::size_t digit = order.find_first_of("0123456789");
                std::size_t left = digit == std::string_view::npos ? 0 : 2 * static_cast<std::size_t>(std::strtoul(std::string(order.substr(digit, 4)).c_str(), nullptr, 10));
                std::string out = "POLY(" + std::to_string(left / 2) + ")";
                for (; i < line.size() && left > 0; ++i) {
                    std::string_view word = line[i];
                    while (left > 0) {
                        const std::size_t from = word.find_first_not_of("(), \t");
                        if (from == std::string_view::npos) {
                            break;
                        }
                        const std::size_t end = std::min(word.find_first_of("(), \t", from), word.size());
                        out += " " + node(word.substr(from, end - from), context).name;
                        word.remove_prefix(end);
                        --left;
                    }
                }
                return out + (i < line.size() ? " " + textFrom(line, i, context) : "");
            }

            /// A code model's nodes, to the last word before its model: their
            /// layout (brackets, `~` and `%` types kept, each node a `?`)
            /// begins its text.
            std::size_t codeModelNodes(const std::vector<std::string>& line, const Context& context, const std::vector<Node>* given, Element& out) const {
                const std::size_t end = firstAssignment(line, (given ? given->size() : 0) + 1);
                std::size_t i = 1;
                // (A bracketed or typed name may be one word with its marks.)
                for (; i + 1 < end; ++i) {
                    std::string_view word = line[i];
                    std::string layout;
                    std::size_t p = 0;
                    if (given && i <= given->size()) {
                        out.nodes.push_back((*given)[i - 1]);
                        layout = "?";
                        p = word.size();
                    }
                    while (p < word.size()) {
                        if (std::string_view("[]()~,").find(word[p]) != std::string_view::npos || isSpace(word[p])) {
                            layout += word[p++];
                            continue;
                        }
                        const std::size_t stop = std::min(word.find_first_of("[]()~, \t", p), word.size());
                        const std::string_view token = word.substr(p, stop - p);
                        if (token.starts_with('%') || asciiLowered(token) == "null") {
                            layout += token;
                        } else {
                            out.nodes.push_back(node(token, context));
                            layout += '?';
                        }
                        p = stop;
                    }
                    out.text += (out.text.empty() ? "" : " ") + layout;
                }
                return i;
            }

            /// The value of an R, L or C: assigned by name, else the number
            /// or expression after its nodes (or its model), else its
            /// model's.
            std::optional<double> passiveValue(char letter, const std::vector<std::string>& line, std::size_t next, const SpiceScope::Model* declared,
                                               const Context& context, const std::vector<simulation::Parameter>& parameters) const {
                const std::string_view names[3] = {letter == 'R' ? "r" : letter == 'L' ? "l" : "c",
                                                   letter == 'R' ? "resistance" : letter == 'L' ? "inductance" : "capacitance",
                                                   letter == 'R' ? "res" : letter == 'L' ? "ind" : "cap"};
                const auto parameter = [&](std::string_view name) -> const simulation::Parameter* {
                    const auto found = std::ranges::find(parameters, name, &simulation::Parameter::name);
                    return found == parameters.end() ? nullptr : &*found;
                };
                std::optional<double> out;
                bool found = false;
                for (const std::string_view name : {names[0], names[1]}) {
                    if (const auto* p = parameter(name); p && !found) {
                        out = p->value;
                        found = true;
                    }
                }
                for (std::size_t i = next; i < line.size() && !found && i < next + 2; ++i) {
                    if (assignmentAt(line[i]) != std::string::npos) {
                        break;
                    }
                    if (!model(line[i], context)) {
                        // Bare, a number or a parameter's name alone.
                        const std::string& word = line[i];
                        const bool wrapped = word.starts_with('{') || word.starts_with('\'');
                        out = wrapped || std::ranges::all_of(word, inName) || bareNumber(word) ? evaluated(word, context.frame) : std::nullopt;
                        found = true;
                    }
                }
                if (!found && declared) {
                    for (const std::string_view name : {names[0], names[2]}) {
                        if (const auto given = declared->parameters.find(std::string(name)); given != declared->parameters.end() && !found) {
                            out = evaluated(given->second, context.frame);
                            found = true;
                        }
                    }
                }
                const auto* m = parameter("m");
                const auto* scale = parameter("scale");
                const std::optional<double> copies = m ? m->value : 1.0;
                const std::optional<double> scaling = scale ? scale->value : 1.0;
                if (!out || !copies || !scaling || !context.multiplicity) {
                    return std::nullopt;
                }
                const double parallel = *copies * *context.multiplicity;
                const double value = *out * *scaling * (letter == 'C' ? parallel : 1.0 / parallel);
                return std::isfinite(value) ? std::optional(value) : std::nullopt;
            }

            /// `X` at `path`: the elements of the subcircuit it calls.
            Result<void> call(const std::vector<std::string>& line, const std::string& path, const Context& context, const std::vector<Node>* given) {
                const std::size_t end = firstAssignment(line, (given ? given->size() : 0) + 1);
                if (end < 2 || end - 1 <= (given ? given->size() : 0)) {
                    return std::unexpected(invalid(path + " names no subcircuit"));
                }
                const std::string& name = line[end - 1];
                const SpiceSubcircuit* definition = subcircuit(asciiLowered(name), context);
                if (!definition) {
                    return std::unexpected(invalid(path + " calls the subcircuit " + name + ", which is not defined"));
                }
                if (!definition->unsupported.empty()) {
                    return std::unexpected(invalid("the subcircuit " + definition->name + " has a " + definition->unsupported + " directive, which is not followed"));
                }
                if (context.depth >= deepest) {
                    return std::unexpected(invalid(path + ": the subcircuits are nested too deeply"));
                }
                const std::size_t count = end - 2;
                if (count != definition->ports.size()) {
                    return std::unexpected(invalid(path + " gives the subcircuit " + definition->name + " " + std::to_string(count) + " nodes, not " +
                                                   std::to_string(definition->ports.size())));
                }
                Frame frame;
                frame.scopes = {&definition->scope};
                frame.caller = &context.frame;
                std::optional<double> multiplicity = context.multiplicity;
                for (auto& [parameter, text] : assignments(line, end)) {
                    if (parameter == "m" && !definition->scope.parameters.contains("m")) {
                        const auto m = evaluated(text, context.frame);
                        multiplicity = m && multiplicity ? std::optional(*m * *multiplicity) : std::nullopt;
                    }
                    frame.arguments[parameter] = std::move(text);
                }
                Context inner{definition, frame, path, {}, multiplicity, context.depth + 1};
                for (std::size_t i = 0; i < count; ++i) {
                    inner.nodes.try_emplace(definition->ports[i], given && i < given->size() ? (*given)[i] : node(line[i + 1], context));
                }
                for (const auto& statement : definition->elements) {
                    if (auto done = element(statement, path + "." + statement.front(), inner, nullptr); !done) {
                        return done;
                    }
                }
                return {};
            }
        };

        Frame frameOf(const std::vector<const SpiceScope*>& sources) {
            Frame out;
            out.scopes = sources;
            return out;
        }

    }  // namespace

    SpiceScope spiceDefinitions(std::string_view text) {
        SpiceScope out;
        std::size_t next = 0;
        readScope(statements(text), next, out, nullptr);
        return out;
    }

    std::vector<std::string> spiceIncludes(std::string_view text) {
        std::vector<std::string> out;
        for (const auto& statement : statements(text)) {
            const std::size_t space = statement.find_first_of(" \t");
            if (space == std::string::npos || !asciiLowered(statement.substr(0, space)).starts_with(".inc")) {
                continue;
            }
            std::string_view path = trimmed(std::string_view(statement).substr(space));
            if (path.size() >= 2 && (path.front() == '"' || path.front() == '\'') && path.back() == path.front()) {
                path = path.substr(1, path.size() - 2);
            }
            out.emplace_back(path);
        }
        return out;
    }

    SpiceExpander::SpiceExpander(std::vector<const SpiceScope*> sources) : _sources(std::move(sources)) {}

    std::optional<double> SpiceExpander::value(std::string_view text) const { return evaluated(text, frameOf(_sources)); }

    Result<void> SpiceExpander::expand(const Line& line, std::vector<Element>& out) const {
        const Frame sources = frameOf(_sources);
        return Expansion(sources, out).line(line);
    }

    std::map<std::string, std::optional<double>> SpiceExpander::callParameters(std::string_view name,
                                                                               const std::vector<std::pair<std::string, std::string>>& assigned) const {
        std::map<std::string, std::optional<double>> out;
        const Frame sources = frameOf(_sources);
        for (const SpiceScope* scope : _sources) {
            const auto found = scope->subcircuits.find(asciiLowered(name));
            if (found == scope->subcircuits.end()) {
                continue;
            }
            Frame frame;
            frame.scopes = {&found->second->scope};
            frame.caller = &sources;
            for (const auto& [parameter, text] : assigned) {
                frame.arguments[asciiLowered(parameter)] = text;
            }
            for (const auto& [parameter, text] : found->second->scope.parameters) {
                out[parameter] = parameterValue(parameter, &frame);
            }
            break;
        }
        return out;
    }

}  // namespace qicad::detail
