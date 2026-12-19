/// @file
/// The settings menu of `qicad boardSetting interact`, driven by keys from a
/// script and drawn on a screen that keeps what it was given.
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Project.hpp"
#include "SettingsMenu.hpp"
#include "TestFramework.hpp"

using qicad::Json;
using qicad::tool::Key;
using qicad::tool::ScreenLine;

namespace {

    /// A screen that keeps the last frame drawn.
    class Recorded : public qicad::tool::Screen {
    public:
        std::pair<std::size_t, std::size_t> size() override { return {100, 30}; }

        void draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> cursor) override {
            _lines = lines;
            _cursor = cursor;
            ++_frames;
        }

        /// The frame as text, a line each.
        [[nodiscard]] std::string text() const {
            std::string out;
            for (const auto& line : _lines) {
                out += line.text() + "\n";
            }
            return out;
        }

        /// The line drawn selected.
        [[nodiscard]] std::string selected() const {
            for (const auto& line : _lines) {
                if (line.selected) {
                    return line.text();
                }
            }
            return {};
        }

        [[nodiscard]] bool shows(std::string_view text) const { return this->text().find(text) != std::string::npos; }

        /// The style of the first span holding `text`.
        [[nodiscard]] std::optional<qicad::tool::SpanStyle> styleOf(std::string_view text) const {
            for (const auto& line : _lines) {
                for (const auto& span : line.spans) {
                    if (span.text.find(text) != std::string::npos) {
                        return span.style;
                    }
                }
            }
            return std::nullopt;
        }

        /// The row of the screen holding `text`.
        [[nodiscard]] std::optional<std::size_t> rowOf(std::string_view text) const {
            for (std::size_t i = 0; i < _lines.size(); ++i) {
                if (_lines[i].text().find(text) != std::string::npos) {
                    return i;
                }
            }
            return std::nullopt;
        }

        std::vector<ScreenLine> _lines;
        std::optional<std::pair<std::size_t, std::size_t>> _cursor;
        int _frames = 0;
    };

    constexpr std::string_view down = "\x1b[B";
    constexpr std::string_view up = "\x1b[A";
    constexpr std::string_view right = "\x1b[C";
    constexpr std::string_view left = "\x1b[D";
    constexpr std::string_view end = "\x1b[F";

    qicad::Board board() {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\") (paper \"A4\")"
                                          " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))"
                                          " (setup (pad_to_mask_clearance 0.1) (stackup (layer \"F.Cu\" (type \"copper\")) (copper_finish \"ENIG\"))))");
        if (!parsed) {
            throw test::Abort{};
        }
        return std::move(*parsed);
    }

    qicad::Project project() {
        auto parsed = qicad::Project::parse(R"j({"net_settings": {"classes": [{"name": "Default", "pcb_color": "rgba(0, 0, 0, 0.000)",)j"
                                            R"j( "schematic_color": "rgba(10, 200, 30, 1.000)", "priority": 2147483647, "line_style": 1}, {"name": "Power", "priority": 0, "pcb_color": "rgba(200, 30, 30, 1.000)"}],)j"
                                            R"j( "netclass_patterns": [{"pattern": "VCC*", "netclass": "Default"}], "net_colors": null},)j"
                                            R"j( "board": {"design_settings": {"track_widths": [0.0, 0.25],)j"
                                            R"j( "via_dimensions": [{"diameter": 0.0, "drill": 0.0}, {"diameter": 0.8, "drill": 0.4}]}}})j");
        if (!parsed) {
            throw test::Abort{};
        }
        return std::move(*parsed);
    }

    /// A source over `pcb` and `project`, saving by counting.
    struct Source {
        qicad::Board& pcb;
        qicad::Project* project;
        int saves = 0;
        qicad::board::Content saved = pcb.content();
        std::optional<qicad::project::Content> savedProject = project ? std::optional(project->content()) : std::nullopt;
        qicad::tool::SettingsSource source;

        Source(qicad::Board& b, qicad::Project* p) : pcb(b), project(p) {
            source.title = "test.kicad_pcb";
            source.descriptions = qicad::Board::settingDescriptions();
            source.settings = [this] { return pcb.settings(project); };
            source.set = [this](const std::string& name, const std::optional<Json>& value) { return pcb.setSetting(name, value, project); };
            source.undo = [this](qicad::SettingFile file) { return file == qicad::SettingFile::Project ? project->undo() : pcb.undo(); };
            source.redo = [this](qicad::SettingFile file) { return file == qicad::SettingFile::Project ? project->redo() : pcb.redo(); };
            source.modified = [this] { return pcb.content() != saved || (project && project->content() != *savedProject); };
            source.save = [this]() -> qicad::Result<std::string> {
                ++saves;
                saved = pcb.content();
                if (project) {
                    savedProject = project->content();
                }
                return std::string("Wrote test.kicad_pcb");
            };
        }

        bool run(std::string keys, Recorded& screen) {
            qicad::tool::ScriptedKeys scripted(std::move(keys));
            return qicad::tool::runSettingsMenu(source, scripted, screen);
        }
    };

    std::string repeat(std::string_view keys, int times) {
        std::string out;
        for (int i = 0; i < times; ++i) {
            out += keys;
        }
        return out;
    }

    /// The keys down from the top to the row showing `label` there.
    std::string downTo(Source& source, std::string_view label) {
        Recorded top;
        source.run("", top);
        const auto row = top.rowOf(label);
        const auto first = top.rowOf("▸ General");
        if (!row || !first) {
            throw test::Abort{};
        }
        return repeat("\x1b[B", static_cast<int>(*row - *first));
    }

}  // namespace

