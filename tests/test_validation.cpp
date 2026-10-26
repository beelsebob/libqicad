// Strict-mode errors, lenient-mode diagnostics and write-time validation.
#include <cmath>
#include <limits>
#include <string>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

/// Parse strictly and expect a failure with `code` whose message begins
/// with `path` (a JSON Pointer).
void expect_error(const std::string& text, kicad::ErrorCode code, const std::string& path) {
    const auto result = kicad::parse_project(text);
    if (result) {
        test::fail(__FILE__, __LINE__, "expected failure for: " + text);
        return;
    }
    if (result.error().code != code) {
        test::fail(__FILE__, __LINE__,
                   "wrong code " + std::string(kicad::to_string(result.error().code)) + " (" +
                       result.error().message + ") for: " + text);
    }
    if (!result.error().message.starts_with(path + ":")) {
        test::fail(__FILE__, __LINE__, "wrong location in \"" + result.error().message + "\", expected " + path);
    }
}

} // namespace

TEST_CASE("validation: syntax and structure") {
    const auto bad_json = kicad::parse_project("{\"meta\": ");
    REQUIRE(!bad_json);
    CHECK(bad_json.error().code == kicad::ErrorCode::InvalidJson);

    const auto array_root = kicad::parse_project("[]");
    REQUIRE(!array_root);
    CHECK(array_root.error().code == kicad::ErrorCode::TypeMismatch);

    // Lenient mode does not relax structural failures.
    const auto lenient_root = kicad::parse_project("42", kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE(!lenient_root);
    CHECK(lenient_root.error().code == kicad::ErrorCode::TypeMismatch);

    expect_error(R"({"erc": {"rule_severities": {"a": "error", "a": "ignore"}}})", kicad::ErrorCode::DuplicateKey,
                 "/erc/rule_severities/a");
    expect_error(R"({"sheets": [["5f1b6c2e-9a4d-4c1e-8b7a-0d2e3f4a5b6c", "x"], {"k": 1, "k": 2}]})",
                 kicad::ErrorCode::DuplicateKey, "/sheets/1/k");
}

TEST_CASE("validation: field types and ranges") {
    using kicad::ErrorCode;
    expect_error(R"({"meta": {"version": "4"}})", ErrorCode::TypeMismatch, "/meta/version");
    expect_error(R"({"meta": {"version": 4.0}})", ErrorCode::TypeMismatch, "/meta/version");
    expect_error(R"({"meta": {"version": 18446744073709551615}})", ErrorCode::OutOfRange, "/meta/version");
    expect_error(R"({"text_variables": {"A": 1}})", ErrorCode::TypeMismatch, "/text_variables/A");
    expect_error(R"({"schematic": {"drawing": {"junction_size_choice": 1.5}}})", ErrorCode::TypeMismatch,
                 "/schematic/drawing/junction_size_choice");
    expect_error(R"({"schematic": {"drawing": {"default_text_size": "50"}}})", ErrorCode::TypeMismatch,
                 "/schematic/drawing/default_text_size");
    expect_error(R"({"schematic": {"drawing": {"operating_point_overlay_v_range": 1}}})", ErrorCode::TypeMismatch,
                 "/schematic/drawing/operating_point_overlay_v_range");
    expect_error(R"({"schematic": {"drawing": {"field_names": 3}}})", ErrorCode::TypeMismatch,
                 "/schematic/drawing/field_names");
    expect_error(R"({"schematic": {"subpart_first_id": "A"}})", ErrorCode::TypeMismatch,
                 "/schematic/subpart_first_id");
    expect_error(R"({"schematic": {"bus_aliases": {"": ["A"]}}})", ErrorCode::InvalidValue,
                 "/schematic/bus_aliases/");
    expect_error(R"({"schematic": {"bus_aliases": {"B": [""]}}})", ErrorCode::InvalidValue,
                 "/schematic/bus_aliases/B/0");
    expect_error(R"({"schematic": {"top_level_sheets": [{"uuid": 7}]}})", ErrorCode::TypeMismatch,
                 "/schematic/top_level_sheets/0/uuid");
    expect_error(R"({"sheets": [["5f1b6c2e-9a4d-4c1e-8b7a-0d2e3f4a5b6c"]]})", ErrorCode::InvalidDimensions,
                 "/sheets/0");
    expect_error(R"({"erc": {"rule_severities": {"r": "fatal"}}})", ErrorCode::InvalidValue,
                 "/erc/rule_severities/r");
    expect_error(R"({"net_settings": {"classes": [{"name": "Default", "clearance": "0.2"}]}})",
                 ErrorCode::TypeMismatch, "/net_settings/classes/0/clearance");
    expect_error(R"({"net_settings": {"net_colors": [1]}})", ErrorCode::TypeMismatch, "/net_settings/net_colors");
    expect_error(R"({"net_settings": {"classes": null}})", ErrorCode::TypeMismatch, "/net_settings/classes");
    expect_error(R"({"net_settings": {"netclass_assignments": []}})", ErrorCode::TypeMismatch,
                 "/net_settings/netclass_assignments");
    expect_error(R"({"tuning_profiles": {"tuning_profiles_impedance_geometric": [{"type": "0"}]}})",
                 ErrorCode::TypeMismatch, "/tuning_profiles/tuning_profiles_impedance_geometric/0/type");
    expect_error(R"({"tuning_profiles": {"tuning_profiles_impedance_geometric": [{"via_overrides": [{"via_layer_from": 1}]}]}})",
                 ErrorCode::TypeMismatch,
                 "/tuning_profiles/tuning_profiles_impedance_geometric/0/via_overrides/0/via_layer_from");
    expect_error(R"({"board": {"design_settings": {"rules": {"min_clearance": true}}}})", ErrorCode::TypeMismatch,
                 "/board/design_settings/rules/min_clearance");
    expect_error(R"({"board": {"design_settings": {"rules": {"min_resolved_spokes": 1.5}}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/rules/min_resolved_spokes");
    expect_error(R"({"board": {"design_settings": {"teardrop_options": [{"td_curve_segcount": 1.5}]}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/teardrop_options/0/td_curve_segcount");
    expect_error(R"({"board": {"design_settings": {"teardrop_options": [{"td_target_name": 1}]}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/teardrop_options/0/td_target_name");
    expect_error(R"({"board": {"design_settings": {"teardrop_options": [{"td_onvia": 1}]}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/teardrop_options/0/td_onvia");
    expect_error(R"({"board": {"design_settings": {"rules": {"solder_mask_clearance": "0"}}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/rules/solder_mask_clearance");
    expect_error(R"({"board": {"design_settings": {"defaults": {"silk_text_upright": 0}}}})",
                 ErrorCode::TypeMismatch, "/board/design_settings/defaults/silk_text_upright");
    expect_error(R"({"board": {"design_settings": {"defaults": {"zones": {"z": []}}}}})", ErrorCode::TypeMismatch,
                 "/board/design_settings/defaults/zones/z");
    expect_error(R"({"board": {"design_settings": {"tuning_pattern_settings": {"diff_pair_defaults": {"corner_radius_percentage": 1.5}}}}})",
                 ErrorCode::TypeMismatch,
                 "/board/design_settings/tuning_pattern_settings/diff_pair_defaults/corner_radius_percentage");
    expect_error(R"({"board": {"3dviewports": [{"xx": "1"}]}})", ErrorCode::TypeMismatch, "/board/3dviewports/0/xx");
    expect_error(R"({"board": {"viewports": [{"w": "5"}]}})", ErrorCode::TypeMismatch, "/board/viewports/0/w");
    expect_error(R"({"time_domain_parameters": []})", ErrorCode::TypeMismatch, "/time_domain_parameters");
    expect_error(R"({"pcbnew": {"last_paths": {"step": null}}})", ErrorCode::TypeMismatch, "/pcbnew/last_paths/step");
    // JSON Pointer escaping of member names containing '/' and '~'.
    expect_error(R"({"text_variables": {"a/b~c": false}})", ErrorCode::TypeMismatch, "/text_variables/a~1b~0c");
}

TEST_CASE("validation: required members and uniqueness") {
    using kicad::ErrorCode;
    expect_error(R"({"net_settings": {"classes": [{"priority": 1}]}})", ErrorCode::MissingRequiredField,
                 "/net_settings/classes/0");
    expect_error(R"({"net_settings": {"classes": [{"name": "A"}, {"name": "A"}]}})", ErrorCode::DuplicateEntry,
                 "/net_settings/classes");
}

TEST_CASE("validation: pin map dimensions") {
    using kicad::ErrorCode;
    expect_error(R"({"erc": {"pin_map": [[0]]}})", ErrorCode::InvalidDimensions, "/erc/pin_map");
    std::string rows;
    for (int i = 0; i < 12; ++i) {
        rows += std::string(i ? "," : "") + (i == 3 ? "[0,0,0,0,0,0,0,0,0,0,0]" : "[0,0,0,0,0,0,0,0,0,0,0,0]");
    }
    expect_error(R"({"erc": {"pin_map": [)" + rows + "]}}", ErrorCode::InvalidDimensions, "/erc/pin_map/3");
    rows.clear();
    for (int i = 0; i < 12; ++i) {
        rows += std::string(i ? "," : "") + (i == 5 ? "[0,0,0,0,0,0,0,\"2\",0,0,0,0]" : "[0,0,0,0,0,0,0,0,0,0,0,0]");
    }
    expect_error(R"({"erc": {"pin_map": [)" + rows + "]}}", ErrorCode::TypeMismatch, "/erc/pin_map/5/7");
}

TEST_CASE("validation: component class conditions") {
    using kicad::ErrorCode;
    expect_error(R"({"component_class_settings": {"assignments": [{"conditions": {"VALUE": {}}}]}})",
                 ErrorCode::InvalidValue, "/component_class_settings/assignments/0/conditions/VALUE");
    expect_error(R"({"component_class_settings": {"assignments": [{"conditions": {"SIDE-x": {}}}]}})",
                 ErrorCode::InvalidValue, "/component_class_settings/assignments/0/conditions/SIDE-x");
    expect_error(R"({"component_class_settings": {"assignments": [{"conditions": {"SIDE-": {}}}]}})",
                 ErrorCode::InvalidValue, "/component_class_settings/assignments/0/conditions/SIDE-");
    expect_error(R"({"component_class_settings": {"assignments": [{"conditions_operator": "all"}]}})",
                 ErrorCode::InvalidValue, "/component_class_settings/assignments/0/conditions_operator");
}

TEST_CASE("validation: lenient mode collects diagnostics and preserves values") {
    const std::string text = R"({
        "meta": {"version": 4},
        "schematic": {"drawing": {"junction_size_choice": "9", "show_dnp_markers": true}},
        "net_settings": {"classes": [{"name": "Default"}, {"priority": 3}, {"name": "B", "clearance": "x"}]},
        "board": {"design_settings": {"track_widths": [0.2, "bad", 0.3]}}
    })";
    CHECK(!kicad::parse_project(text).has_value());

    const auto result = kicad::parse_project(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 4U);
    const kicad::Project& p = result->value;

    // Invalid member: dropped from the typed field, preserved in `extra`.
    CHECK(!p.schematic->drawing->junction_size_choice.has_value());
    CHECK(p.schematic->drawing->extra.at("junction_size_choice") == "9");
    CHECK_EQ(*p.schematic->drawing->show_dnp_markers, true);
    // Element missing a required member: dropped.
    CHECK_EQ(p.net_settings->classes->size(), 2U);
    CHECK(p.net_settings->classes->at(1).extra.at("clearance") == "x");
    // Invalid primitive array element: dropped.
    CHECK_EQ(p.board->design_settings->track_widths->size(), 2U);

    // Strict writing refuses the preserved invalid values; lenient writing keeps them.
    const auto strict = kicad::serialize_project(p);
    REQUIRE(!strict);
    CHECK(strict.error().code == kicad::ErrorCode::TypeMismatch);
    const auto lenient = kicad::project_to_json(p, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK((*lenient)["schematic"]["drawing"]["junction_size_choice"] == "9");

    const auto problems = kicad::validate_project(p);
    CHECK_EQ(problems.size(), 2U);
}

