// Simulation models: the grammar of symbols' `Sim.*` fields and the numbers in
// them, SPICE model libraries, and the model a component's fields select, as
// `docs/SPICE Netlist Export.md` describes them.
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/EmbeddedData.hpp"
#include "Detail/Files.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/Paths.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/Spice.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/LibraryPaths.hpp"
#include "KiCad/Project.hpp"

namespace kicad::detail {

    namespace {

        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

        bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

        /// Whether `c` separates a SPICE library's words: a space, tab or
        /// line feed (a form feed, vertical tab or lone `\r` is a word's).
        bool separates(char c) { return c == ' ' || c == '\t' || c == '\n'; }

        std::string uppered(std::string_view text) {
            std::string out(text);
            for (char& c : out) {
                if (c >= 'a' && c <= 'z') {
                    c = static_cast<char>(c - 'a' + 'A');
                }
            }
            return out;
        }

        bool sameText(std::string_view a, std::string_view b) { return asciiLowered(a) == asciiLowered(b); }

        bool startsWithText(std::string_view text, std::string_view prefix) { return text.size() >= prefix.size() && sameText(text.substr(0, prefix.size()), prefix); }

        std::string trimmed(std::string_view text) {
            std::size_t first = 0;
            while (first < text.size() && isSpace(text[first])) {
                ++first;
            }
            std::size_t last = text.size();
            while (last > first && isSpace(text[last - 1])) {
                --last;
            }
            return std::string(text.substr(first, last - first));
        }

        Error invalid(std::string message) { return Error{ErrorCode::InvalidValue, std::move(message)}; }

        // --- numbers -------------------------------------------------------------

        /// An SI prefix: how it is written, its SPICE suffix, and its scale.
        /// Prefixes SPICE has no letter for are written as exponents.
        struct Prefix {
            std::string_view text;
            std::string_view spice;
            double scale;
            bool exponent = false;
        };

        // Longer spellings first, so that `Meg` is not read as `M` and `eg`.
        constexpr Prefix prefixes[] = {
            {"Meg", "Meg", 1e6},  {"meg", "Meg", 1e6},  {"MEG", "Meg", 1e6},  {"\xC2\xB5", "u", 1e-6}, {"\xCE\xBC", "u", 1e-6},
            {"a", "e-18", 1e-18, true}, {"f", "f", 1e-15}, {"p", "p", 1e-12}, {"n", "n", 1e-9},  {"u", "u", 1e-6},
            {"m", "m", 1e-3},     {"k", "k", 1e3},      {"K", "k", 1e3},      {"M", "Meg", 1e6},  {"G", "G", 1e9},
            {"T", "T", 1e12},     {"P", "e15", 1e15, true},
        };

        /// Whether `text` is a unit after a number: letters, `Ω` or `Ω`, or nothing.
        bool isUnit(std::string_view text) {
            std::size_t i = 0;
            while (i < text.size()) {
                if (isLetter(text[i])) {
                    ++i;
                } else if (text.substr(i).starts_with("\xCE\xA9")) {
                    i += 2;
                } else if (text.substr(i).starts_with("\xE2\x84\xA6")) {
                    i += 3;
                } else {
                    return false;
                }
            }
            return true;
        }

        /// `text` without spaces, tabs and the no-break and thin spaces.
        std::string withoutSpaces(std::string_view text) {
            std::string out;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const std::string_view rest = text.substr(i);
                if (text[i] == ' ' || text[i] == '\t') {
                    continue;
                }
                if (rest.starts_with("\xC2\xA0")) {
                    i += 1;
                    continue;
                }
                if (rest.starts_with("\xE2\x80\x89") || rest.starts_with("\xE2\x80\xAF")) {
                    i += 2;
                    continue;
                }
                out += text[i];
            }
            return out;
        }

        /// The value of a decimal mantissa (`12`, `1.5`, `.5`, `2e-3`).
        double mantissaValue(const std::string& mantissa) { return std::strtod(mantissa.c_str(), nullptr); }

        /// A number written in the shortest form that keeps its value.
        std::string formatNumber(double value) {
            for (int precision = 1; precision <= 17; ++precision) {
                std::string text = std::format("{:.{}g}", value, precision);
                if (std::strtod(text.c_str(), nullptr) == value) {
                    return text;
                }
            }
            return std::format("{:.17g}", value);
        }

        struct SiNumber {
            /// Its sign and mantissa as SPICE writes them (`-4.7` for `-4k7`).
            std::string mantissa;
            const Prefix* prefix = nullptr;
            double value = 0.0;

            [[nodiscard]] std::string spice() const {
                if (!prefix) {
                    return mantissa;
                }
                if (prefix->exponent) {
                    return mantissa.find_first_of("eE") == std::string::npos ? mantissa + std::string(prefix->spice) : formatNumber(value);
                }
                return mantissa + std::string(prefix->spice);
            }
        };

        /// `raw` read as an SI-notation number: `[sign] mantissa [prefix] [unit]`,
        /// or `[sign] digits prefix digits [unit]` (`4k7`).
        std::optional<SiNumber> siNumber(std::string_view raw) {
            const std::string text = withoutSpaces(raw);
            const std::size_t n = text.size();
            std::size_t i = 0;
            std::string sign;
            if (i < n && (text[i] == '+' || text[i] == '-')) {
                sign = text[i++];
            }
            const std::size_t start = i;
            while (i < n && isDigit(text[i])) {
                ++i;
            }
            const std::size_t integerEnd = i;
            // The prefix standing for the decimal point: `4k7`, `1u5`, `2Meg2`.
            if (integerEnd > start && i < n && text[i] != '.' && text[i] != 'e' && text[i] != 'E') {
                for (const Prefix& prefix : prefixes) {
                    if (!std::string_view(text).substr(i).starts_with(prefix.text)) {
                        continue;
                    }
                    std::size_t j = i + prefix.text.size();
                    const std::size_t fraction = j;
                    while (j < n && isDigit(text[j])) {
                        ++j;
                    }
                    if (j > fraction && isUnit(std::string_view(text).substr(j))) {
                        SiNumber out;
                        out.mantissa = sign + text.substr(start, integerEnd - start) + "." + text.substr(fraction, j - fraction);
                        out.prefix = &prefix;
                        out.value = mantissaValue(out.mantissa) * prefix.scale;
                        return out;
                    }
                }
            }
            bool digits = integerEnd > start;
            if (i < n && text[i] == '.') {
                ++i;
                const std::size_t fraction = i;
                while (i < n && isDigit(text[i])) {
                    ++i;
                }
                digits = digits || i > fraction;
            }
            if (!digits) {
                return std::nullopt;
            }
            if (i < n && (text[i] == 'e' || text[i] == 'E')) {
                std::size_t j = i + 1;
                if (j < n && (text[j] == '+' || text[j] == '-')) {
                    ++j;
                }
                const std::size_t exponent = j;
                while (j < n && isDigit(text[j])) {
                    ++j;
                }
                if (j > exponent) {
                    i = j;
                }
            }
            SiNumber out;
            out.mantissa = sign + text.substr(start, i - start);
            const std::string_view rest = std::string_view(text).substr(i);
            for (const Prefix& prefix : prefixes) {
                if (rest.starts_with(prefix.text) && isUnit(rest.substr(prefix.text.size()))) {
                    out.prefix = &prefix;
                    break;
                }
            }
            if (!out.prefix && !isUnit(rest)) {
                return std::nullopt;
            }
            out.value = mantissaValue(out.mantissa) * (out.prefix ? out.prefix->scale : 1.0);
            return out;
        }

        /// `text` with its decimal and thousands separators normalised: of
        /// mixed separators the last is the decimal one; one kind repeated
        /// separates thousands; a single dot is a decimal point, and so is a
        /// single comma unless three digits follow it and its integer part is
        /// not a single zero (`1,500k` is 1500k, `0,100` is 0.1).
        std::optional<std::string> withNormalisedSeparators(std::string text) {
            const auto dots = std::ranges::count(text, '.');
            const auto commas = std::ranges::count(text, ',');
            if (dots > 0 && commas > 0) {
                const char decimal = text.rfind('.') > text.rfind(',') ? '.' : ',';
                if (std::ranges::count(text, decimal) > 1) {
                    return std::nullopt;
                }
                std::erase(text, decimal == '.' ? ',' : '.');
                std::ranges::replace(text, decimal, '.');
            } else if (dots + commas > 1) {
                std::erase(text, '.');
                std::erase(text, ',');
            } else if (dots + commas == 1) {
                const std::size_t at = text.find_first_of(".,");
                std::size_t after = at + 1;
                while (after < text.size() && isDigit(text[after])) {
                    ++after;
                }
                std::size_t before = at;
                while (before > 0 && isDigit(text[before - 1])) {
                    --before;
                }
                const std::string_view integer = std::string_view(text).substr(before, at - before);
                const bool thousands = text[at] == ',' && after - at - 1 == 3 && !integer.empty() && integer != "0";
                if (thousands) {
                    text.erase(at, 1);
                } else {
                    text[at] = '.';
                }
            }
            return text;
        }

        // --- tokens ----------------------------------------------------------------

        /// `text` split at white space, a `{...}` group (nested) or a quoted
        /// string kept whole; the characters of `separators` outside them
        /// separate too.  In a `library`, quotes are ordinary characters
        /// and only a `{` at an index `braced` gives runs to the first `}`.
        std::vector<std::string> tokens(std::string_view text, std::string_view separators = {}, bool library = false,
                                        const std::function<bool(std::size_t)>& braced = {}, std::vector<std::size_t>* starts = nullptr) {
            std::vector<std::string> out;
            std::string current;
            int braces = 0;
            char quote = 0;
            const auto flush = [&] {
                if (!current.empty()) {
                    out.push_back(std::move(current));
                    current.clear();
                }
            };
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                const bool space = library ? separates(c) : isSpace(c);
                if (starts && current.empty() && !space && separators.find(c) == std::string_view::npos) {
                    starts->push_back(i);
                }
                if (quote) {
                    current += c;
                    if (c == quote) {
                        quote = 0;
                    }
                } else if (braces > 0) {
                    current += c;
                    braces += c == '{' && !library ? 1 : c == '}' ? -1 : 0;
                } else if (c == '{' && (!library || (braced && braced(i)))) {
                    current += c;
                    braces = 1;
                } else if (!library && (c == '"' || c == '\'')) {
                    current += c;
                    quote = c;
                } else if (space || separators.find(c) != std::string_view::npos) {
                    flush();
                } else {
                    current += c;
                }
            }
            flush();
            return out;
        }

        /// Whether `word` can name a parameter: `[A-Za-z_][A-Za-z0-9_]*`.
        bool identifier(std::string_view word) {
            return !word.empty() && !isDigit(word.front()) &&
                   std::ranges::all_of(word, [](char c) { return isLetter(c) || isDigit(c) || c == '_'; });
        }

        Error misnamed(const std::string& word) { return invalid(word + " where a parameter's name should be"); }

        /// Assignments among `words` from `first`: `NAME=VALUE`, with any
        /// spaces about the `=` and the value perhaps empty (the next word
        /// is no value when it assigns too), and an `=` with no name before
        /// it is passed over.  Fails at a bare word (a `.subckt` header's
        /// parameters all assign), or a name no identifier().  A word
        /// `crossed` (the first of a `+` line) starting `=` names nothing
        /// before it: the white space before an `=` crosses no `+`.
        Result<std::vector<SimParameter>> assignments(const std::vector<std::string>& written, std::size_t first = 0,
                                                      const std::vector<bool>& crossedWritten = {}) {
            // A `,`, `(` or `)` ends an unbraced value, a separator
            // (`S(r=1,g=2)` is `r=1` and `g=2`, `r=f(1)` `r=f` and then `1)`):
            // what follows it a word of its own, read again.
            std::vector<std::string> words;
            std::vector<bool> crossed;
            for (std::size_t i = 0; i < written.size(); ++i) {
                std::string word = written[i];
                bool across = i < crossedWritten.size() && crossedWritten[i];
                while (true) {
                    // (Its value all of it after a word ending `=`, else
                    // what follows its own `=`.)
                    const bool afterEquals = !words.empty() && words.back().back() == '=';
                    const std::size_t equals = word.find('=');
                    const bool valued = afterEquals || equals != std::string::npos;
                    const std::size_t valueAt = afterEquals ? 0 : equals + 1;
                    const std::size_t close = valued ? word.find_first_of(",()", valueAt) : std::string::npos;
                    if (i < first || !valued || std::string_view(word).substr(valueAt).starts_with('{') || close == std::string::npos) {
                        words.push_back(std::move(word));
                        crossed.push_back(across);
                        break;
                    }
                    std::string after = word.substr(close + 1);
                    word.erase(close);
                    words.push_back(std::move(word));
                    crossed.push_back(across);
                    if (after.empty()) {
                        break;
                    }
                    word = std::move(after);
                    across = false;
                }
            }
            std::vector<SimParameter> out;
            const auto valueAt = [&](std::size_t i) { return i < words.size() && words[i].find('=') == std::string::npos; };
            for (std::size_t i = first; i < words.size(); ++i) {
                const std::string& word = words[i];
                const std::size_t equals = word.find('=');
                if (equals == 0) {
                    continue;
                }
                if (equals != std::string::npos) {
                    if (!identifier(word.substr(0, equals))) {
                        return std::unexpected(misnamed(word.substr(0, equals)));
                    }
                    std::string value = word.substr(equals + 1);
                    if (value.empty() && valueAt(i + 1)) {
                        value = words[++i];
                    }
                    out.push_back({word.substr(0, equals), std::move(value)});
                } else if (i + 1 < words.size() && words[i + 1].front() == '=' && !(i + 1 < crossed.size() && crossed[i + 1])) {
                    if (!identifier(word)) {
                        return std::unexpected(misnamed(word));
                    }
                    std::string value = words[++i].substr(1);
                    if (value.empty() && valueAt(i + 1)) {
                        value = words[++i];
                    }
                    out.push_back({word, std::move(value)});
                } else {
                    return std::unexpected(invalid("a bare " + word + " among its parameters"));
                }
            }
            return out;
        }

        /// Whether an assignment starts at `words[i]`: `NAME=...`, or a name
        /// before a word starting `=`, the name an identifier() (else the
        /// word is a terminal's, `{x}=1` and all).
        bool assignmentAt(const std::vector<std::string>& words, std::size_t i, const std::vector<bool>& crossed = {}) {
            const std::size_t equals = words[i].find('=');
            return (equals != std::string::npos && equals > 0 && identifier(std::string_view(words[i]).substr(0, equals))) ||
                   (equals == std::string::npos && i + 1 < words.size() && words[i + 1].front() == '=' && identifier(words[i]) &&
                    !(i + 1 < crossed.size() && crossed[i + 1]));
        }

        /// A `.subckt` header's terminals (into `pins`) and parameters, its
        /// words from the name's on.  The parameters start at the first
        /// assignment, or at `params:` when an assignment follows it (else
        /// that is a terminal's name); an `=` with no name before it only
        /// separates (`= 5` is a terminal 5), as does one `crossed`
        /// (assignments()).
        Result<std::vector<SimParameter>> subcircuitHeader(const std::vector<std::string>& words, std::vector<std::string>& pins,
                                                           const std::vector<bool>& crossed = {}) {
            for (std::size_t i = 2; i < words.size(); ++i) {
                const std::string& word = words[i];
                if (word.front() == '=') {
                    if (word.size() > 1) {
                        pins.push_back(word.substr(1));
                    }
                    continue;
                }
                if (asciiLowered(word).starts_with("params:")) {
                    std::vector<std::string> after;
                    std::vector<bool> crossedAfter;
                    if (word.size() > 7) {
                        after.push_back(word.substr(7));
                        crossedAfter.push_back(false);
                    }
                    after.insert(after.end(), words.begin() + static_cast<std::ptrdiff_t>(i) + 1, words.end());
                    for (std::size_t j = i + 1; j < words.size(); ++j) {
                        crossedAfter.push_back(j < crossed.size() && crossed[j]);
                    }
                    if (!after.empty() && assignmentAt(after, 0, crossedAfter)) {
                        return assignments(after, 0, crossedAfter);
                    }
                    pins.push_back(word);
                    continue;
                }
                if (assignmentAt(words, i, crossed)) {
                    return assignments(words, i, crossed);
                }
                pins.push_back(word);
            }
            return {};
        }

        /// A `.model`'s parameters: `NAME=VALUE` (spaces about the `=`
        /// allowed, the value perhaps empty, as before a `)`), or `NAME
        /// VALUE` (white space separating enough, with no look ahead: a
        /// word takes the next as its value, `off is=1` `is` and then the
        /// value `=1` with no name), or a word with no value before a
        /// separator.  Fails (its message what is wrong) at a value with no
        /// name, a name no identifier() (`1n`, `foo$bar`), or a word with
        /// no value that ends the statement (`ended`: nothing separating
        /// it after).
        Result<std::vector<SimParameter>> modelParameters(const std::vector<std::string>& written, bool ended) {
            // `NAME=VALUE` as the words `NAME` and `=VALUE`.
            std::vector<std::string> words;
            for (const auto& word : written) {
                if (const std::size_t equals = word.find('='); equals != std::string::npos && equals > 0) {
                    words.push_back(word.substr(0, equals));
                    words.push_back(word.substr(equals));
                } else {
                    words.push_back(word);
                }
            }
            std::vector<SimParameter> out;
            const auto valueAt = [&](std::size_t i) { return i < words.size() && words[i].front() != '='; };
            for (std::size_t i = 0; i < words.size(); ++i) {
                const std::string& word = words[i];
                if (word.front() == '=') {
                    return std::unexpected(invalid("a value with no name"));
                }
                if (!identifier(word)) {
                    return std::unexpected(misnamed(word));
                }
                if (i + 1 < words.size() && words[i + 1].front() == '=') {
                    std::string value = words[++i].substr(1);
                    if (value.empty() && valueAt(i + 1)) {
                        value = words[++i];
                    }
                    out.push_back({word, std::move(value)});
                } else if (valueAt(i + 1)) {
                    out.push_back({word, words[++i]});
                } else if (i + 1 == words.size() && ended) {
                    return std::unexpected(invalid("a parameter " + word + " with no value at the statement's end"));
                } else {
                    out.push_back({word, std::string()});
                }
            }
            return out;
        }

        // --- the model types ---------------------------------------------------------

        using Role = SimulationParameter::Role;

        SimulationParameter parameter(std::string name, Role role, std::string spiceName = {}) {
            SimulationParameter out;
            out.name = std::move(name);
            out.role = role;
            out.spiceName = std::move(spiceName);
            return out;
        }

        struct SpiceDeviceParameter {
            std::string_view name;
            /// Its identifier's value, shared by its aliases.
            int id;
            bool flag;
            /// Whether ngspice marks it redundant: an alias.
            bool redundant;
        };

        struct SpiceDevice {
            std::string_view name;
            std::span<const SpiceDeviceParameter> instance;
            std::span<const SpiceDeviceParameter> model;
        };

