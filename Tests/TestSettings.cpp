/// @file
/// Board::settings() and Schematic::settings(): settings by name, in the board
/// or schematic and in their project.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Settings.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;

using qicad::Json;
using qicad::Setting;
using qicad::SettingFile;
using qicad::SettingType;

namespace {

    qicad::Board board() {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\") (paper \"A4\")"
                                          " (title_block (title \"T\") (comment 2 \"two\"))"
                                          " (setup (pad_to_mask_clearance 0.1) (stackup (layer \"F.Cu\" (type \"copper\")) (copper_finish \"ENIG\"))))");
        if (!parsed) {
            throw test::Abort{};
        }
        return std::move(*parsed);
    }

    qicad::Schematic schematic() {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20250114) (generator \"test\") (uuid \"00000000-0000-0000-0000-000000000001\")"
                                              " (paper \"A3\" portrait) (title_block (rev \"A\")))");
        if (!parsed) {
            throw test::Abort{};
        }
        return std::move(*parsed);
    }

    qicad::Project project(std::string_view text) {
        auto parsed = qicad::Project::parse(text);
        if (!parsed) {
            throw test::Abort{};
        }
        return std::move(*parsed);
    }

    void save(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string load(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream out;
        out << in.rdbuf();
        return out.str();
    }

    const Setting* named(const std::vector<Setting>& settings, std::string_view name) {
        const auto found = std::ranges::find_if(settings, [&](const Setting& each) { return each.description.name == name; });
        return found == settings.end() ? nullptr : &*found;
    }

}  // namespace

TEST_CASE("settings: a board lists its own settings and its project's") {
    const auto pcb = board();
    const auto pro = project(R"({"board": {"design_settings": {"rules": {"min_clearance": 0.2, "future_rule": 3}}},
                                 "text_variables": {"A.B": "dotted"}, "schematic": {"connection_grid_size": 25}})");
    const auto settings = pcb.settings(&pro);

    const Setting* mask = named(settings, "setup.pad_to_mask_clearance");
    REQUIRE(mask);
    CHECK(mask->description.file == SettingFile::Board);
    CHECK(mask->description.type == SettingType::Real);
    CHECK_EQ(mask->description.unit, std::string("mm"));
    CHECK(mask->value == Json(0.1));

    const Setting* web = named(settings, "setup.solder_mask_min_width");
    REQUIRE(web);
    CHECK(!web->value);
    CHECK(web->effectiveValue() == Json(0.0));

    CHECK(named(settings, "paper")->value == Json("A4"));
    CHECK(named(settings, "title_block.title")->value == Json("T"));
    CHECK(named(settings, "title_block.comment2")->value == Json("two"));
    CHECK(!named(settings, "title_block.comment1")->value);

    const Setting* clearance = named(settings, "board.design_settings.rules.min_clearance");
    REQUIRE(clearance);
    CHECK(clearance->description.file == SettingFile::Project);
    CHECK(clearance->value == Json(0.2));
    const Setting* hole = named(settings, "board.design_settings.rules.min_hole_clearance");
    REQUIRE(hole);
    CHECK(!hole->value);
    CHECK(hole->effectiveValue() == Json(0.25));

    // A map's entries are named by their keys, dots and all; what is not
    // known is still listed, with the type of its value.
    CHECK(named(settings, "text_variables.A.B")->value == Json("dotted"));
    CHECK((named(settings, "text_variables.A.B")->description.path == std::vector<std::string>{"text_variables", "A.B"}));
    CHECK((mask->description.path == std::vector<std::string>{"setup", "pad_to_mask_clearance"}));
    CHECK((pcb.setting("text_variables.A.B", &pro)->description.path == std::vector<std::string>{"text_variables", "A.B"}));
    const Setting* future = named(settings, "board.design_settings.rules.future_rule");
    REQUIRE(future);
    CHECK(future->description.type == SettingType::Integer);

    // The schematic's project settings are not the board's.
    CHECK(!named(settings, "schematic.connection_grid_size"));
    CHECK(!pcb.setting("schematic.connection_grid_size", &pro));

    // Without a project, project settings are there with their defaults.
    const auto alone = pcb.settings();
    CHECK(named(alone, "board.design_settings.rules.min_hole_clearance")->effectiveValue() == Json(0.25));
    CHECK(!named(alone, "board.design_settings.rules.min_clearance")->value);
}

