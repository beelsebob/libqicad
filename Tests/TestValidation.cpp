/// @file
/// Strict-mode errors, lenient-mode diagnostics and write-time validation.
#include <cmath>
#include <limits>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/BoardSettings.hpp"
#include "QiCad/Project/BoardViewSettings.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/DesignSettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "TestFramework.hpp"

namespace {

    /// Parse strictly and expect a failure with `code` whose message begins
    /// with `path` (a JSON Pointer).
    void expectError(const std::string& text, qicad::ErrorCode code, const std::string& path) {
        const auto result = qicad::Project::parse(text);
        if (result) {
            test::fail(__FILE__, __LINE__, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code) {
            test::fail(__FILE__, __LINE__,
                       "wrong code " + std::string(qicad::to_string(result.error().code)) + " (" + result.error().message + ") for: " + text);
        }
        if (!result.error().message.starts_with(path + ":")) {
            test::fail(__FILE__, __LINE__, "wrong location in \"" + result.error().message + "\", expected " + path);
        }
    }

}  // namespace

TEST_CASE("validation: syntax and structure") {
    const auto badJson = qicad::Project::parse("{\"meta\": ");
    REQUIRE(!badJson);
    CHECK(badJson.error().code == qicad::ErrorCode::InvalidJson);

    const auto arrayRoot = qicad::Project::parse("[]");
    REQUIRE(!arrayRoot);
    CHECK(arrayRoot.error().code == qicad::ErrorCode::TypeMismatch);

    // Lenient mode does not relax structural failures.
    const auto lenientRoot = qicad::Project::parse("42", qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(!lenientRoot);
    CHECK(lenientRoot.error().code == qicad::ErrorCode::TypeMismatch);

    expectError(R"({"erc": {"rule_severities": {"a": "error", "a": "ignore"}}})", qicad::ErrorCode::DuplicateKey, "/erc/rule_severities/a");
    expectError(R"({"sheets": [["5f1b6c2e-9a4d-4c1e-8b7a-0d2e3f4a5b6c", "x"], {"k": 1, "k": 2}]})", qicad::ErrorCode::DuplicateKey, "/sheets/1/k");
}

TEST_CASE("validation: field types and ranges") {
    using qicad::ErrorCode;
    expectError(R"({"meta": {"version": "4"}})", ErrorCode::TypeMismatch, "/meta/version");
    expectError(R"({"meta": {"version": 4.0}})", ErrorCode::TypeMismatch, "/meta/version");
    expectError(R"({"meta": {"version": 18446744073709551615}})", ErrorCode::OutOfRange, "/meta/version");
    expectError(R"({"text_variables": {"A": 1}})", ErrorCode::TypeMismatch, "/text_variables/A");
    expectError(R"({"schematic": {"drawing": {"junction_size_choice": 1.5}}})", ErrorCode::TypeMismatch, "/schematic/drawing/junction_size_choice");
    expectError(R"({"schematic": {"drawing": {"default_text_size": "50"}}})", ErrorCode::TypeMismatch, "/schematic/drawing/default_text_size");
    expectError(R"({"schematic": {"drawing": {"operating_point_overlay_v_range": 1}}})", ErrorCode::TypeMismatch,
                "/schematic/drawing/operating_point_overlay_v_range");
    expectError(R"({"schematic": {"drawing": {"field_names": 3}}})", ErrorCode::TypeMismatch, "/schematic/drawing/field_names");
    expectError(R"({"schematic": {"subpart_first_id": "A"}})", ErrorCode::TypeMismatch, "/schematic/subpart_first_id");
    expectError(R"({"schematic": {"bus_aliases": {"": ["A"]}}})", ErrorCode::InvalidValue, "/schematic/bus_aliases/");
    expectError(R"({"schematic": {"bus_aliases": {"B": [""]}}})", ErrorCode::InvalidValue, "/schematic/bus_aliases/B/0");
    expectError(R"({"schematic": {"top_level_sheets": [{"uuid": 7}]}})", ErrorCode::TypeMismatch, "/schematic/top_level_sheets/0/uuid");
    expectError(R"({"sheets": [["5f1b6c2e-9a4d-4c1e-8b7a-0d2e3f4a5b6c"]]})", ErrorCode::InvalidDimensions, "/sheets/0");
    expectError(R"({"erc": {"rule_severities": {"r": "fatal"}}})", ErrorCode::InvalidValue, "/erc/rule_severities/r");
    expectError(R"({"net_settings": {"classes": [{"name": "Default", "clearance": "0.2"}]}})", ErrorCode::TypeMismatch, "/net_settings/classes/0/clearance");
    expectError(R"({"net_settings": {"net_colors": [1]}})", ErrorCode::TypeMismatch, "/net_settings/net_colors");
    expectError(R"({"net_settings": {"classes": null}})", ErrorCode::TypeMismatch, "/net_settings/classes");
    expectError(R"({"net_settings": {"netclass_assignments": []}})", ErrorCode::TypeMismatch, "/net_settings/netclass_assignments");
    expectError(R"({"tuning_profiles": {"tuning_profiles_impedance_geometric": [{"type": "0"}]}})", ErrorCode::TypeMismatch,
                "/tuning_profiles/tuning_profiles_impedance_geometric/0/type");
    expectError(R"({"tuning_profiles": {"tuning_profiles_impedance_geometric": [{"via_overrides": [{"via_layer_from": 1}]}]}})", ErrorCode::TypeMismatch,
                "/tuning_profiles/tuning_profiles_impedance_geometric/0/via_overrides/0/via_layer_from");
    expectError(R"({"board": {"design_settings": {"rules": {"min_clearance": true}}}})", ErrorCode::TypeMismatch, "/board/design_settings/rules/min_clearance");
    expectError(R"({"board": {"design_settings": {"rules": {"min_resolved_spokes": 1.5}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/rules/min_resolved_spokes");
    expectError(R"({"board": {"design_settings": {"teardrop_options": [{"td_curve_segcount": 1.5}]}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/teardrop_options/0/td_curve_segcount");
    expectError(R"({"board": {"design_settings": {"teardrop_options": [{"td_target_name": 1}]}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/teardrop_options/0/td_target_name");
    expectError(R"({"board": {"design_settings": {"teardrop_options": [{"td_onvia": 1}]}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/teardrop_options/0/td_onvia");
    expectError(R"({"board": {"design_settings": {"rules": {"solder_mask_clearance": "0"}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/rules/solder_mask_clearance");
    expectError(R"({"board": {"design_settings": {"defaults": {"silk_text_upright": 0}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/defaults/silk_text_upright");
    expectError(R"({"board": {"design_settings": {"defaults": {"zones": {"fill_mode": 0.5}}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/defaults/zones/fill_mode");
    expectError(R"({"board": {"design_settings": {"defaults": {"dimensions": {"arrow_length": 1.27}}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/defaults/dimensions/arrow_length");
    expectError(R"({"board": {"design_settings": {"defaults": {"dimension_units": true}}}})", ErrorCode::TypeMismatch,
                "/board/design_settings/defaults/dimension_units");
    expectError(R"({"schematic": {"drawing": {"intersheets_ref_prefix": 1}}})", ErrorCode::TypeMismatch, "/schematic/drawing/intersheets_ref_prefix");
    expectError(R"({"board": {"design_settings": {"tuning_pattern_settings": {"diff_pair_defaults": {"corner_radius_percentage": 1.5}}}}})",
                ErrorCode::TypeMismatch, "/board/design_settings/tuning_pattern_settings/diff_pair_defaults/corner_radius_percentage");
    expectError(R"({"board": {"3dviewports": [{"xx": "1"}]}})", ErrorCode::TypeMismatch, "/board/3dviewports/0/xx");
    expectError(R"({"board": {"viewports": [{"w": "5"}]}})", ErrorCode::TypeMismatch, "/board/viewports/0/w");
    expectError(R"({"time_domain_parameters": []})", ErrorCode::TypeMismatch, "/time_domain_parameters");
    expectError(R"({"pcbnew": {"last_paths": {"step": null}}})", ErrorCode::TypeMismatch, "/pcbnew/last_paths/step");
    // JSON Pointer escaping of member names containing '/' and '~'.
    expectError(R"({"text_variables": {"a/b~c": false}})", ErrorCode::TypeMismatch, "/text_variables/a~1b~0c");
}

TEST_CASE("validation: required members and uniqueness") {
    using qicad::ErrorCode;
    expectError(R"({"net_settings": {"classes": [{"priority": 1}]}})", ErrorCode::MissingRequiredField, "/net_settings/classes/0");
    expectError(R"({"net_settings": {"classes": [{"name": "A"}, {"name": "A"}]}})", ErrorCode::DuplicateEntry, "/net_settings/classes");
}

TEST_CASE("validation: pin map dimensions") {
    using qicad::ErrorCode;
    expectError(R"({"erc": {"pin_map": [[0]]}})", ErrorCode::InvalidDimensions, "/erc/pin_map");
    std::string rows;
    for (int i = 0; i < 12; ++i) {
        rows += std::string(i ? "," : "") + (i == 3 ? "[0,0,0,0,0,0,0,0,0,0,0]" : "[0,0,0,0,0,0,0,0,0,0,0,0]");
    }
    expectError(R"({"erc": {"pin_map": [)" + rows + "]}}", ErrorCode::InvalidDimensions, "/erc/pin_map/3");
    rows.clear();
    for (int i = 0; i < 12; ++i) {
        rows += std::string(i ? "," : "") + (i == 5 ? "[0,0,0,0,0,0,0,\"2\",0,0,0,0]" : "[0,0,0,0,0,0,0,0,0,0,0,0]");
    }
    expectError(R"({"erc": {"pin_map": [)" + rows + "]}}", ErrorCode::TypeMismatch, "/erc/pin_map/5/7");
}

TEST_CASE("validation: component class conditions") {
    using qicad::ErrorCode;
    expectError(R"({"component_class_settings": {"assignments": [{"conditions": {"VALUE": {}}}]}})", ErrorCode::InvalidValue,
                "/component_class_settings/assignments/0/conditions/VALUE");
    expectError(R"({"component_class_settings": {"assignments": [{"conditions": {"SIDE-x": {}}}]}})", ErrorCode::InvalidValue,
                "/component_class_settings/assignments/0/conditions/SIDE-x");
    expectError(R"({"component_class_settings": {"assignments": [{"conditions": {"SIDE-": {}}}]}})", ErrorCode::InvalidValue,
                "/component_class_settings/assignments/0/conditions/SIDE-");
    expectError(R"({"component_class_settings": {"assignments": [{"conditions_operator": "all"}]}})", ErrorCode::InvalidValue,
                "/component_class_settings/assignments/0/conditions_operator");
}

TEST_CASE("validation: lenient mode collects diagnostics and preserves values") {
    const std::string text = R"({
        "meta": {"version": 4},
        "schematic": {"drawing": {"junction_size_choice": "9", "show_dnp_markers": true}},
        "net_settings": {"classes": [{"name": "Default"}, {"priority": 3}, {"name": "B", "clearance": "x"}]},
        "board": {"design_settings": {"track_widths": [0.2, "bad", 0.3]}}
    })";
    CHECK(!qicad::Project::parse(text).has_value());