TEST_CASE("settings menu: keys are read from the bytes a terminal sends") {
    qicad::tool::ScriptedKeys keys(std::string("a\xc3\xa9\x1b[A\x1b[B\x1b[3~\x1b[5~\x1bOH\x1b[1;5C\r\x7f\x1b\x03"));
    std::vector<Key> read;
    while (auto key = keys.next()) {
        read.push_back(*key);
    }
    using K = Key::Kind;
    REQUIRE(read.size() == 12U);
    CHECK(read[0] == (Key{K::Text, "a"}));
    CHECK(read[1] == (Key{K::Text, "\xc3\xa9"}));
    CHECK(read[2].kind == K::Up);
    CHECK(read[3].kind == K::Down);
    CHECK(read[4].kind == K::Delete);
    CHECK(read[5].kind == K::PageUp);
    CHECK(read[6].kind == K::Home);
    CHECK(read[7].kind == K::Right);  // with Ctrl
    CHECK(read[8].kind == K::Enter);
    CHECK(read[9].kind == K::Backspace);
    CHECK(read[10].kind == K::Escape);
    CHECK(read[11].kind == K::Interrupt);
}

TEST_CASE("settings menu: Return opens a group and Escape leaves it; Right and Left unfold and fold it in place") {
    auto pcb = board();
    Source source(pcb, nullptr);
    Recorded top;
    CHECK(!source.run("", top));
    CHECK(top.shows("test.kicad_pcb"));
    CHECK(top.selected().find("▸ General") != std::string::npos);
    // Setting, type and value in columns, three blanks apart.
    const auto paper = top.rowOf("  Paper ");
    REQUIRE(paper.has_value());
    CHECK(top._lines[*paper].text().find("string") < top._lines[*paper].text().find("\"A4\""));
    // The value column is in the same place at every level, unfolded or not.
    const auto valueAt = [](const Recorded& screen, std::string_view label, std::string_view value) {
        const auto row = screen.rowOf(label);
        return row ? screen._lines[*row].text().find(value) : std::string::npos;
    };
    Recorded deeper;
    source.run(repeat(down, 3) + "\r" + repeat(down, 20), deeper);
    const auto column = valueAt(top, "  Paper ", "\"A4\"");
    CHECK(column != std::string::npos);
    CHECK(valueAt(deeper, "Pad to mask clearance", "0.1") == column);
    Recorded stackup;
    source.run("/copper_finish\r\x1b", stackup);
    CHECK(valueAt(stackup, "Copper finish", "\"ENIG\"") == column);
    // A key with no friendly name is shown as it is.
    Recorded keyed;
    source.run("/stackup f.cu type\r\x1b", keyed);
    CHECK(keyed.shows(" / Board setup / Stackup / Layers / F.Cu /"));
    CHECK(valueAt(keyed, "  Type ", "\"copper\"") == column);
    // Every other row on a background a little off the terminal's (taken as black here).
    const auto general = top.rowOf("▸ General");
    REQUIRE(general.has_value());
    CHECK(top._lines[*general + 1].spans.front().style.background == (qicad::tool::Rgb{18, 18, 18}));
    CHECK(!top._lines[*general + 2].spans.front().style.background);
    // The selection shows reversed on a shaded row too.
    Recorded onShaded;
    source.run(std::string(down), onShaded);
    REQUIRE(onShaded.rowOf("  Paper "));
    CHECK(onShaded._lines[*onShaded.rowOf("  Paper ")].selected);
    CHECK(onShaded._lines[*onShaded.rowOf("  Paper ")].spans.front().style.reverse);
    CHECK(!onShaded._lines[*onShaded.rowOf("  Paper ")].spans.front().style.background);

    // Return into setup; Escape back out, to it.
    Recorded inside;
    source.run(repeat(down, 3) + "\r", inside);
    CHECK(inside.shows(" / Board setup /"));
    CHECK(inside.selected().find("Pad to mask clearance") != std::string::npos);
    Recorded back;
    source.run(repeat(down, 3) + "\r\x1b", back);
    CHECK(back.shows(" /\n"));
    CHECK(back.selected().find("▸ Board setup") != std::string::npos);

    // Right unfolds setup in place, its settings indented below it; Left on one
    // of them goes to setup, and Left again folds it.
    Recorded unfolded;
    source.run(repeat(down, 3) + std::string(right), unfolded);
    CHECK(unfolded.shows(" /\n"));
    CHECK(unfolded.selected().find("▾ Board setup") != std::string::npos);
    CHECK(unfolded.shows("     Pad to mask clearance"));
    Recorded child;
    source.run(repeat(down, 3) + std::string(right) + std::string(right) + std::string(left), child);
    CHECK(child.selected().find("▾ Board setup") != std::string::npos);
    Recorded folded;
    source.run(repeat(down, 3) + std::string(right) + std::string(left), folded);
    CHECK(folded.selected().find("▸ Board setup") != std::string::npos);
    CHECK(!folded.shows("Pad to mask clearance"));

    // Out of a search, Escape goes to the group of the setting found.
    Recorded found;
    source.run("/copper_finish\r\x1b", found);
    CHECK(found.shows(" / Board setup / Stackup /"));
    CHECK(found.selected().find("Copper finish") != std::string::npos);
    CHECK(found.shows("setup.stackup.copper_finish"));
    CHECK(found.shows("string, in the board"));
    CHECK(!pcb.canUndo());
}