TEST_CASE("settings: a setting of the board changes the board, once") {
    auto pcb = board();
    REQUIRE_OK(pcb.setSetting("setup.pad_to_mask_clearance", Json(0.05)));
    CHECK(pcb.setup()->padToMaskClearance == 0.05);
    CHECK_EQ(pcb.undoName(), std::optional<std::string>("Set setup.pad_to_mask_clearance"));

    // The same value again changes nothing.
    REQUIRE(pcb.undo());
    REQUIRE_OK(pcb.setSetting("setup.pad_to_mask_clearance", Json(0.1)));
    CHECK(!pcb.canUndo());

    REQUIRE_OK(pcb.setSetting("setup.tenting.front", Json(true)));
    CHECK(pcb.setup()->tenting->front == true);
    CHECK(!pcb.setup()->tenting->back);
    REQUIRE_OK(pcb.setSetting("setup.tenting.front"));
    CHECK(!pcb.setup()->tenting);

    REQUIRE_OK(pcb.setSetting("setup.grid_origin", Json::array({10, 20.5})));
    CHECK(pcb.setup()->gridOrigin == qicad::Point2d(10, 20.5));

    REQUIRE_OK(pcb.setSetting("setup.stackup.edge_connector", Json("bevelled")));
    CHECK(pcb.setup()->stackup->edgeConnector == qicad::board::EdgeConnector::Bevelled);
    CHECK(pcb.setting("setup.stackup.edge_connector")->value == Json("bevelled"));
    CHECK_EQ(pcb.setSetting("setup.stackup.edge_connector", Json("sideways")).error().code, qicad::ErrorCode::InvalidValue);

    REQUIRE_OK(pcb.setSetting("paper", Json("User 200 150.5 portrait")));
    CHECK(pcb.pageSetup()->portrait);
    CHECK(std::get<qicad::Vector2d>(pcb.pageSetup()->size) == qicad::Vector2d(200, 150.5));
    CHECK(pcb.setting("paper")->value == Json("User 200 150.5 portrait"));
    CHECK_EQ(pcb.setSetting("paper", Json("User 200")).error().code, qicad::ErrorCode::InvalidValue);

    // The title block goes when it holds nothing.
    REQUIRE_OK(pcb.setSetting("title_block.title"));
    REQUIRE_OK(pcb.setSetting("title_block.comment2"));
    CHECK(!pcb.titleBlock());

    REQUIRE_OK(pcb.setSetting("general.thickness", Json(1.2)));
    CHECK(pcb.generalSettings()->thickness == 1.2);

    // What comes out parses.
    auto text = pcb.serialize();
    REQUIRE_OK(text);
    REQUIRE_OK(qicad::Board::parse(*text));
}

