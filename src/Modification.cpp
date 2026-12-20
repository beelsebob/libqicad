/// @file
/// The expression language of Modification.hpp: its values, numbers, functions,
/// evaluation, transforms and text forms, which each Language extends with
/// attributes and functions of its own.
///
/// None of this is in the format documents: it is the library's own, and so
/// are its conventions (missing fields read as empty, numbers as below).
#include "QiCad/Modification.hpp"

#include <algorithm>
#include <array>
#include <cassert>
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
#include <mutex>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace qicad {

    namespace modification {

        namespace {

            // --- numbers -----------------------------------------------------------

            /// A finite double in decimal, ±d.ddd × 10^exponent: as briefly as
            /// reads back as the same double, or rounded to a number of
            /// significant digits.
            struct Decimal {
                bool negative = false;
                /// No trailing zeros, but zero's own "0".
                std::string digits = "0";
                /// Of the first digit.
                int exponent = 0;

                friend bool operator==(const Decimal&, const Decimal&) = default;
            };

            /// `value` as briefly as reads back the same, or when `significant` is
            /// given rounded to that many significant digits.
            Decimal decimalOf(double value, int significant = 0) {
                char buffer[64];
                const auto [end, error] = significant > 0 ? std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::scientific, significant - 1)
                                                          : std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::scientific);
                std::string_view text(buffer, static_cast<std::size_t>(end - buffer));
                Decimal out;
                if (text.starts_with('-')) {
                    out.negative = true;
                    text.remove_prefix(1);
                }
                const std::size_t e = text.find('e');
                out.digits.clear();
                for (const char c : text.substr(0, e)) {
                    if (c != '.') {
                        out.digits += c;
                    }
                }
                std::string_view exponent = text.substr(e + 1);
                if (exponent.starts_with('+')) {
                    exponent.remove_prefix(1);
                }
                std::from_chars(exponent.data(), exponent.data() + exponent.size(), out.exponent);
                while (out.digits.size() > 1 && out.digits.back() == '0') {
                    out.digits.pop_back();
                }
                if (out.digits == "0") {
                    out = Decimal{};  // not -0
                }
                return out;
            }

            /// `digits`, the first at 10^`exponent`, in decimal without an exponent.
            std::string plain(const std::string& digits, int exponent) {
                const int count = static_cast<int>(digits.size());
                if (exponent < 0) {
                    return "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;
                }
                if (exponent >= count - 1) {
                    return digits + std::string(static_cast<std::size_t>(exponent - count + 1), '0');
                }
                return digits.substr(0, static_cast<std::size_t>(exponent) + 1) + "." + digits.substr(static_cast<std::size_t>(exponent) + 1);
            }

            /// The most zeros a number is written with besides its digits, before
            /// it is written in scientific notation instead (our convention).
            constexpr int mostZeros = 5;

            /// `digits`, the first at 10^`exponent`, as numberString() writes them.
            std::string written(const std::string& digits, int exponent) {
                const int count = static_cast<int>(digits.size());
                const int zeros = exponent < 0 ? -exponent : std::max(0, exponent - count + 1);
                if (digits == "0" || zeros <= mostZeros) {
                    return plain(digits, exponent);
                }
                std::string out = digits.substr(0, 1);
                if (digits.size() > 1) {
                    out += "." + digits.substr(1);
                }
                return out + "e" + std::to_string(exponent);
            }

            /// The UTF-8 character of `text` at byte `at`; empty at the end.
            std::string_view characterAt(std::string_view text, std::size_t at) {
                if (at >= text.size()) {
                    return {};
                }
                const auto lead = static_cast<unsigned char>(text[at]);
                const std::size_t length = lead < 0xC0U ? 1 : lead < 0xE0U ? 2 : lead < 0xF0U ? 3 : 4;
                return text.substr(at, length);
            }

            constexpr std::string_view micro = "µ";  ///< MICRO SIGN
            constexpr std::string_view mu = "μ";     ///< GREEK SMALL LETTER MU
            constexpr std::string_view omega = "Ω";  ///< GREEK CAPITAL LETTER OMEGA
            constexpr std::string_view ohm = "Ω";    ///< OHM SIGN

            /// The power of ten SI prefix `prefix` stands for, if it is one read
            /// (those in use in electronics: our choice).
            std::optional<int> prefixPower(std::string_view prefix) {
                static constexpr std::pair<std::string_view, int> prefixes[] = {
                    {"f", -15}, {"p", -12}, {"n", -9}, {"u", -6}, {micro, -6}, {mu, -6}, {"m", -3}, {"k", 3}, {"K", 3}, {"M", 6}, {"G", 9}, {"T", 12},
                };
                const auto* const found = std::ranges::find(prefixes, prefix, &std::pair<std::string_view, int>::first);
                return found == std::ranges::end(prefixes) ? std::nullopt : std::optional(found->second);
            }

            /// The prefix written for power of ten `power`, a multiple of three
            /// from -15 to 12.
            std::string_view prefixFor(int power, bool plainMicro) {
                switch (power) {
                    case -15:
                        return "f";
                    case -12:
                        return "p";
                    case -9:
                        return "n";
                    case -6:
                        return plainMicro ? "u" : micro;
                    case -3:
                        return "m";
                    case 3:
                        return "k";
                    case 6:
                        return "M";
                    case 9:
                        return "G";
                    case 12:
                        return "T";
                    default:
                        return {};
                }
            }

            /// The power of ten of the prefix for a number whose first digit is at
            /// 10^`exponent`: the multiple of three at or below it, from -15 to 12.
            int engineeringPower(int exponent) {
                const int power = exponent >= 0 ? exponent / 3 * 3 : -((-exponent + 2) / 3 * 3);
                return std::clamp(power, -15, 12);
            }

            /// Whether `unit` may stand for the decimal point in RKM notation
            /// without a prefix (our choice of those in use).
            bool isRkmUnit(std::string_view unit) {
                return unit == "R" || unit == "V" || unit == "A" || unit == "W" || unit == "H" || unit == "F" || unit == omega || unit == ohm;
            }

            /// `unit` as it is read: ohms, written `R` as RKM notation writes them,
            /// `Ohm` or `Ohms` in any case, or with the ohm sign, as Ω (our
            /// convention); others as they are.
            std::string_view unitRead(std::string_view unit) {
                if (unit == "R" || unit == ohm) {
                    return omega;
                }
                std::string lower;
                for (const char c : unit) {
                    lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                return lower == "ohm" || lower == "ohms" ? omega : unit;
            }

            bool isDigit(char c) {
                return c >= '0' && c <= '9';
            }

            bool isSpace(char c) {
                return std::isspace(static_cast<unsigned char>(c)) != 0;
            }

            std::string_view trimmed(std::string_view text) {
                while (!text.empty() && isSpace(text.front())) {
                    text.remove_prefix(1);
                }
                while (!text.empty() && isSpace(text.back())) {
                    text.remove_suffix(1);
                }
                return text;
            }

            /// `text` taken as true or false, if it is one.
            std::optional<bool> textTruth(std::string_view text) {
                std::string lower(trimmed(text));
                std::ranges::transform(lower, lower.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
                if (lower == "true" || lower == "1") {
                    return true;
                }
                if (lower == "false" || lower == "0") {
                    return false;
                }
                return std::nullopt;
            }

            /// A number as SI or RKM notation writes it.
            struct Reading {
                /// Its sign and digits, with any decimal point: `-4.7`.
                std::string digits = "0";
                /// The power of ten its exponent stands for.
                long long exponent = 0;
                /// The power of ten its prefix stands for.
                int power = 0;
                /// What follows the number and prefix, `R` read as `Ω`.
                std::string unit;
            };

            /// `text` read as parseQuantity() reads it, its value not yet worked
            /// out; none when it is not a number.
            std::optional<Reading> readingOf(std::string_view text) {
                text = trimmed(text);
                std::size_t at = 0;
                std::string sign;
                if (text[at] == '-' || text[at] == '+') {
                    sign = text[at] == '-' ? "-" : "";
                    ++at;
                }
                // Whole digits, in groups of three after a comma.
                std::string whole;
                std::size_t group = 0;
                bool grouped = false;
                while (at < text.size()) {
                    if (isDigit(text[at])) {
                        whole += text[at++];
                        ++group;
                    } else if (text[at] == ',' && !whole.empty() && (grouped ? group == 3 : group <= 3) && at + 1 < text.size() && isDigit(text[at + 1])) {
                        grouped = true;
                        group = 0;
                        ++at;
                    } else {
                        break;
                    }
                }
                if (grouped && group != 3) {
                    return std::nullopt;
                }
                std::string fraction;
                const bool point = at < text.size() && text[at] == '.';
                if (point) {
                    for (++at; at < text.size() && isDigit(text[at]); ++at) {
                        fraction += text[at];
                    }
                }
                std::string exponent;
                if ((!whole.empty() || !fraction.empty()) && at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
                    std::size_t digits = at + 1;
                    const bool negative = digits < text.size() && text[digits] == '-';
                    if (digits < text.size() && (text[digits] == '+' || text[digits] == '-')) {
                        ++digits;
                    }
                    if (digits < text.size() && isDigit(text[digits])) {
                        exponent = negative ? "-" : "";
                        for (at = digits; at < text.size() && isDigit(text[at]); ++at) {
                            exponent += text[at];
                        }
                    }
                }
                int power = 0;
                std::string_view unit;
                // In RKM notation a prefix, or a unit, stands for the decimal point.
                const std::string_view marker = characterAt(text, at);
                const auto markerPower = prefixPower(marker);
                const bool rkm = !point && exponent.empty() && !marker.empty() && at + marker.size() < text.size() && isDigit(text[at + marker.size()]) &&
                                 (markerPower || (whole.empty() ? marker == "R" : isRkmUnit(marker)));
                if (rkm) {
                    for (at += marker.size(); at < text.size() && isDigit(text[at]); ++at) {
                        fraction += text[at];
                    }
                    if (whole.empty()) {
                        whole = "0";
                    }
                    if (markerPower) {
                        power = *markerPower;
                        unit = trimmed(text.substr(at));
                    } else if (at == text.size()) {
                        unit = marker;
                    } else {
                        return std::nullopt;
                    }
                } else {
                    if (whole.empty() && fraction.empty()) {
                        return std::nullopt;
                    }
                    while (at < text.size() && isSpace(text[at])) {
                        ++at;
                    }
                    if (const auto prefix = prefixPower(characterAt(text, at))) {
                        power = *prefix;
                        at += characterAt(text, at).size();
                    }
                    unit = trimmed(text.substr(at));
                }
                if (std::ranges::any_of(unit, isDigit) || unit.starts_with('.') || unit.starts_with(',') || unit.starts_with('+') || unit.starts_with('-')) {
                    return std::nullopt;
                }
                int exponentValue = 0;
                if (!exponent.empty()) {
                    if (const auto [end, error] = std::from_chars(exponent.data(), exponent.data() + exponent.size(), exponentValue); error != std::errc{}) {
                        return std::nullopt;
                    }
                }
                return Reading{
                    sign + (whole.empty() ? "0" : whole) + (fraction.empty() ? "" : "." + fraction), exponentValue, power, std::string(unitRead(unit))};
            }

            /// The value of `reading`, its prefix applied when `prefixed`, else taken
            /// as part of its unit; none when it is too large for a double.
            std::optional<double> readValue(const Reading& reading, bool prefixed) {
                const std::string literal = reading.digits + "e" + std::to_string(reading.exponent + (prefixed ? reading.power : 0));
                double value = 0.0;
                const auto [end, error] = std::from_chars(literal.data(), literal.data() + literal.size(), value);
                if (error != std::errc{} || end != literal.data() + literal.size() || !std::isfinite(value)) {
                    return std::nullopt;
                }
                return value;
            }

            /// The most significant digits a number is taken to be precise to: those
            /// past them are taken for the error arithmetic on doubles leaves (our
            /// convention, as Number says).
            constexpr int significantDigits = 12;

            /// The place of `reading`'s last digit as written, in its value with its
            /// prefix applied when `prefixed`: `4k7` counts to hundreds, `4.70k` to
            /// tens, `30R0` to tenths.
            int placeOf(const Reading& reading, bool prefixed) {
                const std::size_t point = reading.digits.find('.');
                const long long fraction = point == std::string::npos ? 0 : static_cast<long long>(reading.digits.size() - point - 1);
                return static_cast<int>(std::clamp(reading.exponent - fraction + (prefixed ? reading.power : 0), -400LL, 400LL));
            }

            /// `value`, precise to `place`, but to significantDigits at most.
            Number numberAt(double value, long long place) {
                if (value != 0.0 && std::isfinite(value)) {
                    place = std::max(place, static_cast<long long>(decimalOf(value, significantDigits).exponent) - (significantDigits - 1));
                }
                return Number{value, static_cast<int>(std::clamp(place, -400LL, 400LL))};
            }

            /// `decimal`'s value, infinite when too large for a double.
            double valueOf(const Decimal& decimal) {
                std::string literal = (decimal.negative ? "-" : "") + decimal.digits.substr(0, 1);
                if (decimal.digits.size() > 1) {
                    literal += "." + decimal.digits.substr(1);
                }
                literal += "e" + std::to_string(decimal.exponent);
                double value = 0.0;
                if (const auto [end, error] = std::from_chars(literal.data(), literal.data() + literal.size(), value);
                    error == std::errc::result_out_of_range) {
                    value = decimal.exponent > 0 ? std::numeric_limits<double>::infinity() : 0.0;
                    return decimal.negative ? -value : value;
                }
                return value;
            }

            /// `decimal` rounded to `place`, `how` says: up and down are toward
            /// infinity and minus infinity, so the other way for its magnitude
            /// when it is negative.
            Decimal roundedAt(Decimal decimal, int place, Rounding how) {
                const long long kept = static_cast<long long>(decimal.exponent) - place + 1;  // digits at or above `place`
                if (decimal.digits == "0" || kept >= static_cast<long long>(decimal.digits.size())) {
                    return decimal;
                }
                // What is dropped is not 0, as the last digit is not.
                bool up = false;
                switch (how) {
                    case Rounding::Nearest:
                        up = kept >= 0 && decimal.digits[static_cast<std::size_t>(kept)] >= '5';
                        break;
                    case Rounding::Down:
                        up = decimal.negative;
                        break;
                    case Rounding::Up:
                        up = !decimal.negative;
                        break;
                }
                if (kept <= 0) {
                    return up ? Decimal{decimal.negative, "1", place} : Decimal{};
                }
                std::string digits = decimal.digits.substr(0, static_cast<std::size_t>(kept));
                int exponent = decimal.exponent;
                if (up) {
                    std::size_t at = digits.size();
                    while (at > 0 && digits[at - 1] == '9') {
                        digits[--at] = '0';
                    }
                    if (at == 0) {
                        digits.insert(digits.begin(), '1');
                        ++exponent;
                    } else {
                        ++digits[at - 1];
                    }
                }
                while (digits.size() > 1 && digits.back() == '0') {
                    digits.pop_back();
                }
                return Decimal{decimal.negative, digits, exponent};
            }

            /// The decimal `number` stands for: its value, as briefly as reads back
            /// as the same double, rounded to its place.
            Decimal decimalAt(const Number& number) {
                return roundedAt(decimalOf(number.value), number.place, Rounding::Nearest);
            }

            /// `number` as the function `string` writes it.
            std::string writtenNumber(const Number& number) {
                const Decimal decimal = decimalAt(number);
                return (decimal.negative ? "-" : "") + written(decimal.digits, decimal.exponent);
            }

            /// Whether `a` and `b` stand for the same decimal, each rounded to its
            /// place, or agree to within half a unit one place past the finer of
            /// their places.  So numbers written differently are not equal, but
            /// those that differ only in the error past their places are:
            /// 29.89999999999965 is 29.9, but 29.9 is not 30.0, nor 1k 1020.
            bool agree(const Number& a, const Number& b) {
                return a.value == b.value || decimalAt(a) == decimalAt(b) || std::abs(a.value - b.value) < 0.5 * std::pow(10.0, std::min(a.place, b.place) - 1);
            }

            /// Whether `text` is `number` read either way, its prefix applied or
            /// taken as part of its unit (so `100µF` is both 1e-4 and 100), as
            /// agree() compares them.
            bool readsAs(std::string_view text, const Number& number) {
                const auto reading = readingOf(text);
                if (!reading) {
                    return false;
                }
                for (const bool prefixed : {true, false}) {
                    if (const auto value = readValue(*reading, prefixed); value && agree(numberAt(*value, placeOf(*reading, prefixed)), number)) {
                        return true;
                    }
                }
                return false;
            }

            // --- standard values ---------------------------------------------------

            /// The IEC 60063 series E24, and E192, in a decade: E3, E6 and E12 are
            /// every eighth, fourth and second value of E24, and E48 and E96 every
            /// fourth and second of E192.
            constexpr int e24[] = {10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91};
            constexpr int e192[] = {
                100, 101, 102, 104, 105, 106, 107, 109, 110, 111, 113, 114, 115, 117, 118, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135, 137, 138,
                140, 142, 143, 145, 147, 149, 150, 152, 154, 156, 158, 160, 162, 164, 165, 167, 169, 172, 174, 176, 178, 180, 182, 184, 187, 189, 191, 193,
                196, 198, 200, 203, 205, 208, 210, 213, 215, 218, 221, 223, 226, 229, 232, 234, 237, 240, 243, 246, 249, 252, 255, 258, 261, 264, 267, 271,
                274, 277, 280, 284, 287, 291, 294, 298, 301, 305, 309, 312, 316, 320, 324, 328, 332, 336, 340, 344, 348, 352, 357, 361, 365, 370, 374, 379,
                383, 388, 392, 397, 402, 407, 412, 417, 422, 427, 432, 437, 442, 448, 453, 459, 464, 470, 475, 481, 487, 493, 499, 505, 511, 517, 523, 530,
                536, 542, 549, 556, 562, 569, 576, 583, 590, 597, 604, 612, 619, 626, 634, 642, 649, 657, 665, 673, 681, 690, 698, 706, 715, 723, 732, 741,
                750, 759, 768, 777, 787, 796, 806, 816, 825, 835, 845, 856, 866, 876, 887, 898, 909, 920, 931, 942, 953, 965, 976, 988,
            };
            static_assert(std::size(e24) == 24 && std::size(e192) == 192);

            /// A series: its values in a decade, every `stride`th of `values`, each
            /// of `figures` digits.
            struct Series {
                std::span<const int> values;
                std::size_t stride = 1;
                int figures = 2;
            };

            std::optional<Series> seriesOf(int series) {
                switch (series) {
                    case 3:
                        return Series{e24, 8, 2};
                    case 6:
                        return Series{e24, 4, 2};
                    case 12:
                        return Series{e24, 2, 2};
                    case 24:
                        return Series{e24, 1, 2};
                    case 48:
                        return Series{e192, 4, 3};
                    case 96:
                        return Series{e192, 2, 3};
                    case 192:
                        return Series{e192, 1, 3};
                    default:
                        return std::nullopt;
                }
            }

            long long powerOfTen(int exponent) {
                long long out = 1;
                for (int i = 0; i < exponent; ++i) {
                    out *= 10;
                }
                return out;
            }

            /// The error for a series that is not one of the IEC 60063 series.
            Error noSeriesError(int series) {
                return Error{ErrorCode::InvalidArgument, std::format("there is no series E{}: there are E3, E6, E12, E24, E48, E96 and E192", series)};
            }

            /// A decimal and the series E`series` around it, each as a whole number of
            /// units at the place of the last digit of the longer of the two, so that
            /// they may be compared exactly.
            struct SeriesNeighbours {
                /// The decimal's digits.
                long long digits = 0;
                /// The greatest of the series' no greater than `digits`.
                long long below = 0;
                /// The least of the series' no less than `digits`, which is the next
                /// decade's first value when the series' ends below it.
                long long above = 0;
                /// The next decade's first value.
                long long decade = 0;
                /// The series' values, in digits.
                int figures = 2;
                /// The decimal's exponent, after the rounding neighboursOf() does.
                int exponent = 0;
            };

            /// `decimal` and the series E`series` around it, scaled to compare.  No more
            /// digits than a long long holds are kept, with room for the series'.  None
            /// for another series.
            std::optional<SeriesNeighbours> neighboursOf(const Decimal& decimal, int series) {
                const auto found = seriesOf(series);
                if (!found) {
                    return std::nullopt;
                }
                const Decimal rounded = roundedAt(decimal, decimal.exponent - 14, Rounding::Nearest);
                const int width = std::max(static_cast<int>(rounded.digits.size()), found->figures);
                SeriesNeighbours out;
                for (const char c : rounded.digits) {
                    out.digits = out.digits * 10 + (c - '0');
                }
                out.digits *= powerOfTen(width - static_cast<int>(rounded.digits.size()));
                const long long scale = powerOfTen(width - found->figures);
                out.decade = powerOfTen(width);
                out.above = out.decade;
                for (std::size_t i = 0; i < found->values.size(); i += found->stride) {
                    const long long value = found->values[i] * scale;
                    if (value <= out.digits) {
                        out.below = value;
                    }
                    if (value >= out.digits && out.above == out.decade) {
                        out.above = value;
                    }
                }
                out.figures = found->figures;
                out.exponent = rounded.exponent;
                return out;
            }

            /// The series' value `chosen`, one of those around a decimal scaled as
            /// neighboursOf() scales it, as a Number.
            Number seriesNumber(long long chosen, const SeriesNeighbours& neighbours, bool negative) {
                // Its first digit is where the magnitude's is, or one higher for the next
                // decade's.
                const int exponent = neighbours.exponent + (chosen == neighbours.decade ? 1 : 0);
                return Number{valueOf(Decimal{negative, std::to_string(chosen), exponent}), exponent - (neighbours.figures - 1)};
            }

            /// The IEEE 315-1975 class designation letters `use`'s reference starts
            /// with, in upper case.
            std::string kindOf(const Subject& use, bool literal) {
                std::string letters;
                for (const char c : use.field("Reference", literal)) {
                    if (std::isalpha(static_cast<unsigned char>(c)) == 0) {
                        break;
                    }
                    letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                return letters;
            }

            /// The field holding the quantity a symbol of the kind `letters` name
            /// is chosen by, whose unit inferredUnit() with no field gives (our
            /// table); empty for kinds without one.
            std::string_view principalField(std::string_view letters) {
                static constexpr std::pair<std::string_view, std::string_view> fields[] = {
                    {"R", "Resistance"}, {"RT", "Resistance"}, {"C", "Capacitance"}, {"L", "Inductance"},
                    {"F", "Current"},    {"BT", "Capacity"},   {"Y", "Frequency"},
                };
                const auto* const found = std::ranges::find(fields, letters, &std::pair<std::string_view, std::string_view>::first);
                return found == std::ranges::end(fields) ? std::string_view() : found->second;
            }

            /// The unit inferredUnit() with no field gives.
            std::string principalUnit(const Subject& use, bool literal) {
                if (const std::string_view field = principalField(kindOf(use, literal)); !field.empty()) {
                    if (std::string unit = inferredUnit(use, field, literal); !unit.empty()) {
                        return unit;
                    }
                }
                return inferredUnit(use, "Value", literal);
            }

            /// The unit a symbol of the kind IEEE 315-1975's class designation
            /// letters `letters` name gives field `field`, as inferredUnit()
            /// says; empty when none.
            std::string_view kindUnit(std::string_view letters, std::string_view field) {
                struct Entry {
                    std::string_view letters;
                    std::string_view field;
                    std::string_view unit;
                };

                static constexpr Entry table[] = {
                    {"C", "Value", "F"},
                    {"C", "Capacitance", "F"},
                    {"C", "Voltage", "V"},
                    {"C", "Rated Voltage", "V"},
                    {"C", "Maximum Voltage", "V"},
                    {"R", "Value", omega},
                    {"R", "Resistance", omega},
                    {"R", "Power", "W"},
                    {"R", "Power Dissipation", "W"},
                    {"RT", "Value", omega},
                    {"RT", "Resistance", omega},
                    {"RT", "Power", "W"},
                    {"RT", "Power Dissipation", "W"},
                    {"L", "Value", "H"},
                    {"L", "Inductance", "H"},
                    {"L", "Current", "A"},
                    {"L", "Rated Current", "A"},
                    {"L", "Saturation Current", "A"},
                    {"L", "DC Resistance", omega},
                    {"F", "Value", "A"},
                    {"F", "Current", "A"},
                    {"F", "Rated Current", "A"},
                    {"F", "Voltage", "V"},
                    {"F", "Rated Voltage", "V"},
                    {"BT", "Value", "V"},
                    {"BT", "Voltage", "V"},
                    {"BT", "Capacity", "Ah"},
                    {"Y", "Value", "Hz"},
                    {"Y", "Frequency", "Hz"},
                    {"Y", "Load Capacitance", "F"},
                    {"D", "Voltage", "V"},
                    {"D", "Reverse Voltage", "V"},
                    {"D", "Forward Voltage", "V"},
                    {"D", "Current", "A"},
                    {"D", "Forward Current", "A"},
                    {"CR", "Voltage", "V"},
                    {"CR", "Reverse Voltage", "V"},
                    {"CR", "Forward Voltage", "V"},
                    {"CR", "Current", "A"},
                    {"CR", "Forward Current", "A"},
                    {"VR", "Value", "V"},
                    {"VR", "Voltage", "V"},
                    {"VR", "Power", "W"},
                };
                const auto sameIgnoringCase = [](std::string_view a, std::string_view b) {
                    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
                               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
                           });
                };
                for (const Entry& entry : table) {
                    if (entry.letters == letters && sameIgnoringCase(entry.field, field)) {
                        return entry.unit;
                    }
                }
                return {};
            }

            // --- functions ---------------------------------------------------------

            constexpr std::size_t any = std::numeric_limits<std::size_t>::max();

            std::string_view typeName(ValueType type) {
                switch (type) {
                    case ValueType::Text:
                        return "text";
                    case ValueType::Boolean:
                        return "true or false";
                    case ValueType::Number:
                        return "a number";
                    case ValueType::Array:
                        return "an array";
                    case ValueType::Function:
                        return "a function";
                    case ValueType::Null:
                        return "null";
                    case ValueType::Dynamic:
                        return "of a type decided as it is worked out";
                }
                return {};
            }

            /// Whether a value of type `from` is taken where `to` is wanted; where
            /// Dynamic is, any is.
            /// What attribute `attribute` reads as: its type, or Dynamic for one
            /// that may read as null.
            ValueType readType(const Attribute& attribute) {
                return attribute.optional ? ValueType::Dynamic : attribute.type;
            }

            bool converts(ValueType from, ValueType to) {
                using enum ValueType;
                return from == to || from == Dynamic || to == Dynamic || (from == Number && to == Text) || (from == Text && to == Boolean);
            }

            /// What to say after a value of type `from` is refused where `to` is
            /// wanted.
            std::string_view hint(ValueType from, ValueType to) {
                using enum ValueType;
                if (from == Text && to == Number) {
                    return ": number(...) reads text as one";
                }
                if (from == Boolean && to == Text) {
                    return ": string(...) writes it as text";
                }
                return {};
            }

            /// How a comparison of two values compares.
            struct Comparison {
                bool pattern = false;  ///< By regular expression, else as equal.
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

            bool isOrder(std::string_view function) {
                return function == "<" || function == "<=" || function == ">" || function == ">=";
            }

            bool isArithmetic(std::string_view function) {
                return function == "+" || function == "-" || function == "*" || function == "/";
            }

            /// What a function takes, and gives: each argument's type, the last
            /// for all after it, and how many it takes.
            struct Signature {
                std::vector<ValueType> takes;
                std::size_t least = 0;
                std::size_t most = any;
                ValueType gives = ValueType::Text;
            };

            /// How the function `function` rounds, if it is `round`, `floor` or
            /// `ceil`.
            std::optional<Rounding> roundingOf(std::string_view function) {
                return function == "round"   ? std::optional(Rounding::Nearest)
                       : function == "floor" ? std::optional(Rounding::Down)
                       : function == "ceil"  ? std::optional(Rounding::Up)
                                             : std::nullopt;
            }

            /// The series the function `function` gives a value of, and how, if it
            /// is one of `e3` to `e192`, `e3Exp` to `e192Exp`, `floorE3` to
            /// `floorE192` and `ceilE3` to `ceilE192`.
            struct SeriesFunction {
                int series = 0;
                Rounding how = Rounding::Nearest;
                bool byRatio = false;  ///< Nearest by ratio, not by difference.
            };

            std::optional<SeriesFunction> seriesFunctionOf(std::string_view function) {
                SeriesFunction out;
                if (function.starts_with("floorE")) {
                    out.how = Rounding::Down;
                    function.remove_prefix(6);
                } else if (function.starts_with("ceilE")) {
                    out.how = Rounding::Up;
                    function.remove_prefix(5);
                } else if (function.starts_with("e")) {
                    function.remove_prefix(1);
                    if (function.ends_with("Exp")) {
                        out.byRatio = true;
                        function.remove_suffix(3);
                    }
                } else {
                    return std::nullopt;
                }
                const auto [end, error] = std::from_chars(function.data(), function.data() + function.size(), out.series);
                if (error != std::errc{} || end != function.data() + function.size() || function.starts_with('0') || !seriesOf(out.series)) {
                    return std::nullopt;
                }
                return out;
            }

            /// Whether `function` is `foldl` or `foldr`.
            bool isFold(std::string_view function) {
                return function == "foldl" || function == "foldr";
            }

            /// Whether `function` takes a function, which it calls on the elements
            /// of an array.
            bool takesFunction(std::string_view function) {
                return function == "filter" || function == "map" || function == "containsMatching" || isFold(function);
            }

            /// What `function`, which takes a function, calls it with, for
            /// messages; its count of values is valuesCalledWith().
            std::string_view calledWith(std::string_view function) {
                return function == "foldl"   ? "two values, the value so far and an element"
                       : function == "foldr" ? "two values, an element and the value so far"
                                             : "one value, an element";
            }

            std::size_t valuesCalledWith(std::string_view function) {
                return isFold(function) ? 2 : 1;
            }

            /// What is known of an argument that is a function written there: how
            /// many parameters it has (0 for any other argument), and what it gives.
            struct Written {
                std::size_t parameters = 0;
                ValueType gives = ValueType::Dynamic;
            };

            /// A function of `parameters`, as messages show it.
            std::string shownFunction(const std::vector<std::string>& parameters) {
                std::string out = "{";
                for (const auto& parameter : parameters) {
                    out += (out.size() == 1 ? "" : ", ") + parameter;
                }
                return out + " -> ...}";
            }

            /// Whether `function` is `any`, `all` or `none`.
            bool isQuantifier(std::string_view function) {
                return function == "any" || function == "all" || function == "none";
            }

            /// Those of the functions FunctionApplicationExpression lists; for
            /// `==`, `!=`, `===`, `!==`, `if` and `string`, which take more than
            /// one type, only how many.  Where Dynamic is taken, any type is.
            std::optional<Signature> signatureOf(std::string_view function, const Language& language) {
                using enum ValueType;
                if (function == "[]") {
                    return Signature{{Array, Number}, 2, 2, Dynamic};
                }
                if (takesFunction(function)) {
                    return Signature{{Array, Function}, 2, 2, isFold(function) ? Dynamic : function == "containsMatching" ? Boolean : Array};
                }
                if (isQuantifier(function)) {
                    return Signature{{Array}, 1, 1, Boolean};
                }
                if (function == "length") {
                    return Signature{{Array}, 1, 1, Number};
                }
                if (function == "concat") {
                    return Signature{{Array, Text}, 2, 2, Text};
                }
                if (function == "contains") {
                    return Signature{{Array, Dynamic}, 2, 2, Boolean};
                }
                if (isArithmetic(function)) {
                    return Signature{{Number}, function == "-" ? 1U : 2U, 2, Number};
                }
                if (function == "++") {
                    return Signature{{Text}, 0, any, Text};
                }
                if (const auto comparison = comparisonOf(function)) {
                    return Signature{{Text}, 2, 2, Boolean};
                }
                if (isOrder(function)) {
                    return Signature{{Number}, 2, 2, Boolean};
                }
                if (function == "&&" || function == "||") {
                    return Signature{{Boolean}, 0, any, Boolean};
                }
                if (function == "!") {
                    return Signature{{Boolean}, 1, 1, Boolean};
                }
                if (function == "if") {
                    return Signature{{Boolean}, 3, 3, Text};
                }
                if (function == "number") {
                    return Signature{{Text}, 1, 1, Number};
                }
                if (function == "isNumeric") {
                    return Signature{{Text}, 1, 1, Boolean};
                }
                if (function == "unit" || function == "string") {
                    return Signature{{Text}, 1, 1, Text};
                }
                if (function == "inferredUnit") {
                    return Signature{{Text}, 0, 1, Text};
                }
                if (function == "siString") {
                    return Signature{{Number, Text, Boolean}, 1, 3, Text};
                }
                if (roundingOf(function)) {
                    return Signature{{Number}, 1, 2, Number};
                }
                if (seriesFunctionOf(function)) {
                    return Signature{{Number}, 1, 1, Number};
                }
                if (function == "rkm") {
                    return Signature{{Number, Text, Boolean}, 2, 3, Text};
                }
                if (const LanguageFunction* own = language.function(function)) {
                    return Signature{own->takes.empty() ? std::vector<ValueType>{Text} : own->takes, own->least, own->most, own->gives};
                }
                return std::nullopt;
            }

            /// The functions of the language and of `language`, as a message lists
            /// them.
            std::string functionNames(const Language& language) {
                std::vector<std::string> names{
                    "number",
                    "isNumeric",
                    "unit",
                    "inferredUnit",
                    "string",
                    "siString",
                    "rkm",
                    "round",
                    "floor",
                    "ceil",
                    "e3 to e192",
                    "e3Exp to e192Exp",
                    "floorE3 to floorE192",
                    "ceilE3 to ceilE192",
                    "length",
                    "concat",
                    "filter",
                    "map",
                    "foldl",
                    "foldr",
                    "containsMatching",
                    "contains",
                    "any",
                    "all",
                    "none"};
                for (const LanguageFunction& own : language.functions) {
                    names.push_back(own.name);
                }
                std::string out;
                for (std::size_t i = 0; i < names.size(); ++i) {
                    out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
                }
                return out;
            }

            std::string_view counted(std::size_t count) {
                static constexpr std::string_view words[] = {"no", "one", "two", "three"};
                return count < std::size(words) ? words[count] : "many";
            }

            /// What `function` gives applied to arguments of `types`, or what is
            /// wrong, setting `culprit` to the argument at fault, if one is.
            /// `written[i]`, if there is one, is what is known of argument i when it
            /// is a function written there.  `shown(i)` names argument i in
            /// messages.
            Result<ValueType> applicationType(const Language& language, std::string_view function, const std::vector<ValueType>& types,
                                              const std::vector<Written>& written, const std::function<std::string(std::size_t)>& shown, std::size_t& culprit) {
                using enum ValueType;
                culprit = any;
                const auto signature = signatureOf(function, language);
                if (!signature) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument,
                        std::format("there is no function {}: there are {}, besides the operators", function, functionNames(language))});
                }
                if (types.size() < signature->least || types.size() > signature->most) {
                    std::string takes;
                    if (function == "-") {
                        takes = "two arguments, or one to negate";
                    } else if (signature->least == 0 && signature->most == 1) {
                        takes = "one argument or none";
                    } else if (signature->least == signature->most) {
                        takes = std::format("{} argument{}", counted(signature->least), signature->least == 1 ? "" : "s");
                    } else {
                        takes = std::format("{} {} {} arguments", counted(signature->least), signature->least + 1 == signature->most ? "or" : "to",
                                            counted(signature->most));
                    }
                    return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} takes {}, not {}", function, takes, types.size())});
                }
                const auto refused = [&](std::size_t i, ValueType wanted) {
                    culprit = i;
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument,
                        std::format("{} takes {}, but {} is {}{}", function, typeName(wanted), shown(i), typeName(types[i]), hint(types[i], wanted))});
                };
                if (const auto comparison = comparisonOf(function); comparison && !comparison->pattern) {
                    if (types[0] == Function || types[1] == Function) {
                        culprit = types[0] == Function ? 0 : 1;
                        return std::unexpected(
                            Error{ErrorCode::InvalidArgument, std::format("{} compares no functions, and {} is one", function, shown(culprit))});
                    }
                    const bool unlike = types[0] != Dynamic && types[1] != Dynamic && (types[0] == Array) != (types[1] == Array);
                    if (unlike || (types[0] == Boolean && types[1] == Number) || (types[0] == Number && types[1] == Boolean)) {
                        culprit = 1;
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("{} compares like with like, but {} is {}, and {} is {}", function, shown(0),
                                                                    typeName(types[0]), shown(1), typeName(types[1]))});
                    }
                    return Boolean;
                }
                if (function == "if") {
                    if (!converts(types[0], Boolean)) {
                        return refused(0, Boolean);
                    }
                    // Of the value chosen, when they differ.
                    return types[1] == types[2] ? types[1] : Dynamic;
                }
                if (function == "string") {
                    if (types[0] == Array || types[0] == Function || types[0] == Null) {
                        culprit = 0;
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("string writes text, true or false, or a number, but {} is {}", shown(0), typeName(types[0]))});
                    }
                    return Text;
                }
                for (std::size_t i = 0; i < types.size(); ++i) {
                    const ValueType wanted = signature->takes[std::min(i, signature->takes.size() - 1)];
                    if (!converts(types[i], wanted)) {
                        return refused(i, wanted);
                    }
                }
                if (takesFunction(function) && written.size() > 1) {
                    const Written& given = written[1];
                    if (given.parameters != 0 && given.parameters != valuesCalledWith(function)) {
                        culprit = 1;
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("{} calls its function with {}, but {} has {} parameter{}", function, calledWith(function),
                                                                    shown(1), counted(given.parameters), given.parameters == 1 ? "" : "s")});
                    }
                    if ((function == "filter" || function == "containsMatching") && !converts(given.gives, Boolean)) {
                        culprit = 1;
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("{}'s function must give true or false, but {} gives {}{}", function, shown(1),
                                                                    typeName(given.gives), hint(given.gives, Boolean))});
                    }
                }
                return signature->gives;
            }

            ValueType typeOfValue(const Value& value);

            /// The language of the item the object attributes `through` lead
            /// to from an item of `language`.
            Result<const Language*> objectLanguage(const Language& language, const std::vector<std::string>& through) {
                const Language* at = &language;
                for (const std::string& name : through) {
                    const ObjectAttribute* object = at->object(name);
                    if (object == nullptr) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("@{} gives no item to read through", name)});
                    }
                    at = &object->language();
                }
                return at;
            }

            /// The item the object attributes `through` lead to from `use`;
            /// null when one gives none.
            const Subject* objectOf(const Subject& use, const std::vector<std::string>& through) {
                const Subject* at = &use;
                for (const std::string& name : through) {
                    at = at->object(name);
                    if (at == nullptr) {
                        return nullptr;
                    }
                }
                return at;
            }

            /// What an expression gives, and when it is a function written there,
            /// what that gives.
            struct Typed {
                ValueType type = ValueType::Text;
                Written written{};
            };

            /// What `expression`, written in functions with the parameters
            /// `names`, gives, as typeOf() says.
            Result<Typed> typed(const Expression& expression, std::vector<std::string_view>& names, const Language& language) {
                return qicad::visit(
                    [&names, &language](const auto& e) -> Result<Typed> {
                        using E = std::decay_t<decltype(e)>;
                        using enum ValueType;
                        if constexpr (std::is_same_v<E, ConstantExpression>) {
                            return Typed{typeOfValue(e.value)};
                        } else if constexpr (std::is_same_v<E, FieldValueExpression>) {
                            if (auto through = objectLanguage(language, e.through); !through) {
                                return std::unexpected(std::move(through.error()));
                            }
                            return Typed{Text};
                        } else if constexpr (std::is_same_v<E, AttributeValueExpression>) {
                            auto through = objectLanguage(language, e.through);
                            if (!through) {
                                return std::unexpected(std::move(through.error()));
                            }
                            const auto found = (*through)->attribute(e.attribute);
                            if (!found) {
                                return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("there is no attribute @{}", e.attribute)});
                            }
                            return Typed{readType(*found)};
                        } else if constexpr (std::is_same_v<E, ParameterExpression>) {
                            if (std::ranges::find(names, std::string_view(e.name)) == names.end()) {
                                return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("there is no parameter {} here", e.name)});
                            }
                            return Typed{Dynamic};
                        } else if constexpr (std::is_same_v<E, ArrayExpression>) {
                            for (const auto& element : e.elements) {
                                if (auto each = typed(element, names, language); !each) {
                                    return each;
                                }
                            }
                            return Typed{Array};
                        } else if constexpr (std::is_same_v<E, FunctionExpression>) {
                            if (e.parameters.empty()) {
                                return std::unexpected(Error{ErrorCode::InvalidArgument, "a function must have a parameter"});
                            }
                            for (std::size_t i = 0; i < e.parameters.size(); ++i) {
                                if (e.parameters[i].empty()) {
                                    return std::unexpected(Error{ErrorCode::InvalidArgument, "a function's parameters must have names"});
                                }
                                if (std::ranges::find(e.parameters.begin(), e.parameters.begin() + static_cast<std::ptrdiff_t>(i), e.parameters[i]) !=
                                    e.parameters.begin() + static_cast<std::ptrdiff_t>(i)) {
                                    return std::unexpected(
                                        Error{ErrorCode::InvalidArgument, std::format("{} names two of a function's parameters", e.parameters[i])});
                                }
                            }
                            names.insert(names.end(), e.parameters.begin(), e.parameters.end());
                            auto body = typed(e.body, names, language);
                            names.resize(names.size() - e.parameters.size());
                            if (!body) {
                                return body;
                            }
                            return Typed{Function, Written{e.parameters.size(), body->type}};
                        } else {
                            std::vector<ValueType> types;
                            std::vector<Written> written;
                            types.reserve(e.arguments.size());
                            written.reserve(e.arguments.size());
                            for (const auto& argument : e.arguments) {
                                auto each = typed(argument, names, language);
                                if (!each) {
                                    return each;
                                }
                                types.push_back(each->type);
                                written.push_back(each->written);
                            }
                            std::size_t culprit = any;
                            auto type =
                                applicationType(language, e.function, types, written, [](std::size_t i) { return std::format("argument {}", i + 1); }, culprit);
                            if (!type) {
                                return std::unexpected(std::move(type.error()));
                            }
                            return Typed{*type};
                        }
                    },
                    expression);
            }

            // --- evaluation --------------------------------------------------------

            std::string shownValue(const Value& value);

            /// `value` where text is wanted (which no array or function is: those
            /// are as messages show them).
            std::string asText(const Value& value) {
                if (const auto* text = std::get_if<std::string>(&value)) {
                    return *text;
                }
                if (const auto* number = std::get_if<Number>(&value)) {
                    return writtenNumber(*number);
                }
                if (const auto* truth = std::get_if<bool>(&value)) {
                    return *truth ? "true" : "false";
                }
                if (std::holds_alternative<NullValue>(value)) {
                    return "null";
                }
                return shownValue(value);
            }

            ValueType typeOfValue(const Value& value) {
                using enum ValueType;
                return std::visit(
                    []<class V>(const V&) {
                        return std::is_same_v<V, bool>                      ? Boolean
                               : std::is_same_v<V, modification::Number>    ? Number
                               : std::is_same_v<V, Indirect<ArrayValue>>    ? Array
                               : std::is_same_v<V, Indirect<FunctionValue>> ? Function
                               : std::is_same_v<V, NullValue>               ? Null
                                                                            : Text;
                    },
                    value);
            }

            /// `value` as messages show it: text quoted, an array as written, a
            /// function by its parameter.
            std::string shownValue(const Value& value) {
                if (const auto* text = std::get_if<std::string>(&value)) {
                    return std::format("'{}'", *text);
                }
                if (const auto* array = qicad::getIf<ArrayValue>(&value)) {
                    std::string out = "[";
                    for (const auto& element : array->elements) {
                        out += (out.size() == 1 ? "" : ", ") + shownValue(element);
                    }
                    return out + "]";
                }
                if (const auto* function = qicad::getIf<FunctionValue>(&value)) {
                    return shownFunction(function->parameters);
                }
                return asText(value);
            }

            /// Fails as `function` refusing it unless `value` is taken where
            /// `wanted` is: what an `if` whose values differ in type gives is
            /// looked at here, as it is worked out.
            Result<void> checked(const Value& value, ValueType wanted, std::string_view function) {
                const ValueType type = typeOfValue(value);
                if (converts(type, wanted)) {
                    return {};
                }
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument,
                    std::format("{} takes {}, but {} is {}{}", function, typeName(wanted), shownValue(value), typeName(type), hint(type, wanted))});
            }

            /// `value` where true or false is wanted, by what `wanting` says.
            Result<bool> truthOf(const Value& value, std::string_view wanting) {
                if (const auto* truth = std::get_if<bool>(&value)) {
                    return *truth;
                }
                if (!std::holds_alternative<std::string>(value)) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument, std::format("{} true or false, but {} is {}", wanting, shownValue(value), typeName(typeOfValue(value)))});
                }
                const std::string& text = std::get<std::string>(value);
                if (const auto truth = textTruth(text)) {
                    return *truth;
                }
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, std::format("{} true or false, and '{}' is neither (true and 1 are true, false "
                                                            "and 0 false)",
                                                            wanting, text)});
            }

            /// Whether `a` and `b` are equal, as `function`, `==` or one like it,
            /// finds them; fails where it compares no such values.
            Result<bool> equalValues(const Value& a, const Value& b, std::string_view function) {
                using enum ValueType;
                const ValueType types[] = {typeOfValue(a), typeOfValue(b)};
                if (types[0] == Function || types[1] == Function) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument,
                        std::format("{} compares no functions, and {} is one", function, shownValue(types[0] == Function ? a : b))});
                }
                if (types[0] == Null || types[1] == Null) {
                    // Only null is null: an attribute with no value reads as it.
                    return types[0] == types[1];
                }
                if ((types[0] == Array) != (types[1] == Array) || (types[0] == Boolean && types[1] == Number) || (types[0] == Number && types[1] == Boolean)) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument, std::format("{} compares like with like, but {} is {}, and {} is {}", function, shownValue(a),
                                                                typeName(types[0]), shownValue(b), typeName(types[1]))});
                }
                if (types[0] == Array) {
                    const auto& left = qicad::get<ArrayValue>(a).elements;
                    const auto& right = qicad::get<ArrayValue>(b).elements;
                    if (left.size() != right.size()) {
                        return false;
                    }
                    for (std::size_t i = 0; i < left.size(); ++i) {
                        auto equal = equalValues(left[i], right[i], function);
                        if (!equal || !*equal) {
                            return equal;
                        }
                    }
                    return true;
                }
                if (types[0] == Number && types[1] == Number) {
                    return agree(std::get<modification::Number>(a), std::get<modification::Number>(b));
                }
                if (types[0] == Number || types[1] == Number) {
                    const bool first = types[0] == Number;
                    return readsAs(std::get<std::string>(first ? b : a), std::get<modification::Number>(first ? a : b));
                }
                if (types[0] == Boolean || types[1] == Boolean) {
                    const std::string wanting = std::string(function) + " takes";
                    const auto left = truthOf(a, wanting);
                    const auto right = left ? truthOf(b, wanting) : left;
                    if (!right) {
                        return std::unexpected(right.error());
                    }
                    return *left == *right;
                }
                return std::get<std::string>(a) == std::get<std::string>(b);
            }

            /// `value`, which typeOf() makes a number.
            Number numberIn(const Value& value) {
                const auto* number = std::get_if<Number>(&value);
                return number != nullptr ? *number : Number{};
            }

            /// A number worked out, precise to `place` (as numberAt() makes it), if
            /// it can be written; `what` names it.
            Result<Value> finite(double value, long long place, std::string_view what) {
                if (!std::isfinite(value)) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} is too large to be written", what)});
                }
                return numberAt(value, place);
            }

            /// `function`, which applicationType() has passed with `values`'
            /// types, applied to them on `use`: those that evaluate every argument.
            Result<Value> call(std::string_view function, const std::vector<Value>& values, const Subject& use, bool stored, const Language& language) {
                if (const LanguageFunction* own = language.function(function)) {
                    return own->call(use, values, stored);
                }
                if (isArithmetic(function)) {
                    const Number a = numberIn(values[0]);
                    if (values.size() == 1) {
                        return Number{-a.value, a.place};
                    }
                    const Number b = numberIn(values[1]);
                    const std::string what = std::format("{} {} {}", writtenNumber(a), function, writtenNumber(b));
                    if (function == "/" && decimalAt(b).digits == "0") {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, what + " divides by zero"});
                    }
                    // As precise as the decimal arithmetic would give, but a quotient,
                    // which seldom ends, as numberAt() makes it.
                    const double value = function == "+"   ? a.value + b.value
                                         : function == "-" ? a.value - b.value
                                         : function == "*" ? a.value * b.value
                                                           : a.value / b.value;
                    const long long place = function == "*"   ? static_cast<long long>(a.place) + b.place
                                            : function == "/" ? (value == 0.0 ? a.place : std::numeric_limits<int>::min())
                                                              : std::min(a.place, b.place);
                    return finite(value, place, what);
                }
                if (function == "++") {
                    std::string out;
                    for (const auto& value : values) {
                        out += asText(value);
                    }
                    return out;
                }
                if (isOrder(function)) {
                    const Number a = numberIn(values[0]);
                    const Number b = numberIn(values[1]);
                    // Equal as == finds them.
                    const bool equal = agree(a, b);
                    return function == "<"    ? !equal && a.value < b.value
                           : function == "<=" ? equal || a.value < b.value
                           : function == ">"  ? !equal && a.value > b.value
                                              : equal || a.value > b.value;
                }
                if (function == "number" || function == "unit") {
                    const std::string text = asText(values[0]);
                    const auto quantity = parseQuantity(text);
                    if (!quantity) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidArgument, std::format("{} reads SI or RKM notation, and '{}' is not a number", function, text)});
                    }
                    return function == "number" ? Value(Number{quantity->value, quantity->place}) : Value(quantity->unit);
                }
                if (function == "isNumeric") {
                    // Whether number() reads it, read the same way, without reading it.
                    const bool numeric = parseQuantity(asText(values[0])).has_value();
                    return Value(numeric);
                }
                if (function == "inferredUnit") {
                    return values.empty() ? principalUnit(use, stored) : inferredUnit(use, asText(values[0]), stored);
                }
                if (function == "string") {
                    if (const ValueType type = typeOfValue(values[0]); type == ValueType::Array || type == ValueType::Function || type == ValueType::Null) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("string writes text, true or false, or a number, but {} is {}", shownValue(values[0]), typeName(type))});
                    }
                    return asText(values[0]);
                }
                if (function == "[]") {
                    const auto& elements = qicad::get<ArrayValue>(values[0]).elements;
                    const Number index = numberIn(values[1]);
                    const Decimal decimal = decimalAt(index);
                    if (decimal.negative || decimal.exponent - static_cast<int>(decimal.digits.size()) + 1 < 0) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("an array's elements are numbered 0, 1, 2 and on, and {} is not one of those numbers", writtenNumber(index))});
                    }
                    const double at = valueOf(decimal);
                    if (at >= static_cast<double>(elements.size())) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, elements.empty() ? std::format("[] has no element {}: it is empty", writtenNumber(index))
                                                                         : std::format("{} has no element {}: its elements are numbered 0 to {}",
                                                                                       shownValue(values[0]), writtenNumber(index), elements.size() - 1)});
                    }
                    return elements[static_cast<std::size_t>(at)];
                }
                if (isQuantifier(function)) {
                    // Every element looked at, so that one not true or false fails
                    // wherever it is.
                    std::size_t trues = 0;
                    const auto& elements = qicad::get<ArrayValue>(values[0]).elements;
                    for (const auto& element : elements) {
                        const auto truth = truthOf(element, std::format("{}'s elements must be", function));
                        if (!truth) {
                            return std::unexpected(truth.error());
                        }
                        trues += *truth ? 1U : 0U;
                    }
                    return function == "any" ? trues > 0 : function == "all" ? trues == elements.size() : trues == 0;
                }
                if (function == "contains") {
                    return std::ranges::any_of(qicad::get<ArrayValue>(values[0]).elements,
                                               [&](const Value& element) { return equalValues(element, values[1], "==").value_or(false); });
                }
                if (function == "length") {
                    return Number{static_cast<double>(qicad::get<ArrayValue>(values[0]).elements.size()), 0};
                }
                if (function == "concat") {
                    const std::string separator = asText(values[1]);
                    std::string out;
                    bool first = true;
                    for (const auto& element : qicad::get<ArrayValue>(values[0]).elements) {
                        if (const ValueType type = typeOfValue(element); !converts(type, ValueType::Text)) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument, std::format("concat joins text, and numbers as text, but {} is {}{}", shownValue(element),
                                                                        typeName(type), hint(type, ValueType::Text))});
                        }
                        out += (first ? "" : separator) + asText(element);
                        first = false;
                    }
                    return out;
                }
                if (const auto how = roundingOf(function)) {
                    int places = 0;
                    if (values.size() == 2) {
                        const Number count = numberIn(values[1]);
                        const Decimal decimal = decimalAt(count);
                        if (decimal.exponent - static_cast<int>(decimal.digits.size()) + 1 < 0 || decimal.exponent > 2) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                std::format("{}'s second argument is a whole number of decimal places, fewer than 1000, and {} is not", function,
                                            writtenNumber(count))});
                        }
                        places = static_cast<int>(valueOf(decimal));
                    }
                    const Number number = numberIn(values[0]);
                    const Number out = rounded(number, *how, places);
                    return finite(out.value, out.place, std::format("{}({}, {})", function, writtenNumber(number), places));
                }
                if (const auto series = seriesFunctionOf(function)) {
                    auto value = series->byRatio ? standardValueByRatio(numberIn(values[0]), series->series)
                                                 : standardValue(numberIn(values[0]), series->series, series->how);
                    if (!value) {
                        return std::unexpected(std::move(value.error()));
                    }
                    return *value;
                }
                bool plainMicro = false;
                if (values.size() == 3) {
                    auto truth = truthOf(values[2], std::format("{}'s third argument is", function));
                    if (!truth) {
                        return std::unexpected(std::move(truth.error()));
                    }
                    plainMicro = *truth;
                }
                const std::string unit = values.size() >= 2 ? asText(values[1]) : std::string();
                if (function == "siString") {
                    return siString(numberIn(values[0]), unit, plainMicro);
                }
                auto written = rkmString(numberIn(values[0]), unit, plainMicro);
                if (!written) {
                    return std::unexpected(std::move(written.error()));
                }
                return std::move(*written);
            }

            /// The parameters of the functions an expression is written in, as it
            /// is worked out: each one's name and value, innermost first.
            struct Scope {
                std::string_view name;
                const Value* value = nullptr;
                const Scope* outer = nullptr;
            };

            /// An expression made ready to evaluate: `stored` when its fields are
            /// to be read as stored, in `scope` (null outside any function).
            using Evaluator = std::function<Result<Value>(const Subject& use, bool stored, const Scope* scope)>;

            Result<std::regex> patternOf(const std::string& text) {
                try {
                    return std::regex(text, std::regex::ECMAScript);
                } catch (const std::regex_error& error) {
                    return std::unexpected(Error{ErrorCode::InvalidValue, std::format("'{}' is not a regular expression: {}", text, error.what())});
                }
            }

            Result<Evaluator> compiled(const Expression& expression, const Language& language);

            /// `filter`, `map`, `containsMatching`, `foldl` or `foldr` (`function`),
            /// applied to the array `array` gives and the function `given` gives.
            /// `literal` is that function when it is written there, its body
            /// compiled here once, else null, for one worked out, compiled as it is
            /// called.
            Result<Evaluator> callingEach(std::string function, Evaluator array, Evaluator given, const FunctionExpression* literal, const Language& language) {
                std::shared_ptr<const Evaluator> body;
                std::vector<std::string> parameters;
                if (literal != nullptr) {
                    auto made = compiled(literal->body, language);
                    if (!made) {
                        return made;
                    }
                    body = std::make_shared<const Evaluator>(std::move(*made));
                    parameters = literal->parameters;
                }
                return Evaluator([function = std::move(function), array = std::move(array), given = std::move(given), body = std::move(body),
                                  parameters = std::move(parameters),
                                  language = &language](const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                    auto list = array(use, stored, scope);
                    if (!list) {
                        return list;
                    }
                    if (auto taken = checked(*list, ValueType::Array, function); !taken) {
                        return std::unexpected(std::move(taken.error()));
                    }
                    // The body to call, its parameters' names, and the scope it is
                    // called in: here, or the one a function worked out was made in.
                    const Evaluator* run = body.get();
                    const std::vector<std::string>* names = &parameters;
                    const Scope* outer = scope;
                    Value held;
                    Evaluator madeHere;
                    std::vector<Scope> bound;
                    if (run == nullptr) {
                        auto value = given(use, stored, scope);
                        if (!value) {
                            return value;
                        }
                        if (auto taken = checked(*value, ValueType::Function, function); !taken) {
                            return std::unexpected(std::move(taken.error()));
                        }
                        held = std::move(*value);
                        const auto& made = qicad::get<FunctionValue>(held);
                        auto compiledBody = compiled(made.body, *language);
                        if (!compiledBody) {
                            return std::unexpected(std::move(compiledBody.error()));
                        }
                        madeHere = std::move(*compiledBody);
                        run = &madeHere;
                        names = &made.parameters;
                        outer = nullptr;
                        bound.reserve(made.bound.size());  // so that each outer stays put
                        for (const auto& [boundName, boundValue] : made.bound) {
                            bound.push_back(Scope{boundName, &boundValue, outer});
                            outer = &bound.back();
                        }
                    }
                    if (names->size() != valuesCalledWith(function)) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("{} calls its function with {}, but {} has {} parameter{}", function, calledWith(function),
                                                                    shownFunction(*names), counted(names->size()), names->size() == 1 ? "" : "s")});
                    }
                    // The function called with `first`, and `second` when it takes two.
                    const auto call = [&](const Value& first, const Value* second) -> Result<Value> {
                        std::array<Scope, 2> nodes{Scope{(*names)[0], &first, outer}, Scope{}};
                        const Scope* inner = nodes.data();
                        if (second != nullptr) {
                            nodes[1] = Scope{(*names)[1], second, inner};
                            inner = &nodes[1];
                        }
                        return (*run)(use, stored, inner);
                    };
                    const auto& elements = qicad::get<ArrayValue>(*list).elements;
                    if (isFold(function)) {
                        const bool left = function == "foldl";
                        if (elements.empty()) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                std::format("{} folds an array from its {} element, and [] has none", function, left ? "first" : "last")});
                        }
                        Value soFar = left ? elements.front() : elements.back();
                        for (std::size_t i = 1; i < elements.size(); ++i) {
                            auto next = left ? call(soFar, &elements[i]) : call(elements[elements.size() - 1 - i], &soFar);
                            if (!next) {
                                return next;
                            }
                            soFar = std::move(*next);
                        }
                        return soFar;
                    }
                    const std::string wanting = std::format("{}'s function must give", function);
                    std::vector<Value> out;
                    for (const auto& element : elements) {
                        auto result = call(element, nullptr);
                        if (!result) {
                            return result;
                        }
                        if (function == "map") {
                            out.push_back(std::move(*result));
                            continue;
                        }
                        const auto truth = truthOf(*result, wanting);
                        if (!truth) {
                            return std::unexpected(truth.error());
                        }
                        if (*truth && function == "containsMatching") {
                            return true;
                        }
                        if (*truth) {
                            out.push_back(element);
                        }
                    }
                    if (function == "containsMatching") {
                        return false;
                    }
                    return ArrayValue{std::move(out)};
                });
            }

            /// `expression`, which typeOf() has passed, made ready to evaluate:
            /// its constant patterns compiled.
            Result<Evaluator> compiled(const Expression& expression, const Language& language) {
                return qicad::visit(
                    [&language](const auto& e) -> Result<Evaluator> {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, ConstantExpression>) {
                            return Evaluator([value = e.value](const Subject&, bool, const Scope*) -> Result<Value> { return value; });
                        } else if constexpr (std::is_same_v<E, FieldValueExpression>) {
                            return Evaluator(
                                [field = e.field, literal = e.literal, through = e.through](const Subject& use, bool stored, const Scope*) -> Result<Value> {
                                    const Subject* object = objectOf(use, through);
                                    return object != nullptr ? object->field(field, literal || stored) : std::string();
                                });
                        } else if constexpr (std::is_same_v<E, AttributeValueExpression>) {
                            return Evaluator([attribute = e.attribute, through = e.through](const Subject& use, bool, const Scope*) -> Result<Value> {
                                const Subject* object = objectOf(use, through);
                                return object != nullptr ? object->attribute(attribute) : Result<Value>(Value(NullValue{}));
                            });
                        } else if constexpr (std::is_same_v<E, ParameterExpression>) {
                            return Evaluator([name = e.name](const Subject&, bool, const Scope* scope) -> Result<Value> {
                                for (const Scope* at = scope; at != nullptr; at = at->outer) {
                                    if (at->name == name) {
                                        return *at->value;
                                    }
                                }
                                return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("there is no parameter {} here", name)});
                            });
                        } else if constexpr (std::is_same_v<E, ArrayExpression>) {
                            std::vector<Evaluator> elements;
                            elements.reserve(e.elements.size());
                            for (const auto& element : e.elements) {
                                auto each = compiled(element, language);
                                if (!each) {
                                    return each;
                                }
                                elements.push_back(std::move(*each));
                            }
                            return Evaluator([elements = std::move(elements)](const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                                ArrayValue out;
                                out.elements.reserve(elements.size());
                                for (const auto& element : elements) {
                                    auto value = element(use, stored, scope);
                                    if (!value) {
                                        return value;
                                    }
                                    out.elements.push_back(std::move(*value));
                                }
                                return out;
                            });
                        } else if constexpr (std::is_same_v<E, FunctionExpression>) {
                            // A value: the function, and the parameters around it.
                            return Evaluator([function = e](const Subject&, bool, const Scope* scope) -> Result<Value> {
                                FunctionValue out{function.parameters, function.body, {}};
                                for (const Scope* at = scope; at != nullptr; at = at->outer) {
                                    out.bound.emplace_back(std::string(at->name), *at->value);
                                }
                                std::ranges::reverse(out.bound);
                                return out;
                            });
                        } else {
                            std::vector<Evaluator> arguments;
                            arguments.reserve(e.arguments.size());
                            for (const auto& argument : e.arguments) {
                                auto each = compiled(argument, language);
                                if (!each) {
                                    return each;
                                }
                                arguments.push_back(std::move(*each));
                            }
                            if (takesFunction(e.function)) {
                                return callingEach(e.function, std::move(arguments[0]), std::move(arguments[1]),
                                                   qicad::getIf<FunctionExpression>(&e.arguments[1]), language);
                            }
                            if (e.function == "&&" || e.function == "||") {
                                const bool all = e.function == "&&";
                                return Evaluator([arguments = std::move(arguments), all, wanting = e.function + " takes"](const Subject& use, bool stored,
                                                                                                                          const Scope* scope) -> Result<Value> {
                                    for (const auto& argument : arguments) {
                                        auto value = argument(use, stored, scope);
                                        if (!value) {
                                            return value;
                                        }
                                        const auto truth = truthOf(*value, wanting);
                                        if (!truth) {
                                            return std::unexpected(truth.error());
                                        }
                                        if (*truth != all) {
                                            return !all;
                                        }
                                    }
                                    return all;
                                });
                            }
                            if (e.function == "!") {
                                return Evaluator(
                                    [operand = std::move(arguments.front())](const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                                        auto value = operand(use, stored, scope);
                                        if (!value) {
                                            return value;
                                        }
                                        const auto truth = truthOf(*value, "! takes");
                                        if (!truth) {
                                            return std::unexpected(truth.error());
                                        }
                                        return !*truth;
                                    });
                            }
                            if (e.function == "if") {
                                return Evaluator([arguments = std::move(arguments)](const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                                    auto condition = arguments[0](use, stored, scope);
                                    if (!condition) {
                                        return condition;
                                    }
                                    const auto truth = truthOf(*condition, "if takes");
                                    if (!truth) {
                                        return std::unexpected(truth.error());
                                    }
                                    return arguments[*truth ? 1 : 2](use, stored, scope);
                                });
                            }
                            if (const auto comparison = comparisonOf(e.function)) {
                                std::optional<std::regex> constant;
                                if (const auto* pattern = std::get_if<ConstantExpression>(&e.arguments[1]); pattern && comparison->pattern) {
                                    auto made = patternOf(asText(pattern->value));
                                    if (!made) {
                                        return std::unexpected(std::move(made.error()));
                                    }
                                    constant = std::move(*made);
                                }
                                return Evaluator([arguments = std::move(arguments), how = *comparison, constant = std::move(constant), function = e.function](
                                                     const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                                    Value sides[2];
                                    for (std::size_t i = 0; i < 2; ++i) {
                                        auto value = arguments[i](use, stored || how.stored, scope);
                                        if (!value) {
                                            return value;
                                        }
                                        sides[i] = std::move(*value);
                                    }
                                    if (how.pattern) {
                                        for (const auto& side : sides) {
                                            if (auto taken = checked(side, ValueType::Text, function); !taken) {
                                                return std::unexpected(std::move(taken.error()));
                                            }
                                        }
                                        const std::string text = asText(sides[0]);
                                        if (constant) {
                                            return std::regex_match(text, *constant) == how.positive;
                                        }
                                        auto pattern = patternOf(asText(sides[1]));
                                        if (!pattern) {
                                            return std::unexpected(std::move(pattern.error()));
                                        }
                                        return std::regex_match(text, *pattern) == how.positive;
                                    }
                                    auto equal = equalValues(sides[0], sides[1], function);
                                    if (!equal) {
                                        return std::unexpected(std::move(equal.error()));
                                    }
                                    return *equal == how.positive;
                                });
                            }
                            // What each argument is to be, but true or false, which
                            // call() looks at; `string` takes any.
                            std::vector<ValueType> takes;
                            if (const auto signature = signatureOf(e.function, language); signature && e.function != "string") {
                                takes = signature->takes;
                            }
                            return Evaluator([function = e.function, arguments = std::move(arguments), takes = std::move(takes), language = &language](
                                                 const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                                std::vector<Value> values;
                                values.reserve(arguments.size());
                                for (std::size_t i = 0; i < arguments.size(); ++i) {
                                    auto value = arguments[i](use, stored, scope);
                                    if (!value) {
                                        return value;
                                    }
                                    if (!takes.empty()) {
                                        const ValueType wanted = takes[std::min(i, takes.size() - 1)];
                                        if (auto taken = wanted == ValueType::Boolean ? Result<void>() : checked(*value, wanted, function); !taken) {
                                            return std::unexpected(std::move(taken.error()));
                                        }
                                    }
                                    values.push_back(std::move(*value));
                                }
                                return call(function, values, use, stored, *language);
                            });
                        }
                    },
                    expression);
            }

            /// `expression` made ready to evaluate, if it can be taken as `type`;
            /// `what` names it in messages.
            Result<Evaluator> compiledAs(const Expression& expression, ValueType type, std::string_view what, const Language& language) {
                const auto found = typeOf(expression, language);
                if (!found) {
                    return std::unexpected(found.error());
                }
                const auto refused = [&](ValueType given) {
                    return Error{
                        ErrorCode::InvalidArgument, std::format("{} must be {}, but it is {}{}", what, typeName(type), typeName(given), hint(given, type))};
                };
                if (!converts(*found, type)) {
                    return std::unexpected(refused(*found));
                }
                auto made = compiled(expression, language);
                // True or false is looked at by truthOf().
                if (!made || *found != ValueType::Dynamic || type == ValueType::Boolean) {
                    return made;
                }
                return Evaluator(
                    [evaluator = std::move(*made), type, what = std::string(what)](const Subject& use, bool stored, const Scope* scope) -> Result<Value> {
                        auto value = evaluator(use, stored, scope);
                        if (value && !converts(typeOfValue(*value), type)) {
                            const ValueType given = typeOfValue(*value);
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                std::format("{} must be {}, but it is {}{}", what, typeName(type), typeName(given), hint(given, type))});
                        }
                        return value;
                    });
            }

            // --- transforms --------------------------------------------------------

            /// The attributes of `language` of which `attribute` is one that only
            /// one may be set of, if it is one.
            const ExclusiveAttributes* exclusiveOf(const Language& language, std::string_view attribute) {
                for (const ExclusiveAttributes& group : language.exclusive) {
                    if (std::ranges::find(group.attributes, attribute) != group.attributes.end()) {
                        return &group;
                    }
                }
                return nullptr;
            }

            /// `group`'s attributes, as messages list them: `@a, @b and @c`.
            std::string listed(const ExclusiveAttributes& group) {
                std::string out;
                for (std::size_t i = 0; i < group.attributes.size(); ++i) {
                    out += (i == 0 ? "" : i + 1 == group.attributes.size() ? " and " : ", ") + ("@" + group.attributes[i]);
                }
                return out;
            }

            /// Whether every item of `language` has field `field`, which may not
            /// be set to null.
            bool isRequired(const Language& language, std::string_view field) {
                return std::ranges::find(language.requiredFields, field) != language.requiredFields.end();
            }

            /// One `FIELD = VALUE` or `@ATTRIBUTE = VALUE` of a transform.
            struct Statement {
                const std::string* name = nullptr;
                bool attribute = false;
                const Expression* value = nullptr;
            };

            /// The statements of `transform`, in order.
            void flatten(const Transform& transform, std::vector<Statement>& out) {
                qicad::visit(
                    [&out](const auto& t) {
                        using T = std::decay_t<decltype(t)>;
                        if constexpr (std::is_same_v<T, FieldTransform>) {
                            out.push_back({&t.field, false, &t.value});
                        } else if constexpr (std::is_same_v<T, AttributeTransform>) {
                            out.push_back({&t.attribute, true, &t.value});
                        } else {
                            for (const auto& each : t.transforms) {
                                flatten(each, out);
                            }
                        }
                    },
                    transform);
            }

            bool applies(const Expression& expression, std::string_view function);

            /// Whether `value`, through a function in it, applies the function
            /// `function`.
            bool valueApplies(const Value& value, std::string_view function) {
                if (const auto* array = qicad::getIf<ArrayValue>(&value)) {
                    return std::ranges::any_of(array->elements, [function](const Value& each) { return valueApplies(each, function); });
                }
                if (const auto* made = qicad::getIf<FunctionValue>(&value)) {
                    return applies(made->body, function) ||
                           std::ranges::any_of(made->bound, [function](const auto& each) { return valueApplies(each.second, function); });
                }
                return false;
            }

            /// What an expression reads of its subject: the attributes and
            /// functions it names, and whether it reads a field.
            struct Reads {
                /// The item's own attributes, object attributes among them.
                std::set<std::string> attributes;
                /// Attributes read of objects.
                std::set<std::string> members;
                std::set<std::string> functions;
                bool fields = false;
            };

            void collectReads(const Expression& expression, Reads& reads);

            void collectValueReads(const Value& value, Reads& reads) {
                if (const auto* array = qicad::getIf<ArrayValue>(&value)) {
                    for (const Value& each : array->elements) {
                        collectValueReads(each, reads);
                    }
                } else if (const auto* made = qicad::getIf<FunctionValue>(&value)) {
                    collectReads(made->body, reads);
                    for (const auto& each : made->bound) {
                        collectValueReads(each.second, reads);
                    }
                }
            }

            void collectReads(const Expression& expression, Reads& reads) {
                qicad::visit(
                    [&reads](const auto& e) {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, ConstantExpression>) {
                            collectValueReads(e.value, reads);
                        } else if constexpr (std::is_same_v<E, FieldValueExpression>) {
                            if (e.through.empty()) {
                                reads.fields = true;
                            } else {
                                reads.attributes.insert(e.through.front());
                            }
                        } else if constexpr (std::is_same_v<E, AttributeValueExpression>) {
                            if (e.through.empty()) {
                                reads.attributes.insert(e.attribute);
                            } else {
                                reads.attributes.insert(e.through.front());
                                reads.members.insert(e.attribute);
                            }
                        } else if constexpr (std::is_same_v<E, ParameterExpression>) {
                        } else if constexpr (std::is_same_v<E, ArrayExpression>) {
                            for (const auto& each : e.elements) {
                                collectReads(each, reads);
                            }
                        } else if constexpr (std::is_same_v<E, FunctionExpression>) {
                            collectReads(e.body, reads);
                        } else {
                            reads.functions.insert(e.function);
                            for (const auto& each : e.arguments) {
                                collectReads(each, reads);
                            }
                        }
                    },
                    expression);
            }

            /// Whether an item of `own` lacks something `reads` names (see
            /// Subject::language()).
            bool lacks(const Reads& reads, const Language& own) {
                if (reads.fields && !own.fields) {
                    return true;
                }
                if (std::ranges::any_of(reads.attributes, [&own](const std::string& name) { return !own.attribute(name) && own.object(name) == nullptr; })) {
                    return true;
                }
                // Only the language's own functions can be lacked: those of the
                // expression language every item has.
                return std::ranges::any_of(reads.functions, [&own](const std::string& name) {
                    return signatureOf(name, Language{}) == std::nullopt && own.function(name) == nullptr;
                });
            }

            /// Whether `expression` applies the function `function` anywhere in it.
            bool applies(const Expression& expression, std::string_view function) {
                return qicad::visit(
                    [function](const auto& e) -> bool {
                        using E = std::decay_t<decltype(e)>;
                        const auto inside = [function](const Expression& each) {
                            return applies(each, function);
                        };
                        if constexpr (std::is_same_v<E, ConstantExpression>) {
                            return valueApplies(e.value, function);
                        } else if constexpr (std::is_same_v<E, FieldValueExpression> || std::is_same_v<E, ParameterExpression> ||
                                             std::is_same_v<E, AttributeValueExpression>) {
                            return false;
                        } else if constexpr (std::is_same_v<E, ArrayExpression>) {
                            return std::ranges::any_of(e.elements, inside);
                        } else if constexpr (std::is_same_v<E, FunctionExpression>) {
                            return applies(e.body, function);
                        } else {
                            return e.function == function || std::ranges::any_of(e.arguments, inside);
                        }
                    },
                    expression);
            }

            // --- text forms --------------------------------------------------------

            /// What a Token is.
            enum class TokenKind {
                End,
                Name,
                String,
                Number,
                Symbol,  ///< An operator or punctuation, spelled in `text`.
            };

            /// A word, number, string or sign of an expression.
            struct Token {
                TokenKind kind = TokenKind::End;
                std::string text;
                /// Where it starts, in bytes from the start of the text.
                std::size_t offset = 0;
            };

            /// An expression read, its type, and where its text is.
            struct Parsed {
                Expression expression;
                ValueType type = ValueType::Text;
                /// Its text's start and end, in bytes from the start of the text.
                std::size_t begin = 0;
                std::size_t end = 0;
                /// What is known of it when it is a function written there.
                Written written{};
            };

            /// Reads the text forms of predicates and transforms (see
            /// Schematic/SymbolModification.hpp), checking their types as it goes.
            class Parser {
            public:
                Parser(std::string_view text, const Language& language) : _text(text), _language(language) {}

                Result<Predicate> predicate() {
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
                    if (!converts(out->type, ValueType::Boolean)) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument, std::format("at column {}: a predicate must be true or false, but {} is {}", column(out->begin),
                                                                    source(*out), typeName(out->type))});
                    }
                    return std::move(out->expression);
                }

                Result<Transform> transform() {
                    skipSpaces();
                    Result<Transform> out;
                    if (_at < _text.size() && _text[_at] == '[') {
                        ++_at;
                        MultiTransform all;
                        std::set<std::pair<bool, std::string>> named;
                        std::map<const ExclusiveAttributes*, std::string> setOf;
                        do {
                            skipSpaces();
                            const std::size_t at = _at;
                            auto each = statement();
                            if (!each) {
                                return std::unexpected(std::move(each.error()));
                            }
                            const auto* attribute = std::get_if<AttributeTransform>(&*each);
                            const std::string shown = attribute != nullptr ? "@" + attribute->attribute : std::get<FieldTransform>(*each).field;
                            if (!named.emplace(attribute != nullptr, attribute != nullptr ? attribute->attribute : shown).second) {
                                return std::unexpected(Error{
                                    ErrorCode::InvalidArgument, std::format("at column {}: {} is set twice: every change reads the "
                                                                            "{} as it was, so set each once",
                                                                            column(at), shown, _language.subject)});
                            }
                            if (const ExclusiveAttributes* group = attribute != nullptr ? exclusiveOf(_language, attribute->attribute) : nullptr) {
                                if (const auto other = setOf.find(group); other != setOf.end()) {
                                    return std::unexpected(Error{
                                        ErrorCode::InvalidArgument, std::format("at column {}: {} and {} both {}: set one of {}", column(at), other->second,
                                                                                shown, group->effect, listed(*group))});
                                }
                                setOf.emplace(group, shown);
                            }
                            all.transforms.emplace_back(std::move(*each));
                        } while (isSymbol(","));
                        if (!isSymbol("]")) {
                            return std::unexpected(expected(", or ]"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        out = Transform(std::move(all));
                    } else {
                        auto one = statement();
                        if (!one) {
                            return std::unexpected(std::move(one.error()));
                        }
                        out = std::move(*one);
                    }
                    if (_token.kind != TokenKind::End) {
                        return std::unexpected(expected(_token.kind == TokenKind::Symbol && _token.text == "," ? "the end (a list of changes is bracketed)"
                                                                                                               : "an operator or the end"));
                    }
                    return out;
                }

            private:
                static bool isWordCharacter(char c) {
                    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
                }

                /// The end of the word (letters, digits and `_`) at `from`.
                [[nodiscard]] std::size_t wordEnd(std::size_t from) const {
                    while (from < _text.size() && isWordCharacter(_text[from])) {
                        ++from;
                    }
                    return from;
                }

                /// An attribute's name right after its `@`, at `_at`: `NAME`, or
                /// `(NAME)` with spaces inside the parentheses allowed.  Gives
                /// the name and where it ends, past any `)`; leaves `_at`.
                Result<std::pair<std::string, std::size_t>> attributeWord() const {
                    std::size_t from = _at;
                    const bool parenthesised = from < _text.size() && _text[from] == '(';
                    if (parenthesised) {
                        ++from;
                        while (from < _text.size() && std::isspace(static_cast<unsigned char>(_text[from])) != 0) {
                            ++from;
                        }
                    }
                    std::size_t end = wordEnd(from);
                    std::string name(_text.substr(from, end - from));
                    if (name.empty()) {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax,
                                                     std::format("at column {}: expected an attribute's name right after @{}", column(from), parenthesised ? "(" : "")});
                    }
                    if (parenthesised) {
                        while (end < _text.size() && std::isspace(static_cast<unsigned char>(_text[end])) != 0) {
                            ++end;
                        }
                        if (end == _text.size() || _text[end] != ')') {
                            return std::unexpected(Error{ErrorCode::InvalidSyntax, std::format("at column {}: expected ), found {}", column(end), foundAt(end))});
                        }
                        ++end;
                    }
                    return std::pair{std::move(name), end};
                }

                /// An attribute's name after `@`, from `_at` (when `settable`, one
                /// that can be set), which must exist.  Leaves `_at` after it.
                Result<std::string> attributeName(bool settable) {
                    const std::size_t begin = _at - 1;
                    auto word = attributeWord();
                    if (!word) {
                        return std::unexpected(std::move(word.error()));
                    }
                    auto [name, end] = std::move(*word);
                    const auto found = _language.attribute(name);
                    if (!found) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("at column {}: there is no attribute @{} (a field's value is written $(...))", column(begin), name)});
                    }
                    if (settable && !found->settable) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("at column {}: @{} cannot be set", column(begin), name)});
                    }
                    _at = end;
                    return name;
                }

                /// `@ATTRIBUTE = EXPRESSION`, from its `@` at `_at`.
                Result<Transform> attributeStatement() {
                    ++_at;
                    auto name = attributeName(true);
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    skipSpaces();
                    if (_at == _text.size() || _text[_at] != '=' || (_at + 1 < _text.size() && _text[_at + 1] == '=')) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax, std::format("at column {}: expected = after the attribute's name, found {}", column(_at), foundAt(_at))});
                    }
                    ++_at;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto value = expression();
                    if (!value) {
                        return std::unexpected(std::move(value.error()));
                    }
                    const Attribute attribute = *_language.attribute(*name);
                    const ValueType type = attribute.type;
                    const bool resets = attribute.nullable;
                    if (!converts(value->type, type) && !(resets && value->type == ValueType::Null)) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("at column {}: @{} is set to {}{}, but {} is {}{}", column(value->begin), *name, typeName(type),
                                        resets ? " or null" : "", source(*value), typeName(value->type), hint(value->type, type))});
                    }
                    return Transform(AttributeTransform{std::move(*name), std::move(value->expression)});
                }

                /// `FIELD = EXPRESSION` or `@ATTRIBUTE = EXPRESSION`, from `_at`.
                Result<Transform> statement() {
                    skipSpaces();
                    const std::size_t at = _at;
                    if (at < _text.size() && _text[at] == '@') {
                        return attributeStatement();
                    }
                    const bool quoted = at < _text.size() && (_text[at] == '\'' || _text[at] == '"');
                    auto name = rawName("=,[]", "the name of a field to set");
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    if (!quoted && name->starts_with('$')) {
                        std::string_view bare = *name;
                        bare.remove_prefix(bare.find('(') == std::string_view::npos ? 0 : bare.find('(') + 1);
                        if (bare.ends_with(')')) {
                            bare.remove_suffix(1);
                        }
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax,
                            std::format("at column {}: a field to set is named as it is, as {}, not {}", column(at), trimmed(bare), *name)});
                    }
                    if (_at == _text.size() || _text[_at] != '=') {
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax, std::format("at column {}: expected = after the field's name, found {}", column(_at), foundAt(_at))});
                    }
                    if (_at + 1 < _text.size() && _text[_at + 1] == '=') {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, std::format("at column {}: expected = (== compares), found {}", column(_at), foundAt(_at))});
                    }
                    ++_at;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto value = expression();
                    if (!value) {
                        return std::unexpected(std::move(value.error()));
                    }
                    if (!converts(value->type, ValueType::Text) && value->type != ValueType::Null) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("at column {}: a field is set to text, a number or null, but {} is {}{}", column(value->begin), source(*value),
                                        typeName(value->type), hint(value->type, ValueType::Text))});
                    }
                    if (value->type == ValueType::Null && isRequired(_language, *name)) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("at column {}: {} cannot be reset: every {} has one", column(value->begin), *name, _language.subject)});
                    }
                    return Transform(FieldTransform{std::move(*name), std::move(value->expression)});
                }

                /// A field's name from `_at`: quoted, or as it is up to one of
                /// `stops`, trimmed; `what` names it in messages.  Leaves `_at`
                /// after it.
                Result<std::string> rawName(std::string_view stops, std::string_view what) {
                    skipSpaces();
                    const std::size_t start = _at;
                    if (_at < _text.size() && (_text[_at] == '\'' || _text[_at] == '"')) {
                        auto quoted = readString();
                        if (!quoted) {
                            return quoted;
                        }
                        skipSpaces();
                        if (quoted->empty()) {
                            return std::unexpected(Error{ErrorCode::InvalidSyntax, std::format("at column {}: a field name cannot be empty", column(start))});
                        }
                        return quoted;
                    }
                    while (_at < _text.size() && stops.find(_text[_at]) == std::string_view::npos) {
                        ++_at;
                    }
                    const std::string_view name = trimmed(_text.substr(start, _at - start));
                    if (name.empty()) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, std::format("at column {}: expected {}, found {}", column(_at), what, foundAt(_at))});
                    }
                    return std::string(name);
                }

                // --- expressions, loosest first

                /// `VALUE if CONDITION else EXPRESSION`, or a disjunction.
                Result<Parsed> expression() {
                    auto value = chain("||", [this] { return conjunction(); });
                    if (!value || !isWord("if")) {
                        return value;
                    }
                    const std::size_t begin = value->begin;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto condition = chain("||", [this] { return conjunction(); });
                    if (!condition) {
                        return condition;
                    }
                    if (!isWord("else")) {
                        return std::unexpected(expected("else"));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto otherwise = expression();
                    if (!otherwise) {
                        return otherwise;
                    }
                    std::vector<Parsed> three;
                    three.push_back(std::move(*condition));
                    three.push_back(std::move(*value));
                    three.push_back(std::move(*otherwise));
                    return applied("if", std::move(three), begin);
                }

                Result<Parsed> conjunction() {
                    return chain("&&", [this] { return comparison(); });
                }

                Result<Parsed> comparison() {
                    return binary({"==", "!=", "~~", "!~", "===", "!==", "~~~", "!~~", "<", "<=", ">", ">="}, [this] { return join(); });
                }

                Result<Parsed> join() {
                    return chain("++", [this] { return sum(); });
                }

                Result<Parsed> sum() {
                    return binary({"+", "-"}, [this] { return product(); });
                }

                Result<Parsed> product() {
                    return binary({"*", "/"}, [this] { return unary(); });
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

                /// `!` and `-`, binding tighter than all but `[N]`.
                Result<Parsed> unary() {
                    if (!isSymbol("!") && !isSymbol("-")) {
                        return postfix();
                    }
                    std::string op = _token.text;
                    const std::size_t begin = _token.offset;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    auto operand = unary();
                    if (!operand) {
                        return operand;
                    }
                    std::vector<Parsed> one;
                    one.push_back(std::move(*operand));
                    return applied(std::move(op), std::move(one), begin);
                }

                /// A value, then any `[INDEX]`s, binding tightest.
                Result<Parsed> postfix() {
                    auto value = primary();
                    while (value && isSymbol("[")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        auto index = expression();
                        if (!index) {
                            return index;
                        }
                        if (!isSymbol("]")) {
                            return std::unexpected(expected("an operator or ]"));
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        const std::size_t begin = value->begin;
                        std::vector<Parsed> both;
                        both.push_back(std::move(*value));
                        both.push_back(std::move(*index));
                        value = applied("[]", std::move(both), begin);
                    }
                    return value;
                }

                Result<Parsed> primary() {
                    const Token at = _token;
                    if (at.kind == TokenKind::String) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{ConstantExpression{at.text}, ValueType::Text, at.offset, _end};
                    }
                    if (at.kind == TokenKind::Number) {
                        double value = 0.0;
                        const auto [end, error] = std::from_chars(at.text.data(), at.text.data() + at.text.size(), value);
                        if (error != std::errc{} || !std::isfinite(value)) {
                            return std::unexpected(
                                Error{ErrorCode::InvalidSyntax, std::format("at column {}: {} is too large for a number", column(at.offset), at.text)});
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        const auto reading = readingOf(at.text);
                        return Parsed{ConstantExpression{numberAt(value, reading ? placeOf(*reading, true) : 0)}, ValueType::Number, at.offset, _end};
                    }
                    if (isWord("true") || isWord("false")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{ConstantExpression{at.text == "true"}, ValueType::Boolean, at.offset, _end};
                    }
                    if (isWord("null")) {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{ConstantExpression{NullValue{}}, ValueType::Null, at.offset, _end};
                    }
                    if (isSymbol("$") || isSymbol("$$")) {
                        return fieldValue();
                    }
                    if (isSymbol("@")) {
                        return attributeValue(at);
                    }
                    if (isSymbol("[")) {
                        return arrayValue();
                    }
                    if (isSymbol("{")) {
                        return functionValue();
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
                    if (at.kind == TokenKind::Name && at.text != "if" && at.text != "else") {
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        if (isSymbol("(")) {
                            return application(at);
                        }
                        if (std::ranges::find(_parameters, at.text) != _parameters.end()) {
                            return Parsed{ParameterExpression{at.text}, ValueType::Dynamic, at.offset, _end};
                        }
                        // Each once, though an inner function's hides an outer's.
                        std::vector<std::string_view> named;
                        for (const auto& each : _parameters) {
                            if (std::ranges::find(named, each) == named.end()) {
                                named.push_back(each);
                            }
                        }
                        std::string parameters;
                        for (std::size_t i = 0; i < named.size(); ++i) {
                            parameters += std::string(i == 0 ? "" : i + 1 == named.size() ? " and " : ", ") + std::string(named[i]);
                        }
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax, std::format("at column {}: {} is not a value: a field's value is written $({}), and text is quoted{}",
                                                                  column(at.offset), at.text, at.text,
                                                                  named.empty()       ? std::string()
                                                                  : named.size() == 1 ? std::format("; the parameter here is {}", parameters)
                                                                                      : std::format("; the parameters here are {}", parameters))});
                    }
                    return std::unexpected(
                        expected("a value: a quoted string, a number, true, false, null, $(FIELD), $$(FIELD), @ATTRIBUTE, an array [...], a function "
                                 "{x -> ...}, an application of one NAME(...), or ("));
                }

                /// `[VALUE, ...]`, the current token its `[`.
                Result<Parsed> arrayValue() {
                    const std::size_t begin = _token.offset;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    ArrayExpression out;
                    if (!isSymbol("]")) {
                        while (true) {
                            auto element = expression();
                            if (!element) {
                                return element;
                            }
                            out.elements.push_back(std::move(element->expression));
                            if (!isSymbol(",")) {
                                break;
                            }
                            if (auto read = next(); !read) {
                                return std::unexpected(read.error());
                            }
                        }
                        if (!isSymbol("]")) {
                            return std::unexpected(expected(", or ]"));
                        }
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    return Parsed{Expression(std::move(out)), ValueType::Array, begin, _end};
                }

                /// `{PARAMETER -> VALUE}`, the current token its `{`.
                Result<Parsed> functionValue() {
                    const std::size_t begin = _token.offset;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    std::vector<std::string> parameters;
                    while (true) {
                        if (_token.kind != TokenKind::Name || isWord("true") || isWord("false") || isWord("null") || isWord("if") || isWord("else")) {
                            return std::unexpected(expected("the name of the function's parameter, as in {element -> isNumeric(element)}"));
                        }
                        if (std::ranges::find(parameters, _token.text) != parameters.end()) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidSyntax,
                                std::format("at column {}: {} names two of the function's parameters", column(_token.offset), _token.text)});
                        }
                        parameters.push_back(_token.text);
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        if (!isSymbol(",")) {
                            break;
                        }
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                    }
                    if (!isSymbol("->")) {
                        return std::unexpected(expected(", or -> after the parameters' names"));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    _parameters.insert(_parameters.end(), parameters.begin(), parameters.end());
                    auto body = expression();
                    _parameters.resize(_parameters.size() - parameters.size());
                    if (!body) {
                        return body;
                    }
                    if (!isSymbol("}")) {
                        return std::unexpected(expected("an operator or }"));
                    }
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    const std::size_t count = parameters.size();
                    Parsed out{Expression(FunctionExpression{std::move(parameters), std::move(body->expression)}), ValueType::Function, begin, _end};
                    out.written = Written{count, body->type};
                    return out;
                }

                /// An attribute, the current token `at` its first `@`.  It is
                /// `@ATTRIBUTE`, or through object attributes `@OBJECT.$(FIELD)`,
                /// `@OBJECT.$$(FIELD)` or `@OBJECT.@ATTRIBUTE`.
                Result<Parsed> attributeValue(const Token& at) {
                    std::vector<std::string> through;
                    const Language* language = &_language;
                    while (true) {
                        const std::size_t begin = _at - 1;
                        auto word = attributeWord();
                        if (!word) {
                            return std::unexpected(std::move(word.error()));
                        }
                        auto [name, end] = std::move(*word);
                        if (const ObjectAttribute* object = language->object(name); object != nullptr) {
                            if (end == _text.size() || _text[end] != '.') {
                                return std::unexpected(Error{ErrorCode::InvalidArgument,
                                                             std::format("at column {}: @{} is an item: read its fields and attributes as @{}.$(FIELD) "
                                                                         "and @{}.@ATTRIBUTE",
                                                                         column(begin), name, name, name)});
                            }
                            through.push_back(std::move(name));
                            language = &object->language();
                            _at = end + 1;
                            if (_text.substr(_at).starts_with("$$") || _text.substr(_at).starts_with("$")) {
                                const bool literal = _text.substr(_at).starts_with("$$");
                                _at += literal ? 2 : 1;
                                return fieldBody(at.offset, literal, std::move(through));
                            }
                            if (_at < _text.size() && _text[_at] == '@') {
                                ++_at;
                                continue;
                            }
                            return std::unexpected(Error{ErrorCode::InvalidSyntax,
                                                         std::format("at column {}: expected $(...), $$(...) or @ after ., found {}", column(_at), foundAt(_at))});
                        }
                        const auto found = language->attribute(name);
                        if (!found) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                through.empty() ? std::format("at column {}: there is no attribute @{} (a field's value is written $(...))", column(begin), name)
                                                : std::format("at column {}: {} has no attribute @{}", column(begin), language->subject, name)});
                        }
                        if (end < _text.size() && _text[end] == '.' && end + 1 < _text.size() && (_text[end + 1] == '$' || _text[end + 1] == '@')) {
                            std::string objects;
                            for (const ObjectAttribute& object : language->objects) {
                                objects += std::format("{}@{}", objects.empty() ? "" : " or ", object.name);
                            }
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                std::format("at column {}: @{} is a value, not an item, so nothing is read through it with .{}", column(begin), name,
                                            objects.empty() ? std::string() : std::format(" (read through {})", objects))});
                        }
                        _at = end;
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{AttributeValueExpression{std::move(name), std::move(through)}, readType(*found), at.offset, _end};
                    }
                }

                /// `$(FIELD)` or `$$(FIELD)`, the current token its `$` or `$$`.
                Result<Parsed> fieldValue() {
                    const std::size_t begin = _token.offset;
                    const bool literal = isSymbol("$$");
                    return fieldBody(begin, literal, {});
                }

                /// The rest of `$(FIELD)` or `$$(FIELD)`, from after its `$`
                /// or `$$`, read through the object attributes `through`.
                Result<Parsed> fieldBody(std::size_t begin, bool literal, std::vector<std::string> through) {
                    // `$NAME`: a name of one word, right after the `$`.
                    if (_at < _text.size() && isWordCharacter(_text[_at])) {
                        const std::size_t end = wordEnd(_at);
                        std::string name(_text.substr(_at, end - _at));
                        _at = end;
                        if (auto read = next(); !read) {
                            return std::unexpected(read.error());
                        }
                        return Parsed{FieldValueExpression{std::move(name), literal, std::move(through)}, ValueType::Text, begin, _end};
                    }
                    skipSpaces();
                    if (_at == _text.size() || _text[_at] != '(') {
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax,
                            std::format("at column {}: expected ( after {}, found {}", column(_at), literal ? "$$" : "$", foundAt(_at))});
                    }
                    ++_at;
                    auto name = rawName(")", "a field's name");
                    if (!name) {
                        return std::unexpected(std::move(name.error()));
                    }
                    if (_at == _text.size() || _text[_at] != ')') {
                        return std::unexpected(Error{ErrorCode::InvalidSyntax, std::format("at column {}: expected ), found {}", column(_at), foundAt(_at))});
                    }
                    ++_at;
                    if (auto read = next(); !read) {
                        return std::unexpected(read.error());
                    }
                    return Parsed{FieldValueExpression{std::move(*name), literal, std::move(through)}, ValueType::Text, begin, _end};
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
                    std::vector<ValueType> types;
                    std::vector<Written> written;
                    types.reserve(operands.size());
                    written.reserve(operands.size());
                    for (const auto& each : operands) {
                        types.push_back(each.type);
                        written.push_back(each.written);
                    }
                    std::size_t culprit = any;
                    const auto type = applicationType(
                        _language, function, types, written, [this, &operands](std::size_t i) { return std::string(source(operands[i])); }, culprit);
                    if (!type) {
                        const std::size_t at = culprit < operands.size() ? operands[culprit].begin : begin;
                        return std::unexpected(Error{type.error().code, std::format("at column {}: {}", column(at), type.error().message)});
                    }
                    FunctionApplicationExpression out{std::move(function), {}};
                    out.arguments.reserve(operands.size());
                    for (auto& each : operands) {
                        out.arguments.push_back(std::move(each.expression));
                    }
                    return Parsed{Expression(std::move(out)), *type, begin, _end};
                }

                /// The text `parsed` was read from.
                [[nodiscard]] std::string_view source(const Parsed& parsed) const { return _text.substr(parsed.begin, parsed.end - parsed.begin); }

                [[nodiscard]] bool isSymbol(std::string_view text) const { return _token.kind == TokenKind::Symbol && _token.text == text; }

                [[nodiscard]] bool isWord(std::string_view text) const { return _token.kind == TokenKind::Name && _token.text == text; }

                /// The column, counted in characters from 1, of byte `offset`.
                [[nodiscard]] std::size_t column(std::size_t offset) const {
                    return 1 + static_cast<std::size_t>(std::ranges::count_if(_text.substr(0, offset), [](char c) {
                               return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U;  // not a UTF-8 continuation byte
                           }));
                }

                /// What is at byte `at`, for messages.
                [[nodiscard]] std::string foundAt(std::size_t at) const { return at >= _text.size() ? std::string("the end") : takeWord(at); }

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

                void skipSpaces() {
                    while (_at < _text.size() && isSpace(_text[_at])) {
                        ++_at;
                    }
                }

                /// The string whose opening quote is at `_at`, leaving `_at` after
                /// its closing one.
                Result<std::string> readString() {
                    const std::size_t start = _at;
                    const char quote = _text[_at];
                    std::string text;
                    for (++_at; _at < _text.size() && _text[_at] != quote; ++_at) {
                        // Other backslashes are kept, as regular expressions have them.
                        if (_text[_at] == '\\' && _at + 1 < _text.size() && (_text[_at + 1] == quote || _text[_at + 1] == '\\')) {
                            ++_at;
                        }
                        text += _text[_at];
                    }
                    if (_at == _text.size()) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, std::format("at column {}: the string is not closed with {}", column(start), quote)});
                    }
                    ++_at;
                    return text;
                }

                /// Reads the next token.
                Result<void> next() {
                    _end = _at;
                    skipSpaces();
                    _token = Token{TokenKind::End, {}, _at};
                    if (_at == _text.size()) {
                        return {};
                    }
                    const char c = _text[_at];
                    const auto isNameStart = [](char ch) {
                        return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_' || static_cast<unsigned char>(ch) >= 0x80;
                    };
                    if (c == '\'' || c == '"') {
                        auto text = readString();
                        if (!text) {
                            return std::unexpected(std::move(text.error()));
                        }
                        _token.kind = TokenKind::String;
                        _token.text = std::move(*text);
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
                            const std::string word = takeWord(start);
                            return std::unexpected(Error{
                                ErrorCode::InvalidSyntax,
                                std::format("at column {}: {} is not a number: number('{}') reads it as one", column(start), word, word)});
                        }
                        _token.kind = TokenKind::Number;
                        _token.text = std::string(_text.substr(start, _at - start));
                        return {};
                    }
                    // The longest first.
                    for (const std::string_view symbol : {"===", "!==", "~~~", "!~~", "==", "!=", "~~", "!~", "&&", "||", "$$", "++", "<=", ">=", "->"}) {
                        if (_text.substr(_at).starts_with(symbol)) {
                            _at += symbol.size();
                            _token.kind = TokenKind::Symbol;
                            _token.text = std::string(symbol);
                            return {};
                        }
                    }
                    if (std::string_view("!()[]{},=+-*/$<>@").find(c) != std::string_view::npos) {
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
                    while (end < _text.size() && !isSpace(_text[end])) {
                        ++end;
                    }
                    return std::string(_text.substr(start, end - start));
                }

                std::string_view _text;
                const Language& _language;
                std::size_t _at = 0;
                /// Where the token before the current one ends.
                std::size_t _end = 0;
                Token _token;
                /// The parameters of the functions being read, outermost first.
                std::vector<std::string> _parameters;
            };

        }  // namespace

        Number Number::of(double value) {
            if (!std::isfinite(value)) {
                return Number{value, 0};
            }
            const Decimal decimal = decimalOf(value, significantDigits);
            // A whole number written out with its zeros counts to units.
            const int last = decimal.exponent - static_cast<int>(decimal.digits.size()) + 1;
            return Number{value, last > 0 && last <= mostZeros ? 0 : last};
        }

        std::optional<Quantity> parseQuantity(std::string_view text) {
            const auto reading = readingOf(text);
            const auto value = reading ? readValue(*reading, true) : std::optional<double>();
            if (!value) {
                return std::nullopt;
            }
            return Quantity{*value, reading->unit, numberAt(*value, placeOf(*reading, true)).place};
        }

        std::string numberString(Number number) {
            return writtenNumber(number);
        }

        std::string siString(Number number, std::string_view unit, bool plainMicro) {
            return siString(valueOf(decimalAt(number)), unit, plainMicro);
        }

        Result<std::string> rkmString(Number number, std::string_view unit, bool plainMicro) {
            return rkmString(valueOf(decimalAt(number)), unit, plainMicro);
        }

        Number rounded(Number number, Rounding how, int places) {
            const int place = std::clamp(-places, -400, 400);
            return Number{valueOf(roundedAt(decimalAt(number), place, how)), std::max(number.place, place)};
        }

        Result<Number> standardValue(Number number, int series, Rounding how) {
            Decimal decimal = decimalAt(number);
            const auto found = neighboursOf(decimal, series);
            if (!found) {
                return std::unexpected(noSeriesError(series));
            }
            if (decimal.digits == "0") {
                return Number{0.0, number.place};
            }
            // The series is of magnitudes: down for a negative number is up for its
            // magnitude.
            const Rounding magnitude = !decimal.negative || how == Rounding::Nearest ? how : how == Rounding::Down ? Rounding::Up : Rounding::Down;
            const long long digits = found->digits;
            const long long below = found->below;
            const long long above = found->above;
            const long long chosen = magnitude == Rounding::Down ? below : magnitude == Rounding::Up ? above : digits - below < above - digits ? below : above;
            return seriesNumber(chosen, *found, decimal.negative);
        }

        Result<Number> standardValueByRatio(Number number, int series) {
            Decimal decimal = decimalAt(number);
            const auto found = neighboursOf(decimal, series);
            if (!found) {
                return std::unexpected(noSeriesError(series));
            }
            if (decimal.digits == "0") {
                return Number{0.0, number.place};
            }
            // Nearest by ratio: of the two around it, the one it is the smaller multiple
            // of, so where their geometric mean is, and the greater when it is as much a
            // multiple of each.  Both are whole numbers of the same units, each below
            // 2^53 and so exact as a double, and comparing their products as doubles is
            // far finer than a number's precision of significantDigits.
            const double squared = static_cast<double>(found->digits) * static_cast<double>(found->digits);
            const double around = static_cast<double>(found->below) * static_cast<double>(found->above);
            return seriesNumber(squared < around ? found->below : found->above, *found, decimal.negative);
        }

        std::string numberString(double value) {
            const Decimal decimal = decimalOf(value);
            return (decimal.negative ? "-" : "") + written(decimal.digits, decimal.exponent);
        }

        std::string siString(double value, std::string_view unit, bool plainMicro) {
            const Decimal decimal = decimalOf(value);
            const int power = decimal.digits == "0" ? 0 : engineeringPower(decimal.exponent);
            return (decimal.negative ? "-" : "") + written(decimal.digits, decimal.exponent - power) + std::string(prefixFor(power, plainMicro)) +
                   std::string(unitRead(unit));
        }

        Result<std::string> rkmString(double value, std::string_view unit, bool plainMicro) {
            const Decimal decimal = decimalOf(value);
            const int power = decimal.digits == "0" ? 0 : engineeringPower(decimal.exponent);
            std::string marker(prefixFor(power, plainMicro));
            if (marker.empty()) {
                const std::string_view first = characterAt(unitRead(unit), 0);
                marker = first == omega ? std::string("R") : std::string(first);
            }
            const std::string number = plain(decimal.digits, decimal.exponent - power);
            const std::size_t point = number.find('.');
            std::string whole = number.substr(0, point);
            const std::string fraction = point == std::string::npos ? std::string() : number.substr(point + 1);
            const std::string sign = decimal.negative ? "-" : "";
            if (marker.empty()) {
                if (!fraction.empty()) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument, std::format("rkm: {} has a fraction and no prefix, so needs a unit, whose "
                                                                "letter stands for its decimal point",
                                                                numberString(value))});
                }
                return sign + whole;
            }
            if (whole == "0" && !fraction.empty()) {
                whole.clear();  // R47
            }
            return sign + whole + marker + fraction;
        }

        std::string inferredUnit(const Subject& use, std::string_view field, bool literal) {
            if (const auto quantity = parseQuantity(use.field(field, literal)); quantity && !quantity->unit.empty()) {
                return quantity->unit;
            }
            return std::string(kindUnit(kindOf(use, literal), field));
        }

        std::string inferredUnit(const Subject& use) {
            return principalUnit(use, false);
        }

        std::string_view quantityField(std::string_view reference) {
            std::string letters;
            for (const char c : reference) {
                if (std::isalpha(static_cast<unsigned char>(c)) == 0) {
                    break;
                }
                letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            return principalField(letters);
        }

        const ObjectAttribute* Language::object(std::string_view name) const {
            const auto found = std::ranges::find(objects, name, &ObjectAttribute::name);
            return found == objects.end() ? nullptr : &*found;
        }

        std::optional<Attribute> Language::attribute(std::string_view name) const {
            const auto found = std::ranges::find(attributes, name, &NamedAttribute::name);
            return found == attributes.end() ? std::nullopt : std::optional(found->attribute);
        }

        Language merged(std::string subject, const std::vector<const Language*>& languages) {
            Language out;
            out.subject = std::move(subject);
            out.fields = false;
            for (const Language* each : languages) {
                for (const NamedAttribute& named : each->attributes) {
                    const auto found = std::ranges::find(out.attributes, named.name, &NamedAttribute::name);
                    if (found == out.attributes.end()) {
                        NamedAttribute added = named;
                        added.attribute.optional = true;
                        out.attributes.push_back(std::move(added));
                        continue;
                    }
                    Attribute& attribute = found->attribute;
                    assert(attribute.type == named.attribute.type && "an attribute named alike in two languages must be of one type");
                    assert((attribute.type != ValueType::Array || attribute.elements == named.attribute.elements) &&
                           "an array attribute named alike in two languages must hold one type");
                    attribute.settable = attribute.settable || named.attribute.settable;
                    attribute.nullable = attribute.nullable || named.attribute.nullable;
                }
                for (const LanguageFunction& function : each->functions) {
                    if (out.function(function.name) == nullptr) {
                        out.functions.push_back(function);
                    }
                }
                for (const std::string& field : each->requiredFields) {
                    if (std::ranges::find(out.requiredFields, field) == out.requiredFields.end()) {
                        out.requiredFields.push_back(field);
                    }
                }
                for (const ExclusiveAttributes& group : each->exclusive) {
                    if (std::ranges::find(out.exclusive, group.attributes, &ExclusiveAttributes::attributes) == out.exclusive.end()) {
                        out.exclusive.push_back(group);
                    }
                }
                for (const ObjectAttribute& object : each->objects) {
                    if (out.object(object.name) == nullptr) {
                        out.objects.push_back(object);
                    }
                }
                out.fields = out.fields || each->fields;
            }
            // An object attribute several have reads in their languages,
            // merged as they are first read (the languages may not be made yet).
            for (ObjectAttribute& object : out.objects) {
                std::vector<std::function<const Language&()>> sources;
                for (const Language* each : languages) {
                    if (const ObjectAttribute* own = each->object(object.name)) {
                        sources.push_back(own->language);
                    }
                }
                if (sources.size() < 2) {
                    continue;
                }
                auto made = std::make_shared<std::optional<Language>>();
                auto once = std::make_shared<std::once_flag>();
                object.language = [made, once, sources, name = object.name]() -> const Language& {
                    std::call_once(*once, [&] {
                        std::vector<const Language*> each;
                        for (const auto& source : sources) {
                            each.push_back(&source());
                        }
                        *made = merged(name, each);
                    });
                    return **made;
                };
            }
            return out;
        }

        const LanguageFunction* Language::function(std::string_view name) const {
            const auto found = std::ranges::find(functions, name, &LanguageFunction::name);
            return found == functions.end() ? nullptr : &*found;
        }

        Result<ValueType> typeOf(const Expression& expression, const Language& language) {
            std::vector<std::string_view> names;
            auto out = typed(expression, names, language);
            if (!out) {
                return std::unexpected(std::move(out.error()));
            }
            return out->type;
        }

        Result<Test> compile(const Predicate& predicate, const Language& language) {
            auto made = compiledAs(predicate, ValueType::Boolean, "a predicate", language);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            Reads reads;
            collectReads(predicate, reads);
            return Test([evaluator = std::move(*made), reads = std::move(reads)](const Subject& subject) -> Result<bool> {
                auto value = evaluator(subject, false, nullptr);
                auto truth = value ? truthOf(*value, "a predicate must be") : Result<bool>(std::unexpected(std::move(value.error())));
                if (!truth) {
                    // A predicate that reads what the item lacks is false for it.
                    if (const Language* own = subject.language(); own != nullptr && lacks(reads, *own)) {
                        return false;
                    }
                }
                return truth;
            });
        }

        Result<bool> matches(const Predicate& predicate, const Subject& subject, const Language& language) {
            auto test = compile(predicate, language);
            if (!test) {
                return std::unexpected(std::move(test.error()));
            }
            return (*test)(subject);
        }

        Result<Value> evaluate(const Expression& expression, const Subject& subject, const Language& language) {
            if (const auto type = typeOf(expression, language); !type) {
                return std::unexpected(type.error());
            }
            auto made = compiled(expression, language);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            return (*made)(subject, false, nullptr);
        }

        Result<Assignments> assignments(const Transform& transform, const Subject& subject, const Language& language) {
            std::vector<Statement> all;
            flatten(transform, all);
            Assignments out;
            std::set<std::pair<bool, std::string_view>> named;
            std::map<const ExclusiveAttributes*, std::string> setOf;
            for (const Statement& each : all) {
                const std::string& name = *each.name;
                const std::string shown = each.attribute ? "@" + name : name;
                if (name.empty()) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, each.attribute ? "an attribute must have a name" : "a field must have a name"});
                }
                ValueType wanted = ValueType::Text;
                bool resettable = !isRequired(language, name);
                const Language* own = subject.language();
                if (!each.attribute && own != nullptr && !own->fields) {
                    // `NAME = ...` meant for the attribute is the likely slip.
                    const std::string hint = own->attribute(name) ? std::format(" (its attribute is written @{}, and read @{} rather than $({}))", name, name, name) : "";
                    return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("setting {}: a {} has no fields{}", shown, own->subject, hint)});
                }
                if (each.attribute) {
                    if (!language.attribute(name)) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("there is no attribute {}", shown)});
                    }
                    const auto found = (own != nullptr ? *own : language).attribute(name);
                    if (!found) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("setting {}: a {} has no {}", shown, own->subject, shown)});
                    }
                    if (!found->settable) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} cannot be set", shown)});
                    }
                    wanted = found->type;
                    resettable = found->nullable;
                    if (const ExclusiveAttributes* group = exclusiveOf(language, name)) {
                        if (const auto other = setOf.find(group); other != setOf.end()) {
                            return std::unexpected(Error{
                                ErrorCode::InvalidArgument,
                                std::format("{} and {} both {}: set one of {}", other->second, shown, group->effect, listed(*group))});
                        }
                        setOf.emplace(group, shown);
                    }
                }
                if (!named.emplace(each.attribute, name).second) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument,
                        std::format("{} is set twice: every change reads the {} as it was, so set each once", shown, language.subject)});
                }
                const auto refused = [&](const Error& error) {
                    return std::unexpected(Error{error.code, std::format("setting {}: {}", shown, error.message)});
                };
                const auto type = typeOf(*each.value, language);
                if (!type) {
                    return refused(type.error());
                }
                const auto wrongType = [&](ValueType found) {
                    return Error{
                        ErrorCode::InvalidArgument, std::format("its value must be {}{}, but it is {}{}", typeName(wanted), resettable ? " or null" : "",
                                                                typeName(found), hint(found, wanted))};
                };
                if (*type != ValueType::Null && !converts(*type, wanted)) {
                    return refused(wrongType(*type));
                }
                auto evaluator = compiled(*each.value, language);
                auto value = evaluator ? (*evaluator)(subject, false, nullptr) : Result<Value>(std::unexpected(evaluator.error()));
                if (!value) {
                    return refused(value.error());
                }
                const ValueType found = typeOfValue(*value);
                if (found == ValueType::Null) {
                    if (!resettable) {
                        return refused(Error{
                            ErrorCode::InvalidArgument, each.attribute ? std::format("{} cannot be reset", shown)
                                                                       : std::format("{} cannot be reset: every {} has one", shown, language.subject)});
                    }
                } else if (!converts(found, wanted)) {
                    return refused(wrongType(found));
                }
                if (!each.attribute) {
                    out.fields.push_back({name, found == ValueType::Null ? std::nullopt : std::optional(asText(*value))});
                    continue;
                }
                Value taken = std::move(*value);
                if (found != ValueType::Null) {
                    if (wanted == ValueType::Boolean) {
                        auto truth = truthOf(taken, std::format("{} is set to", shown));
                        if (!truth) {
                            return refused(truth.error());
                        }
                        taken = *truth;
                    } else if (wanted == ValueType::Text) {
                        taken = asText(taken);
                    } else if (wanted == ValueType::Array) {
                        const ValueType elements = (own != nullptr ? *own : language).attribute(name)->elements;
                        for (Value& element : qicad::get<ArrayValue>(taken).elements) {
                            const ValueType held = typeOfValue(element);
                            if (!converts(held, elements)) {
                                return refused(Error{
                                    ErrorCode::InvalidArgument, std::format("its elements must each be {}, but {} is {}{}", typeName(elements),
                                                                            shownValue(element), typeName(held), hint(held, elements))});
                            }
                            if (elements == ValueType::Text) {
                                element = asText(element);
                            } else if (elements == ValueType::Boolean) {
                                auto truth = truthOf(element, std::format("{} holds", shown));
                                if (!truth) {
                                    return refused(truth.error());
                                }
                                element = *truth;
                            }
                        }
                    }
                }
                out.attributes.push_back({name, std::move(taken)});
            }
            return out;
        }

        std::string textOf(const Value& value) {
            return asText(value);
        }

        bool calls(const Expression& expression, std::string_view function) {
            return applies(expression, function);
        }

        bool calls(const Transform& transform, std::string_view function) {
            std::vector<Statement> all;
            flatten(transform, all);
            return std::ranges::any_of(all, [function](const Statement& each) { return applies(*each.value, function); });
        }

        bool reads(const Expression& expression, std::string_view attribute) {
            Reads found;
            collectReads(expression, found);
            return found.attributes.contains(std::string(attribute)) || found.members.contains(std::string(attribute));
        }

        bool reads(const Transform& transform, std::string_view attribute) {
            std::vector<Statement> all;
            flatten(transform, all);
            return std::ranges::any_of(all, [attribute](const Statement& each) { return reads(*each.value, attribute); });
        }

        Result<Predicate> parsePredicate(std::string_view text, const Language& language) {
            return Parser(text, language).predicate();
        }

        Result<Transform> parseTransform(std::string_view text, const Language& language) {
            return Parser(text, language).transform();
        }

    }  // namespace modification

}  // namespace qicad