TEST_CASE("settings menu: a value is typed where it is shown; unset, yes/no and choices are drawn as they are") {
    auto pcb = board();
    Source source(pcb, nullptr);
    Recorded screen;
    // Typing replaces the value, in its place.
    Recorded typing;
    source.run("/pad_to_mask\r\r0.0", typing);
    const auto row = typing.rowOf("Pad to mask clearance");
    REQUIRE(row.has_value());
    REQUIRE(typing._cursor.has_value());
    CHECK_EQ(typing._cursor->first, *row);
    CHECK(typing._lines[*row].text().find("real") < typing._lines[*row].text().find("0.0"));
    CHECK(source.run("/pad_to_mask\r\r0.05\rq", screen));  // asked to save, and the keys end: left unsaved
    CHECK(pcb.setup()->padToMaskClearance == 0.05);
    CHECK(screen.shows("Save the changes before quitting?"));

    // A wrong value is refused, the value typed kept.
    Recorded refused;
    source.run("/pad_to_mask\r\r" + std::string(left) + "lots\r", refused);
    CHECK(refused.shows("'0.0lots5' is not a number"));
    CHECK(refused.shows("0.0lots5"));
    CHECK(refused._cursor.has_value());

    // (unset) in grey; a yes/no on red.
    Recorded drawn;
    source.run("/tenting", drawn);
    CHECK(drawn.styleOf("(unset)")->foreground == (qicad::tool::Rgb{128, 128, 128}));
    source.run("/tenting.front\r\r", drawn);
    CHECK(pcb.setup()->tenting->front == true);
    CHECK(drawn.styleOf(" true ")->background == (qicad::tool::Rgb{60, 160, 70}));
    CHECK(drawn.styleOf(" true ")->foreground == (qicad::tool::Rgb{0, 0, 0}));
    // Nothing else is given a colour: types and units are as the terminal draws text.
    CHECK(!drawn.styleOf("boolean")->foreground);

    // A layer's type, chosen from its few, in a list below it.
    Recorded choosing;
    source.run("/layers b.cu type\r\r", choosing);
    CHECK(choosing.shows(" > signal"));
    // Its type is its kind, and its value a control that pops the list up.
    CHECK(choosing.shows("layer type") && choosing.shows("[ signal ▾ ]"));
    CHECK(choosing.shows("   power"));
    Recorded chosen;
    source.run("/layers b.cu type\r\r" + std::string(down) + "\r", chosen);
    CHECK(pcb.layers()[1].type == qicad::board::LayerType::Power);
    CHECK(chosen.shows("layers.B.Cu.type: \"signal\" -> \"power\""));
    CHECK(chosen.shows("*"));

    // u unsets; z undoes, y redoes, each run its own.
    Recorded turned;
    source.run("/tenting.front\ru", turned);
    CHECK(!pcb.setup()->tenting);
    source.run("z", turned);
    CHECK(turned.shows("Nothing to undo"));
    source.run("/tenting.front\r\rz", turned);
    CHECK(turned.shows("Undid setup.tenting.front"));
    CHECK(!pcb.setup()->tenting);
    source.run("/tenting.front\r\rzy", turned);
    CHECK(pcb.setup()->tenting->front == true);

    // Saved, and nothing is left unsaved to ask about.
    Recorded saved;
    CHECK(!source.run("sq", saved));
    CHECK_EQ(source.saves, 1);
    Recorded asked;
    CHECK(!source.run("/paper\r\rA3\rqy", asked));
    CHECK_EQ(source.saves, 2);
    CHECK(pcb.setting("paper")->value == Json("A3"));
}

