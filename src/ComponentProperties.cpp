/// @file
/// What components are, read from their fields: see ComponentProperties.hpp.
#include "QiCad/ComponentProperties.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Modification.hpp"

namespace qicad {

    namespace {

        constexpr std::string_view omega = "\u03A9";      ///< GREEK CAPITAL LETTER OMEGA, as parseQuantity() gives ohms
        constexpr std::string_view plusMinus = "\u00B1";  ///< PLUS-MINUS SIGN

        /// How a property is kept in fields.
        struct PropertyEntry {
            ComponentProperty property;
            /// Its unit; empty for text.
            std::string_view unit;
            /// What an error calls it.
            std::string_view called;
            /// The fields it is read from, the one it is best kept in first.
            std::initializer_list<std::string_view> fields;
            /// A name that means it only of a component known to be passive.
            std::string_view general = {};
        };

        using enum ComponentProperty;

        /// In the order of ComponentProperty.
        const PropertyEntry propertyTable[] = {
            {Resistance, omega, "resistance", {"Resistance"}},
            {Capacitance, "F", "capacitance", {"Capacitance"}},
            {Inductance, "H", "inductance", {"Inductance"}},
            {Frequency, "Hz", "frequency", {"Frequency"}},
            {RatedVoltage, "V", "rated voltage", {"Rated Voltage", "Maximum Voltage", "Max Voltage", "Voltage Rating"}, "Voltage"},
            {RatedCurrent, "A", "rated current", {"Rated Current", "Maximum Current", "Max Current", "Current Rating"}, "Current"},
            {SaturationCurrent, "A", "saturation current", {"Saturation Current"}},
            {PowerDissipation, "W", "power dissipation", {"Power Dissipation", "Rated Power", "Maximum Power", "Max Power", "Power Rating"}, "Power"},
            {Tolerance, "%", "tolerance", {"Tolerance"}},
            {DcResistance, omega, "DC resistance", {"DC Resistance", "DCR"}},
            {EquivalentSeriesResistance, omega, "equivalent series resistance", {"Equivalent Series Resistance", "ESR"}},
            {LoadCapacitance, "F", "load capacitance", {"Load Capacitance"}},
            {TemperatureCoefficient, {}, "temperature coefficient", {"Temperature Coefficient", "Temperature Characteristic", "Dielectric"}},
            {Type, {}, "type", {"Type"}},
            {Composition, {}, "composition", {"Composition"}},
            {ManufacturerPartNumber,
             {},
             "manufacturer part number",
             {"MPN", "Manufacturer Part Number", "Manufacturer Part", "Mfr Part Number", "Mfr Part", "Part Number"}},
        };

        const PropertyEntry& entryOf(ComponentProperty property) { return propertyTable[static_cast<std::size_t>(property)]; }

        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

