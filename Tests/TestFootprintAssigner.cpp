/// @file
/// The footprint assigner of `qicad assignFootprints`, driven by keys from a
/// script and drawn on a screen that keeps what it was given.
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "FootprintAssigner.hpp"
#include "TestFramework.hpp"

using qicad::tool::AssignableComponent;
using qicad::tool::ScreenLine;

namespace {

    /// A screen that keeps the last frame drawn.
    class Recorded : public qicad::tool::Screen {
    public:
        std::pair<std::size_t, std::size_t> size() override { return {100, 40}; }

        void draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> /*cursor*/) override { _lines = lines; }

        /// The frame as text, a line each, without the blanks ending them.
        [[nodiscard]] std::string text() const {
            std::string out;
            for (const auto& line : _lines) {
                std::string text = line.text();
                text.erase(text.find_last_not_of(' ') + 1);
                out += text + "\n";
            }
            return out;
        }

        /// The line drawn selected.
        [[nodiscard]] std::string selected() const {
            for (const auto& line : _lines) {
                if (line.selected) {
                    std::string text = line.text();
                    text.erase(text.find_last_not_of(' ') + 1);
                    return text;
                }
            }
            return {};
        }

        [[nodiscard]] bool shows(std::string_view text) const { return this->text().find(text) != std::string::npos; }

        /// Whether the span holding `text` exactly is drawn reversed.
        [[nodiscard]] bool reversed(std::string_view text) const {
            for (const auto& line : _lines) {
                for (const auto& span : line.spans) {
                    if (span.text == text) {
                        return span.style.reverse;
                    }
                }
            }
            return false;
        }

        /// The first line holding `text`; an empty one when none does.
        [[nodiscard]] ScreenLine lineWith(std::string_view text) const {
            for (const auto& line : _lines) {
                if (line.text().find(text) != std::string::npos) {
                    return line;
                }
            }
            return {};
        }

        std::vector<ScreenLine> _lines;
    };

    /// Whether every span of `line`, which has some, passes `test`.
    template <class Test>
    bool everySpan(const ScreenLine& line, Test test) {
        return !line.spans.empty() && std::ranges::all_of(line.spans, [&](const qicad::tool::Span& span) { return test(span.style); });
    }

    /// `line` without the indent rows are drawn after (its first span).
    ScreenLine afterIndent(ScreenLine line) {
        if (!line.spans.empty()) {
            line.spans.erase(line.spans.begin());
        }
        return line;
    }

    constexpr std::string_view down = "\x1b[B";
    constexpr std::string_view up = "\x1b[A";
    constexpr std::string_view right = "\x1b[C";
    constexpr std::string_view left = "\x1b[D";
    constexpr std::string_view home = "\x1b[H";
    constexpr std::string_view end = "\x1b[F";
    constexpr std::string_view escape = "\x1b";

    AssignableComponent capacitor(std::string reference, std::vector<qicad::tool::FieldValue> fields) {
        return AssignableComponent{std::move(reference), "Device:C_Small", std::move(fields), {}};
    }

    /// The capacitors of the example: most with a Value of `C`, and their
    /// capacitance and voltage in fields of their own.
    qicad::tool::FootprintSource capacitors() {
        qicad::tool::FootprintSource out{"test.kicad_pro", {}, {}};
        const auto add = [&](std::vector<std::string> references, std::vector<qicad::tool::FieldValue> fields) {
            for (auto& reference : references) {
                out.components.push_back(capacitor(std::move(reference), fields));
            }
        };
        add({"C1", "C9", "C10", "C11", "C18"}, {{"Value", "C"}, {"Capacitance", "100nF"}, {"Voltage", "100V"}});
        add({"C2", "C3"}, {{"Value", "100nF"}});
        add({"C4", "C6"}, {{"Value", "C"}, {"Capacitance", "1µF"}, {"Voltage", "100V"}});
        add({"C17", "C5", "C7", "C8", "C12", "C13", "C14"}, {{"Value", "C"}, {"Capacitance", "1µF"}, {"Voltage", "3.3V"}});
        return out;
    }

    Recorded run(const qicad::tool::FootprintSource& source, std::string keys) {
        Recorded screen;
        qicad::tool::ScriptedKeys scripted(std::move(keys));
        qicad::tool::runFootprintAssigner(source, scripted, screen);
        return screen;
    }

    /// As run(), after unfolding the first section and choosing its first row.
    Recorded runOpened(const qicad::tool::FootprintSource& source, std::string keys) {
        return run(source, "\x1b[C\x1b[B" + std::move(keys));
    }

    std::string operator*(std::string_view keys, int times) {
        std::string out;
        for (int i = 0; i < times; ++i) {
            out += keys;
        }
        return out;
    }

    const std::string firstRow = "    symbol = Device:C_Small  |  Capacitance = 100nF  |  Voltage = 100V\n";
    const std::string secondRow = "    symbol = Device:C_Small  |  Value = 100nF\n      C2, C3\n";
    const std::string thirdRow = "    symbol = Device:C_Small  |  Capacitance = 1µF  |  Voltage = 100V\n      C4, C6\n";
    const std::string fourthRow = "    symbol = Device:C_Small  |  Capacitance = 1µF  |  Voltage = 3.3V\n      C5, C7, C8, C12, C13, C14, C17\n";

}  // namespace

TEST_CASE("footprint assigner: references sort by their numbers") {
    using qicad::tool::referenceLess;
    CHECK(referenceLess("C2", "C10"));
    CHECK(!referenceLess("C10", "C2"));
    CHECK(referenceLess("C10", "R1"));
    CHECK(referenceLess("U1", "U1A"));
    CHECK(!referenceLess("C1", "C1"));
}

TEST_CASE("footprint assigner: kinds show what tells them apart") {
    const auto [kinds, kindOf] = qicad::tool::componentKinds(capacitors().components);
    REQUIRE(kinds.size() == 4);
    CHECK_EQ(kindOf.size(), std::size_t{16});
    // A Value of C, most kinds', is left unsaid.
    CHECK((kinds[0].shown == std::vector<qicad::tool::FieldValue>{{"Capacitance", "100nF"}, {"Voltage", "100V"}}));
    CHECK((kinds[1].shown == std::vector<qicad::tool::FieldValue>{{"Value", "100nF"}}));

    // One kind alone has nothing to tell it apart; an empty field is no field.
    const auto [alone, of] = qicad::tool::componentKinds({AssignableComponent{"R1", "Device:R", {{"Value", "10k"}}, {}},
                                                          AssignableComponent{"R2", "Device:R", {{"Value", "10k"}, {"Tolerance", ""}}, {}}});
    REQUIRE(alone.size() == 1);
    CHECK(alone[0].shown.empty());

    // Two kinds differing only in a value most share are both shown in full.
    const auto [two, ofTwo] = qicad::tool::componentKinds({AssignableComponent{"R1", "Device:R", {{"Value", "10k"}, {"Power", "1W"}}, {}},
                                                           AssignableComponent{"R2", "Device:R", {{"Value", "10k"}, {"Power", "1W"}}, {}},
                                                           AssignableComponent{"R3", "Device:R", {{"Value", "10k"}}, {}},
                                                           AssignableComponent{"R4", "Device:R", {{"Value", "1k"}, {"Power", "1W"}}, {}}});
    REQUIRE(two.size() == 3);
    CHECK((two[0].shown == std::vector<qicad::tool::FieldValue>{{"Value", "1k"}}));
    CHECK((two[1].shown == std::vector<qicad::tool::FieldValue>{{"Value", "10k"}, {"Power", "1W"}}));
    CHECK((two[2].shown == std::vector<qicad::tool::FieldValue>{{"Value", "10k"}}));
}

TEST_CASE("footprint assigner: kinds sort by symbol, quantity, Value and the rest, numerically") {
    using qicad::tool::FieldValue;
    const auto [kinds, kindOf] = qicad::tool::componentKinds({
        AssignableComponent{"R1", "Device:R", {{"Value", "10k"}, {"Power", "1W"}}, {}},
        AssignableComponent{"R2", "Device:R", {{"Value", "4k7"}}, {}},
        AssignableComponent{"R3", "Device:R", {{"Value", "100"}}, {}},
        AssignableComponent{"R4", "Device:R", {{"Value", "1M"}}, {}},
        AssignableComponent{"R5", "Device:R", {{"Value", "R"}, {"Tolerance", "1%"}, {"resistance", "2.2kΩ"}}, {}},
        AssignableComponent{"R6", "Device:R", {{"Value", "DNP"}}, {}},
        AssignableComponent{"R7", "Device:R", {{"Value", "10k"}, {"Power", "250mW"}}, {}},
        AssignableComponent{"C1", "Device:C", {{"Value", "1µF"}}, {}},
    });
    REQUIRE(kinds.size() == 8);
    std::vector<std::string> order;
    for (const auto& kind : kinds) {
        order.push_back(kind.symbol + " " + kind.fields.front().second + (kind.fields.size() > 1 ? " " + kind.fields.back().second : ""));
    }
    CHECK((order == std::vector<std::string>{"Device:C 1µF", "Device:R 100", "Device:R 2.2kΩ 1%", "Device:R 4k7", "Device:R 10k 250mW",
                                             "Device:R 10k 1W", "Device:R 1M", "Device:R DNP"}));
    // The quantity field comes first, as the component spells it, then Value.
    CHECK_EQ(kinds[2].primary, std::string("resistance"));
    CHECK((kinds[2].fields == std::vector<FieldValue>{{"resistance", "2.2kΩ"}, {"Value", "R"}, {"Tolerance", "1%"}}));
    CHECK_EQ(kindOf.front(), std::size_t{5});
}

