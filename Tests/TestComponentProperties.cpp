/// @file
/// Components' electrical properties: ComponentProperties, and the fields of
/// placed symbols and footprints it is made from.
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/ComponentProperties.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::ComponentType;
    using qicad::ComponentProperties;
    using qicad::ComponentProperty;
    using enum qicad::ComponentProperty;

    ComponentProperties valued(const std::string& reference, const std::string& value) { return {reference, {{"Value", value}}}; }

    /// What `property` of `component` is: the number, `none`, or `error`.
    std::string read(const ComponentProperties& component, ComponentProperty property) {
        const auto quantity = component.quantity(property);
        if (!quantity) {
            return "error";
        }
        if (!*quantity) {
            return "none";
        }
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.12g", **quantity);
        return buffer;
    }

    std::string message(const ComponentProperties& component, ComponentProperty property) {
        const auto quantity = component.quantity(property);
        return quantity ? std::string("no error") : quantity.error().message;
    }

    void checkValues(const std::string& reference, ComponentProperty property, std::initializer_list<std::pair<const char*, const char*>> cases) {
        for (const auto& [value, expected] : cases) {
            CHECK_EQ(std::string(value) + " -> " + read(valued(reference, value), property), std::string(value) + " -> " + expected);
        }
    }

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    const std::string root = "a0000000-0000-4000-8000-000000000001";

    std::string property(const std::string& name, const std::string& value, bool onBoard) {
        static int next = 0;
        char uuid[40];
        std::snprintf(uuid, sizeof uuid, "b0000000-0000-4000-8000-%012d", ++next);
        return " (property \"" + name + "\" \"" + value + "\" " +
               (onBoard ? "(at 0 0) (layer \"F.Fab\") (uuid \"" + std::string(uuid) + "\") (effects (font (size 1 1) (thickness 0.15)))"
                        : "(at 0 0 0) " + std::string(effects)) +
               ")";
    }

    std::string variant(const std::string& value) { return " (variant (name \"Lite\") (field (name \"Value\") (value \"" + value + "\")))"; }

    /// C1, with `fields`, whose variant Lite has Value `lite`.
    qicad::Schematic schematic(const qicad::StringMap& fields, const std::string& lite, const std::string& more = {}) {
        std::string properties = property("Reference", "C?", false);
        for (const auto& [name, value] : fields) {
            properties += property(name, value, false);
        }
        auto result = qicad::Schematic::parse(
            "(kicad_sch (version 20261015) (generator \"test\") (uuid \"" + root +
            "\") (paper \"A4\") (lib_symbols) (symbol (lib_id \"Device:C\") (at 10 20 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) "
            "(on_board yes) (in_pos_files yes) (dnp no) (uuid \"e0000000-0000-4000-8000-000000000001\")" +
            properties + " (instances" + more + " (project \"demo\" (path \"/" + root + "\" (reference \"C1\") (unit 1)" + variant(lite) +
            ")))) (sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE_OK(result);
        return std::move(*result);
    }

    qicad::Board board(const qicad::StringMap& fields, const std::string& lite) {
        std::string properties = property("Reference", "C1", true);
        for (const auto& [name, value] : fields) {
            properties += property(name, value, true);
        }
        auto result = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\") (footprint \"Lib:C_0603\" (layer \"F.Cu\") "
                                          "(uuid \"c0000000-0000-4000-8000-000000000001\") (at 10 20)" +
                                          properties + " (attr smd)" + variant(lite) + "))");
        REQUIRE_OK(result);
        return std::move(*result);
    }

    const qicad::schematic::SymbolInstanceItem& symbolOf(const qicad::Schematic& schematic) {
        return qicad::get<qicad::schematic::SymbolInstanceItem>(schematic.items().front());
    }

    const qicad::board::FootprintInstanceItem& footprintOf(const qicad::Board& board) {
        return qicad::get<qicad::board::FootprintInstanceItem>(board.items().front());
    }

}  // namespace