    const auto result = qicad::Project::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 4U);
    const qicad::Project& p = result->value;

    // Invalid member: dropped from the typed field, preserved in `extra`.
    CHECK(!p.schematicSettings()->drawing->junctionSizeChoice.has_value());
    CHECK(p.schematicSettings()->drawing->extra.at("junction_size_choice") == "9");
    CHECK_EQ(*p.schematicSettings()->drawing->showDnpMarkers, true);
    // Element missing a required member: dropped.
    CHECK_EQ(p.netSettings()->classes.size(), 2U);
    CHECK(p.netSettings()->classes.at(1).extra.at("clearance") == "x");
    // Invalid primitive array element: dropped.
    CHECK_EQ(p.boardSettings()->designSettings->trackWidths.size(), 2U);

    // Strict writing refuses the preserved invalid values; lenient writing keeps them.
    const auto strict = p.serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == qicad::ErrorCode::TypeMismatch);
    const auto lenient = p.toJson(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK((*lenient)["schematic"]["drawing"]["junction_size_choice"] == "9");

    const auto problems = p.validate();
    CHECK_EQ(problems.size(), 2U);
}

TEST_CASE("validation: lenient mode reports duplicate keys") {
    const auto result = qicad::Project::parse(R"({"text_variables": {"A": "1", "A": "2"}})", qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    REQUIRE(result->diagnostics.size() == 1);
    CHECK(result->diagnostics[0].code == qicad::ErrorCode::DuplicateKey);
}

TEST_CASE("validation: writer rejects invalid models") {
    {
        qicad::Project p;
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setNetSettings(qicad::project::NetSettings{}); }));
        {
            auto changed = *p.netSettings();
            changed.classes = std::vector<qicad::project::NetClass>(2);
            changed.classes.at(0).name = "Default";
            changed.classes.at(1).name = "Default";
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setNetSettings(changed); }));
        }
        const auto r = p.serialize();
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::DuplicateEntry);
        CHECK(r.error().message.starts_with("/net_settings/classes:"));
        CHECK_EQ(p.validate().size(), 1U);
    }
    {
        qicad::Project p;
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(qicad::project::BoardSettings{}); }));
        {
            auto changed = *p.boardSettings();
            changed.viewports = std::vector<qicad::project::Viewport>(1);
            changed.viewports.at(0).x = std::numeric_limits<double>::quiet_NaN();
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(changed); }));
        }
        // Non-finite numbers cannot be written even leniently.
        const auto r = p.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::OutOfRange);
        CHECK(r.error().message.starts_with("/board/viewports/0/x:"));
    }
    {
        qicad::Project p;
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setTextVariables(qicad::StringMap{{"A", std::string("\xC3\x28")}}); }));
        const auto r = p.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::InvalidEncoding);
    }
    {
        qicad::Project p;
        qicad::project::ComponentClassAssignment a;
        qicad::project::ComponentClassCondition c;
        c.kind = qicad::project::ConditionKind::Side;
        a.conditions = std::vector{c, c};
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setComponentClassSettings(qicad::project::ComponentClassSettings{}); }));
        {
            auto changed = *p.componentClassSettings();
            changed.assignments = std::vector{a};
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setComponentClassSettings(changed); }));
        }
        const auto r = p.serialize();
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::DuplicateEntry);
    }
    {
        qicad::Project p;
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setNetSettings(qicad::project::NetSettings{}); }));
        {
            auto changed = *p.netSettings();
            changed.extra = qicad::Json::array();
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setNetSettings(changed); }));
        }
        const auto r = p.serialize();
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::TypeMismatch);
    }
    {
        qicad::Project p;
        REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(qicad::project::BoardSettings{}); }));
        {
            auto changed = *p.boardSettings();
            changed.designSettings = qicad::project::DesignSettings{};
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(changed); }));
        }
        {
            auto changed = *p.boardSettings();
            changed.designSettings->rules = qicad::project::DesignRules{};
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(changed); }));
        }
        {
            auto changed = *p.boardSettings();
            changed.designSettings->rules->minLimits["clearance"] = 0.1;
            REQUIRE_OK(p.transaction("Edit", [&](auto& m) { m.setBoardSettings(changed); }));
        }
        const auto r = p.serialize();
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::InvalidValue);
    }
    {
        const auto r = qicad::Project{}.serialize(qicad::WriteOptions{.indent = 99});
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::InvalidArgument);
    }
}