TEST_CASE("footprint assigner: a Value of quantities sorts as their fields, shown as it is") {
    using qicad::tool::FieldValue;
    const auto [kinds, kindOf] = qicad::tool::componentKinds({
        AssignableComponent{"C1", "Device:C", {{"Capacitance", "100nF"}, {"Voltage", "50V"}}, {}},
        AssignableComponent{"C2", "Device:C", {{"Value", "100nF, 100V"}}, {}},
        AssignableComponent{"C3", "Device:C", {{"Value", "100nF,16V"}}, {}},
        AssignableComponent{"C4", "Device:C", {{"Value", "10nF"}}, {}},
        AssignableComponent{"C5", "Device:C", {{"Value", "1µF, X7R"}}, {}},
        AssignableComponent{"C6", "Device:C", {{"Value", "4n7"}}, {}},
        AssignableComponent{"R1", "Device:R", {{"Value", "4k7, 1%"}}, {}},
        AssignableComponent{"R2", "Device:R", {{"Value", "470, 5%"}}, {}},
    });
    std::vector<std::string> order;
    for (const auto& kind : kinds) {
        order.push_back(kind.fields.front().second);
    }
    // `1µF, X7R` is not all quantities, so sorts by no Capacitance, last.
    CHECK((order == std::vector<std::string>{"4n7", "10nF", "100nF,16V", "100nF", "100nF, 100V", "1µF, X7R", "470, 5%", "4k7, 1%"}));
    // Shown as written.
    CHECK((kinds[2].fields == std::vector<FieldValue>{{"Value", "100nF,16V"}}));
    CHECK((kinds[2].shown == std::vector<FieldValue>{{"Value", "100nF,16V"}}));
}

TEST_CASE("footprint assigner: lists rows of components alike") {
    const Recorded screen = runOpened(capacitors(), "");
    CHECK(screen.shows(firstRow + "      C1, C9, C10, C11, C18\n" + secondRow + fourthRow + thirdRow));
    CHECK(screen.shows("16 components in 4 rows"));
    CHECK_EQ(screen.selected(), firstRow.substr(0, firstRow.size() - 1));
}

TEST_CASE("footprint assigner: Return opens the footprint chooser, Esc comes back") {
    const auto source = capacitors();
    CHECK(runOpened(source, std::string(down) + "\r").shows("Footprint for C2, C3"));
    const Recorded back = runOpened(source, std::string(down) + "\r" + std::string(escape));
    CHECK(back.selected().find("Value = 100nF") != std::string::npos);
}

TEST_CASE("footprint assigner: g while marking groups the rows marked") {
    const auto source = capacitors();
    const Recorded marking = runOpened(source, " " + std::string(down) + " ");
    CHECK(marking.shows("* symbol = Device:C_Small  |  Capacitance = 100nF"));
    CHECK(marking.shows("* symbol = Device:C_Small  |  Value = 100nF"));
    CHECK(marking.shows("  symbol = Device:C_Small  |  Capacitance = 1µF  |  Voltage = 100V"));
    CHECK(marking.shows("⏎ footprint for those marked  g group them  Esc cancel"));

    const Recorded grouped = runOpened(source, " " + std::string(down) + " g");
    CHECK(grouped.shows(firstRow + "                             |  Value = 100nF\n      C1, C2, C3, C9, C10, C11, C18\n" + fourthRow + thirdRow));
    CHECK(grouped.shows("16 components in 3 rows"));
    CHECK(grouped.shows(" Grouped 2 rows"));
    CHECK(!grouped.shows("* "));

    const Recorded cancelled = runOpened(source, " " + std::string(down) + " " + std::string(escape));
    CHECK(cancelled.shows("in 4 rows"));
    CHECK(!cancelled.shows("* "));

    // One row marked: nothing to group.
    const Recorded one = runOpened(source, " g");
    CHECK(one.shows(" Mark two or more rows to group"));
    CHECK(one.shows("in 4 rows"));
    // Outside marking, g and m do nothing.
    CHECK(!runOpened(source, "g").shows("* "));
    CHECK(!runOpened(source, "m").shows("* "));
    CHECK(!runOpened(source, "").shows(" g group"));
}

TEST_CASE("footprint assigner: s splits references into a new row") {
    const auto source = capacitors();
    const Recorded splitting = runOpened(source, "s" + std::string(right) * 2);
    CHECK(splitting.reversed("C10"));

    const Recorded made = runOpened(source, "s" + std::string(right) * 2 + "c");
    CHECK(made.shows(firstRow + "      C1, C9, C11, C18\n" + firstRow + "      C10\n" + secondRow));
    CHECK(made.shows("Made a new row of C10"));

    // Marked references go together; every one of them cannot.
    const Recorded marked = runOpened(source, "s " + std::string(right) * 3 + " c");
    CHECK(marked.shows(firstRow + "      C9, C10, C18\n" + firstRow + "      C1, C11\n"));
    const Recorded every = runOpened(source, std::string(down) + "s " + std::string(right) + " c");
    CHECK(every.shows("That is every component of the row"));
    CHECK(every.shows("in 4 rows"));
}

TEST_CASE("footprint assigner: m moves references to another row") {
    const auto source = capacitors();
    const Recorded choosing = runOpened(source, "s" + std::string(right) + "m" + std::string(down) * 3);
    CHECK(choosing.shows("Move C9 to which row?"));
    CHECK(choosing.selected().find("Capacitance = 1µF  |  Voltage = 100V") != std::string::npos);

    const Recorded moved = runOpened(source, "s" + std::string(right) + "m" + std::string(down) * 3 + "\r");
    CHECK(moved.shows(firstRow + "      C1, C10, C11, C18\n"));
    CHECK(moved.shows(firstRow + "                             |  Capacitance = 1µF  |  Voltage = 100V\n      C4, C6, C9\n"));

    // Moving all of a row's references takes the row away; Esc moves none.
    const Recorded emptied = runOpened(source, std::string(down) + "s " + std::string(right) + " m" + std::string(up) + "\r");
    CHECK(emptied.shows("in 3 rows"));
    CHECK(emptied.shows("  C1, C2, C3, C9, C10, C11, C18\n"));
    const Recorded kept = runOpened(source, "s" + std::string(right) + "m" + std::string(down) + std::string(escape) + std::string(escape));
    CHECK(kept.shows("  C1, C9, C10, C11, C18\n"));
}

TEST_CASE("footprint assigner: rows with a footprint come last, show it, on green") {
    using qicad::tool::Rgb;
    using qicad::tool::SpanStyle;
    qicad::tool::FootprintSource source{"test.kicad_pro", {}, {}};
    source.components = {
        AssignableComponent{"C1", "Device:C", {{"Value", "100nF"}}, "Capacitor_SMD:C_0402"},
        AssignableComponent{"C2", "Device:C", {{"Value", "100nF"}}, "Capacitor_SMD:C_0402"},
        AssignableComponent{"C3", "Device:C", {{"Value", "100nF"}}, {}},
        AssignableComponent{"C4", "Device:C", {{"Value", "1µF"}}, {}},
    };
    const Recorded screen = runOpened(source, "");
    CHECK(screen.shows("    symbol = Device:C  |  Value = 100nF\n      C3\n    symbol = Device:C  |  Value = 1µF\n      C4\n    symbol = Device:C  |  Value = 100nF\n"));
    const ScreenLine assigned = screen.lineWith("C1, C2");
    CHECK(assigned.text().starts_with("      C1, C2 "));
    CHECK(assigned.text().ends_with("  Capacitor_SMD:C_0402  "));
    CHECK_EQ(assigned.text().size(), std::size_t{100});
    const Rgb green{28, 68, 38};
    CHECK(everySpan(assigned, [&](const SpanStyle& style) { return style.background == green; }));
    CHECK(!everySpan(screen.lineWith("C3"), [](const SpanStyle& style) { return style.background.has_value(); }));

    // Only the line describing the row chosen is highlighted.
    CHECK(everySpan(afterIndent(screen.lineWith("Value = 100nF")), [](const SpanStyle& style) { return style.reverse; }));
    CHECK(!everySpan(screen.lineWith("C3"), [](const SpanStyle& style) { return style.reverse; }));
    const Recorded last = runOpened(source, std::string(down) * 2);
    CHECK(last.selected().find("Value = 100nF") != std::string::npos);
    const Rgb chosen{50, 120, 62};
    const auto lines = last._lines;
    const auto described = std::ranges::find_if(lines, [](const ScreenLine& line) { return line.selected; });
    REQUIRE(described != lines.end());
    CHECK(everySpan(afterIndent(*described), [&](const SpanStyle& style) { return style.background == chosen && style.bold && !style.reverse; }));
    CHECK(everySpan(last.lineWith("C1, C2"), [&](const SpanStyle& style) { return style.background == green; }));

    // A row of several footprints says so, not on green.
    const Recorded mixed = runOpened(source, " " + std::string(down) * 2 + " g");
    const ScreenLine several = mixed.lineWith("C1, C2, C3");
    CHECK(several.text().ends_with("  several footprints  "));
    CHECK(!everySpan(several, [](const SpanStyle& style) { return style.background.has_value(); }));
}

