#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/EmbeddedData.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Spice.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/Netlist.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::netlist::Format;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    constexpr const char* rootUuid = "a0000000-0000-4000-8000-000000000001";

    int nextId = 100;

    std::string freshId() { return "e0000000-0000-4000-8000-000000" + std::to_string(100000 + nextId++); }

    std::string uuid() { return "(uuid \"" + freshId() + "\")"; }

    /// The UUID of placed symbol `n`, which orders the elements.
    std::string symbolUuid(int n) { return "c0000000-0000-4000-8000-0000000000" + std::string(n < 10 ? "0" : "") + std::to_string(n); }

    std::string num(double v) { return std::to_string(v); }

    std::string property(const std::string& name, const std::string& value) {
        return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
    }

    std::string wire(double x0, double y0, double x1, double y1) {
        return "(wire (pts (xy " + num(x0) + " " + num(y0) + ") (xy " + num(x1) + " " + num(y1) + ")) (stroke (width 0) (type default)) " + uuid() + ")";
    }

    std::string label(const std::string& kind, const std::string& text, double x, double y, const std::string& shape = "input") {
        const std::string shaped = kind == "global_label" || kind == "hierarchical_label" ? " (shape " + shape + ")" : "";
        return "(" + kind + " \"" + text + "\"" + shaped + " (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + ")";
    }

    std::string text(const std::string& body, double y, bool excluded = false) {
        return "(text \"" + body + "\" (exclude_from_sim " + (excluded ? "yes" : "no") + ") (at 10 " + num(y) + " 0) " + effects + " " + uuid() + ")";
    }

    std::string pin(double x, const std::string& number) {
        return " (pin passive line (at " + num(x) + " 0 0) (length 1) (name \"~\" " + effects + ") (number \"" + number + "\" " + effects + "))";
    }

    /// The x of pin `k` (from 0) of a part placed at x = 10.
    double pinX(int k) { return 10 + std::vector<double>{-2.54, 2.54, 5.08, 7.62}[static_cast<std::size_t>(k)]; }

    /// `L:R` (pins 1, 2), `L:A` (1-3), `L:X4` (1-4), `L:U` (unit 1 pin 1,
    /// unit 2 pin 2), `L:D` (unit 1 pins 1, 2; unit 2 pins 3, 4; pin 5
    /// common) and `P:GND`.
    std::string library() {
        const std::string flags = " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)";
        const auto part = [&](const std::string& name, const std::string& units) {
            return " (symbol \"L:" + name + "\"" + flags + property("Reference", "U") + property("Value", name) + units + ")";
        };
        return "(lib_symbols" + part("R", "  (symbol \"R_1_1\"" + pin(-2.54, "1") + pin(2.54, "2") + ")") +
               part("A", "  (symbol \"A_1_1\"" + pin(-2.54, "1") + pin(2.54, "2") + pin(5.08, "3") + ")") +
               part("X4", "  (symbol \"X4_1_1\"" + pin(-2.54, "1") + pin(2.54, "2") + pin(5.08, "3") + pin(7.62, "4") + ")") +
               part("U", "  (symbol \"U_1_1\"" + pin(-2.54, "1") + ") (symbol \"U_2_1\"" + pin(-2.54, "2") + ")") +
               part("D", "  (symbol \"D_0_1\"" + pin(5.08, "5") + ") (symbol \"D_1_1\"" + pin(-2.54, "1") + pin(2.54, "2") + ") (symbol \"D_2_1\"" +
                             pin(-2.54, "3") + pin(2.54, "4") + ")") +
               " (symbol \"P:GND\" (power global)" + flags + property("Reference", "#PWR") + property("Value", "GND") +
               "  (symbol \"GND_1_1\" (pin power_in line (at 0 0 0) (length 0) (hide yes) (name \"GND\" " + effects + ") (number \"1\" " + effects +
               ")))))";
    }

    /// A placed symbol of `libraryId` at (10, 20·row), with `fields` beyond
    /// its reference, as unit `unit` of `reference`.
    std::string part(const std::string& libraryId, const std::string& reference, int row, int n, const std::string& fields, int unit = 1,
                     const std::string& flags = "(exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)") {
        return "(symbol (lib_id \"" + libraryId + "\") (at 10 " + num(20 * row) + " 0) (unit " + std::to_string(unit) + ") (body_style 1) " + flags +
               " (uuid \"" + symbolUuid(n) + "\")" + property("Reference", reference) + fields + " (instances (project \"p\" (path \"/" + rootUuid +
               "\" (reference \"" + reference + "\") (unit " + std::to_string(unit) + ")))))";
    }

    /// Pin `k` of the part on `row` on the net `name`: ground for GND, else a
    /// wire up to a local label.
    std::string on(int row, int k, const std::string& name) {
        const double x = pinX(k);
        const double y = 20 * row;
        if (name == "GND") {
            const std::string reference = "#PWR" + std::to_string(nextId++);
            return "(symbol (lib_id \"P:GND\") (at " + num(x) + " " + num(y) + " 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
                   " (dnp no) (uuid \"" + freshId() + "\")" + property("Reference", reference) + property("Value", "GND") +
                   " (instances (project \"p\" (path \"/" + rootUuid + "\" (reference \"" + reference + "\") (unit 1)))))";
        }
        return wire(x, y, x, y - 2.54) + label("label", name, x, y - 2.54);
    }

    kicad::Schematic schematic(const std::string& items) {
        auto parsed = kicad::Schematic::parse("(kicad_sch (version 20261015) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" +
                                              library() + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    /// A project directory of its own, for the libraries a test writes.
    struct Workspace {
        fs::path directory;
        explicit Workspace(const std::string& name, const std::string& project = "p")
        : directory(fs::absolute(fs::temp_directory_path() / ("kicad_rw_spice_test_" + name)).lexically_normal()), projectName(project) {
            fs::remove_all(directory);
            fs::create_directories(directory);
        }
        ~Workspace() { fs::remove_all(directory); }
        Workspace(const Workspace&) = delete;
        Workspace& operator=(const Workspace&) = delete;

        void write(const std::string& name, const std::string& contents) const { std::ofstream(directory / name, std::ios::binary) << contents; }
        std::string path(const std::string& name) const { return (directory / name).generic_string(); }

        kicad::Environment environment(const kicad::Schematic& root) const {
            kicad::Environment out;
            out.projectPath = directory / (projectName + ".kicad_pro");
            out.useProcessEnvironment = false;
            return out.forSchematic(root, (directory / (projectName + ".kicad_sch")).string());
        }

        std::string projectName;
    };

    kicad::netlist::Files spice(const kicad::Schematic& root, const kicad::Environment& environment, Format format = Format::Spice,
                                const std::function<void(kicad::netlist::SpiceOptions&)>& adjust = {}) {
        kicad::netlist::Options options;
        options.format = format;
        if (adjust) {
            adjust(options.spice);
        }
        auto files = root.netlistFiles(environment, options);
        REQUIRE_OK(files);
        return std::move(*files);
    }

    std::string circuit(const std::string& items, const std::function<void(kicad::netlist::SpiceOptions&)>& adjust = {}) {
        const Workspace workspace("circuit");
        const auto root = schematic(items);
        return spice(root, workspace.environment(root), Format::Spice, adjust).text;
    }

    bool mentions(const std::vector<kicad::Error>& warnings, const std::string& text) {
        return std::ranges::any_of(warnings, [&](const kicad::Error& e) { return e.message.find(text) != std::string::npos; });
    }

    /// FNV-1a, 64 bits, as the document gives it.
    std::uint64_t fnv1a(std::string_view text) {
        std::uint64_t hash = 14695981039346656037ULL;
        for (const char c : text) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    std::string base64(const std::string& bytes) {
        const std::vector<unsigned char> data(bytes.begin(), bytes.end());
        return kicad::detail::encodeBase64(data);
    }

    bool near(std::optional<double> value, double expected) { return value && std::abs(*value - expected) <= std::abs(expected) * 1e-12; }

}  // namespace

// --- the grammar of fields -------------------------------------------------------------

TEST_CASE("spice: SI numbers in SPICE notation") {
    using kicad::detail::spiceNumber;
    CHECK(spiceNumber("1M") == "1Meg");
    CHECK(spiceNumber("10K") == "10k");
    CHECK(spiceNumber("2.2u") == "2.2u");
    CHECK(spiceNumber("-3.3u") == "-3.3u");
    CHECK(spiceNumber("5") == "5");
    CHECK(spiceNumber("0.5680") == "0.5680");
    CHECK(spiceNumber("1,5") == "1.5");
    // The suffix by the exponents together.
    CHECK(spiceNumber("1e-12") == "1p");
    CHECK(spiceNumber("1e3k") == "1Meg");
    CHECK(spiceNumber("1500k") == "1500k");
    // No SPICE suffix below femto or from peta: a plain magnitude.
    CHECK(spiceNumber("1000a") == "1e-15");
    CHECK(spiceNumber("1a") == "1e-18");
    CHECK(spiceNumber("1P") == "1e+15");
    CHECK(spiceNumber("1e18") == "1e+18");
    // The numeric parameter grammar: no Meg, 4k7, unit or micro sign, and an
    // E is an exponent first.
    CHECK(!spiceNumber("1Meg"));
    CHECK(!spiceNumber("4k7"));
    CHECK(!spiceNumber("100nF"));
    CHECK(!spiceNumber("2.2µ"));
    CHECK(!spiceNumber("10 k"));
    CHECK(!spiceNumber("1E"));
    CHECK(!spiceNumber("V(out)*2"));
    CHECK(!spiceNumber("{x}"));
    CHECK(kicad::detail::spiceValue("{x*2}") == "{x*2}");
    CHECK(kicad::detail::spiceValue("2M") == "2Meg");
    CHECK(kicad::detail::spiceValue("4k7") == "4k7");
    CHECK(near(kicad::detail::siParameterValue("1,5k"), 1500));
    CHECK(!kicad::detail::siParameterValue("4k7"));

    // An expression's literals, not the digits of its names.
    using kicad::detail::spiceExpression;
    CHECK(spiceExpression("{t_start + 1M}") == "{t_start + 1Meg}");
    CHECK(spiceExpression("{t1*2.5e-3+x2}") == "{t1*2.5m+x2}");
    CHECK(spiceExpression("{1Meg + 4k7 + 1E}") == "{1Meg + 4k7 + 1E}");
    CHECK(spiceExpression("{2.5e-3*x}") == "{2.5m*x}");
    CHECK(spiceExpression("{r1 + 1mil + 2e}") == "{r1 + 1mil + 2e}");
    // A name character after a number does not stop it; a sign is not its.
    CHECK(spiceExpression("{1e3x + 1.5k_a - -1M}") == "{1kx + 1.5k_a - -1Meg}");
    CHECK(spiceExpression("{.5u*_2}") == "{0.5u*_2}");

    CHECK(near(kicad::detail::siNumberValue("4k7"), 4700));
    CHECK(near(kicad::detail::siNumberValue("1M"), 1e6));
    CHECK(near(kicad::detail::spiceNumberValue("1.5meg"), 1.5e6));
    CHECK(near(kicad::detail::spiceNumberValue("2M"), 2e-3));
    CHECK(near(kicad::detail::spiceNumberValue("10K"), 1e4));
    CHECK(near(kicad::detail::spiceNumberValue("1e-12"), 1e-12));
    CHECK(!kicad::detail::spiceNumberValue("abc"));
    // Letters after the suffix are a unit: `mil` is milli, a lone `a` nothing;
    // a micro sign is no suffix.
    CHECK(near(kicad::detail::spiceNumberValue("25mil"), 25e-3));
    CHECK(near(kicad::detail::spiceNumberValue("5a"), 5));
    CHECK(near(kicad::detail::spiceNumberValue("2megohm"), 2e6));
    CHECK(!kicad::detail::spiceNumberValue("2.2µ"));
}

TEST_CASE("spice: numbers as the fields store them, and when an override keeps a library's value") {
    using kicad::detail::siText;
    CHECK(siText(0.568) == "568m");
    CHECK(siText(2.52e-9) == "2.52n");
    CHECK(siText(1e6) == "1M");
    CHECK(siText(1.752) == "1.752");
    CHECK(siText(100) == "100");
    CHECK(siText(4700) == "4.7k");
    CHECK(siText(-3.3e-6) == "-3.3u");
    CHECK(siText(0) == "0");
    // Six significant digits; the prefix from the logarithm itself, each
    // from its own power up to the next's, atto taking -15 and exa 21 as
    // well; none beyond.
    CHECK(siText(1.23456789) == "1.23457");
    CHECK(siText(2e-15) == "2f");
    CHECK(siText(1e-15) == "1000a");
    CHECK(siText(1e-12) == "1p");
    CHECK(siText(0.001) == "1m");
    CHECK(siText(0.0009) == "900u");
    CHECK(siText(5e18) == "5E");
    CHECK(siText(1e21) == "1000E");
    CHECK(siText(3e21) == "3e+21");
    CHECK(siText(3e22) == "3e+22");

    using kicad::detail::siFromSpice;
    CHECK(siFromSpice("0.568") == "0.568");
    CHECK(siFromSpice("100") == "100");
    CHECK(siFromSpice("1meg") == "1M");
    CHECK(siFromSpice("10K") == "10k");
    CHECK(siFromSpice("2.52n") == "2.52n");
    CHECK(siFromSpice("-1.5") == "-1.5");
    // The prefix by the exponents together, not the significand's size.
    CHECK(siFromSpice("1e-12") == "1p");
    CHECK(siFromSpice("1000e-9") == "1000n");
    CHECK(siFromSpice("1e-14") == "10f");
    CHECK(siFromSpice("1e-15") == "1000a");
    CHECK(siFromSpice("1e-20") == "1e-20");
    CHECK(siFromSpice("1.23456789k") == "1.23457k");
    CHECK(siFromSpice("1,5") == "1.5");
    CHECK(siFromSpice("abc") == "abc");
    CHECK(siFromSpice("1,5M") == "1.5m");
    CHECK(siFromSpice("25mil") == "25m");
    CHECK(siFromSpice("5a") == "5");
    CHECK(siFromSpice("2.2µ") == "2.2µ");
    // Digits and dots are judged as written: with commas, no bypass, and no
    // number.
    CHECK(siFromSpice("0,1,1") == "0,1,1");
    CHECK(siFromSpice("1,50") == "1.5");
    CHECK(kicad::detail::siFromSi("0,1,1") == "0,1,1");
    CHECK(kicad::detail::spiceValue("0,1,1") == "0,1,1");

    // SI to SI: prefixes as SI reads them.
    using kicad::detail::siFromSi;
    CHECK(siFromSi("1,5M") == "1.5M");
    CHECK(siFromSi("1,5m") == "1.5m");
    CHECK(siFromSi("2,2µ") == "2,2µ");
    CHECK(siFromSi("1,5Meg") == "1,5Meg");
    CHECK(siFromSi("1,5E") == "1,5E");
    CHECK(siFromSi("1500,0k") == "1500k");
    CHECK(siFromSi("0,568") == "0.568");
    CHECK(siFromSi("{a,b}") == "{a,b}");
    CHECK(kicad::detail::siStored("1,5M") == "1.5M");
    CHECK(kicad::detail::siStored("1.50M") == "1.50M");

    using kicad::detail::keepsLibraryValue;
    CHECK(keepsLibraryValue("0.568", "0.568"));
    CHECK(keepsLibraryValue("0.568", "568m"));
    CHECK(keepsLibraryValue("1meg", "1M"));
    // Not a numeric comparison.
    CHECK(!keepsLibraryValue("0.568", "0.5680"));
    CHECK(!keepsLibraryValue("0.568", "568M"));
    CHECK(!keepsLibraryValue("1meg", "1Meg"));
    CHECK(keepsLibraryValue("1e-12", "1p"));
    // The library's spelling is not what is stored.
    CHECK(!keepsLibraryValue("1meg", "1meg"));
    // An assigned value with a comma is stored converted, as SI.
    CHECK(keepsLibraryValue("0.568", "0,568"));
    CHECK(keepsLibraryValue("1.5meg", "1,5M"));
    CHECK(!keepsLibraryValue("1.5m", "1,5M"));
}

TEST_CASE("spice: a displayed Value as an ideal magnitude, its separators normalised") {
    using kicad::detail::valueMagnitude;
    CHECK(valueMagnitude("4k7") == "4.7k");
    CHECK(valueMagnitude("100nF") == "100n");
    CHECK(valueMagnitude("3,3uF") == "3.3u");
    CHECK(valueMagnitude("1Meg") == "1Meg");
    CHECK(valueMagnitude("10 k") == "10k");
    // A single dot is decimal; a single comma and three digits thousands,
    // unless after a single zero.
    CHECK(valueMagnitude("1,000") == "1000");
    CHECK(valueMagnitude("1.000") == "1.000");
    CHECK(valueMagnitude("1.500k") == "1.500k");
    CHECK(valueMagnitude("1,500k") == "1500k");
    CHECK(valueMagnitude("0,100") == "0.100");
    // Mixed: the last is the decimal separator.
    CHECK(valueMagnitude("1.000,5") == "1000.5");
    CHECK(valueMagnitude("1,000.5") == "1000.5");
    CHECK(valueMagnitude("2,5") == "2.5");
    CHECK(!valueMagnitude("LM358"));
    CHECK(!valueMagnitude(""));
}

TEST_CASE("spice: Sim.Params assignments, quoted values and flags") {
    using kicad::detail::SimParameter;
    const auto parsed = kicad::detail::parseSimParameters("r=\"10 k\" temp = 27 off q=\"a \\\"b\\\" \\\\\" e=\"\"");
    REQUIRE_OK(parsed);
    CHECK((*parsed ==
           std::vector<SimParameter>{{"r", "10 k"}, {"temp", "27"}, {"off", "1"}, {"q", "a \"b\" \\"}, {"e", ""}}));
    const auto flags = kicad::detail::parseSimParameters("THERMAL xpart");
    REQUIRE_OK(flags);
    CHECK((*flags == std::vector<SimParameter>{{"THERMAL", "1"}, {"xpart", "1"}}));
    CHECK(!kicad::detail::parseSimParameters("=5").has_value());
    CHECK(!kicad::detail::parseSimParameters("r=").has_value());
    CHECK(!kicad::detail::parseSimParameters("bare").has_value());
    const auto empty = kicad::detail::parseSimParameters("  ");
    REQUIRE_OK(empty);
    CHECK(empty->empty());
}

TEST_CASE("spice: Sim.Pins assignments and Sim.Enable") {
    using kicad::detail::SimPinAssignment;
    const auto pins = kicad::detail::parseSimPins("1=+  2=- A1=nc+");
    REQUIRE_OK(pins);
    CHECK((*pins == std::vector<SimPinAssignment>{{"1", "+"}, {"2", "-"}, {"A1", "nc+"}}));
    CHECK(!kicad::detail::parseSimPins("1 = +").has_value());
    CHECK(!kicad::detail::parseSimPins("1").has_value());

    CHECK(!kicad::detail::simulationDisabled(""));
    CHECK(!kicad::detail::simulationDisabled("yes"));
    CHECK(kicad::detail::simulationDisabled("no"));
    CHECK(kicad::detail::simulationDisabled("False"));
    CHECK(kicad::detail::simulationDisabled("0"));
}

TEST_CASE("spice: net names as SPICE spells them") {
    using kicad::detail::spiceNetName;
    using kicad::detail::spiceText;
    CHECK(spiceText("V_{OUT}") == "VOUT");
    CHECK(spiceText("~{RESET}") == "_RESET");
    CHECK(spiceText("a(b),c d[1]<2>%") == "a_b__c_d_1__2__");
    CHECK(spiceNetName("/out") == "/out");
    CHECK(spiceNetName("/amp/V_{OUT}") == "/amp/VOUT");
    CHECK(spiceNetName("/amp/GND") == "GND");
    CHECK(spiceNetName("/amp/gnd") == "gnd");
    CHECK(spiceNetName("/amp/0") == "0");
    CHECK(spiceNetName("GND") == "GND");
    CHECK(spiceNetName("//x") == "/root/x");
    CHECK(spiceNetName("/a{slash}GND") == "/a/GND");
}

TEST_CASE("spice: directive lines, and which are analyses") {
    using kicad::detail::spiceAnalysisLine;
    using kicad::detail::spiceDirectiveLine;
    CHECK(spiceDirectiveLine(".tran 1u 1m"));
    CHECK(spiceDirectiveLine(".TRAN 1u 1m"));
    CHECK(spiceDirectiveLine(".op"));
    CHECK(spiceDirectiveLine(".param x=1"));
    CHECK(!spiceDirectiveLine(" .tran 1u 1m"));
    CHECK(!spiceDirectiveLine(".tran\t1u"));
    CHECK(!spiceDirectiveLine(".transient"));
    CHECK(!spiceDirectiveLine("tran 1u"));
    CHECK(spiceDirectiveLine("K1 L1 L2 0.9"));
    CHECK(spiceDirectiveLine("k1 l1 l2 1"));
    CHECK(!spiceDirectiveLine("K1 L1 R2 0.9"));
    CHECK(!spiceDirectiveLine("K1 L1 L2"));
    CHECK(spiceAnalysisLine(".ac dec 10 1 1Meg"));
    CHECK(spiceAnalysisLine(".OP"));
    CHECK(!spiceAnalysisLine(".param x=1"));
    CHECK(!spiceAnalysisLine(".options"));
}

TEST_CASE("spice: a model library's models, subcircuits and includes") {
    std::vector<std::string> included;
    const auto parsed = kicad::detail::parseSpiceLibrary("* a library\n"
                                                         ".model 1N4148 D(Is=2.52n Rs=0.568 ; a comment\n"
                                                         "+ N=1.752)\n"
                                                         "  .MODEL Q1 npn level=4 bf = 100 $ another\n"
                                                         ".subckt OPAMP inp inn out params: gain=100k\n"
                                                         ".model inner D\n"
                                                         ".subckt INNER a b\n"
                                                         ".ends\n"
                                                         "R1 inp out {gain}\n"
                                                         ".ends OPAMP\n"
                                                         ".subckt BUF a y vcc rload=1k\n"
                                                         ".ends\n"
                                                         ".include \"other.lib\"\n"
                                                         ".lib section\n",
                                                         [&](const std::string& path, std::vector<kicad::detail::SpiceLibraryModel>&) { included.push_back(path); });
    using kicad::detail::SimParameter;
    REQUIRE_OK(parsed);
    const auto& models = *parsed;
    REQUIRE(models.size() == 4);
    CHECK(models[0].name == "1N4148");
    CHECK(!models[0].subcircuit);
    CHECK(models[0].type == "D");
    CHECK((models[0].parameters == std::vector<SimParameter>{{"Is", "2.52n"}, {"Rs", "0.568"}, {"N", "1.752"}}));
    CHECK(models[1].type == "npn");
    CHECK((models[1].parameters == std::vector<SimParameter>{{"level", "4"}, {"bf", "100"}}));
    CHECK(models[2].name == "OPAMP");
    CHECK(models[2].subcircuit);
    CHECK((models[2].pins == std::vector<std::string>{"inp", "inn", "out"}));
    CHECK((models[2].parameters == std::vector<SimParameter>{{"gain", "100k"}}));
    CHECK((models[3].pins == std::vector<std::string>{"a", "y", "vcc"}));
    CHECK((models[3].parameters == std::vector<SimParameter>{{"rload", "1k"}}));
    CHECK((included == std::vector<std::string>{"other.lib"}));

    // Lines it does not know are passed over (a + with nothing to continue,
    // a .ends outside a subcircuit), and parentheses need not balance.
    // A section's models are the file's, its markers passed over, paired
    // or not, and `.lib FILE NAME` not followed; so is a bare `.include`.
    // An empty path after a separator is looked for.  A subcircuit's
    // models, subcircuits and includes are its own.
    included.clear();
    const auto lenient = kicad::detail::parseSpiceLibrary("+ is=1\n.ends\n.model A D(is=1 rs=2\n.lib typical\n.model B D is=3)\n.endl\n"
                                                          ".endl\n.lib other.lib fast\n.include\n.include \"\"\n.inc \n"
                                                          ".subckt S a b\n.model C D\n.subckt T a\n.ends\n.include \"x.lib\"\n.ends\n"
                                                          ".include \"my models.lib\" ; spaced\n.inc 'a b.lib\n.include plain.lib trailing\n",
                                                          [&](const std::string& path, std::vector<kicad::detail::SpiceLibraryModel>&) { included.push_back(path); });
    REQUIRE_OK(lenient);
    REQUIRE(lenient->size() == 3);
    CHECK((lenient->at(0).parameters == std::vector<SimParameter>{{"is", "1"}, {"rs", "2"}}));
    CHECK((lenient->at(1).parameters == std::vector<SimParameter>{{"is", "3"}}));
    CHECK(lenient->at(2).name == "S");
    // A quoted path is to its closing quote; an unquoted one, or one whose
    // quote never closes, the rest of the line, spaces and all.
    CHECK((included == std::vector<std::string>{"", "", "my models.lib", "'a b.lib", "plain.lib trailing"}));

    // A subcircuit with no .ends, or a model with no type, is no library:
    // the line named, no include followed though it came first.
    included.clear();
    const auto collect = [&](const std::string& path, std::vector<kicad::detail::SpiceLibraryModel>&) { included.push_back(path); };
    const auto unended = kicad::detail::parseSpiceLibrary(".include \"x.lib\"\n.model A D\n.subckt S a b\n+ c\nR1 a b 1k\n", collect);
    REQUIRE(!unended.has_value());
    CHECK(unended.error().code == kicad::ErrorCode::InvalidSyntax);
    CHECK(unended.error().message == "line 3: the .subckt S has no .ends");
    const auto untyped = kicad::detail::parseSpiceLibrary(".include \"x.lib\"\n* note\n.model A\n", collect);
    REQUIRE(!untyped.has_value());
    CHECK(untyped.error().message == "line 3: the .model A has no type");
    CHECK(!kicad::detail::parseSpiceLibrary(".model\n").has_value());
    const auto unnamed = kicad::detail::parseSpiceLibrary(".subckt\n.ends\n");
    REQUIRE(!unnamed.has_value());
    CHECK(unnamed.error().message == "line 1: .subckt names no subcircuit");
    // A malformed declaration in a subcircuit's body fails the whole.
    const auto inner = kicad::detail::parseSpiceLibrary(".subckt S a b\n.model\n.ends\n");
    REQUIRE(!inner.has_value());
    CHECK(inner.error().message == "line 2: .model names no model");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a b\n.model C\n.ends\n").error().message == "line 2: the .model C has no type");
    // (A separator, `(` too, before a type: `A (is=1)` has the type `is`.)
    CHECK(kicad::detail::parseSpiceLibrary(".model A (is=1)\n").error().message == "line 1: the .model A has 1 where a parameter's name should be");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a b\n.subckt\n.ends\n.ends\n").error().message == "line 2: .subckt names no subcircuit");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a b\n.subckt T a\n.ends\n").error().message == "line 1: the .subckt S has no .ends");
    CHECK(included.empty());

    // Headers, as the native grammar tokenizes them: no terminals; empty
    // values; a header's dangling `=` running on to the next line (so
    // taking `.ends`) unless a comment ends it, or the next line starting
    // `=`; `=` with no name a separator, in a header and a model alike
    // (but a value is no model parameter's name); `params:` only before an
    // assignment; a bare word an empty value.
    const auto header = [](std::string_view text) {
        auto parsed = kicad::detail::parseSpiceLibrary(text);
        REQUIRE_OK(parsed);
        REQUIRE(parsed->size() == 1);
        return parsed->front();
    };
    CHECK(header(".subckt S\n.ends\n").pins.empty());
    CHECK((header(".model D1 D(rload=)\n").parameters == std::vector<SimParameter>{{"rload", ""}}));
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S rload=\n.ends\n").error().message == "line 1: the .subckt S has no .ends");
    CHECK((header(".subckt S rload= ; comment\n.ends\n").parameters == std::vector<SimParameter>{{"rload", ""}}));
    CHECK((header(".subckt S a\n+ rload\n= 5\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(= 5)\n").error().message == "line 1: the .model D1 has 5 where a parameter's name should be");
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(is=1 =5)\n").error().message == "line 1: the .model D1 has 5 where a parameter's name should be");
    CHECK((header(".model D1 D(= is 5)\n").parameters == std::vector<SimParameter>{{"is", "5"}}));
    CHECK((header(".model D1 D(is=a=b)\n").parameters == std::vector<SimParameter>{{"is", "a"}, {"b", ""}}));
    CHECK((header(".model D1 D =is 1\n").parameters == std::vector<SimParameter>{{"is", "1"}}));
    CHECK((header(".model D1 D(is=1 =rs 2)\n").parameters == std::vector<SimParameter>{{"is", "1"}, {"rs", "2"}}));
    CHECK((header(".subckt S = 5\n.ends\n").pins == std::vector<std::string>{"5"}));
    const auto sectionless = header(".subckt S params:\n.ends\n");
    CHECK((sectionless.pins == std::vector<std::string>{"params:"}));
    CHECK(sectionless.parameters.empty());
    CHECK((header(".subckt S a PARAMS: g=1\n.ends\n").parameters == std::vector<SimParameter>{{"g", "1"}}));
    CHECK((header(".model D1 D(is=1 junk)\n").parameters == std::vector<SimParameter>{{"is", "1"}, {"junk", ""}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(rs= is=2)\n").error().message == "line 1: the .model D1 has 2 where a parameter's name should be");
    CHECK(header(".subckt A\n.ends B\n").name == "A");
    // White space alone separates a model's name and value; a bare last
    // word fails only with nothing after it on the line.  A `$` in a word
    // is the word's.  A header's bare word after its parameters fails.
    CHECK((header(".model D1 D(is 1e-14 rs 0.5)\n").parameters == std::vector<SimParameter>{{"is", "1e-14"}, {"rs", "0.5"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D is=1 junk\n").error().message ==
          "line 1: the .model D1 has a parameter junk with no value at the statement's end");
    CHECK((header(".model D1 D is=1 junk \n").parameters == std::vector<SimParameter>{{"is", "1"}, {"junk", ""}}));
    CHECK((header(".model D1 D is=1 junk ; note\n").parameters == std::vector<SimParameter>{{"is", "1"}, {"junk", ""}}));
    CHECK(header(".model V1 VDMOS(pchan rd=1)\n").type == "VDMOS pchan");
    // A VDMOS's polarity is its type's however separated; any other word
    // takes the next as its value, with no look ahead (and a value is no
    // parameter's name), a continuation separating as a space does.
    const auto vdmos = header(".model V1 VDMOS pchan rd 0.1\n");
    CHECK(vdmos.type == "VDMOS pchan");
    CHECK((vdmos.parameters == std::vector<SimParameter>{{"rd", "0.1"}}));
    CHECK(header(".model V1 VDMOS (nchan)\n").type == "VDMOS nchan");
    CHECK(header(".model V1 VDMOS(pchanx=1)\n").type == "VDMOS");
    for (const char* text : {".model V VDMOS,pchan $c\n", ".model V VDMOS=pchan $c\n"}) {
        const auto polarised = header(text);
        CHECK(polarised.type == "VDMOS pchan");
        CHECK(polarised.parameters.empty());
    }
    // (An `=` after it separates too, leaving the value no name.)
    CHECK(kicad::detail::parseSpiceLibrary(".model V VDMOS pchan=1\n").error().message == "line 1: the .model V has 1 where a parameter's name should be");
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(off is=1n)\n").error().message == "line 1: the .model D1 has 1n where a parameter's name should be");
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(off is 1n)\n").error().message ==
          "line 1: the .model D1 has 1n where a parameter's name should be");
    CHECK((header(".model D1 D(off)\n").parameters == std::vector<SimParameter>{{"off", ""}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D is=1 junk\n+ rs=2\n").error().message == "line 1: the .model D1 has 2 where a parameter's name should be");
    CHECK((header(".model D1 D is=1 junk\n+ 2\n").parameters == std::vector<SimParameter>{{"is", "1"}, {"junk", "2"}}));
    // A `;` in a word is a name's (a model's, a terminal's), but ends a
    // value; `//` in a word is the word's.
    const auto semicolons = header(".subckt S;1 a;comment b ;note\n.ends\n");
    CHECK(semicolons.name == "S;1");
    CHECK((semicolons.pins == std::vector<std::string>{"a;comment", "b"}));
    const auto named = header(".model D;1 D(is=1;c\n+ rs=a//b)\n");
    CHECK(named.name == "D;1");
    CHECK((named.parameters == std::vector<SimParameter>{{"is", "1"}, {"rs", "a//b"}}));
    // Parameters' names are identifiers, in a model or a header; a `$` (or
    // `//`) where a model's parameter would start comments.  A `;` ends a
    // header's value too, but not inside braces; and a VDMOS's polarity
    // needs nothing after it.
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(foo$bar=1)\n").error().message ==
          "line 1: the .model D1 has foo$bar where a parameter's name should be");
    // (Among a header's terminals a word that is no assignment is a
    // terminal; once its parameters start, it fails.)
    CHECK((header(".subckt S a r$1=1\n.ends\n").pins == std::vector<std::string>{"a", "r$1=1"}));
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a r=1 r$1=2\n.ends\n").error().message ==
          "line 1: the .subckt S has r$1 where a parameter's name should be");
    CHECK((header(".model D1 D(_x1=1,$foo=1)\n").parameters == std::vector<SimParameter>{{"_x1", "1"}}));
    CHECK(header(".model D1 D($foo=1)\n").parameters.empty());
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(is;x=1)\n").error().message ==
          "line 1: the .model D1 has a parameter is with no value at the statement's end");
    CHECK((header(".model D1 D(is ;x=1)\n").parameters == std::vector<SimParameter>{{"is", ""}}));
    CHECK((header(".model D1 D(is={a;b} rs=2)\n").parameters == std::vector<SimParameter>{{"is", "{a;b}"}, {"rs", "2"}}));
    const auto valued = header(".subckt S a;b params: r=1;c\n.ends\n");
    CHECK((valued.pins == std::vector<std::string>{"a;b"}));
    CHECK((valued.parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK((header(".subckt S a\n+ r={x;y}\n.ends\n").parameters == std::vector<SimParameter>{{"r", "{x;y}"}}));
    CHECK(header(".model V VDMOS pchan;c\n").type == "VDMOS pchan");
    // Quotes are ordinary characters in a library; a `$` may start a
    // value; a nameless `=` starts no parameters.
    CHECK((header(".model D1 D(is='a;b')\n").parameters == std::vector<SimParameter>{{"is", "'a"}}));
    CHECK((header(".subckt S a params: r=\"x;y\"\n.ends\n").parameters == std::vector<SimParameter>{{"r", "\"x"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D(is='a b')\n").error().message == "line 1: the .model D1 has b' where a parameter's name should be");
    CHECK((header(".model D1 D(is=$x rs= $y)\n").parameters == std::vector<SimParameter>{{"is", "$x"}, {"rs", "$y"}}));
    CHECK((header(".model D1 D(is=\n+ $x) $ note\n").parameters == std::vector<SimParameter>{{"is", "$x"}}));
    CHECK((header(".subckt S a params: r= $x\n.ends\n").parameters == std::vector<SimParameter>{{"r", "$x"}}));
    // A value may start with `$` or `//` after white space alone too, and
    // braces keep every comment marker, and the lines they span (whatever
    // those start with) as written.
    CHECK((header(".model D1 D(is $x off //x)\n").parameters == std::vector<SimParameter>{{"is", "$x"}, {"off", "//x"}}));
    CHECK((header(".model D1 D is=1;c\n+ rs $x\n").parameters == std::vector<SimParameter>{{"is", "1"}, {"rs", "$x"}}));
    CHECK((header(".model V1 VDMOS pchan $ note\n").parameters.empty()));
    CHECK((header(".model D1 D(is={a $b} rs={a //b})\n").parameters == std::vector<SimParameter>{{"is", "{a $b}"}, {"rs", "{a //b}"}}));
    CHECK((header(".model D1 D(is={a\n+ ;b} rs=2)\n").parameters == std::vector<SimParameter>{{"is", "{a\n+ ;b}"}, {"rs", "2"}}));
    CHECK((header(".model D1 D(is={a\n* b\n.ends} rs=2)\n").parameters == std::vector<SimParameter>{{"is", "{a\n* b\n.ends}"}, {"rs", "2"}}));
    CHECK((header(".model D1 D(is={a{b} c=1)\n").parameters == std::vector<SimParameter>{{"is", "{a{b}"}, {"c", "1"}}));
    CHECK((header(".subckt S a params: r={x\n;y} $ note\n.ends\n").parameters == std::vector<SimParameter>{{"r", "{x\n;y}"}}));
    // A value's brace with no `}` after it is an ordinary value; one with
    // a `}` anywhere after runs to it.  Only a value's brace: among
    // terminals and in names braces are ordinary.  Element lines and
    // `.param` read no braces.
    const auto unclosed = kicad::detail::parseSpiceLibrary(".model D1 D(is={a\n.model D2 D(rs=1)\n");
    REQUIRE_OK(unclosed);
    REQUIRE(unclosed->size() == 2);
    CHECK((unclosed->front().parameters == std::vector<SimParameter>{{"is", "{a"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D is={a b\n").error().message ==
          "line 1: the .model D1 has a parameter b with no value at the statement's end");
    const auto spanning = kicad::detail::parseSpiceLibrary(".model D1 D(is={a\n.model D2 D(rs=1)\n* }\n.model D3 D\n");
    REQUIRE_OK(spanning);
    REQUIRE(spanning->size() == 2);
    CHECK((spanning->front().parameters == std::vector<SimParameter>{{"is", "{a\n.model D2 D(rs=1)\n* }"}}));
    CHECK((header(".subckt S {a b} c\n.ends\n").pins == std::vector<std::string>{"{a", "b}", "c"}));
    CHECK((header(".subckt S {x}=1 a;b\n.ends\n").pins == std::vector<std::string>{"{x}=1", "a;b"}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D({x}=1)\n").error().message == "line 1: the .model D1 has {x} where a parameter's name should be");
    CHECK(header(".subckt S a\nR1 a b {x\n.param y={z\n.ends}\n").name == "S");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a\nR1 a b {x\n.ends\n.ends}\n").has_value());
    // A header's trailing white space takes a `.param` on the next line as
    // its parameters, braces and all; without it, the `.param` is the body's.
    CHECK((header(".subckt S a b \n.param x={1;2} y=2;c\n.ends\n").parameters == std::vector<SimParameter>{{"x", "{1;2}"}, {"y", "2"}}));
    const auto bodied = header(".subckt S a b\n.param x=1\n.ends\n");
    CHECK((bodied.pins == std::vector<std::string>{"a", "b"}));
    CHECK(bodied.parameters.empty());
    CHECK(header(".subckt S a b ; note \n.param x=1\n.ends\n").parameters.empty());
    CHECK(header(".subckt S a b \n .param x=1\n.ends\n").parameters.empty());
    CHECK(header(".subckt S a b \n\n.param x=1\n.ends\n").parameters.empty());
    CHECK(header(".subckt S a b \n* note\n.param x=1\n.ends\n").parameters.empty());
    CHECK((header(".subckt S a b \nb c\n.ends\n").pins == std::vector<std::string>{"a", "b"}));
    CHECK((header(".subckt S a b \r\n.PARAM x=1\r\n.ends\r\n").parameters == std::vector<SimParameter>{{"x", "1"}}));
    // A `.param` joins only a header without parameters, its own `+` lines
    // with it but no second `.param`, and the trailing white space must end
    // the header's last line.  Its keyword is a prefix: what follows must
    // be parameters, else it is the body's.
    CHECK((header(".subckt S a r=1 \n.param x=2\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK((header(".subckt S a \n.param x=1\n+ y={2\n} \n.param z=3\n.ends\n").parameters ==
           std::vector<SimParameter>{{"x", "1"}, {"y", "{2\n}"}}));
    CHECK((header(".subckt S a \n+ b\n.param x=1\n.ends\n").parameters.empty()));
    CHECK((header(".subckt S a\n+ b \n.param x=1\n.ends\n").parameters == std::vector<SimParameter>{{"x", "1"}}));
    CHECK(header(".subckt S a \n.params x=2\n.ends\n").parameters.empty());
    CHECK(header(".subckt S a \n.parameters x=2\n.ends\n").parameters.empty());
    CHECK((header(".subckt S a \n.paramx=2\n.ends\n").parameters == std::vector<SimParameter>{{"x", "2"}}));
    // An empty `.param` may take its assignment from a `+` line; with
    // none, or none first, it is the body's, the lines its braces spanned
    // read again; once one is taken, the rest must parse.
    CHECK((header(".subckt S a \n.param\n+ x=1\n.ends\n").parameters == std::vector<SimParameter>{{"x", "1"}}));
    CHECK(header(".subckt S a \n.param\n.ends\n").parameters.empty());
    CHECK(header(".subckt S a \n.param\n+ junk {a\n.ends\n}\n").parameters.empty());
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a \n.param x=2 junk\n.ends\n").error().message ==
          "line 2: the .subckt S has a bare junk among its parameters");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a \n.param x={a\n.ends\n} bare\n").error().message ==
          "line 2: the .subckt S has a bare bare among its parameters");
    const auto spanned = kicad::detail::parseSpiceLibrary(".subckt S a \n.param x={a\n.ends\n} bare=1\n.ends\n");
    REQUIRE_OK(spanned);
    CHECK((spanned->front().parameters == std::vector<SimParameter>{{"x", "{a\n.ends\n}"}, {"bare", "1"}}));
    CHECK(!kicad::detail::parseSpiceLibrary(".subckt S a \n.param x={a\n.ends\n} bare=1\n").has_value());
    // A header's dangling `=` reads on past blank lines; a `*` line then
    // `+` continues it; else whatever comes next starts the value: `;` an
    // empty one and a comment, `$`, `//` or `*` its spelling.
    CHECK((header(".subckt S a rload=\n\n  \n5\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}}));
    CHECK((header(".subckt S a rload=\n;x\n.ends\n").parameters == std::vector<SimParameter>{{"rload", ""}}));
    CHECK((header(".subckt S a rload=\n$note\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "$note"}}));
    CHECK((header(".subckt S a rload=\n//note\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "//note"}}));
    CHECK((header(".subckt S a rload=\n*note\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "*note"}}));
    CHECK((header(".subckt S a rload=\n* note\n+ 5\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a rload=\n$ note\n.ends\n").error().message ==
          "line 1: the .subckt S has a bare note among its parameters");
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a rload=\n* note\n.ends\n").error().message ==
          "line 1: the .subckt S has a bare note among its parameters");
    // After a dangling `=` a blank line stops a `+` continuing: the `+` is
    // the value.  A model's `=` reads on only through a `+` line.
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a rload=\n\n+ 5\n.ends\n").error().message ==
          "line 1: the .subckt S has a bare 5 among its parameters");
    CHECK((header(".model D1 D(is=\n5)\n").parameters == std::vector<SimParameter>{{"is", ""}}));
    CHECK((header(".model D1 D(is=\n+ 5)\n").parameters == std::vector<SimParameter>{{"is", "5"}}));
    CHECK((header(".model D1 D(is=\n\n+ 5)\n").parameters == std::vector<SimParameter>{{"is", ""}}));
    // Before an `=`, blank lines are passed over but no comment line, and
    // no `+`: a `+` line starting `=` names nothing before it.
    CHECK((header(".subckt S a rload\n\n\n= 5\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}}));
    for (const char* text : {".subckt S a rload\n\f\n= 5\n.ends\n", ".subckt S a rload\n\v\n= 5\n.ends\n"}) {
        const auto spaced = header(text);
        CHECK((spaced.pins == std::vector<std::string>{"a"}));
        CHECK((spaced.parameters == std::vector<SimParameter>{{"rload", "5"}}));
    }
    const auto commentedBefore = header(".subckt S a rload\n* note\n= 5\n.ends\n");
    CHECK((commentedBefore.pins == std::vector<std::string>{"a", "rload"}));
    CHECK(commentedBefore.parameters.empty());
    CHECK(header(".subckt S a rload\n; note\n= 5\n.ends\n").parameters.empty());
    const auto plusBefore = header(".subckt S a rload\n+ = 5\n.ends\n");
    CHECK((plusBefore.pins == std::vector<std::string>{"a", "rload", "5"}));
    CHECK(plusBefore.parameters.empty());
    CHECK((header(".subckt S a rload\n+ =5 r=1\n.ends\n").pins == std::vector<std::string>{"a", "rload", "5"}));
    // (A comment ending the line keeps the line ending from the white space,
    // so a `+` after it continues before the `=`, the `=` straight after the
    // `+`; a comment line does not.)
    for (const char* text : {".subckt S a rload ; note\n+ = 5\n.ends\n", ".subckt S a rload ; note\n+\t= 5\n.ends\n"}) {
        const auto spaced = header(text);
        CHECK((spaced.pins == std::vector<std::string>{"a", "rload", "5"}));
        CHECK(spaced.parameters.empty());
    }
    for (const char* text : {".subckt S a rload ; note\n+= 5\n.ends\n", ".subckt S a rload $ note\r\n  += 5\r\n.ends\r\n"}) {
        const auto joined = header(text);
        CHECK((joined.pins == std::vector<std::string>{"a"}));
        CHECK((joined.parameters == std::vector<SimParameter>{{"rload", "5"}}));
    }
    const auto commentLineBefore = header(".subckt S a rload\n; note\n+ = 5\n.ends\n");
    CHECK((commentLineBefore.pins == std::vector<std::string>{"a", "rload"}));
    CHECK(commentLineBefore.parameters.empty());
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a r=1 g\n+ = 5\n.ends\n").error().message ==
          "line 1: the .subckt S has a bare g among its parameters");
    CHECK((header(".subckt S a rload =\n+ 5\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}}));
    // The same in a `.param` a header takes; and the line an `=` starts
    // reads as the header's, braces and `+` lines too.
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a \n.param r=1 g\n+ = 5\n.ends\n").error().message ==
          "line 2: the .subckt S has a bare g among its parameters");
    CHECK((header(".subckt S a \n.param r=1 g\n= 5\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}, {"g", "5"}}));
    CHECK((header(".subckt S a rload\n\n={a;b}\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "{a;b}"}}));
    CHECK((header(".subckt S a rload\n= 5\n+ r2=1\n.ends\n").parameters == std::vector<SimParameter>{{"rload", "5"}, {"r2", "1"}}));
    // A comment ending the header stops an `=` line joining it, as does a
    // header of its name alone; a `+` line it continues.  A model's name
    // and `=` need a `+` line between them.
    CHECK((header(".subckt S a rload ; note\n= 5\n.ends\n").pins == std::vector<std::string>{"a", "rload"}));
    CHECK(header(".subckt S\n= 5\n.ends\n").pins.empty());
    CHECK(header(".subckt S \n= 5\n.ends\n").pins.empty());
    CHECK((header(".subckt S\n+ = 5\n.ends\n").pins == std::vector<std::string>{"5"}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D is\n= 5\n").error().message ==
          "line 1: the .model D1 has a parameter is with no value at the statement's end");
    CHECK((header(".model D1 D is \n= 5\n").parameters == std::vector<SimParameter>{{"is", ""}}));
    CHECK((header(".model D1 D is\n+ = 5\n").parameters == std::vector<SimParameter>{{"is", "5"}}));
    // Nor does an assignment complete before it; a `+` line then fails.
    // A header of its name alone takes a `.param`.  A dangling `=`'s value
    // is no `=`: a line of `=` alone leaves it empty.
    CHECK((header(".subckt S a r=1 \n= 5\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK((header(".subckt S a r = 1\n= 5\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK(!kicad::detail::parseSpiceLibrary(".subckt S a r=1\n+ = 5\n.ends\n").has_value());
    const auto nameOnly = header(".subckt S \n.param x=1\n.ends\n");
    CHECK(nameOnly.pins.empty());
    CHECK((nameOnly.parameters == std::vector<SimParameter>{{"x", "1"}}));
    CHECK(header(".subckt S\n.param x=1\n.ends\n").parameters.empty());
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a r=\n= 5\n.ends\n").error().message ==
          "line 1: the .subckt S has a bare 5 among its parameters");
    CHECK((header(".subckt S a r=\n=\n.ends\n").parameters == std::vector<SimParameter>{{"r", ""}}));
    // A nameless `=` marks no value: `= a` then `= 5` is `a=5`, and a `$`
    // or `//` after it comments.
    const auto separatorFirst = header(".subckt S = a\n= 5\n.ends\n");
    CHECK(separatorFirst.pins.empty());
    CHECK((separatorFirst.parameters == std::vector<SimParameter>{{"a", "5"}}));
    CHECK(header(".subckt S = $x b\n.ends\n").pins.empty());
    CHECK(header(".subckt S = //x b\n.ends\n").pins.empty());
    // Space and tab are a header's trailing white space, before LF, CR LF
    // or CR CR LF.  A form feed, vertical tab or lone CR among a header's
    // terminals fails, `.param` or not; in a model's value it is the
    // value's.  A comma is a terminal's.
    CHECK((header(".subckt S a\t\r\r\n.param x=1\r\r\n.ends\r\r\n").parameters == std::vector<SimParameter>{{"x", "1"}}));
    const std::string among = "line 1: a .subckt header has a form feed, vertical tab or carriage return among its terminals";
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a\f\n.param x=1\n.ends\n").error().message == among);
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a\v\n.ends\n").error().message == among);
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a\fb\n.ends\n").error().message == among);
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a\r.ends\n").error().message == among);
    CHECK((header(".subckt S a,\n.param x=1\n.ends\n").pins == std::vector<std::string>{"a,"}));
    CHECK((header(".model D1 D(is=1\f)\n").parameters == std::vector<SimParameter>{{"is", "1\f"}}));
    CHECK((header(".model D1 D(is=1\r").parameters == std::vector<SimParameter>{{"is", "1\r"}}));
    CHECK(!kicad::detail::parseSpiceLibrary(".model D1 D(is=1)\r").has_value());
    // A byte-order mark hides the first keyword.
    const auto marked = kicad::detail::parseSpiceLibrary("\xEF\xBB\xBF.model D1 D\n.model D2 D\n");
    REQUIRE_OK(marked);
    REQUIRE(marked->size() == 1);
    CHECK(marked->front().name == "D2");
    // `.model` and `.subckt` by prefix, then a separator, else failing;
    // keywords in any case, indented; `.end` stops nothing.
    CHECK(kicad::detail::parseSpiceLibrary(".modelx D1 D\n").error().message == "line 1: no directive .modelx");
    CHECK(kicad::detail::parseSpiceLibrary(".subcktx S a\n.ends\n").error().message == "line 1: no directive .subcktx");
    CHECK(!kicad::detail::parseSpiceLibrary(".subckt\vS a\n.ends\n").has_value());
    const auto parenthesised = header(".model(D1 D)\n");
    CHECK(parenthesised.name == "D1");
    CHECK(parenthesised.type == "D");
    CHECK((header("  \t.MoDeL D1 D(IS=1)\n").parameters == std::vector<SimParameter>{{"IS", "1"}}));
    CHECK((header(" .SubCkt S a\n\t.ENDS\n").pins == std::vector<std::string>{"a"}));
    CHECK(kicad::detail::parseSpiceLibrary(".model D1 D\n.end\n.model D2 D\n")->size() == 2);
    // A type runs to a separator; a name, type or polarity may be on a `+`
    // line.
    const auto dashed = header(".model D1 D-1(is=1)\n");
    CHECK(dashed.type == "D-1");
    CHECK((dashed.parameters == std::vector<SimParameter>{{"is", "1"}}));
    CHECK(header(".model\n+ D1 D\n").name == "D1");
    CHECK(header(".model D1\n+ D(is=1)\n").type == "D");
    const auto continuedPolarity = header(".model V VDMOS\n+ pchan rd=1\n");
    CHECK(continuedPolarity.type == "VDMOS pchan");
    CHECK((continuedPolarity.parameters == std::vector<SimParameter>{{"rd", "1"}}));
    // Any separator between a model's name and type; `$`, `//` and `;` a
    // type's; a form feed a name's or type's, but between parameters no
    // name.  A subcircuit's name ends at a separator, its terminals at
    // white space; a form feed, vertical tab or lone CR beside a header's
    // `=` is white space, after a value's start the value's.
    for (const char* text : {".model D1(D)\n", ".model D1,D\n", ".model D1=D\n"}) {
        const auto model = header(text);
        CHECK(model.name == "D1");
        CHECK(model.type == "D");
    }
    CHECK(header(".model D1 D$x\n").type == "D$x");
    CHECK(header(".model D1 D//x\n").type == "D//x");
    CHECK(header(".model D1 D;c\n").type == "D;c");
    // (A name or type is no place for a comment: `$`, `//` or `;` may start one.)
    CHECK(header(".model $x D\n").name == "$x");
    CHECK(header(".model //x D\n").name == "//x");
    CHECK(header(".model D1 $x\n").type == "$x");
    const auto commentNamed = header(".subckt ;x a\n.ends\n");
    CHECK(commentNamed.name == ";x");
    CHECK((commentNamed.pins == std::vector<std::string>{"a"}));
    CHECK(header(".model D\f1 D\fx\n").name == "D\f1");
    CHECK(header(".model D\f1 D\fx\n").type == "D\fx");
    CHECK(!kicad::detail::parseSpiceLibrary(".model D1 D(is=1 \f rs=2)\n").has_value());
    const auto parenthesisedHeader = header(".subckt(S a)\n.ends\n");
    CHECK(parenthesisedHeader.name == "S");
    CHECK((parenthesisedHeader.pins == std::vector<std::string>{"a)"}));
    for (const char* text : {".subckt S(a b)\n.ends\n", ".subckt S (a b)\n.ends\n"}) {
        const auto openedHeader = header(text);
        CHECK(openedHeader.name == "S");
        CHECK((openedHeader.pins == std::vector<std::string>{"a", "b)"}));
    }
    CHECK(header(".subckt S\f1 a\n.ends\n").name == "S\f1");
    // Separators and spaces before a subcircuit's name are passed over; an
    // `=` after it separates; a `)` ends a parameter's value.
    const auto spacedHeader = header(".subckt (S a)\n.ends\n");
    CHECK(spacedHeader.name == "S");
    CHECK((spacedHeader.pins == std::vector<std::string>{"a)"}));
    CHECK(header(".subckt ( S a\n.ends\n").name == "S");
    const auto equalledHeader = header(".subckt S=1 a\n.ends\n");
    CHECK(equalledHeader.name == "S");
    CHECK((equalledHeader.pins == std::vector<std::string>{"1", "a"}));
    const auto closedHeader = header(".subckt S(r=1)\n.ends\n");
    CHECK(closedHeader.pins.empty());
    CHECK((closedHeader.parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK((header(".subckt S a r= 2) g={(1)}\n.ends\n").parameters == std::vector<SimParameter>{{"r", "2"}, {"g", "{(1)}"}}));
    // A comma or either parenthesis ends a value too, in a `.param` the
    // header takes as well; an unbraced call fails.
    CHECK((header(".subckt S(r=1,g=2)\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}, {"g", "2"}}));
    CHECK((header(".subckt S a r= 1,g=2\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}, {"g", "2"}}));
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a r=f(1)\n.ends\n").error().message == "line 1: the .subckt S has a bare 1) among its parameters");
    CHECK((header(".subckt S a r={f(1)}\n.ends\n").parameters == std::vector<SimParameter>{{"r", "{f(1)}"}}));
    CHECK((header(".subckt S a \n.param r=1)\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
    CHECK((header(".subckt S a \n.param r=1,g=2\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}, {"g", "2"}}));
    // The model's whitespace rule is its own: a form feed before `=` fails,
    // after it is the value's.
    CHECK(!kicad::detail::parseSpiceLibrary(".model D1 D(is\f=1)\n").has_value());
    CHECK((header(".model D1 D(is=\f1)\n").parameters == std::vector<SimParameter>{{"is", "\f1"}}));
    for (const char* loose : {"\f", "\v", "\r"}) {
        const std::string l(loose);
        CHECK((header(".subckt S a r" + l + "=1\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
        CHECK((header(".subckt S a r=" + l + "1\n.ends\n").parameters == std::vector<SimParameter>{{"r", "1"}}));
        // (A CR before LF ends the line.)
        CHECK((header(".subckt S a r=1" + l + " \n.ends\n").parameters == std::vector<SimParameter>{{"r", "1" + l}}));
        CHECK((header(".subckt S a r=1" + l + "\n.ends\n").parameters == std::vector<SimParameter>{{"r", l == "\r" ? "1" : "1" + l}}));
    }
    // A nameless `=` ending a header awaits nothing; one a terminal names
    // takes the next line; and `{x}=1` is a terminal, no `=` line its.
    CHECK(header(".subckt S =\n5\n.ends\n").pins.empty());
    CHECK((header(".subckt S a =\n5\n.ends\n").parameters == std::vector<SimParameter>{{"a", "5"}}));
    CHECK((header(".subckt S {x}=1\n= 5\n.ends\n").pins == std::vector<std::string>{"{x}=1"}));
    // A `*` within a word is the word's, and starts no parameter's name.
    CHECK((header(".model D1 D(is=1*x)\n").parameters == std::vector<SimParameter>{{"is", "1*x"}}));
    CHECK((header(".subckt S a *b\n.ends\n").pins == std::vector<std::string>{"a", "*b"}));
    CHECK(!kicad::detail::parseSpiceLibrary(".model D1 D(is=1 *x)\n").has_value());
    CHECK((header(".subckt S a\n   * note\n+ b\n.ends\n").pins == std::vector<std::string>{"a", "b"}));
    // A line of a `;`, `$` or `//` comment ends a statement too, indented
    // or not.
    CHECK((header(".subckt S a\n; note\n+ b\n.ends\n").pins == std::vector<std::string>{"a"}));
    CHECK((header(".subckt S a\n  $ note\n+ b\n.ends\n").pins == std::vector<std::string>{"a"}));
    CHECK((header(".model D1 D(is=1\n// note\n+ rs=2)\n").parameters == std::vector<SimParameter>{{"is", "1"}}));
    // A blank line, white space alone too, ends a statement: a `+` after
    // it is passed over.
    CHECK((header(".subckt S a\n\n+ b\n.ends\n").pins == std::vector<std::string>{"a"}));
    CHECK((header(".model D1 D(is=1\n  \t\n+ rs=2)\n").parameters == std::vector<SimParameter>{{"is", "1"}}));
    // A comment line may come between a header and its continuation, and
    // `.ends` with any suffix, in any case, ends a subcircuit.
    CHECK((header(".subckt S a\n* note\n+ b\n.ENDSXYZ\n").pins == std::vector<std::string>{"a", "b"}));
    // A value's brace closes at any `}` after it, a comment's too; one in
    // a value's middle is an ordinary character.
    CHECK((header(".model D1 D(is={a\n* b}\n+ rs=2)\n").parameters == std::vector<SimParameter>{{"is", "{a\n* b}"}, {"rs", "2"}}));
    CHECK((header(".model D1 D(is=1{a;b} rs=2)\n").parameters == std::vector<SimParameter>{{"is", "1{a"}}));
    // Quotes are a name's characters: `"a b"` two terminals.
    CHECK((header(".subckt S \"a b\"\n.ends\n").pins == std::vector<std::string>{"\"a", "b\""}));
    CHECK(header(".model \"D1\" D\n").name == "\"D1\"");
    CHECK(!kicad::detail::parseSpiceLibrary(".model \"D 1\" D\n").has_value());
    const auto separated = header(".subckt S = 5 a;b r=1;c\n.ends\n");
    CHECK((separated.pins == std::vector<std::string>{"5", "a;b"}));
    CHECK((separated.parameters == std::vector<SimParameter>{{"r", "1"}}));
    const auto dollars = header(".model X$1 D(is=1$c rs=2 $ a comment\n");
    CHECK(dollars.name == "X$1");
    CHECK((dollars.parameters == std::vector<SimParameter>{{"is", "1$c"}, {"rs", "2"}}));
    CHECK((header(".subckt S a$2 b\n.ends\n").pins == std::vector<std::string>{"a$2", "b"}));
    CHECK(kicad::detail::parseSpiceLibrary(".subckt S a r=1 b\n.ends\n").error().message == "line 1: the .subckt S has a bare b among its parameters");
    CHECK(!kicad::detail::parseSpiceLibrary(".subckt S a\n.subckt T a r=1 b\n.ends\n.ends\n").has_value());

    // Includes: `.inc` and any suffix; comments from `;`, `$` or `//`
    // without a space; a quoted path with a comment character in it, or
    // closed on a later line (those lines its own); and anything after a
    // closing quote, which is then no include at all.
    included.clear();
    const auto includes = kicad::detail::parseSpiceLibrary(".INCLUDE \"a.lib\" extra\n.incxyz b.lib\n.include c.lib;note\n.include d.lib$note\n"
                                                           ".include e.lib//note\n.include \"f;g.lib\"\n.include \"h\n.model X D\n.lib\"\n.model Y D\n"
                                                           ".include \"i.lib\n.include \"j.lib\"\n.include ${KIPRJMOD}/models.lib\n"
                                                           ".include k\n  + l.lib ; note\n",
                                                           collect);
    REQUIRE_OK(includes);
    REQUIRE(includes->size() == 1);
    CHECK(includes->front().name == "Y");
    // An unquoted path ends at a `$` anywhere, and keeps a continuation's
    // newline and `+`.
    CHECK((included == std::vector<std::string>{"b.lib", "c.lib", "d.lib", "e.lib", "f;g.lib", "h\n.model X D\n.lib", "j.lib", "", "k\n  + l.lib "}));
    // Only a `+` line straight after continues an unquoted path, past a
    // comment too, which is then the path's; one after a `*` line continues
    // the statement, so the include has more than its path and is none.  A
    // form feed is no separator: it and the quotes after it are the path's.
    included.clear();
    REQUIRE_OK(kicad::detail::parseSpiceLibrary(".include a\n* c\n+ b\n.include e.lib ; c\n+ f\n.include g.lib $c\r\n  + h//i\r\n"
                                                ".include \f\"a.lib\"\n",
                                                collect));
    CHECK((included == std::vector<std::string>{"e.lib ; c\n+ f", "g.lib $c\r\n  + h", "\f\"a.lib\""}));
    // A continuation separates `.include` from its path, and a quoted path
    // takes one with nothing on it.
    included.clear();
    REQUIRE_OK(kicad::detail::parseSpiceLibrary(".include\n+ a.lib\n.include \"b.lib\"\n+\n", collect));
    CHECK((included == std::vector<std::string>{"a.lib", "b.lib"}));
}

TEST_CASE("spice: libraries found beside the project, in SPICE_LIB_DIR and beside the including library") {
    const Workspace workspace("libraries");
    fs::create_directories(workspace.directory / "shared" / "nested");
    workspace.write("shared/models.lib", ".include \"nested/inner.lib\"\n.model OUTER D\n");
    workspace.write("shared/nested/inner.lib", ".model INNER D(is=1n)\n.include \"../models.lib\"\n");
    workspace.write("local.lib", ".model LOCAL D\n");

    kicad::Environment environment;
    environment.projectPath = workspace.directory / "p.kicad_pro";
    environment.useProcessEnvironment = false;
    environment.environmentVariables["SPICE_LIB_DIR"] = workspace.path("shared");
    kicad::detail::SpiceLibraries libraries(environment);

    const auto local = libraries.resolve("local.lib");
    REQUIRE_OK(local);
    CHECK(local->generic_string() == workspace.path("local.lib"));
    const auto byVariable = libraries.resolve("${KIPRJMOD}/local.lib");
    REQUIRE_OK(byVariable);
    CHECK(byVariable->generic_string() == workspace.path("local.lib"));
    const auto shared = libraries.resolve("models.lib");
    REQUIRE_OK(shared);
    CHECK(shared->generic_string() == workspace.path("shared/models.lib"));
    const auto missing = libraries.resolve("absent.lib");
    REQUIRE(!missing.has_value());
    CHECK(missing.error().code == kicad::ErrorCode::IoError);

    // The nested library is found beside its includer; the cycle back is
    // a problem, read once.
    const auto& library = libraries.library(*shared);
    REQUIRE_OK(library);
    REQUIRE(library->models.size() == 2);
    CHECK(library->models[0].name == "INNER");
    CHECK(library->models[1].name == "OUTER");
    CHECK(library->find("inner") == &library->models[0]);
    CHECK(library->find("absent") == nullptr);
    REQUIRE(library->problems.size() == 1);
    CHECK(library->problems[0].message.find("includes itself") != std::string::npos);
    CHECK(library->problems[0].message.starts_with(workspace.path("shared/nested/inner.lib") + ": "));

    // A file included twice, not in a cycle, is read twice; a name is the
    // first definition matching it in any case.
    workspace.write("diamond.lib", ".include \"left.lib\"\n.include \"right.lib\"\n");
    workspace.write("left.lib", ".include \"common.lib\"\n.model lower D(is=1)\n");
    workspace.write("right.lib", ".include \"common.lib\"\n.model LOWER D(is=2)\n");
    workspace.write("common.lib", ".model COMMON D\n");
    const auto diamond = libraries.resolve("diamond.lib");
    REQUIRE_OK(diamond);
    const auto& both = libraries.library(*diamond);
    REQUIRE_OK(both);
    REQUIRE(both->models.size() == 4);
    CHECK(both->models[2].name == "COMMON");
    CHECK(both->problems.empty());
    CHECK(both->find("LOWER") == &both->models[1]);

    // A nested library that does not parse adds nothing and is a problem;
    // one at the root fails.
    workspace.write("outer.lib", ".model BEFORE D\n.include \"bad.lib\"\n.model AFTER D\n");
    workspace.write("bad.lib", ".model GOOD D\n.model BAD\n");
    const auto outer = libraries.resolve("outer.lib");
    REQUIRE_OK(outer);
    const auto& partial = libraries.library(*outer);
    REQUIRE_OK(partial);
    REQUIRE(partial->models.size() == 2);
    CHECK(partial->find("GOOD") == nullptr);
    REQUIRE(partial->problems.size() == 1);
    CHECK(partial->problems[0].code == kicad::ErrorCode::InvalidSyntax);
    CHECK(partial->problems[0].message == workspace.path("bad.lib") + ": line 2: the .model BAD has no type");
    CHECK(libraries.problems().size() == 2);
    const auto bad = libraries.resolve("bad.lib");
    REQUIRE_OK(bad);
    const auto& failed = libraries.library(*bad);
    REQUIRE(!failed.has_value());
    CHECK(failed.error().message == workspace.path("bad.lib") + ": line 2: the .model BAD has no type");

    // An empty include path is looked for, and is not found.
    workspace.write("empty.lib", ".include \"\"\n.model E D\n");
    const auto empty = libraries.resolve("empty.lib");
    REQUIRE_OK(empty);
    const auto& emptyIncluded = libraries.library(*empty);
    REQUIRE_OK(emptyIncluded);
    CHECK(emptyIncluded->models.size() == 1);
    REQUIRE(emptyIncluded->problems.size() == 1);
    CHECK(emptyIncluded->problems[0].message == workspace.path("empty.lib") + ": the SPICE library path is empty");

    // An unquoted path's trailing space (before a comment) is looked for
    // as it is, as KiCad does: no such file.
    workspace.write("commented.lib", ".include common.lib ; the shared models\n");
    const auto commented = libraries.resolve("commented.lib");
    REQUIRE_OK(commented);
    const auto& commentedIncluded = libraries.library(*commented);
    REQUIRE_OK(commentedIncluded);
    CHECK(commentedIncluded->models.empty());
    REQUIRE(commentedIncluded->problems.size() == 1);
    CHECK(commentedIncluded->problems[0].message == workspace.path("commented.lib") + ": the SPICE library common.lib  cannot be found");

    // A library asked for without reporting keeps its problems to itself.
    kicad::detail::SpiceLibraries quiet(environment);
    REQUIRE_OK(quiet.library(*outer, false));
    CHECK(quiet.problems().empty());
    REQUIRE_OK(quiet.library(*outer));
    CHECK(quiet.problems().size() == 1);
}

// --- circuits ----------------------------------------------------------------------------

TEST_CASE("spice: a circuit of inferred sources and passives, a built-in diode model and a directive") {
    const std::string items = part("L:R", "V1", 1, 1, property("Value", "DC 5")) + on(1, 0, "supply") + on(1, 1, "GND") +
                              part("L:R", "R1", 2, 2, property("Value", "1k")) + on(2, 0, "supply") + on(2, 1, "out") +
                              part("L:R", "D1", 3, 3, property("Value", "D") + property("Sim.Device", "D") + property("Sim.Pins", "1=K 2=A") +
                                                          property("Sim.Params", "is=1e-12")) +
                              on(3, 0, "GND") + on(3, 1, "out") + text(".tran 1u 1m", 100);
    CHECK(circuit(items) ==
          ".title KiCad schematic\n"
          ".model __D1 D\n"
          "+           is=1p\n"
          ".tran 1u 1m\n"
          "V1 /supply GND DC 5\n"
          "R1 /supply /out 1k\n"
          "D1 /out GND __D1\n"
          ".end\n");
}

TEST_CASE("spice: inference, behavioral passives and sources, and what is not simulated") {
    const std::string items =
        part("L:R", "C1", 1, 1, property("Value", "100nF")) + on(1, 0, "a") + on(1, 1, "GND") +
        // Not a magnitude: a behavioral resistor.
        part("L:R", "R1", 2, 2, property("Value", "{2*rbase}")) + on(2, 0, "a") + on(2, 1, "b") +
        // An ideal resistor knows only r: tc1 makes it raw SPICE, named by its reference.
        part("L:R", "R2", 3, 3, property("Value", "4k7") + property("Sim.Device", "R") + property("Sim.Params", "r=4k7 tc1=0.001")) + on(3, 0, "a") +
        on(3, 1, "b") +
        part("L:R", "R7", 10, 10, property("Value", "4k7") + property("Sim.Device", "R") + property("Sim.Params", "tc1=0.001")) + on(10, 0, "a") +
        on(10, 1, "b") +
        part("L:R", "B1", 4, 4, property("Value", "") + property("Sim.Device", "V") + property("Sim.Type", "=") + property("Sim.Params", "v=\\\"V(a)*2\\\"")) +
        on(4, 0, "b") + on(4, 1, "GND") +
        part("L:R", "I1", 5, 5, property("Value", "AC 1m")) + on(5, 0, "a") + on(5, 1, "GND") +
        // A source's Value that is no number is kept as it is.
        part("L:R", "V8", 11, 11, property("Value", "DC {vdd}")) + on(11, 0, "a") + on(11, 1, "GND") +
        // Disabled, excluded from simulation, and an empty ideal value.
        part("L:R", "R3", 6, 6, property("Value", "1k") + property("Sim.Enable", "0")) + on(6, 0, "a") + on(6, 1, "b") +
        part("L:R", "R4", 7, 7, property("Value", "1k"), 1, "(exclude_from_sim yes) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)") +
        on(7, 0, "a") + on(7, 1, "b") +
        part("L:R", "R5", 8, 8, property("Value", "") + property("Sim.Device", "R") + property("Sim.Params", "")) + on(8, 0, "a") + on(8, 1, "b") +
        // DNP alone does not exclude it.
        part("L:R", "R6", 9, 9, property("Value", "1M"), 1, "(exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp yes)") +
        on(9, 0, "a") + on(9, 1, "b") +
        // Not inferred, Value read in the strict grammar: 4k7 is raw SPICE, a
        // comma a dot, a bare device letter no value (and no line).
        part("L:R", "R12", 12, 12, property("Value", "4k7") + property("Sim.Device", "R") + property("Sim.Type", "=")) + on(12, 0, "a") + on(12, 1, "b") +
        part("L:R", "R13", 13, 13, property("Value", " 2,5k ") + property("Sim.Device", "R") + property("Sim.Type", "=")) + on(13, 0, "a") +
        on(13, 1, "b") +
        part("L:R", "R14", 14, 14, property("Value", "C") + property("Sim.Device", "R") + property("Sim.Type", "=")) + on(14, 0, "a") + on(14, 1, "b");
    CHECK(circuit(items) ==
          ".title KiCad schematic\n"
          "C1 /a GND 100n\n"
          "R1 /a /b {2*rbase}\n"
          "R2 /a /b r=4k7 tc1=0.001\n"
          "B1 /b GND V=V(a)*2\n"
          // Setting ac fills the dc before it.
          "I1 /a GND DC 0 AC 1m\n"
          "R6 /a /b 1Meg\n"
          "R7 /a /b tc1=0.001\n"
          "V8 /a GND DC {vdd}\n"
          "R12 /a /b 4k7\n"
          "R13 /a /b 2.5k\n"
          ".end\n");
}

TEST_CASE("spice: missing and optional terminals, unconnected pins and element names") {
    const auto transistor = [](const std::string& library, const std::string& reference, int n, const std::string& subtype, const std::string& more) {
        return part(library, reference, n, n, property("Value", "") + property("Sim.Device", "NPN") + property("Sim.Type", subtype) + more);
    };
    const std::string items =
        // A terminal mapped to a pin the symbol lacks: a net of its own.
        part("L:R", "R1", 1, 1, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "1=+ 9=-")) + on(1, 0, "a") + on(1, 1, "b") +
        // A pin on no net at all keeps its automatic name.
        part("L:R", "R2", 2, 2, property("Value", "2k")) + on(2, 0, "a") +
        // A transistor whose reference lacks the prefix.
        transistor("L:A", "U3", 3, "GUMMELPOON", property("Sim.Pins", "1=C 2=B 3=E") + property("Sim.Params", "bf=200 area=2")) + on(3, 0, "a") +
        on(3, 1, "b") + on(3, 2, "GND") +
        // Optional terminals left out for want of pins; required ones missing.
        transistor("L:A", "Q4", 4, "VBIC", "") + on(4, 0, "a") + on(4, 1, "b") + on(4, 2, "GND") +
        transistor("L:A", "Q5", 5, "HICUML2", "") + on(5, 0, "a") + on(5, 1, "b") + on(5, 2, "GND") +
        // An optional terminal named with its brackets.
        transistor("L:X4", "Q6", 6, "GUMMELPOON", property("Sim.Pins", "1=C 2=B 3=E 4=<S>")) + on(6, 0, "a") + on(6, 1, "b") + on(6, 2, "GND") +
        on(6, 3, "GND") +
        // The default mapping stands where the explicit one is silent: the
        // optional terminal four pins make keeps pin 4.
        part("L:X4", "M7", 7, 7, property("Value", "") + property("Sim.Device", "NMOS") + property("Sim.Type", "VDMOS") + property("Sim.Pins", "1=D 2=G 3=S")) +
        on(7, 0, "a") + on(7, 1, "b") + on(7, 2, "GND") + on(7, 3, "c") +
        // An ordinal past the terminals made: raw SPICE, its map ordinal.
        part("L:R", "R8", 8, 8, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "1=1 2=3")) + on(8, 0, "a") + on(8, 1, "b") +
        // A single unit's pin may be given to two terminals.
        part("L:R", "R9", 9, 9, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "1=+ 1=-")) + on(9, 0, "a") + on(9, 1, "b") +
        // Raw SPICE's ordinals are leading integers; others are passed over.
        part("L:R", "R10", 10, 10, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "1=2x 2=x 2=0")) + on(10, 0, "a") +
        on(10, 1, "b");
    const auto out = circuit(items);
    CHECK(out.find("R1 /a NC-R1-0 1k\n") != std::string::npos);
    // (Its pin, named ~, is in the name.)
    CHECK(out.find("R2 /a unconnected-_R2-_-Pad2_ 2k\n") != std::string::npos);
    CHECK(out.find(".model __U3 NPN\n+           bf=200\n") != std::string::npos);
    CHECK(out.find("QU3 /a /b GND __U3 area=2\n") != std::string::npos);
    CHECK(out.find(".model __Q4 NPN level=4\n") != std::string::npos);
    CHECK(out.find("Q4 /a /b GND __Q4\n") != std::string::npos);
    CHECK(out.find(".model __Q5 NPN level=8\n") != std::string::npos);
    CHECK(out.find("Q5 /a /b GND NC-Q5-0 NC-Q5-1 __Q5\n") != std::string::npos);
    CHECK(out.find("Q6 /a /b GND GND __Q6\n") != std::string::npos);
    CHECK(out.find("M7 /a /b GND /c __M7\n") != std::string::npos);
    CHECK(out.find("R8 /a NC-R8-0 /b 1k\n") != std::string::npos);
    CHECK(out.find("R9 /a /a 1k\n") != std::string::npos);
    CHECK(out.find("R10 NC-R10-0 /a 1k\n") != std::string::npos);

    // No limit on a raw ordinal but what an integer holds.
    const auto large = circuit(part("L:R", "R1", 1, 1, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "1=+ 2=20001")) +
                               on(1, 0, "a") + on(1, 1, "b"));
    CHECK(large.find("R1 NC-R1-0 NC-R1-1 ") != std::string::npos);
    CHECK(large.find(" NC-R1-19999 /b 1k\n") != std::string::npos);
    const auto huge = schematic(part("L:R", "R1", 1, 1, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Pins", "2=99999999999999999999999")) +
                                on(1, 0, "a") + on(1, 1, "b"));
    const Workspace workspace("ordinals");
    kicad::netlist::Options options;
    options.format = Format::Spice;
    const auto refused = huge.netlistFiles(workspace.environment(huge), options);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().message.find("R1: Sim.Pins: the terminal ordinal 99999999999999999999999 is too large") != std::string::npos);
}

TEST_CASE("spice: semiconductor parameters as ngspice declares them") {
    const Workspace workspace("semiconductors");
    workspace.write("diodes.lib", ".model DX D(Is=1n CJO=4p M=0.5)\n");
    const auto semiconductor = [](const std::string& library, const std::string& reference, int n, const std::string& device, const std::string& subtype,
                                  const std::string& params) {
        return part(library, reference, n, n, property("Value", "") + property("Sim.Device", device) + property("Sim.Type", subtype) +
                                                 property("Sim.Params", params));
    };
    const std::string items =
        // Model parameters in the catalogue's order, an alias under its own
        // name; a flag bare.
        semiconductor("L:A", "Q1", 1, "NPN", "GUMMELPOON", "va=50 bf=200 off area=2 IS=1f") + on(1, 0, "a") + on(1, 1, "b") + on(1, 2, "GND") +
        // A name both tables have is the instance's; the model's takes an
        // underscore, or an alias.  A diode's level is a parameter.
        part("L:R", "D2", 2, 2, property("Value", "") + property("Sim.Device", "D") + property("Sim.Pins", "1=K 2=A") +
                                    property("Sim.Params", "m=2 mj=0.3 area=3 level=3 d=1")) +
        on(2, 0, "GND") + on(2, 1, "a") +
        // A polarity the model knows is accepted, whatever the subtype's.
        semiconductor("L:X4", "M3", 3, "NMOS", "BSIM1", "xpart pmos=1") + on(3, 0, "a") + on(3, 1, "b") + on(3, 2, "GND") + on(3, 3, "GND") +
        // Names outside the vocabulary, a bipolar's level among them: raw SPICE.
        semiconductor("L:A", "Q4", 4, "NPN", "GUMMELPOON", "bf=100 bogus=1") + on(4, 0, "a") + on(4, 1, "b") + on(4, 2, "GND") +
        semiconductor("L:A", "Q5", 5, "NPN", "GUMMELPOON", "level=2") + on(5, 0, "a") + on(5, 1, "b") + on(5, 2, "GND") +
        // A library's card read as the catalogue's parameters (`M` the
        // model's m_), an assigned alias kept under its own name.
        part("L:R", "D6", 6, 6, property("Value", "") + property("Sim.Library", "diodes.lib") + property("Sim.Name", "DX") + property("Sim.Pins", "1=K 2=A") +
                                    property("Sim.Params", "cj0=5p mj=0.4 m=2")) +
        on(6, 0, "GND") + on(6, 1, "a");
    const auto root = schematic(items);
    CHECK(spice(root, workspace.environment(root)).text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("diodes.lib") + "\"\n"
          ".model __Q1 NPN\n"
          "+           is=1f\n"
          "+           bf=200\n"
          "+           va=50\n"
          ".model __D2 D\n"
          "+           level=3\n"
          "+           mj=0.3\n"
          // A polarity flag set as any parameter is.
          "+           d=1\n"
          ".model __M3 NMOS level=4\n"
          "+           xpart\n"
          "+           pmos=1\n"
          ".model D6.DX D\n"
          "+           is=1n\n"
          "+           cjo=4p\n"
          "+           cj0=5p\n"
          "+           m=0.5\n"
          "+           mj=0.4\n"
          "Q1 /a /b GND __Q1 off area=2\n"
          "D2 /a GND __D2 area=3 m=2\n"
          "M3 /a /b GND GND __M3\n"
          "Q4 /a /b GND bf=100 bogus=1\n"
          "Q5 /a /b GND level=2\n"
          "D6 /a GND D6.DX m=2\n"
          ".end\n");

    // A library model's assignments are its type's too.
    const auto unknown = schematic(part("L:R", "D1", 1, 1, property("Value", "") + property("Sim.Library", "diodes.lib") + property("Sim.Name", "DX") +
                                                               property("Sim.Params", "bogus=1")) +
                                   on(1, 0, "GND") + on(1, 1, "a"));
    kicad::netlist::Options options;
    options.format = Format::Spice;
    const auto refused = unknown.netlistFiles(workspace.environment(unknown), options);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().message.find("D1: a D model has no parameter bogus") != std::string::npos);
}

TEST_CASE("spice: independent source functions") {
    const auto source = [](const std::string& reference, int n, const std::string& type, const std::string& params) {
        return part("L:R", reference, n, n, property("Value", "") + property("Sim.Device", reference.substr(0, 1)) + property("Sim.Type", type) +
                                               property("Sim.Params", params)) +
               on(n, 0, "a") + on(n, 1, "GND");
    };
    const auto out = circuit(source("V1", 1, "PULSE", "v1=0 v2=5 td=1u tr=1n tf=1n tw=10u") +                 //
                             source("V2", 2, "SIN", "dc=1 ampl=2 f=1k ac=1 ph=90") +                            //
                             source("V3", 3, "PWL", "pwl=\\\"0 0 1u 5 {t1} {2 * v}\\\"") +                    //
                             source("I4", 4, "EXP", "i1=0 i2=1m td1=1u") +                                     //
                             source("V5", 5, "WHITENOISE", "rms=1m dt=1n") +                                   //
                             source("V6", 6, "RANDGAUSSIAN", "ts=1u td=0") +                                   //
                             source("V7", 7, "DC", "dc=3.3 portnum=1 z0=50") +                                 //
                             source("V8", 8, "PULSE", "v1=0 v2=1 per=2u") +                                    //
                             source("V9", 9, "EXP", "v1=0 td1=1u") +                                           //
                             source("V10", 10, "PULSE", "") +                                                  //
                             source("V11", 11, "SIN", "") +                                                    //
                             source("V12", 12, "SIN", "ampl=\\\"\\\" f=1k") +                                   //
                             source("V13", 13, "PINKNOISE", "slope=2") +                                       //
                             source("V14", 14, "PULSE", "v1=0 v2=1 per=2u td=\\\"\\\"") +                     //
                             source("V15", 15, "RANDUNIFORM", "range=2") +                                     //
                             source("V16", 16, "PWL", "pwl=\\\"0 0 1m 1,5 {t_start + 1M} 2\\\"") +            //
                             source("V17", 17, "PULSE", "ac=1") +                                              //
                             source("V18", 18, "SIN", "ph=90") +                                               //
                             source("I19", 19, "DC", "dc=1 z0=50"));
    CHECK(out.find("V1 /a GND PULSE( 0 5 1u 1n 1n 10u 0 1 )\n") != std::string::npos);
    // SIN's dc is both the DC magnitude and its offset.  Setting ac fills
    // the arguments before it.
    CHECK(out.find("V2 /a GND DC 1 SIN( 1 2 1k 0 0 0 ) AC 1 90\n") != std::string::npos);
    // Every function's arguments spaced alike.
    CHECK(out.find("V3 /a GND PWL( 0 0 1u 5 {t1} {2 * v} )\n") != std::string::npos);
    CHECK(out.find("I4 /a GND EXP( 0 1m 1u )\n") != std::string::npos);
    CHECK(out.find("V5 /a GND TRNOISE( 1m 1n 0 0 0 0 0 )\n") != std::string::npos);
    CHECK(out.find("V6 /a GND TRRANDOM( 2 1u 0 1 0 )\n") != std::string::npos);
    CHECK(out.find("V7 /a GND DC 3.3 AC 0 0 portnum 1 z0 50\n") != std::string::npos);
    // Setting an argument fills the empty ones before it with its default,
    // if a number, else 0 (per's is the stop time).
    CHECK(out.find("V8 /a GND PULSE( 0 1 0 0 0 0 2u )\n") != std::string::npos);
    CHECK(out.find("V9 /a GND EXP( 0 0 1u )\n") != std::string::npos);
    CHECK(out.find("V10 /a GND PULSE( 0 1 )\n") != std::string::npos);
    // An empty function is still written.  SIN's dc is filled too.
    CHECK(out.find("V11 /a GND SIN( )\n") != std::string::npos);
    CHECK(out.find("V12 /a GND DC 0 SIN( 0 0 1k )\n") != std::string::npos);
    // Pink noise is stored rms, slope, dt: its slope fills rms with the
    // setter's default, 1; dt, still empty, the function writes 0.
    CHECK(out.find("V13 /a GND TRNOISE( 0 0 2 1 0 0 0 )\n") != std::string::npos);
    // An empty value clears only its own argument, which is then left out.
    CHECK(out.find("V14 /a GND PULSE( 0 1 0 0 0 2u )\n") != std::string::npos);
    // The default filled in is the argument's being set: range's 1.
    CHECK(out.find("V15 /a GND TRRANDOM( 1 1 1 2 0 )\n") != std::string::npos);
    // The fill spans the whole list, the AC clause after the function: a
    // pulse's count among it.
    CHECK(out.find("V17 /a GND PULSE( 0 0 0 0 0 0 0 0 ) AC 1\n") != std::string::npos);
    CHECK(out.find("V18 /a GND DC 0 SIN( 0 0 0 0 0 0 ) AC 0 90\n") != std::string::npos);
    // A current source has no port: z0 is unknown, and the model raw.
    CHECK(out.find("I19 /a GND dc=1 z0=50\n") != std::string::npos);
    // A point's comma is a dot; an expression's numbers in SPICE notation.
    CHECK(out.find("V16 /a GND PWL( 0 0 1m 1.5 {t_start + 1Meg} 2 )\n") != std::string::npos);
}

TEST_CASE("spice: switches, lines, couplings, dependent sources and potentiometers") {
    const std::string items =
        part("L:X4", "S1", 1, 1, property("Value", "") + property("Sim.Device", "SW") + property("Sim.Type", "V") +
                                     property("Sim.Pins", "1=no+ 2=no- 3=ctrl+ 4=ctrl-") + property("Sim.Params", "thr=2.5 ron=1 roff=1M ic=on")) +
        on(1, 0, "a") + on(1, 1, "GND") + on(1, 2, "c") + on(1, 3, "GND") +
        part("L:X4", "W2", 2, 2, property("Value", "") + property("Sim.Device", "SW") + property("Sim.Type", "I") +
                                     property("Sim.Pins", "1=no+ 2=no- 3=ctrl+ 4=ctrl-") + property("Sim.Params", "thr=1m his=0.1m ic=1")) +
        on(2, 0, "a") + on(2, 1, "GND") + on(2, 2, "c") + on(2, 3, "GND") +
        part("L:X4", "T3", 3, 3, property("Value", "") + property("Sim.Device", "TLINE") + property("Sim.Pins", "1=1+ 2=1- 3=2+ 4=2-") +
                                     property("Sim.Params", "z0=50 td=1n")) +
        on(3, 0, "a") + on(3, 1, "GND") + on(3, 2, "c") + on(3, 3, "GND") +
        part("L:R", "K4", 4, 4, property("Value", "") + property("Sim.Device", "K") + property("Sim.Params", "l1=L1 l2=L2 k=0.9")) +
        part("L:X4", "E5", 5, 5, property("Value", "") + property("Sim.Device", "E") + property("Sim.Pins", "1=+ 2=- 3=C+ 4=C-") +
                                     property("Sim.Params", "gain=10")) +
        on(5, 0, "c") + on(5, 1, "GND") + on(5, 2, "a") + on(5, 3, "GND") +
        part("L:R", "H6", 6, 6, property("Value", "") + property("Sim.Device", "H") + property("Sim.Params", "control=V1")) + on(6, 0, "c") +
        on(6, 1, "GND") +
        part("L:A", "RV7", 7, 7, property("Value", "") + property("Sim.Device", "R") + property("Sim.Type", "POT") +
                                     property("Sim.Pins", "1=r0 2=wiper 3=r1") + property("Sim.Params", "r=10k pos=0.25")) +
        on(7, 0, "a") + on(7, 1, "c") + on(7, 2, "GND") +
        part("L:X4", "T8", 8, 8, property("Value", "") + property("Sim.Device", "TLINE") + property("Sim.Type", "RLGC") +
                                     property("Sim.Pins", "1=1+ 2=1- 3=2+ 4=2-") + property("Sim.Params", "c=1p r=0.1 len=2")) +
        on(8, 0, "a") + on(8, 1, "GND") + on(8, 2, "c") + on(8, 3, "GND") +
        // No td, and a z0 that is no number: an empty LTRA, still called.
        part("L:X4", "T9", 9, 9, property("Value", "") + property("Sim.Device", "TLINE") + property("Sim.Params", "z0=50")) + on(9, 0, "a") +
        on(9, 1, "GND") + on(9, 2, "c") + on(9, 3, "GND") +
        part("L:X4", "T10", 10, 10, property("Value", "") + property("Sim.Device", "TLINE") + property("Sim.Params", "z0={z} td=1n")) + on(10, 0, "a") +
        on(10, 1, "GND") + on(10, 2, "c") + on(10, 3, "GND") +
        // A zero impedance divided by all the same.
        part("L:X4", "T11", 11, 11, property("Value", "") + property("Sim.Device", "TLINE") + property("Sim.Params", "z0=0 td=1n")) + on(11, 0, "a") +
        on(11, 1, "GND") + on(11, 2, "c") + on(11, 3, "GND");
    CHECK(circuit(items) ==
          ".title KiCad schematic\n"
          ".model __S1 SW\n"
          "+           vt=2.5\n"
          "+           ron=1\n"
          "+           roff=1Meg\n"
          ".model __W2 CSW\n"
          "+           it=1m\n"
          "+           ih=0.1m\n"
          ".model __T3 LTRA\n"
          // Plain numbers, no suffix.
          "+           r=0\n"
          "+           l=5e-08\n"
          "+           g=0\n"
          "+           c=2e-11\n"
          "+           len=1\n"
          ".model __RV7 potentiometer\n"
          "+           r=10k\n"
          "+           position=0.25\n"
          ".model __T8 LTRA\n"
          "+           len=2\n"
          "+           r=0.1\n"
          "+           c=1p\n"
          ".model __T9 LTRA()\n"
          ".model __T10 LTRA()\n"
          ".model __T11 LTRA\n"
          "+           r=0\n"
          "+           l=0\n"
          "+           g=0\n"
          "+           c=inf\n"
          "+           len=1\n"
          "S1 /a GND /c GND __S1 on\n"
          // Between the first two pins by number, not the control terminals.
          "V__W2 /a GND 0\n"
          "W2 /a GND V__W2 __W2 1\n"
          "OT3 /a GND /c GND __T3\n"
          "K4 L1 L2 0.9\n"
          "E5 /c GND /a GND 10\n"
          "H6 /c GND V1 1.0\n"
          "ARV7 /a /c GND __RV7\n"
          "OT8 /a GND /c GND __T8\n"
          "OT9 /a GND /c GND __T9\n"
          "OT10 /a GND /c GND __T10\n"
          "OT11 /a GND /c GND __T11\n"
          ".end\n");
}

TEST_CASE("spice: directives, analyses and the save options") {
    const std::string items = part("L:R", "R1", 1, 1, property("Value", "1k")) + on(1, 0, "a") + on(1, 1, "GND") +
                              part("L:R", "C2", 2, 2, property("Value", "1u")) + on(2, 0, "a") + on(2, 1, "GND") +  //
                              // Disabled: probed, but not written.
                              part("L:R", "R3", 3, 3, property("Value", "1k") + property("Sim.Enable", "no")) + on(3, 0, "a") + on(3, 1, "GND") +
                              text(".TRAN 1u 1m", 100) +                                                            //
                              text("* setup\\n.param rbase=1k\\n.op", 110) +                                        //
                              text(".options\\tgmin=1e-12", 120) +                                                  //
                              text("a note", 130) +                                                                 //
                              text(".ac dec 10 1 1Meg", 140, true) +                                                //
                              text("K1 L1 L2 1", 150) +                                                             //
                              // Tested from its very first character: a blank line first keeps it.
                              text("\\n.op", 160);
    CHECK(circuit(items) ==
          ".title KiCad schematic\n"
          ".TRAN 1u 1m\n"
          "* setup\n.param rbase=1k\n.op\n"
          "K1 L1 L2 1\n"
          "\n.op\n"
          "R1 /a GND 1k\n"
          "C2 /a GND 1u\n"
          ".end\n");
    const auto saved = circuit(items, [](kicad::netlist::SpiceOptions& options) {
        options.simulationCommands = false;
        options.saveAllVoltages = true;
        options.saveAllCurrents = true;
        options.saveAllDissipations = true;
    });
    CHECK(saved ==
          ".title KiCad schematic\n"
          ".save all\n"
          ".probe alli\n"
          ".probe p(R1)\n"
          ".probe p(C2)\n"
          ".probe p(R3)\n"
          "* setup\n.param rbase=1k\n.op\n"
          "K1 L1 L2 1\n"
          "\n.op\n"
          "R1 /a GND 1k\n"
          "C2 /a GND 1u\n"
          ".end\n");
    // Nothing to simulate: no directives.
    CHECK(circuit(text(".tran 1u 1m", 100)) == ".title KiCad schematic\n.end\n");
}

TEST_CASE("spice: library models, derived models and subcircuits") {
    const Workspace workspace("library");
    workspace.write("models.lib",
                    ".model 1N4148 D(Is=2.52n Rs=0.568 N=1.752)\n"
                    ".model __D5 D\n"
                    ".model RMOD R(rsh=10)\n"
                    ".model M49 NMOS level=49\n"
                    ".model M2 NMOS level=2.0 vto=1\n"
                    ".subckt OPAMP inp inn out params: gain=100k\n"
                    "E1 out 0 inp inn {gain}\n"
                    ".ends\n");
    const auto diode = [](const std::string& reference, int n, const std::string& params) {
        return part("L:R", reference, n, n, property("Value", "1N4148") + property("Sim.Library", "models.lib") + property("Sim.Name", "1N4148") +
                                               property("Sim.Pins", "1=K 2=A") + property("Sim.Params", params)) +
               on(n, 0, "GND") + on(n, 1, "a");
    };
    const auto builtIn = [](const std::string& reference, int n) {
        return part("L:R", reference, n, n, property("Value", "") + property("Sim.Device", "D") + property("Sim.Pins", "1=K 2=A")) + on(n, 0, "GND") +
               on(n, 1, "a");
    };
    const std::string items =
        diode("D1", 1, "") + diode("D2", 2, "rs=1") + diode("D3", 3, "rs=568m") + diode("D4", 4, "area=2") +
        // A generated name the library also defines: only generated names are avoided.
        builtIn("D5", 5) +
        part("L:R", "D6", 6, 6, property("Value", "") + property("Sim.Library", "${KIPRJMOD}/models.lib") + property("Sim.Name", "__D5") +
                                    property("Sim.Pins", "1=K 2=A")) +
        on(6, 0, "GND") + on(6, 1, "a") +
        part("L:A", "U7", 7, 7, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "OPAMP") +
                                    property("Sim.Pins", "1=inp 2=inn 3=out") + property("Sim.Params", "gain=10,5k")) +
        on(7, 0, "a") + on(7, 1, "GND") + on(7, 2, "b") +
        // The same number spelled otherwise derives a model.
        diode("D8", 8, "rs=0.5680") +
        // Duplicate references generate colliding names.
        builtIn("D9", 9) + builtIn("D9", 10) +
        // Library models of a type or level with no built-in element: the
        // reference, the terminals Sim.Pins names in its order, the model,
        // as the library has it.
        part("L:R", "R10", 11, 11, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "RMOD") +
                                       property("Sim.Pins", "2=b 1=a")) +
        on(11, 0, "a") + on(11, 1, "GND") +
        part("L:R", "R11", 12, 12, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "RMOD")) + on(12, 0, "a") +
        on(12, 1, "GND") +
        // Found apart from case; named as Sim.Name spells it.
        part("L:R", "U12", 13, 13, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "m49") +
                                       property("Sim.Pins", "1=d 2=s")) +
        on(13, 0, "a") + on(13, 1, "GND") +
        // A level as text before its first dot.
        part("L:X4", "M13", 14, 14, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "M2")) + on(14, 0, "a") +
        on(14, 1, "b") + on(14, 2, "GND") + on(14, 3, "GND") +
        part("L:R", "D14", 15, 15, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "1n4148") +
                                       property("Sim.Pins", "1=K 2=A") + property("Sim.Params", "rs=2")) +
        on(15, 0, "GND") + on(15, 1, "a");
    const auto root = schematic(items);
    const auto files = spice(root, workspace.environment(root));
    CHECK(files.text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("models.lib") + "\"\n"
          ".model D2.1N4148 D\n"
          "+           is=2.52n\n"
          "+           rs=1\n"
          "+           n=1.752\n"
          ".model __D5 D\n"
          ".model D8.1N4148 D\n"
          "+           is=2.52n\n"
          "+           rs=0.5680\n"
          "+           n=1.752\n"
          ".model __D9 D\n"
          ".model __D9#1 D\n"
          ".model D14.1n4148 D\n"
          "+           is=2.52n\n"
          "+           rs=2\n"
          "+           n=1.752\n"
          "D1 /a GND 1N4148\n"
          "D2 /a GND D2.1N4148\n"
          "D3 /a GND 1N4148\n"
          "D4 /a GND 1N4148 area=2\n"
          "D5 /a GND __D5\n"
          "D6 /a GND __D5\n"
          "XU7 /a GND /b OPAMP gain=10.5k\n"
          "D8 /a GND D8.1N4148\n"
          "D9 /a GND __D9\n"
          "D9 /a GND __D9#1\n"
          "R10 GND /a RMOD\n"
          "R11 RMOD\n"
          "U12 /a GND m49\n"
          "M13 /a /b GND GND M2\n"
          "D14 /a GND D14.1n4148\n"
          ".end\n");
    // Without adjusting, the path is written as the field gives it; a
    // subcircuit call is probed.
    const auto asWritten = spice(root, workspace.environment(root), Format::Spice, [](kicad::netlist::SpiceOptions& options) {
        options.adjustIncludePaths = false;
        options.saveAllDissipations = true;
    });
    CHECK(asWritten.text.find(".include \"models.lib\"\n") != std::string::npos);
    CHECK(asWritten.text.find(".probe p(XU7)\n") != std::string::npos);
    CHECK(asWritten.text.find(".probe p(R10)\n") != std::string::npos);
    CHECK(asWritten.text.find(".probe p(U12)\n") != std::string::npos);
    CHECK(asWritten.text.find(".probe p(R11)\n") == std::string::npos);
}

TEST_CASE("spice: library cards: their types, levels and versions, and what they may assign") {
    const Workspace workspace("cards");
    workspace.write("cards.lib",
                    // A diode whatever its level; the level no parameter.
                    ".model DL3 D(level=3 is=1n)\n"
                    // Levels as text before the first dot: 01 is none, 1.0 is 1.
                    ".model QL01 NPN(level=01 bf=100)\n"
                    ".model QL1 NPN(level=1.0 bf=100)\n"
                    // Versions exactly: BSIM3 has none; level 73 needs one.
                    ".model MV NMOS(level=8 version=3.3.0)\n"
                    ".model MHV NMOS(level=73 version=2.2.0)\n"
                    ".model MHVX NMOS(level=73)\n"
                    // An assignment the type does not know: a fallback, D's terminals kept.
                    ".model DBAD D(is=1n bogus=2)\n"
                    // Passed over unless known (isw is an alias of jsw; its 1f
                    // stored as 1000a, atto taking -15, so written 1e-15).
                    ".model DIGN D(is=1n mfg=acme perim=1 isw=1f)\n"
                    // A switch's card is never read: a fallback of its type.
                    ".model SWX SW(vt=1 vh=0.5 ron=1)\n"
                    // Only the lowercase selectors select, their values as
                    // written: LEVEL=8 leaves the default, level='1' is none.
                    ".model QUP NPN(LEVEL=8 bf=100)\n"
                    ".model QQ NPN(level='1')\n"
                    // A VDMOS's polarity is its type's first word; elsewhere a
                    // polarity is unknown, as is a superfluous flag.
                    ".model MP VDMOS(pchan vto=-2)\n"
                    ".model MPX VDMOS(vto=-2 pchan)\n"
                    ".model QF NPN(bf=10 npn)\n"
                    // A type selects by its beginning, apart from case.
                    ".model DPRE Diode(is=1n)\n"
                    ".model QPRE npnx(bf=10)\n"
                    // A potentiometer's spelling selects nothing.
                    ".model PPOT potentiometer(r=1k)\n");
    const auto model = [](const std::string& symbol, const std::string& reference, int n, const std::string& name, const std::string& pins,
                          const std::string& params) {
        return part(symbol, reference, n, n, property("Value", "") + property("Sim.Library", "cards.lib") + property("Sim.Name", name) +
                                                 (pins.empty() ? std::string() : property("Sim.Pins", pins)) + property("Sim.Params", params));
    };
    const auto four = [](int n) { return on(n, 0, "a") + on(n, 1, "b") + on(n, 2, "GND") + on(n, 3, "GND"); };
    const auto three = [](int n) { return on(n, 0, "a") + on(n, 1, "b") + on(n, 2, "GND"); };
    const std::string items =
        model("L:R", "D1", 1, "DL3", "1=K 2=A", "is=2n") + on(1, 0, "GND") + on(1, 1, "a") +
        model("L:A", "Q2", 2, "QL01", "1=C 2=B 3=E", "") + three(2) +
        model("L:A", "Q3", 3, "QL1", "", "") + three(3) +
        model("L:X4", "M4", 4, "MV", "1=d 2=g 3=s 4=b", "") + four(4) +
        // An assigned version is a parameter, whatever the declaration's.
        model("L:X4", "M5", 5, "MHV", "", "version=2.2.1") + four(5) +
        // Without a type, no terminals but those mapped.
        model("L:X4", "M6", 6, "MHVX", "", "") + four(6) +
        // A fallback of a built-in type has its terminals, mapped as its
        // type's would be, by default or explicitly.
        model("L:R", "D7", 7, "DBAD", "", "") + on(7, 0, "GND") + on(7, 1, "a") +
        model("L:R", "D8", 8, "DBAD", "1=K 2=A", "") + on(8, 0, "GND") + on(8, 1, "a") +
        model("L:R", "D9", 9, "DIGN", "1=K 2=A", "is=2n") + on(9, 0, "GND") + on(9, 1, "a") +
        // The generic element: the type's terminals in their order.
        model("L:X4", "S10", 10, "SWX", "1=no+ 2=no- 3=ctrl+ 4=ctrl-", "") + on(10, 0, "a") + on(10, 1, "b") + on(10, 2, "c") + on(10, 3, "GND") +
        model("L:A", "Q11", 11, "QUP", "", "bf=50") + three(11) +
        model("L:A", "Q12", 12, "QQ", "", "") + three(12) +
        model("L:X4", "M13", 13, "MP", "", "kp=1") + four(13) +
        model("L:X4", "M14", 14, "MPX", "", "") + four(14) +
        model("L:A", "Q15", 15, "QF", "", "") + three(15) +
        // A mapped name the type lacks is added; the others keep their
        // default pins, one the symbol lacks a missing-terminal net.
        model("L:R", "D16", 16, "DBAD", "9=K 2=X", "") + on(16, 0, "GND") + on(16, 1, "a") +
        // An optional terminal the library's pins reach is made, with its
        // default pin; one they do not reach is added by name.
        model("L:X4", "M17", 17, "MPX", "1=D 2=G 3=S", "") + on(17, 0, "a") + on(17, 1, "b") + on(17, 2, "GND") + on(17, 3, "c") +
        model("L:A", "M18", 18, "MPX", "1=D 2=G 3=<TCASE>", "") + three(18) +
        // An ordinal may name a terminal added before it.
        model("L:R", "D19", 19, "DBAD", "1=X 9=3", "") + on(19, 0, "GND") + on(19, 1, "a") +
        // A single unit's pin may be assigned twice.
        model("L:R", "D20", 20, "DBAD", "1=A 2=K 2=X", "") + on(20, 0, "GND") + on(20, 1, "a") +
        model("L:R", "D21", 21, "DPRE", "1=K 2=A", "is=2n") + on(21, 0, "GND") + on(21, 1, "a") +
        model("L:A", "Q22", 22, "QPRE", "", "bf=50") + three(22) +
        model("L:A", "RV23", 23, "PPOT", "", "") + three(23);
    const auto root = schematic(items);
    CHECK(spice(root, workspace.environment(root)).text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("cards.lib") + "\"\n"
          ".model D1.DL3 D\n"
          "+           is=2n\n"
          ".model M5.MHV NMOS level=73 version=2.2.0\n"
          "+           version=2.2.1\n"
          ".model D9.DIGN D\n"
          "+           is=2n\n"
          "+           jsw=1e-15\n"
          ".model Q11.QUP NPN\n"
          "+           bf=50\n"
          ".model M13.MP VDMOS PCHAN\n"
          "+           vto=-2\n"
          "+           kp=1\n"
          ".model D21.DPRE D\n"
          "+           is=2n\n"
          ".model Q22.QPRE NPN\n"
          "+           bf=50\n"
          "D1 /a GND D1.DL3\n"
          "Q2 /a /b GND QL01\n"
          "Q3 /a /b GND QL1\n"
          "M4 /a /b GND GND MV\n"
          "M5 /a /b GND GND M5.MHV\n"
          "M6 MHVX\n"
          "D7 GND /a DBAD\n"
          "D8 /a GND DBAD\n"
          "D9 /a GND D9.DIGN\n"
          "S10 /c GND /a /b SWX\n"
          "Q11 /a /b GND Q11.QUP\n"
          "Q12 QQ\n"
          "M13 /a /b GND GND M13.MP\n"
          "M14 /a /b GND GND MPX\n"
          "Q15 /a /b GND QF\n"
          "D16 GND NC-D16-0 /a DBAD\n"
          "M17 /a /b GND /c MPX\n"
          "M18 /a /b GND GND MPX\n"
          "D19 GND /a NC-D19-0 DBAD\n"
          "D20 GND /a /a DBAD\n"
          "D21 /a GND D21.DPRE\n"
          "Q22 /a /b GND Q22.QPRE\n"
          "RV23 PPOT\n"
          ".end\n");

    // A fallback of a built-in type knows no parameter either; an empty
    // assignment is none.
    const auto refusal = [&](const std::string& name, const std::string& params) {
        const auto document = schematic(model("L:R", "D1", 1, name, "1=K 2=A", params) + on(1, 0, "GND") + on(1, 1, "a"));
        kicad::netlist::Options options;
        options.format = Format::Spice;
        const auto files = document.netlistFiles(workspace.environment(document), options);
        return files.has_value() ? std::string() : files.error().message;
    };
    CHECK(refusal("DBAD", "is=2n").find("D1: the fallback model DBAD has no parameter is") != std::string::npos);
    CHECK(refusal("DBAD", "is=\\\"\\\"").empty());
    CHECK(refusal("SWX", "thr=2").find("D1: the fallback model SWX has no parameter thr") != std::string::npos);
    // An override the type does not know is an error, not raw SPICE.
    CHECK(refusal("DL3", "bogus=1").find("D1: a D model has no parameter bogus") != std::string::npos);
}

TEST_CASE("spice: model problems fail the export, its partial netlist written") {
    const Workspace workspace("problems");
    workspace.write("models.lib", ".model RMOD R(rsh=10)\n");
    const std::string items =
        part("L:R", "D1", 1, 1, property("Value", "") + property("Sim.Library", "absent.lib") + property("Sim.Name", "X")) + on(1, 0, "a") +
        on(1, 1, "GND") +
        part("L:R", "Q2", 2, 2, property("Value", "") + property("Sim.Device", "NPN") + property("Sim.Type", "NOSUCH")) + on(2, 0, "a") + on(2, 1, "GND") +
        part("L:R", "R3", 3, 3, property("Value", "1k") + property("Sim.Pins", "1=+ 2")) + on(3, 0, "a") + on(3, 1, "GND") +
        part("L:R", "R4", 4, 4, property("Value", "2k")) + on(4, 0, "a") + on(4, 1, "GND") +
        // No implicit subtype.
        part("L:R", "Q5", 5, 5, property("Value", "") + property("Sim.Device", "NPN")) + on(5, 0, "a") + on(5, 1, "GND") +
        // Raw fallback passes over model pins that are not ordinals: the
        // symbol's pins, in order (not an error).
        part("L:R", "R6", 6, 6, property("Value", "") + property("Sim.Device", "R") + property("Sim.Params", "r=1k bogus=2") + property("Sim.Pins", "1=+ 2=-")) +
        on(6, 0, "a") + on(6, 1, "GND") +
        // Tokens are case-sensitive: an unknown family with no subtype is no model.
        part("L:R", "U7", 7, 7, property("Value", "") + property("Sim.Device", "npn")) + on(7, 0, "a") + on(7, 1, "GND") +
        // A disabled component's model is still made, its problems errors.
        part("L:R", "D8", 8, 8, property("Value", "") + property("Sim.Library", "absent.lib") + property("Sim.Name", "X") + property("Sim.Enable", "0")) +
        on(8, 0, "a") + on(8, 1, "GND") +
        // A fallback model knows no parameter, not even its library's.
        part("L:R", "R9", 9, 9, property("Value", "") + property("Sim.Library", "models.lib") + property("Sim.Name", "RMOD") + property("Sim.Params", "rsh=20")) +
        on(9, 0, "a") + on(9, 1, "GND");
    const auto root = schematic(items);
    const auto environment = workspace.environment(root);
    kicad::netlist::Options options;
    options.format = Format::Spice;
    const auto files = root.netlistFiles(environment, options);
    REQUIRE(!files.has_value());
    CHECK(files.error().code == kicad::ErrorCode::InvalidValue);
    const std::string& message = files.error().message;
    for (const char* reference : {"D1: ", "Q2: ", "R3: ", "Q5: ", "D8: ", "R9: "}) {
        CHECK(message.find(reference) != std::string::npos);
    }
    CHECK(message.find("U7") == std::string::npos);
    CHECK(message.find("R6") == std::string::npos);
    CHECK(message.find("R9: the fallback model RMOD has no parameter rsh") != std::string::npos);
    const fs::path out = workspace.directory / "out.cir";
    const auto exported = root.exportNetlist(out, environment, options);
    REQUIRE(!exported.has_value());
    CHECK(exported.error().message == message);
    std::ifstream in(out, std::ios::binary);
    const std::string written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(written ==
          ".title KiCad schematic\n"
          "R4 /a GND 2k\n"
          "R6 /a GND r=1k bogus=2\n"
          ".end\n");
}

TEST_CASE("spice: a library's missing include fails the export, once, its other models used") {
    const Workspace workspace("broken");
    workspace.write("broken.lib", ".include \"nowhere.lib\"\n.model GOOD D(is=1n)\n");
    workspace.write("extra.lib", "* nothing\n");
    const std::string items =
        part("L:R", "D1", 1, 1, property("Value", "") + property("Sim.Library", "broken.lib") + property("Sim.Name", "GOOD")) + on(1, 0, "a") +
        on(1, 1, "GND") +
        // Legacy: the problem makes it raw SPICE of the name, its parameters
        // dropped and its pins' names passed over (the symbol's, in order);
        // its lookup's problem is forgotten, D1's reported.
        part("L:R", "D2", 2, 2, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "GOOD rs=2") +
                                    property("Spice_Lib_File", "broken.lib")) +
        on(2, 0, "GND") + on(2, 1, "a") +
        // Raw libraries are one include for each way they are written,
        // sorted so, apart from the library models' (broken.lib twice).
        part("L:R", "U3", 3, 3, property("Value", "") + property("Sim.Device", "SPICE") + property("Sim.Params", "model=sub lib=extra.lib")) +
        on(3, 0, "a") + on(3, 1, "GND") +
        part("L:R", "U4", 4, 4, property("Value", "") + property("Sim.Device", "SPICE") + property("Sim.Params", "model=sub lib=${KIPRJMOD}/extra.lib")) +
        on(4, 0, "a") + on(4, 1, "GND") +
        part("L:R", "U5", 5, 5, property("Value", "") + property("Sim.Device", "SPICE") + property("Sim.Params", "model=sub lib=extra.lib")) +
        on(5, 0, "a") + on(5, 1, "GND");
    const auto root = schematic(items);
    const auto environment = workspace.environment(root);
    kicad::netlist::Options options;
    options.format = Format::Spice;
    const fs::path out = workspace.directory / "out.cir";
    const auto exported = root.exportNetlist(out, environment, options);
    REQUIRE(!exported.has_value());
    const std::string& message = exported.error().message;
    const std::string problem = workspace.path("broken.lib") + ": the SPICE library nowhere.lib cannot be found";
    CHECK(message.find(problem) != std::string::npos);
    CHECK(message.find(problem) == message.rfind(problem));
    CHECK(message.find("D1") == std::string::npos);
    CHECK(message.find("D2") == std::string::npos);
    std::ifstream in(out, std::ios::binary);
    const std::string written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(written ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("broken.lib") + "\"\n"
          ".include \"" + workspace.path("extra.lib") + "\"\n"
          ".include \"" + workspace.path("broken.lib") + "\"\n"
          ".include \"" + workspace.path("extra.lib") + "\"\n"
          "D1 /a GND GOOD\n"
          "D2 GND /a GOOD\n"
          "U3 /a GND sub\n"
          "U4 /a GND sub\n"
          "U5 /a GND sub\n"
          ".end\n");
}

TEST_CASE("spice: raw SPICE elements and their libraries") {
    const Workspace workspace("raw");
    workspace.write("extra.lib", "* nothing\n");
    const std::string items =
        part("L:A", "U1", 1, 1, property("Value", "") + property("Sim.Device", "SPICE") +
                                    property("Sim.Params", "type=X model=\\\"mysub rval=5\\\" lib=extra.lib") + property("Sim.Pins", "1=3 2=1 3=2")) +
        on(1, 0, "a") + on(1, 1, "b") + on(1, 2, "GND") +
        // Unknown parameters: the raw fallback, silently, named by its reference.
        part("L:R", "R2", 2, 2, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Params", "r=1k bogus=2")) + on(2, 0, "a") +
        on(2, 1, "b") +
        // Raw text that is no assignments: the fallback too, its pins by ordinal.
        part("L:A", "U3", 3, 3, property("Value", "") + property("Sim.Device", "SPICE") + property("Sim.Params", "plain text") +
                                    property("Sim.Pins", "1=2 2=1")) +
        on(3, 0, "a") + on(3, 1, "b") + on(3, 2, "GND") +
        // Disabled: a fallback is made afresh, without the flag, and written.
        part("L:R", "R4", 4, 4, property("Value", "1k") + property("Sim.Device", "R") + property("Sim.Params", "r=1k bogus=3") + property("Sim.Enable", "0")) +
        on(4, 0, "a") + on(4, 1, "b") +
        part("L:R", "R5", 5, 5, property("Value", "1k") + property("Sim.Enable", "0")) + on(5, 0, "a") + on(5, 1, "b");
    const auto root = schematic(items);
    const auto files = spice(root, workspace.environment(root));
    CHECK(files.text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("extra.lib") + "\"\n"
          "XU1 /b GND /a mysub rval=5\n"
          "R2 /a /b r=1k bogus=2\n"
          "U3 /b /a plain text\n"
          "R4 /a /b r=1k bogus=3\n"
          ".end\n");
    CHECK(!mentions(files.warnings, "R2: "));
}

TEST_CASE("spice: legacy simulation fields migrated") {
    const Workspace workspace("legacy");
    workspace.write("models.lib", ".model 1N4148 D(Is=2.52n Rs=0.568)\n"
                                  ".model 1N914 D(Rs=1Meg)\n"
                                  ".model MegD D(Rs=2)\n"
                                  ".model FOO WEIRD(a=1)\n"
                                  ".model D1Meg D(Rs=1)\n");
    workspace.write("broken.lib", ".include \"nowhere.lib\"\n.model GOOD D(is=1n)\n");
    workspace.write("unparsed.lib", ".subckt S a b\n");
    const std::string items =
        // A primitive matching the reference, Value the model: inferred.
        part("L:R", "R1", 1, 1, property("Value", "1k") + property("Spice_Primitive", "R")) + on(1, 0, "a") + on(1, 1, "b") +
        // A source function, converted: its first token the function, the
        // rest its parameters in turn.  A DC value and a function are not
        // told apart: those that fit are a DC source's dc, ac, ph, portnum
        // and z0; more are raw SPICE.
        part("L:R", "V2", 2, 2, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "dc 0 sin(0 1 1k)")) +
        on(2, 0, "a") + on(2, 1, "GND") +
        part("L:R", "V8", 8, 8, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "sin(0 1 1k)")) +
        on(8, 0, "a") + on(8, 1, "GND") +
        part("L:R", "I9", 9, 9, property("Value", "") + property("Spice_Primitive", "I") + property("Spice_Model", "dc 5 sin(0 1 60)")) +
        on(9, 0, "a") + on(9, 1, "GND") +
        // A PWL's points are its parameters in turn too; TRNOISE is white
        // noise and TRRANDOM uniform, their selectors arguments; a comma
        // separates nothing; a first token naming no function is raw.
        part("L:R", "V10", 10, 10, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "pwl(0 0 1u 5)")) +
        on(10, 0, "a") + on(10, 1, "GND") +
        part("L:R", "V11", 11, 11, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "TRNOISE(1m 1n)")) +
        on(11, 0, "a") + on(11, 1, "GND") +
        part("L:R", "V12", 12, 12, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "trrandom(2 1u 0 1 0)")) +
        on(12, 0, "a") + on(12, 1, "GND") +
        part("L:R", "V13", 13, 13, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "sin(0,1,1k)")) +
        on(13, 0, "a") + on(13, 1, "GND") +
        // A value with a comma read in SPICE notation.
        part("L:R", "V15", 15, 15, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "sin(0 1,5 1k)")) +
        on(15, 0, "a") + on(15, 1, "GND") +
        // Every argument in SPICE notation (1M milli, Meg mega); a lone DC
        // argument is the Value, so inferred (in SI).  The old Meg is not
        // first spelt M here, nor in raw text, where M would be milli (a
        // deliberate departure from KiCad).
        part("L:R", "V16", 16, 16, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "sin(0 1M 2Meg)")) +
        on(16, 0, "a") + on(16, 1, "GND") +
        part("L:R", "V17", 17, 17, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "dc 1Meg")) + on(17, 0, "a") +
        on(17, 1, "GND") +
        part("L:R", "U18", 18, 18, property("Value", "") + property("Spice_Model", "x 2Meg 3meg Megs")) + on(18, 0, "a") + on(18, 1, "GND") +
        // A library model's name is looked up with the old Meg spelt M (but
        // not at the start); its parameters are read in SPICE notation:
        // rs=1Meg is the library's 1Meg, so no derived model, and rs=1M is
        // milli (KiCad copies it unconverted, as SI mega).
        part("L:R", "D19", 19, 19, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "1N914 rs=1Meg") +
                                      property("Spice_Lib_File", "models.lib")) +
        on(19, 0, "a") + on(19, 1, "GND") +
        part("L:R", "D20", 20, 20, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "MegD") +
                                      property("Spice_Lib_File", "models.lib")) +
        on(20, 0, "a") + on(20, 1, "GND") +
        // A model of a type unknown maps no terminal by name: by ordinal.
        part("L:R", "U21", 21, 21, property("Value", "") + property("Spice_Model", "FOO") + property("Spice_Lib_File", "models.lib")) +
        on(21, 0, "a") + on(21, 1, "GND") +
        // A lone DC argument in SPICE notation too: 1M milli (KiCad's mega).
        part("L:R", "V22", 22, 22, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "dc 1M")) + on(22, 0, "a") +
        on(22, 1, "GND") +
        // A model the library lacks: raw SPICE of its name, parameters
        // dropped, pins by ordinal; the name as written, though looked up
        // respelt (D1M), which is why it was not found.
        part("L:R", "D23", 23, 23, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "1N4001 rs=1") +
                                      property("Spice_Lib_File", "models.lib")) +
        on(23, 0, "a") + on(23, 1, "GND") +
        part("L:R", "D24", 24, 24, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "D1Meg rs=2") +
                                      property("Spice_Lib_File", "models.lib")) +
        on(24, 0, "GND") + on(24, 1, "a") +
        part("L:R", "D25", 25, 25, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "1N914 rs=1M") +
                                      property("Spice_Lib_File", "models.lib")) +
        on(25, 0, "a") + on(25, 1, "GND") +
        // A library with a problem (an include it lacks, or no parse): raw
        // SPICE of the name, the problem forgotten (the export succeeds).
        part("L:R", "D26", 26, 26, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "GOOD rs=2") +
                                      property("Spice_Lib_File", "broken.lib")) +
        on(26, 0, "a") + on(26, 1, "GND") +
        part("L:R", "U27", 27, 27, property("Value", "") + property("Spice_Model", "S") + property("Spice_Lib_File", "unparsed.lib")) +
        on(27, 0, "a") + on(27, 1, "GND") +
        part("L:R", "V14", 14, 14, property("Value", "") + property("Spice_Primitive", "V") + property("Spice_Model", "{vdd}")) + on(14, 0, "a") +
        on(14, 1, "GND") +
        // Raw SPICE: a primitive's, and the text alone.
        part("L:A", "X3", 3, 3, property("Value", "") + property("Spice_Primitive", "X") + property("Spice_Model", "opamp")) + on(3, 0, "a") +
        on(3, 1, "b") + on(3, 2, "GND") +
        part("L:R", "U4", 4, 4, property("Value", "") + property("Spice_Model", "custom text")) + on(4, 0, "a") + on(4, 1, "GND") +
        // A library model, its trailing text the parameters, pins by the node sequence.
        part("L:R", "D5", 5, 5, property("Value", "") + property("Spice_Primitive", "D") + property("Spice_Model", "1N4148 rs=1") +
                                    property("Spice_Lib_File", "models.lib") + property("Spice_Node_Sequence", "2 1")) +
        on(5, 0, "GND") + on(5, 1, "a") +
        // Intermediate fields: a two-pin passive's indices reversed.
        part("L:R", "R6", 6, 6, property("Value", "") + property("Sim_Device", "R") + property("Sim_Params", "r=1k") + property("Sim_Pins", "2 1")) +
        on(6, 0, "a") + on(6, 1, "GND") +
        part("L:R", "R7", 7, 7, property("Value", "1k") + property("Spice_Primitive", "R") + property("Spice_Netlist_Enabled", "N")) + on(7, 0, "a") +
        on(7, 1, "b");
    const auto root = schematic(items);
    const auto files = spice(root, workspace.environment(root));
    CHECK(files.text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("models.lib") + "\"\n"
          // The raw elements' libraries, a set of their own (models.lib
          // again, for D23 and D24).
          ".include \"" + workspace.path("broken.lib") + "\"\n"
          ".include \"" + workspace.path("models.lib") + "\"\n"
          ".include \"" + workspace.path("unparsed.lib") + "\"\n"
          ".model D5.1N4148 D\n"
          "+           is=2.52n\n"
          "+           rs=1\n"
          ".model D25.1N914 D\n"
          "+           rs=1m\n"
          "R1 /a /b 1k\n"
          "V2 /a GND DC 0 AC sin 0 portnum 1 z0 1k\n"
          "X3 /a /b GND opamp\n"
          "U4 /a GND custom text\n"
          "D5 /a GND D5.1N4148\n"
          "R6 GND /a 1k\n"
          "V8 /a GND DC 0 SIN( 0 1 1k )\n"
          "I9 /a GND dc 5 sin(0 1 60)\n"
          "V10 /a GND PWL( 0 ) AC 0 1u portnum 5\n"
          "V11 /a GND TRNOISE( 1m 1n 0 0 0 0 0 )\n"
          "V12 /a GND TRRANDOM( 1 2 1u 0 1 ) AC 0\n"
          "V13 /a GND DC 0,1,1k SIN( 0,1,1k )\n"
          "V14 /a GND {vdd}\n"
          "V15 /a GND DC 0 SIN( 0 1.5 1k )\n"
          "V16 /a GND DC 0 SIN( 0 1m 2Meg )\n"
          "V17 /a GND DC 1Meg\n"
          "U18 /a GND x 2Meg 3meg Megs\n"
          "D19 /a GND 1N914\n"
          "D20 /a GND MegD\n"
          "U21 /a GND FOO\n"
          "V22 /a GND DC 1m\n"
          "D23 /a GND 1N4001\n"
          "D24 GND /a D1Meg\n"
          "D25 /a GND D25.1N914\n"
          "D26 /a GND GOOD\n"
          "U27 /a GND S\n"
          ".end\n");
}

TEST_CASE("spice: the checksums of embedded files") {
    using kicad::detail::murmurHash3;
    const auto bytes = [](std::string_view text) { return std::vector<unsigned char>(text.begin(), text.end()); };
    using Digest = std::array<std::uint64_t, 2>;
    CHECK((murmurHash3(bytes(""), 0) == Digest{0, 0}));
    CHECK((murmurHash3(bytes("hello"), 0) == Digest{0xcbd8a7b341bd9b02ULL, 0x5b1e906a48ae1d19ULL}));
    CHECK((murmurHash3(bytes("The quick brown fox jumps over the lazy dog"), 0) == Digest{0xe34bbc7bbc071b6cULL, 0x7a433ca9c49a9347ULL}));
    // The misaligned tail only differs when there is a partial block.
    const auto block = bytes("0123456789abcdef");
    CHECK(murmurHash3(block, 0xABBA2345, true) == murmurHash3(block, 0xABBA2345));
    CHECK(murmurHash3(bytes("hello"), 0xABBA2345, true) != murmurHash3(bytes("hello"), 0xABBA2345));

    using kicad::detail::sha256;
    CHECK(sha256(bytes("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256(bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256(bytes("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    const auto [first, second] = murmurHash3(bytes("hello"), 0xABBA2345);
    CHECK(kicad::detail::embeddedChecksum(bytes("hello")) == std::format("{:016X}{:016X}", first, second));
    using kicad::detail::isEmbeddedChecksum;
    CHECK(isEmbeddedChecksum("0123456789ABCDEF0123456789ABCDEF"));
    CHECK(!isEmbeddedChecksum("0123456789abcdef0123456789abcdef"));
    CHECK(isEmbeddedChecksum(sha256(bytes("abc"))));
    CHECK(!isEmbeddedChecksum("c0ffee"));
}

TEST_CASE("spice: libraries embedded in the schematic, verified and extracted by checksum") {
    const Workspace workspace("embedded");
    const std::string library = ".model EMB D(is=1n)\n";
    const std::vector<unsigned char> bytes(library.begin(), library.end());
    // `zstd -15` of the library: one frame, recording its size.
    const std::string frame = "KLUv/SQUoQAALm1vZGVsIEVNQiBEKGlzPTFuKQrg6EY8";
    const std::string checksum = kicad::detail::embeddedChecksum(bytes);
    const auto embedded = [&](const std::string& data, const std::string& stored) {
        return schematic(part("L:R", "D1", 1, 1, property("Value", "") + property("Sim.Library", "kicad_embed://diodes.lib") + property("Sim.Name", "EMB") +
                                                     property("Sim.Pins", "1=K 2=A")) +
                         on(1, 0, "GND") + on(1, 1, "a") + "(embedded_files (file (name \"diodes.lib\") (type other) (data | " + data +
                         " |) (checksum \"" + stored + "\")))");
    };
    kicad::netlist::Options options;
    options.format = Format::Spice;
    options.spice.embeddedFileDirectory = workspace.directory / "embed";
    options.spice.adjustIncludePaths = false;
    // Named by the current checksum, whichever the file was stored with.
    const fs::path materialised = workspace.directory / "embed" / ("kicad_embedded_" + checksum + ".lib");
    const auto [first, second] = kicad::detail::murmurHash3(bytes, 0xABBA2345, true);
    for (const std::string& stored : {checksum, kicad::detail::sha256(bytes), std::format("{:016X}{:016X}", first, second)}) {
        fs::remove_all(workspace.directory / "embed");
        const auto root = embedded(frame, stored);
        const auto files = root.netlistFiles(workspace.environment(root), options);
        REQUIRE_OK(files);
        CHECK(files->text ==
              ".title KiCad schematic\n"
              ".include \"" + materialised.generic_string() + "\"\n"
              "D1 /a GND EMB\n"
              ".end\n");
        std::ifstream in(materialised, std::ios::binary);
        CHECK(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) == library);
    }

    const auto refusal = [&](const std::string& data, const std::string& stored) {
        const auto root = embedded(data, stored);
        const auto files = root.netlistFiles(workspace.environment(root), options);
        return files.has_value() ? std::string() : files.error().message;
    };
    CHECK(refusal(frame, "0123456789ABCDEF0123456789ABCDEF").find("its checksum does not match its contents") != std::string::npos);
    // Only hexadecimal checksums, so none leads out of the directory.
    std::string lowered = checksum;
    std::ranges::transform(lowered, lowered.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    CHECK(refusal(frame, lowered).find("not 32 uppercase or 64 lowercase") != std::string::npos);
    CHECK(refusal(frame, "../c0ffee").find("not 32 uppercase or 64 lowercase") != std::string::npos);
    // Only Zstandard, and a frame that records its size.
    CHECK(refusal(base64(library), checksum).find("not Zstandard-compressed") != std::string::npos);
    CHECK(refusal("KLUv/QRYoQAALm1vZGVsIEVNQiBEKGlzPTFuKQrg6EY8", checksum).find("does not record its size") != std::string::npos);
    // The first frame's size is the capacity: an empty or skippable frame
    // after it adds nothing, one with data too much.
    CHECK(refusal(frame + "KLUv/SQAAQAAmenYUQ==", checksum).empty());
    CHECK(refusal(frame + "UCpNGAQAAABhYmNk", checksum).empty());
    CHECK(refusal(frame + "KLUv/SQBCQAAeCMRBIM=", checksum).find("decompresses to more than the size its first frame records") != std::string::npos);
}

TEST_CASE("spice: embedded libraries of the hierarchy, the first loaded winning") {
    const Workspace workspace("embedded-hierarchy");
    // The same name, other contents, on the root and two sheets.
    const auto file = [](const std::string& frame) {
        return "(embedded_files (file (name \"diodes.lib\") (type other) (data | " + frame + " |) (checksum \"";
    };
    const auto embedded = [&](int n) {
        const std::string library = ".model EMB D(is=" + std::to_string(n) + "n)\n";
        const std::vector<unsigned char> bytes(library.begin(), library.end());
        static const char* frames[] = {"", "KLUv/SQUoQAALm1vZGVsIEVNQiBEKGlzPTFuKQrg6EY8", "KLUv/SQUoQAALm1vZGVsIEVNQiBEKGlzPTJuKQoi05O0",
                                       "KLUv/SQUoQAALm1vZGVsIEVNQiBEKGlzPTNuKQpK4hGI"};
        return std::pair{file(frames[n]) + kicad::detail::embeddedChecksum(bytes) + "\")))", kicad::detail::embeddedChecksum(bytes)};
    };
    REQUIRE_OK(schematic(embedded(1).first).write(workspace.directory / "a.kicad_sch"));
    REQUIRE_OK(schematic(embedded(2).first).write(workspace.directory / "b.kicad_sch"));
    // Sheet A is placed first but numbered after B.
    const auto sheet = [&](const std::string& id, const std::string& name, const std::string& fileName, double y, const std::string& page) {
        return "(sheet (at 50 " + num(y) + ") (size 20 10) (uuid \"" + id + "\")"
               " (property \"Sheetname\" \"" + name + "\" (at 50 " + num(y) + " 0) " + effects + ")"
               " (property \"Sheetfile\" \"" + fileName + "\" (at 50 " + num(y + 10) + " 0) " + effects + ")"
               " (instances (project \"p\" (path \"/" + rootUuid + "\" (page \"" + page + "\")))))";
    };
    const std::string sheets = sheet("b0000000-0000-4000-8000-000000000001", "A", "a.kicad_sch", 100, "3") +
                               sheet("b0000000-0000-4000-8000-000000000002", "B", "b.kicad_sch", 140, "2");
    const std::string diode = part("L:R", "D1", 1, 1, property("Value", "") + property("Sim.Library", "kicad_embed://diodes.lib") + property("Sim.Name", "EMB") +
                                                         property("Sim.Pins", "1=K 2=A")) +
                              on(1, 0, "GND") + on(1, 1, "a");
    kicad::netlist::Options options;
    options.format = Format::Spice;
    options.spice.embeddedFileDirectory = workspace.directory / "embed";
    const auto included = [&](const kicad::Schematic& root) {
        const auto files = root.netlistFiles(workspace.environment(root), options);
        REQUIRE_OK(files);
        const std::size_t start = files->text.find("kicad_embedded_");
        return start == std::string::npos ? std::string() : files->text.substr(start + 15, 32);
    };
    // The sheets in item order, not by page number.
    CHECK(included(schematic(sheets + diode)) == embedded(1).second);
    // The root before them.
    CHECK(included(schematic(sheets + diode + embedded(3).first)) == embedded(3).second);
}

TEST_CASE("spice: multi-unit components, merged and repeated") {
    const Workspace workspace("units");
    workspace.write("parts.lib",
                    ".subckt PAIR a y\n.ends\n"
                    ".subckt BUF a y vcc\n.ends\n");
    // L:U's units merged into one call of PAIR.
    const std::string merged = part("L:U", "U1", 1, 1, property("Value", "") + property("Sim.Library", "parts.lib") + property("Sim.Name", "PAIR") +
                                                           property("Sim.Pins", "1=a 1=y"), 1) +
                               on(1, 0, "in") +
                               // (Pin 1's second assignment is dropped: y keeps its default pin.)
                               part("L:U", "U1", 2, 2, property("Value", "") + property("Sim.Pins", ""), 2) + on(2, 0, "out");
    // An other unit's older fields migrated, then merged: its node
    // sequence 9 2 is 9=1 2=2, so a (terminal 1) is given the absent pin 9.
    const std::string migrated = part("L:U", "U3", 5, 5, property("Value", "") + property("Sim.Library", "parts.lib") + property("Sim.Name", "PAIR") +
                                                             property("Sim.Pins", "1=a"), 1) +
                                 on(5, 0, "in") + part("L:U", "U3", 6, 6, property("Value", "") + property("Spice_Node_Sequence", "9 2"), 2) +
                                 on(6, 0, "out");
    // Another unit's legacy fields left to Value inference make no map
    // (V5's - keeps pin 2 with +); a converted source makes + and - (V6's +
    // takes pin 1).
    const auto source = [&](const std::string& reference, int row, const std::string& unit2) {
        return part("L:U", reference, row, row, property("Value", "") + property("Sim.Device", "V") + property("Sim.Type", "DC") +
                                                     property("Sim.Params", "dc=1") + property("Sim.Pins", "2=+"), 1) +
               on(row, 0, "in") + part("L:U", reference, row + 1, row + 1, property("Value", "5") + unit2, 2) + on(row + 1, 0, "out");
    };
    const std::string sources = source("V5", 7, property("Spice_Primitive", "V")) +
                                source("V6", 9, property("Spice_Primitive", "V") + property("Spice_Model", "dc 5"));
    // L:D's two buffers, sharing pin 5 as vcc.
    const std::string decomposition = "mode=repeat shared=vcc";
    const auto buffer = [&](int row, int n, int unit, const std::string& pins) {
        return part("L:D", "U2", row, n, property("Value", "") + property("Sim.Library", "parts.lib") + property("Sim.Name", "BUF") +
                                             property("Sim.Pins", pins) + property("Sim.Decomposition", decomposition), unit);
    };
    const std::string repeated = buffer(3, 3, 1, "1=a 2=y 5=vcc") + on(3, 0, "in") + on(3, 1, "x") + on(3, 2, "VCC") +
                                 buffer(4, 4, 2, "3=a 4=y 5=vcc") + on(4, 0, "x") + on(4, 1, "out") + on(4, 2, "VCC");
    const auto root = schematic(merged + migrated + repeated + sources);
    const auto files = spice(root, workspace.environment(root));
    // The header: each unit's own nodes, then the shared; the hash over the
    // base's name, the header and each unit's nodes.
    const std::string wrapper =
        std::format("kicad_mu_BUF_2u_{:016x}", fnv1a("BUF|n1,n2,n3,n4,n5,|n1,n2,n5,;n3,n4,n5,;"));
    CHECK(files.text ==
          ".title KiCad schematic\n"
          ".include \"" + workspace.path("parts.lib") + "\"\n"
          ".subckt " + wrapper + " n1 n2 n3 n4 n5\n"
          "X1 n1 n2 n5 BUF\n"
          "X2 n3 n4 n5 BUF\n"
          ".ends\n"
          "XU1 /in /out PAIR\n"
          "XU2 /in /x /x /out /VCC " + wrapper + "\n"
          "XU3 NC-U3-0 /out PAIR\n"
          "V5 /out /out DC 1\n"
          "V6 /in /out DC 1\n"
          ".end\n");
    // A base with parameters cannot be repeated, assigned or not.
    workspace.write("parts.lib",
                    ".subckt PAIR a y\n.ends\n"
                    ".subckt BUF a y vcc params: g=1\n.ends\n");
    kicad::netlist::Options options;
    options.format = Format::Spice;
    const auto refused = root.netlistFiles(workspace.environment(root), options);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().message.find("U2: Sim.Decomposition: the subcircuit BUF declares parameters, so it cannot be repeated") != std::string::npos);

    // Repeated units' maps: an assignment twice is one; a pin given two
    // terminals, or a terminal two pins, is refused.
    workspace.write("parts.lib", ".subckt BUF a y vcc\n.ends\n");
    const auto refusal = [&](const std::string& pins) {
        const auto document = schematic(buffer(3, 3, 1, pins) + on(3, 0, "in") + on(3, 1, "x") + on(3, 2, "VCC") + buffer(4, 4, 2, "3=a 4=y 5=vcc") +
                                        on(4, 0, "x") + on(4, 1, "out") + on(4, 2, "VCC"));
        const auto files = document.netlistFiles(workspace.environment(document), options);
        return files.has_value() ? std::string() : files.error().message;
    };
    CHECK(refusal("1=a 1=a 2=y 5=vcc").empty());
    CHECK(refusal("1=a 2=y 5=vcc 1=y").find("U2: Sim.Decomposition: unit 1 maps the pin 1 to two terminals") != std::string::npos);
    CHECK(refusal("1=a 2=y 5=vcc 3=a").find("U2: Sim.Decomposition: unit 1 maps the terminal a to two pins") != std::string::npos);
    // Compared as written: an ordinal is no name, even of the same terminal.
    CHECK(refusal("1=a 1=1 2=y 5=vcc").find("U2: Sim.Decomposition: unit 1 maps the pin 1 to two terminals") != std::string::npos);
    CHECK(refusal("1=1 2=y 5=vcc").find("U2: Sim.Decomposition: unit 1 maps no terminal of BUF named 1") != std::string::npos);

    CHECK(kicad::detail::repeatNode("A-1") == "nA_2D1");
    CHECK(kicad::detail::repeatWrapperName("my sub", {"n1"}, {{"n1"}}) ==
          std::format("kicad_mu_my_20sub_1u_{:016x}", fnv1a("my sub|n1,|n1,;")));
}

TEST_CASE("spice: subcircuits and code models without a library") {
    const auto model = [](const std::string& reference, int n, const std::string& device, const std::string& fields) {
        return part("L:R", reference, n, n, property("Value", "AMP") + property("Sim.Device", device) + fields) + on(n, 0, "a") + on(n, 1, "GND");
    };
    const std::string items =
        // No terminals or parameters of their own: the model alone.
        model("X1", 1, "SUBCKT", property("Sim.Name", "AMP")) + model("U2", 2, "SUBCKT", "") +
        // Terminals or parameters for them: the raw fallback.
        model("U3", 3, "SUBCKT", property("Sim.Name", "AMP") + property("Sim.Pins", "1=1 2=2")) +
        model("U4", 4, "SUBCKT", property("Sim.Params", "gain=2")) +
        // A code model is named as a generated model is, Sim.Name or not.
        model("U5", 5, "XSPICE", property("Sim.Name", "foo")) + model("U6", 6, "XSPICE", property("Sim.Params", "in_offset=1"));
    CHECK(circuit(items) ==
          ".title KiCad schematic\n"
          "X1 AMP\n"
          "XU2 __U2\n"
          "U3 /a GND AMP\n"
          "U4 /a GND gain=2\n"
          "AU5 __U5\n"
          "U6 /a GND in_offset=1\n"
          ".end\n");
}

TEST_CASE("spice: a subcircuit of the project, its ports its hierarchical labels") {
    const Workspace workspace("subcircuit", "Amplifier");
    const std::string items = part("L:R", "R1", 1, 1, property("Value", "1k")) + wire(pinX(0), 20, pinX(0), 15) +
                              label("hierarchical_label", "IN", pinX(0), 15, "input") + wire(pinX(1), 20, pinX(1), 15) +
                              label("hierarchical_label", "OUT", pinX(1), 15, "output") + part("L:R", "R2", 2, 2, property("Value", "2k")) +
                              wire(pinX(0), 40, pinX(0), 35) + label("hierarchical_label", "OUT", pinX(0), 35, "output") + on(2, 1, "GND") +
                              // The header keeps the label's text; the terminals spell it as SPICE does.
                              part("L:R", "R3", 3, 3, property("Value", "3k")) + wire(pinX(0), 60, pinX(0), 55) +
                              label("hierarchical_label", "V_{OUT}", pinX(0), 55, "output") + on(3, 1, "GND") +
                              wire(80, 10, 90, 10) + label("hierarchical_label", "VCC", 80, 10, "passive") + text(".tran 1u 1m", 100);
    const auto root = schematic(items);
    const auto files = spice(root, workspace.environment(root), Format::SpiceModel, [](kicad::netlist::SpiceOptions& options) {
        options.saveAllVoltages = true;
    });
    CHECK(files.text ==
          "*\n"
          "\n"
          ".subckt Amplifier\n"
          "+       IN ; input\n"
          "+       OUT ; output\n"
          "+       VCC ; passive\n"
          "+       V_{OUT} ; output\n"
          "\n"
          "\n"
          ".save all\n"
          ".tran 1u 1m\n"
          "R1 IN OUT 1k\n"
          "R2 OUT GND 2k\n"
          "R3 VOUT GND 3k\n"
          "\n"
          ".ends\n");
}

TEST_CASE("spice: the current sheet's subtree, and sheets excluded from simulation") {
    const Workspace workspace("hierarchy");
    constexpr const char* s1 = "b0000000-0000-4000-8000-000000000001";
    constexpr const char* s2 = "b0000000-0000-4000-8000-000000000002";
    const std::string prefix = std::string("/") + rootUuid + "/";
    // The child: R1, pin 1 on the hierarchical label IN, pin 2 on Q.
    std::string child = part("L:R", "R1", 1, 1, property("Value", "1k"));
    child.replace(child.find(" (instances"), std::string::npos,
                  " (instances (project \"p\" (path \"" + prefix + s1 + "\" (reference \"R1\") (unit 1)) (path \"" + prefix + s2 +
                      "\" (reference \"R2\") (unit 1)))))");
    // And unit 1 of U1 (U3 under S2), its unit 2 on the root.
    workspace.write("parts.lib", ".subckt PAIR a y\n.ends\n");
    const std::string pair = property("Value", "") + property("Sim.Library", "parts.lib") + property("Sim.Name", "PAIR");
    std::string unit = part("L:U", "U1", 2, 2, pair + property("Sim.Pins", "1=a"), 1);
    unit.replace(unit.find(" (instances"), std::string::npos,
                 " (instances (project \"p\" (path \"" + prefix + s1 + "\" (reference \"U1\") (unit 1)) (path \"" + prefix + s2 +
                     "\" (reference \"U3\") (unit 1)))))");
    const auto document = schematic(child + wire(pinX(0), 20, pinX(0), 15) + label("hierarchical_label", "IN", pinX(0), 15) + on(1, 1, "Q") + unit +
                                    on(2, 0, "X"));
    REQUIRE_OK(document.write(workspace.directory / "child.kicad_sch"));
    const auto sheet = [&](const std::string& id, const std::string& name, double y, const std::string& page, bool excluded) {
        return "(sheet (at 50 " + num(y) + ") (size 20 10) (exclude_from_sim " + (excluded ? "yes" : "no") + ") (uuid \"" + id + "\")"
               " (pin \"IN\" input (at 50 " + num(y + 5) + " 180) " + effects + " " + uuid() + ")"
               " (property \"Sheetname\" \"" + name + "\" (at 50 " + num(y) + " 0) " + effects + ")"
               " (property \"Sheetfile\" \"child.kicad_sch\" (at 50 " + num(y + 10) + " 0) " + effects + ")"
               " (instances (project \"p\" (path \"/" + rootUuid + "\" (page \"" + page + "\")))))";
    };
    const auto root = schematic(sheet(s1, "S1", 100, "2", false) + sheet(s2, "S2", 140, "3", true) + wire(40, 105, 50, 105) +
                                label("label", "TOP", 40, 105) + part("L:R", "R9", 1, 9, property("Value", "9k")) + on(1, 0, "TOP") + on(1, 1, "GND") +
                                part("L:U", "U1", 2, 10, pair + property("Sim.Pins", "2=y"), 2) + on(2, 0, "OUT"));
    const auto environment = workspace.environment(root);
    const std::string include = ".include \"" + workspace.path("parts.lib") + "\"\n";
    CHECK(spice(root, environment).text ==
          ".title KiCad schematic\n" + include +
          "R9 /TOP GND 9k\n"
          "XU1 /S1/X /OUT PAIR\n"
          "R1 /TOP /S1/Q 1k\n"
          ".end\n");
    const auto subtree = spice(root, environment, Format::Spice, [&](kicad::netlist::SpiceOptions& options) { options.currentSheet = prefix + s1; });
    // A component's units come from the whole design, outside the subtree too.
    CHECK(subtree.text ==
          ".title KiCad schematic\n" + include +
          "R1 /TOP /S1/Q 1k\n"
          "XU1 /S1/X /OUT PAIR\n"
          ".end\n");
}
