// Reading, writing and round-tripping .kicad_pro documents.
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    kicad::Json parse_json(const std::string& text) {
        return kicad::Json::parse(text, nullptr, true, true);
    }

}  // namespace

TEST_CASE("project: full fixture parses with typed values") {
    const auto project = kicad::parse_project(fixture("full.kicad_pro"));
    REQUIRE_OK(project);
    const kicad::Project& p = *project;

    REQUIRE(p.meta() && p.meta()->version);
    CHECK_EQ(*p.meta()->version, 4);
    CHECK_EQ(*p.meta()->filename, std::string("full.kicad_pro"));

    REQUIRE(p.sheets() && p.sheets()->size() == 1);
    CHECK_EQ((*p.sheets())[0].name, std::string("Root"));
    REQUIRE(p.boards());
    CHECK(p.boards()->empty());

    REQUIRE(p.text_variables());
    CHECK_EQ(p.text_variables()->at("path/with/slash"), std::string("ok"));

    REQUIRE(p.schematic() && p.schematic()->drawing);
    const auto& drawing = *p.schematic()->drawing;
    CHECK_EQ(*drawing.junction_size_choice, 3);
    REQUIRE(drawing.field_names);
    REQUIRE(std::holds_alternative<std::vector<kicad::project::FieldNameTemplate>>(*drawing.field_names));
    CHECK_EQ(*std::get<0>(*drawing.field_names)[0].name, std::string("MPN"));
    CHECK_EQ(*drawing.default_text_size, 50.0);
    CHECK_EQ(*drawing.label_size_ratio, 0.375);
    CHECK_EQ(*drawing.operating_point_overlay_v_precision, 3);
    CHECK_EQ(*drawing.operating_point_overlay_i_range, std::string("~A"));
    // Member with no documented name is preserved, not interpreted.
    CHECK(drawing.extra.at("an_unnamed_prefix") == "[");
    CHECK_EQ(*p.schematic()->subpart_first_id, 65);
    CHECK(p.schematic()->extra.contains("ngspice"));
    CHECK_EQ(p.schematic()->bus_aliases->at("DATA").size(), 3U);

    REQUIRE(p.erc() && p.erc()->pin_map);
    CHECK(p.erc()->conflict(kicad::project::PinType::Output, kicad::project::PinType::Output) == kicad::project::PinConflict::Error);
    CHECK(p.erc()->conflict(kicad::project::PinType::Input, kicad::project::PinType::Unspecified) == kicad::project::PinConflict::Warning);
    CHECK(p.erc()->rule_severities->at("future_rule") == kicad::Severity::Ignore);
    CHECK_EQ(p.erc()->erc_exclusions->size(), 3U);

    REQUIRE(p.net_settings() && p.net_settings()->classes);
    CHECK_EQ(p.net_settings()->classes->size(), 2U);
    CHECK_EQ(*(*p.net_settings()->classes)[0].priority, 2147483647);
    CHECK_EQ(*(*p.net_settings()->classes)[0].wire_width, 6.0);
    // null is read as an empty map and remembered.
    REQUIRE(p.net_settings()->net_colors);
    CHECK(p.net_settings()->net_colors->empty());
    CHECK((p.net_settings()->null_maps == std::set<std::string>{"net_colors", "net_chain_netclasses"}));
    CHECK_EQ(p.net_settings()->net_chain_classes->at("chain"), std::string("Passives"));

    REQUIRE(p.component_class_settings() && p.component_class_settings()->assignments);
    const auto& assignment = (*p.component_class_settings()->assignments)[0];
    CHECK(*assignment.conditions_operator == kicad::project::ConditionsOperator::Any);
    REQUIRE(assignment.conditions && assignment.conditions->size() == 3);
    bool found_suffixed = false;
    for (const auto& condition : *assignment.conditions) {
        if (condition.key() == "REFERENCE-1") {
            found_suffixed = true;
            CHECK(condition.kind == kicad::project::ConditionKind::Reference);
            CHECK_EQ(condition.suffix, std::string("1"));
        }
    }
    CHECK(found_suffixed);

    REQUIRE(p.tuning_profiles() && p.tuning_profiles()->tuning_profiles_impedance_geometric);
    const auto& profile = (*p.tuning_profiles()->tuning_profiles_impedance_geometric)[0];
    CHECK(*profile.type == kicad::project::TuningProfileType::SingleEnded);
    CHECK_EQ(*profile.frequency, 1e9);
    CHECK_EQ(*(*profile.layer_entries)[0].width, 254000);
    CHECK_EQ(*(*profile.via_overrides)[0].via_layer_to, std::string("B.Cu"));
    CHECK_EQ(*(*profile.via_overrides)[0].delay, 20);

    REQUIRE(p.board() && p.board()->design_settings);
    const auto& ds = *p.board()->design_settings;
    CHECK_EQ(ds.track_widths->size(), 3U);
    REQUIRE(ds.rules);
    CHECK_EQ(ds.rules->min_limits.size(), 2U);
    CHECK_EQ(*ds.rules->min_resolved_spokes, 2);
    CHECK(!ds.rules->min_limits.contains("min_resolved_spokes"));
    CHECK_EQ(*ds.rules->solder_paste_clearance, -0.01);
    CHECK(ds.rules->extra.contains("future_rule"));
    REQUIRE(ds.defaults);
    CHECK_EQ(*ds.defaults->silk_line_width, 0.12);
    CHECK_EQ(*ds.defaults->copper_text.thickness, 0.3);
    CHECK_EQ(*ds.defaults->silk_text.italic, true);
    CHECK(!ds.defaults->fab_text.size_h.has_value());
    CHECK_EQ(*ds.defaults->apply_defaults_to_fp_barcodes, false);
    CHECK(ds.defaults->extra.contains("future_default"));
    REQUIRE(ds.defaults && ds.defaults->zones);
    CHECK(std::holds_alternative<bool>(ds.defaults->zones->values.at("thermal_relief")));
    CHECK(std::holds_alternative<std::int64_t>(ds.defaults->zones->values.at("fill_mode")));
    CHECK(std::holds_alternative<double>(ds.defaults->zones->values.at("min_clearance")));
    REQUIRE(ds.teardrop_options);
    const auto& td = (*ds.teardrop_options)[0];
    CHECK_EQ(*td.td_curve_segcount, 5);
    CHECK_EQ(*td.td_onvia, true);
    CHECK_EQ(*td.td_maxheight, 2.0);
    CHECK(td.extra.contains("other"));
    // Unknown td_* members of any type are preserved, not rejected.
    CHECK(td.extra.at("td_extension") == "string-valued");
    const auto& params = (*ds.teardrop_parameters)[0];
    CHECK_EQ(*params.td_target_name, std::string("round"));
    CHECK_EQ(*params.td_allow_use_two_tracks, true);
    CHECK(params.extra.at("td_future") == kicad::Json::array({1}));

    REQUIRE(p.board()->viewports_3d);
    CHECK_EQ(*(*p.board()->viewports_3d)[0].matrix[14], -10.5);
    CHECK_EQ(*(*p.board()->layer_presets)[0].active_layer, 0);
    CHECK(!(*p.board()->layer_pairs)[1].name.has_value());

    REQUIRE(p.pcbnew() && p.pcbnew()->last_paths);
    CHECK_EQ(*p.pcbnew()->last_paths->step, std::string("out.step"));

    CHECK(p.extra().contains("future_root_member"));
}