namespace {

    /// Capacitors and a resistor, and libraries to give them footprints from,
    /// counting the libraries listed.
    struct Picking {
        qicad::tool::FootprintSource source{"test.kicad_pro", {}, {}};
        std::shared_ptr<std::vector<std::string>> listed = std::make_shared<std::vector<std::string>>();

        Picking() {
            source.components = {
                AssignableComponent{"C1", "Device:C", {{"Value", "100nF"}}, {}},
                AssignableComponent{"C2", "Device:C", {{"Value", "100nF"}}, {}},
                AssignableComponent{"R1", "Device:R", {{"Value", "10k"}}, "Resistor_SMD:R_0603"},
            };
            source.catalogue.libraries = {"Resistor_SMD", "capacitor_THT", "Capacitor_SMD", "Empty"};
            source.catalogue.footprints = [listed = listed](const std::string& nickname) -> std::vector<std::string> {
                listed->push_back(nickname);
                if (nickname == "Capacitor_SMD") {
                    return {"C_0402", "C_0603", "C_0805"};
                }
                if (nickname == "capacitor_THT") {
                    return {"C_Disc_D3.0mm"};
                }
                if (nickname == "Resistor_SMD") {
                    return {"R_0402", "R_0603"};
                }
                return {};
            };
        }
    };

}  // namespace

namespace {
    /// Return on the first row, then the picker's All.
    const std::string onAll = "\r" + std::string(left) + std::string(home) + std::string(right);
}  // namespace

TEST_CASE("footprint picker: libraries by name, All first, beside the footprints") {
    Picking picking;
    const Recorded screen = runOpened(picking.source, onAll);
    CHECK(screen.shows("Footprint for C1, C2\n"));
    CHECK(screen.shows(" Libraries      ║  All footprints (6)\n"));
    CHECK(screen.text().find("Footprint for C1, C2\n────") != std::string::npos);
    // The libraries on a shade, every other footprint on another.
    CHECK(screen.lineWith(" Empty ").spans.front().style.background.has_value());
    CHECK(!screen.lineWith("C_0805").spans.back().style.background.has_value());
    // Footprints striped as rows are; the libraries darker than the background (black here: a little lighter).
    CHECK(screen.lineWith("C_0603").spans.back().style.background == std::optional(qicad::tool::Rgb{18, 18, 18}));
    CHECK(screen.lineWith(" Empty ").spans.front().style.background == std::optional(qicad::tool::Rgb{8, 8, 8}));
    CHECK(screen.shows(" All            ║  Capacitor_SMD:C_0402\n"));
    CHECK(screen.shows(" Capacitor_SMD  ║  Capacitor_SMD:C_0603\n"));
    CHECK(screen.shows(" capacitor_THT  ║  Capacitor_SMD:C_0805\n"));
    CHECK(screen.shows(" Empty          ║  capacitor_THT:C_Disc_D3.0mm\n"));
    CHECK(screen.shows(" Resistor_SMD   ║  Resistor_SMD:R_0402\n"));
    // The footprints are chosen among first.
    CHECK(screen.reversed(" Capacitor_SMD:C_0402"));
    CHECK(screen.selected().find("Capacitor_SMD:C_0402") != std::string::npos);
}

TEST_CASE("footprint picker: arrows choose a library and a footprint") {
    Picking picking;
    // Left to the libraries, Down to one: its footprints by name.
    const Recorded library = runOpened(picking.source, onAll + std::string(left) + std::string(down));
    CHECK(library.shows("║  Capacitor_SMD (3)\n"));
    CHECK(library.shows(" All            ║  C_0402\n"));
    CHECK(library.reversed(" Capacitor_SMD"));
    CHECK(!library.reversed(" C_0402"));

    // Right to them, Down to the second; Return gives it to the row.
    const Recorded chosen = runOpened(picking.source, onAll + std::string(left) + std::string(down) + std::string(right) + std::string(down));
    CHECK(chosen.reversed(" C_0603"));
    const Recorded given = runOpened(picking.source, onAll + std::string(left) + std::string(down) + std::string(right) + std::string(down) + "\r");
    CHECK(given.shows("C1, C2 given Capacitor_SMD:C_0603"));
    CHECK(given.lineWith("  C1, C2").text().ends_with("  Capacitor_SMD:C_0603 *"));
    CHECK(given.selected().find("Device:C") != std::string::npos);

    // Esc gives none; End and Home go to the ends.
    const Recorded back = runOpened(picking.source, onAll + std::string(down) + std::string(escape));
    CHECK(!back.shows("Capacitor_SMD:"));
    CHECK(runOpened(picking.source, onAll + std::string(end)).reversed(" Resistor_SMD:R_0603"));
    CHECK(runOpened(picking.source, onAll + std::string(left) + std::string(end)).reversed(" Resistor_SMD"));
}

TEST_CASE("footprint picker: an empty library, and starting at the footprint a row has") {
    Picking picking;
    const Recorded empty = runOpened(picking.source, onAll + std::string(left) + std::string(down) * 3 + std::string(right));
    CHECK(empty.shows("║  Empty (0)\n"));
    CHECK(empty.shows("║  No footprints\n"));
    CHECK(empty.reversed(" Empty"));  // there is nothing to go right to

    Picking resistor;
    const Recorded at = runOpened(resistor.source, std::string(down) + std::string(right) + std::string(down) + "\r");
    CHECK(at.shows("║  Resistor_SMD (2)\n"));
    // In the libraries, at its own; its footprint chosen (on grey) for when Right goes there.
    CHECK(at.reversed(" Resistor_SMD"));
    CHECK(!at.reversed(" R_0603"));
    CHECK(at.lineWith(" R_0603").spans.back().style.background == std::optional(qicad::tool::Rgb{90, 90, 90}));
    // Only the library shown was listed.
    CHECK((*resistor.listed == std::vector<std::string>{"Resistor_SMD"}));
    // Right goes to its footprint.
    CHECK(runOpened(resistor.source, std::string(down) + std::string(right) + std::string(down) + "\r" + std::string(right)).reversed(" R_0603"));
}

TEST_CASE("footprint assigner: w saves the footprints given, and only those") {
    using qicad::tool::FootprintChange;
    Picking picking;
    auto saves = std::make_shared<std::vector<std::vector<FootprintChange>>>();
    picking.source.save = [saves](const std::vector<FootprintChange>& changes) -> qicad::Result<std::string> {
        saves->push_back(changes);
        return std::string("Saved them");
    };
    // Given, not yet saved: marked so.
    const Recorded given = runOpened(picking.source, "\r\r\r");
    CHECK(given.shows("·  not saved"));
    CHECK(given.lineWith("  C1, C2").text().ends_with("  Capacitor_SMD:C_0402 *"));
    CHECK(saves->empty());

    const Recorded saved = runOpened(picking.source, "\r\r\rw");
    REQUIRE(saves->size() == 1);
    CHECK((saves->front() == std::vector<FootprintChange>{{"C1", "Capacitor_SMD:C_0402"}, {"C2", "Capacitor_SMD:C_0402"}}));
    CHECK(saved.shows(" Saved them\n"));
    CHECK(!saved.shows("not saved"));
    CHECK(saved.lineWith("  C1, C2").text().ends_with("  Capacitor_SMD:C_0402  "));

    // Saving again saves only what changed since.
    saves->clear();
    runOpened(picking.source, "\r\r\rw" + std::string(down) + std::string(right) + std::string(down) + "\r\r" + std::string(up) + "\rw");
    REQUIRE(saves->size() == 2);
    CHECK((saves->back() == std::vector<FootprintChange>{{"R1", "Resistor_SMD:R_0402"}}));
    CHECK(runOpened(picking.source, "w").shows(" Nothing has changed to save\n"));
}