TEST_CASE("settings: each layer, stackup layer, property and kept setup form has settings") {
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (generator \"test\")"
        " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (44 \"User.1\" user hide))"
        " (setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))"
        "  (layer \"dielectric 1\" (type \"core\") (thickness 1.5) (material \"FR4\") (epsilon_r 4.5) addsublayer (thickness 0.1))"
        "  (layer \"B.Cu\" (type \"copper\")))"
        "  (pcbplotparams (layerselection 0x0000_ffff) (usegerberextensions no) (outputdirectory \"gerbers/\") (dashed_line_dash_ratio 12.000000)))"
        " (property \"REV\" \"A\"))");
    REQUIRE_OK(parsed);
    auto pcb = std::move(*parsed);
    const auto all = pcb.settings();

    // The layer table, by canonical name, though it holds dots.
    REQUIRE(named(all, "layers.F.Cu.type"));
    CHECK(named(all, "layers.F.Cu.type")->value == Json("signal"));
    CHECK((named(all, "layers.F.Cu.type")->description.path == std::vector<std::string>{"layers", "F.Cu", "type"}));
    REQUIRE_OK(pcb.setSetting("layers.B.Cu.type", Json("power")));
    CHECK(pcb.layers()[1].type == qicad::board::LayerType::Power);
    CHECK_EQ(pcb.setSetting("layers.B.Cu.type", Json("ground")).error().code, qicad::ErrorCode::InvalidValue);
    CHECK_EQ(pcb.setSetting("layers.B.Cu.type").error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("layers.In1.Cu.type", Json("signal")).error().code, qicad::ErrorCode::InvalidArgument);
    REQUIRE_OK(pcb.setSetting("layers.B.Cu.name", Json("Ground")));
    CHECK(pcb.layers()[1].displayName == std::optional<std::string>("Ground"));
    // A hidden layer has no room for a name in the file, nor a named one for the mark.
    CHECK_EQ(pcb.setSetting("layers.User.1.name", Json("Notes")).error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("layers.B.Cu.hidden", Json(true)).error().code, qicad::ErrorCode::InvalidArgument);
    REQUIRE_OK(pcb.setSetting("layers.User.1.hidden"));
    REQUIRE_OK(pcb.setSetting("layers.User.1.name", Json("Notes")));

    // The stackup's layers, and a dielectric's further sections from 1.
    CHECK(named(all, "setup.stackup.layers.dielectric 1.epsilon_r")->value == Json(4.5));
    CHECK(named(all, "setup.stackup.layers.dielectric 1.sections.1.thickness")->value == Json(0.1));
    CHECK(!named(all, "setup.stackup.layers.F.Cu.sections.1.thickness"));
    REQUIRE_OK(pcb.setSetting("setup.stackup.layers.dielectric 1.material", Json("FR408")));
    REQUIRE_OK(pcb.setSetting("setup.stackup.layers.dielectric 1.sections.1.thickness", Json(0.2)));
    REQUIRE_OK(pcb.setSetting("setup.stackup.layers.F.Cu.thickness_locked", Json(true)));
    const auto& dielectric = pcb.setup()->stackup->layers[1];
    CHECK(dielectric.properties.material == std::optional<std::string>("FR408"));
    CHECK(dielectric.sublayers[0].thickness == 0.2);
    CHECK(pcb.setup()->stackup->layers[0].properties.thicknessLocked);
    CHECK_EQ(pcb.setSetting("setup.stackup.layers.dielectric 1.sections.2.thickness", Json(0.2)).error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("setup.stackup.layers.F.Cu.dielectric_model", Json("linear")).error().code, qicad::ErrorCode::InvalidValue);

    // Properties: a new one is added, and unsetting removes it.
    CHECK(named(all, "property.REV")->value == Json("A"));
    REQUIRE_OK(pcb.setSetting("property.REV", Json("B")));
    REQUIRE_OK(pcb.setSetting("property.VARIANT.NAME", Json("lite")));
    CHECK((pcb.properties() == std::vector<qicad::board::Property>{{"REV", "B"}, {"VARIANT.NAME", "lite"}}));
    REQUIRE_OK(pcb.setSetting("property.REV"));
    CHECK_EQ(pcb.properties().size(), 1U);

    // A kept form's members, typed by what they hold, and written as they were spelled.
    CHECK(named(all, "setup.pcbplotparams.usegerberextensions")->description.type == SettingType::Boolean);
    CHECK(named(all, "setup.pcbplotparams.usegerberextensions")->value == Json(false));
    CHECK(named(all, "setup.pcbplotparams.dashed_line_dash_ratio")->description.type == SettingType::Real);
    CHECK(named(all, "setup.pcbplotparams.layerselection")->description.type == SettingType::String);
    REQUIRE_OK(pcb.setSetting("setup.pcbplotparams.usegerberextensions", Json(true)));
    REQUIRE_OK(pcb.setSetting("setup.pcbplotparams.layerselection", Json("0x0000_00ff")));
    REQUIRE_OK(pcb.setSetting("setup.pcbplotparams.outputdirectory", Json("fab/")));
    REQUIRE_OK(pcb.setSetting("setup.pcbplotparams.gerberprecision", Json(5)));
    REQUIRE_OK(pcb.setSetting("setup.pcbplotparams.dashed_line_dash_ratio"));
    CHECK_EQ(pcb.setSetting("setup.pcbplotparams.usegerberextensions", Json("maybe")).error().code, qicad::ErrorCode::TypeMismatch);
    CHECK_EQ(pcb.setSetting("setup.nothing.at_all", Json(1)).error().code, qicad::ErrorCode::InvalidArgument);

    auto text = pcb.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(pcbplotparams") != std::string::npos);
    CHECK(text->find("(usegerberextensions yes)") != std::string::npos);
    CHECK(text->find("(layerselection 0x0000_00ff)") != std::string::npos);
    CHECK(text->find("(outputdirectory \"fab/\")") != std::string::npos);
    CHECK(text->find("(gerberprecision 5)") != std::string::npos);
    CHECK(text->find("dashed_line_dash_ratio") == std::string::npos);
    CHECK(text->find("(2 \"B.Cu\" power \"Ground\")") != std::string::npos);
    CHECK(text->find("(property \"VARIANT.NAME\" \"lite\")") != std::string::npos);
    auto again = qicad::Board::parse(*text);
    REQUIRE_OK(again);
    CHECK(again->setting("setup.stackup.layers.dielectric 1.sections.1.thickness")->value == Json(0.2));
}

TEST_CASE("settings: a project's list entries are settings by their names") {
    auto pcb = board();
    auto pro = project(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2, "priority": 2147483647},)"
                       R"( {"name": "Power", "priority": 0, "track_width": 1.0}]},)"
                       R"( "board": {"layer_presets": [{"name": "Top", "layers": [0]}]}})");
    const auto all = pcb.settings(&pro);
    CHECK(named(all, "net_settings.classes.Default.clearance")->value == Json(0.2));
    // A member known but absent is listed for every class.
    REQUIRE(named(all, "net_settings.classes.Power.clearance"));
    CHECK(!named(all, "net_settings.classes.Power.clearance")->value);
    CHECK(!named(all, "net_settings.classes.Power.name"));
    REQUIRE(named(all, "board.layer_presets.Top.layers.1"));
    CHECK(named(all, "board.layer_presets.Top.layers.1")->value == Json(0));

    REQUIRE_OK(pcb.setSetting("net_settings.classes.Power.clearance", Json(0.3), &pro));
    CHECK(pro.content().netSettings->classes.size() == 2);
    CHECK(pcb.setting("net_settings.classes.Power.clearance", &pro)->value == Json(0.3));
    // A member of a class not there is refused, lest a misspelt name make one; a class is added whole.
    CHECK_EQ(pcb.setSetting("net_settings.classes.Signal.clearance", Json(0.3), &pro).error().code, qicad::ErrorCode::InvalidArgument);
    REQUIRE_OK(pcb.setSetting("net_settings.classes.Signal", Json{{"clearance", 0.3}}, &pro));
    CHECK(pro.content().netSettings->classes.size() == 3);
    CHECK(pcb.setting("net_settings.classes.Signal.clearance", &pro)->value == Json(0.3));
    REQUIRE_OK(pcb.setSetting("net_settings.classes.Signal", std::nullopt, &pro));
    CHECK(pro.content().netSettings->classes.size() == 2);
    CHECK_EQ(pcb.setSetting("net_settings.classes.Power.clearance", Json("wide"), &pro).error().code, qicad::ErrorCode::TypeMismatch);
    REQUIRE_OK(pcb.setSetting("net_settings.classes.Power.clearance", std::nullopt, &pro));
    CHECK(!pcb.setting("net_settings.classes.Power.clearance", &pro)->value);
}