TEST_CASE("settings menu: a colour is shown on itself, and picked by RGB or HSL") {
    auto pcb = board();
    auto pro = project();
    Source source(pcb, &pro);
    Recorded shown;
    source.run("/classes default color", shown);
    // As (r, g, b) on the colour, in black or white, whichever shows; a transparent one too.
    CHECK(shown.styleOf("(10, 200, 30)")->background == (qicad::tool::Rgb{10, 200, 30}));
    CHECK(shown.styleOf("(10, 200, 30)")->foreground == (qicad::tool::Rgb{0, 0, 0}));
    CHECK(shown.styleOf("(0, 0, 0)")->foreground == (qicad::tool::Rgb{255, 255, 255}));
    CHECK(!shown.shows("rgba"));

    // The picker: the model, three sliders on their gradients and opacity, the colour
    // picked and the old one, and Select and Cancel.
    Recorded picker;
    source.run("/schematic_color\r\r", picker);
    CHECK(picker.shows("Colour of net_settings.classes.Default.schematic_color"));
    CHECK(picker.shows("[ RGB ▾ ]"));
    CHECK(picker.shows("Select") && picker.shows("Cancel") && picker.shows("New") && picker.shows("Old"));
    CHECK(picker.shows("  10") && picker.shows(" 200") && picker.shows("  30") && picker.shows(" 100%"));
    CHECK(picker.rowOf("  A   "));
    const auto red = picker.rowOf("  R   ");
    REQUIRE(red.has_value());
    const auto& bar = picker._lines[*red].spans;
    CHECK(bar[1].style.background == (qicad::tool::Rgb{0, 0, 0}));
    const auto last = std::ranges::find_if(bar, [](const auto& span) { return span.text.find("255") != std::string::npos || span.text.find(" 10") != std::string::npos; });
    REQUIRE(last != bar.end());
    CHECK((last - 1)->style.background == (qicad::tool::Rgb{255, 0, 0}));
    const auto swatch = picker.rowOf("New");
    REQUIRE(swatch.has_value());
    CHECK(picker._lines[*swatch + 1].spans.back().style.background == (qicad::tool::Rgb{10, 200, 30}));

    // Red up by 5, then Select: written as the colour was.
    Recorded picked;
    source.run("/schematic_color\r\r" + repeat(right, 5) + repeat(down, 4) + "\r", picked);
    CHECK(pcb.setting("net_settings.classes.Default.schematic_color", &pro)->value == Json("rgba(15, 200, 30, 1.000)"));
    // Cancel changes nothing.
    source.run("/schematic_color\r\r" + repeat(right, 5) + repeat(down, 4) + std::string(right) + "\r", picked);
    CHECK(pcb.setting("net_settings.classes.Default.schematic_color", &pro)->value == Json("rgba(15, 200, 30, 1.000)"));

    // HSL, chosen from the model's list: the hue runs through the colours, saturation from grey to red,
    // lightness from black to white.
    Recorded hsl;
    source.run("/schematic_color\r\r" + std::string(up) + "\r" + std::string(down) + "\r", hsl);
    CHECK(hsl.shows("[ HSL ▾ ]"));
    const auto hue = hsl.rowOf("  H   ");
    const auto saturation = hsl.rowOf("  S   ");
    const auto lightness = hsl.rowOf("  L   ");
    REQUIRE(hue && saturation && lightness);
    CHECK(hsl._lines[*hue].spans[1].style.background == (qicad::tool::Rgb{255, 0, 0}));
    CHECK(hsl._lines[*saturation].spans[1].style.background == (qicad::tool::Rgb{128, 128, 128}));
    CHECK(hsl._lines[*lightness].spans[1].style.background == (qicad::tool::Rgb{0, 0, 0}));
    // Opacity, in both: from the checkerboard to the colour.
    const auto opacity = hsl.rowOf("  A   ");
    REQUIRE(opacity);
    CHECK(hsl._lines[*opacity].spans[1].style.background == (qicad::tool::Rgb{204, 204, 204}));

    // A transparent colour keeps its opacity unless it is changed: half, by PgDn from the top.
    source.run("/classes default pcb_color\r\r" + std::string(end) + repeat(down, 3) + "\r", picked);
    CHECK(pcb.setting("net_settings.classes.Default.pcb_color", &pro)->value == Json("rgba(255, 0, 0, 0.000)"));
    source.run("/classes default pcb_color\r\r" + repeat(down, 3) + std::string(end) + repeat("\x1b[6~", 5) + std::string(down) + "\r", picked);
    CHECK(pcb.setting("net_settings.classes.Default.pcb_color", &pro)->value == Json("rgba(255, 0, 0, 0.500)"));
}