TEST_CASE("footprint assigner: quitting asks whether to save what is not saved") {
    using qicad::tool::FootprintChange;
    Picking picking;
    auto saves = std::make_shared<int>(0);
    auto fail = std::make_shared<bool>(false);
    picking.source.save = [saves, fail](const std::vector<FootprintChange>&) -> qicad::Result<std::string> {
        if (*fail) {
            return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument, "the disk is full"});
        }
        ++*saves;
        return std::string("Saved");
    };
    const auto runFor = [&](std::string keys, bool& unsaved) {
        Recorded screen;
        qicad::tool::ScriptedKeys scripted("\x1b[C\x1b[B" + std::move(keys));
        unsaved = qicad::tool::runFootprintAssigner(picking.source, scripted, screen);
        return screen;
    };
    bool unsaved = false;
    // Nothing given: q quits at once.
    runFor("q" + std::string(down), unsaved);
    CHECK(!unsaved);

    const Recorded asking = runFor("\r\r\rq", unsaved);
    CHECK(asking.shows("Save the footprints given before quitting? (y/n)"));
    runFor("\r\r\rqn", unsaved);
    CHECK(unsaved);
    CHECK_EQ(*saves, 0);
    runFor("\r\r\rqy" + std::string(down), unsaved);
    CHECK(!unsaved);
    CHECK_EQ(*saves, 1);
    const Recorded stayed = runFor("\r\r\r" + std::string(escape) + std::string(escape) + std::string(down), unsaved);
    CHECK(stayed.shows("not saved"));
    CHECK(stayed.selected().find("Resistors (R)") != std::string::npos);

    // A save that fails says why, and stays.
    *fail = true;
    const Recorded failed = runFor("\r\r\rqy", unsaved);
    CHECK(failed.shows(" Not saved: the disk is full\n"));
    CHECK(unsaved);
    CHECK(failed.lineWith("Not saved").spans.front().style.foreground.has_value());
}

TEST_CASE("footprint assigner: :w, :q, :q! and :wq, as in vi") {
    using qicad::tool::FootprintChange;
    Picking picking;
    auto saves = std::make_shared<int>(0);
    auto fail = std::make_shared<bool>(false);
    picking.source.save = [saves, fail](const std::vector<FootprintChange>&) -> qicad::Result<std::string> {
        if (*fail) {
            return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument, "the disk is full"});
        }
        ++*saves;
        return std::string("Saved");
    };
    const auto runFor = [&](std::string keys, bool& unsaved) {
        Recorded screen;
        qicad::tool::ScriptedKeys scripted("\x1b[C\x1b[B" + std::move(keys));
        unsaved = qicad::tool::runFootprintAssigner(picking.source, scripted, screen);
        return screen;
    };
    // Whether it quit: a Down after the command would have moved on to the resistors.
    const auto quit = [](const Recorded& screen) { return screen.selected().find("Resistors (R)") == std::string::npos; };
    const std::string given = "\r\r\r";
    bool unsaved = false;

    // :q with nothing to save quits; with something, says so and stays.
    CHECK(quit(runFor(":q\r" + std::string(down), unsaved)));
    const Recorded refused = runFor(given + ":q\r" + std::string(down), unsaved);
    CHECK(!quit(refused));
    CHECK(runFor(given + ":q\r", unsaved).shows(" Not saved: write :wq to save and quit, :q! to quit without saving\n"));
    CHECK(refused.shows("not saved"));

    // :q! quits without saving.
    CHECK(quit(runFor(given + ":q!\r" + std::string(down), unsaved)));
    CHECK(unsaved);
    CHECK_EQ(*saves, 0);

    // :w saves and stays; :wq saves and quits.
    const Recorded written = runFor(given + ":w\r" + std::string(down), unsaved);
    CHECK(!quit(written));
    CHECK(!written.shows("not saved"));
    CHECK_EQ(*saves, 1);
    CHECK(quit(runFor(given + ":wq\r" + std::string(down), unsaved)));
    CHECK(!unsaved);
    CHECK_EQ(*saves, 2);
    CHECK(quit(runFor(":wq\r" + std::string(down), unsaved)));  // nothing to save

    // A :wq whose save fails says why, and stays.
    *fail = true;
    const Recorded failed = runFor(given + ":wq\r" + std::string(down), unsaved);
    CHECK(!quit(failed));
    CHECK(runFor(given + ":wq\r", unsaved).shows(" Not saved: the disk is full\n"));
    CHECK(unsaved);
}

TEST_CASE("footprint assigner: sections by reference letters, folded at first") {
    Picking picking;
    Picking more;
    more.source.components.push_back(AssignableComponent{"U1", "MCU:STM32", {}, {}});
    more.source.components.push_back(AssignableComponent{"XYZ1", "Odd:Thing", {}, {}});
    more.source.components.push_back(AssignableComponent{"CN1", "Device:C_Network04", {}, {}});
    // In order of their names, not their letters.
    const Recorded named = run(more.source, "");
    CHECK(named.shows("▸ Capacitor networks (CN)  ·  1 component in 1 row"));
    CHECK(named.text().find("Capacitor networks") < named.text().find("Capacitors (C)"));
    CHECK(named.text().find("Capacitors (C)") < named.text().find("Integrated circuits (U)"));
    CHECK(named.text().find("Integrated circuits (U)") < named.text().find("Resistors (R)"));
    CHECK(named.text().find("Resistors (R)") < named.text().find("XYZ"));
    CHECK(named.selected().starts_with("▸ Capacitor networks"));
    const Recorded folded = run(picking.source, "");
    CHECK(folded.shows("▸ Capacitors (C)  ·  2 components in 1 row"));
    CHECK(folded.shows("\n▸ Resistors (R)  ·  1 component in 1 row"));
    CHECK(named.shows("\n▸ Integrated circuits (U)  ·  1 component in 1 row"));
    CHECK(named.shows("\n▸ XYZ  ·  1 component in 1 row"));
    CHECK(!folded.shows("C1, C2"));
    CHECK(folded.selected().starts_with("▸ Capacitors"));
    CHECK(folded.lineWith("Capacitors").text().ends_with("0 of 2 with footprints  "));
    CHECK(everySpan(folded.lineWith("Capacitors"), [](const qicad::tool::SpanStyle& style) { return style.reverse; }));
    // Every component of a section with a footprint: on green (shaded, as the second section).
    CHECK(everySpan(folded.lineWith("Resistors"), [](const qicad::tool::SpanStyle& style) { return style.background == qicad::tool::Rgb{46, 86, 56}; }));

    // Right unfolds, and again goes in; Left goes up, and again folds.
    const Recorded unfolded = run(picking.source, std::string(right));
    CHECK(unfolded.shows("▾ Capacitors (C)  ·  2 components in 1 row"));
    CHECK(unfolded.shows("    symbol = Device:C\n      C1, C2\n▸ Resistors (R)"));
    CHECK(unfolded.selected().starts_with("▾ Capacitors"));
    CHECK(run(picking.source, std::string(right) * 2).selected() == "    symbol = Device:C");
    CHECK(run(picking.source, std::string(right) * 2 + std::string(left)).selected().starts_with("▾ Capacitors"));
    CHECK(!run(picking.source, std::string(right) * 2 + std::string(left) * 2).shows("C1, C2"));

    // Down passes over a folded section's rows, to the next header.
    CHECK(run(picking.source, std::string(down)).selected().starts_with("▸ Resistors"));
    CHECK(run(picking.source, std::string(right) + std::string(down) * 2).selected().starts_with("▸ Resistors"));
}

TEST_CASE("footprint assigner: Return on a section fills the screen with it") {
    Picking picking;
    const Recorded alone = run(picking.source, std::string(down) + "\r");
    CHECK(alone.shows("▾ Resistors (R)  ·  1 component in 1 row"));
    CHECK(alone.shows("  R1"));
    CHECK(!alone.shows("Capacitors"));
    CHECK(alone.selected().starts_with("▾ Resistors"));
    CHECK(alone.shows("Esc all sections"));

    // Its rows are chosen as ever; Esc goes back to every section, as they were.
    CHECK(run(picking.source, std::string(down) + "\r" + std::string(down) + "\r").shows("Footprint for R1"));
    const Recorded back = run(picking.source, std::string(down) + "\r" + std::string(escape));
    CHECK(back.shows("▸ Capacitors (C)"));
    CHECK(back.shows("▸ Resistors (R)"));
    CHECK(back.selected().starts_with("▸ Resistors"));
    // Esc again quits.
    Recorded screen;
    qicad::tool::ScriptedKeys scripted(std::string(down) + "\r" + std::string(escape) * 2 + std::string(up));
    qicad::tool::runFootprintAssigner(picking.source, scripted, screen);
    CHECK(screen.selected().starts_with("▸ Resistors"));
}