        std::string_view trimmed(std::string_view text) {
            while (!text.empty() && isSpace(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && isSpace(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        std::string lowered(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        /// `name` as field names are compared.
        std::string nameKey(std::string_view name) {
            std::string out = lowered(trimmed(name));
            std::ranges::replace_if(out, [](char c) { return c == '_' || c == '-'; }, ' ');
            return out;
        }

        void replaceAll(std::string& text, std::string_view from, std::string_view to) {
            for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
                text.replace(at, from.size(), to);
            }
        }

        /// A number and its unit: one of the property table's, or empty.
        struct Amount {
            double value = 0.0;
            std::string_view unit;
        };

        /// `text` as a quantity in a unit of the property table, or in none:
        /// parseQuantity()'s, a fraction of a watt (`1/4W`), or a tolerance.
        /// None for a signed number, which no property is, but for `±5%`.
        std::optional<Amount> amountOf(std::string_view text) {
            text = trimmed(text);
            const bool either = text.starts_with(plusMinus);
            if (either) {
                text = trimmed(text.substr(plusMinus.size()));
            }
            if (text.empty() || text.front() == '+' || text.front() == '-') {
                return std::nullopt;
            }
            std::optional<double> divided;
            if (const std::size_t slash = text.find('/'); slash != std::string_view::npos) {
                const std::string_view above = text.substr(0, slash);
                const auto numerator = modification::parseQuantity(above);
                if (!numerator || !std::ranges::all_of(above, isDigit) || slash + 1 == text.size() || !isDigit(text[slash + 1])) {
                    return std::nullopt;
                }
                divided = numerator->value;
                text.remove_prefix(slash + 1);
            }
            const auto quantity = modification::parseQuantity(text);
            if (!quantity) {
                return std::nullopt;
            }
            std::string unit = lowered(quantity->unit);
            if (unit == "vdc") {
                unit = "v";
            }
            Amount out{quantity->value, {}};
            if (!unit.empty()) {
                const auto* const known = std::ranges::find_if(propertyTable, [&](const PropertyEntry& entry) {
                    return !entry.unit.empty() && (entry.unit == quantity->unit || lowered(entry.unit) == unit);
                });
                if (known == std::ranges::end(propertyTable)) {
                    return std::nullopt;
                }
                out.unit = known->unit;
            }
            if (divided) {
                if (out.unit != "W" || out.value == 0.0) {
                    return std::nullopt;
                }
                out.value = *divided / out.value;
            }
            if (either && out.unit != "%") {
                return std::nullopt;
            }
            return out;
        }

        bool isPlainNumber(std::string_view word) {
            return !word.empty() && std::ranges::all_of(word, [](char c) { return isDigit(c) || c == '.' || c == ','; });
        }

        /// Whether `word` names how a part changes with temperature: an EIA
        /// ceramic class (`X7R`, `C0G`, and `NP0`), or parts per million.
        bool isTemperatureCoefficient(std::string_view word) {
            constexpr std::string_view classOne[] = {"C0G", "COG", "NP0", "NPO", "C0H", "U2J"};
            if (std::ranges::find(classOne, word) != std::ranges::end(classOne)) {
                return true;
            }
            if (word.size() == 3 && std::string_view("XYZ").contains(word[0]) && std::string_view("2456789").contains(word[1]) &&
                std::string_view("ACDEFLPRSTUV").contains(word[2])) {
                return true;
            }
            if (word.starts_with(plusMinus)) {
                word.remove_prefix(plusMinus.size());
            }
            const std::size_t ppm = lowered(word).find("ppm");
            return ppm != std::string::npos && isPlainNumber(trimmed(word.substr(0, ppm)));
        }

        /// The words of a Value: what its commas, semicolons, slashes and spaces
        /// part, a number put back together with a unit after it.
        std::vector<std::string> wordsOf(std::string_view value) {
            std::string text(value);
            replaceAll(text, "+/-", plusMinus);
            replaceAll(text, "+-", plusMinus);
            replaceAll(text, plusMinus, " " + std::string(plusMinus));
            std::vector<std::string> out;
            // Whether a comma or the like, not only spaces, came before the word.
            std::vector<bool> parted;
            std::string word;
            bool hard = false;
            const auto finish = [&] {
                if (!word.empty()) {
                    out.push_back(std::exchange(word, {}));
                    parted.push_back(std::exchange(hard, false));
                }
            };
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (isSpace(c)) {
                    finish();
                    continue;
                }
                if (c == ';' || c == ',' || c == '/') {
                    // `4,7k`, `1,000` and `1/4W` stay whole, to be read as one
                    // number or not at all; so does `100ppm/K`.
                    const bool within = c != ';' && isPlainNumber(word) && i + 1 < text.size() && isDigit(text[i + 1]);
                    const bool perDegree = c == '/' && (lowered(word).ends_with("ppm"));
                    if (!within && !perDegree) {
                        finish();
                        hard = true;
                        continue;
                    }
                }
                word += c;
            }
            finish();

            std::vector<std::string> joined;
            for (std::size_t i = 0; i < out.size(); ++i) {
                std::string each = out[i];
                if (each == plusMinus && i + 1 < out.size()) {
                    each += out[++i];
                }
                while (i + 1 < out.size() && !parted[i + 1]) {
                    const std::string& next = out[i + 1];
                    const bool thousands = isPlainNumber(each) && next.size() == 3 && std::ranges::all_of(next, isDigit);
                    const auto alone = amountOf(each);
                    const bool bare = alone ? alone->unit.empty() : each.starts_with(plusMinus) || each.contains('/');
                    const bool unit = bare && !isDigit(next.front()) && !next.starts_with(plusMinus) &&
                                      (isTemperatureCoefficient(each + next) || [&] {
                                          const auto both = amountOf(each + next);
                                          return both && (!both->unit.empty() || isPlainNumber(each));
                                      }());
                    if (!thousands && !unit) {
                        break;
                    }
                    each += (thousands ? " " : "") + next;
                    ++i;
                }
                joined.push_back(std::move(each));
            }
            return joined;
        }

        /// In the order of ComponentType.
        constexpr std::string_view typeNames[] = {
            "Assembly",
            "Attenuator",
            "Isolator",
            "BridgeRectifier",
            "Battery",
            "BatteryHolder",
            "Capacitor",
            "CircuitBreaker",
            "CapacitorNetwork",
            "Diode",
            "Thyristor",
            "DelayLine",
            "DiodeNetwork",
            "Display",
            "Fuse",
            "FerriteBead",
            "Fiducial",
            "Filter",
            "Generator",
            "Oscillator",
            "Hardware",
            "Circulator",
            "DirectionalCoupler",
            "InfraredDiode",
            "Jack",
            "Jumper",
            "Relay",
            "Contactor",
            "Inductor",
            "Coil",
            "LED",
            "Loudspeaker",
            "Buzzer",
            "Motor",
            "Microphone",
            "MechanicalPart",
            "OptoIsolator",
            "Plug",
            "Photodiode",
            "Transistor",
            "Resistor",
            "ResistorNetwork",
            "Thermistor",
            "Varistor",
            "VariableResistor",
            "Switch",
            "SparkArrestor",
            "Thermocouple",
            "TestPoint",
            "Transformer",
            "Tuner",
            "IntegratedCircuit",
            "VacuumTube",
            "VoltageRegulator",
            "Crystal",
            "CeramicResonator",
            "PoweredOscillator",
            "ZenerDiode",
        };
        static_assert(std::size(typeNames) == static_cast<std::size_t>(ComponentType::ZenerDiode) + 1);

        /// `name` as types are compared: in lower case, with nothing between its words.
        std::string typeKey(std::string_view name) {
            std::string out = nameKey(name);
            std::erase_if(out, isSpace);
            return out;
        }

        /// The type the ComponentType field of `fields` holds, if it names one.
        std::optional<ComponentType> storedType(const StringMap& fields) {
            for (const auto& [name, value] : fields) {
                if (typeKey(name) != "componenttype") {
                    continue;
                }
                const std::string wanted = typeKey(value);
                const auto* const found = std::ranges::find(typeNames, wanted, typeKey);
                if (found != std::ranges::end(typeNames)) {
                    return static_cast<ComponentType>(found - std::ranges::begin(typeNames));
                }
            }
            return std::nullopt;
        }

        std::optional<ComponentType> inferredType(std::string_view reference, const StringMap& fields) {
            if (const auto device = fields.find("Sim.Device"); device != fields.end()) {
                const std::string_view named = trimmed(device->second);
                if (named == "R") {
                    return ComponentType::Resistor;
                }
                if (named == "C") {
                    return ComponentType::Capacitor;
                }
                if (named == "L") {
                    return ComponentType::Inductor;
                }
            }
            static constexpr std::pair<std::string_view, ComponentType> table[] = {
                {"A", ComponentType::Assembly},
                {"AT", ComponentType::Attenuator},
                {"B", ComponentType::Motor},
                {"BR", ComponentType::BridgeRectifier},
                {"BT", ComponentType::Battery},
                {"BZ", ComponentType::Buzzer},
                {"C", ComponentType::Capacitor},
                {"CB", ComponentType::CircuitBreaker},
                {"CN", ComponentType::CapacitorNetwork},
                {"CR", ComponentType::Diode},
                {"D", ComponentType::Diode},
                {"DC", ComponentType::DirectionalCoupler},
                {"DL", ComponentType::DelayLine},
                {"DN", ComponentType::DiodeNetwork},
                {"DS", ComponentType::Display},
                {"F", ComponentType::Fuse},
                {"FB", ComponentType::FerriteBead},
                {"FD", ComponentType::Fiducial},
                {"FID", ComponentType::Fiducial},
                {"FL", ComponentType::Filter},
                {"G", ComponentType::Generator},
                {"H", ComponentType::Hardware},
                {"HY", ComponentType::Circulator},
                {"IC", ComponentType::IntegratedCircuit},
                {"J", ComponentType::Jack},
                {"JP", ComponentType::Jumper},
                {"K", ComponentType::Relay},
                {"L", ComponentType::Inductor},
                {"LED", ComponentType::LED},
                {"LS", ComponentType::Loudspeaker},
                {"MH", ComponentType::Hardware},
                {"MK", ComponentType::Microphone},
                {"MP", ComponentType::MechanicalPart},
                {"OP", ComponentType::OptoIsolator},
                {"P", ComponentType::Plug},
                {"Q", ComponentType::Transistor},
                {"R", ComponentType::Resistor},
                {"RN", ComponentType::ResistorNetwork},
                {"RT", ComponentType::Thermistor},
                {"RV", ComponentType::Varistor},
                {"S", ComponentType::Switch},
                {"SW", ComponentType::Switch},
                {"T", ComponentType::Transformer},
                {"TC", ComponentType::Thermocouple},
                {"TH", ComponentType::Thermistor},
                {"TP", ComponentType::TestPoint},
                {"U", ComponentType::IntegratedCircuit},
                {"V", ComponentType::VacuumTube},
                {"VR", ComponentType::VoltageRegulator},
                {"Y", ComponentType::Crystal},
                {"ZD", ComponentType::ZenerDiode},
            };
            const std::string_view prefix = reference.substr(0, reference.find_first_of("0123456789?"));
            const auto* const found = std::ranges::find(table, prefix, &std::pair<std::string_view, ComponentType>::first);
            return found == std::ranges::end(table) ? std::nullopt : std::optional(found->second);
        }

        /// The one of Resistor, Capacitor, Inductor, Fuse and Crystal whose Value
        /// is read as that of a component of type `type` is; none for others.
        /// Relatives of those five must have their type stored.
        std::optional<ComponentType> readAs(std::optional<ComponentType> type, bool inferred) {
            using enum ComponentType;
            if (!type) {
                return std::nullopt;
            }
            switch (*type) {
                case Resistor:
                case Capacitor:
                case Inductor:
                case Fuse:
                case Crystal:
                    return type;
                default:
                    break;
            }
            if (inferred) {
                return std::nullopt;
            }
            switch (*type) {
                case ResistorNetwork:
                case VariableResistor:
                case Thermistor:
                    return Resistor;
                case CapacitorNetwork:
                    return Capacitor;
                case Coil:
                    return Inductor;
                case CircuitBreaker:
                    return Fuse;
                case CeramicResonator:
                case Oscillator:
                case PoweredOscillator:
                    return Crystal;
                default:
                    return std::nullopt;
            }
        }

        /// The main quantity of a component of `type`, one of those readAs() gives.
        ComponentProperty mainProperty(ComponentType type) {
            switch (type) {
                case ComponentType::Capacitor:
                    return Capacitance;
                case ComponentType::Inductor:
                    return Inductance;
                case ComponentType::Fuse:
                    return RatedCurrent;
                case ComponentType::Crystal:
                    return Frequency;
                default:
                    return Resistance;
            }
        }

        /// What a quantity in `unit` beside the main quantity of a component of
        /// `type`, one of those readAs() gives, is, if anything.
        std::optional<ComponentProperty> besideMain(ComponentType type, std::string_view unit) {
            if (unit == "V") {
                return RatedVoltage;
            }
            if (unit == "A") {
                return RatedCurrent;
            }
            if (unit == "W") {
                return PowerDissipation;
            }
            if (unit == "%") {
                return Tolerance;
            }
            if (unit == omega && type == ComponentType::Inductor) {
                return DcResistance;
            }
            if (unit == omega && (type == ComponentType::Capacitor || type == ComponentType::Crystal)) {
                return EquivalentSeriesResistance;
            }
            if (unit == "F" && type == ComponentType::Crystal) {
                return LoadCapacitance;
            }
            return std::nullopt;
        }

    }  // namespace

    std::string_view to_string(ComponentType type) noexcept { return typeNames[static_cast<std::size_t>(type)]; }

    std::string_view fieldName(ComponentProperty property) noexcept { return *entryOf(property).fields.begin(); }

    ComponentProperties::ComponentProperties(std::string reference, StringMap fields)
        : _reference(std::move(reference)), _fields(std::move(fields)), _type(storedType(_fields)) {
        if (!_type) {
            _type = inferredType(_reference, _fields);
            _typeInferred = _type.has_value();
        }
        for (const PropertyEntry& entry : propertyTable) {
            _readField(entry.property, false);
        }
        const auto passive = [&] {
            return readAs(_type, _typeInferred).has_value() || _readings.contains(Resistance) || _readings.contains(Capacitance) ||
                   _readings.contains(Inductance);
        };
        // Value may be all that says the component is passive, but its fields
        // come first.
        auto fromValue = _valueReadings();
        if (passive() || fromValue.contains(Resistance) || fromValue.contains(Capacitance) || fromValue.contains(Inductance)) {
            for (const PropertyEntry& entry : propertyTable) {
                _readField(entry.property, true);
            }
        }
        _readings.merge(fromValue);
    }

    std::optional<std::string> ComponentProperties::field(const std::string& name) const {
        const auto found = _fields.find(name);
        return found == _fields.end() ? std::nullopt : std::optional(found->second);
    }

    void ComponentProperties::_readField(ComponentProperty property, bool general) {
        const PropertyEntry& entry = entryOf(property);
        if (_readings.contains(property) || (general && entry.general.empty())) {
            return;
        }
        const auto filled = [](const auto& field) { return !trimmed(field.second).empty(); };
        const auto named = [&](std::string_view name) {
            if (const auto exact = _fields.find(std::string(name)); exact != _fields.end() && filled(*exact)) {
                return exact;
            }
            return std::ranges::find_if(_fields, [&, key = nameKey(name)](const auto& field) { return filled(field) && nameKey(field.first) == key; });
        };
        auto found = _fields.end();
        if (general) {
            found = named(entry.general);
        } else {
            for (const std::string_view name : entry.fields) {
                if (found = named(name); found != _fields.end()) {
                    break;
                }
            }
        }
        if (found == _fields.end()) {
            return;
        }
        Reading reading{found->first, std::string(trimmed(found->second)), std::nullopt, {}};
        if (!entry.unit.empty()) {
            std::string text = reading.text;
            replaceAll(text, "+/-", plusMinus);
            replaceAll(text, "+-", plusMinus);
            // A tolerance without a unit is in percent.
            std::string_view number = text;
            if (number.starts_with(plusMinus)) {
                number.remove_prefix(plusMinus.size());
            }
            if (property == Tolerance && isPlainNumber(trimmed(number))) {
                text += '%';
            }
            const auto amount = amountOf(text);
            if (amount && (amount->unit.empty() || amount->unit == entry.unit)) {
                reading.value = property == Tolerance ? amount->value / 100.0 : amount->value;
            } else {
                reading.problem = std::format("cannot be read as a quantity in {}", entry.unit);
            }
        }
        _readings.emplace(property, std::move(reading));
    }

    std::map<ComponentProperty, ComponentProperties::Reading> ComponentProperties::_valueReadings() const {
        const auto value = _fields.find("Value");
        if (value == _fields.end() || trimmed(value->second).empty()) {
            return {};
        }
        const std::string whole(trimmed(value->second));

        struct Word {
            std::string text;
            Amount amount;
        };

        const std::optional<ComponentType> known = readAs(_type, _typeInferred);
        std::vector<Word> amounts;
        std::map<ComponentProperty, Reading> found;
        bool others = false;
        const std::vector<std::string> words = wordsOf(whole);
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (isTemperatureCoefficient(words[i])) {
                // A crystal's parts per million are more likely its tolerance.
                if (known == ComponentType::Crystal && !words[i].contains('/')) {
                    continue;
                }
                found.try_emplace(TemperatureCoefficient, Reading{value->first, words[i], std::nullopt, {}});
            } else if (const auto amount = amountOf(words[i]); !amount) {
                others = true;
            } else if (!amount->unit.empty() || !isPlainNumber(words[i]) || i == 0) {
                // A number alone after the first word is a package (`0603`).
                amounts.push_back({words[i], *amount});
            }
        }

        const auto give = [&](ComponentProperty property, const Word& word) {
            const double number = property == Tolerance ? word.amount.value / 100.0 : word.amount.value;
            const auto [at, added] = found.try_emplace(property, Reading{value->first, word.text, number, {}});
            if (!added && at->second.value != number) {
                at->second = {value->first, whole, std::nullopt, std::format("gives more than one {}", entryOf(property).called)};
            }
        };

        // Unless the type says, it must all be quantities, and the one of them that
        // is a resistance, capacitance or inductance says what it is.
        std::optional<ComponentType> type = known;
        if (!type) {
            if (others) {
                return {};
            }
            for (const auto& [unit, means] : {std::pair{omega, ComponentType::Resistor}, std::pair{std::string_view("F"), ComponentType::Capacitor},
                                              std::pair{std::string_view("H"), ComponentType::Inductor}}) {
                if (std::ranges::any_of(amounts, [&](const Word& word) { return word.amount.unit == unit; })) {
                    if (type) {
                        return {};
                    }
                    type = means;
                }
            }
            if (!type) {
                return {};
            }
        }

        const ComponentProperty main = mainProperty(*type);
        const std::string_view mainUnit = entryOf(main).unit;
        // The main quantity: with its unit, else with only a prefix, else a number alone.
        for (const auto& chosen : std::array<bool (*)(const Word&, std::string_view), 3>{
                 [](const Word& word, std::string_view unit) { return word.amount.unit == unit; },
                 [](const Word& word, std::string_view) { return word.amount.unit.empty() && !isPlainNumber(word.text); },
                 [](const Word& word, std::string_view) { return word.amount.unit.empty(); },
             }) {
            // Without a unit, only a type known from elsewhere says what it is.
            for (const Word& word : amounts) {
                if (chosen(word, mainUnit) && (!word.amount.unit.empty() || known)) {
                    give(main, word);
                }
            }
            if (found.contains(main)) {
                break;
            }
        }
        const bool hasMain = found.contains(main);
        for (const Word& word : amounts) {
            if (word.amount.unit.empty() || word.amount.unit == mainUnit) {
                continue;
            }
            if (!hasMain && word.amount.unit == omega) {
                give(Resistance, word);
            } else if (!hasMain && word.amount.unit == "F") {
                give(Capacitance, word);
            } else if (!hasMain && word.amount.unit == "H") {
                give(Inductance, word);
            } else if (const auto property = besideMain(*type, word.amount.unit)) {
                give(*property, word);
            }
        }
        if (!hasMain) {
            found.emplace(main, Reading{value->first, whole, std::nullopt, std::format("gives no {}", entryOf(main).called)});
        }
        return found;
    }

    Result<std::optional<double>> ComponentProperties::quantity(ComponentProperty property) const {
        if (entryOf(property).unit.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} is text, not a quantity", entryOf(property).called)});
        }
        const auto found = _readings.find(property);
        if (found == _readings.end()) {
            return std::nullopt;
        }
        const Reading& reading = found->second;
        if (!reading.problem.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidValue, std::format("{}{}{} '{}' {}", _reference, _reference.empty() ? "" : ": ", reading.field,
                                                                              reading.text, reading.problem)});
        }
        return reading.value;
    }

    std::optional<std::string> ComponentProperties::text(ComponentProperty property) const {
        const auto found = _readings.find(property);
        if (found == _readings.end() || (found->second.field == "Value" && !found->second.problem.empty())) {
            return std::nullopt;
        }
        return found->second.text;
    }

}  // namespace qicad