TEST_CASE("settings: a project's numbered lists and maps have an entry each, added and removed whole") {
    auto pcb = board();
    auto pro = project(R"j({"net_settings": {"classes": [{"name": "Default", "pcb_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647}],)j"
                       R"j( "netclass_patterns": [{"pattern": "VCC*", "netclass": "Default"}], "net_colors": null},)j"
                       R"j( "board": {"design_settings": {"track_widths": [0.0, 0.25], "via_dimensions": [{"diameter": 0.8, "drill": 0.4}]}}})j");
    const auto all = pcb.settings(&pro);
    CHECK(named(all, "board.design_settings.track_widths.2")->value == Json(0.25));
    CHECK(named(all, "board.design_settings.via_dimensions.1.drill")->value == Json(0.4));
    CHECK(named(all, "net_settings.netclass_patterns.1.pattern")->value == Json("VCC*"));
    CHECK(named(all, "net_settings.netclass_patterns.1.pattern")->description.pattern == "net_settings.netclass_patterns.#.pattern");
    CHECK(named(all, "net_settings.classes.Default.pcb_color")->description.type == qicad::SettingType::Colour);
    // A null map that takes entries is not a setting of its own.
    CHECK(!named(all, "net_settings.net_colors"));

    // The next number adds an entry, a number past it is refused, and unsetting one removes it.
    REQUIRE_OK(pcb.setSetting("board.design_settings.track_widths.3", Json(0.4), &pro));
    CHECK(pcb.setSetting("board.design_settings.track_widths.9", Json(0.4), &pro).error().code == qicad::ErrorCode::InvalidArgument);
    REQUIRE_OK(pcb.setSetting("board.design_settings.track_widths.1", std::nullopt, &pro));
    CHECK(pro.toJson()->at("board").at("design_settings").at("track_widths") == Json::array({0.25, 0.4}));

    // An entry of several members, added and removed whole.
    REQUIRE_OK(pcb.setSetting("board.design_settings.via_dimensions.2", Json{{"diameter", 1.0}, {"drill", 0.5}}, &pro));
    CHECK(pcb.setting("board.design_settings.via_dimensions.2.diameter", &pro)->value == Json(1.0));
    REQUIRE_OK(pcb.setSetting("board.design_settings.via_dimensions.1", std::nullopt, &pro));
    CHECK(pcb.setting("board.design_settings.via_dimensions.1.diameter", &pro)->value == Json(1.0));

    // A colour of a net, into the null map; a named list's entry removed whole.
    REQUIRE_OK(pcb.setSetting("net_settings.net_colors.GND", Json("rgba(10, 20, 30, 1.000)"), &pro));
    CHECK(pro.toJson()->at("net_settings").at("net_colors") == (Json{{"GND", "rgba(10, 20, 30, 1.000)"}}));
    REQUIRE_OK(pcb.setSetting("net_settings.netclass_patterns.1", std::nullopt, &pro));
    const auto net = pro.toJson()->at("net_settings");
    CHECK((!net.contains("netclass_patterns") || net.at("netclass_patterns").empty()));
}