TEST_CASE("footprint picker: opens on the library a row's references are likely in") {
    CHECK((std::vector<std::string_view>(std::from_range, qicad::tool::likelyLibraries("C")) ==
           std::vector<std::string_view>{"Capacitor_SMD", "Capacitor_THT", "Capacitor_Tantalum_SMD"}));
    CHECK(qicad::tool::likelyLibraries("R").front() == "Resistor_SMD");
    CHECK(qicad::tool::likelyLibraries("CN").front() == "Capacitor_SMD");
    CHECK(qicad::tool::likelyLibraries("XYZ").empty());

    // C: Capacitor_SMD, the first of its likely libraries there is.
    Picking picking;
    const Recorded capacitors = runOpened(picking.source, "\r");
    CHECK(capacitors.shows("║  Capacitor_SMD (3)\n"));
    // In the libraries' column.
    CHECK(capacitors.reversed(" Capacitor_SMD"));
    CHECK(!capacitors.reversed(" C_0402"));
    // Only the second there: matched whatever its case.
    picking.source.catalogue.libraries = {"Resistor_SMD", "capacitor_THT", "Empty"};
    CHECK(runOpened(picking.source, "\r").shows("║  capacitor_THT (1)\n"));
    // None there: All.
    picking.source.catalogue.libraries = {"Resistor_SMD", "Empty"};
    CHECK(runOpened(picking.source, "\r").shows("║  All footprints (2)\n"));
    // A row with a footprint still opens at it.
    CHECK(run(picking.source, std::string(down) + std::string(right) + std::string(down) + "\r" + std::string(right)).reversed(" R_0603"));
}

namespace {
    /// What likelyFootprint() gives a kind of these fields, its quantity field `primary`.
    std::string likely(std::string_view prefix, std::vector<qicad::tool::FieldValue> fields, std::string primary) {
        const qicad::tool::ComponentKind kind{"Device:X", std::move(fields), std::move(primary), {}, {}};
        return qicad::tool::likelyFootprint(prefix, kind).value_or("none");
    }
    std::string capacitor(std::string capacitance, std::string voltage) {
        return likely("C", {{"Capacitance", std::move(capacitance)}, {"Voltage", std::move(voltage)}}, "Capacitance");
    }
}  // namespace

TEST_CASE("likely footprints: capacitors by capacitance and voltage") {
    CHECK(capacitor("100nF", "3.3V") == "Capacitor_SMD:C_0201_0603Metric");
    CHECK(capacitor("1µF", "3.3V") == "Capacitor_SMD:C_0402_1005Metric");
    CHECK(capacitor("1µF", "100V") == "Capacitor_SMD:C_0805_2012Metric");
    CHECK(capacitor("100nF", "100V") == "Capacitor_SMD:C_0603_1608Metric");
    CHECK(capacitor("100nF", "50V") == "Capacitor_SMD:C_0402_1005Metric");
    CHECK(capacitor("10µF", "25V") == "Capacitor_SMD:C_0805_2012Metric");
    CHECK(capacitor("100µF", "6.3V") == "Capacitor_SMD:C_1210_3225Metric");
    // A rating exactly a row's is in that row; past the last, none.
    CHECK(capacitor("220nF", "6.3V") == "Capacitor_SMD:C_0201_0603Metric");
    CHECK(capacitor("1nF", "3kV") == "none");
    CHECK(capacitor("1F", "3.3V") == "none");
    // From the Value, read as quantities; no voltage: the least rating.
    CHECK(likely("C", {{"Value", "100nF, 100V"}}, "Capacitance") == "Capacitor_SMD:C_0603_1608Metric");
    CHECK(likely("C", {{"Value", "4.7µF"}}, "Capacitance") == "Capacitor_SMD:C_0402_1005Metric");
    CHECK(likely("C", {{"Value", "C"}}, "Capacitance") == "none");
    CHECK(likely("C", {{"Capacitance", "1µF"}, {"rated voltage", "100V"}}, "Capacitance") == "Capacitor_SMD:C_0805_2012Metric");
    // Only C, R and L.
    CHECK(likely("CN", {{"Value", "100nF"}}, "Capacitance") == "none");
}

TEST_CASE("likely footprints: resistors by resistance and power, inductors by inductance and current") {
    CHECK(likely("R", {{"Value", "10k"}}, "Resistance") == "Resistor_SMD:R_0201_0603Metric");
    CHECK(likely("R", {{"Value", "10k, 0.1W"}}, "Resistance") == "Resistor_SMD:R_0603_1608Metric");
    CHECK(likely("R", {{"Resistance", "4k7"}, {"Power", "250mW"}}, "Resistance") == "Resistor_SMD:R_1206_3216Metric");
    CHECK(likely("R", {{"Value", "0"}}, "Resistance") == "Resistor_SMD:R_0201_0603Metric");
    CHECK(likely("R", {{"Value", "100m"}}, "Resistance") == "Resistor_SMD:R_0603_1608Metric");
    CHECK(likely("R", {{"Value", "5m, 1W"}}, "Resistance") == "Resistor_SMD:R_2512_6332Metric");
    CHECK(likely("R", {{"Value", "10k, 5W"}}, "Resistance") == "none");

    CHECK(likely("L", {{"Value", "10nH"}}, "Inductance") == "Inductor_SMD:L_0201_0603Metric");
    CHECK(likely("L", {{"Value", "1µH, 1A"}}, "Inductance") == "Inductor_SMD:L_0805_2012Metric");
    CHECK(likely("L", {{"Inductance", "2.2µH"}, {"Current", "500mA"}}, "Inductance") == "Inductor_SMD:L_0805_2012Metric");
    CHECK(likely("L", {{"Value", "100µH, 2A"}}, "Inductance") == "none");
}

TEST_CASE("footprint picker: opens at the footprint a row is likely to have") {
    Picking picking;
    picking.source.components = {
        AssignableComponent{"C1", "Device:C", {{"Value", "100nF, 50V"}}, {}},
        AssignableComponent{"C2", "Device:C", {{"Value", "1µF, 100V"}}, {}},
        AssignableComponent{"R1", "Device:R", {{"Value", "10k"}}, {}},
    };
    picking.source.catalogue.libraries = {"Capacitor_SMD", "Capacitor_THT"};
    picking.source.catalogue.footprints = [](const std::string& nickname) -> std::vector<std::string> {
        if (nickname == "Capacitor_SMD") {
            return {"C_0201_0603Metric", "C_0402_1005Metric", "C_0603_1608Metric", "C_0805_2012Metric"};
        }
        return {"C_Disc_D3.0mm"};
    };
    const Recorded first = runOpened(picking.source, "\r");
    CHECK(first.reversed(" Capacitor_SMD"));
    CHECK(first.lineWith(" C_0402_1005Metric").spans.back().style.background == std::optional(qicad::tool::Rgb{90, 90, 90}));
    CHECK(runOpened(picking.source, std::string(down) + "\r" + std::string(right)).reversed(" C_0805_2012Metric"));
    // Kinds likely to have different footprints, grouped: only the library.
    const Recorded grouped = runOpened(picking.source, " " + std::string(down) + " g\r" + std::string(right));
    CHECK(grouped.reversed(" C_0201_0603Metric"));
    // Its library not there: the first likely library that is (none here: All).
    CHECK(run(picking.source, std::string(down) + std::string(right) + std::string(down) + "\r").shows("║  All footprints"));
}

namespace {
    /// likely(), of symbol `symbol`, mounted as `mounting`.
    std::string likelyAs(qicad::tool::Mounting mounting, std::string_view prefix, std::string symbol, std::string value, std::string primary) {
        const qicad::tool::ComponentKind kind{std::move(symbol), {{"Value", std::move(value)}}, std::move(primary), {}, {}};
        return qicad::tool::likelyFootprint(prefix, kind, mounting).value_or("none");
    }
    constexpr auto smd = qicad::tool::Mounting::SurfaceMount;
    constexpr auto tht = qicad::tool::Mounting::ThroughHole;
}  // namespace

