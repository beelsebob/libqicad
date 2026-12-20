/// @file
/// Checking symbols: the cases of `docs/Symbol Checker.md`, and what it says besides.
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/SymbolChecker.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::CheckerRelease;
    using qicad::Result;
    using qicad::SymbolLibrary;
    using qicad::symbolChecker::Check;
    using qicad::symbolChecker::Finding;
    using qicad::symbolChecker::Options;
    using qicad::symbolChecker::Report;

    constexpr double mil = 0.0254;
    const Options kiCad11{.release = CheckerRelease::KiCad11};

    /// A pin at a place in mils.
    std::string pin(std::string_view number, double x, double y, std::string_view type = "passive", bool hidden = false, std::string_view name = "~") {
        return std::format(R"((pin {} line (at {} {} 0) (length 2.54) {} (name "{}" (effects (font (size 1.27 1.27)))) (number "{}" (effects (font (size 1.27 1.27))))))", type,
                           x * mil, y * mil, hidden ? "(hide yes)" : "", name, number);
    }

    std::string body(int unit, int style, std::string_view items) { return std::format(R"((symbol "X_{}_{}" {}))", unit, style, items); }

    std::string symbol(std::string_view bodies, std::string_view reference = "U", std::string_view flags = "", std::string_view name = "X") {
        return std::format(R"((symbol "{}" {} (exclude_from_sim no) (in_bom yes) (on_board yes) (property "Reference" "{}" (at 0 0 0) (effects (font (size 1.27 1.27)))) {}))", name,
                           flags, reference, bodies);
    }

    constexpr int kiCad10Format = 20251024;
    constexpr int kiCad11Format = 20261130;

    SymbolLibrary library(std::string_view symbols, int version = kiCad10Format) {
        auto out = SymbolLibrary::parse(std::format(R"((kicad_symbol_lib (version {}) (generator "test") {}))", version, symbols));
        REQUIRE_OK(out);
        return std::move(*out);
    }

    Report checked(std::string_view text, const Options& options = {}, int version = kiCad10Format) {
        const SymbolLibrary made = library(text, version);
        REQUIRE(made.find("X") != nullptr);
        return qicad::symbolChecker::check(*made.find("X"), options);
    }

    /// The checks that found something, in order.
    std::string found(const Report& report) {
        std::string out;
        for (const Finding& finding : report.findings) {
            out += (out.empty() ? "" : " ") + std::string(to_string(finding.check));
            if (finding.check == Check::DuplicatePin) {
                out += "=" + finding.text;
            }
        }
        return out;
    }

    const std::string local = "(power local)";
    const std::string global = "(power)";

}  // namespace

TEST_CASE("symbolChecker: a reference is neither empty nor numbered (case 1)") {
    const std::string pins = body(1, 1, pin("1", 0, 0));
    CHECK_EQ(found(checked(symbol(pins))), "");
    CHECK_EQ(found(checked(symbol(pins, ""))), "empty_reference");
    CHECK_EQ(found(checked(symbol(pins, "U?"))), "numbered_reference");
    CHECK_EQ(found(checked(symbol(pins, "R2"))), "numbered_reference");
    CHECK_EQ(found(checked(symbol(pins, "U3A"))), "");
    CHECK_EQ(found(checked(symbol(pins, "R2 "))), "");
}

TEST_CASE("symbolChecker: duplicate numbers across units and body styles (cases 2 and 3)") {
    const Report units = checked(symbol(body(1, 1, pin("8", 0, 0)) + body(2, 1, pin("8", 100, 0))));
    CHECK_EQ(found(units), "duplicate_pin=8");
    CHECK_EQ(units.findings.front().subjects.size(), 2u);
    CHECK_EQ(units.findings.front().subjects.front().unitName, "A");
    CHECK_EQ(units.findings.front().subjects.back().unitName, "B");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("8", 0, 0)) + body(1, 2, pin("8", 100, 0))))), "");
    // A shared style with style 1, but not with style 2, which it is not next to.
    CHECK_EQ(found(checked(symbol(body(1, 0, pin("8", 200, 0)) + body(1, 1, pin("8", 0, 0)) + body(1, 2, pin("8", 100, 0))))), "duplicate_pin=8");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("8", 0, 0) + pin("8", 0, 0) + pin("8", 100, 0))))), "duplicate_pin=8 duplicate_pin=8");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("01", 0, 0) + pin("1", 0, 0) + pin("a1", 0, 0) + pin("A1", 0, 0))))), "");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("", 0, 0) + pin("", 100, 0))))), "duplicate_pin=");
}