TEST_CASE("project: round trip is lossless") {
    const std::string original = fixture("full.kicad_pro");
    const auto first = kicad::parse_project(original);
    REQUIRE_OK(first);
    const auto text = kicad::serialize_project(*first);
    REQUIRE_OK(text);
    const auto second = kicad::parse_project(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);

    CHECK(parse_json(*text) == parse_json(original));
}

TEST_CASE("project: unknown members survive and typed members win") {
    auto project = kicad::parse_project(R"({
        "meta": {"version": 4, "x-meta": 1},
        "net_settings": {"classes": [{"name": "Default", "x-class": {"a": 1}}], "x-net": "kept"},
        "x-root": [1, 2]
    })");
    REQUIRE_OK(project);
    CHECK((*project).net_settings()->extra.at("x-net") == "kept");
    CHECK((*project).net_settings()->classes->at(0).extra.at("x-class").at("a") == 1);

    // A typed member overrides an `extra` member with the same name.
    project->net_settings()->classes->at(0).extra["name"] = "Shadowed";
    const auto json = kicad::project_to_json(*project);
    REQUIRE_OK(json);
    CHECK((*json)["net_settings"]["classes"][0]["name"] == "Default");
    CHECK((*json)["meta"]["x-meta"] == 1);
    CHECK((*json)["x-root"] == kicad::Json::array({1, 2}));
}

TEST_CASE("project: comments are accepted, output is plain JSON") {
    const auto project = kicad::parse_project(R"({
        // line comment
        "meta": { "version": 4 /* block comment */ }
    })");
    REQUIRE_OK(project);
    const auto text = kicad::serialize_project(*project);
    REQUIRE_OK(text);
    CHECK(text->find("//") == std::string::npos);
    CHECK(kicad::Json::accept(*text));
}