TEST_CASE("likely footprints: electrolytics, and through hole") {
    // Polarised capacitors are electrolytic: vertical cans, surface mounted.
    CHECK(likelyAs(smd, "C", "Device:C_Polarized", "100µF, 16V", "Capacitance") == "Capacitor_SMD:CP_Elec_6.3x5.4");
    CHECK(likelyAs(smd, "C", "Device:CP", "10µF, 50V", "Capacitance") == "Capacitor_SMD:CP_Elec_6.3x5.4");
    CHECK(likelyAs(smd, "C", "Device:CP_Small", "1000µF, 25V", "Capacitor") != "none");
    CHECK(likelyAs(smd, "C", "Device:C_Polarized_Small", "1000µF, 25V", "Capacitance") == "Capacitor_SMD:CP_Elec_12.5x13.5");
    CHECK(likelyAs(smd, "C", "Device:C_Polarized", "47µF, 400V", "Capacitance") == "none");
    // Radial cans through hole.
    CHECK(likelyAs(tht, "C", "Device:C_Polarized", "100µF, 16V", "Capacitance") == "Capacitor_THT:CP_Radial_D5.0mm_P2.00mm");
    CHECK(likelyAs(tht, "C", "Device:CP", "470µF, 35V", "Capacitance") == "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm");
    CHECK(likelyAs(tht, "C", "Device:CP", "47µF, 450V", "Capacitance") == "none");
    // Ceramics through hole: discs.
    CHECK(likelyAs(tht, "C", "Device:C", "100nF", "Capacitance") == "Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm");
    CHECK(likelyAs(tht, "C", "Device:C", "1µF, 50V", "Capacitance") == "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm");
    CHECK(likelyAs(tht, "C", "Device:C", "4.7nF, 1kV", "Capacitance") == "Capacitor_THT:C_Disc_D7.5mm_W5.0mm_P5.00mm");
    // Resistors through hole: axial, ¼W DIN 0207 the least.
    CHECK(likelyAs(tht, "R", "Device:R", "10k", "Resistance") == "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal");
    CHECK(likelyAs(tht, "R", "Device:R", "10k, 0.5W", "Resistance") == "Resistor_THT:R_Axial_DIN0309_L9.0mm_D3.2mm_P12.70mm_Horizontal");
    CHECK(likelyAs(tht, "R", "Device:R", "0.22, 2W", "Resistance") == "Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal");
    CHECK(likelyAs(tht, "R", "Device:R", "10k, 5W", "Resistance") == "none");
    // No inductors through hole.
    CHECK(likelyAs(tht, "L", "Device:L", "10µH", "Inductance") == "none");
}

TEST_CASE("footprint picker: mounted through hole when most footprints given are") {
    Picking picking;
    picking.source.components = {
        AssignableComponent{"R1", "Device:R", {{"Value", "10k"}}, {}},
        AssignableComponent{"R2", "Device:R", {{"Value", "1k"}}, "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"},
        AssignableComponent{"L1", "Device:L", {{"Value", "10µH"}}, {}},
    };
    picking.source.catalogue.libraries = {"Resistor_SMD", "Resistor_THT", "Inductor_SMD", "Inductor_THT"};
    picking.source.catalogue.footprints = [](const std::string& nickname) -> std::vector<std::string> {
        if (nickname == "Resistor_THT") {
            return {"R_Axial_DIN0204_L3.6mm_D1.6mm_P7.62mm_Horizontal", "R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"};
        }
        return {"X"};
    };
    // Sections by name: Inductors, then Resistors (R1, then R2 with its footprint).
    const std::string toResistors = std::string(down) + std::string(right) + std::string(down);
    const Recorded resistor = run(picking.source, toResistors + "\r" + std::string(right));
    CHECK(resistor.shows("║  Resistor_THT (2)\n"));
    CHECK(resistor.reversed(" R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"));
    // An inductor has none through hole: its likely libraries, through hole first.
    const Recorded inductor = run(picking.source, std::string(right) + std::string(down) + "\r");
    CHECK(inductor.shows("║  Inductor_THT (1)\n"));

    // Mostly surface mounted: as before.
    picking.source.components[1].footprint = "Resistor_SMD:R_0402_1005Metric";
    CHECK(run(picking.source, toResistors + "\r").shows("║  Resistor_SMD (1)\n"));
}

TEST_CASE("likely footprints: tantalum capacitors and ferrite beads") {
    using qicad::tool::ComponentKind;
    using qicad::tool::likelyFootprint;
    // Tantalum, by a field or the symbol saying so; before electrolytic.
    const ComponentKind typed{"Device:C_Polarized", {{"Value", "10µF, 16V"}, {"Dielectric", "Tantalum"}}, "Capacitance", {}, {}};
    CHECK(likelyFootprint("C", typed).value_or("none") == "Capacitor_Tantalum_SMD:CP_EIA-3528-21_Kemet-B");
    CHECK(likelyFootprint("C", typed, tht).value_or("none") == "Capacitor_THT:CP_Radial_Tantal_D5.0mm_P2.50mm");
    CHECK(likelyAs(smd, "C", "Device:C_Tantalum", "100µF, 10V", "Capacitance") == "Capacitor_Tantalum_SMD:CP_EIA-6032-28_Kemet-C");
    CHECK(likelyAs(smd, "C", "Device:C_Polarized", "1µF, 16V", "Capacitance") == "Capacitor_SMD:CP_Elec_4x5.4");
    CHECK(likelyAs(smd, "C", "Mine:TANTALUM_CAP", "1µF", "Capacitance") == "Capacitor_Tantalum_SMD:CP_EIA-2012-12_Kemet-R");
    CHECK(likelyAs(smd, "C", "Device:C_Tantalum", "47µF, 50V", "Capacitance") == "none");

    // Ferrite beads, by impedance and current.
    CHECK(likelyAs(smd, "FB", "Device:FerriteBead", "600R@100MHz", "") == "Inductor_SMD:L_0201_0603Metric");
    CHECK(likelyAs(smd, "FB", "Device:FerriteBead", "600Ω @ 100MHz, 1A", "") == "Inductor_SMD:L_0603_1608Metric");
    CHECK(likelyAs(smd, "FB", "Device:FerriteBead", "120, 3A", "") == "Inductor_SMD:L_0603_1608Metric");
    const ComponentKind fielded{"Device:FerriteBead", {{"Value", "FB"}, {"Impedance", "1k"}, {"Rated Current", "1A"}}, "", {}, {}};
    CHECK(likelyFootprint("FB", fielded).value_or("none") == "Inductor_SMD:L_0805_2012Metric");
    CHECK(likelyAs(smd, "FB", "Device:FerriteBead", "BLM18", "") == "none");
    CHECK(likelyAs(tht, "FB", "Device:FerriteBead", "600R", "") == "none");
}

TEST_CASE("footprint picker: another library looks up the footprint likely there") {
    Picking picking;
    picking.source.components = {
        AssignableComponent{"C1", "Device:C", {{"Value", "1µF, 100V"}}, {}},
        AssignableComponent{"C2", "Device:C", {{"Value", "1µF, 100V"}}, "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm"},
        // The board mostly surface mounted.
        AssignableComponent{"R1", "Device:R", {{"Value", "1k"}}, "Resistor_SMD:R_0402_1005Metric"},
        AssignableComponent{"R2", "Device:R", {{"Value", "1k"}}, "Resistor_SMD:R_0402_1005Metric"},
    };
    picking.source.catalogue.libraries = {"Capacitor_SMD", "Capacitor_THT", "Capacitor_Tantalum_SMD"};
    picking.source.catalogue.footprints = [](const std::string& nickname) -> std::vector<std::string> {
        if (nickname == "Capacitor_SMD") {
            return {"C_0402_1005Metric", "C_0603_1608Metric", "C_0805_2012Metric", "CP_Elec_4x5.4"};
        }
        if (nickname == "Capacitor_THT") {
            return {"C_Disc_D3.0mm_W1.6mm_P2.50mm", "C_Disc_D5.0mm_W2.5mm_P5.00mm", "C_Disc_D7.5mm_W5.0mm_P5.00mm"};
        }
        return {"CP_EIA-3216-18_Kemet-A", "CP_EIA-3528-21_Kemet-B", "CP_EIA-6032-28_Kemet-C", "CP_EIA-7343-31_Kemet-D"};
    };
    // Libraries: All, Capacitor_SMD, Capacitor_Tantalum_SMD, Capacitor_THT.  C1 opens at 0805.
    const auto chosenIn = [](const Recorded& screen, std::string_view name) {
        const auto line = screen.lineWith(std::string(" ") + std::string(name));
        return !line.spans.empty() && line.spans.back().style.background == std::optional(qicad::tool::Rgb{90, 90, 90});
    };
    CHECK(chosenIn(runOpened(picking.source, "\r"), "C_0805_2012Metric"));
    // Through hole: the disc for 1µF 100V; back: 0805 again.
    CHECK(chosenIn(runOpened(picking.source, "\r" + std::string(down) * 2), "C_Disc_D7.5mm_W5.0mm_P5.00mm"));
    CHECK(chosenIn(runOpened(picking.source, "\r" + std::string(down) * 2 + std::string(up) * 2), "C_0805_2012Metric"));
    // Tantalum: its case for 1µF 100V there is none, so the first; All: by library ID.
    CHECK(chosenIn(runOpened(picking.source, "\r" + std::string(down)), "CP_EIA-3216-18_Kemet-A"));
    CHECK(chosenIn(runOpened(picking.source, "\r" + std::string(up)), "Capacitor_SMD:C_0805_2012Metric"));

    // A row with a footprint: it, in its library; the likely one in others.
    const std::string toC2 = std::string(down);
    CHECK(chosenIn(runOpened(picking.source, toC2 + "\r"), "C_Disc_D5.0mm_W2.5mm_P5.00mm"));
    CHECK(chosenIn(runOpened(picking.source, toC2 + "\r" + std::string(up) * 2), "C_0805_2012Metric"));
}