TEST_CASE("symbolChecker: stacked pins (cases 4, 5, 6 and 13)") {
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("[1,2,3]", 0, 0) + pin("[2,3,4]", 100, 0))))), "duplicate_pin=2 duplicate_pin=3");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("[7,7]", 0, 0))))), "");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("1", 0, 0) + pin("2", 0, 0))))), "");
    const std::string quoted = symbol(body(1, 1, pin(R"([A\\,B,7])", 0, 0) + pin("A,B", 100, 0)));
    CHECK_EQ(found(checked(quoted, {}, kiCad11Format)), "");
    CHECK_EQ(found(checked(quoted, kiCad11, kiCad11Format)), "duplicate_pin=A,B");
    // KiCad 11 takes the backslash to quote in an older file too.
    CHECK_EQ(found(checked(quoted)), "");
    CHECK_EQ(found(checked(quoted, kiCad11)), "duplicate_pin=A,B");
    const std::string plain = symbol(body(1, 1, pin(R"([A\\,B,7])", 0, 0) + pin("B", 100, 0)));
    CHECK_EQ(found(checked(plain)), "duplicate_pin=B");
    CHECK_EQ(found(checked(plain, kiCad11)), "");
    // A number changed since it was read is looked at as it is now.
    qicad::Symbol changed = *library(quoted).find("X");
    auto* held = std::get_if<qicad::schematic::SymbolBody>(&changed.items().back());
    REQUIRE(held != nullptr);
    auto* first = qicad::getIf<qicad::schematic::LibraryPin>(&held->items.front());
    REQUIRE(first != nullptr && first->originalNumber == R"([A\,B,7])");
    first->number->text.text = "[A-B]";
    CHECK_EQ(found(qicad::symbolChecker::check(changed, kiCad11)), "");
}

TEST_CASE("symbolChecker: the numbers a pin stands for") {
    using Numbers = std::vector<std::string>;
    const auto numbers = [](std::string_view number, CheckerRelease release = CheckerRelease::KiCad10) { return qicad::symbolChecker::pinNumbers(number, release).value_or(Numbers{"too many"}); };
    CHECK(numbers("3,4") == Numbers{"3,4"});
    CHECK(numbers("[3,4,,]") == (Numbers{"3", "4"}));
    // Spaces are read as underscores.
    CHECK(numbers("[3, 4]") == (Numbers{"3", "_4"}));
    CHECK(numbers("1 2") == Numbers{"1_2"});
    CHECK(numbers("[04,7-9]") == (Numbers{"04", "7", "8", "9"}));
    CHECK(numbers("[A03-A05]") == (Numbers{"A3", "A4", "A5"}));
    CHECK(numbers("[\tA1\t-\tA2\t]") == (Numbers{"A1", "A2"}));
    CHECK(numbers("[1,5-3]") == Numbers{"[1,5-3]"});
    CHECK(numbers("[A1-B2]") == Numbers{"[A1-B2]"});
    CHECK(numbers("[1-]") == Numbers{"[1-]"});
    CHECK(numbers("[]") == Numbers{"[]"});
    CHECK(numbers("[\t,\t]") == Numbers{"[\t,\t]"});
    CHECK(numbers("[") == Numbers{"["});
    CHECK(numbers("") == Numbers{""});
    CHECK(numbers(R"([A\,B,7])") == (Numbers{R"(A\)", "B", "7"}));
    CHECK(numbers(R"([A\,B,7])", CheckerRelease::KiCad11) == (Numbers{"A,B", "7"}));
    CHECK(numbers(R"([A\\,B,7])") == (Numbers{R"(A\\)", "B", "7"}));
    CHECK(numbers(R"([A\\,B,7])", CheckerRelease::KiCad11) == (Numbers{R"(A\)", "B", "7"}));
    CHECK(numbers(R"([A\-1,B\x])", CheckerRelease::KiCad11) == (Numbers{"A-1", R"(B\x)"}));
    CHECK(numbers("[1-4000000000]", CheckerRelease::KiCad11) == Numbers{"[1-4000000000]"});
    CHECK(numbers("[1-4000000000]") == Numbers{"too many"});
    CHECK(numbers("[18446744073709551615-18446744073709551615]") == Numbers{"18446744073709551615"});
}