TEST_CASE("component properties: a Value of one quantity") {
    checkValues("R1", Resistance,
                {{"10k", "10000"}, {"4k7", "4700"}, {"0R1", "0.1"}, {"1R", "1"}, {"2R2", "2.2"}, {"R47", "0.47"}, {"0", "0"}, {"100", "100"},
                 {"1m", "0.001"}, {"1M", "1000000"}, {"10 k", "10000"}, {"10 kOhm", "10000"}, {"10 k\u03A9", "10000"}, {"4.7\u2126", "4.7"},
                 {"1,000", "1000"}, {"10k Ohm", "10000"}});
    checkValues("C1", Capacitance,
                {{"100n", "1e-07"}, {"100\u00B5", "0.0001"}, {"100\u03BC", "0.0001"}, {"4u7", "4.7e-06"}, {"220\u00B5F", "0.00022"}, {"100 nF", "1e-07"},
                 {"100nf", "1e-07"}, {"100 n F", "1e-07"}, {"1,000pF", "1e-09"}});
    checkValues("L1", Inductance, {{"10u", "1e-05"}, {"4u7H", "4.7e-06"}, {"2.2 mH", "0.0022"}});
    checkValues("F1", RatedCurrent, {{"2", "2"}, {"500mA", "0.5"}});
    checkValues("Y1", Frequency, {{"16M", "16000000"}, {"32.768kHz", "32768"}});

    const ComponentProperties c1 = valued("C1", "100n");
    CHECK_EQ(read(c1, Resistance), std::string("none"));
    CHECK_EQ(read(c1, Inductance), std::string("none"));
    CHECK_EQ(read(c1, RatedVoltage), std::string("none"));
}

TEST_CASE("component properties: without a unit, the type must be known") {
    CHECK_EQ(read(valued("U1", "100nF"), Capacitance), std::string("1e-07"));
    CHECK_EQ(read(valued("U1", "100n"), Capacitance), std::string("none"));
    for (const char* reference : {"RN1", "RT1", "C_IN1", "CN?", "", "r1"}) {
        CHECK(valued(reference, "10k").componentType() != ComponentType::Resistor);
        CHECK_EQ(read(valued(reference, "10k"), Resistance), std::string("none"));
    }
    CHECK(valued("R?", "").componentType() == ComponentType::Resistor);
    CHECK(valued("R", "").componentType() == ComponentType::Resistor);
    // Sim.Device says first; a model that is neither leaves it to the reference.
    CHECK(ComponentProperties("RN1", {{"Sim.Device", "R"}}).componentType() == ComponentType::Resistor);
    CHECK(ComponentProperties("R1", {{"Sim.Device", "C"}}).componentType() == ComponentType::Capacitor);
    CHECK(ComponentProperties("C1", {{"Sim.Device", "SUBCKT"}}).componentType() == ComponentType::Capacitor);
}

TEST_CASE("component properties: a component's type is stored, or inferred from its reference") {
    const auto typed = [](const std::string& reference, const qicad::StringMap& fields = {}) {
        bool inferred = false;
        const ComponentProperties component(reference, fields);
        const auto type = component.componentType(inferred);
        CHECK(component.componentType() == type);
        return (type ? std::string(to_string(*type)) : std::string("none")) + (inferred ? ", inferred" : "");
    };
    for (const auto& [reference, expected] : {std::pair{"R1", "Resistor"}, {"RN12", "ResistorNetwork"}, {"C?", "Capacitor"}, {"U3", "IntegratedCircuit"},
                                              {"LED1", "LED"}, {"L1", "Inductor"}, {"LS1", "Loudspeaker"}, {"FB2", "FerriteBead"}, {"VR1", "VoltageRegulator"},
                                              {"ZD1", "ZenerDiode"}, {"TP4", "TestPoint"}, {"CR1", "Diode"}, {"SW1", "Switch"}}) {
        CHECK_EQ(typed(reference), std::string(expected) + ", inferred");
    }
    for (const char* reference : {"", "1", "?", "r1", "XYZ1", "#PWR01", "R_A1"}) {
        CHECK_EQ(typed(reference), std::string("none"));
    }
    CHECK_EQ(typed("U1", {{"Sim.Device", "C"}}), std::string("Capacitor, inferred"));

    // What is stored wins, however it is spelled, over the reference and Sim.Device.
    CHECK_EQ(typed("R1", {{"ComponentType", "Capacitor"}}), std::string("Capacitor"));
    CHECK_EQ(typed("R1", {{"ComponentType", "Capacitor"}, {"Sim.Device", "R"}}), std::string("Capacitor"));
    CHECK_EQ(typed("R1", {{"ComponentType", "Resistor"}}), std::string("Resistor"));
    CHECK_EQ(typed("D1", {{"Component Type", " infrared_diode "}}), std::string("InfraredDiode"));
    CHECK_EQ(typed("U1", {{"component_type", "Opto-Isolator"}}), std::string("OptoIsolator"));
    CHECK_EQ(typed("X1", {{"ComponentType", "led"}}), std::string("LED"));
    // Blank or unknown, it is as if it were not there.
    CHECK_EQ(typed("R1", {{"ComponentType", " "}}), std::string("Resistor, inferred"));
    CHECK_EQ(typed("R1", {{"ComponentType", "Widget"}}), std::string("Resistor, inferred"));
    CHECK_EQ(typed("XYZ1", {{"ComponentType", "Widget"}}), std::string("none"));
    // Type is something else: what sort of capacitor.
    CHECK_EQ(typed("C1", {{"Type", "Inductor"}}), std::string("Capacitor, inferred"));
    for (int i = 0; i <= static_cast<int>(ComponentType::ZenerDiode); ++i) {
        const std::string name(to_string(static_cast<ComponentType>(i)));
        CHECK_EQ(typed("R1", {{"ComponentType", name}}), name);
    }
}