TEST_CASE("likely footprints: in a library") {
    using qicad::tool::likelyFootprintIn;
    const qicad::tool::ComponentKind ceramic{"Device:C", {{"Value", "10µF, 16V"}}, "Capacitance", {}, {}};
    CHECK(likelyFootprintIn("C", ceramic, "Capacitor_SMD").value_or("none") == "Capacitor_SMD:C_0805_2012Metric");
    CHECK(likelyFootprintIn("C", ceramic, "capacitor_tht").value_or("none") == "Capacitor_THT:C_Disc_D10.0mm_W2.5mm_P5.00mm");
    // Another dielectric's, where its own has none.
    CHECK(likelyFootprintIn("C", ceramic, "Capacitor_Tantalum_SMD").value_or("none") == "Capacitor_Tantalum_SMD:CP_EIA-3528-21_Kemet-B");
    const qicad::tool::ComponentKind electrolytic{"Device:CP", {{"Value", "10µF, 16V"}}, "Capacitance", {}, {}};
    CHECK(likelyFootprintIn("C", electrolytic, "Capacitor_SMD").value_or("none") == "Capacitor_SMD:CP_Elec_4x5.4");
    CHECK(likelyFootprintIn("C", electrolytic, "Resistor_SMD").value_or("none") == "none");
}

TEST_CASE("nearest names: as typed, else as near as can be") {
    using qicad::tool::nearestName;
    const std::vector<std::string> sizes{"C_0201", "C_0402", "C_0603", "C_0805", "C_1206", "C_1210"};
    CHECK(nearestName(sizes, "C_122") == 5);
    CHECK(nearestName(sizes, "C_12") == 4);
    CHECK(nearestName(sizes, "c_0805") == 3);
    CHECK(nearestName(sizes, "C_06") == 2);
    CHECK(nearestName(sizes, "C_07") == 2);   // 6 and 8 equally near: the first
    CHECK(nearestName(sizes, "C_09") == 3);
    CHECK(nearestName(sizes, "C_3") == 4);    // past the last: 1 is the nearest, its first
    CHECK(nearestName(sizes, "Z") == 0);
    CHECK(nearestName(sizes, "") == 0);
    CHECK(nearestName(std::vector<std::string>{}, "C") == 0);
    CHECK(nearestName(sizes, "C_12067") == 4);
}

TEST_CASE("footprint picker: typing finds a library or a footprint") {
    Picking picking;
    picking.source.catalogue.footprints = [](const std::string& nickname) -> std::vector<std::string> {
        if (nickname == "Capacitor_SMD") {
            return {"C_0201", "C_0402", "C_0603", "C_0805", "C_1206", "C_1210"};
        }
        return {"X_1", "X_2"};
    };
    // Libraries: All, Capacitor_SMD, capacitor_THT, Empty, Resistor_SMD.
    const Recorded library = runOpened(picking.source, "\rres");
    CHECK(library.reversed(" Resistor_SMD"));
    // Nothing said of it at the bottom.
    CHECK(library.shows(" ↑↓ choose  ←→ libraries or footprints  ⏎ pick  Esc back"));
    CHECK(!library.shows("res  "));
    CHECK(runOpened(picking.source, "\rcapacitor_t").reversed(" capacitor_THT"));
    // Backspace finds again with less; Esc stops finding, and again leaves.
    CHECK(runOpened(picking.source, "\rcapacitor_t\x7f").reversed(" Capacitor_SMD"));
    const Recorded stopped = runOpened(picking.source, "\rres" + std::string(escape));
    CHECK(stopped.reversed(" Resistor_SMD"));
    // A key not typing starts afresh.
    CHECK(runOpened(picking.source, "\rres" + std::string(up) + "e").reversed(" Empty"));

    // In the footprints.
    const std::string footprints = "\r" + std::string(left) + std::string(home) + std::string(down) + std::string(right);
    CHECK(runOpened(picking.source, footprints + "C_122").reversed(" C_1210"));
    CHECK(runOpened(picking.source, footprints + "c_08").reversed(" C_0805"));
    // Picked as ever.
    CHECK(runOpened(picking.source, footprints + "C_122\r").shows("C1, C2 given Capacitor_SMD:C_1210"));
}

TEST_CASE("nearest names: footprints without their library") {
    using qicad::tool::nearestName;
    const std::vector<std::string> all{"Capacitor_SMD:C_0402", "Capacitor_SMD:C_0603", "Resistor_SMD:R_0402", "Resistor_SMD:R_0603"};
    CHECK(nearestName(all, "R_06", true) == 3);
    CHECK(nearestName(all, "R_06") == 2);  // only by library ID: `R` agrees, no further
    CHECK(nearestName(all, "Resistor_SMD:R_04", true) == 2);
    CHECK(nearestName(all, "C_07", true) == 1);
}

TEST_CASE("footprint picker: in All, typing finds footprints by name alone; a second's pause starts afresh") {
    Picking picking;
    // Footprints of All: Capacitor_SMD:C_0402, C_0603, C_0805, capacitor_THT:C_Disc_D3.0mm, Resistor_SMD:R_0402, R_0603.
    const std::string all = "\r" + std::string(left) + std::string(home) + std::string(right);
    CHECK(runOpened(picking.source, all + "R_06").reversed(" Resistor_SMD:R_0603"));
    CHECK(runOpened(picking.source, all + "resistor_smd:r_04").reversed(" Resistor_SMD:R_0402"));

    // A clock that moves on by `step` each time it is read: each key typed reads it once.
    const auto pausing = [](std::chrono::milliseconds step) {
        return [at = std::chrono::steady_clock::time_point{}, step]() mutable { return at += step; };
    };
    const auto runTimed = [&](std::string keys, std::chrono::milliseconds step) {
        Recorded screen;
        qicad::tool::ScriptedKeys scripted("\x1b[C\x1b[B" + std::move(keys));
        qicad::tool::runFootprintAssigner(picking.source, scripted, screen, pausing(step));
        return screen;
    };
    // Typed within a second: one name; with longer between, each key afresh.
    CHECK(runTimed(all + "R_06", std::chrono::milliseconds(900)).reversed(" Resistor_SMD:R_0603"));
    CHECK(runTimed(all + "R_06", std::chrono::milliseconds(1100)).reversed(" Resistor_SMD:R_0603") == false);
    CHECK(runTimed(all + "R_06", std::chrono::milliseconds(1100)).reversed(" Capacitor_SMD:C_0402"));  // "6" alone: nearest `c`, of the first
}

TEST_CASE("footprint picker: what typing finds is shown in the middle") {
    Picking picking;
    picking.source.catalogue.libraries = {"Many"};
    picking.source.catalogue.footprints = [](const std::string&) {
        std::vector<std::string> names;
        for (int i = 0; i < 100; ++i) {
            names.push_back(std::format("F_{:03}", i));
        }
        return names;
    };
    // The screen's line of the one holding `text`.
    const auto lineOf = [](const Recorded& screen, std::string_view text) {
        const std::string all = screen.text();
        const std::size_t at = all.find(text);
        return at == std::string::npos ? -1 : static_cast<int>(std::ranges::count(all.substr(0, at), '\n'));
    };
    // 40 lines: the title, a rule, the headings, 35 rows from line 3, two at the bottom.
    const std::string footprints = "\r" + std::string(left) + std::string(home) + std::string(down) + std::string(right);
    const Recorded middle = runOpened(picking.source, footprints + "F_050");
    CHECK(middle.reversed(" F_050"));
    CHECK(lineOf(middle, " F_050") == 3 + 17);
    // Near the start and the end: as near the middle as there are rows.
    CHECK(lineOf(runOpened(picking.source, footprints + "F_005"), " F_005") == 3 + 5);
    CHECK(lineOf(runOpened(picking.source, footprints + "F_098"), " F_098") == 3 + 33);
    // Arrows only keep it shown, as before.
    CHECK(lineOf(runOpened(picking.source, footprints + std::string(down) * 40), " F_040") == 3 + 34);
}