TEST_CASE("symbolChecker: pins are on the grid (cases 7 and 8)") {
    const std::string offset = symbol(body(1, 1, pin("1", 25, -25)));
    CHECK_EQ(found(checked(offset)), "pin_off_grid");
    CHECK_EQ(found(checked(offset, {.gridSpacing = 10 * mil})), "");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("1", 40, 50))), {.gridSpacing = 40 * mil})), "pin_off_grid");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("1", -50, -100))))), "");
    // There is no tolerance: a unit out is out.
    CHECK_EQ(found(checked(symbol(body(1, 1, "(pin passive line (at 1.2701 0 0) (length 2.54) (name \"~\") (number \"1\"))")))), "pin_off_grid");
}

TEST_CASE("symbolChecker: power symbols (cases 9 and 10)") {
    const std::string hidden = body(1, 1, pin("[1,2]", 10, 10, "power_in", true, "VCC"));
    const Report power = checked(symbol(hidden, "#PWR", local));
    CHECK_EQ(found(power), "hidden_power_pin hidden_power_input pin_off_grid");
    CHECK(power.findings[0].level() == qicad::symbolChecker::Level::Information);
    CHECK(power.findings[2].level() == qicad::symbolChecker::Level::Warning);
    CHECK_EQ(found(checked(symbol(hidden, "#PWR", global))), "hidden_power_pin pin_off_grid");
    CHECK_EQ(found(checked(symbol(hidden))), "hidden_power_input pin_off_grid");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("1", 0, 0, "power_out", true)), "#PWR", global))), "");

    // By number as text, 10 comes before 2.
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("10", 0, 0) + pin("2", 100, 0, "power_out")), "#PWR", global))), "power_pins power_pin_type");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("2", 0, 0) + pin("10", 100, 0, "power_out")), "#PWR", global))), "power_pins");
    CHECK_EQ(found(checked(symbol(body(1, 1, pin("1", 0, 0, "power_in")) + body(2, 1, pin("2", 0, 0, "power_in")), "#PWR", global))), "power_units power_pins");
    const Report none = checked(symbol(body(1, 1, ""), "#PWR", global));
    CHECK_EQ(found(none), "power_pins");
    CHECK_EQ(none.findings.front().count, 0u);
}

TEST_CASE("symbolChecker: shapes with no size (cases 11 and 12)") {
    const std::string drawn = "(stroke (width 0) (type default)) (fill (type none))";
    const auto rectangle = [&](std::string_view start, std::string_view end) { return std::format("(rectangle (start {}) (end {}) {})", start, end, drawn); };
    const Report rectangles = checked(symbol(body(0, 1, rectangle("2.54 5.08", "2.54 5.08") + rectangle("1 0", "1 5")) + body(1, 1, pin("1", 0, 0))));
    CHECK_EQ(found(rectangles), "empty_rectangle");
    CHECK_EQ(rectangles.findings.front().subjects.front().item, 0u);
    CHECK(rectangles.findings.front().subjects.front().position == (qicad::Point2d{2.54, 5.08}));

    const std::string arc = symbol(body(0, 1, std::format("(ellipse_arc (center 0 0) (major_radius 2) (minor_radius 0) (rotation_angle 0) (start_angle 30) (end_angle 30) {})", drawn)));
    CHECK_EQ(found(checked(arc, kiCad11)), "empty_ellipse empty_ellipse_arc");
    CHECK_EQ(found(checked(arc)), "");
    // A whole turn apart is not at one angle.
    const std::string turn = symbol(body(0, 1, std::format("(ellipse_arc (center 0 0) (major_radius 2) (minor_radius 1) (rotation_angle 0) (start_angle 0) (end_angle 360) {})", drawn)));
    CHECK_EQ(found(checked(turn, kiCad11)), "");
    const std::string ellipse = symbol(body(0, 1, std::format("(ellipse (center 0 0) (major_radius 0) (minor_radius 0) (rotation_angle 0) {})", drawn)));
    CHECK_EQ(found(checked(ellipse, kiCad11)), "empty_ellipse");
}