TEST_CASE("settings menu: lists and maps of the project are menus, with Add at the top and Delete in each entry") {
    auto pcb = board();
    auto pro = project();
    Source source(pcb, &pro);
    const auto vias = [&] { return pro.toJson()->at("board").at("design_settings").at("via_dimensions"); };

    // via_dimensions: Add, then its entries, each a menu of its own with Delete.
    Recorded list;
    source.run("/via_dimensions.2.drill\r\x1b\x1b", list);
    CHECK(list.shows(" / Board design / Design settings / Via sizes /"));
    CHECK(list.shows("+ Add"));
    CHECK(list.shows("▸ 1") && list.shows("▸ 2"));
    // Add copies the last, and shows it unfolded.
    Recorded added;
    source.run("/via_dimensions.2.drill\r\x1b\x1b\x1b[H\r", added);
    CHECK_EQ(vias().size(), 3U);
    CHECK(vias()[2] == (Json{{"diameter", 0.8}, {"drill", 0.4}}));
    CHECK(added.selected().find("▾ 3") != std::string::npos);
    CHECK(added.shows("− Delete"));
    // Delete, in the entry.
    Recorded deleted;
    source.run("/via_dimensions.1.drill\r\x1b" + std::string(end) + "\r", deleted);
    CHECK_EQ(vias().size(), 2U);
    CHECK(vias()[0] == (Json{{"diameter", 0.8}, {"drill", 0.4}}));
    CHECK(deleted.shows("Deleted board.design_settings.via_dimensions.1"));
    // Delete is the last row of an entry, on red.
    Recorded entry;
    source.run("/via_dimensions.1.drill\r\x1b", entry);
    const auto deleteRow = entry.rowOf("− Delete");
    REQUIRE(deleteRow.has_value());
    CHECK(*entry.rowOf("Diameter") < *deleteRow);
    CHECK(*entry.rowOf("Hole") < *deleteRow);
    CHECK(entry.styleOf(" − Delete ")->background == (qicad::tool::Rgb{190, 40, 40}));
    CHECK(deleted.shows(" / Board design / Design settings / Via sizes /"));

    // track_widths: Add asks for the value, in its place.
    Recorded width;
    source.run("/track_widths.2\r\x1b\x1b[H\r0.4\r", width);
    CHECK(pro.toJson()->at("board").at("design_settings").at("track_widths") == Json::array({0.0, 0.25, 0.4}));
    // d deletes an entry that is one setting.
    source.run("/track_widths.1\rd", width);
    CHECK(pro.toJson()->at("board").at("design_settings").at("track_widths") == Json::array({0.25, 0.4}));

    // netclass_patterns: an entry's members.
    Recorded pattern;
    source.run("/netclass_patterns.1.pattern\r\rGND*\r", pattern);
    CHECK(pro.toJson()->at("net_settings").at("netclass_patterns")[0].at("pattern") == Json("GND*"));

    // net_colors, a map with none yet: listed, its Add asking for the net, then its colour.
    Recorded colours;
    source.run("/classes default pcb\r\x1b\x1b\x1b", colours);
    CHECK(colours.shows("▸ Net colours"));
    Recorded colour;
    source.run("/netclass_patterns.1.pattern\r\x1b\x1b/net_colors\r", colour);
    Recorded named;
    const std::string intoColours = "/classes default pcb\r\x1b\x1b\x1b";
    source.run(intoColours + "/\x1b", named);  // a search left at once leaves the level as it was
    CHECK(named.shows(" / Nets /"));
}