TEST_CASE("footprint picker: a footprint looked up is shown in the middle") {
    Picking picking;
    picking.source.components = {AssignableComponent{"R1", "Device:R", {{"Value", "1k"}}, "Many:F_070"}};
    picking.source.catalogue.libraries = {"Alpha", "Many"};
    picking.source.catalogue.footprints = [](const std::string& nickname) {
        std::vector<std::string> names;
        for (int i = 0; i < (nickname == "Many" ? 100 : 3); ++i) {
            names.push_back(std::format("F_{:03}", i));
        }
        return names;
    };
    const auto lineOf = [](const Recorded& screen, std::string_view text) {
        const std::string all = screen.text();
        const std::size_t at = all.find(text);
        return at == std::string::npos ? -1 : static_cast<int>(std::ranges::count(all.substr(0, at), '\n'));
    };
    // Opened at its own: in the middle.
    const Recorded opened = runOpened(picking.source, "\r");
    CHECK(opened.shows("║  Many (100)\n"));
    CHECK(lineOf(opened, " F_070") == 3 + 17);
    // To Alpha and back, by arrows or by typing: in the middle again.
    CHECK(lineOf(runOpened(picking.source, "\r" + std::string(up) + std::string(down)), " F_070") == 3 + 17);
    CHECK(lineOf(runOpened(picking.source, "\ral" + std::string(escape) + "ma"), " F_070") == 3 + 17);
}

TEST_CASE("likely footprints: none smaller than the smallest package") {
    using qicad::tool::metricSize;
    CHECK(metricSize("0402") == 1005);
    CHECK(metricSize("0201") == 603);
    CHECK(metricSize("1005Metric") == 1005);
    CHECK(metricSize("1608M") == 1608);
    CHECK(!metricSize("0403").has_value());
    CHECK(!metricSize("1005").has_value());  // not imperial, and not said to be metric
    CHECK(!metricSize("big").has_value());

    const auto at = [](std::string_view prefix, std::string value, std::string primary, int smallest) {
        const qicad::tool::ComponentKind kind{"Device:X", {{"Value", std::move(value)}}, std::move(primary), {}, {}};
        return qicad::tool::likelyFootprint(prefix, kind, smd, smallest).value_or("none");
    };
    CHECK(at("C", "100nF, 3.3V", "Capacitance", 0) == "Capacitor_SMD:C_0201_0603Metric");
    CHECK(at("C", "100nF, 3.3V", "Capacitance", 1005) == "Capacitor_SMD:C_0402_1005Metric");
    CHECK(at("C", "100nF, 3.3V", "Capacitance", 1608) == "Capacitor_SMD:C_0603_1608Metric");
    CHECK(at("C", "1µF, 100V", "Capacitance", 1005) == "Capacitor_SMD:C_0805_2012Metric");  // already larger
    CHECK(at("R", "10k", "Resistance", 1005) == "Resistor_SMD:R_0402_1005Metric");
    CHECK(at("L", "10nH", "Inductance", 2012) == "Inductor_SMD:L_0805_2012Metric");
    CHECK(at("FB", "600R", "", 1005) == "Inductor_SMD:L_0402_1005Metric");
    // Tantalum cases by their EIA sizes: R (2012) is smaller than A (3216).
    const qicad::tool::ComponentKind tantalum{"Device:C_Tantalum", {{"Value", "1µF"}}, "Capacitance", {}, {}};
    CHECK(qicad::tool::likelyFootprint("C", tantalum, smd, 3216) == "Capacitor_Tantalum_SMD:CP_EIA-3216-18_Kemet-A");
    // Not chips: as ever.
    const qicad::tool::ComponentKind can{"Device:CP", {{"Value", "10µF, 16V"}}, "Capacitance", {}, {}};
    CHECK(qicad::tool::likelyFootprint("C", can, smd, 6332) == "Capacitor_SMD:CP_Elec_4x5.4");
}

TEST_CASE("footprint assigner: : writes a command, as vi") {
    Picking picking;
    picking.source.components = {AssignableComponent{"C1", "Device:C", {{"Value", "100nF, 3.3V"}}, {}}};
    picking.source.catalogue.libraries = {"Capacitor_SMD"};
    picking.source.catalogue.footprints = [](const std::string&) -> std::vector<std::string> {
        return {"C_0201_0603Metric", "C_0402_1005Metric", "C_0603_1608Metric"};
    };
    // The bar at the bottom, as it is written, the cursor after it.
    const Recorded writing = runOpened(picking.source, ":set small");
    CHECK(writing.text().ends_with(":set small\n") || writing.shows("\n:set small"));
    // Return runs it, saying what came of it.
    const Recorded set = runOpened(picking.source, ":set smallestPackage 0402\r");
    CHECK(set.shows(" Default footprints are 0402 or larger"));
    CHECK(set.shows("↑↓ choose"));
    const auto chosenIn = [](const Recorded& screen, std::string_view name) {
        const auto line = screen.lineWith(std::string(" ") + std::string(name));
        return !line.spans.empty() && line.spans.back().style.background == std::optional(qicad::tool::Rgb{90, 90, 90});
    };
    CHECK(chosenIn(runOpened(picking.source, "\r"), "C_0201_0603Metric"));
    CHECK(chosenIn(runOpened(picking.source, ":set smallestPackage 0402\r\r"), "C_0402_1005Metric"));
    CHECK(chosenIn(runOpened(picking.source, ":set smallestPackage=1608Metric\r\r"), "C_0603_1608Metric"));
    CHECK(chosenIn(runOpened(picking.source, ":set smallestPackage 0603\r:set smallestPackage none\r\r"), "C_0201_0603Metric"));
    CHECK(runOpened(picking.source, ":set smallestPackage 0603\r:set smallestPackage\r").shows(" smallestPackage is 0603"));
    // Mistakes, in red; Esc, or Backspace on nothing, leaves it unrun.
    const Recorded wrong = runOpened(picking.source, ":set smallestPackage huge\r");
    CHECK(wrong.shows(" huge is not a chip size: write one as 0402 or 1005Metric"));
    CHECK(wrong.lineWith("huge is not").spans.front().style.foreground.has_value());
    CHECK(runOpened(picking.source, ":frob\r").shows(" No command frob"));
    CHECK(runOpened(picking.source, ":set colour red\r").shows(" No setting colour"));
    CHECK(chosenIn(runOpened(picking.source, ":set smallestPackage 0402" + std::string(escape) + "\r"), "C_0201_0603Metric"));
    CHECK(runOpened(picking.source, ":s\x7f\x7f").shows("↑↓ choose"));
}

TEST_CASE("footprint assigner: Space marks rows to give one footprint") {
    Picking picking;
    // Rows: C1, C2 (Capacitors); R1 (Resistors, with Resistor_SMD:R_0603).
    const std::string toR1 = std::string(down) + std::string(right) + std::string(down);
    const Recorded marking = runOpened(picking.source, " " + toR1);
    CHECK(marking.shows("* symbol = Device:C"));
    CHECK(marking.shows("  symbol = Device:R"));
    CHECK(marking.shows("Space mark  ⏎ footprint for those marked  g group them  Esc cancel"));
    CHECK(runOpened(picking.source, " " + toR1 + " ").shows("* symbol = Device:R"));
    CHECK(!runOpened(picking.source, " " + toR1 + "  ").shows("* symbol = Device:R"));

    // Return: the picker, for every row marked; their footprints differ: All.
    const Recorded picker = runOpened(picking.source, " " + toR1 + " \r");
    CHECK(picker.shows("Footprint for C1, C2, R1\n"));
    CHECK(picker.shows("║  All footprints (6)\n"));
    const Recorded given = runOpened(picking.source, " " + toR1 + " \r\r\r");
    CHECK(given.shows(" C1, C2, R1 given Capacitor_SMD:C_0402"));
    CHECK(!given.shows("* symbol"));
    CHECK(given.lineWith("  R1").text().ends_with("  Capacitor_SMD:C_0402 *"));

    // Rows of one footprint likely open at it; Esc in the picker goes back to the marks.
    picking.source.components[2].footprint.clear();
    picking.source.components.push_back(AssignableComponent{"C3", "Device:C", {{"Value", "1µF"}}, {}});
    const Recorded back = runOpened(picking.source, " " + std::string(down) + " \r" + std::string(escape));
    CHECK(back.shows("* symbol = Device:C  |  Value = 100nF"));
    CHECK(back.shows("* symbol = Device:C  |  Value = 1µF"));
    // Esc while marking: no marks.
    CHECK(!runOpened(picking.source, " " + std::string(escape)).shows("* symbol"));
    // Nothing marked: said so.
    CHECK(runOpened(picking.source, "  \r").shows(" Mark rows with Space first"));
}

TEST_CASE("footprint assigner: Space on a row starts marking") {
    Picking picking;
    const std::string toR1 = std::string(down) + std::string(right) + std::string(down);
    const Recorded marking = runOpened(picking.source, " ");
    CHECK(marking.shows("  * symbol = Device:C"));
    // On to another row: marked, and Return opens the picker for both.
    CHECK(runOpened(picking.source, " " + toR1 + " \r").shows("Footprint for C1, C2, R1\n"));
    // Space again unmarks.
    CHECK(!runOpened(picking.source, "  ").shows("* symbol"));
    // On a section's header, nothing.
    CHECK(run(picking.source, " ").shows("↑↓ choose  → unfold"));
}