TEST_CASE("validation: lenient mode reports duplicate keys") {
    const auto result = kicad::parse_project(R"({"text_variables": {"A": "1", "A": "2"}})",
                                             kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    REQUIRE(result->diagnostics.size() == 1);
    CHECK(result->diagnostics[0].code == kicad::ErrorCode::DuplicateKey);
}

TEST_CASE("validation: writer rejects invalid models") {
    {
        kicad::Project p;
        p.net_settings = kicad::NetSettings{};
        p.net_settings->classes = std::vector<kicad::NetClass>(2);
        p.net_settings->classes->at(0).name = "Default";
        p.net_settings->classes->at(1).name = "Default";
        const auto r = kicad::serialize_project(p);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::DuplicateEntry);
        CHECK(r.error().message.starts_with("/net_settings/classes:"));
        CHECK_EQ(kicad::validate_project(p).size(), 1U);
    }
    {
        kicad::Project p;
        p.board = kicad::BoardSettings{};
        p.board->viewports = std::vector<kicad::Viewport>(1);
        p.board->viewports->at(0).x = std::numeric_limits<double>::quiet_NaN();
        // Non-finite numbers cannot be written even leniently.
        const auto r = kicad::serialize_project(p, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::OutOfRange);
        CHECK(r.error().message.starts_with("/board/viewports/0/x:"));
    }
    {
        kicad::Project p;
        p.text_variables = kicad::StringMap{{"A", std::string("\xC3\x28")}};
        const auto r = kicad::serialize_project(p, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidEncoding);
    }
    {
        kicad::Project p;
        kicad::ComponentClassAssignment a;
        kicad::ComponentClassCondition c;
        c.kind = kicad::ConditionKind::Side;
        a.conditions = std::vector{c, c};
        p.component_class_settings = kicad::ComponentClassSettings{};
        p.component_class_settings->assignments = std::vector{a};
        const auto r = kicad::serialize_project(p);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::DuplicateEntry);
    }
    {
        kicad::Project p;
        p.net_settings = kicad::NetSettings{};
        p.net_settings->extra = kicad::Json::array();
        const auto r = kicad::serialize_project(p);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::TypeMismatch);
    }
    {
        kicad::Project p;
        p.board = kicad::BoardSettings{};
        p.board->design_settings = kicad::DesignSettings{};
        p.board->design_settings->rules = kicad::DesignRules{};
        p.board->design_settings->rules->min_limits["clearance"] = 0.1;
        const auto r = kicad::serialize_project(p);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidValue);
    }
    {
        const auto r = kicad::serialize_project(kicad::Project{}, kicad::WriteOptions{.indent = 99});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidArgument);
    }
}