TEST_CASE("component properties: a stored type says how Value is read") {
    // R1 is really a capacitor, so its Value is no failed resistance.
    const ComponentProperties wronglyNamed("R1", {{"Value", "100n"}, {"ComponentType", "Capacitor"}});
    CHECK_EQ(read(wronglyNamed, Capacitance), std::string("1e-07"));
    CHECK_EQ(read(wronglyNamed, Resistance), std::string("none"));
    CHECK_EQ(read({"R1", {{"Value", "100nF"}, {"ComponentType", "Capacitor"}}}, Resistance), std::string("none"));
    // Relatives' Values are read only when their type is stored.
    CHECK_EQ(read({"RN1", {{"Value", "10k"}, {"ComponentType", "ResistorNetwork"}}}, Resistance), std::string("10000"));
    CHECK_EQ(read({"X1", {{"Value", "25M"}, {"ComponentType", "PoweredOscillator"}}}, Frequency), std::string("25000000"));
    // Another type's bare Value is nothing, whatever the reference.
    CHECK_EQ(read({"R1", {{"Value", "10k"}, {"ComponentType", "Jumper"}}}, Resistance), std::string("none"));
    CHECK_EQ(read({"C1", {{"Value", "DNP"}, {"ComponentType", "TestPoint"}}}, Capacitance), std::string("none"));
}

TEST_CASE("component properties: a Value describing several") {
    for (const char* value : {"1mF, 50V", "1mF,50V", "1mF 50V", "1 mF 50 V", "1m 50V", "1mF/50V", "1mF; 50V", "50V 1mF", "1mF, 50VDC", "1mF ceramic 50V"}) {
        const ComponentProperties component = valued("C1", value);
        CHECK_EQ(std::string(value) + " -> " + read(component, Capacitance) + ", " + read(component, RatedVoltage), std::string(value) + " -> 0.001, 50");
    }
    const ComponentProperties resistor = valued("R1", "10k \u00B11% 1/4W 0603 100ppm/K");
    CHECK_EQ(read(resistor, Resistance), std::string("10000"));
    CHECK_EQ(read(resistor, Tolerance), std::string("0.01"));
    CHECK_EQ(read(resistor, PowerDissipation), std::string("0.25"));
    CHECK_EQ(resistor.temperatureCoefficient().value_or(""), std::string("100ppm/K"));
    CHECK_EQ(resistor.text(PowerDissipation).value_or(""), std::string("1/4W"));

    const ComponentProperties capacitor = valued("C1", "100n/50V X7R +/-10% 0402");
    CHECK_EQ(read(capacitor, Capacitance), std::string("1e-07"));
    CHECK_EQ(read(capacitor, RatedVoltage), std::string("50"));
    CHECK_EQ(read(capacitor, Tolerance), std::string("0.1"));
    CHECK_EQ(capacitor.temperatureCoefficient().value_or(""), std::string("X7R"));
    checkValues("C1", Tolerance, {{"10u 5 %", "0.05"}, {"10u \u00B1 5%", "0.05"}, {"10u\u00B15%", "0.05"}, {"10p \u00B10.5pF", "none"}});
    checkValues("R1", PowerDissipation, {{"10k 1/10W", "0.1"}, {"10k,1/4 W", "0.25"}, {"10k 125mW", "0.125"}});
    checkValues("C1", Capacitance, {{"0402 100n", "1e-07"}, {"10p \u00B10.5pF", "1e-11"}, {"DNP 100n", "1e-07"}});

    // Ohms and farads beside the main quantity are not it.
    const ComponentProperties inductor = valued("L1", "10uH 2A 50m\u03A9");
    CHECK_EQ(read(inductor, Inductance), std::string("1e-05"));
    CHECK_EQ(read(inductor, RatedCurrent), std::string("2"));
    CHECK_EQ(read(inductor, DcResistance), std::string("0.05"));
    CHECK_EQ(read(inductor, Resistance), std::string("none"));
    const ComponentProperties crystal = valued("Y1", "16MHz, 18pF, 20ppm");
    CHECK_EQ(read(crystal, Frequency), std::string("16000000"));
    CHECK_EQ(read(crystal, LoadCapacitance), std::string("1.8e-11"));
    CHECK_EQ(read(crystal, Capacitance), std::string("none"));
    CHECK(!crystal.temperatureCoefficient());

    // Of another type, it is all quantities or nothing.
    CHECK_EQ(read(valued("CB1", "100nF, 50V"), RatedVoltage), std::string("50"));
    CHECK_EQ(read(valued("U1", "LM317 2H"), Inductance), std::string("none"));
    CHECK_EQ(read(valued("U1", "3V3"), RatedVoltage), std::string("none"));
    CHECK_EQ(read(valued("U1", "100nF 10k\u03A9"), Capacitance), std::string("none"));
}