TEST_CASE("settings menu: a number standing for a name, and a net class, are picked by name") {
    auto pcb = board();
    auto pro = project();
    Source source(pcb, &pro);
    Recorded shown;
    source.run("/default line_style", shown);
    CHECK(shown.shows("line style") && shown.shows("[ dash ▾ ]"));
    Recorded choosing;
    source.run("/default line_style\r\r", choosing);
    CHECK(choosing.shows(" > dash"));
    CHECK(choosing.shows("   dash_dot_dot"));
    Recorded chosen;
    source.run("/default line_style\r\r" + std::string(down) + "\r", chosen);
    CHECK(pro.toJson()->at("net_settings").at("classes")[0].at("line_style") == Json(2));
    CHECK(chosen.shows("line_style: dash -> dot"));
    // Typed by name.
    source.run("/default line_style\re solid\r", chosen);
    CHECK(pro.toJson()->at("net_settings").at("classes")[0].at("line_style") == Json(0));

    // The class of a pattern, from the project's classes.
    Recorded classes;
    source.run("/netclass_patterns.1.netclass\r\r", classes);
    CHECK(classes.shows("net class") && classes.shows("[ Default ▾ ]"));
    CHECK(classes.shows(" > Default"));
    CHECK(classes.styleOf("   Power ")->background == (qicad::tool::Rgb{200, 30, 30}));
    CHECK(classes.shows("   Power"));
    // On each class's board colour, where it has one that shows (Default's is transparent), in a box.
    CHECK(classes.styleOf(" > Default ")->reverse);
    CHECK(!classes.styleOf(" > Default ")->background);
    CHECK(classes.shows("┌──"));
    CHECK(classes.shows("└──"));
    CHECK(classes.shows("│ > Default"));
    source.run("/netclass_patterns.1.netclass\r\r" + std::string(down) + "\r", classes);
    Recorded coloured;
    source.run("/netclass_patterns.1.netclass", coloured);
    CHECK(coloured.styleOf("[ Power ▾ ]")->background == (qicad::tool::Rgb{200, 30, 30}));
    CHECK(pro.toJson()->at("net_settings").at("netclass_patterns")[0].at("netclass") == Json("Power"));
}

