/// @file
/// Simulation models, as `docs/SPICE Netlist Export.md` describes them.
///
/// Here are the grammar of symbols' `Sim.*` fields and the numbers in them,
/// SPICE model libraries, and the model a component's fields select.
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
#include "QiCad/Environment.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/Project.hpp"

namespace qicad::detail {

    namespace {

        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

        bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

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

        /// Longer spellings first, so that `Meg` is not read as `M` and `eg`.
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

        /// A number with an SI prefix, as it was written and as it is worth.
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
        /// separate too.
        std::vector<std::string> tokens(std::string_view text, std::string_view separators = {}) {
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
            for (const char c : text) {
                if (quote) {
                    current += c;
                    if (c == quote) {
                        quote = 0;
                    }
                } else if (braces > 0) {
                    current += c;
                    braces += c == '{' ? 1 : c == '}' ? -1 : 0;
                } else if (c == '{') {
                    current += c;
                    braces = 1;
                } else if (c == '"' || c == '\'') {
                    current += c;
                    quote = c;
                } else if (isSpace(c) || separators.find(c) != std::string_view::npos) {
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

        // --- the model types ---------------------------------------------------------

        using Role = SimulationParameter::Role;

        SimulationParameter parameter(std::string name, Role role, std::string spiceName = {}) {
            SimulationParameter out;
            out.name = std::move(name);
            out.role = role;
            out.spiceName = std::move(spiceName);
            return out;
        }

        /// A parameter of an ngspice device.
        struct SpiceDeviceParameter {
            std::string_view name;
            /// Its identifier's value, shared by its aliases.
            int id;
            bool flag;
            /// Whether ngspice marks it redundant: an alias.
            bool redundant;
        };

        /// An ngspice device, and the parameters of it and of its models.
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

        /// A component's simulation fields, current or legacy.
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
            bool fromValue = false;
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
                        fromValue = true;
                    } else {
                        fields.subtype = "=";
                        parameters = std::vector<SimParameter>{{asciiLowered(device), value}};
                        fromValue = true;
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
                fromValue = !inferred.empty() && noParameters;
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
                        fromValue = true;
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
            out.inferred = fromValue;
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
            /// Where the model comes from.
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

        /// `text` read in the numeric parameter grammar.  That is
        /// `[sign] digits [. digits] [e|E [sign] digits] [suffix]`, the suffix one of a f p n u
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

    namespace {

        /// A model library read by its declaration grammar (parseSpiceLibrary()),
        /// straight from its text: each rule reads on from a position, one
        /// that does not match reading nothing, and a declaration that
        /// cannot be read throws a Failure.
        class LibraryReader {
        public:
            /// What the file cannot have: where its statement (or a header's
            /// `.param`) starts, and what is wrong.
            struct Failure {
                std::size_t at;
                std::string message;
            };

            /// A top-level `.model` or `.subckt`, or an include's path.
            struct Entry {
                std::optional<SpiceLibraryModel> model;
                std::string include;
            };

            explicit LibraryReader(std::string_view text) : _text(text), _lastBrace(text.rfind('}')) {}

            /// The file's top-level declarations and includes, in order.
            std::vector<Entry> read() {
                std::vector<Entry> entries;
                statements(0, &entries, false);
                return entries;
            }

        private:
            static constexpr std::size_t none = std::string_view::npos;
            /// What separates a model's words, and a subcircuit's name, as
            /// white space does; and ends a header's value.
            static constexpr std::string_view punctuation = "(),=";

            std::string_view _text;
            /// The last `}`: a value's `{` before it is braced.
            std::size_t _lastBrace;

            /// A parameter, and where in the text what follows it starts.
            struct Assignment {
                SimParameter parameter;
                std::size_t end;
            };

            static bool blank(char c) { return c == ' ' || c == '\t'; }

            /// The character at `p`, a NUL past the end.
            char at(std::size_t p) const { return p < _text.size() ? _text[p] : '\0'; }

            std::string text(std::size_t from, std::size_t to) const { return std::string(_text.substr(from, to - from)); }

            bool startsWith(std::size_t p, std::string_view prefix) const { return startsWithText(_text.substr(p), prefix); }

            /// The length of a line ending at `p`: LF, CR LF or CR CR LF (a
            /// lone CR is none).
            std::size_t newline(std::size_t p) const {
                if (at(p) == '\n') {
                    return 1;
                }
                if (at(p) == '\r' && at(p + 1) == '\n') {
                    return 2;
                }
                return at(p) == '\r' && at(p + 1) == '\r' && at(p + 2) == '\n' ? 3 : 0;
            }

            /// Where the physical line holding `p` ends: at its line ending,
            /// or the text's end.
            std::size_t lineEnd(std::size_t p) const {
                std::size_t end = _text.find('\n', p);
                if (end == none) {
                    return _text.size();
                }
                for (int cr = 0; cr < 2 && end > p && _text[end - 1] == '\r'; ++cr) {
                    --end;
                }
                return end;
            }

            std::size_t blanks(std::size_t p) const {
                while (blank(at(p))) {
                    ++p;
                }
                return p;
            }

            /// Past white space of any kind, line endings included.
            std::size_t spaces(std::size_t p) const {
                while (p < _text.size() && isSpace(_text[p])) {
                    ++p;
                }
                return p;
            }

            /// Whether a comment starts at `p`: a `;`, `$` or `//`, or (where
            /// a `value` would start, and takes a `$` or `//`) a `;` alone.
            bool comment(std::size_t p, bool value = false) const {
                return at(p) == ';' || (!value && (at(p) == '$' || (at(p) == '/' && at(p + 1) == '/')));
            }

            /// Past a statement's end at `p`: blanks, perhaps a comment, then
            /// a line ending or the text's end.
            std::optional<std::size_t> ending(std::size_t p) const {
                p = blanks(p);
                if (comment(p)) {
                    p = lineEnd(p);
                }
                if (p == _text.size()) {
                    return p;
                }
                if (const std::size_t n = newline(p)) {
                    return p + n;
                }
                return std::nullopt;
            }

            /// Past the `+` of a continuation at `p`: blanks and perhaps a
            /// comment ending the line (only a `;` before a `value`), its
            /// line ending, any `*` comment lines, then blanks and the `+`.
            std::optional<std::size_t> continuation(std::size_t p, bool value = false) const {
                p = blanks(p);
                if (comment(p, value)) {
                    p = lineEnd(p);
                }
                for (std::size_t n = newline(p); n != 0; n = newline(p)) {
                    p = blanks(p + n);
                    if (at(p) == '+') {
                        return p + 1;
                    }
                    if (at(p) != '*') {
                        return std::nullopt;
                    }
                    p = lineEnd(p);
                }
                return std::nullopt;
            }

            /// Past separators at `p`: blanks, continuations and the
            /// characters of `also` (`value`: before a value).
            std::size_t separators(std::size_t p, std::string_view also, bool value = false) const {
                while (true) {
                    if (p < _text.size() && (blank(_text[p]) || also.find(_text[p]) != none)) {
                        ++p;
                    } else if (const auto next = continuation(p, value)) {
                        p = *next;
                    } else {
                        return p;
                    }
                }
            }

            /// Past the logical line holding `p`: its physical line and those
            /// continuing it.
            std::size_t pastStatement(std::size_t p) const {
                std::size_t end = lineEnd(p);
                while (const auto next = continuation(end)) {
                    end = lineEnd(*next);
                }
                return end + newline(end);
            }

            /// Where a name or type from `p` ends: at a blank, a line ending
            /// or punctuation.
            std::size_t token(std::size_t p) const {
                while (p < _text.size() && !blank(_text[p]) && !newline(p) && punctuation.find(_text[p]) == none) {
                    ++p;
                }
                return p;
            }

            /// Where a value from `p` ends: a `{` with a `}` anywhere after it
            /// runs to the first; then on to a blank, a line ending,
            /// punctuation or a `;`.
            std::size_t value(std::size_t p) const {
                if (at(p) == '{' && _lastBrace != none && _lastBrace > p) {
                    p = _text.find('}', p + 1) + 1;
                }
                while (p < _text.size() && !blank(_text[p]) && !newline(p) && _text[p] != ';' && punctuation.find(_text[p]) == none) {
                    ++p;
                }
                return p;
            }

            /// A header's `NAME=VALUE` at `p`: before the `=`, white space
            /// (blank lines too), then a continuation if that crossed no line
            /// ending, with the `=` straight after its `+`; after the `=`, a
            /// continuation, then white space.
            std::optional<Assignment> assignment(std::size_t p) const {
                std::size_t q = p;
                if (!isLetter(at(q)) && at(q) != '_') {
                    return std::nullopt;
                }
                while (isLetter(at(q)) || isDigit(at(q)) || at(q) == '_') {
                    ++q;
                }
                const std::size_t nameEnd = q;
                q = spaces(q);
                if (_text.substr(nameEnd, q - nameEnd).find('\n') == none) {
                    if (const auto next = continuation(q)) {
                        q = *next;
                    }
                }
                if (at(q) != '=') {
                    return std::nullopt;
                }
                ++q;
                if (const auto next = continuation(q, true)) {
                    q = *next;
                }
                q = spaces(q);
                const std::size_t end = value(q);
                return Assignment{{text(p, nameEnd), text(q, end)}, end};
            }

            /// Whether `keyword` (by prefix, in any case) starts the statement
            /// at `p`.  A separator or line ending must follow it.
            bool directive(std::size_t p, std::string_view keyword) const {
                if (!startsWith(p, keyword)) {
                    return false;
                }
                const std::size_t after = p + keyword.size();
                if (after == _text.size() || blank(_text[after]) || punctuation.find(_text[after]) != none || newline(after)) {
                    return true;
                }
                std::size_t end = after;
                while (end < _text.size() && !blank(_text[end]) && !newline(end)) {
                    ++end;
                }
                throw Failure{p, "no directive " + text(p, end)};
            }

            /// Statements from the line starting at `p`, to the text's end;
            /// in a `body`, past the `.ends` ending it (`none` with none).
            /// Top-level declarations go into `entries`.
            std::size_t statements(std::size_t p, std::vector<Entry>* entries, bool body) {
                while (p < _text.size()) {
                    const std::size_t q = blanks(p);
                    if (q == _text.size()) {
                        break;
                    }
                    if (const std::size_t n = newline(q)) {
                        p = q + n;
                    } else if (_text[q] == '*') {
                        const std::size_t end = lineEnd(q);
                        p = end + newline(end);
                    } else if (directive(q, ".model")) {
                        p = model(q, entries);
                    } else if (directive(q, ".subckt")) {
                        p = subcircuit(q, entries);
                    } else if (startsWith(q, ".ends")) {
                        p = pastStatement(q);
                        if (body) {
                            return p;
                        }
                    } else if (const auto end = startsWith(q, ".inc") ? include(q, entries) : std::nullopt) {
                        p = *end;
                    } else {
                        p = pastStatement(q);
                    }
                }
                return body ? none : p;
            }

            /// The `.model` at `start`, past it.
            std::size_t model(std::size_t start, std::vector<Entry>* entries) {
                std::size_t p = separators(start + 6, punctuation);
                const std::size_t nameEnd = token(p);
                if (nameEnd == p) {
                    throw Failure{start, ".model names no model"};
                }
                SpiceLibraryModel model;
                model.name = text(p, nameEnd);
                const std::string owner = "the .model " + model.name + " has ";
                p = separators(nameEnd, punctuation);
                const std::size_t typeEnd = token(p);
                if (typeEnd == p) {
                    throw Failure{start, owner + "no type"};
                }
                model.type = text(p, typeEnd);
                p = typeEnd;
                // A VDMOS's polarity, after a separator, is its type's.
                if (sameText(model.type, "vdmos")) {
                    const std::size_t q = separators(p, punctuation);
                    for (const std::string_view polarity : {"nchan", "pchan"}) {
                        const std::size_t after = q + polarity.size();
                        if (startsWith(q, polarity) && (blank(at(after)) || punctuation.find(at(after)) != none || ending(after))) {
                            model.type += " " + text(q, after);
                            p = after;
                        }
                    }
                }
                // Its parameters: a name, a separator, a value (perhaps
                // empty), and again, to the statement's end.
                while (true) {
                    p = separators(p, punctuation);
                    if (const auto end = ending(p)) {
                        p = *end;
                        break;
                    }
                    std::size_t end = p;
                    while (end < _text.size() && !blank(_text[end]) && !newline(end) && _text[end] != ';' && punctuation.find(_text[end]) == none) {
                        ++end;
                    }
                    const std::string name = text(p, end);
                    if (!identifier(name)) {
                        throw Failure{start, owner + misnamed(name).message};
                    }
                    const std::size_t from = separators(end, punctuation, true);
                    if (from == end) {
                        throw Failure{start, owner + "a parameter " + name + " with no value at the statement's end"};
                    }
                    p = value(from);
                    model.parameters.push_back({name, text(from, p)});
                }
                if (entries) {
                    entries->push_back({std::move(model), {}});
                }
                return p;
            }

            /// The `.subckt` at `start` and its body, past its `.ends`.
            std::size_t subcircuit(std::size_t start, std::vector<Entry>* entries) {
                std::size_t p = separators(start + 7, punctuation);
                const std::size_t nameEnd = token(p);
                if (nameEnd == p) {
                    throw Failure{start, ".subckt names no subcircuit"};
                }
                SpiceLibraryModel model;
                model.name = text(p, nameEnd);
                model.subcircuit = true;
                // Its terminals, each to white space, to the statement's end
                // or the first assignment; a nameless `=` between them
                // separates.
                p = separators(nameEnd, punctuation);
                while (true) {
                    if (const auto end = parameterLine(model, p)) {
                        p = *end;
                        break;
                    }
                    if (const auto end = ending(p)) {
                        p = *end;
                        break;
                    }
                    if (at(p) == '\f' || at(p) == '\v' || at(p) == '\r') {
                        throw Failure{start, "a .subckt header has a form feed, vertical tab or carriage return among its terminals"};
                    }
                    auto first = assignment(p);
                    if (!first && startsWith(p, "params:")) {
                        first = assignment(separators(p + 7, punctuation));
                    }
                    if (first) {
                        p = parameters(model, std::move(*first), start);
                        break;
                    }
                    std::size_t end = p;
                    while (end < _text.size() && !isSpace(_text[end])) {
                        ++end;
                    }
                    model.pins.push_back(text(p, end));
                    p = separators(end, "=");
                }
                p = statements(p, nullptr, true);
                if (p == none) {
                    throw Failure{start, "the .subckt " + model.name + " has no .ends"};
                }
                if (entries) {
                    entries->push_back({std::move(model), {}});
                }
                return p;
            }

            /// A `.param` starting the very next line after a header's
            /// trailing blank at `p` (its line's end), as the header's
            /// parameters when its first assignment reads: past them.
            std::optional<std::size_t> parameterLine(SpiceLibraryModel& model, std::size_t p) {
                const std::size_t n = newline(p);
                if (n == 0 || !blank(at(p - 1)) || !startsWith(p + n, ".param")) {
                    return std::nullopt;
                }
                auto first = assignment(separators(p + n + 6, punctuation));
                if (!first) {
                    return std::nullopt;
                }
                return parameters(model, std::move(*first), p + n);
            }

            /// A header's parameters from `first`, separated as a model's
            /// words are, to the statement's end; past them.  `line`: where
            /// they started.
            std::size_t parameters(SpiceLibraryModel& model, Assignment first, std::size_t line) {
                std::size_t p = first.end;
                model.parameters.push_back(std::move(first.parameter));
                while (true) {
                    p = separators(p, punctuation);
                    if (const auto end = ending(p)) {
                        return *end;
                    }
                    auto next = assignment(p);
                    if (!next) {
                        std::size_t end = p;
                        while (end < _text.size() && !blank(_text[end]) && !newline(end)) {
                            ++end;
                        }
                        const std::string word = text(p, end);
                        const std::size_t equals = word.find('=');
                        throw Failure{line, "the .subckt " + model.name + " has " +
                                                (equals != std::string::npos && equals > 0 ? misnamed(word.substr(0, equals)).message
                                                                                           : "a bare " + word + " among its parameters")};
                    }
                    p = next->end;
                    model.parameters.push_back(std::move(next->parameter));
                }
            }

            /// Whether the line ending at `p` has a `+` line straight after it.
            bool joined(std::size_t p) const {
                const std::size_t n = newline(p);
                return n != 0 && at(blanks(p + n)) == '+';
            }

            /// The include at `start` (`.inc` and any suffix), past it; none
            /// when it is no include.  Its path, after blanks or a
            /// continuation: quoted, to the closing quote, wherever that is;
            /// or else as written, to a comment or a line ending, either with
            /// no `+` line straight after it; then the statement's end.
            std::optional<std::size_t> include(std::size_t start, std::vector<Entry>* entries) const {
                std::size_t p = start;
                while (p < _text.size() && !blank(_text[p]) && !newline(p)) {
                    ++p;
                }
                const std::size_t from = separators(p, "");
                if (from == p) {
                    return std::nullopt;
                }
                const char quote = at(from);
                std::size_t to = quote == '"' || quote == '\'' ? _text.find(quote, from + 1) : none;
                std::string path;
                if (to != none) {
                    path = text(from + 1, to);
                    ++to;
                } else {
                    to = from;
                    while (to < _text.size()) {
                        if (comment(to)) {
                            const std::size_t end = lineEnd(to);
                            if (!joined(end)) {
                                break;
                            }
                            to = end;
                        } else if (newline(to) && !joined(to)) {
                            break;
                        } else {
                            ++to;
                        }
                    }
                    path = text(from, to);
                }
                const auto end = ending(separators(to, ""));
                if (end && entries) {
                    entries->push_back({std::nullopt, std::move(path)});
                }
                return end;
            }
        };

    }  // namespace

    Result<std::vector<SpiceLibraryModel>> parseSpiceLibrary(
        std::string_view text, const std::function<void(const std::string& path, std::vector<SpiceLibraryModel>& into)>& include) {
        // The whole file is read before its includes are followed.
        std::vector<LibraryReader::Entry> entries;
        try {
            entries = LibraryReader(text).read();
        } catch (const LibraryReader::Failure& failure) {
            const auto line = std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(failure.at), '\n') + 1;
            return std::unexpected(Error{ErrorCode::InvalidSyntax, "line " + std::to_string(line) + ": " + failure.message});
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
        into.files.emplace_back(path, text);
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
            into.files.insert(into.files.end(), std::make_move_iterator(nested.files.begin()), std::make_move_iterator(nested.files.end()));
        };
        auto models = parseSpiceLibrary(text, include);
        reading.erase(path);
        if (!models) {
            return std::unexpected(Error{models.error().code, toUtf8(path) + ": " + models.error().message});
        }
        for (auto& model : *models) {
            if (model.file.empty()) {
                model.file = path;
            }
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

    bool simulationDisabled(const SimulationInputs& inputs) {
        if (const auto enable = fieldOf(inputs, "Sim.Enable"); enable && simulationDisabled(*enable)) {
            return true;
        }
        // The legacy field counts among legacy fields alone.
        if (anyField(inputs.fields, currentFields) || !anyField(inputs.fields, olderFields) || anyField(inputs.fields, intermediateFields)) {
            return false;
        }
        const auto enabled = fieldOf(inputs, "Spice_Netlist_Enabled");
        return enabled && simulationDisabled(*enabled);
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
        const bool disabled = simulationDisabled(inputs);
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

}  // namespace qicad::detail