TEST_CASE("project: writer retains an existing version and stamps a missing one") {
    auto project = kicad::parse_project(R"({"meta": {"version": 1}})");
    REQUIRE_OK(project);
    const auto json = kicad::project_to_json(*project);
    REQUIRE_OK(json);
    CHECK((*json)["meta"]["version"] == 1);

    const auto empty = kicad::project_to_json(kicad::Project{});
    REQUIRE_OK(empty);
    CHECK((*empty)["meta"]["version"] == kicad::project::versions::current);
}

TEST_CASE("project: a new project emits the minimal interoperable members") {
    const auto json = kicad::project_to_json(kicad::Project());
    REQUIRE_OK(json);
    CHECK((*json)["meta"]["version"] == kicad::project::versions::current);
    CHECK((*json)["text_variables"] == kicad::Json::object());
    CHECK((*json)["net_settings"]["meta"]["version"] == kicad::project::versions::net_settings);
    CHECK_EQ(json->size(), 3U);
}

TEST_CASE("project: null net_settings maps") {
    const std::string text = R"({"net_settings": {"net_colors": null, "netclass_assignments": null,
                                 "net_chain_classes": null, "net_chain_netclasses": null}})";
    auto project = kicad::parse_project(text);
    REQUIRE_OK(project);  // null is valid for these four maps, even strictly
    auto& net = *project->net_settings();
    CHECK(net.netclass_assignments && net.netclass_assignments->empty());
    CHECK_EQ(net.null_maps.size(), 4U);

    // Untouched maps are written back as null.
    const auto unchanged = kicad::project_to_json(*project);
    REQUIRE_OK(unchanged);
    CHECK((*unchanged)["net_settings"]["net_colors"].is_null());
    CHECK((*unchanged)["net_settings"]["netclass_assignments"].is_null());

    // An edited map is written as an object.
    (*net.netclass_assignments)["/GND"] = kicad::StringList{"Power"};
    const auto edited = kicad::project_to_json(*project);
    REQUIRE_OK(edited);
    CHECK((*edited)["net_settings"]["netclass_assignments"]["/GND"][0] == "Power");
    CHECK((*edited)["net_settings"]["net_chain_classes"].is_null());

    // Only the four nullable maps may be listed.
    net.null_maps.insert("classes");
    const auto bad = kicad::project_to_json(*project);
    REQUIRE(!bad);
    CHECK(bad.error().code == kicad::ErrorCode::InvalidValue);
}

TEST_CASE("project: building a project from code") {
    kicad::Project project = kicad::Project();
    kicad::project::NetSettings net;
    net.meta = kicad::Meta{.version = kicad::project::versions::net_settings, .filename = std::nullopt, .extra = kicad::Json::object()};
    kicad::project::NetClass cls;
    cls.name = "Default";
    cls.clearance = 0.2;
    net.classes = std::vector{cls};
    net.netclass_assignments = std::map<std::string, kicad::StringList>{};
    project.net_settings() = net;

    kicad::project::ErcSettings erc;
    kicad::project::PinMap map{};
    map[1][1] = kicad::project::PinConflict::Error;
    erc.pin_map = map;
    project.erc() = erc;

    kicad::project::ComponentClassAssignment assignment;
    assignment.conditions_operator = kicad::project::ConditionsOperator::All;
    kicad::project::ComponentClassCondition first;
    first.kind = kicad::project::ConditionKind::SheetName;
    first.primary = "/power/";
    kicad::project::ComponentClassCondition second = first;
    second.suffix = "2";
    assignment.conditions = std::vector{first, second};
    project.component_class_settings() = kicad::project::ComponentClassSettings{};
    project.component_class_settings()->assignments = std::vector{assignment};

    const auto text = kicad::serialize_project(project);
    REQUIRE_OK(text);
    const auto json = parse_json(*text);
    CHECK(json["net_settings"]["netclass_assignments"].is_object());
    CHECK(json["erc"]["pin_map"][1][1] == 2);
    CHECK(json["component_class_settings"]["assignments"][0]["conditions"].contains("SHEET_NAME-2"));
    const auto reread = kicad::parse_project(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == project);
}

TEST_CASE("project: legacy single-string field_names form") {
    const auto project = kicad::parse_project(R"({"schematic": {"drawing": {"field_names": "legacy"}}})");
    REQUIRE_OK(project);
    CHECK(std::get<std::string>(*project->schematic()->drawing->field_names) == "legacy");
    const auto json = kicad::project_to_json(*project);
    REQUIRE_OK(json);
    CHECK((*json)["schematic"]["drawing"]["field_names"] == "legacy");
}