TEST_CASE("validation: version handling on write") {
    const auto newer = qicad::Project::parse(R"({"meta": {"version": 5}})");
    REQUIRE_OK(newer);  // Newer files can be read...
    const auto refused = newer->serialize();
    REQUIRE(!refused);  // ...but not written back without permission.
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    CHECK(newer->serialize(qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());

    const auto newerGroup = qicad::Project::parse(R"({"meta": {"version": 4}, "net_settings": {"meta": {"version": 6}}})");
    REQUIRE_OK(newerGroup);
    const auto groupRefused = newerGroup->serialize();
    REQUIRE(!groupRefused);
    CHECK(groupRefused.error().code == qicad::ErrorCode::UnsupportedVersion);
    CHECK(groupRefused.error().message.starts_with("/net_settings/meta/version:"));
    const auto downgraded = newerGroup->toJson(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(downgraded);
    CHECK((*downgraded)["net_settings"]["meta"]["version"] == qicad::project::versions::netSettings);
}

TEST_CASE("validation: values are not range-checked beyond the specification") {
    // Numbers, UUID-like strings and layer names are kept as written;
    // applications diagnose or clamp them when they use them.
    const auto project = qicad::Project::parse(R"({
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
    CHECK_EQ(*project->schematicSettings()->subpartFirstId, 55296);
    CHECK_EQ((project->_legacy().sheets())[0].uuid, qicad::Uuid("not-a-uuid"));
    // Numeric enumerations keep values outside the defined set.
    CHECK(static_cast<std::int64_t>((*project->ercSettings()->pinMap)[0][0]) == 3);
    CHECK(static_cast<std::int64_t>(*(project->tuningProfiles()->tuningProfilesImpedanceGeometric)[0].type) == 7);
    // The writer retains everything, including the root version.
    const auto json = project->toJson();
    REQUIRE_OK(json);
    CHECK((*json)["net_settings"]["classes"][0]["clearance"] == -0.1);
    CHECK((*json)["schematic"]["drawing"]["junction_size_choice"] == 9);
    CHECK((*json)["erc"]["pin_map"][0][11] == -1);
    CHECK((*json)["tuning_profiles"]["tuning_profiles_impedance_geometric"][0]["type"] == 7);
    CHECK((*json)["meta"]["version"] == -1);
}

TEST_CASE("validation: non-object, non-null net_settings maps are preserved in lenient mode") {
    const std::string text = R"({"meta": {"version": 4}, "net_settings": {"net_colors": null, "netclass_assignments": [], "net_chain_classes": {"c": "x"}}})";
    CHECK(!qicad::Project::parse(text).has_value());
    const auto result = qicad::Project::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 1U);
    const auto& net = *result->value.netSettings();
    CHECK(net.netColors.empty());
    CHECK(net.netclassAssignments.empty());  // no assignments
    CHECK(net.extra.at("netclass_assignments") == qicad::Json::array());

    const auto json = result->value.toJson(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(json);
    CHECK(*json == qicad::Json::parse(text));
}