TEST_CASE("symbolChecker: a derived symbol has its parent's pins, but not its shapes") {
    const std::string shape = "(rectangle (start 0 0) (end 0 0) (stroke (width 0) (type default)) (fill (type none)))";
    const SymbolLibrary both = library(symbol(body(0, 1, shape) + body(1, 1, pin("1", 25, 0))) + symbol("", "U", "(extends \"X\")", "Y"));
    const auto find = [&](std::string_view name) { return both.find(name); };
    const auto parent = qicad::symbolChecker::check("X", find);
    REQUIRE_OK(parent);
    CHECK_EQ(found(*parent), "pin_off_grid empty_rectangle");
    const auto derived = qicad::symbolChecker::check("Y", find);
    REQUIRE_OK(derived);
    CHECK_EQ(found(*derived), "pin_off_grid");
    CHECK(!qicad::symbolChecker::check("Z", find));
}

TEST_CASE("symbolChecker: a derived symbol's reference is its own (case 14)") {
    const auto derived = [](std::string_view parent, std::string_view own) {
        const SymbolLibrary both = library(symbol(body(1, 1, pin("1", 0, 0)), parent) + std::format("(symbol \"Y\" (extends \"X\") {})", own));
        const auto report = qicad::symbolChecker::check("Y", [&](std::string_view name) { return both.find(name); });
        REQUIRE_OK(report);
        return found(*report);
    };
    CHECK_EQ(derived("U", ""), "empty_reference");
    CHECK_EQ(derived("U", "(property \"Reference\" \"\" (at 0 0 0))"), "empty_reference");
    CHECK_EQ(derived("U", "(property \"Reference\" \"R\" (at 0 0 0))"), "");
    CHECK_EQ(derived("U1", "(property \"Reference\" \"R\" (at 0 0 0))"), "");
}

TEST_CASE("symbolChecker: lists in a file older than them (cases 15 and 16)") {
    constexpr int older = 20250801;
    const std::string list = symbol(body(1, 1, pin("[1,2]", 0, 0) + pin("1", 100, 0) + pin("2", 200, 0)));
    const std::string spaced = symbol(body(1, 1, pin("[1, 2]", 0, 0) + pin("1", 100, 0) + pin("2", 200, 0)));
    for (const Options& options : {Options{}, kiCad11}) {
        CHECK_EQ(found(checked(list, options, older)), "duplicate_pin=1 duplicate_pin=2");
        CHECK_EQ(found(checked(spaced, options, older)), "duplicate_pin=1");
    }
}

TEST_CASE("symbolChecker: what is found is described and encoded") {
    const Report report = checked(symbol(body(1, 1, pin("[1,2]", 0, 0, "passive", false, "GND")) + body(2, 1, pin("2", 25, 0))));
    CHECK_EQ(found(report), "duplicate_pin=2 pin_off_grid");
    const std::string duplicate = describe(report.findings.front());
    CHECK(duplicate.contains("[1,2]"));
    CHECK(duplicate.contains("GND"));
    CHECK(duplicate.contains("unit B"));
    CHECK(!duplicate.contains("~"));
    CHECK(describe(report.findings.back()).contains("0.635"));
    const qicad::Json encoded = encode(report);
    CHECK_EQ(encoded["findings"].size(), 2u);
    CHECK_EQ(encoded["findings"][0]["check"], "duplicate_pin");
    CHECK_EQ(encoded["findings"][0]["number"], "2");
    CHECK_EQ(encoded["findings"][0]["items"].size(), 2u);
    CHECK_EQ(encoded["findings"][1]["level"], "warning");
    for (const Check check : qicad::symbolChecker::allChecks()) {
        CHECK(!to_string(check).empty());
    }
}