TEST_CASE("settings menu: a severity is drawn on its colour, and the one picked marked with >") {
    auto pcb = board();
    auto pro = qicad::Project::parse(R"({"board": {"design_settings": {"rule_severities": {"clearance": "error", "silk_overlap": "warning",)"
                                     R"( "via_dangling": "ignore"}}}})");
    REQUIRE_OK(pro);
    Source source(pcb, &*pro);
    Recorded shown;
    source.run("/rule_severities", shown);
    CHECK(shown.styleOf("[ error ▾ ]")->background == (qicad::tool::Rgb{190, 40, 40}));
    CHECK(shown.styleOf("[ warning ▾ ]")->background == (qicad::tool::Rgb{220, 180, 40}));
    CHECK(shown.styleOf("[ ignore ▾ ]")->background == (qicad::tool::Rgb{0, 0, 0}));
    CHECK(shown.styleOf("[ ignore ▾ ]")->foreground == (qicad::tool::Rgb{255, 255, 255}));
    Recorded choosing;
    source.run("/rule_severities.clearance\r\r" + std::string(up), choosing);
    CHECK(choosing.shows(" > warning "));
    CHECK(choosing.shows("   error "));
    CHECK(choosing.styleOf(" > warning ")->background == (qicad::tool::Rgb{220, 180, 40}));
    CHECK(choosing.styleOf("   ignore ")->background == (qicad::tool::Rgb{0, 0, 0}));
}

TEST_CASE("settings menu: a project setting with no project says why it cannot be set") {
    auto pcb = board();
    Source source(pcb, nullptr);
    Recorded screen;
    source.run("/min_clearance\r\r0.2\r", screen);
    CHECK(screen.shows("there is none"));
    auto pro = qicad::Project::parse("{}");
    REQUIRE_OK(pro);
    Source withProject(pcb, &*pro);
    Recorded set;
    withProject.run("/rules.min_clearance\r\r0.2\r", set);
    CHECK(pcb.setting("board.design_settings.rules.min_clearance", &*pro)->value == Json(0.2));
    CHECK(set.shows("[modified]"));
}

TEST_CASE("settings menu: an entry is added where a group takes them, though it has none") {
    auto pcb = board();
    auto pro = qicad::Project::parse("{}");
    REQUIRE_OK(pro);
    Source source(pcb, &*pro);
    Recorded top;
    source.run("a", top);
    CHECK(top.shows("Nothing can be added here"));
    CHECK(top.shows("▸ Board properties") && top.shows("0 settings"));

    // A property of the board: Add, its name, then its value.
    Recorded named;
    source.run(downTo(source, "▸ Board properties") + "\r\rBUILD\rnightly\r", named);
    CHECK(pcb.setting("property.BUILD")->value == Json("nightly"));
    CHECK(named.shows("property.BUILD: (unset) -> \"nightly\""));
    CHECK(named.selected().find("BUILD") != std::string::npos);
    Recorded twice;
    source.run(downTo(source, "▸ Board properties") + "\r" + std::string(down) + "\x1b[H\rBUILD\r", twice);
    CHECK(twice.shows("There is already property.BUILD"));
    // Delete removes it.
    Recorded gone;
    source.run("/property.BUILD\rd", gone);
    CHECK(!pcb.setting("property.BUILD")->value);
}