TEST_CASE("settings: a string with a few values has a kind of its own") {
    auto pcb = board();
    auto pro = project(R"({"board": {"design_settings": {"rule_severities": {"clearance": "warning"}}}})");
    const auto severity = pcb.setting("board.design_settings.rule_severities.clearance", &pro);
    REQUIRE(severity.has_value());
    CHECK(severity->description.kind == "severity");
    CHECK(severity->description.typeName() == "severity");
    CHECK(severity->description.choices == (std::vector<std::string>{"ignore", "warning", "error"}));
    CHECK(pcb.setting("setup.stackup.edge_connector")->description.typeName() == "edge connector");
    CHECK(pcb.setting("setup.pad_to_mask_clearance")->description.typeName() == "real");
    CHECK(pcb.setSetting("board.design_settings.rule_severities.clearance", Json("loud"), &pro).error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("settings: a number standing for a name is set and shown by the name") {
    auto pcb = board();
    auto pro = project(R"({"net_settings": {"classes": [{"name": "Default", "line_style": 1, "priority": 2147483647},)"
                       R"( {"name": "Power", "priority": 0}], "netclass_patterns": [{"pattern": "VCC*", "netclass": "Power"}]},)"
                       R"( "tuning_profiles": {"tuning_profiles_impedance_geometric": [{"profile_name": "50R"}]}})");
    const auto style = pcb.setting("net_settings.classes.Default.line_style", &pro);
    REQUIRE(style.has_value());
    CHECK(style->description.typeName() == "line style");
    CHECK(qicad::choiceName(style->description, *style->value) == std::optional<std::string>("dash"));
    CHECK(qicad::choiceName(style->description, Json(-1)) == std::optional<std::string>("default"));
    // By its name, or its number; stored as the number.
    REQUIRE_OK(pcb.setSetting("net_settings.classes.Default.line_style", Json("dot"), &pro));
    CHECK(pro.toJson()->at("net_settings").at("classes")[0].at("line_style") == Json(2));
    REQUIRE_OK(pcb.setSetting("net_settings.classes.Default.line_style", Json(4), &pro));
    CHECK(pcb.setSetting("net_settings.classes.Default.line_style", Json(7), &pro).error().code == qicad::ErrorCode::InvalidValue);
    CHECK(pcb.setSetting("net_settings.classes.Default.line_style", Json("wavy"), &pro).error().code == qicad::ErrorCode::TypeMismatch);
    CHECK(qicad::parseSettingValue(style->description, " dash_dot ").value() == Json("dash_dot"));
    CHECK(qicad::parseSettingValue(style->description, "3").value() == Json(3));
    CHECK(pcb.setting("board.design_settings.defaults.zones.fill_mode", &pro)->description.choices.size() == 3U);

    // A net class or tuning profile is picked from those the project has, though any may be named.
    const auto netclass = pcb.setting("net_settings.netclass_patterns.1.netclass", &pro);
    CHECK(netclass->description.typeName() == "net class");
    CHECK(netclass->description.choices == (std::vector<std::string>{"Default", "Power"}));
    REQUIRE_OK(pcb.setSetting("net_settings.netclass_patterns.1.netclass", Json("Signal"), &pro));
    const auto profile = pcb.setting("net_settings.classes.Power.tuning_profile", &pro);
    CHECK(profile->description.choices == (std::vector<std::string>{"50R"}));
    auto described = profile->description;
    described.choices.clear();
    qicad::addProjectChoices(described, &pro);
    CHECK(described.choices == (std::vector<std::string>{"50R"}));
}

TEST_CASE("settings: a setting of the board's project changes the project") {
    auto pcb = board();
    qicad::Project pro;
    REQUIRE_OK(pcb.setSetting("board.design_settings.rules.min_clearance", Json(0.15), &pro));
    REQUIRE(pro.boardSettings() && pro.boardSettings()->designSettings && pro.boardSettings()->designSettings->rules);
    CHECK(pro.boardSettings()->designSettings->rules->minLimits.at("min_clearance") == 0.15);
    CHECK_EQ(pro.undoName(), std::optional<std::string>("Set board.design_settings.rules.min_clearance"));
    CHECK(!pcb.canUndo());

    REQUIRE_OK(pcb.setSetting("text_variables.A.B", Json("dotted"), &pro));
    CHECK_EQ(pro.textVariables()->at("A.B"), std::string("dotted"));

    REQUIRE_OK(pcb.setSetting("board.design_settings.rule_severities.clearance", Json("warning"), &pro));
    CHECK(pro.boardSettings()->designSettings->ruleSeverities->at("clearance") == qicad::Severity::Warning);

    // Removing it, and then what is not there, which changes nothing.
    REQUIRE_OK(pcb.setSetting("board.design_settings.rules.min_clearance", std::nullopt, &pro));
    CHECK(!pro.boardSettings()->designSettings->rules->minLimits.contains("min_clearance"));
    const auto steps = pro.undoName();
    REQUIRE_OK(pcb.setSetting("board.design_settings.rules.min_hole_clearance", std::nullopt, &pro));
    CHECK(pro.undoName() == steps);

    // What the project reads refuses, and the project is as it was.
    const auto before = pro.content();
    const auto severity = pcb.setSetting("board.design_settings.rule_severities.clearance", Json("loud"), &pro);
    CHECK(!severity);
    CHECK(pro.content() == before);
    CHECK_EQ(pcb.setSetting("board.design_settings.rules.min_resolved_spokes", Json(2.5), &pro).error().code, qicad::ErrorCode::TypeMismatch);
    CHECK_EQ(pcb.setSetting("board.design_settings.rules.min_clearance", Json(0.1)).error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("setup.no_such_thing", Json(1), &pro).error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("board.no_such_thing", Json(1), &pro).error().code, qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(pcb.setSetting("board.meta.version", Json(1), &pro).error().code, qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("settings: a schematic's settings are its paper, title block and project's schematic and ERC") {
    auto sch = schematic();
    auto pro = project(R"({"erc": {"rule_severities": {"pin_not_connected": "error"}}})");
    CHECK(sch.setting("paper")->value == Json("A3 portrait"));
    CHECK(sch.setting("title_block.rev")->value == Json("A"));
    const auto grid = sch.setting("schematic.connection_grid_size", &pro);
    REQUIRE_OK(grid);
    CHECK(grid->description.unit == "mils");
    CHECK(grid->effectiveValue() == Json(50.0));
    CHECK(sch.setting("erc.rule_severities.pin_not_connected", &pro)->value == Json("error"));
    CHECK(!sch.setting("setup.pad_to_mask_clearance", &pro));
    CHECK(!sch.setting("board.design_settings.rules.min_clearance", &pro));

    REQUIRE_OK(sch.setSetting("title_block.rev", Json("B")));
    CHECK(sch.titleBlock()->revision == "B");
    REQUIRE_OK(sch.setSetting("schematic.drawing.junction_size_choice", Json(2), &pro));
    CHECK(pro.schematicSettings()->drawing->junctionSizeChoice == 2);
    REQUIRE_OK(sch.setSetting("erc.rule_severities.pin_not_connected", Json("ignore"), &pro));
    CHECK(pro.ercSettings()->ruleSeverities->at("pin_not_connected") == qicad::Severity::Ignore);

    const auto descriptions = qicad::Schematic::settingDescriptions();
    CHECK(std::ranges::any_of(descriptions, [](const auto& each) { return each.name == "erc.rule_severities.*"; }));
    CHECK(std::ranges::none_of(descriptions, [](const auto& each) { return each.name.starts_with("board."); }));
}

TEST_CASE("settings: values are read from text by type") {
    CHECK(qicad::parseSettingValue(SettingType::Boolean, "yes") == Json(true));
    CHECK(qicad::parseSettingValue(SettingType::Boolean, "false") == Json(false));
    CHECK(!qicad::parseSettingValue(SettingType::Boolean, "1"));
    CHECK(qicad::parseSettingValue(SettingType::Integer, "-3") == Json(-3));
    CHECK(!qicad::parseSettingValue(SettingType::Integer, "3.5"));
    CHECK(qicad::parseSettingValue(SettingType::Real, "-0.01") == Json(-0.01));
    CHECK(!qicad::parseSettingValue(SettingType::Real, "0.1mm"));
    CHECK(qicad::parseSettingValue(SettingType::String, " two words ") == Json(" two words "));
    CHECK(qicad::parseSettingValue(SettingType::Point, "1, -2") == Json::array({1.0, -2.0}));
    CHECK(qicad::parseSettingValue(SettingType::Point, "[1,2]") == Json::array({1, 2}));
    CHECK(qicad::parseSettingValue(SettingType::Value, "[0.2, 0.3]") == Json::array({0.2, 0.3}));
    CHECK(!qicad::parseSettingValue(SettingType::Value, "[0.2,"));
    CHECK_EQ(qicad::settingText(Json("text")), std::string("text"));
    CHECK_EQ(qicad::settingText(Json(true)), std::string("true"));
}

TEST_CASE("settings: a board's settings are read and written without the rest of its file") {
    const fs::path directory = fs::temp_directory_path() / "qicad_settings_test";
    fs::create_directories(directory);
    const fs::path path = directory / "board.kicad_pcb";
    // Its items are kept byte for byte, oddities and comments included.
    const std::string items = "\t(gr_line (start 0 0) (end 1 1) (stroke (width 0.1) (type default)) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-000000000009\"))\n"
                              "\t(gr_text \"has ( and ) and \\\" and #\" (at 1 2) (layer \"F.SilkS\") (uuid \"00000000-0000-0000-0000-000000000008\")\n"
                              "\t\t(effects (font (size 1 1) (thickness 0.15))))\n";
    const std::string original = "(kicad_pcb\n\t(version 20260206)\n\t(generator \"test\")\n\t(general\n\t\t(thickness 1.6)\n\t)\n\t(paper \"A4\")\n"
                                 "\t(layers\n\t\t(0 \"F.Cu\" signal)\n\t\t(2 \"B.Cu\" signal)\n\t\t(25 \"Edge.Cuts\" user)\n\t\t(5 \"F.SilkS\" user)\n\t)\n"
                                 "\t(setup\n\t\t(pad_to_mask_clearance 0)\n\t)\n" +
                                 items + ")\n";
    save(path, original);

    auto read = qicad::Board::readSettings(path);
    REQUIRE_OK(read);
    auto& pcb = read->value;
    CHECK(pcb.items().empty());
    CHECK(pcb.setting("general.thickness")->value == Json(1.6));
    CHECK(!pcb.documentModificationState());

    // Nothing changed, nothing written.
    REQUIRE_OK(pcb.writeSettings(path));
    CHECK_EQ(load(path), original);

    // A form changed in place, one added after those before it, one removed.
    REQUIRE_OK(pcb.setSetting("setup.pad_to_mask_clearance", Json(0.05)));
    REQUIRE_OK(pcb.setSetting("title_block.title", Json("T")));
    REQUIRE_OK(pcb.setSetting("general.thickness"));
    REQUIRE_OK(pcb.writeSettings(path));
    const std::string now = load(path);
    CHECK(now.find("\t(paper \"A4\")\n\t(title_block\n\t\t(title \"T\")\n\t)\n\t(layers") != std::string::npos);
    CHECK(now.find("\t(setup\n\t\t(pad_to_mask_clearance 0.05)\n\t)\n" + items + ")\n") != std::string::npos);
    CHECK(now.starts_with("(kicad_pcb\n\t(version 20260206)\n\t(generator \"test\")\n\t(general)\n\t(paper"));

    const auto whole = qicad::Board::read(path);
    REQUIRE_OK(whole);
    CHECK_EQ(whole->items().size(), std::size_t{2});
    CHECK(whole->setup()->padToMaskClearance == 0.05);

    // Another format version is refused: the whole board is to be written then.
    std::string older = original;
    older.replace(older.find("20260206"), 8, "20250114");
    save(path, older);
    auto old = qicad::Board::readSettings(path);
    REQUIRE_OK(old);
    REQUIRE_OK(old->value.setSetting("setup.pad_to_mask_clearance", Json(0.05)));
    const auto refused = old->value.writeSettings(path);
    CHECK(!refused && refused.error().code == qicad::ErrorCode::ConversionRefused);
    CHECK_EQ(load(path), older);
    fs::remove_all(directory);
}

TEST_CASE("settings: a schematic's paper and title block are written without the rest of its file") {
    const fs::path directory = fs::temp_directory_path() / "qicad_settings_schematic_test";
    fs::create_directories(directory);
    const fs::path path = directory / "sheet.kicad_sch";
    const std::string rest = "\t(lib_symbols)\n\t(text \"note\" (at 10 10 0) (effects (font (size 1.27 1.27))) (uuid \"00000000-0000-0000-0000-000000000002\"))\n";
    const std::string original =
        "(kicad_sch\n\t(version 20261015)\n\t(generator \"test\")\n\t(uuid \"00000000-0000-0000-0000-000000000001\")\n\t(paper \"A4\")\n" + rest + ")\n";
    save(path, original);
    auto read = qicad::Schematic::readSettings(path);
    REQUIRE_OK(read);
    REQUIRE_OK(read->value.setSetting("title_block.rev", Json("B")));
    REQUIRE_OK(read->value.setSetting("paper", Json("A3 portrait")));
    REQUIRE_OK(read->value.writeSettings(path));
    CHECK_EQ(load(path), "(kicad_sch\n\t(version 20261015)\n\t(generator \"test\")\n\t(uuid \"00000000-0000-0000-0000-000000000001\")\n"
                         "\t(paper \"A3\" portrait)\n\t(title_block\n\t\t(rev \"B\")\n\t)\n" +
                             rest + ")\n");
    fs::remove_all(directory);
}