TEST_CASE("component properties: a Value that cannot be read is an error, not a guess") {
    checkValues("C1", Capacitance,
                {{"DNP", "error"}, {"", "none"}, {"  ", "none"}, {"4,7\u00B5", "error"}, {"100/16V", "error"}, {"10 000", "error"}, {"10u 22u", "error"},
                 {"10u 10uF", "1e-05"}, {"-10u", "error"}, {"100n50V", "error"}, {"50V", "error"}, {"GRM188R71C104KA01D", "error"}});
    checkValues("R1", Resistance, {{"4,7k", "error"}, {"1/4W", "error"}, {"+10k", "error"}});
    checkValues("C1", RatedVoltage, {{"DNP", "none"}, {"10u 16V/25V", "error"}, {"10u", "none"}});
    CHECK_EQ(message(valued("C1", "DNP"), Capacitance), std::string("C1: Value 'DNP' gives no capacitance"));
    CHECK_EQ(message(valued("C1", "10u 16V/25V"), RatedVoltage), std::string("C1: Value '10u 16V/25V' gives more than one rated voltage"));
    CHECK(!valued("C1", "DNP").text(Capacitance));
    // A part wrongly named for its Value has what the Value says.
    CHECK_EQ(read(valued("R1", "100nF"), Capacitance), std::string("1e-07"));
    CHECK_EQ(read(valued("R1", "100nF"), Resistance), std::string("error"));
}

