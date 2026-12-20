/// @file
/// The calculations text may hold: see Detail/Calculator.hpp.
#include "Detail/Calculator.hpp"
#include "Detail/Repository.hpp"

#include <unicode/ustring.h>
#include <unicode/utypes.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace qicad {

    namespace {

        /// A calculated value: a number, or text.
        using Value = std::variant<double, std::string>;

        /// A failed calculation; the expression is left as written.
        struct Failure {};

        /// `value` as text: a number within 1e-10 of an integer without a
        /// decimal point, any other in its shortest general decimal form.
        std::string display(const Value& value) {
            if (const auto* text = std::get_if<std::string>(&value)) {
                return *text;
            }
            const double number = std::get<double>(value);
            if (!std::isfinite(number)) {
                throw Failure{};
            }
            const double whole = std::round(number);
            char buffer[64];
            if (std::abs(number - whole) < 1e-10) {
                std::snprintf(buffer, sizeof buffer, "%.0f", whole == 0.0 ? 0.0 : whole);
                return buffer;
            }
            const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, number, std::chars_format::general);
            return std::string(buffer, end);
        }

        /// `value` as a number: text must be exactly one decimal literal,
        /// with an optional leading `-` and exponent.
        double number(const Value& value) {
            if (const auto* n = std::get_if<double>(&value)) {
                return *n;
            }
            const std::string& text = std::get<std::string>(value);
            const std::size_t digits = text.starts_with('-') ? 1 : 0;
            if (text.size() == digits || !(std::isdigit(static_cast<unsigned char>(text[digits])) || text[digits] == '.')) {
                throw Failure{};
            }
            double out = 0.0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out, std::chars_format::general);
            if (error != std::errc{} || end != text.data() + text.size()) {
                throw Failure{};
            }
            return out;
        }

        /// The days from 1970-01-01 to the civil date `y`-`m`-`d`.
        std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d) {
            y -= m <= 2;
            const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
            const unsigned yoe = static_cast<unsigned>(y - era * 400);
            const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
            const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
            return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
        }

        /// The civil date `days` after 1970-01-01.
        void civilFromDays(std::int64_t days, std::int64_t& y, unsigned& m, unsigned& d) {
            days += 719468;
            const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
            const unsigned doe = static_cast<unsigned>(days - era * 146097);
            const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
            const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
            const unsigned mp = (5 * doy + 2) / 153;
            d = doy - (153 * mp + 2) / 5 + 1;
            m = mp < 10 ? mp + 3 : mp - 9;
            y = static_cast<std::int64_t>(yoe) + era * 400 + (m <= 2);
        }

        std::string lowerAscii(std::string text) {
            for (char& c : text) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            return text;
        }

        /// `text` in upper or lower case under ICU's full, root-locale
        /// mapping, so that it is the same on every host.
        std::string unicodeCase(const std::string& text, bool upper) {
            if (text.size() > static_cast<std::size_t>(INT32_MAX / 4)) {
                throw Failure{};
            }
            const auto convert = [](auto function, std::u16string& out, const std::u16string& in) {
                UErrorCode status = U_ZERO_ERROR;
                const int32_t length = function(out.data(), static_cast<int32_t>(out.size()), in.data(), static_cast<int32_t>(in.size()), &status);
                if (status == U_BUFFER_OVERFLOW_ERROR) {
                    out.resize(static_cast<std::size_t>(length));
                    status = U_ZERO_ERROR;
                    function(out.data(), static_cast<int32_t>(out.size()), in.data(), static_cast<int32_t>(in.size()), &status);
                }
                if (U_FAILURE(status)) {
                    throw Failure{};
                }
                out.resize(static_cast<std::size_t>(length));
            };
            std::u16string wide(text.size() + 1, u'\0');
            convert([&](char16_t* out, int32_t capacity, const char16_t*, int32_t, UErrorCode* status) {
                int32_t length = 0;
                u_strFromUTF8(out, capacity, &length, text.data(), static_cast<int32_t>(text.size()), status);
                return length;
            }, wide, {});
            std::u16string cased(wide.size() + 16, u'\0');
            convert([upper](char16_t* out, int32_t capacity, const char16_t* in, int32_t length, UErrorCode* status) {
                return upper ? u_strToUpper(out, capacity, in, length, "", status) : u_strToLower(out, capacity, in, length, "", status);
            }, cased, wide);
            std::string narrow(cased.size() * 3 + 1, '\0');
            int32_t length = 0;
            UErrorCode status = U_ZERO_ERROR;
            u_strToUTF8(narrow.data(), static_cast<int32_t>(narrow.size()), &length, cased.data(), static_cast<int32_t>(cased.size()), &status);
            if (U_FAILURE(status)) {
                throw Failure{};
            }
            narrow.resize(static_cast<std::size_t>(length));
            return narrow;
        }

        /// The bytes of the first UTF-8 character of `text`.
        std::size_t utf8Length(std::string_view text) {
            const auto lead = static_cast<unsigned char>(text[0]);
            const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            return std::min(length, text.size());
        }

        bool leapYear(std::int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

        unsigned daysInMonth(std::int64_t y, unsigned m) {
            static constexpr unsigned days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            return m == 2 && leapYear(y) ? 29 : days[m - 1];
        }

        /// Whether `style` is `name` as written or in lower case.
        bool isStyle(const std::string& style, std::string_view name) { return style == name || style == lowerAscii(std::string(name)); }

        /// `days` after 1970-01-01 in the date style `style`; ISO when it
        /// names none.
        std::string dateText(std::int64_t days, const std::string& style) {
            static constexpr const char* months[] = {"January", "February", "March",     "April",   "May",      "June",
                                                     "July",    "August",   "September", "October", "November", "December"};
            std::int64_t y = 0;
            unsigned m = 0;
            unsigned d = 0;
            civilFromDays(days, y, m, d);
            const long long year = y;
            char buffer[64];
            if (isStyle(style, "US")) {
                std::snprintf(buffer, sizeof buffer, "%02u/%02u/%04lld", m, d, year);
            } else if (isStyle(style, "EU") || isStyle(style, "european")) {
                std::snprintf(buffer, sizeof buffer, "%02u/%02u/%04lld", d, m, year);
            } else if (isStyle(style, "long")) {
                std::snprintf(buffer, sizeof buffer, "%s %u, %04lld", months[m - 1], d, year);
            } else if (isStyle(style, "short")) {
                std::snprintf(buffer, sizeof buffer, "%.3s %u, %04lld", months[m - 1], d, year);
            } else if (isStyle(style, "Chinese") || isStyle(style, "CN") || isStyle(style, "Japanese") || isStyle(style, "JP")) {
                std::snprintf(buffer, sizeof buffer, "%04lld年%02u月%02u日", year, m, d);
            } else if (isStyle(style, "Korean") || isStyle(style, "KR")) {
                std::snprintf(buffer, sizeof buffer, "%04lld년 %02u월 %02u일", year, m, d);
            } else {
                std::snprintf(buffer, sizeof buffer, "%04lld-%02u-%02u", year, m, d);
            }
            return buffer;
        }

        /// The Unix time `seconds`, as local time, in the time style
        /// `style`, spelt exactly; `HH:MM:SS` when it names none.
        std::string timeText(double seconds, const std::string& style) {
            const auto when = static_cast<std::time_t>(std::trunc(seconds));
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &when);
#else
            localtime_r(&when, &local);
#endif
            char buffer[32];
            if (style == "12h") {
                const int hour = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
                std::snprintf(buffer, sizeof buffer, "%d:%02d:%02d %s", hour, local.tm_min, local.tm_sec, local.tm_hour < 12 ? "AM" : "PM");
            } else if (style == "HH_MM_SS" || style == "filename") {
                std::snprintf(buffer, sizeof buffer, "%02dh%02dm%02ds", local.tm_hour, local.tm_min, local.tm_sec);
            } else if (style == "short") {
                std::snprintf(buffer, sizeof buffer, "%02d:%02d", local.tm_hour, local.tm_min);
            } else {
                std::snprintf(buffer, sizeof buffer, "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
            }
            return buffer;
        }

        /// The epoch days of the date `text` names.
        std::int64_t parseDate(std::string_view text) {
            // Each part is read as an integer prefix after any white space;
            // what follows it is ignored.
            const auto digits = [](std::string_view part) {
                while (!part.empty() && std::isspace(static_cast<unsigned char>(part.front()))) {
                    part.remove_prefix(1);
                }
                long long value = 0;
                const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
                if (error != std::errc{} || end == part.data()) {
                    throw Failure{};
                }
                return value;
            };
            const auto valid = [](long long y, long long m, long long d) {
                if (m < 1 || m > 12 || d < 1 || d > daysInMonth(y, static_cast<unsigned>(m)) || std::abs(y) > 100000000) {
                    throw Failure{};
                }
                return daysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
            };
            // Year, month and day each followed by its Chinese or Korean marker.
            const auto marked = [&](std::string_view& rest, std::initializer_list<std::string_view> markers) {
                for (std::string_view marker : markers) {
                    if (const std::size_t at = rest.find(marker); at != std::string_view::npos) {
                        const long long value = digits(rest.substr(0, at));
                        rest.remove_prefix(at + marker.size());
                        return value;
                    }
                }
                throw Failure{};
            };
            if (text.find("年") != std::string_view::npos || text.find("년") != std::string_view::npos) {
                std::string_view rest = text;
                const long long y = marked(rest, {"年", "년"});
                const long long m = marked(rest, {"月", "월"});
                const long long d = marked(rest, {"日", "일"});
                if (!rest.empty()) {
                    throw Failure{};
                }
                return valid(y, m, d);
            }
            if (text.size() == 8 && text.find_first_not_of("0123456789") == std::string_view::npos) {
                return valid(digits(text.substr(0, 4)), digits(text.substr(4, 2)), digits(text.substr(6, 2)));
            }
            // One kind of separator: `-`, else `/`, else `.`.
            const char separator = text.find('-') != std::string_view::npos ? '-' : text.find('/') != std::string_view::npos ? '/' : '.';
            std::vector<long long> parts;
            for (std::size_t start = 0;;) {
                const std::size_t end = text.find(separator, start);
                parts.push_back(digits(text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start)));
                if (end == std::string_view::npos) {
                    break;
                }
                start = end + 1;
            }
            switch (parts.size()) {
                case 1: return valid(parts[0], 1, 1);
                case 2: return valid(parts[0], parts[1], 1);
                case 3:
                    if (separator == '/' && parts[0] <= 12 && parts[1] <= 31) {
                        return valid(parts[2], parts[0], parts[1]);
                    }
                    if (separator == '/' && parts[1] <= 12) {
                        return valid(parts[2], parts[1], parts[0]);
                    }
                    return valid(parts[0], parts[1], parts[2]);
                default: throw Failure{};
            }
        }

        /// The IEC 60063 E192 values from 100 to 999; E96 and E48 take
        /// every second and fourth of them.
        constexpr int e192[] = {
            100, 101, 102, 104, 105, 106, 107, 109, 110, 111, 113, 114, 115, 117, 118, 120, 121, 123, 124, 126, 127, 129, 130, 132,
            133, 135, 137, 138, 140, 142, 143, 145, 147, 149, 150, 152, 154, 156, 158, 160, 162, 164, 165, 167, 169, 172, 174, 176,
            178, 180, 182, 184, 187, 189, 191, 193, 196, 198, 200, 203, 205, 208, 210, 213, 215, 218, 221, 223, 226, 229, 232, 234,
            237, 240, 243, 246, 249, 252, 255, 258, 261, 264, 267, 271, 274, 277, 280, 284, 287, 291, 294, 298, 301, 305, 309, 312,
            316, 320, 324, 328, 332, 336, 340, 344, 348, 352, 357, 361, 365, 370, 374, 379, 383, 388, 392, 397, 402, 407, 412, 417,
            422, 427, 432, 437, 442, 448, 453, 459, 464, 470, 475, 481, 487, 493, 499, 505, 511, 517, 523, 530, 536, 542, 549, 556,
            562, 569, 576, 583, 590, 597, 604, 612, 619, 626, 634, 642, 649, 657, 665, 673, 681, 690, 698, 706, 715, 723, 732, 741,
            750, 759, 768, 777, 787, 796, 806, 816, 825, 835, 845, 856, 866, 876, 887, 898, 909, 920, 931, 942, 953, 965, 976, 988,
        };
        static_assert(std::size(e192) == 192);

        /// The IEC 60063 E24 values; E12, E6 and E3 take every second,
        /// fourth and eighth of them.
        constexpr int e24[] = {100, 110, 120, 130, 150, 160, 180, 200, 220, 240, 270, 300, 330, 360, 390, 430, 470, 510, 560, 620, 680, 750, 820, 910};

        /// `enearest`, `eup` or `edown` of `x` in the series named `series`.
        double seriesValue(const std::string& function, double x, const std::string& series) {
            if (!(x > 0.0) || !std::isfinite(x)) {
                throw Failure{};
            }
            std::vector<int> table;
            const auto every = [&](const auto& source, std::size_t step) {
                for (std::size_t i = 0; i < std::size(source); i += step) {
                    table.push_back(source[i]);
                }
            };
            // Only the names as written or with a lower-case `e`.
            const std::string name = series.starts_with('e') ? "E" + series.substr(1) : series;
            if (name == "E192") every(e192, 1);
            else if (name == "E96") every(e192, 2);
            else if (name == "E48") every(e192, 4);
            else if (name == "E24") every(e24, 1);
            else if (name == "E12") every(e24, 2);
            else if (name == "E6") every(e24, 4);
            else if (name == "E3") every(e24, 8);
            else throw Failure{};
            // `x` as `scaled` hundredths of its decade's power of ten,
            // rounded off far below the tables' steps so that a series
            // value comes out exact.
            int decade = static_cast<int>(std::floor(std::log10(x)));
            const auto power = [](int exponent) { return std::pow(10.0, std::abs(exponent)); };
            const auto hundredths = [&](int exponent) { return exponent >= 0 ? x / power(exponent) * 100.0 : x * power(exponent) * 100.0; };
            double scaled = std::round(hundredths(decade) * 1e9) / 1e9;
            if (scaled >= 1000.0) {
                scaled = std::round(hundredths(++decade) * 1e9) / 1e9;
            } else if (scaled < 100.0) {
                scaled = std::round(hundredths(--decade) * 1e9) / 1e9;
            }
            // Scaled by an exact power of ten, to keep the displayed value short.
            const auto value = [&](int entry, int exponent) {
                exponent -= 2;
                return exponent >= 0 ? entry * power(exponent) : entry / power(exponent);
            };
            if (function == "enearest") {
                int best = table.front();
                for (int entry : table) {
                    if (std::abs(entry - scaled) < std::abs(best - scaled)) {
                        best = entry;
                    }
                }
                return value(best, decade);
            }
            if (function == "eup") {
                for (int entry : table) {
                    if (entry > scaled) {
                        return value(entry, decade);
                    }
                }
                return value(table.front(), decade + 1);
            }
            for (auto entry = table.rbegin(); entry != table.rend(); ++entry) {
                if (*entry < scaled) {
                    return value(*entry, decade);
                }
            }
            return value(table.back(), decade - 1);
        }

        /// A recursive-descent evaluator over the expression's text.
        class Evaluator {
        public:
            Evaluator(std::string_view text, const detail::CalculatorContext& context) : _text(text), _context(context) {}

            Value run() {
                Value out = comparison();
                skipSpace();
                if (_at != _text.size()) {
                    throw Failure{};
                }
                return out;
            }

        private:
            void skipSpace() {
                while (_at < _text.size() && (_text[_at] == ' ' || _text[_at] == '\t' || _text[_at] == '\n' || _text[_at] == '\r')) {
                    ++_at;
                }
            }

            /// Whether the next token is `token`, consuming it if so.
            bool take(std::string_view token) {
                skipSpace();
                if (_text.substr(_at, token.size()) == token) {
                    _at += token.size();
                    return true;
                }
                return false;
            }

            // Lowest first: comparisons, sums, products, signs, powers.

            Value comparison() {
                Value left = sum();
                while (true) {
                    std::string_view op;
                    for (std::string_view candidate : {"<=", ">=", "==", "!=", "<", ">"}) {
                        if (take(candidate)) {
                            op = candidate;
                            break;
                        }
                    }
                    if (op.empty()) {
                        return left;
                    }
                    const Value right = sum();
                    left = compare(left, right, op) ? 1.0 : 0.0;
                }
            }

            static bool compare(const Value& left, const Value& right, std::string_view op) {
                // Equality of two non-numeric texts compares their bytes;
                // everything else compares numbers.
                const auto numeric = [](const Value& value) {
                    try {
                        number(value);
                        return true;
                    } catch (const Failure&) {
                        return false;
                    }
                };
                const bool textual = (op == "==" || op == "!=") && !numeric(left) && !numeric(right);
                const auto order = [&](const auto& a, const auto& b) {
                    if (op == "<") return a < b;
                    if (op == ">") return a > b;
                    if (op == "<=") return a <= b;
                    if (op == ">=") return a >= b;
                    if (op == "==") return a == b;
                    return a != b;
                };
                return textual ? order(display(left), display(right)) : order(number(left), number(right));
            }

            Value sum() {
                Value left = product();
                while (true) {
                    if (take("+")) {
                        const Value right = product();
                        if (std::holds_alternative<std::string>(left) || std::holds_alternative<std::string>(right)) {
                            left = display(left) + display(right);
                        } else {
                            left = number(left) + number(right);
                        }
                    } else if (take("-")) {
                        left = number(left) - number(product());
                    } else {
                        return left;
                    }
                }
            }

            Value product() {
                Value left = sign();
                while (true) {
                    if (take("*")) {
                        left = number(left) * number(sign());
                    } else if (take("/")) {
                        const double divisor = number(sign());
                        if (divisor == 0.0) {
                            throw Failure{};
                        }
                        left = number(left) / divisor;
                    } else if (take("%")) {
                        const double divisor = number(sign());
                        if (divisor == 0.0) {
                            throw Failure{};
                        }
                        left = std::fmod(number(left), divisor);
                    } else {
                        return left;
                    }
                }
            }

            Value sign() {
                if (take("-")) {
                    return -number(sign());
                }
                if (take("+")) {
                    return number(sign());
                }
                return power();
            }

            Value power() {
                const Value base = primary();
                if (take("^")) {
                    // Right-associative, and its exponent may carry a sign.
                    const double result = std::pow(number(base), number(sign()));
                    if (!std::isfinite(result)) {
                        throw Failure{};
                    }
                    return result;
                }
                return base;
            }

            Value primary() {
                skipSpace();
                if (_at >= _text.size()) {
                    throw Failure{};
                }
                const char c = _text[_at];
                if (c == '(') {
                    ++_at;
                    Value inner = comparison();
                    if (!take(")")) {
                        throw Failure{};
                    }
                    return inner;
                }
                if (c == '"' || c == '\'') {
                    return quoted(c);
                }
                if ((c >= '0' && c <= '9') || c == '.') {
                    return literal();
                }
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
                    const std::size_t start = _at;
                    while (_at < _text.size() && (std::isalnum(static_cast<unsigned char>(_text[_at])) || _text[_at] == '_')) {
                        ++_at;
                    }
                    const std::string name(_text.substr(start, _at - start));
                    if (!take("(")) {
                        // The text supplies no variables.
                        throw Failure{};
                    }
                    std::vector<Value> arguments;
                    if (!take(")")) {
                        do {
                            arguments.push_back(comparison());
                        } while (take(","));
                        if (!take(")")) {
                            throw Failure{};
                        }
                    }
                    return call(name, arguments);
                }
                throw Failure{};
            }

            Value quoted(char quote) {
                ++_at;
                std::string out;
                const auto hex = [](char c) {
                    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                };
                while (_at < _text.size() && _text[_at] != quote) {
                    const char c = _text[_at++];
                    if (c == '\n') {
                        throw Failure{};
                    }
                    if (c != '\\' || _at >= _text.size()) {
                        out += c;
                        continue;
                    }
                    const char e = _text[_at];
                    switch (e) {
                        case '\\': case '"': case '\'': out += e; ++_at; break;
                        case 'n': out += '\n'; ++_at; break;
                        case 't': out += '\t'; ++_at; break;
                        case 'r': out += '\r'; ++_at; break;
                        case '0': out += '\0'; ++_at; break;
                        case 'x': {
                            int code = 0;
                            std::size_t digits = 0;
                            while (digits < 2 && _at + 1 + digits < _text.size() && hex(_text[_at + 1 + digits]) >= 0) {
                                code = code * 16 + hex(_text[_at + 1 + digits]);
                                ++digits;
                            }
                            if (digits == 0) {
                                out += "\\x";
                            } else {
                                out += static_cast<char>(code);
                            }
                            _at += 1 + digits;
                            break;
                        }
                        // Any other sequence stays as its two characters.
                        default: out += c; break;
                    }
                }
                if (_at >= _text.size()) {
                    throw Failure{};
                }
                ++_at;
                return out;
            }

            Value literal() {
                double value = 0.0;
                const char* begin = _text.data() + _at;
                const auto [end, error] = std::from_chars(begin, _text.data() + _text.size(), value);
                if (error != std::errc{}) {
                    throw Failure{};
                }
                _at += static_cast<std::size_t>(end - begin);
                // Lengths become millimetres; angles keep their degrees.
                static const std::pair<std::string_view, double> units[] = {
                    {"mils", 0.0254}, {"thou", 0.0254}, {"mil", 0.0254}, {"mm", 1.0}, {"cm", 10.0}, {"um", 0.001},
                    {"in", 25.4},     {"\"", 25.4},     {"deg", 1.0},    {"°", 1.0},   {"ps/mm", 1.0}, {"ps/cm", 1.0},
                    {"ps/in", 1.0},   {"ps", 1.0},       {"fs", 1.0},
                };
                skipSpace();
                for (const auto& [suffix, scale] : units) {
                    if (_text.substr(_at, suffix.size()) == suffix) {
                        const std::size_t after = _at + suffix.size();
                        const bool word = after < _text.size() && std::isalpha(static_cast<unsigned char>(_text[after]));
                        if (!word || suffix == "\"" || suffix == "°") {
                            // Time and delay suffixes leave the number as written.
                            _at = after;
                            return value * scale;
                        }
                    }
                }
                return value;
            }

            Value call(const std::string& name, const std::vector<Value>& a) {
                const auto count = [&](std::size_t low, std::size_t high) {
                    if (a.size() < low || a.size() > high) {
                        throw Failure{};
                    }
                };
                const auto real = [](double value) -> Value {
                    if (!std::isfinite(value)) {
                        throw Failure{};
                    }
                    return value;
                };
                const auto fixed = [](double value, double precision) {
                    // Any non-negative precision the formatter can take.
                    const double places = std::trunc(precision);
                    if (!(places >= 0.0) || places > 100000.0) {
                        throw Failure{};
                    }
                    const int decimals = static_cast<int>(places);
                    std::string out(static_cast<std::size_t>(std::snprintf(nullptr, 0, "%.*f", decimals, value)), '\0');
                    std::snprintf(out.data(), out.size() + 1, "%.*f", decimals, value);
                    return out;
                };
                if (name == "abs") { count(1, 1); return std::abs(number(a[0])); }
                if (name == "sqrt") {
                    count(1, 1);
                    if (number(a[0]) < 0.0) throw Failure{};
                    return std::sqrt(number(a[0]));
                }
                if (name == "pow") { count(2, 2); return real(std::pow(number(a[0]), number(a[1]))); }
                if (name == "floor") { count(1, 1); return std::floor(number(a[0])); }
                if (name == "ceil") { count(1, 1); return std::ceil(number(a[0])); }
                if (name == "round") {
                    count(1, 2);
                    const double scale = std::pow(10.0, a.size() > 1 ? std::trunc(number(a[1])) : 0.0);
                    return real(std::round(number(a[0]) * scale) / scale);
                }
                if (name == "min" || name == "max" || name == "sum" || name == "avg") {
                    count(1, SIZE_MAX);
                    double out = number(a[0]);
                    double total = out;
                    for (std::size_t i = 1; i < a.size(); ++i) {
                        const double v = number(a[i]);
                        out = name == "min" ? std::min(out, v) : std::max(out, v);
                        total += v;
                    }
                    return name == "sum" ? total : name == "avg" ? total / static_cast<double>(a.size()) : out;
                }
                if (name == "shunt") {
                    count(2, 2);
                    const double x = number(a[0]);
                    const double y = number(a[1]);
                    return x + y > 0.0 ? x * y / (x + y) : 0.0;
                }
                if (name == "db" || name == "dbv") {
                    count(1, 1);
                    if (!(number(a[0]) > 0.0)) throw Failure{};
                    return (name == "db" ? 10.0 : 20.0) * std::log10(number(a[0]));
                }
                if (name == "fromdb") { count(1, 1); return real(std::pow(10.0, number(a[0]) / 10.0)); }
                if (name == "fromdbv") { count(1, 1); return real(std::pow(10.0, number(a[0]) / 20.0)); }
                if (name == "upper") { count(1, 1); return unicodeCase(display(a[0]), true); }
                if (name == "lower") { count(1, 1); return unicodeCase(display(a[0]), false); }
                if (name == "concat") {
                    count(1, SIZE_MAX);
                    std::string out;
                    for (const Value& v : a) {
                        out += display(v);
                    }
                    return out;
                }
                if (name == "beforefirst" || name == "beforelast" || name == "afterfirst" || name == "afterlast") {
                    count(2, 2);
                    const std::string s = display(a[0]);
                    // Only the first character of `c` delimits; none is a space.
                    const std::string c = display(a[1]);
                    const std::string delimiter = c.empty() ? std::string(" ") : c.substr(0, utf8Length(c));
                    const bool first = name.ends_with("first");
                    const std::size_t at = first ? s.find(delimiter) : s.rfind(delimiter);
                    if (at == std::string::npos) {
                        return name.starts_with("before") ? s : std::string{};
                    }
                    return name.starts_with("before") ? s.substr(0, at) : s.substr(at + delimiter.size());
                }
                if (name == "replace") {
                    count(3, 3);
                    std::string s = display(a[0]);
                    const std::string from = display(a[1]);
                    const std::string to = display(a[2]);
                    if (from.empty()) return s;
                    std::string out;
                    std::size_t start = 0;
                    for (std::size_t at; (at = s.find(from, start)) != std::string::npos; start = at + from.size()) {
                        out += s.substr(start, at - start) + to;
                    }
                    return out + s.substr(start);
                }
                if (name == "format" || name == "fixed") {
                    count(1, 2);
                    return fixed(number(a[0]), a.size() > 1 ? number(a[1]) : 2.0);
                }
                if (name == "currency") {
                    count(1, 2);
                    return (a.size() > 1 ? display(a[1]) : std::string("$")) + fixed(number(a[0]), 2);
                }
                if (name == "if") {
                    count(3, 3);
                    return number(a[0]) != 0.0 ? a[1] : a[2];
                }
                if (name == "today" || name == "now") {
                    count(0, 0);
                    const std::time_t now = std::time(nullptr);
                    if (name == "now") {
                        return static_cast<double>(now);
                    }
                    std::tm local{};
#ifdef _WIN32
                    localtime_s(&local, &now);
#else
                    localtime_r(&now, &local);
#endif
                    return static_cast<double>(daysFromCivil(local.tm_year + 1900, static_cast<unsigned>(local.tm_mon + 1), static_cast<unsigned>(local.tm_mday)));
                }
                if (name == "dateformat") {
                    count(1, 2);
                    return dateText(static_cast<std::int64_t>(std::floor(number(a[0]))), a.size() > 1 ? display(a[1]) : "ISO");
                }
                if (name == "timeformat") {
                    count(1, 2);
                    return timeText(number(a[0]), a.size() > 1 ? display(a[1]) : "ISO");
                }
                if (name == "datestring") {
                    count(1, 1);
                    return static_cast<double>(parseDate(display(a[0])));
                }
                if (name == "enearest" || name == "eup" || name == "edown") {
                    count(1, 2);
                    return seriesValue(name, number(a[0]), a.size() > 1 ? display(a[1]) : "E24");
                }
                if (name == "weekdayname") {
                    count(1, 1);
                    static constexpr const char* names[] = {"Thursday", "Friday", "Saturday", "Sunday", "Monday", "Tuesday", "Wednesday"};
                    const auto days = static_cast<std::int64_t>(std::floor(number(a[0])));
                    return std::string(names[((days % 7) + 7) % 7]);
                }
                if (name == "random") {
                    count(0, 0);
                    static thread_local std::mt19937_64 generator{std::random_device{}()};
                    return std::uniform_real_distribution<double>(0.0, 1.0)(generator);
                }
                if (name.starts_with("vcs")) {
                    return versionControl(name, a, count);
                }
                // Unknown, and those whose results are not yet worked out.
                throw Failure{};
            }

            /// A `vcs...` function of the repository, `<unknown>` without
            /// the data it reports.
            Value versionControl(const std::string& name, const std::vector<Value>& a, const auto& count) {
                const Value unknown = std::string("<unknown>");
                const detail::Repository* repository = _context.repository ? _context.repository() : nullptr;
                const auto flag = [&](std::size_t at) { return a.size() > at && number(a[at]) != 0.0; };
                const auto identifier = [&](const std::optional<std::string>& id, std::size_t at) -> Value {
                    if (!id) return unknown;
                    // Truncated, then from 4 to 40 characters.
                    const double length = a.size() > at ? std::trunc(number(a[at])) : 40.0;
                    return id->substr(0, static_cast<std::size_t>(std::clamp(length, 4.0, 40.0)));
                };
                // The head's, or for a `vcsfile...` function, the last commit
                // to change its file.
                const bool file = name.starts_with("vcsfile");
                const std::string member = file ? name.substr(7) : name.substr(3);
                if (file || member == "author" || member == "authoremail" || member == "committer" || member == "committeremail" ||
                    member == "commitdate") {
                    if (member == "identifier") {
                        count(1, 2);
                    } else if (member == "commitdate") {
                        count(file ? 1 : 0, file ? 2 : 1);
                    } else if (member == "author" || member == "authoremail" || member == "committer" || member == "committeremail") {
                        count(file ? 1 : 0, file ? 1 : 0);
                    } else {
                        throw Failure{};
                    }
                    const auto commit = !repository ? std::nullopt : file ? repository->lastChange(_context.base, display(a[0])) : repository->head();
                    if (member == "identifier") return identifier(commit ? std::optional(commit->id) : std::nullopt, 1);
                    if (!commit) return unknown;
                    if (member == "author") return commit->author;
                    if (member == "authoremail") return commit->authorEmail;
                    if (member == "committer") return commit->committer;
                    if (member == "committeremail") return commit->committerEmail;
                    // The commit time's whole epoch days, toward zero, in a
                    // `dateformat` style: no time zone applies.
                    const std::size_t style = file ? 1 : 0;
                    return dateText(commit->commitTime / 86400, a.size() > style ? display(a[style]) : "ISO");
                }
                if (member == "identifier") {
                    count(0, 1);
                    return identifier(repository ? repository->headId() : std::nullopt, 0);
                }
                if (member == "branch") {
                    count(0, 0);
                    const auto branch = repository ? repository->branch() : std::nullopt;
                    return branch ? Value(*branch) : unknown;
                }
                if (member == "nearestlabel" || member == "labeldistance") {
                    count(0, 2);
                    const auto label = repository ? repository->nearestLabel(a.empty() ? std::string{} : display(a[0]), flag(1)) : std::nullopt;
                    if (!label) return unknown;
                    return member == "nearestlabel" ? Value(label->name) : Value(static_cast<double>(label->distance));
                }
                if (member == "dirty") {
                    count(0, 1);
                    const auto dirty = repository ? repository->dirty(flag(0)) : std::nullopt;
                    return dirty ? Value(*dirty ? 1.0 : 0.0) : unknown;
                }
                if (member == "dirtysuffix") {
                    count(0, 2);
                    const auto dirty = repository ? repository->dirty(flag(1)) : std::nullopt;
                    if (!dirty) return unknown;
                    return *dirty ? (a.empty() ? std::string("-dirty") : display(a[0])) : std::string{};
                }
                throw Failure{};
            }

            std::string_view _text;
            std::size_t _at = 0;
            const detail::CalculatorContext& _context;
        };

    }  // namespace

    std::optional<std::string> detail::calculate(std::string_view expression, const CalculatorContext& context) {
        try {
            return display(Evaluator(expression, context).run());
        } catch (const Failure&) {
            return std::nullopt;
        }
    }

}  // namespace qicad