#include "Detail/SpiceDevices.inc"

        /// The vocabulary of an ngspice device, from its parameter tables:
        /// its instance parameters that are no aliases, then all of its
        /// model's, each table in ngspice's order.  A model parameter
        /// sharing an instance parameter's name is named with an underscore
        /// appended (written without it).  The model's aliases and its
        /// polarity flags (`npn`, `pmos`, ...; `d` for a diode) are
        /// superfluous.
        std::vector<SimulationParameter> deviceParameters(std::string_view name) {
            const auto device = std::ranges::find(spiceDevices, name, &SpiceDevice::name);
            if (device == std::ranges::end(spiceDevices)) {
                return {};
            }
            static constexpr std::string_view polarity[] = {"d",   "npn",   "pnp",   "njf",    "pjf",    "nmf",  "pmf",
                                                            "nhfet", "phfet", "vdmosn", "vdmosp", "nmos", "pmos"};
            std::vector<SimulationParameter> out;
            std::set<std::string_view> instanceNames;
            for (const auto& entry : device->instance) {
                if (!entry.redundant) {
                    instanceNames.insert(entry.name);
                    SimulationParameter p = parameter(std::string(entry.name), Role::Instance);
                    p.id = entry.id;
                    p.flag = entry.flag;
                    out.push_back(std::move(p));
                }
            }
            for (const auto& entry : device->model) {
                const bool clashes = instanceNames.contains(entry.name);
                SimulationParameter p = parameter(std::string(entry.name) + (clashes ? "_" : ""), Role::Model, clashes ? std::string(entry.name) : std::string());
                p.id = entry.id;
                p.flag = entry.flag;
                p.superfluous = entry.redundant || (entry.flag && std::ranges::find(polarity, entry.name) != std::ranges::end(polarity));
                out.push_back(std::move(p));
            }
            return out;
        }

        std::vector<SimulationType> makeTypes() {
            std::vector<SimulationType> out;
            const auto add = [&](SimulationType type) { out.push_back(std::move(type)); };
            // A type with a closed vocabulary, all of its terminals required.
            const auto closed = [&](std::string device, std::string subtype, SimulationKind kind, std::string prefix, std::string spiceType,
                                    std::vector<std::string> terminals, std::vector<SimulationParameter> parameters) {
                SimulationType type;
                type.device = std::move(device);
                type.subtype = std::move(subtype);
                type.kind = kind;
                type.prefix = std::move(prefix);
                type.spiceType = std::move(spiceType);
                type.terminals = std::move(terminals);
                type.optionalFrom = type.terminals.size();
                type.parameters = std::move(parameters);
                add(std::move(type));
            };

            // Ideal and behavioral passives know only their value.
            for (const auto& [device, value] : {std::pair{"R", "r"}, std::pair{"C", "c"}, std::pair{"L", "l"}}) {
                closed(device, "", SimulationKind::Passive, device, "", {"+", "-"}, {parameter(value, Role::Positional)});
                closed(device, "=", SimulationKind::BehavioralPassive, device, "", {"+", "-"}, {parameter(value, Role::Positional)});
                if (std::string_view(device) == "R") {
                    closed("R", "POT", SimulationKind::Potentiometer, "A", "potentiometer", {"r0", "wiper", "r1"},
                           {parameter("r", Role::Model), parameter("pos", Role::Model, "position")});
                }
            }
            closed("K", "", SimulationKind::MutualInductance, "K", "", {}, {parameter("l1", Role::Positional), parameter("l2", Role::Positional), parameter("k", Role::Positional)});
            closed("TLINE", "", SimulationKind::TransmissionLine, "O", "LTRA", {"1+", "1-", "2+", "2-"}, {parameter("z0", Role::Model), parameter("td", Role::Model)});
            closed("TLINE", "RLGC", SimulationKind::TransmissionLine, "O", "LTRA", {"1+", "1-", "2+", "2-"},
                   {parameter("len", Role::Model), parameter("r", Role::Model), parameter("l", Role::Model), parameter("g", Role::Model), parameter("c", Role::Model)});
            // Switches: threshold and hysteresis as each model spells them; the
            // initial state is written positionally.
            for (const auto& [subtype, prefix, model, threshold, hysteresis] :
                 {std::tuple{"V", "S", "SW", "vt", "vh"}, std::tuple{"I", "W", "CSW", "it", "ih"}}) {
                closed("SW", subtype, SimulationKind::Switch, prefix, model, {"ctrl+", "ctrl-", "no+", "no-"},
                       {parameter("thr", Role::Model, threshold), parameter("his", Role::Model, hysteresis), parameter("ron", Role::Model),
                        parameter("roff", Role::Model), parameter("ic", Role::Instance)});
            }

            // Semiconductors: ngspice's vocabulary for the device each selects,
            // its instance parameters, then its model's.
            const auto semiconductor = [&](std::string device, std::string subtype, std::string prefix, std::string spiceType, int level, bool defaultLevel,
                                           std::string version, std::vector<std::string> terminals, std::size_t optionalFrom,
                                           std::string_view ngspiceDevice) {
                SimulationType type;
                type.device = std::move(device);
                type.subtype = std::move(subtype);
                type.kind = SimulationKind::Semiconductor;
                type.prefix = std::move(prefix);
                type.spiceType = std::move(spiceType);
                type.level = level;
                type.defaultLevel = defaultLevel;
                type.version = std::move(version);
                type.terminals = std::move(terminals);
                type.optionalFrom = optionalFrom;
                type.parameters = deviceParameters(ngspiceDevice);
                add(std::move(type));
            };
            semiconductor("D", "", "D", "D", 1, true, "", {"A", "K"}, 2, "dio");
            for (const char* device : {"NPN", "PNP"}) {
                semiconductor(device, "GUMMELPOON", "Q", device, 1, true, "", {"C", "B", "E", "<S>"}, 3, "bjt");
                semiconductor(device, "VBIC", "Q", device, 4, false, "", {"C", "B", "E", "<S>", "<TJ>"}, 3, "vbic");
                semiconductor(device, "HICUML2", "Q", device, 8, false, "", {"C", "B", "E", "S", "TJ"}, 5, "hicum2");
            }
            for (const auto& [device, spiceType] : {std::pair{"NJFET", "NJF"}, std::pair{"PJFET", "PJF"}}) {
                semiconductor(device, "SHICHMANHODGES", "J", spiceType, 1, true, "", {"D", "G", "S"}, 3, "jfet");
                semiconductor(device, "PARKERSKELLERN", "J", spiceType, 2, false, "", {"D", "G", "S"}, 3, "jfet2");
            }
            for (const auto& [device, spiceType] : {std::pair{"NMES", "NMF"}, std::pair{"PMES", "PMF"}}) {
                semiconductor(device, "STATZ", "Z", spiceType, 1, true, "", {"D", "G", "S"}, 3, "mes");
                semiconductor(device, "YTTERDAL", "Z", spiceType, 2, false, "", {"D", "G", "S"}, 3, "mesa");
                semiconductor(device, "HFET1", "Z", spiceType, 5, false, "", {"D", "G", "S"}, 3, "hfet1");
                semiconductor(device, "HFET2", "Z", spiceType, 6, false, "", {"D", "G", "S"}, 3, "hfet2");
            }
            struct Mos {
                const char* subtype;
                int level;
                const char* version;
                std::string_view device;
            };
            const Mos mosfets[] = {
                {"MOS1", 1, "", "mos1"},           {"MOS2", 2, "", "mos2"},           {"MOS3", 3, "", "mos3"},
                {"MOS6", 6, "", "mos6"},           {"MOS9", 9, "", "mos9"},           {"BSIM1", 4, "", "bsim1"},
                {"BSIM2", 5, "", "bsim2"},         {"BSIM3", 8, "", "bsim3"},         {"BSIM4", 14, "", "bsim4"},
                {"B4SOI", 10, "", "bsimsoi"},      {"B3SOIFD", 55, "", "bsim3soi_fd"}, {"B3SOIDD", 56, "", "bsim3soi_dd"},
                {"B3SOIPD", 57, "", "bsim3soi_pd"}, {"HISIM2", 68, "", "hisim2"},      {"HISIMHV1", 73, "1.2.4", "hisimhv1"},
                {"HISIMHV2", 73, "2.2.0", "hisimhv2"},
            };
            for (const auto& [device, vdmos] : {std::pair{"NMOS", "VDMOS NCHAN"}, std::pair{"PMOS", "VDMOS PCHAN"}}) {
                semiconductor(device, "VDMOS", "M", vdmos, 0, true, "", {"D", "G", "S", "<TJ>", "<TCASE>"}, 3, "vdmos");
                for (const auto& mos : mosfets) {
                    semiconductor(device, mos.subtype, "M", device, mos.level, mos.level == 1, mos.version, {"D", "G", "S", "B"}, 4, mos.device);
                }
            }

            // Sources: a DC magnitude (the DC source's and SIN's alone), the
            // function's arguments, then the AC clause and, for a voltage
            // source, its port.  Each with the default the setter fills with
            // (a pulse's period is the simulation's stop time; pink noise's
            // slope and the random spreads and rates are one).
            struct Argument {
                std::string name;
                std::string defaultValue;
            };
            struct Function {
                const char* subtype;
                std::vector<Argument> arguments;
            };
            const Function functions[] = {
                {"DC", {{"dc", ""}}},
                {"SIN", {{"dc", ""}, {"ampl", ""}, {"f", ""}, {"td", ""}, {"theta", ""}, {"phase", ""}}},
                {"PULSE", {{"v1", ""}, {"v2", ""}, {"td", ""}, {"tr", ""}, {"tf", ""}, {"tw", ""}, {"per", "tstop"}, {"np", ""}}},
                {"EXP", {{"v1", ""}, {"v2", ""}, {"td1", ""}, {"tau1", ""}, {"td2", ""}, {"tau2", ""}}},
                {"AM", {{"vo", ""}, {"vmo", ""}, {"vma", ""}, {"fm", ""}, {"fc", ""}, {"td", ""}, {"phasem", ""}, {"phasec", ""}}},
                {"SFFM", {{"vo", ""}, {"va", ""}, {"fm", ""}, {"mdi", ""}, {"fc", ""}, {"phasem", ""}, {"phasec", ""}}},
                {"PWL", {{"pwl", ""}}},
                {"WHITENOISE", {{"rms", "0"}, {"dt", "0"}}},
                {"PINKNOISE", {{"rms", "0"}, {"slope", "1"}, {"dt", "0"}}},
                {"BURSTNOISE", {{"ampl", "0"}, {"tcapt", "0"}, {"temit", "0"}}},
                {"RANDUNIFORM", {{"ts", "0"}, {"td", "0"}, {"range", "1"}, {"offset", "0"}}},
                {"RANDGAUSSIAN", {{"ts", "0"}, {"td", "0"}, {"stddev", "1"}, {"mean", "0"}}},
                {"RANDEXP", {{"ts", "0"}, {"td", "0"}, {"mean", "1"}, {"offset", "0"}}},
                {"RANDPOISSON", {{"ts", "0"}, {"td", "0"}, {"lambda", "1"}, {"offset", "0"}}},
            };
            for (const char* device : {"V", "I"}) {
                const bool current = std::string_view(device) == "I";
                for (const auto& function : functions) {
                    SimulationType type;
                    type.device = device;
                    type.subtype = function.subtype;
                    type.kind = SimulationKind::Source;
                    type.prefix = device;
                    type.terminals = {"+", "-"};
                    type.optionalFrom = 2;
                    for (const auto& argument : function.arguments) {
                        // A current source's levels are i1 and i2.
                        std::string name = argument.name;
                        if (current && (name == "v1" || name == "v2")) {
                            name[0] = 'i';
                        }
                        SimulationParameter p = parameter(name, name == "dc" ? Role::Instance : Role::Positional);
                        p.defaultValue = argument.defaultValue;
                        type.parameters.push_back(std::move(p));
                    }
                    type.parameters.push_back(parameter("ac", Role::Instance));
                    type.parameters.push_back(parameter("ph", Role::Instance));
                    if (!current) {
                        type.parameters.push_back(parameter("portnum", Role::Instance));
                        type.parameters.push_back(parameter("z0", Role::Instance));
                    }
                    add(std::move(type));
                }
                closed(device, "=", SimulationKind::BehavioralSource, "B", "", {"+", "-"}, {parameter(asciiLowered(device), Role::Positional)});
            }
            for (const char* device : {"E", "G"}) {
                closed(device, "", SimulationKind::Dependent, device, "", {"+", "-", "C+", "C-"}, {parameter("gain", Role::Positional)});
            }
            for (const char* device : {"F", "H"}) {
                closed(device, "", SimulationKind::Dependent, device, "", {"+", "-"}, {parameter("control", Role::Positional), parameter("gain", Role::Positional)});
            }
            closed("SUBCKT", "", SimulationKind::Subcircuit, "X", "", {}, {});
            closed("XSPICE", "", SimulationKind::CodeModel, "A", "", {}, {});
            closed("SPICE", "", SimulationKind::Raw, "", "", {}, {parameter("type", Role::Positional), parameter("model", Role::Positional), parameter("lib", Role::Positional)});
            for (const char* subtype : {"DEVICE", "DCDRIVER", "RECTDRIVER", "PRBSDRIVER"}) {
                closed("IBIS", subtype, SimulationKind::Ibis, "X", "", {}, {});
            }
            return out;
        }

        bool knownDevice(std::string_view device) {
            return std::ranges::any_of(simulationTypes(), [&](const SimulationType& type) { return type.device == device; });
        }

        /// The built-in type a library's `.model` selects: the first, in the
        /// table's order, whose `.model` type begins its type, apart from case
        /// (`DX`, `D-1` and `Diode` a diode, `NPNX` an NPN): D, a switch, LTRA
        /// (its impedance form) by that alone (a potentiometer never); the other
        /// semiconductors by their `level` too, as text up to its first dot
        /// (`2.0` is level 2, `2e0`, `'2'` and `{lv}` none), the family's
        /// default when it has none, and their `version` exactly (none for
        /// most).  Only those lowercase spellings select.  A type beginning
        /// VDMOS is one, P-channel when PCHAN is anywhere in it.  Null for a
        /// model whose type, level or version has no built-in element.
        const SimulationType* libraryModelType(const SpiceLibraryModel& definition) {
            const std::string type = uppered(definition.type);
            std::optional<std::string> level;
            std::string version;
            for (const auto& p : definition.parameters) {
                if (p.name == "level") {
                    level = p.value;
                } else if (p.name == "version") {
                    version = p.value;
                }
            }
            if (type.starts_with("VDMOS")) {
                return simulationType(type.find("PCHAN") != std::string::npos ? "PMOS" : "NMOS", "VDMOS");
            }
            const std::string levelText = level ? level->substr(0, level->find('.')) : std::string();
            for (const auto& candidate : simulationTypes()) {
                // (The potentiometer's spelling is generated only: none.)
                if (candidate.spiceType.empty() || candidate.subtype == "VDMOS" || candidate.kind == SimulationKind::Potentiometer ||
                    !type.starts_with(uppered(candidate.spiceType))) {
                    continue;
                }
                if (candidate.kind != SimulationKind::Semiconductor || candidate.device == "D") {
                    return &candidate;
                }
                if ((level ? std::to_string(candidate.level) == levelText : candidate.defaultLevel) && candidate.version == version) {
                    return &candidate;
                }
            }
            return nullptr;
        }

        /// Whether a library card's assignment `name`, unknown to `type`, is
        /// passed over rather than making the model a fallback: a
        /// manufacturer or type note on any semiconductor, and a few more
        /// each family's libraries commonly carry.
        bool ignoredOnLibraryCard(const SimulationType& type, std::string_view name) {
            if (type.kind != SimulationKind::Semiconductor) {
                return false;
            }
            const std::string lower = asciiLowered(name);
            const auto among = [&](std::initializer_list<std::string_view> names) { return std::ranges::find(names, lower) != names.end(); };
            if (among({"mfg", "type"})) {
                return true;
            }
            if (type.device == "D") {
                return among({"perim", "isw", "ns", "rsw", "cjsw", "vjsw", "mjsw", "fcs"});
            }
            if (type.device == "NPN" || type.device == "PNP") {
                return among({"icrating", "vceo"}) ||
                       (type.subtype == "GUMMELPOON" && among({"bvcbo", "nbvcbo", "tbvcbo1", "tbvcbo2", "bvbe", "ibvbe", "nbvbe"}));
            }
            if (type.subtype == "VDMOS") {
                return among({"vds", "ron", "qg"});
            }
            return false;
        }

        /// The first assignment of a library card that `type` does not know
        /// (and does not pass over).
        std::optional<std::string> unsupportedOnLibraryCard(const SimulationType& type, const SpiceLibraryModel& definition) {
            for (const auto& p : definition.parameters) {
                if (!libraryCardSelector(p.name) && !libraryCardParameter(type, p.name) && !ignoredOnLibraryCard(type, p.name)) {
                    return p.name;
                }
            }
            return std::nullopt;
        }

        std::optional<std::string> fieldOf(const SimulationInputs& inputs, const std::string& name) {
            const auto found = inputs.fields.find(name);
            return found == inputs.fields.end() ? std::nullopt : std::optional<std::string>(found->second);
        }

        /// The leading letters of a reference, in capitals (`R` for `r12`).
        std::string referencePrefix(std::string_view reference) {
            std::size_t end = 0;
            while (end < reference.size() && isLetter(reference[end])) {
                ++end;
            }
            return uppered(reference.substr(0, end));
        }

        /// The default mapping of an inferred two-terminal device: the
        /// lexically first active number to `+`, the second to `-`.
        std::vector<SimPinAssignment> inferredPins(const SimulationInputs& inputs) {
            std::vector<std::string> numbers = inputs.activePins;
            std::ranges::sort(numbers);
            return {{numbers[0], "+"}, {numbers[1], "-"}};
        }

        /// The terminal assignments: a single-unit symbol's `pins` as they
        /// are (a schematic pin may be assigned twice); a multi-unit symbol's,
        /// then each other unit's (migrated: migratedPins()), the first for
        /// each schematic pin kept (within one field too).
        Result<std::vector<SimPinAssignment>> mergedPins(const std::string& pins, const SimulationInputs& inputs) {
            if (!inputs.multiUnit) {
                // A single unit's, every assignment kept.
                return parseSimPins(pins);
            }
            std::vector<SimPinAssignment> out;
            std::set<std::string> seen;
            const auto merge = [&](const std::string& text) -> Result<void> {
                auto parsed = parseSimPins(text);
                if (!parsed) {
                    return std::unexpected(parsed.error());
                }
                for (auto& assignment : *parsed) {
                    if (seen.insert(assignment.symbolPin).second) {
                        out.push_back(std::move(assignment));
                    }
                }
                return {};
            };
            if (auto merged = merge(pins); !merged) {
                return std::unexpected(merged.error());
            }
            for (const auto& other : inputs.otherUnitPins) {
                if (auto merged = merge(other); !merged) {
                    return std::unexpected(merged.error());
                }
            }
            return out;
        }

        /// The intermediate `Sim_Pins`: model terminal indices for the
        /// library's pins in natural order, as explicit assignments; a two-pin
        /// passive's as `+` and `-`, reversed when its first index is 2.
        std::string convertedOldPins(const std::string& pins, const std::vector<std::string>& libraryPins, std::string_view device) {
            const auto words = tokens(pins);
            if ((device == "R" || device == "C" || device == "L") && libraryPins.size() == 2 && !words.empty()) {
                const bool reversed = words.front() == "2";
                return libraryPins[0] + (reversed ? "=- " : "=+ ") + libraryPins[1] + (reversed ? "=+" : "=-");
            }
            std::string out;
            for (std::size_t index = 0; index < words.size() && index < libraryPins.size(); ++index) {
                out += (out.empty() ? "" : " ") + libraryPins[index] + "=" + words[index];
            }
            return out;
        }

        /// The legacy `Spice_Node_Sequence` as assignments: its schematic
        /// pins (split at spaces, braces, colons, commas and semicolons) to
        /// successive one-based terminals.
        std::string nodeSequencePins(const std::string& sequence) {
            std::string pins;
            std::string number;
            std::size_t terminal = 0;
            for (const char c : sequence + " ") {
                if (isSpace(c) || c == '{' || c == '}' || c == ':' || c == ',' || c == ';') {
                    if (!number.empty()) {
                        pins += (pins.empty() ? "" : " ") + number + "=" + std::to_string(++terminal);
                        number.clear();
                    }
                } else {
                    number += c;
                }
            }
            return pins;
        }

        /// The current fields, and those that only older files have.
        constexpr std::array currentFields = {"Sim.Device", "Sim.Type", "Sim.Library", "Sim.Name", "Sim.Params", "Sim.Pins"};
        constexpr std::array intermediateFields = {"Sim_Device", "Sim_Type", "Sim_Params", "Sim_Pins"};
        constexpr std::array olderFields = {"Sim_Device",      "Sim_Type",    "Sim_Params",          "Sim_Pins",       "Spice_Primitive",
                                            "Spice_Model",     "Spice_Node_Sequence", "Spice_Lib_File", "Spice_Netlist_Enabled"};

        bool anyField(const std::map<std::string, std::string>& fields, std::span<const char* const> names) {
            return std::ranges::any_of(names, [&](const char* name) { return fields.contains(name); });
        }

        /// The `DC ` or `AC ` a source's Value may start with, and its
        /// magnitude: in SPICE notation when it is a number, else as written.
        std::optional<SimParameter> sourceValue(std::string_view value) {
            std::string text = trimmed(value);
            std::string name = "dc";
            if (startsWithText(text, "DC ") || startsWithText(text, "AC ")) {
                name = asciiLowered(text.substr(0, 2));
                text = trimmed(std::string_view(text).substr(3));
            }
            if (text.empty()) {
                return std::nullopt;
            }
            return SimParameter{name, valueMagnitude(text).value_or(text)};
        }

        /// A legacy source model in native terms: the function its first
        /// token names (space or parenthesis delimited, not comma; apart from
        /// case; DC a function too, TRNOISE white noise and TRRANDOM uniform),
        /// the rest of its tokens that function's parameters in order, as
        /// they fit.  So a DC value then a function are not told apart (`DC 5
        /// SIN(0 1 60)` is a DC source's dc, ac, ph, portnum and z0), a PWL's
        /// points are its pwl, ac, ph..., and a noise or random function's
        /// selectors are arguments.  None when the first names no function,
        /// or more remain than it has parameters.
        std::optional<std::pair<std::string, std::vector<SimParameter>>> legacySource(std::string_view text, bool current) {
            const auto words = tokens(text, "()");
            static const std::map<std::string, std::string, std::less<>> functions = {
                {"DC", "DC"},   {"SIN", "SIN"}, {"PULSE", "PULSE"},        {"EXP", "EXP"},
                {"AM", "AM"},   {"SFFM", "SFFM"}, {"PWL", "PWL"}, {"TRNOISE", "WHITENOISE"}, {"TRRANDOM", "RANDUNIFORM"}};
            const auto function = words.empty() ? functions.end() : functions.find(uppered(words.front()));
            if (function == functions.end()) {
                return std::nullopt;
            }
            const std::string& subtype = function->second;
            const auto& parameters = simulationType(current ? "I" : "V", subtype)->parameters;
            if (words.size() - 1 > parameters.size()) {
                return std::nullopt;
            }
            std::vector<SimParameter> out;
            for (std::size_t k = 1; k < words.size(); ++k) {
                out.push_back({parameters[k - 1].name, words[k]});
            }
            return std::pair{subtype, out};
        }

        struct Fields {
            std::string device;
            std::string subtype;
            std::string library;
            std::string name;
            std::string parameters;
            std::string pins;
            /// Whether `parameters` are in SPICE notation (a legacy library
            /// model's), each value read as siFromSpice() reads it.
            bool spiceParameters = false;
        };

        /// The first parameter assigned outside a closed vocabulary.
        std::optional<std::string> unknownParameter(const SimulationType& type, const std::vector<SimParameter>& parameters) {
            for (const auto& p : parameters) {
                if (!findParameter(type, p.name)) {
                    return p.name;
                }
            }
            return std::nullopt;
        }

        /// `parameters` named by the field names of the parameters of `type`
        /// they set (case resolved).
        void canonicalised(const SimulationType& type, std::vector<SimParameter>& parameters) {
            for (auto& p : parameters) {
                if (const auto* known = findParameter(type, p.name)) {
                    p.name = known->name;
                }
            }
        }

        /// A source's assignments as its setter leaves them.  Setting one of
        /// its parameters to a value fills each empty one before it in the
        /// source's whole list (a DC magnitude, the function's arguments, the
        /// AC clause, the port) with the default of the one set, if that is a
        /// number, else 0; setting one empty clears it alone.  Each parameter
        /// set is left assigned once, in the source's order.
        std::vector<SimParameter> filledSource(const SimulationType& type, const std::vector<SimParameter>& parameters) {
            std::vector<const SimulationParameter*> order;
            for (const auto& p : type.parameters) {
                order.push_back(&p);
            }
            std::vector<std::optional<std::string>> values(order.size());
            std::vector<SimParameter> out;
            for (const auto& p : parameters) {
                const auto at = std::ranges::find_if(order, [&](const SimulationParameter* argument) { return sameText(argument->name, p.name); });
                if (at == order.end()) {
                    out.push_back(p);
                    continue;
                }
                const auto k = static_cast<std::size_t>(at - order.begin());
                if (!p.value.empty()) {
                    const std::string fill = siParameterValue((*at)->defaultValue) ? (*at)->defaultValue : std::string("0");
                    for (std::size_t j = 0; j < k; ++j) {
                        if (values[j].value_or("").empty()) {
                            values[j] = fill;
                        }
                    }
                }
                values[k] = p.value;
            }
            for (std::size_t k = 0; k < order.size(); ++k) {
                if (values[k]) {
                    out.push_back({order[k]->name, *values[k]});
                }
            }
            return out;
        }

        /// The assignments of `Sim.Params`, their values as the fields store
        /// them (siStored(), or siFromSpice() when `spice`).
        Result<std::vector<SimParameter>> storedParameters(std::string_view text, bool spice = false) {
            auto out = parseSimParameters(text);
            if (out) {
                for (auto& p : *out) {
                    p.value = spice ? siFromSpice(p.value) : siStored(p.value);
                }
            }
            return out;
        }

        /// The value of `name` among `parameters`, the last assignment winning.
        std::optional<std::string> parameterValue(const std::vector<SimParameter>& parameters, std::string_view name) {
            std::optional<std::string> out;
            for (const auto& p : parameters) {
                if (sameText(p.name, name)) {
                    out = p.value;
                }
            }
            return out;
        }

        /// Raw SPICE standing in for a model whose data cannot be read: the
        /// parameters, else the Value, as written, the reference its element's
        /// name, its terminals by ordinal or in collected order.
        Result<SimulationModel> fallbackModel(const SimulationInputs& inputs, const Fields& fields, std::string failure) {
            std::string payload = trimmed(trimmed(fields.parameters).empty() ? inputs.value : fields.parameters);
            if (payload.empty()) {
                return std::unexpected(invalid(failure));
            }
            auto pins = mergedPins(fields.pins, inputs);
            if (!pins) {
                return std::unexpected(pins.error());
            }
            SimulationModel out;
            out.kind = SimulationKind::Raw;
            out.rawModel = std::move(payload);
            out.pins = std::move(*pins);
            out.fallback = std::move(failure);
            return out;
        }

        /// A raw SPICE model from `Sim.Params` (type, model, lib).
        Result<SimulationModel> rawModel(const SimulationInputs& inputs, const Fields& fields) {
            auto parsed = storedParameters(fields.parameters);
            if (!parsed) {
                return fallbackModel(inputs, fields, parsed.error().message);
            }
            if (const auto unknown = unknownParameter(*simulationType("SPICE", ""), *parsed)) {
                return fallbackModel(inputs, fields, "raw SPICE has no parameter " + *unknown);
            }
            SimulationModel out;
            out.kind = SimulationKind::Raw;
            out.rawType = parameterValue(*parsed, "type").value_or("");
            out.rawModel = parameterValue(*parsed, "model").value_or("");
            out.rawLibrary = parameterValue(*parsed, "lib").value_or(fields.library);
            if (out.rawModel.empty()) {
                return std::unexpected(invalid("raw SPICE needs a model"));
            }
            auto pins = mergedPins(fields.pins, inputs);
            if (!pins) {
                return std::unexpected(pins.error());
            }
            out.pins = std::move(*pins);
            return out;
        }

        /// The model a library's definition gives.
        Result<SimulationModel> libraryModel(const SimulationInputs& inputs, const Fields& fields, SpiceLibraries& libraries) {
            auto path = libraries.resolve(fields.library, std::nullopt, inputs.embeddedFiles);
            if (!path) {
                return std::unexpected(path.error());
            }
            const auto& library = libraries.library(*path);
            if (!library) {
                return std::unexpected(library.error());
            }
            if (fields.name.empty()) {
                return std::unexpected(invalid("Sim.Name must name the model in " + fields.library));
            }
            const SpiceLibraryModel* definition = library->find(fields.name);
            if (!definition) {
                return std::unexpected(invalid("there is no model or subcircuit " + fields.name + " in " + fields.library));
            }
            auto parameters = storedParameters(fields.parameters, fields.spiceParameters);
            if (!parameters) {
                return std::unexpected(parameters.error());
            }
            auto pins = mergedPins(fields.pins, inputs);
            if (!pins) {
                return std::unexpected(pins.error());
            }
            SimulationModel out;
            out.library = *path;
            out.libraryText = fields.library;
            out.definition = definition;
            out.modelName = fields.name;
            out.parameters = std::move(*parameters);
            out.pins = std::move(*pins);
            if (definition->subcircuit) {
                out.kind = SimulationKind::Subcircuit;
                out.type = simulationType("SUBCKT", "");
                for (const auto& p : out.parameters) {
                    if (std::ranges::none_of(definition->parameters, [&](const SimParameter& declared) { return sameText(declared.name, p.name); })) {
                        return std::unexpected(invalid("the subcircuit " + definition->name + " declares no parameter " + p.name));
                    }
                }
                return out;
            }
            // A fallback model when its type, level or version is not built
            // in, when it is a switch or line (whose cards are not read), or
            // when its card assigns what the type does not know.  Its
            // vocabulary is empty: the card's parameters cannot be overridden.
            const SimulationType* type = libraryModelType(*definition);
            if (!type || type->kind != SimulationKind::Semiconductor || unsupportedOnLibraryCard(*type, *definition)) {
                out.kind = SimulationKind::Fallback;
                out.fallbackType = type;
                for (const auto& p : out.parameters) {
                    if (!p.value.empty()) {
                        return std::unexpected(invalid("the fallback model " + definition->name + " has no parameter " + p.name));
                    }
                }
                return out;
            }
            // A built-in type's parameters are its vocabulary's.
            out.type = type;
            if (const auto unknown = unknownParameter(*out.type, out.parameters)) {
                return std::unexpected(invalid("a " + out.type->device + (out.type->subtype.empty() ? "" : " " + out.type->subtype) +
                                               " model has no parameter " + *unknown));
            }
            canonicalised(*out.type, out.parameters);
            out.kind = out.type->kind;
            return out;
        }

        bool oneOf(std::string_view text, std::initializer_list<std::string_view> options) { return std::ranges::find(options, text) != options.end(); }

        /// The model a component's current (or renamed intermediate) fields describe.
        Result<std::optional<SimulationModel>> currentModel(const SimulationInputs& inputs, Fields fields, SpiceLibraries& libraries) {
            if (!fields.library.empty()) {
                if (fields.device == "IBIS") {
                    return std::unexpected(invalid("IBIS models are not supported"));
                }
                if (fields.device == "SPICE") {
                    return rawModel(inputs, fields);
                }
                return libraryModel(inputs, fields, libraries);
            }

            // Inference from the reference and Value, for two-pin parts.
            std::optional<std::vector<SimParameter>> parameters;
            std::vector<SimPinAssignment> defaultPins;
            const std::string prefix = referencePrefix(inputs.reference);
            const bool twoPins = inputs.activePins.size() == 2;
            const bool noParameters = trimmed(fields.parameters).empty();
            if (twoPins && ((fields.device.empty() && oneOf(prefix, {"R", "C", "L"})) || (oneOf(fields.device, {"R", "C", "L"}) && fields.subtype.empty()))) {
                const std::string device = fields.device.empty() ? prefix : fields.device;
                if (noParameters) {
                    const std::string value = trimmed(inputs.value);
                    if (value.empty()) {
                        if (fields.device.empty()) {
                            return std::nullopt;
                        }
                    } else if (const auto magnitude = valueMagnitude(value)) {
                        parameters = std::vector<SimParameter>{{asciiLowered(device), *magnitude}};
                    } else {
                        fields.subtype = "=";
                        parameters = std::vector<SimParameter>{{asciiLowered(device), value}};
                    }
                }
                fields.device = device;
                defaultPins = inferredPins(inputs);
            } else if (twoPins && ((fields.device.empty() && oneOf(prefix, {"V", "I"})) ||
                                   (oneOf(fields.device, {"V", "I"}) && (fields.subtype.empty() || fields.subtype == "DC")))) {
                std::vector<SimParameter> inferred;
                if (const auto assignment = sourceValue(inputs.value)) {
                    inferred.push_back(*assignment);
                }
                if (inferred.empty() && noParameters && fields.device.empty()) {
                    return std::nullopt;
                }
                if (auto explicitParameters = storedParameters(fields.parameters)) {
                    inferred.insert(inferred.end(), explicitParameters->begin(), explicitParameters->end());
                    parameters = std::move(inferred);
                }
                fields.device = fields.device.empty() ? prefix : fields.device;
                fields.subtype = "DC";
                defaultPins = inferredPins(inputs);
            }

            if (fields.device.empty()) {
                if (!fields.subtype.empty()) {
                    return std::unexpected(invalid("Sim.Type " + fields.subtype + " names no device"));
                }
                return std::nullopt;
            }
            const SimulationType* type = simulationType(fields.device, fields.subtype);
            if (!type) {
                if (!knownDevice(fields.device)) {
                    if (fields.subtype.empty()) {
                        return std::nullopt;
                    }
                    return std::unexpected(invalid("Sim.Device " + fields.device + " is not a simulation device"));
                }
                return std::unexpected(invalid("Sim.Type \"" + fields.subtype + "\" is not a kind of " + fields.device));
            }
            switch (type->kind) {
                case SimulationKind::Ibis: return std::unexpected(invalid("IBIS models are not supported"));
                case SimulationKind::Raw: return rawModel(inputs, fields);
                default: break;
            }

            auto pins = mergedPins(fields.pins, inputs);
            if (!pins) {
                return std::unexpected(pins.error());
            }
            std::optional<std::string> failure;
            // A subcircuit or code model without a library knows no terminals.
            if ((type->kind == SimulationKind::Subcircuit || type->kind == SimulationKind::CodeModel) && !pins->empty()) {
                failure = "a " + type->device + " model without a library has no terminal " + pins->front().modelPin;
            }
            // A mapping naming a terminal the model does not make (by name
            // or ordinal) leaves the field unread.
            if (!failure && !type->terminals.empty()) {
                const std::vector<std::string> made(type->terminals.begin(),
                                                    type->terminals.begin() + static_cast<std::ptrdiff_t>(madeTerminals(*type, inputs.libraryPins.size())));
                for (const auto& assignment : *pins) {
                    if (!namedTerminal(made, assignment.modelPin)) {
                        failure = "Sim.Pins: the model has no terminal " + assignment.modelPin;
                        break;
                    }
                }
            }
            if (!parameters) {
                if (auto parsed = storedParameters(fields.parameters)) {
                    parameters = std::move(*parsed);
                } else {
                    failure = parsed.error().message;
                }
            }
            if (!failure && parameters) {
                if (const auto unknown = unknownParameter(*type, *parameters)) {
                    failure = "a " + type->device + (type->subtype.empty() ? "" : " " + type->subtype) + " model has no parameter " + *unknown;
                } else {
                    canonicalised(*type, *parameters);
                }
            }
            // A passive's value, when no parameter gave it: Value as a number
            // in the strict grammar (not as inference reads it: `4k7` is
            // none), or nothing for an empty Value or a bare R, C, L, V or I.
            if (!failure && (type->kind == SimulationKind::Passive || type->kind == SimulationKind::BehavioralPassive)) {
                const std::string& principal = type->parameters.front().name;
                if (!parameterValue(*parameters, principal)) {
                    const std::string value = trimmed(inputs.value);
                    if (siParameterValue(value)) {
                        parameters->push_back({principal, siStored(value)});
                    } else if (!value.empty() && !oneOf(value, {"R", "C", "L", "V", "I"})) {
                        failure = "the Value " + value + " is not a number for " + principal;
                    }
                }
            }
            if (failure) {
                return fallbackModel(inputs, fields, *failure);
            }
            if (type->kind == SimulationKind::Source) {
                *parameters = filledSource(*type, *parameters);
            }
            SimulationModel out;
            out.type = type;
            out.kind = type->kind;
            out.pins = pins->empty() ? std::move(defaultPins) : std::move(*pins);
            out.parameters = std::move(*parameters);
            if (type->kind == SimulationKind::Subcircuit) {
                // Without a library, the subcircuit the element names
                // (`__REF` when Sim.Name names none).
                out.modelName = fields.name.empty() ? "__" + inputs.reference : fields.name;
            }
            return out;
        }

        /// Legacy model text with the old mega spelling as SI's: an uppercase
        /// `M` then `eg` in either case, after a character that is not a
        /// lowercase letter and before another such or the end, loses its `eg`;
        /// matches do not share those characters (`1Meg` and `1MegA` as `1M`
        /// and `1MA`; `Meg` at the start, `Megs`, `xMeg`, `3meg` as they
        /// are; `1Meg Meg` as `1M Meg`).
        std::string withoutMeg(std::string_view text) {
            const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
            std::string out;
            std::size_t i = 0;
            while (i < text.size()) {
                if (i + 3 < text.size() && !lower(text[i]) && text[i + 1] == 'M' && (text[i + 2] == 'e' || text[i + 2] == 'E') &&
                    (text[i + 3] == 'g' || text[i + 3] == 'G') && (i + 4 == text.size() || !lower(text[i + 4]))) {
                    out += text[i];
                    out += 'M';
                    if (i + 4 < text.size()) {
                        out += text[i + 4];
                    }
                    i += 5;
                } else {
                    out += text[i++];
                }
            }
            return out;
        }

        /// What a unit's legacy fields migrate to.
        struct LegacyPlan {
            enum class Branch {
                Library,   ///< The model its library has.
                Inferred,  ///< Its Value, inferred as a current symbol's.
                Source,    ///< A built-in source, from its function.
                Raw,       ///< Raw SPICE.
            };
            Branch branch = Branch::Raw;
            std::string primitive;
            /// The model text (Spice_Model, else Value), as written: a source's
            /// arguments and a library model's parameters are read from it in
            /// SPICE notation, and raw SPICE is it (only its first word when a
            /// library lacks the model or has a problem), so its `Meg` stays
            /// mega.
            std::string text;
            /// That text with `Meg` as SI's `M` (withoutMeg()), for a library
            /// model's name, looked up so (`OPA1Meg` as `OPA1M`).  (The
            /// document rewrites the whole text first, which turns a source's
            /// `2Meg` into `2m` and raw `2Meg` into SPICE's milli `2M`, and
            /// copies a library model's parameters unconverted, so `rs=1M`
            /// becomes mega: neither reproduced.)
            std::string siText;
            std::string library;
            /// For a library model, its name.
            std::string name;
            /// For a source, its subtype and positional assignments.
            std::pair<std::string, std::vector<SimParameter>> source;
            /// Its `Sim.Pins`: from its node sequence; without one, the
            /// default mapping its model generates (a library model's by its
            /// terminals' names, a source's `+` and `-`, raw SPICE's by
            /// ordinals), or none for an inferred one.
            std::string pins;
        };

        /// The library's pins in natural order mapped to `names` in turn.
        std::string generatedPins(const std::vector<std::string>& names, const std::vector<std::string>& libraryPins) {
            std::string out;
            for (std::size_t k = 0; k < names.size() && k < libraryPins.size(); ++k) {
                out += (out.empty() ? "" : " ") + libraryPins[k] + "=" + names[k];
            }
            return out;
        }

        /// The library's pins in natural order mapped to ordinals in turn.
        std::string ordinalPins(const std::vector<std::string>& libraryPins) {
            std::vector<std::string> ordinals;
            for (std::size_t k = 1; k <= libraryPins.size(); ++k) {
                ordinals.push_back(std::to_string(k));
            }
            return generatedPins(ordinals, libraryPins);
        }

        /// The terminals a library's definition makes for a symbol of
        /// `libraryPins` pins: a subcircuit's; a card's type's (none for an
        /// unknown type).
        std::vector<std::string> definitionTerminals(const SpiceLibraryModel& definition, std::size_t libraryPins) {
            if (definition.subcircuit) {
                return definition.pins;
            }
            const SimulationType* type = libraryModelType(definition);
            if (!type) {
                return {};
            }
            return {type->terminals.begin(), type->terminals.begin() + static_cast<std::ptrdiff_t>(madeTerminals(*type, libraryPins))};
        }

        LegacyPlan legacyPlan(const SimulationUnit& unit, const SimulationInputs& inputs, SpiceLibraries& libraries) {
            const auto field = [&](const char* name) -> std::optional<std::string> {
                const auto found = unit.fields.find(name);
                return found == unit.fields.end() ? std::nullopt : std::optional(found->second);
            };
            LegacyPlan out;
            out.primitive = trimmed(field("Spice_Primitive").value_or(""));
            const auto modelField = field("Spice_Model");
            out.text = trimmed(modelField.value_or(unit.value));
            out.siText = withoutMeg(out.text);
            out.library = trimmed(field("Spice_Lib_File").value_or(""));
            const auto sequence = field("Spice_Node_Sequence");
            const std::string sequencePins = sequence ? nodeSequencePins(*sequence) : std::string();
            const auto pinsOr = [&](const std::string& generated) { return sequencePins.empty() ? generated : sequencePins; };

            const std::string letter = uppered(out.primitive);
            if (!out.library.empty()) {
                // An external model, when the library has the one named.
                const auto words = tokens(out.siText);
                const std::string name = words.empty() ? std::string() : words.front();
                // Raw SPICE of the name alone, its parameters dropped, when the
                // model is not found or its library has a problem.  The name
                // as written, not as looked up (the document has the respelt
                // one, `OPA1Meg` as `OPA1M`, which the library may lack).
                const auto written = tokens(out.text);
                const auto rawName = [&] { out.text = written.empty() ? std::string() : written.front(); };
                if (auto path = libraries.resolve(out.library, std::nullopt, inputs.embeddedFiles)) {
                    // (What the lookup finds wrong is not reported: the
                    // model is raw SPICE then, its library unread.)
                    if (const auto& read = libraries.library(*path, false); read) {
                        if (const SpiceLibraryModel* definition = read->find(name)) {
                            // (By ordinals when its terminals map none.)
                            const std::string named = generatedPins(definitionTerminals(*definition, inputs.libraryPins.size()), inputs.libraryPins);
                            out.pins = pinsOr(named.empty() ? ordinalPins(inputs.libraryPins) : named);
                            if (read->problems.empty()) {
                                out.branch = LegacyPlan::Branch::Library;
                                out.name = name;
                            } else {
                                // An include it lacks: raw, the map kept (raw
                                // SPICE passes over its names, not ordinals).
                                rawName();
                            }
                            return out;
                        }
                    }
                }
                rawName();
            } else if (oneOf(letter, {"R", "C", "L", "V", "I"})) {
                if (!modelField && referencePrefix(inputs.reference) == letter) {
                    // Value supplies the model, inferred: no pins generated.
                    out.branch = LegacyPlan::Branch::Inferred;
                    out.pins = sequencePins;
                    return out;
                }
                if (letter == "V" || letter == "I") {
                    if (auto source = legacySource(out.text, letter == "I")) {
                        out.branch = LegacyPlan::Branch::Source;
                        out.source = std::move(*source);
                        out.pins = pinsOr(generatedPins(simulationType(letter, out.source.first)->terminals, inputs.libraryPins));
                        return out;
                    }
                }
            }
            // Raw SPICE: its terminals by ordinal.
            out.pins = pinsOr(ordinalPins(inputs.libraryPins));
            return out;
        }

        /// A component's model from its representative's legacy fields
        /// (legacyPlan()), its pins merged with its other units'.
        Result<std::optional<SimulationModel>> legacyModel(const SimulationInputs& inputs, SpiceLibraries& libraries) {
            const LegacyPlan plan = legacyPlan(SimulationUnit{inputs.value, inputs.fields}, inputs, libraries);
            switch (plan.branch) {
                case LegacyPlan::Branch::Library: {
                    Fields fields;
                    fields.library = plan.library;
                    fields.name = plan.name;
                    // Its parameters the text after the name as written, in
                    // SPICE notation (`rs=1M` milli, `rs=1Meg` mega).
                    const std::string written = tokens(plan.text).front();
                    fields.parameters = trimmed(std::string_view(plan.text).substr(written.size()));
                    fields.spiceParameters = true;
                    fields.pins = plan.pins;
                    auto model = libraryModel(inputs, fields, libraries);
                    if (!model) {
                        return std::unexpected(model.error());
                    }
                    return std::optional<SimulationModel>(std::move(*model));
                }
                case LegacyPlan::Branch::Inferred: {
                    Fields fields;
                    fields.pins = plan.pins;
                    return currentModel(inputs, fields, libraries);
                }
                case LegacyPlan::Branch::Source: {
                    const std::string letter = uppered(plan.primitive);
                    const auto& [subtype, assignments] = plan.source;
                    if (subtype == "DC" && assignments.size() == 1) {
                        // A DC function of one argument: that argument the
                        // Value, from which a DC source infers its value.
                        // Converted from SPICE notation, so `dc 1M` is milli
                        // (the document writes it as it is, which infers SI
                        // mega: not reproduced).
                        SimulationInputs valued = inputs;
                        valued.value = siFromSpice(assignments.front().value);
                        Fields fields;
                        fields.device = letter;
                        fields.subtype = "DC";
                        fields.pins = plan.pins;
                        return currentModel(valued, fields, libraries);
                    }
                    auto parsed = mergedPins(plan.pins, inputs);
                    if (!parsed) {
                        return std::unexpected(parsed.error());
                    }
                    SimulationModel out;
                    out.type = simulationType(letter, subtype);
                    out.kind = SimulationKind::Source;
                    // Set as Sim.Params are, but in SPICE notation (each
                    // converted to SI unless only digits and dots, kept when
                    // no number: `1M` as `1m`, `0,1,1` as it is); then the fill.
                    std::vector<SimParameter> converted = assignments;
                    for (auto& p : converted) {
                        p.value = siFromSpice(p.value);
                    }
                    out.parameters = filledSource(*out.type, converted);
                    out.pins = std::move(*parsed);
                    return out;
                }
                case LegacyPlan::Branch::Raw: break;
            }
            // Raw SPICE: the primitive and library given, else the text alone.
            if (plan.text.empty()) {
                return std::unexpected(invalid("the legacy Spice_Model is empty"));
            }
            auto parsed = mergedPins(plan.pins, inputs);
            if (!parsed) {
                return std::unexpected(parsed.error());
            }
            SimulationModel out;
            out.kind = SimulationKind::Raw;
            out.rawType = plan.primitive;
            out.rawModel = plan.text;
            out.rawLibrary = plan.library;
            out.pins = std::move(*parsed);
            return out;
        }

    }  // namespace

    // --- numbers -------------------------------------------------------------------

    namespace {

        /// A number in the numeric parameter grammar: its significand and
        /// its explicit and suffix exponents together.
        struct ParameterNumber {
            double significand = 0.0;
            int exponent = 0;
        };

        /// `text` read in the numeric parameter grammar: `[sign] digits [.
        /// digits] [e|E [sign] digits] [suffix]`, the suffix one of a f p n u
        /// m k K M G T P E, and nothing after (no unit, no `Meg`, no `4k7`).
        /// An `E` is first an exponent, so `1E` is no number.
        std::optional<ParameterNumber> parameterNumber(std::string_view text) {
            std::size_t i = 0;
            if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
                ++i;
            }
            bool digits = false;
            while (i < text.size() && isDigit(text[i])) {
                ++i;
                digits = true;
            }
            if (i < text.size() && text[i] == '.') {
                ++i;
                while (i < text.size() && isDigit(text[i])) {
                    ++i;
                    digits = true;
                }
            }
            if (!digits) {
                return std::nullopt;
            }
            ParameterNumber out;
            out.significand = std::strtod(std::string(text.substr(0, i)).c_str(), nullptr);
            if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
                std::size_t j = i + 1;
                const bool negative = j < text.size() && text[j] == '-';
                if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                    ++j;
                }
                const std::size_t start = j;
                while (j < text.size() && isDigit(text[j])) {
                    ++j;
                }
                int exponent = 0;
                const auto [end, error] = std::from_chars(text.data() + start, text.data() + j, exponent);
                if (j == start || error != std::errc()) {
                    return std::nullopt;
                }
                out.exponent = negative ? -exponent : exponent;
                i = j;
            }
            static constexpr std::pair<char, int> suffixes[] = {{'a', -18}, {'f', -15}, {'p', -12}, {'n', -9}, {'u', -6}, {'m', -3}, {'k', 3},
                                                                {'K', 3},   {'M', 6},   {'G', 9},   {'T', 12},  {'P', 15}, {'E', 18}};
            if (i < text.size()) {
                const auto suffix = std::ranges::find(suffixes, text[i], &std::pair<char, int>::first);
                if (suffix == std::ranges::end(suffixes)) {
                    return std::nullopt;
                }
                out.exponent += suffix->second;
                ++i;
            }
            if (i != text.size()) {
                return std::nullopt;
            }
            return out;
        }

        /// `significand` times ten to `exponent` in SPICE notation: with the
        /// suffix the exponent selects, f to T, in six significant digits;
        /// beyond those, as a plain magnitude (`1e-18`, `1e+15`).
        std::string spiceWith(double significand, int exponent) {
            static constexpr std::pair<int, std::string_view> suffixes[] = {{-15, "f"}, {-12, "p"}, {-9, "n"}, {-6, "u"}, {-3, "m"},
                                                                            {0, ""},    {3, "k"},   {6, "Meg"}, {9, "G"},  {12, "T"}};
            for (const auto& [power, suffix] : suffixes) {
                if (exponent >= power && exponent < power + 3) {
                    return std::format("{:.6g}", significand * std::pow(10.0, exponent - power)) + std::string(suffix);
                }
            }
            return std::format("{:.6g}", significand * std::pow(10.0, exponent));
        }

        /// Whether `text` is unsigned digits and dots, with a digit: a
        /// number the conversions keep as it is.
        bool plainNumber(std::string_view text) {
            return !text.empty() && std::ranges::all_of(text, [](char c) { return isDigit(c) || c == '.'; }) && std::ranges::any_of(text, isDigit);
        }

    }  // namespace

    std::optional<std::string> spiceNumber(std::string_view raw) {
        if (plainNumber(raw)) {
            return std::string(raw);
        }
        std::string text(raw);
        std::ranges::replace(text, ',', '.');
        const auto number = parameterNumber(text);
        if (!number) {
            return std::nullopt;
        }
        return spiceWith(number->significand, number->exponent);
    }

    std::string spiceValue(std::string_view text) { return spiceNumber(text).value_or(std::string(text)); }

    std::optional<double> siParameterValue(std::string_view raw) {
        std::string text(raw);
        std::ranges::replace(text, ',', '.');
        const auto number = parameterNumber(text);
        if (!number) {
            return std::nullopt;
        }
        return number->significand * std::pow(10.0, number->exponent);
    }

    std::string spiceExpression(std::string_view text) {
        const auto nameCharacter = [](char c) { return isLetter(c) || isDigit(c) || c == '_'; };
        const auto suffix = [](char c) { return std::string_view("afpnumkKMGTPE").find(c) != std::string_view::npos; };
        std::string out;
        std::size_t i = 0;
        while (i < text.size()) {
            const bool starts = (isDigit(text[i]) || (text[i] == '.' && i + 1 < text.size() && isDigit(text[i + 1]))) && (i == 0 || !nameCharacter(text[i - 1]));
            if (!starts) {
                out += text[i++];
                continue;
            }
            // Digits, a fraction, an exponent with digits, then a suffix
            // letter no letter follows.
            std::size_t j = i;
            while (j < text.size() && isDigit(text[j])) {
                ++j;
            }
            if (j < text.size() && text[j] == '.') {
                ++j;
                while (j < text.size() && isDigit(text[j])) {
                    ++j;
                }
            }
            if (j < text.size() && (text[j] == 'e' || text[j] == 'E')) {
                std::size_t k = j + 1;
                if (k < text.size() && (text[k] == '+' || text[k] == '-')) {
                    ++k;
                }
                if (k < text.size() && isDigit(text[k])) {
                    while (k < text.size() && isDigit(text[k])) {
                        ++k;
                    }
                    j = k;
                }
            }
            if (j < text.size() && suffix(text[j]) && (j + 1 == text.size() || !isLetter(text[j + 1]))) {
                ++j;
            }
            out += spiceValue(text.substr(i, j - i));
            i = j;
        }
        return out;
    }

    std::optional<double> siNumberValue(std::string_view text) {
        if (const auto number = siNumber(text)) {
            return number->value;
        }
        return std::nullopt;
    }

    std::optional<double> spiceNumberValue(std::string_view raw) {
        const std::string text = trimmed(raw);
        std::size_t i = 0;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
            ++i;
        }
        bool digits = false;
        while (i < text.size() && isDigit(text[i])) {
            ++i;
            digits = true;
        }
        if (i < text.size() && text[i] == '.') {
            ++i;
            while (i < text.size() && isDigit(text[i])) {
                ++i;
                digits = true;
            }
        }
        if (!digits) {
            return std::nullopt;
        }
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
            std::size_t j = i + 1;
            if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                ++j;
            }
            const std::size_t exponent = j;
            while (j < text.size() && isDigit(text[j])) {
                ++j;
            }
            if (j > exponent) {
                i = j;
            }
        }
        const double mantissa = std::strtod(text.substr(0, i).c_str(), nullptr);
        const std::string rest = asciiLowered(std::string_view(text).substr(i));
        if (!std::ranges::all_of(rest, isLetter)) {
            return std::nullopt;
        }
        double scale = 1.0;
        // Letters after the suffix are a unit, ignored: `mil` is milli.
        if (rest.starts_with("meg")) {
            scale = 1e6;
        } else if (!rest.empty()) {
            switch (rest[0]) {
                case 't': scale = 1e12; break;
                case 'g': scale = 1e9; break;
                case 'k': scale = 1e3; break;
                case 'm': scale = 1e-3; break;
                case 'u': scale = 1e-6; break;
                case 'n': scale = 1e-9; break;
                case 'p': scale = 1e-12; break;
                case 'f': scale = 1e-15; break;
                default: break;
            }
        }
        return mantissa * scale;
    }

    std::optional<std::string> valueMagnitude(std::string_view value) {
        const auto normalised = withNormalisedSeparators(withoutSpaces(value));
        if (!normalised) {
            return std::nullopt;
        }
        // The Value inference grammar, not the parameters'.
        const auto number = siNumber(*normalised);
        return number ? std::optional(number->spice()) : std::nullopt;
    }

    namespace {

        /// The SI prefix for a power of ten, and the power it stands for;
        /// none beyond atto and exa.  Each prefix takes the powers from its
        /// own up to the next's, that excluded; atto and exa take -15 and 21
        /// as well.
        std::optional<std::pair<int, std::string_view>> siPrefix(double exponent) {
            if (exponent >= -18 && exponent <= -15) {
                return std::pair{-18, std::string_view("a")};
            }
            if (exponent >= 18 && exponent <= 21) {
                return std::pair{18, std::string_view("E")};
            }
            static constexpr std::pair<int, std::string_view> powers[] = {{-15, "f"}, {-12, "p"}, {-9, "n"}, {-6, "u"}, {-3, "m"}, {0, ""},
                                                                          {3, "k"},   {6, "M"},   {9, "G"},  {12, "T"}, {15, "P"}};
            for (const auto& prefix : powers) {
                if (exponent >= prefix.first && exponent < prefix.first + 3) {
                    return prefix;
                }
            }
            return std::nullopt;
        }

        /// `significand` times ten to `exponent`, with the prefix the
        /// exponent selects, in six significant digits.
        std::string siWith(double significand, int exponent) {
            const auto prefix = siPrefix(exponent);
            const int power = prefix ? prefix->first : 0;
            return std::format("{:.6g}", significand * std::pow(10.0, exponent - power)) + std::string(prefix ? prefix->second : "");
        }

    }  // namespace

    std::string siFromSpice(std::string_view raw) {
        // Plain digits and dots as they are, judged before commas become
        // dots (so `0,1,1` is no number, and kept).
        if (plainNumber(raw)) {
            return std::string(raw);
        }
        std::string text(raw);
        std::ranges::replace(text, ',', '.');
        std::size_t i = 0;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
            ++i;
        }
        bool digits = false;
        while (i < text.size() && isDigit(text[i])) {
            ++i;
            digits = true;
        }
        if (i < text.size() && text[i] == '.') {
            ++i;
            while (i < text.size() && isDigit(text[i])) {
                ++i;
                digits = true;
            }
        }
        if (!digits) {
            return std::string(raw);
        }
        double significand = std::strtod(text.substr(0, i).c_str(), nullptr);
        int exponent = 0;
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
            std::size_t j = i + 1;
            if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                ++j;
            }
            const std::size_t start = j;
            while (j < text.size() && isDigit(text[j])) {
                ++j;
            }
            if (j > start) {
                const auto [end, error] = std::from_chars(text.data() + (text[i + 1] == '+' ? i + 2 : i + 1), text.data() + j, exponent);
                if (error != std::errc()) {
                    return std::string(raw);
                }
                i = j;
            }
        }
        const std::string rest = asciiLowered(std::string_view(text).substr(i));
        if (!std::ranges::all_of(rest, isLetter)) {
            return std::string(raw);
        }
        // Letters after the suffix are a unit, ignored: `mil` is milli.
        if (rest.starts_with("meg")) {
            exponent += 6;
        } else if (!rest.empty()) {
            switch (rest[0]) {
                case 't': exponent += 12; break;
                case 'g': exponent += 9; break;
                case 'k': exponent += 3; break;
                case 'm': exponent -= 3; break;
                case 'u': exponent -= 6; break;
                case 'n': exponent -= 9; break;
                case 'p': exponent -= 12; break;
                case 'f': exponent -= 15; break;
                default: break;
            }
        }
        return siWith(significand, exponent);
    }

    std::string siFromSi(std::string_view raw) {
        if (plainNumber(raw)) {
            return std::string(raw);
        }
        std::string text(raw);
        std::ranges::replace(text, ',', '.');
        const auto number = parameterNumber(text);
        return number ? siWith(number->significand, number->exponent) : std::string(raw);
    }

    std::string siStored(std::string_view text) { return text.find(',') == std::string_view::npos ? std::string(text) : siFromSi(text); }

    std::string siText(double value) {
        if (value == 0.0 || !std::isfinite(value)) {
            return std::format("{:.6g}", value);
        }
        const auto prefix = siPrefix(std::log10(std::abs(value)));
        const int power = prefix ? prefix->first : 0;
        return std::format("{:.6g}", value / std::pow(10.0, power)) + std::string(prefix ? prefix->second : "");
    }

    bool keepsLibraryValue(std::string_view base, std::string_view assigned) {
        const std::string stored = siStored(assigned);
        if (siFromSpice(base) == stored) {
            return true;
        }
        const auto value = spiceNumberValue(base);
        return value && stored == siText(*value);
    }

    // --- fields ------------------------------------------------------------------------

    Result<std::vector<SimParameter>> parseSimParameters(std::string_view text) {
        std::vector<SimParameter> out;
        std::size_t i = 0;
        const auto skipSpace = [&] {
            while (i < text.size() && isSpace(text[i])) {
                ++i;
            }
        };
        while (true) {
            skipSpace();
            if (i >= text.size()) {
                break;
            }
            const std::size_t start = i;
            if (!isLetter(text[i]) && text[i] != '_') {
                return std::unexpected(invalid("Sim.Params: expected a parameter name at \"" + std::string(text.substr(start)) + "\""));
            }
            while (i < text.size() && (isLetter(text[i]) || isDigit(text[i]) || text[i] == '_')) {
                ++i;
            }
            std::string name(text.substr(start, i - start));
            skipSpace();
            if (i >= text.size() || text[i] != '=') {
                const std::string lowered = asciiLowered(name);
                if (lowered == "off" || lowered == "thermal" || lowered == "xpart") {
                    out.push_back({std::move(name), "1"});
                    continue;
                }
                return std::unexpected(invalid("Sim.Params: " + name + " has no value"));
            }
            ++i;
            skipSpace();
            std::string value;
            if (i < text.size() && text[i] == '"') {
                ++i;
                bool closed = false;
                while (i < text.size()) {
                    const char c = text[i++];
                    if (c == '\\' && i < text.size() && (text[i] == '"' || text[i] == '\\')) {
                        value += text[i++];
                    } else if (c == '"') {
                        closed = true;
                        break;
                    } else {
                        value += c;
                    }
                }
                if (!closed) {
                    return std::unexpected(invalid("Sim.Params: the value of " + name + " has no closing quote"));
                }
            } else {
                while (i < text.size() && !isSpace(text[i])) {
                    value += text[i++];
                }
                if (value.empty()) {
                    return std::unexpected(invalid("Sim.Params: " + name + " has no value"));
                }
            }
            out.push_back({std::move(name), std::move(value)});
        }
        return out;
    }

    Result<std::vector<SimPinAssignment>> parseSimPins(std::string_view text) {
        std::vector<SimPinAssignment> out;
        for (const auto& word : tokens(text)) {
            const std::size_t equals = word.find('=');
            if (equals == std::string::npos || equals == 0 || equals + 1 == word.size()) {
                return std::unexpected(invalid("Sim.Pins: \"" + word + "\" is not SYMBOL-PIN=MODEL-PIN"));
            }
            out.push_back({word.substr(0, equals), word.substr(equals + 1)});
        }
        return out;
    }

    bool simulationDisabled(std::string_view enable) {
        if (enable.empty()) {
            return false;
        }
        const char c = enable.front();
        return c == 'n' || c == 'N' || c == 'f' || c == 'F' || c == '0';
    }

    // --- names -----------------------------------------------------------------------------

    std::string spiceText(std::string_view text) {
        const std::string decoded = decodedBraceEscapes(std::string(text));
        // Pair markup openings with the `}` that ends each, innermost first.
        constexpr std::size_t none = std::string::npos;
        std::vector<std::size_t> closing(decoded.size(), none);
        std::vector<bool> closes(decoded.size(), false);
        std::vector<std::size_t> open;
        for (std::size_t i = 0; i < decoded.size(); ++i) {
            const char c = decoded[i];
            if ((c == '~' || c == '^' || c == '_') && i + 1 < decoded.size() && decoded[i + 1] == '{') {
                open.push_back(i);
                ++i;
            } else if (c == '}' && !open.empty()) {
                closing[open.back()] = i;
                closes[i] = true;
                open.pop_back();
            }
        }
        std::string out;
        for (std::size_t i = 0; i < decoded.size(); ++i) {
            if (closing[i] != none) {
                if (decoded[i] == '~') {
                    out += '~';
                }
                ++i;
                continue;
            }
            if (!closes[i]) {
                out += decoded[i];
            }
        }
        for (char& c : out) {
            if (c == '%' || c == '(' || c == ')' || c == ',' || c == '[' || c == ']' || c == '<' || c == '>' || c == '~' || c == ' ') {
                c = '_';
            }
        }
        return out;
    }

    std::string spiceNetName(std::string_view fullName) {
        const std::string converted = spiceText(fullName);
        const std::size_t slash = fullName.rfind('/');
        const std::string_view storedLocal = slash == std::string_view::npos ? fullName : fullName.substr(slash + 1);
        const std::size_t convertedSlash = converted.rfind('/');
        const std::string local = convertedSlash == std::string::npos ? converted : converted.substr(convertedSlash + 1);
        if ((local == "0" || sameText(local, "GND")) && storedLocal.find("{slash}") == std::string_view::npos && !converted.ends_with("//" + local)) {
            return local;
        }
        if (converted.starts_with("//")) {
            return "/root/" + converted.substr(2);
        }
        return converted;
    }

    namespace {

        /// The word after a line's leading dot, up to a space or the line's
        /// end, in capitals; none when the line does not start with a dot.
        std::optional<std::string> dotWord(std::string_view line) {
            if (line.empty() || line.front() != '.') {
                return std::nullopt;
            }
            const std::size_t space = line.find(' ');
            return uppered(line.substr(1, space == std::string_view::npos ? std::string_view::npos : space - 1));
        }

    }  // namespace

    bool spiceDirectiveLine(std::string_view line) {
        static const std::set<std::string, std::less<>> words = {
            "AC",   "CONTROL", "CSPARAM", "DISTO", "DC",   "ELSE",  "ELSEIF", "END",   "ENDC",  "ENDIF", "ENDS",   "FOUR",  "FUNC",
            "GLOBAL", "IC",    "IF",      "INCLUDE", "LIB", "MEAS", "MODEL",  "NODESET", "NOISE", "OP",  "OPTIONS", "PARAM", "PLOT",
            "PRINT", "PROBE",  "PZ",      "SAVE",  "SENS", "SP",    "SUBCKT", "TEMP",  "TF",    "TITLE", "TRAN",   "WIDTH",
        };
        if (const auto word = dotWord(line)) {
            return words.contains(*word);
        }
        // K Lname Lname coupling.
        const auto words2 = tokens(line);
        const auto startsWith = [&](std::size_t i, char c) { return !words2[i].empty() && (words2[i][0] == c || words2[i][0] == c - 'A' + 'a'); };
        return !line.empty() && !isSpace(line.front()) && words2.size() >= 4 && startsWith(0, 'K') && startsWith(1, 'L') && startsWith(2, 'L');
    }

    bool spiceAnalysisLine(std::string_view line) {
        static const std::set<std::string, std::less<>> words = {"AC", "DC", "TRAN", "OP", "DISTO", "NOISE", "PZ", "SENS", "TF"};
        const auto word = dotWord(line);
        return word && words.contains(*word);
    }

    // --- model libraries ----------------------------------------------------------------------

    const SpiceLibraryModel* SpiceLibrary::find(std::string_view name) const {
        for (const auto& model : models) {
            if (sameText(model.name, name)) {
                return &model;
            }
        }
        return nullptr;
    }

    Result<std::vector<SpiceLibraryModel>> parseSpiceLibrary(
        std::string_view text, const std::function<void(const std::string& path, std::vector<SpiceLibraryModel>& into)>& include) {
        // Logical lines, each with the number of its first physical line,
        // where it begins in `text` and where its last physical line ends,
        // whether that line ended at a comment, and where in it a value's
        // braces open: comments dropped, `+` continuations joined, and a
        // value's `{` run to its `}`, the lines between (newlines, `+` and
        // all) its own.
        //
        // A comment starts where a statement may end, so as each reads:
        // - Elsewhere, at a `;` anywhere, or a `$` or `//` starting a word.
        // - In a `.subckt` header, at a `;`, `$` or `//` starting a word but
        //   a value (straight after an `=`: `r= $x`), and at a `;` inside a
        //   word once an `=` with a name (an identifier(), not the keyword
        //   nor the subcircuit's name) has started the parameters (`a;b` is
        //   a terminal, `r=1;c` a value then a comment; `.subckt S = 5 a;b`
        //   and `.subckt S {x}=1 a;b` have the terminal `a;b`).
        // - In a `.model`, its keyword and name words as a header's
        //   terminals; then its type; then its parameters, split by white
        //   space, `(`, `)`, `,` and `=`, a name then a value (a VDMOS's
        //   first, its polarity, the type's).  A `;` in or starting either
        //   comments, as does a `$` or `//` starting a name; one starting a
        //   value is the value's (`is $x`, `off //x`).
        // A value starting `{` with a `}` anywhere after runs to it, nothing
        // inside commenting (`is={a;b}`); with none it is an ordinary value
        // (`{a`).  A brace elsewhere (`{a b}` among terminals), and a quote
        // anywhere, is an ordinary character: `is='a;b'` is `'a`.
        //
        // A blank line ends a statement: a `+` after it is passed over.  So
        // does a line of a `;`, `$` or `//` comment; a `*` line does not.
        //
        // A line starting `=` after a `.subckt` header (or a `.param` it
        // takes), blank lines alone between and no comment ending it, is
        // the header's: the `=` naming its last word.  (Not after the
        // subcircuit's name alone, nor an assignment or its value, no
        // parameter's: `.subckt S` or `r=1` then `= 5` is the body's.)
        //
        // A `.subckt` header with no parameters whose last line ends in
        // white space may take a `.param` (any suffix) starting the very
        // next line, unindented, as its parameters, its `+` lines with it:
        // a `header` line, read as a header's parameters.  Only one whose
        // text after `.param` is empty or starts with an assignment is a
        // candidate (`.paramx=2` gives `x=2`, `.params x=2` is the body's),
        // nor one after a blank or comment line, nor any other line (`b c`
        // is the body's).  One with no assignment at its start (`+` lines
        // too) is the body's after all; one with fails if the rest does not
        // parse.
        enum class Statement { Other, Model, Subcircuit };
        enum class Part { Header, Type, Name, Value };
        struct Scan {
            Statement statement = Statement::Other;
            /// How many white-space-separated words have started.
            std::size_t words = 0;
            bool braced = false;
            /// The word being read (if any), and a `.subckt`'s last one.
            std::optional<std::string> word;
            std::string previous;
            /// A `.subckt`'s: whether its parameters have started, and
            /// whether the last character read was an `=`.
            bool parameters = false;
            bool assigning = false;
            /// What fails in it, found as it is read.
            std::optional<std::string> fault;
            /// Whether the last word assigned or was a value: no name.
            bool valued = false;
            /// A `.model`'s: what is being read, and its type.
            Part part = Part::Header;
            std::string type;
            bool polarity = false;
        };
        struct Line {
            std::size_t number;
            std::string text;
            std::size_t begin;
            std::size_t end;
            bool commented;
            Scan scan;
            std::vector<std::size_t> braces;
            bool header = false;
            /// Where in `text` each `+` line's own text starts.
            std::vector<std::size_t> joins;
        };
        // (An include's unquoted path ends at any of them, anywhere.)
        const auto commentAt = [](std::string_view line, std::size_t i) {
            return line[i] == ';' || line[i] == '$' || (line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/');
        };
        const auto marker = [](std::string_view line, std::size_t i) {
            return line[i] == '$' || (line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/');
        };
        // A `.model`'s word (its type, a name or a value) ended.
        const auto wordEnded = [](Scan& scan) {
            if (scan.part == Part::Type) {
                scan.type = scan.word.value_or(std::string());
                scan.part = Part::Name;
                scan.polarity = sameText(scan.type, "vdmos");
            } else if (scan.word) {
                if (scan.part == Part::Name) {
                    const bool polarity = scan.polarity && (sameText(*scan.word, "nchan") || sameText(*scan.word, "pchan"));
                    scan.part = polarity ? Part::Name : Part::Value;
                } else {
                    scan.part = Part::Name;
                }
                scan.polarity = false;
            }
            scan.word.reset();
        };
        // Where a comment starts in `line`, a physical line's text at `base`
        // in `text`, read on from `scan`; where values' braces open into
        // `braces`.
        const auto scanned = [&](std::string_view line, std::size_t base, Scan& scan, std::vector<std::size_t>& braces) {
            const auto opens = [&](std::size_t i) {
                if (line[i] == '{' && text.find('}', base + i + 1) != std::string_view::npos) {
                    scan.braced = true;
                    braces.push_back(i);
                }
            };
            for (std::size_t i = 0; i < line.size(); ++i) {
                const char c = line[i];
                if (scan.braced) {
                    scan.braced = c != '}';
                    if (scan.word) {
                        *scan.word += c;
                    }
                    continue;
                }
                if (scan.statement == Statement::Other) {
                    if (c == ';' || ((i == 0 || separates(line[i - 1])) && marker(line, i))) {
                        return i;
                    }
                    continue;
                }
                if (scan.statement == Statement::Subcircuit) {
                    // (A form feed, vertical tab or lone CR is neither a
                    // name's nor a separator among its terminals.)
                    if ((c == '\f' || c == '\v' || c == '\r') && !scan.parameters && !scan.fault && (scan.word ? scan.words > 2 : scan.words >= 2)) {
                        scan.fault = "a .subckt header has a form feed, vertical tab or carriage return among its terminals";
                    }
                    if (separates(c)) {
                        if (scan.word) {
                            scan.previous = *std::exchange(scan.word, std::nullopt);
                        }
                        continue;
                    }
                    const bool value = std::exchange(scan.assigning, false);
                    const bool starts = !scan.word;
                    if (starts && (c == ';' || (!value && marker(line, i)))) {
                        return i;
                    }
                    if (!starts && c == ';' && scan.parameters) {
                        return i;
                    }
                    if (starts) {
                        ++scan.words;
                        scan.word = std::string();
                        scan.valued = value;
                    }
                    if (c == '=') {
                        // (Its name this word so far, or the last, not the
                        // keyword nor the subcircuit's name.  One with none
                        // only separates, `= a` a terminal and `= $x` a
                        // comment; as does one where a value would be, `r=`
                        // then `=` leaving `r` empty.)
                        const bool own = !scan.word->empty();
                        const std::size_t index = own ? scan.words : scan.words - 1;
                        const bool named = !value && index > 2 && identifier(own ? *scan.word : scan.previous);
                        scan.assigning = named;
                        // (A word with an `=` in it names nothing after:
                        // `{x}=1` then `= 5` is no assignment.)
                        scan.valued = scan.valued || named || value || own;
                        scan.parameters = scan.parameters || named;
                    }
                    *scan.word += c;
                    if (value) {
                        opens(i);
                    }
                    continue;
                }
                // A `.model`: its header's words separated by `(`, `)`, `,`
                // and `=` too (`.model(D1 D)`).
                const auto heading = [](char h) { return separates(h) || h == '(' || h == ')' || h == ',' || h == '='; };
                const bool starts = i == 0 || heading(line[i - 1]);
                if (scan.part == Part::Header) {
                    if (heading(c)) {
                        continue;
                    }
                    if (starts && (c == ';' || marker(line, i))) {
                        return i;
                    }
                    if (starts && ++scan.words == 3) {
                        scan.part = Part::Type;
                        scan.word = std::string();
                    } else {
                        continue;
                    }
                }
                if (scan.part == Part::Type) {
                    // (To a separator: `D-1` and `D;c` all type.)
                    if (!heading(c)) {
                        *scan.word += c;
                        continue;
                    }
                    wordEnded(scan);
                }
                if (separates(c) || c == '(' || c == ')' || c == ',' || c == '=') {
                    wordEnded(scan);
                    if (c == '=') {
                        scan.part = Part::Value;
                    }
                    continue;
                }
                if (c == ';' || (!scan.word && scan.part == Part::Name && marker(line, i))) {
                    return i;
                }
                if (!scan.word && scan.part == Part::Value) {
                    opens(i);
                }
                scan.word = scan.word.value_or(std::string()) + c;
            }
            return std::string_view::npos;
        };
        std::vector<Line> lines;
        // A failure found as the lines are read, its line's number.
        std::optional<std::pair<std::size_t, std::string>> early;
        // `line` (at `base` in `text`) read on into the last logical line,
        // after `separator`; whether it ended at a comment.
        // (`plus`: a `+` line's, after which a header's `=` names nothing
        // before the line.)
        const auto append = [&](std::string line, std::size_t base, std::string_view separator, std::size_t lineEnd, bool plus = false) {
            Line& last = lines.back();
            if (plus) {
                last.joins.push_back(last.text.size() + separator.size());
                last.scan.previous.clear();
            }
            if (last.scan.statement == Statement::Subcircuit) {
                // (A form feed, vertical tab or lone CR beside a header's
                // `=` is white space there: `r\f=\f1` is `r=1`.)
                const auto loose = [](char c) { return c == '\f' || c == '\v' || c == '\r'; };
                for (std::size_t i = 0; i < line.size(); ++i) {
                    if (line[i] != '=') {
                        continue;
                    }
                    for (std::size_t j = i; j > 0 && loose(line[j - 1]); --j) {
                        line[j - 1] = ' ';
                    }
                    for (std::size_t j = i + 1; j < line.size() && loose(line[j]); ++j) {
                        line[j] = ' ';
                    }
                }
            }
            std::vector<std::size_t> braces;
            const std::size_t comment = scanned(line, base, last.scan, braces);
            if (last.scan.fault && !early) {
                early = {last.number, *last.scan.fault};
            }
            if (last.scan.statement == Statement::Model && !last.scan.braced) {
                wordEnded(last.scan);
            }
            if (last.scan.statement == Statement::Subcircuit && !last.scan.braced && last.scan.word) {
                last.scan.previous = *std::exchange(last.scan.word, std::nullopt);
            }
            if (comment != std::string_view::npos) {
                line.erase(comment);
            }
            for (const std::size_t at : braces) {
                last.braces.push_back(last.text.size() + separator.size() + at);
            }
            last.text += std::string(separator) + line;
            last.end = lineEnd;
            last.commented = comment != std::string_view::npos;
        };
        std::size_t start = 0;
        std::size_t number = 0;
        bool blank = false;
        // A header's `=` ending its line, with no comment after: its value
        // is read on (`blanks` passed over since).
        const auto dangling = [&] {
            return !lines.empty() && lines.back().scan.statement == Statement::Subcircuit && lines.back().scan.assigning && !lines.back().commented &&
                   !lines.back().scan.braced;
        };
        bool blanks = false;
        // Whether the first line from `at` not of a `*` comment is a `+`.
        const auto continuedFrom = [&](std::size_t at) {
            while (at < text.size()) {
                while (at < text.size() && separates(text[at]) && text[at] != '\n') {
                    ++at;
                }
                if (at < text.size() && text[at] == '*') {
                    at = text.find('\n', at);
                    at = at == std::string_view::npos ? text.size() : at + 1;
                    continue;
                }
                return at < text.size() && text[at] == '+';
            }
            return false;
        };
        while (start <= text.size()) {
            const std::size_t lineStart = start;
            std::size_t end = text.find('\n', start);
            std::string_view physical = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            const std::size_t lineEnd = end == std::string_view::npos ? text.size() : end;
            start = lineEnd + 1;
            ++number;
            // (CR LF ends a line, as does CR CR LF; a lone CR does not.)
            for (int cr = 0; cr < 2 && end != std::string_view::npos && !physical.empty() && physical.back() == '\r'; ++cr) {
                physical.remove_suffix(1);
            }
            if (!lines.empty() && lines.back().scan.braced) {
                // (In braces: the line as it is, whatever it starts with.)
                append(std::string(physical), lineStart, "\n", lineEnd);
                continue;
            }
            std::size_t first = 0;
            while (first < physical.size() && separates(physical[first])) {
                ++first;
            }
            std::string line(physical.substr(first));
            if (dangling()) {
                // After a header's dangling `=`: a `+` line continuing it
                // (perhaps after `*` lines), else past blank lines whatever
                // comes next, `*`, `$`, `//` (a value's start), `;` (no
                // value, then a comment) or `.ends` (the value) alike.
                if (line.empty()) {
                    blanks = true;
                    continue;
                }
                if (!blanks && line.front() == '+') {
                    append(line.substr(1), lineStart + first + 1, " ", lineEnd, true);
                } else if (!blanks && line.front() == '*' && continuedFrom(start)) {
                    continue;
                } else {
                    append(line, lineStart + first, " ", lineEnd);
                }
                blanks = false;
                continue;
            }
            if (line.empty()) {
                blank = true;
                continue;
            }
            if (line.front() == '*') {
                continue;
            }
            if (line.front() == '+') {
                // (One with nothing to continue passed over.)
                if (!lines.empty() && !blank) {
                    append(line.substr(1), lineStart + first + 1, " ", lineEnd, true);
                }
                continue;
            }
            std::size_t keywordEnd = 0;
            while (keywordEnd < line.size() && !separates(line[keywordEnd])) {
                ++keywordEnd;
            }
            const std::string keyword = asciiLowered(std::string_view(line).substr(0, keywordEnd));
            if (line.front() == '=' && !lines.empty() && lines.back().scan.statement == Statement::Subcircuit && !lines.back().commented &&
                (lines.back().header || lines.back().scan.words > 2) && !lines.back().scan.valued &&
                std::all_of(text.begin() + static_cast<std::ptrdiff_t>(lines.back().end), text.begin() + static_cast<std::ptrdiff_t>(lineStart), isSpace)) {
                // The white space before a header's `=` runs on past blank
                // lines (no comment line), its `+` lines with it.
                append(line, lineStart + first, " ", lineEnd);
                blank = false;
                continue;
            }
            blank = false;
            if (keyword.starts_with(".param") && first == 0 && !lines.empty() && lines.back().scan.statement == Statement::Subcircuit &&
                !lines.back().header && !lines.back().scan.parameters && !lines.back().commented && lines.back().end + 1 == lineStart) {
                // A header's trailing white space runs on to this line.
                std::size_t last = lines.back().end;
                for (int cr = 0; cr < 2 && last > 0 && text[last - 1] == '\r'; ++cr) {
                    --last;
                }
                const auto words = tokens(std::string_view(line).substr(6), {}, true);
                if (last > 0 && (text[last - 1] == ' ' || text[last - 1] == '\t') && (words.empty() || assignmentAt(words, 0))) {
                    Scan scan;
                    scan.statement = Statement::Subcircuit;
                    scan.words = 3;
                    scan.parameters = true;
                    lines.push_back({number, std::string(), lineStart, lineEnd, false, std::move(scan), {}, true, {}});
                    append(line.substr(6), lineStart + 6, "", lineEnd);
                    continue;
                }
            }
            Scan scan;
            scan.statement = keyword.starts_with(".model") ? Statement::Model : keyword.starts_with(".subckt") ? Statement::Subcircuit : Statement::Other;
            lines.push_back({number, std::string(), lineStart + first, lineEnd, false, std::move(scan), {}, false, {}});
            append(std::move(line), lineStart + first, "", lineEnd);
            if (std::ranges::all_of(lines.back().text, separates)) {
                // (A comment alone.)
                lines.pop_back();
                blank = true;
            }
        }
        // Whether the physical line after the one ending at `at` continues it.
        const auto continuedAfter = [&](std::size_t at) {
            std::size_t i = at + 1;
            while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) {
                ++i;
            }
            return at < text.size() && i < text.size() && text[i] == '+';
        };

        // The whole file parsed first: its models, and its includes in
        // their places, collected only when it parses.
        struct Entry {
            std::optional<SpiceLibraryModel> model;
            std::string include;
        };
        std::vector<Entry> entries;
        int depth = 0;
        std::optional<std::pair<std::size_t, std::string>> open;
        std::size_t consumed = 0;
        const auto failure = [](std::size_t at, const std::string& message) {
            return std::unexpected(Error{ErrorCode::InvalidSyntax, "line " + std::to_string(at) + ": " + message});
        };
        // A header's (or a `.param` it takes) words, values' braces kept,
        // and which start a `+` line (`crossed`: no `=` there names the
        // word before).
        const auto headerWords = [](const Line& line, std::vector<bool>& crossed) {
            std::vector<std::size_t> starts;
            auto words = tokens(line.text, {}, true, [&](std::size_t i) { return std::ranges::find(line.braces, i) != line.braces.end(); }, &starts);
            crossed.assign(words.size(), false);
            for (std::size_t k = 0; k < words.size(); ++k) {
                const std::size_t from = k == 0 ? 0 : starts[k - 1] + 1;
                crossed[k] = std::ranges::any_of(line.joins, [&](std::size_t join) { return join >= from && join <= starts[k]; });
            }
            return words;
        };
        if (early) {
            return failure(early->first, early->second);
        }
        for (std::size_t index = 0; index < lines.size(); ++index) {
            if (lines[index].begin < consumed) {
                continue;  // (In an include's quoted path.)
            }
            const std::size_t at = lines[index].number;
            std::string line = lines[index].text;
            std::vector<std::size_t> braces = lines[index].braces;
            const auto bracedAt = [&](std::size_t offset) {
                return [&braces, offset](std::size_t i) { return std::ranges::find(braces, offset + i) != braces.end(); };
            };
            // (A library's quotes are ordinary characters: `'a b'` two words.)
            auto words = tokens(line, {}, true, bracedAt(0));
            if (words.empty()) {
                continue;
            }
            const std::string keyword = asciiLowered(words.front());
            // `.model` and `.subckt` by their prefixes, a separator after
            // (white space, `(`, `)`, `,` or `=`), else no directive at all.
            const auto directive = [&](std::string_view name) {
                if (!keyword.starts_with(name)) {
                    return false;
                }
                const char next = line.size() > name.size() ? line[name.size()] : ' ';
                return separates(next) || next == '(' || next == ')' || next == ',' || next == '=';
            };
            if ((keyword.starts_with(".model") && !directive(".model")) || (keyword.starts_with(".subckt") && !directive(".subckt"))) {
                return failure(at, "no directive " + words.front());
            }
            // Declarations in a subcircuit's body are checked as those
            // outside are, but are its own: neither collected nor followed.
            if (directive(".subckt")) {
                // (The white space about a header's `=` runs on to the next
                // line as the lines are read: `rload=` then `.ends` has
                // `.ends` its value, `rload` then `= 5` is an assignment.
                // A separator after the keyword is a space.)
                std::vector<bool> crossed;
                Line header = lines[index];
                if (header.text.size() > 7) {
                    header.text[7] = separates(header.text[7]) ? header.text[7] : ' ';
                }
                words = headerWords(header, crossed);
                // The name ends at a separator, as a model's does: `S(a b)`
                // has the terminals `a` and `b)`.  (Its terminals run to
                // white space.)
                if (words.size() >= 2) {
                    // (Separators before it are passed over: `.subckt (S a)`.)
                    const auto heading = [](char c) { return c == '(' || c == ')' || c == ',' || c == '='; };
                    while (words.size() > 2 && std::ranges::all_of(words[1], heading)) {
                        words.erase(words.begin() + 1);
                        crossed.erase(crossed.begin() + 1);
                    }
                    while (words[1].size() > 1 && heading(words[1].front())) {
                        words[1].erase(0, 1);
                    }
                    std::string& name = words[1];
                    if (const auto end = std::ranges::find_if(name, heading); end != name.end() && end != name.begin()) {
                        std::string after(end + 1, name.end());
                        name.erase(end, name.end());
                        if (!after.empty()) {
                            words.insert(words.begin() + 2, std::move(after));
                            crossed.insert(crossed.begin() + 2, false);
                        }
                    }
                }
                if (words.size() < 2) {
                    return failure(at, ".subckt names no subcircuit");
                }
                SpiceLibraryModel model;
                model.name = words[1];
                model.subcircuit = true;
                auto parameters = subcircuitHeader(words, model.pins, crossed);
                if (!parameters) {
                    return failure(at, "the .subckt " + model.name + " has " + parameters.error().message);
                }
                model.parameters = std::move(*parameters);
                // A `.param` its trailing white space ran on to, if its
                // parameters parse.
                if (index + 1 < lines.size() && lines[index + 1].header) {
                    std::vector<bool> nextCrossed;
                    const auto written = headerWords(lines[index + 1], nextCrossed);
                    // (No assignment first: the body's after all.)
                    if (!written.empty() && assignmentAt(written, 0, nextCrossed)) {
                        auto taken = assignments(written, 0, nextCrossed);
                        if (!taken) {
                            return failure(lines[index + 1].number, "the .subckt " + model.name + " has " + taken.error().message);
                        }
                        model.parameters.insert(model.parameters.end(), taken->begin(), taken->end());
                        ++index;
                    }
                }
                if (++depth == 1) {
                    open = {at, words[1]};
                    entries.push_back({std::move(model), {}});
                }
            } else if (keyword.starts_with(".ends")) {
                // (One outside a subcircuit passed over, and any name, or
                // suffix: `.ends}` ends one.)
                depth = std::max(depth - 1, 0);
            } else if (directive(".model")) {
                // Its name after any separators (`.model(D1 D)`), then its
                // type after any (`D1(D)`, so `A (is=1)` has the type `is`)
                // to a separator (`D-1`, `D;c`), then its parameters,
                // parenthesised or not.
                const auto heading = [](char c) { return separates(c) || c == '(' || c == ')' || c == ',' || c == '='; };
                std::string_view rest = std::string_view(line).substr(6);
                while (!rest.empty() && heading(rest.front())) {
                    rest.remove_prefix(1);
                }
                std::size_t nameEnd = 0;
                while (nameEnd < rest.size() && !heading(rest[nameEnd])) {
                    ++nameEnd;
                }
                if (nameEnd == 0) {
                    return failure(at, ".model names no model");
                }
                SpiceLibraryModel model;
                model.name = std::string(rest.substr(0, nameEnd));
                rest.remove_prefix(nameEnd);
                while (!rest.empty() && heading(rest.front())) {
                    rest.remove_prefix(1);
                }
                std::size_t typeEnd = 0;
                while (typeEnd < rest.size() && !heading(rest[typeEnd])) {
                    ++typeEnd;
                }
                model.type = std::string(rest.substr(0, typeEnd));
                if (model.type.empty()) {
                    return failure(at, "the .model " + model.name + " has no type");
                }
                // A VDMOS's polarity, the first word after its type (white
                // space or a `(` between), is part of its type.
                std::string_view list = rest.substr(typeEnd);
                if (sameText(model.type, "vdmos")) {
                    std::size_t i = 0;
                    while (i < list.size() && (separates(list[i]) || list[i] == '(')) {
                        ++i;
                    }
                    const std::string_view word = list.substr(i, 5);
                    const bool separated = i + 5 == list.size() || separates(list[i + 5]) || list[i + 5] == '(' || list[i + 5] == ')' || list[i + 5] == ',';
                    if (i > 0 && (sameText(word, "nchan") || sameText(word, "pchan")) && separated) {
                        model.type += " " + std::string(word);
                        // (A `(` before it still opens the list.)
                        list = list.substr(i + 5);
                    }
                }
                // (Parentheses only separate: unbalanced, they still do.)
                const bool ended = !list.empty() && !separates(list.back()) && list.back() != '(' && list.back() != ')' && list.back() != ',';
                auto parameters = modelParameters(tokens(list, "(),", true, bracedAt(static_cast<std::size_t>(list.data() - line.data()))), ended);
                if (!parameters) {
                    return failure(at, "the .model " + model.name + " has " + parameters.error().message);
                }
                model.parameters = std::move(*parameters);
                if (depth == 0) {
                    entries.push_back({std::move(model), {}});
                }
            } else if (keyword.starts_with(".inc") && depth == 0) {
                // `.inc` and any suffix (`.include`).  A path after a
                // separator, though empty, is looked for; none at all is
                // passed over.  (`.lib` and `.endl` are passed over: a
                // section's models are the file's, and `.lib FILE NAME` is
                // not followed.)
                std::string_view rest = std::string_view(line).substr(words.front().size());
                if (rest.empty()) {
                    continue;
                }
                while (!rest.empty() && isSpace(rest.front())) {
                    rest.remove_prefix(1);
                }
                if (!rest.empty() && (rest.front() == '"' || rest.front() == '\'')) {
                    // Quoted: to the next such quote, on this line or a
                    // later one (which lines it then is), then nothing but
                    // a comment to the line's end, or no include at all.
                    const std::size_t opening = text.find(rest.front(), lines[index].begin + words.front().size());
                    if (const std::size_t closing = text.find(rest.front(), opening + 1); closing != std::string_view::npos) {
                        std::size_t lineEnd = text.find('\n', closing);
                        lineEnd = lineEnd == std::string_view::npos ? text.size() : lineEnd;
                        std::string_view tail = text.substr(closing + 1, lineEnd - closing - 1);
                        while (!tail.empty() && isSpace(tail.front())) {
                            tail.remove_prefix(1);
                        }
                        if ((tail.empty() || commentAt(tail, 0)) && !continuedAfter(lineEnd)) {
                            entries.push_back({std::nullopt, std::string(text.substr(opening + 1, closing - opening - 1))});
                            consumed = lineEnd;
                        }
                        continue;
                    }
                    // (Never closed: unquoted, the quote its own.)
                }
                // Unquoted: the rest of the line as written, its spaces and
                // all, a continuation's newline and `+` too, to a `;`, `$`
                // or `//` anywhere (so `${KIPRJMOD}/x.lib` is empty).
                std::size_t from = lines[index].begin + words.front().size();
                while (from < lines[index].end && (text[from] == ' ' || text[from] == '\t')) {
                    ++from;
                }
                std::size_t to = from;
                while (to < lines[index].end && !commentAt(text, to)) {
                    if (text[to] == '\n' && !continuedAfter(to)) {
                        break;
                    }
                    ++to;
                }
                std::string path(text.substr(from, to - from));
                if (!path.empty() && path.back() == '\r') {
                    path.pop_back();
                }
                if (!path.empty() && path.back() == '\r') {
                    path.pop_back();
                }
                entries.push_back({std::nullopt, std::move(path)});
            }
        }
        if (depth > 0) {
            return failure(open->first, "the .subckt " + open->second + " has no .ends");
        }

        std::vector<SpiceLibraryModel> out;
        for (auto& entry : entries) {
            if (entry.model) {
                out.push_back(std::move(*entry.model));
            } else if (include) {
                include(entry.include, out);
            }
        }
        return out;
    }

    SpiceLibraries::SpiceLibraries(const Environment& environment, std::optional<std::filesystem::path> embeddedDirectory) : _environment(environment) {
        if (embeddedDirectory) {
            _embeddedDirectory = std::move(*embeddedDirectory);
        } else if (const auto cache = environment.useProcessEnvironment ? libraryPaths::userCacheDirectory() : std::nullopt) {
            _embeddedDirectory = *cache / "embed";
        }
        _environment.expandEnvironmentVariables = true;
        if (environment.projectPath) {
            std::error_code ec;
            const auto absolute = std::filesystem::absolute(environment.projectPath->parent_path(), ec);
            _projectDirectory = (ec ? environment.projectPath->parent_path() : absolute).lexically_normal();
            _environment.environmentVariables.try_emplace("KIPRJMOD", toUtf8(*_projectDirectory));
        }
        if (const auto found = environment.environmentVariables.find("SPICE_LIB_DIR"); found != environment.environmentVariables.end()) {
            _spiceLibraryDirectory = fromUtf8(expanded(found->second));
        } else if (environment.useProcessEnvironment) {
            if (const char* value = std::getenv("SPICE_LIB_DIR"); value && *value) {
                _spiceLibraryDirectory = fromUtf8(value);
            }
        }
    }

    std::string SpiceLibraries::expanded(std::string_view text) const {
        return _environment.project ? _environment.project->expandTextVariables(text, _environment) : Project().expandTextVariables(text, _environment);
    }

    namespace {

        constexpr std::string_view embeddedScheme = "kicad_embed://";

    }  // namespace

    Result<std::filesystem::path> SpiceLibraries::materialised(std::string_view name, const EmbeddedFileSources& embedded) const {
        const auto failure = [&](const std::string& why) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "the embedded SPICE library " + std::string(name) + " " + why});
        };
        const EmbeddedFile* file = nullptr;
        for (const auto* files : embedded) {
            if (!files) {
                continue;
            }
            for (const auto& entry : *files) {
                if (const auto* candidate = std::get_if<EmbeddedFile>(&entry); candidate && candidate->name == name) {
                    file = candidate;
                    break;
                }
            }
            if (file) {
                break;
            }
        }
        if (!file) {
            return failure("is not embedded");
        }
        auto contents = embeddedContents(*file);
        if (!contents) {
            return failure(contents.error().message);
        }
        // In the cache directory, else (or when it cannot be made) the
        // system's temporary directory; named by the verified checksum.
        std::error_code ec;
        std::filesystem::path directory = _embeddedDirectory;
        if (directory.empty() || (std::filesystem::create_directories(directory, ec), !std::filesystem::is_directory(directory, ec))) {
            directory = std::filesystem::temp_directory_path(ec);
        }
        const std::filesystem::path path =
            (directory / fromUtf8("kicad_embedded_" + contents->checksum + toUtf8(fromUtf8(std::string(name)).extension()))).lexically_normal();
        if (const auto existing = readFile(path); !existing || *existing != contents->bytes) {
            if (auto written = writeFileAtomically(path, contents->bytes); !written) {
                return std::unexpected(written.error());
            }
        }
        const auto absolute = std::filesystem::absolute(path, ec);
        return ec ? path : absolute;
    }

    Result<std::filesystem::path> SpiceLibraries::resolve(std::string_view text, const std::optional<std::filesystem::path>& from,
                                                          const EmbeddedFileSources& embedded) const {
        const std::string expandedText = expanded(text);
        if (expandedText.empty()) {
            return std::unexpected(Error{ErrorCode::IoError, "the SPICE library path is empty"});
        }
        if (std::string_view(expandedText).starts_with(embeddedScheme)) {
            return materialised(std::string_view(expandedText).substr(embeddedScheme.size()), embedded);
        }
        const std::filesystem::path path = fromUtf8(expandedText);
        std::vector<std::filesystem::path> candidates;
        if (from && path.is_relative()) {
            candidates.push_back(*from / path);
        }
        if (path.is_absolute()) {
            candidates.push_back(path);
        } else {
            if (_projectDirectory) {
                candidates.push_back(*_projectDirectory / path);
            } else {
                candidates.push_back(path);
            }
            if (_spiceLibraryDirectory) {
                candidates.push_back(*_spiceLibraryDirectory / path);
            }
        }
        for (const auto& candidate : candidates) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                const auto absolute = std::filesystem::absolute(candidate, ec);
                return (ec ? candidate : absolute).lexically_normal();
            }
        }
        return std::unexpected(Error{ErrorCode::IoError, "the SPICE library " + std::string(text) +
                                                             (expandedText != text ? " (" + expandedText + ")" : std::string()) + " cannot be found"});
    }

    const Result<SpiceLibrary>& SpiceLibraries::library(const std::filesystem::path& path, bool report) {
        if (report) {
            _reported.insert(path);
        }
        if (const auto found = _libraries.find(path); found != _libraries.end()) {
            return found->second;
        }
        auto text = readFile(path);
        if (!text) {
            return _libraries.emplace(path, std::unexpected(text.error())).first->second;
        }
        SpiceLibrary library;
        library.path = path;
        std::set<std::filesystem::path> reading;
        if (auto parsed = read(path, *text, library, reading); !parsed) {
            return _libraries.emplace(path, std::unexpected(parsed.error())).first->second;
        }
        return _libraries.emplace(path, std::move(library)).first->second;
    }

    std::vector<Error> SpiceLibraries::problems() const {
        std::vector<Error> out;
        for (const auto& [path, library] : _libraries) {
            if (library && _reported.contains(path)) {
                out.insert(out.end(), library->problems.begin(), library->problems.end());
            }
        }
        return out;
    }

    Result<void> SpiceLibraries::read(const std::filesystem::path& path, const std::string& text, SpiceLibrary& into,
                                      std::set<std::filesystem::path>& reading) {
        reading.insert(path);
        const std::function<void(const std::string&, std::vector<SpiceLibraryModel>&)> include = [&](const std::string& named,
                                                                                                    std::vector<SpiceLibraryModel>& models) {
            // Found from the including file's directory first.  A problem
            // is named by the file whose include it is.
            const auto problem = [&](const Error& error) { into.problems.push_back(Error{error.code, toUtf8(path) + ": " + error.message}); };
            // (As read: `a.lib ; note` looks for `a.lib `, as KiCad does.)
            auto found = resolve(named, path.parent_path());
            if (!found) {
                problem(found.error());
                return;
            }
            if (reading.contains(*found)) {
                problem(invalid(toUtf8(*found) + " includes itself"));
                return;
            }
            auto nestedText = readFile(*found);
            if (!nestedText) {
                problem(nestedText.error());
                return;
            }
            // One that does not parse adds nothing, and is a problem of its own.
            SpiceLibrary nested;
            if (auto parsed = read(*found, *nestedText, nested, reading); !parsed) {
                into.problems.push_back(parsed.error());
                return;
            }
            models.insert(models.end(), std::make_move_iterator(nested.models.begin()), std::make_move_iterator(nested.models.end()));
            into.problems.insert(into.problems.end(), nested.problems.begin(), nested.problems.end());
        };
        auto models = parseSpiceLibrary(text, include);
        reading.erase(path);
        if (!models) {
            return std::unexpected(Error{models.error().code, toUtf8(path) + ": " + models.error().message});
        }
        into.models.insert(into.models.end(), std::make_move_iterator(models->begin()), std::make_move_iterator(models->end()));
        return {};
    }

    // --- simulation models ----------------------------------------------------------------------

    const std::vector<SimulationType>& simulationTypes() {
        static const std::vector<SimulationType> types = makeTypes();
        return types;
    }

    std::size_t madeTerminals(const SimulationType& type, std::size_t libraryPins) {
        return std::min(type.terminals.size(), std::max(type.optionalFrom, libraryPins));
    }

    std::optional<std::size_t> namedTerminal(const std::vector<std::string>& names, std::string_view modelPin) {
        if (const auto found = std::ranges::find(names, modelPin); found != names.end()) {
            return static_cast<std::size_t>(found - names.begin());
        }
        if (!modelPin.empty() && modelPin.size() < 9 && std::ranges::all_of(modelPin, [](char c) { return c >= '0' && c <= '9'; })) {
            const std::size_t ordinal = std::stoul(std::string(modelPin));
            if (ordinal >= 1 && ordinal <= names.size()) {
                return ordinal - 1;
            }
        }
        return std::nullopt;
    }

    const SimulationType* simulationType(std::string_view device, std::string_view subtype) {
        const auto& types = simulationTypes();
        const auto found = std::ranges::find_if(types, [&](const SimulationType& type) { return type.device == device && type.subtype == subtype; });
        return found == types.end() ? nullptr : &*found;
    }

    const SimulationParameter* findParameter(const SimulationType& type, std::string_view name) {
        const auto named = [&](std::string_view wanted) -> const SimulationParameter* {
            const auto found = std::ranges::find_if(type.parameters, [&](const SimulationParameter& p) { return sameText(p.name, wanted); });
            return found == type.parameters.end() ? nullptr : &*found;
        };
        if (const auto* found = named(name)) {
            return found;
        }
        return named(std::string(name) + "_");
    }

    const SimulationParameter* libraryCardParameter(const SimulationType& type, std::string_view name) {
        const auto named = [&](std::string_view wanted, bool superfluous) -> const SimulationParameter* {
            const auto found = std::ranges::find_if(type.parameters, [&](const SimulationParameter& p) {
                return p.role == SimulationParameter::Role::Model && p.superfluous == superfluous && sameText(p.name, wanted);
            });
            return found == type.parameters.end() ? nullptr : &*found;
        };
        for (const std::string& wanted : {std::string(name), std::string(name) + "_"}) {
            if (const auto* found = named(wanted, false)) {
                return found;
            }
        }
        // An alias stands for the first parameter of its identifier, whether
        // instance or model: the two are not told apart.
        for (const std::string& wanted : {std::string(name), std::string(name) + "_"}) {
            if (const auto* alias = named(wanted, true)) {
                const auto target = std::ranges::find_if(type.parameters, [&](const SimulationParameter& p) {
                    return p.role != SimulationParameter::Role::Positional && !p.superfluous && p.id == alias->id;
                });
                return target == type.parameters.end() ? nullptr : &*target;
            }
        }
        return nullptr;
    }

    bool libraryCardSelector(std::string_view name) { return sameText(name, "level") || sameText(name, "version"); }

    std::string migratedPins(const SimulationUnit& unit, const SimulationInputs& inputs, SpiceLibraries& libraries) {
        const auto field = [&](const char* name) {
            const auto found = unit.fields.find(name);
            return found == unit.fields.end() ? std::string() : found->second;
        };
        if (anyField(unit.fields, currentFields) || !anyField(unit.fields, olderFields)) {
            return field("Sim.Pins");
        }
        if (anyField(unit.fields, intermediateFields)) {
            const std::string device = trimmed(field("Sim_Device"));
            return convertedOldPins(field("Sim_Pins"), inputs.libraryPins, device.empty() ? referencePrefix(inputs.reference) : device);
        }
        return legacyPlan(unit, inputs, libraries).pins;
    }

    Result<std::optional<SimulationModel>> simulationModel(const SimulationInputs& given, SpiceLibraries& libraries) {
        // The other units' pins, each migrated, for the merge.
        SimulationInputs inputs = given;
        inputs.otherUnitPins.clear();
        if (inputs.multiUnit) {
            for (const auto& unit : inputs.otherUnits) {
                inputs.otherUnitPins.push_back(migratedPins(unit, given, libraries));
            }
        }
        const auto field = [&](const char* name) { return fieldOf(inputs, name); };
        const auto present = [&](std::span<const char* const> names) { return anyField(inputs.fields, names); };
        bool disabled = false;
        if (const auto enable = field("Sim.Enable"); enable && simulationDisabled(*enable)) {
            disabled = true;
        }
        Result<std::optional<SimulationModel>> model = std::nullopt;
        if (present(currentFields) || !present(olderFields)) {
            const Fields fields = {trimmed(field("Sim.Device").value_or("")), trimmed(field("Sim.Type").value_or("")), trimmed(field("Sim.Library").value_or("")),
                                   trimmed(field("Sim.Name").value_or("")),   field("Sim.Params").value_or(""),        field("Sim.Pins").value_or("")};
            model = currentModel(inputs, fields, libraries);
        } else if (present(intermediateFields)) {
            // KiCad 7 development fields, renamed; their pins are indices.
            Fields fields;
            fields.device = trimmed(field("Sim_Device").value_or(""));
            fields.subtype = trimmed(field("Sim_Type").value_or(""));
            fields.parameters = field("Sim_Params").value_or("");
            fields.pins = convertedOldPins(field("Sim_Pins").value_or(""), inputs.libraryPins, fields.device.empty() ? referencePrefix(inputs.reference) : fields.device);
            model = currentModel(inputs, fields, libraries);
        } else {
            if (const auto enabled = field("Spice_Netlist_Enabled"); enabled && simulationDisabled(*enabled)) {
                disabled = true;
            }
            model = legacyModel(inputs, libraries);
        }
        // A disabled model is still made, and its problems still count; a
        // raw fallback is made afresh, without the flag.
        if (model && *model) {
            (*model)->nodesFormat = field("Sim.NodesFormat").value_or("");
            (*model)->decomposition = field("Sim.Decomposition").value_or("");
            (*model)->disabled = disabled && !(*model)->fallback.has_value();
        }
        return model;
    }

}  // namespace kicad::detail