TEST_CASE("component properties: fields of their own come first") {
    const ComponentProperties capacitor("C1", {{"Value", "100n 50V"},
                                               {"Capacitance", "220nF"},
                                               {"rated_voltage", "25"},
                                               {"Tolerance", "5"},
                                               {"Type", "Ceramic"},
                                               {"Temperature Coefficient", "X5R"},
                                               {"Manufacturer_Part_Number", "GRM188"},
                                               {"LCSC Part #", "C123"}});
    CHECK_EQ(read(capacitor, Capacitance), std::string("2.2e-07"));
    CHECK_EQ(read(capacitor, RatedVoltage), std::string("25"));
    CHECK_EQ(read(capacitor, Tolerance), std::string("0.05"));
    CHECK_EQ(capacitor.type().value_or(""), std::string("Ceramic"));
    CHECK_EQ(capacitor.temperatureCoefficient().value_or(""), std::string("X5R"));
    CHECK_EQ(capacitor.mpn().value_or(""), std::string("GRM188"));
    CHECK_EQ(capacitor.text(Capacitance).value_or(""), std::string("220nF"));

    const ComponentProperties resistor("R1", {{"Resistance", "4k7"}, {"Power Dissipation", "1/4W"}, {"Tolerance", "+/-1%"}, {"Composition", "Thick film"}});
    CHECK_EQ(read(resistor, Resistance), std::string("4700"));
    CHECK_EQ(read(resistor, PowerDissipation), std::string("0.25"));
    CHECK_EQ(read(resistor, Tolerance), std::string("0.01"));
    CHECK_EQ(resistor.composition().value_or(""), std::string("Thick film"));

    // An unreadable one is an error, whatever Value says; a blank one is not there.
    CHECK_EQ(message({"C1", {{"Value", "100n"}, {"Capacitance", "lots"}}}, Capacitance),
             std::string("C1: Capacitance 'lots' cannot be read as a quantity in F"));
    CHECK_EQ(read({"C1", {{"Value", "100n"}, {"Capacitance", "10k\u03A9"}}}, Capacitance), std::string("error"));
    CHECK_EQ(read({"C1", {{"Value", "100n"}, {"Capacitance", " "}}}, Capacitance), std::string("1e-07"));
    // The exact name before another spelling; the better name before a lesser.
    CHECK_EQ(read({"C1", {{"CAPACITANCE", "1n"}, {"Capacitance", "2n"}}}, Capacitance), std::string("2e-09"));
    CHECK_EQ(ComponentProperties("U1", {{"Part Number", "b"}, {"MPN", "a"}}).mpn().value_or(""), std::string("a"));
    CHECK(!ComponentProperties("U1", {{"LCSC Part #", "C123"}, {"Value", "LM317"}}).mpn());
    // A Voltage is a limit only of a passive part.
    CHECK_EQ(read({"C1", {{"Voltage", "50V"}}}, RatedVoltage), std::string("50"));
    CHECK_EQ(read({"CB1", {{"Voltage", "50V"}, {"Value", "10uF, 25V"}}}, RatedVoltage), std::string("50"));
    CHECK_EQ(read({"BT1", {{"Voltage", "3V"}}}, RatedVoltage), std::string("none"));
    CHECK_EQ(read({"BT1", {{"Maximum Voltage", "4.2V"}}}, RatedVoltage), std::string("4.2"));
    CHECK_EQ(std::string(fieldName(RatedVoltage)), std::string("Rated Voltage"));
    CHECK_EQ(std::string(fieldName(ManufacturerPartNumber)), std::string("MPN"));
    const auto text = capacitor.quantity(Type);
    REQUIRE(!text);
    CHECK(text.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("component properties: a symbol and its footprint agree, variants and text variables included") {
    const qicad::StringMap fields{{"Value", "100n, ${Rating}"}, {"Rating", "50V"}, {"MPN", "${REFERENCE}-X"}};
    const qicad::Schematic drawn = schematic(fields, "DNP");
    const qicad::Board placed = board(fields, "DNP");
    const qicad::schematic::SymbolInstanceItem& symbol = symbolOf(drawn);
    const qicad::board::FootprintInstanceItem& footprint = footprintOf(placed);
    const std::string path = "/" + root;
    qicad::Environment environment;
    environment.schematic = &drawn;
    environment.board = &placed;

    CHECK_EQ(symbol.reference(path, environment), std::string("C1"));
    CHECK_EQ(symbol.reference("/elsewhere", environment), std::string("C?"));
    CHECK_EQ(footprint.reference(environment), std::string("C1"));
    CHECK_EQ(symbol.field("Value", path, environment).value_or(""), std::string("100n, 50V"));
    CHECK_EQ(footprint.field("Value", environment).value_or(""), std::string("100n, 50V"));
    CHECK(!symbol.field("Nothing", path, environment));
    CHECK(!footprint.field("Nothing", environment));
    CHECK_EQ(symbol.field("Value", path, {}).value_or(""), std::string("100n, ${Rating}"));
    CHECK_EQ(footprint.field("Value", {}).value_or(""), std::string("100n, ${Rating}"));

    for (const ComponentProperties& component : {symbol.componentProperties(path, environment), footprint.componentProperties(environment)}) {
        CHECK_EQ(component.reference(), std::string("C1"));
        CHECK_EQ(read(component, Capacitance), std::string("1e-07"));
        CHECK_EQ(read(component, RatedVoltage), std::string("50"));
        CHECK_EQ(component.mpn().value_or(""), std::string("C1-X"));
    }
    CHECK(symbol.componentProperties(path, environment) == footprint.componentProperties(environment));

    environment.variant = "Lite";
    CHECK_EQ(message(symbol.componentProperties(path, environment), Capacitance), std::string("C1: Value 'DNP' gives no capacitance"));
    CHECK(symbol.componentProperties(path, environment) == footprint.componentProperties(environment));
}

TEST_CASE("component properties: the project's own record of a symbol's reference is read") {
    const qicad::Schematic drawn = schematic({{"Value", "1n"}}, "2n", " (project \"old\" (path \"/" + root + "\" (reference \"C9\") (unit 1)))");
    qicad::Environment environment;
    CHECK_EQ(symbolOf(drawn).reference("/" + root, environment), std::string("C9"));
    environment.projectPath = "demo.kicad_pro";
    CHECK_EQ(symbolOf(drawn).reference("/" + root, environment), std::string("C1"));
}