TEST_CASE("validation: version handling on write") {
    const auto newer = kicad::parse_project(R"({"meta": {"version": 5}})");
    REQUIRE_OK(newer); // Newer files can be read...
    const auto refused = kicad::serialize_project(*newer);
    REQUIRE(!refused); // ...but not written back without permission.
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    CHECK(kicad::serialize_project(*newer, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());

    const auto newer_group = kicad::parse_project(R"({"meta": {"version": 4}, "net_settings": {"meta": {"version": 6}}})");
    REQUIRE_OK(newer_group);
    const auto group_refused = kicad::serialize_project(*newer_group);
    REQUIRE(!group_refused);
    CHECK(group_refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    CHECK(group_refused.error().message.starts_with("/net_settings/meta/version:"));
    const auto downgraded =
        kicad::project_to_json(*newer_group, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(downgraded);
    CHECK((*downgraded)["net_settings"]["meta"]["version"] == kicad::versions::net_settings);
}

TEST_CASE("validation: values are not range-checked beyond the specification") {
    // Numbers, UUID-like strings and layer names are kept as written;
    // applications diagnose or clamp them when they use them.
    const auto project = kicad::parse_project(R"({
        "meta": {"version": -1},
        "sheets": [["not-a-uuid", "Root"]],
        "erc": {"pin_map": [[3,0,0,0,0,0,0,0,0,0,0,-1],[0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],
                            [0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],
                            [0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],
                            [0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0,0]]},
        "schematic": {"top_level_sheets": [{"uuid": "xyz"}], "annotate_start_num": -5,
                      "drawing": {"junction_size_choice": 9, "hop_over_size_choice": -1},
                      "subpart_id_separator": -1, "subpart_first_id": 55296},
        "net_settings": {"classes": [{"name": "Default", "clearance": -0.1}]},
        "tuning_profiles": {"tuning_profiles_impedance_geometric": [{
            "type": 7, "target_impedance": -50, "frequency": -1, "via_prop_delay": -3,
            "layer_entries": [{"signal_layer": "Not.A.Layer", "width": -1, "delay": -2}]}]},
        "board": {"viewports": [{"w": -5}],
                  "design_settings": {"track_widths": [-0.1], "rules": {"min_resolved_spokes": -1},
                      "tuning_pattern_settings": {"diff_pair_defaults": {"corner_radius_percentage": 250}}}}
    })");
    REQUIRE_OK(project);
    CHECK_EQ(*project->schematic->subpart_first_id, 55296);
    CHECK_EQ((*project->sheets)[0].uuid, kicad::Uuid("not-a-uuid"));
    // Numeric enumerations keep values outside the defined set.
    CHECK(static_cast<std::int64_t>((*project->erc->pin_map)[0][0]) == 3);
    CHECK(static_cast<std::int64_t>(*(*project->tuning_profiles->tuning_profiles_impedance_geometric)[0].type) == 7);
    // The writer retains everything, including the root version.
    const auto json = kicad::project_to_json(*project);
    REQUIRE_OK(json);
    CHECK((*json)["net_settings"]["classes"][0]["clearance"] == -0.1);
    CHECK((*json)["schematic"]["drawing"]["junction_size_choice"] == 9);
    CHECK((*json)["erc"]["pin_map"][0][11] == -1);
    CHECK((*json)["tuning_profiles"]["tuning_profiles_impedance_geometric"][0]["type"] == 7);
    CHECK((*json)["meta"]["version"] == -1);
}

TEST_CASE("validation: non-object, non-null net_settings maps are preserved in lenient mode") {
    const std::string text =
        R"({"meta": {"version": 4}, "net_settings": {"net_colors": null, "netclass_assignments": [], "net_chain_classes": {"c": "x"}}})";
    CHECK(!kicad::parse_project(text).has_value());
    const auto result = kicad::parse_project(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 1U);
    const auto& net = *result->value.net_settings;
    CHECK(net.net_colors && net.net_colors->empty());
    CHECK(!net.netclass_assignments.has_value()); // no assignments
    CHECK(net.extra.at("netclass_assignments") == kicad::Json::array());

    const auto json = kicad::project_to_json(result->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(json);
    CHECK(*json == kicad::Json::parse(text));
}
