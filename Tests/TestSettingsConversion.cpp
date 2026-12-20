/// @file
/// Projects and local state from older schemas (ReadOptions::upgradeSettings),
/// and the KiCad 10 compatibility of projects, local state and jobsets
/// (WriteOptions::release, compatibility()).
#include <string>
#include <utility>

#include "QiCad/Compatibility.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/Versions.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Json;
    using qicad::KiCadRelease;

    const std::string first = "11111111-1111-4111-8111-111111111111";
    const std::string second = "22222222-2222-4222-8222-222222222222";
    const std::string nil = "00000000-0000-0000-0000-000000000000";

    template <class Doc>
    qicad::Result<qicad::ReadResult<Doc>> upgraded(const std::string& json) {
        return Doc::parse(json, qicad::ReadOptions{.upgradeSettings = true});
    }

    /// The upgraded project, as it is written.
    Json project(const std::string& json) {
        const auto read = upgraded<qicad::Project>(json);
        REQUIRE_OK(read);
        const auto out = read->value.toJson();
        REQUIRE_OK(out);
        return *out;
    }

    Json localState(const std::string& json) {
        const auto read = upgraded<qicad::LocalState>(json);
        REQUIRE_OK(read);
        const auto out = read->value.toJson();
        REQUIRE_OK(out);
        return *out;
    }

    template <class Doc>
    void refuses(const std::string& json, const std::string& why) {
        const auto read = upgraded<Doc>(json);
        REQUIRE(!read);
        if (read.error().message.find(why) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected \"" + why + "\" in: " + read.error().message);
        }
    }

    /// The project as KiCad 10 is given it: the gate and the serialization are
    /// separate calls now, and this composes them the way a caller that
    /// enforces the findings does.
    qicad::Result<Json> forTen(const std::string& json, qicad::Validation validation = qicad::Validation::Strict) {
        const auto read = qicad::Project::parse(json);
        REQUIRE_OK(read);
        if (const auto error = qicad::refusal(read->compatibility(KiCadRelease::V10), KiCadRelease::V10, validation)) {
            return std::unexpected(*error);
        }
        return read->toJson(qicad::WriteOptions{.validation = validation, .release = KiCadRelease::V10});
    }

    void refusedForTen(const std::string& json, const std::string& why) {
        const auto out = forTen(json);
        REQUIRE(!out);
        CHECK(out.error().code == qicad::ErrorCode::ConversionRefused);
        if (out.error().message.find(why) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected \"" + why + "\" in: " + out.error().message);
        }
    }

}  // namespace

TEST_CASE("settings upgrade: a project's own schema") {
    const Json out = project(R"({"meta": {"version": 1}, "schematic": {"bus_aliases": {}}, "board": {"layer_presets": [
        {"name": "A", "activeLayer": 31, "layers": [0, 1, 30, 31, 32, 39, 44, 49, 50, 58], "renderLayers": [125, 130, 131, 144, 169, 170, 999]},
        {"name": "B", "activeLayer": -2}]}})");
    CHECK_EQ(out["meta"]["version"].get<int>(), 4);
    CHECK(!out["schematic"].contains("bus_aliases"));
    const Json& preset = out["board"]["layer_presets"][0];
    CHECK(preset["layers"] == Json::array({0, 4, 62, 2, 11, 1, 25, 35, 39, 55}));
    CHECK_EQ(preset["activeLayer"].get<int>(), 2);
    CHECK(preset["renderLayers"] == Json::array({"vias", "footprint_text", "tracks", "board_outline_area", "ly_points"}));
    CHECK_EQ(out["board"]["layer_presets"][1]["activeLayer"].get<int>(), -2);
    // From each version, only the steps after it are made.
    CHECK(project(R"({"meta": {"version": 2}, "board": {"layer_presets": [{"layers": [31]}]}})")["board"]["layer_presets"][0]["layers"] == Json::array({31}));
    CHECK(project(R"({"meta": {"version": 4}, "schematic": {"meta": {"version": 1}, "bus_aliases": {}}})")["schematic"]["bus_aliases"] == Json::object());
    CHECK(project(R"({"meta": {"version": 3}, "schematic": {"meta": {"version": 1}, "bus_aliases": {"A": ["B"]}}})")["schematic"]["bus_aliases"].size() == 1);
    refuses<qicad::Project>(R"({"meta": {"version": 4}, "schematic": {"bus_aliases": {"A": ["B"]}}})", "the schema of its schematic");

    refuses<qicad::Project>(R"({"meta": {"version": 0}})", "not documented");
    refuses<qicad::Project>(R"({"meta": {}})", "does not say which version");
    refuses<qicad::Project>(R"({"meta": {"version": 5}})", "newer than 4");
    refuses<qicad::Project>(R"({"meta": {"version": 1}, "board": {"layer_presets": [{"layers": [60]}]}})", "old number 60");
    refuses<qicad::Project>(R"({"meta": {"version": 3}, "erc": {"rule_severities": {}}})", "the schema of its erc");
    // The schematic group's own 0 -> 1 migration copies the stored numeric
    // text-offset ratio to the label size ratio, and stamps the version.
    {
        const Json migrated = project(R"({"meta": {"version": 4}, "schematic": {"meta": {"version": 0},
            "drawing": {"text_offset_ratio": 0.25, "label_size_ratio": 0.5}}})");
        CHECK_EQ(migrated["schematic"]["meta"]["version"].get<int>(), 1);
        CHECK_EQ(migrated["schematic"]["drawing"]["label_size_ratio"].get<double>(), 0.25);
    }
    // Without a stored ratio there is nothing to copy.
    CHECK_EQ(project(R"({"meta": {"version": 4}, "schematic": {"meta": {"version": 0}, "drawing": {"label_size_ratio": 0.5}}})")["schematic"]["drawing"]
                                                                                                                                ["label_size_ratio"]
                                                                                                                                    .get<double>(),
             0.5);
}

TEST_CASE("settings upgrade: net classes") {
    const Json out = project(R"({"meta": {"version": 3}, "net_settings": {"meta": {"version": 0},
        "classes": [{"name": "Default"}, {"name": "Fast", "nets": ["~CLK~", "D0"]}, {"name": "Slow", "nets": []}],
        "netclass_assignments": {"A": "Fast", "B": ""}}})")["net_settings"];
    CHECK_EQ(out["meta"]["version"].get<int>(), 5);
    CHECK(out["netclass_patterns"] ==
          Json::array({Json{{"pattern", "~{CLK}"}, {"netclass", "Fast"}}, Json{{"pattern", "D0"}, {"netclass", "Fast"}}}));
    CHECK(out["netclass_assignments"] == Json({{"A", Json::array({"Fast"})}, {"B", Json::array()}}));
    CHECK(!out["classes"][1].contains("nets"));
    CHECK_EQ(out["classes"][0]["priority"].get<std::int64_t>(), std::int64_t{2147483647});
    CHECK_EQ(out["classes"][1]["priority"].get<int>(), 0);
    CHECK_EQ(out["classes"][2]["priority"].get<int>(), 1);
    CHECK(out["classes"][1]["tuning_profile"] == "");
}

TEST_CASE("settings upgrade: rules, exclusions and tuning profiles") {
    const auto design = [](const std::string& version, const std::string& members) {
        return R"({"meta": {"version": 3}, "board": {"design_settings": {"meta": {"version": )" + version + "}, " + members + "}}}";
    };
    const auto precision = [&](const std::string& units) {
        const Json out = project(design("0", R"("defaults": {"dimension_units": )" + units + R"(, "dimension_precision": 1})"));
        return out["board"]["design_settings"]["defaults"]["dimension_precision"].get<int>();
    };
    CHECK_EQ(precision("0"), 4);
    CHECK_EQ(precision("1"), 1);
    CHECK_EQ(precision("2"), 3);
    refuses<qicad::Project>(design("0", R"("defaults": {"dimension_precision": 1})"), "units");
    refuses<qicad::Project>(design("1", R"("rules": {"solder_mask_clearance": 0.1})"), "this setting is now the board's");
    CHECK(project(design("2", R"("rules": {"solder_mask_clearance": 0.1})"))["board"]["design_settings"]["rules"].size() == 1);

    const auto read = upgraded<qicad::Project>(design("2", R"("drc_exclusions": ["clearance|1000|-20|)" + first + "|" + second +
                                                               R"(", ["text_height|5|6|)" + first + "|" + nil + R"(", "Small"], "nonsense"])"));
    REQUIRE_OK(read);
    REQUIRE(read->diagnostics.size() == 1);
    CHECK(read->diagnostics[0].message.find("drc_exclusions") != std::string::npos);
    const Json exclusions = (*read->value.toJson())["board"]["design_settings"]["drc_exclusions"];
    CHECK(exclusions[0]["marker"]["error_type"] == "DRCET_CLEARANCE");
    CHECK(exclusions[1]["marker"]["items"].size() == 1);
    CHECK(exclusions[1]["comment"] == "Small");
    CHECK(exclusions[2] == "nonsense");

    const Json electrical = project(R"({"meta": {"version": 3}, "erc": {"meta": {"version": 0}, "erc_exclusions": ["pin_not_connected|254000|127000|)" +
                                    first + "|" + nil + "|/" + second + "|/" + second + R"(|"]}})")["erc"];
    CHECK_EQ(electrical["meta"]["version"].get<int>(), 1);
    const Json& marker = electrical["erc_exclusions"][0]["marker"];
    CHECK(marker["position"]["x_nm"] == "25400000");
    CHECK(marker["items"].size() == 1);
    CHECK(marker["main_item_sheet_path"]["path"].size() == 1);
    CHECK(!marker.contains("aux_item_sheet_path"));

    const Json profile = project(R"({"meta": {"version": 3}, "tuning_profiles": {"meta": {"version": 0},
        "tuning_profiles_impedance_geometric": [{"profile_name": "P"}]}})")["tuning_profiles"]["tuning_profiles_impedance_geometric"][0];
    CHECK(profile["frequency"] == 1e9);
    CHECK(profile["model_solder_mask"] == false);
    CHECK(profile["net_chain_bridge_prop_delay"] == 0);
}

TEST_CASE("settings upgrade: local state") {
    const auto shown = [](int version, const std::string& items) {
        const Json out = localState(R"({"meta": {"version": )" + std::to_string(version) + R"(}, "board": {"visible_items": )" + items + "}}");
        CHECK_EQ(out["meta"]["version"].get<int>(), 7);
        return out["board"].value("visible_items", Json());
    };
    CHECK(shown(1, "[0, 22, 23]") == Json::array({"vias", "pads", "zones", "shapes", "subgrids", "via_stitching"}));
    CHECK(shown(2, "[24, 25, 99]") == Json::array({"drc_errors", "shapes", "subgrids", "via_stitching"}));
    CHECK(shown(4, "[41, 6]") == Json::array({"shapes", "subgrids", "via_stitching"}));
    CHECK(shown(6, "[\"vias\"]") == Json::array({"vias", "via_stitching"}));
    CHECK(shown(6, "[]").is_null());
    CHECK(shown(7, "[\"vias\"]") == Json::array({"vias"}));
    refuses<qicad::LocalState>(R"({"meta": {"version": 0}})", "not documented");
    refuses<qicad::LocalState>(R"({})", "does not say which version");
}

TEST_CASE("settings for KiCad 10: what converts") {
    const std::string marker = R"({"marker": {"error_type": "DRCET_CLEARANCE", "position": {"x_nm": "1000", "y_nm": "-20"}, "items": [{"value": ")" + first +
                               R"("}, {"value": ")" + second + R"("}]}})";
    const std::string small = R"({"marker": {"error_type": "DRCET_COPPER_SLIVER", "position": {"x_nm": "5", "y_nm": "6"}, "items": [{"value": ")" + first +
                              R"("}], "layer": "BL_In1_Cu"}, "comment": "Small"})";
    const std::string electrical = R"({"marker": {"error_type": "ERCET_PIN_NOT_CONNECTED", "position": {"x_nm": "25400000", "y_nm": "12700000"}, "items": [{"value": ")" +
                                   first + R"("}], "sheet_specific_path": {"path": [{"value": ")" + second + R"("}]}, "main_item_sheet_path": {"path": [{"value": ")" +
                                   second + R"("}]}}})";
    const std::string source =
        R"({"meta": {"version": 4}, "future": 1, "schematic": {"meta": {"version": 1}, "bus_aliases": {"DATA": ["D0", "D1"]}, "compare_symbols": {"field_texts": true}},
        "net_settings": {"meta": {"version": 5}, "classes": [{"name": "Default", "tuning_profile": "P"}], "net_chain_classes": null},
        "erc": {"meta": {"version": 1}, "erc_exclusions": [)" +
        electrical + R"(]},
        "board": {"design_settings": {"meta": {"version": 4}, "drc_exclusions": [)" +
        marker + ", " + small + R"(]}},
        "component_class_settings": {"meta": {"version": 0}, "assignments": [{"component_class": "C", "conditions_operator": "ALL",
            "conditions": {"CUSTOM": {"primary": "A.hasExactNetclass('Power') "}}}]},
        "tuning_profiles": {"meta": {"version": 2}, "tuning_profiles_impedance_geometric": [
            {"profile_name": "P", "frequency": 1000000000, "model_solder_mask": false, "net_chain_bridge_prop_delay": 0}]}})";
    // "future" is a member this library does not interpret: the conversion
    // keeps it, but an exact run refuses the document and a permissive one
    // writes it with the warning (conventions, "Opaque settings and exact
    // compatibility").
    const auto out = forTen(source, qicad::Validation::Lenient);
    REQUIRE_OK(out);
    CHECK_EQ((*out)["meta"]["version"].get<int>(), 3);
    CHECK_EQ((*out)["net_settings"]["meta"]["version"].get<int>(), 5);
    CHECK_EQ((*out)["erc"]["meta"]["version"].get<int>(), 0);
    CHECK_EQ((*out)["tuning_profiles"]["meta"]["version"].get<int>(), 0);
    CHECK((*out)["future"] == 1);
    CHECK(((*out)["schematic"]["bus_aliases"] == Json{{"DATA", Json::array({"D0", "D1"})}}));
    CHECK((*out)["tuning_profiles"]["tuning_profiles_impedance_geometric"] == Json::array({Json{{"profile_name", "P"}}}));
    const Json& design = (*out)["board"]["design_settings"];
    CHECK_EQ(design["meta"]["version"].get<int>(), 2);
    CHECK(design["drc_exclusions"] == Json::array({"clearance|1000|-20|" + first + "|" + second,
                                                   Json::array({"copper_sliver|5|6|" + first + "|" + nil + "|In1.Cu", "Small"})}));
    CHECK((*out)["erc"]["erc_exclusions"] ==
          Json::array({"pin_not_connected|254000|127000|" + first + "|" + nil + "|/" + second + "|/" + second + "|"}));

    // And back again.
    const Json back = project(out->dump());
    const auto same = qicad::Project::parse(source);
    REQUIRE_OK(same);
    CHECK(back["erc"] == (*same->toJson())["erc"]);
    CHECK(back["board"] == (*same->toJson())["board"]);

    // One already KiCad 10's, or older, stays at its versions.
    const auto older = forTen(R"({"meta": {"version": 2}, "net_settings": {"meta": {"version": 4}}})");
    REQUIRE_OK(older);
    CHECK_EQ((*older)["meta"]["version"].get<int>(), 2);
    CHECK_EQ((*older)["net_settings"]["meta"]["version"].get<int>(), 4);
}

TEST_CASE("settings for KiCad 10: what does not convert") {
    const auto design = [](const std::string& members) { return R"({"meta": {"version": 4}, "board": {"design_settings": {)" + members + "}}}"; };
    const auto excluded = [&](const std::string& type, const std::string& more) {
        return design(R"("drc_exclusions": [{"marker": {"error_type": ")" + type + R"(", "position": {"x_nm": "1", "y_nm": "2"})" + more + "}}]");
    };
    refusedForTen(R"({"meta": {"version": 4}, "net_settings": {"net_chain_classes": {"A": "B"}}})", "no net chains");
    // `force` is the caller's decision at the gate: the findings still refuse
    // an exact write, forced they do not, and the serialization is separate
    // from the gate either way, keeping its content.
    {
        const auto read = qicad::Project::parse(R"({"meta": {"version": 4}, "net_settings": {"net_chain_classes": {"A": "B"}}})");
        REQUIRE_OK(read);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(!found.exact());
        CHECK(qicad::refusal(found, KiCadRelease::V10, qicad::Validation::Strict).has_value());
        CHECK(!qicad::refusal(found, KiCadRelease::V10, qicad::Validation::Strict, true).has_value());
        const auto written = read->toJson(qicad::WriteOptions{.release = KiCadRelease::V10});
        REQUIRE_OK(written);
        CHECK_EQ((*written)["meta"]["version"].get<int>(), 3);
        CHECK((*written)["net_settings"]["net_chain_classes"].contains("A"));
    }
    refusedForTen(design(R"("defaults": {"zones": {"fill_mode": 2}})"), "copper thieving");
    refusedForTen(excluded("DRCET_HOLE_ASPECT_RATIO", ""), "a check KiCad 10 does not have");
    const std::string item = R"({"value": ")" + first + R"("})";
    refusedForTen(excluded("DRCET_CLEARANCE", R"(, "items": [)" + item + "," + item + "," + item + "]"), "of 3 items");
    refusedForTen(R"({"meta": {"version": 4}, "erc": {"erc_exclusions": [{"marker": {"error_type": "ERCET_PIN_NOT_CONNECTED", "position": {"x_nm": "50", "y_nm": "0"}}}]}})",
                  "a position finer");
    refusedForTen(R"({"meta": {"version": 4}, "tuning_profiles": {"tuning_profiles_impedance_geometric": [{"frequency": 2e9}]}})", "does not have this setting");

    // What is not known to be understood is written if asked.
    const std::string compared = R"({"meta": {"version": 4}, "schematic": {"compare_symbols": {"field_styles": true}}})";
    refusedForTen(compared, "compare_symbols");
    CHECK(forTen(compared, qicad::Validation::Lenient).has_value());
    const auto found = qicad::Project::parse(compared)->compatibility(KiCadRelease::V10);
    CHECK(found.refused.empty());
    CHECK(found.unverified.size() == 1);

    // An empty table of bus aliases means none from schema 4; before, that the
    // sheets' are taken.
    const std::string noAliases = R"({"meta": {"version": 4}, "schematic": {"bus_aliases": {}}})";
    refusedForTen(noAliases, "bus aliases");
    CHECK(forTen(R"({"meta": {"version": 3}, "schematic": {"bus_aliases": {}}})").has_value());

    // A component class chosen by a rule expression is checked as a rule is.
    const auto custom = [](const std::string& expression) {
        return R"({"meta": {"version": 4}, "component_class_settings": {"meta": {"version": 0}, "assignments": [{"component_class": "C",
            "conditions_operator": "ALL", "conditions": {"CUSTOM-1": {"primary": ")" + expression + R"("}}}]}})";
    };
    refusedForTen(custom("A.isStackedVia()"), "no function isstackedvia()");
    refusedForTen(custom("A.Reference == 'U1'"), "reads `reference`");
    CHECK(forTen(custom("A.Reference == 'U1'"), qicad::Validation::Lenient).has_value());

    // A teardrop entry with no recognized target name supplies no preset, so
    // its `td_enabled` is inert.
    CHECK(forTen(design(R"("teardrop_parameters": [{"td_onvia": true, "td_enabled": true}])")).has_value());
    CHECK(forTen(design(R"("teardrop_parameters": [{"td_onvia": true}])")).has_value());

    // The later export options are outside the 10.0.0 settings; the others are
    // in them.
    refusedForTen(R"({"meta": {"version": 4}, "board": {"ipc2581": {"mode": "ipc2581"}}})", "outside the 10.0.0 export settings");
    CHECK(forTen(R"({"meta": {"version": 4}, "board": {"ipc2581": {"mpn": "X"}}})").has_value());

    // A missing or 0 root version: KiCad 10 can open it, but whether every
    // setting is applied is not established, so an exact conversion refuses it
    // and a permissive one lets it pass through unchanged.
    refusedForTen(R"({"meta": {}})", "not established");
    refusedForTen(R"({"meta": {"version": 0}})", "not established");
    const auto zero = forTen(R"({"meta": {"version": 0}})", qicad::Validation::Lenient);
    REQUIRE_OK(zero);
    CHECK_EQ((*zero)["meta"]["version"].get<int>(), 0);  // no relabelling
    const auto unknown = qicad::Project::parse(R"({"meta": {}})")->compatibility(KiCadRelease::V10);
    CHECK(unknown.refused.empty());
    CHECK(unknown.unverified.size() == 1);
}

TEST_CASE("settings for KiCad 10: member-level checks at the target's schemas") {
    // A file already at the target's schemas is still checked member by
    // member: it can carry settings the target ignores or interprets
    // differently.
    const auto atTarget = [](const std::string& members) {
        return R"({"meta": {"version": 3}, "board": {"design_settings": {"meta": {"version": 2}, )" + members + "}}}";
    };
    // `td_enabled` false is equivalent to absence; `true` is judged by the
    // entry's `td_target_name`: the track-end preset is a known loss, the round
    // and rect shape presets unverified, and a missing or unrecognised target
    // name supplies no preset, so its enable is inert.
    const auto falseEnabled = atTarget(R"("teardrop_parameters": [{"td_target_name": "td_track_end", "td_enabled": false}])");
    CHECK(qicad::Project::parse(falseEnabled)->compatibility(KiCadRelease::V10).exact());
    CHECK(forTen(falseEnabled).has_value());
    refusedForTen(atTarget(R"("teardrop_parameters": [{"td_target_name": "td_track_end", "td_enabled": true}])"), "known loss");
    refusedForTen(atTarget(R"("teardrop_parameters": [{"td_target_name": "td_round_shape", "td_enabled": true}])"), "requires verification");
    refusedForTen(atTarget(R"("teardrop_parameters": [{"td_target_name": "td_rect_shape", "td_enabled": true}])"), "requires verification");
    const auto noTarget = atTarget(R"("teardrop_parameters": [{"td_onvia": true, "td_enabled": true}])");
    CHECK(qicad::Project::parse(noTarget)->compatibility(KiCadRelease::V10).exact());
    CHECK(forTen(noTarget).has_value());
    const auto unknownTarget = atTarget(R"("teardrop_parameters": [{"td_target_name": "td_something_else", "td_enabled": true}])");
    CHECK(forTen(unknownTarget).has_value());

    // The IPC-2581 choices that select what KiCad 10 exports by itself are
    // equivalent to absence; the rest is not established.
    const std::string ipc2581 = R"({"meta": {"version": 3}, "board": {"ipc2581": {)";
    CHECK(qicad::Project::parse(ipc2581 + R"("mode": "USERDEF", "net_names": "include", "ref_des": "include"}}})")->compatibility(KiCadRelease::V10).exact());
    CHECK(qicad::Project::parse(ipc2581 + R"("mode": "userdef"}}})")->compatibility(KiCadRelease::V10).exact());
    CHECK(qicad::Project::parse(ipc2581 + R"("sections": "KBCASUMPLRDOIEF", "custom_sections": true}}})")->compatibility(KiCadRelease::V10).exact());
    refusedForTen(ipc2581 + R"("mode": "ipc2581"}}})", "outside the 10.0.0 export settings");
    refusedForTen(ipc2581 + R"("sections": "", "custom_sections": true}}})", "outside the 10.0.0 export settings");

    // `pcbnew.last_paths.step` is a saved export preference the baseline does
    // not apply; an empty path has the same effect as absence.
    const std::string lastPaths = R"({"meta": {"version": 3}, "pcbnew": {"last_paths": {)";
    CHECK(qicad::Project::parse(lastPaths + R"("step": ""}}})")->compatibility(KiCadRelease::V10).exact());
    refusedForTen(lastPaths + R"("step": "C:/boards/x.step"}}})", "known loss");

    // KiCad 10 does not use the comparison switches or the DNP-marker display
    // switch: a comparison at its default is exact, one selecting otherwise is
    // a known loss, and the display switch's effect is not established.
    const std::string schematic = R"({"meta": {"version": 3}, "schematic": {)";
    CHECK(qicad::Project::parse(schematic + R"("compare_symbols": {"field_texts": true}}})")->compatibility(KiCadRelease::V10).exact());
    refusedForTen(schematic + R"("compare_symbols": {"field_styles": true}}})", "known loss");
    refusedForTen(schematic + R"("compare_symbols": {"some_future_switch": true}}})", "not documented");
    refusedForTen(schematic + R"("drawing": {"show_dnp_markers": true}}})", "not established");

    // The simulator preferences are recognized application state with schema
    // 0: valid saved settings pass the exact conversion, and a member the
    // schema does not list is not established.
    const std::string ngspice = schematic + R"("ngspice": {)";
    CHECK(qicad::Project::parse(ngspice + R"("meta": {"version": 0}, "workbook_filename": "", "fix_include_paths": true, "model_mode": 4}}})")
              ->compatibility(KiCadRelease::V10)
              .exact());
    CHECK(qicad::Project::parse(ngspice + R"("workbook_filename": "", "model_mode": 2}}})")->compatibility(KiCadRelease::V10).exact());
    refusedForTen(ngspice + R"("future_mode": 1}}})", "does not interpret");
}

TEST_CASE("settings for KiCad 10: members this library does not interpret") {
    // Opaque retention preserves the encoding, but establishes no effect in
    // either release (conventions, "Opaque settings and exact
    // compatibility"): an exact run refuses, and a permissive one writes with
    // the warning, the member kept as it was.  At the root, in a nested group,
    // and in a list element alike.
    refusedForTen(R"({"meta": {"version": 3}, "future": 1})", "does not interpret");
    refusedForTen(R"({"meta": {"version": 3}, "board": {"future": 1}})", "does not interpret");
    refusedForTen(R"({"meta": {"version": 3}, "net_settings": {"classes": [{"name": "Default", "future": 1}]}})", "does not interpret");
    const auto kept = forTen(R"({"meta": {"version": 3}, "board": {"future": 1}})", qicad::Validation::Lenient);
    REQUIRE_OK(kept);
    CHECK((*kept)["board"]["future"] == 1);
    // A document without them is exact, as before.
    CHECK(qicad::Project::parse(R"({"meta": {"version": 3}})")->compatibility(KiCadRelease::V10).exact());
}

TEST_CASE("settings for KiCad 10: jobset IPC-2581 job options") {
    // The saved options of a `pcb_export_ipc2581` job are checked even at the
    // jobset's schema version: they do not come from the project's dialog
    // preferences.
    const auto compat = [](const std::string& settings) {
        auto read = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01",
            "type": "pcb_export_ipc2581", "description": "", "settings": )" +
                                         settings + R"(}], "outputs": []})");
        REQUIRE_OK(read);
        return read->compatibility(KiCadRelease::V10);
    };
    // The baseline runs by itself: the legacy data set, default sections,
    // included names and designators, no refill, and no variant selection.
    CHECK(compat(R"({"description": "", "output_filename": "board.ipc"})").exact());
    CHECK(compat(R"({"data_set": "USERDEF", "net_names": "include", "ref_des": "include"})").exact());
    // `mode` is used only when `data_set` is absent; a held `data_set` wins.
    CHECK(compat(R"({"mode": "userdef"})").exact());
    CHECK(compat(R"({"data_set": "", "mode": "ipc2581"})").exact());
    // The later execution settings are outside the 10.0.0 job unless they
    // select what the baseline runs by itself.
    {
        const auto found = compat(R"({"data_set": "ipc2581"})");
        CHECK(found.refused.empty());
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("/data_set") != std::string::npos);
    }
    {
        const auto found = compat(R"({"mode": "ipc2581"})");
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("/mode") != std::string::npos);
    }
    {
        const auto found = compat(R"({"sections": "", "custom_sections": true})");
        CHECK(found.unverified.size() == 2);
    }
    CHECK(compat(R"({"sections": "KBCASUMPLRDOIEF"})").exact());
    {
        const auto found = compat(R"({"sections": "other"})");
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("/sections") != std::string::npos);
    }
    {
        const auto found = compat(R"({"net_names": "anonymize"})");
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("/net_names") != std::string::npos);
    }
    {
        const auto found = compat(R"({"check_zones": true})");
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("check_zones") != std::string::npos);
    }
    // A nonempty variant selection has no saved job option in 10.0.0; an empty
    // effective selection leaves the board's active variant unchanged.
    {
        const auto found = compat(R"({"variant": "RevB"})");
        CHECK(found.refused.empty());
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("known loss") != std::string::npos);
    }
    {
        const auto found = compat(R"({"variant_names": ["RevB"]})");
        REQUIRE(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("known loss") != std::string::npos);
    }
    CHECK(compat(R"({"variant_names": []})").exact());
    CHECK(compat(R"({"variant": ""})").exact());
    // A registered job type without a documented 10.0.0 execution schema is
    // unverified even so: registration alone does not establish what it runs.
    // The record itself is preserved.
    {
        auto read = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01",
            "type": "pcb_export_gerbers", "description": "", "settings": {"precision": 6}}], "outputs": []})");
        REQUIRE_OK(read);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("pcb_export_gerbers") != std::string::npos);
        const auto text = read->serialize();
        REQUIRE_OK(text);
        CHECK(text->find("pcb_export_gerbers") != std::string::npos);
    }
    // A member the job does not carry is kept as opaque data, with no
    // established effect; so is a record the reader could not make sense of.
    {
        auto read = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01",
            "type": "pcb_export_ipc2581", "description": "", "settings": {}, "extra_member": 1}], "outputs": []})");
        REQUIRE_OK(read);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/extra_member") != std::string::npos);
    }
    // A key outside the 10.0.0 job's settings is not established; the BOM
    // mapping's members are literal dotted keys directly under `settings`, and
    // a nested `field_bom_map` object is not the saved job mapping.
    {
        const auto found = compat(R"({"future_key": 1})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/future_key") != std::string::npos);
    }
    {
        const auto found = compat(R"({"field_bom_map.future": 1})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/field_bom_map.future") != std::string::npos);
    }
    {
        const auto found = compat(R"({"field_bom_map": {"internal_id": "x"}})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/field_bom_map:") != std::string::npos);
    }
    CHECK(
        compat(
            R"({"field_bom_map.internal_id": "x", "field_bom_map.mfg_pn": "", "field_bom_map.mfg": "", "field_bom_map.dist_pn": "", "field_bom_map.dist": ""})")
            .exact());
    // A known wrong type or unsupported value blocks the exact claim: the
    // settings are checked for their documented type and value domain, and no
    // default is silently given to an invalid present value.
    {
        const auto found = compat(R"({"precision": "six"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/precision") != std::string::npos);
    }
    CHECK(compat(R"({"precision": 6})").exact());
    {
        const auto found = compat(R"({"units": "cm"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/units") != std::string::npos);
    }
    CHECK(compat(R"({"units": "in", "version": "B", "compress": false})").exact());
    {
        const auto found = compat(R"({"drawing_sheet": 5})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/drawing_sheet") != std::string::npos);
    }
    {
        const auto found = compat(R"({"data_set": 5})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/data_set") != std::string::npos);
    }
    {
        auto read = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01",
            "type": "pcb_export_gerbers"}], "outputs": []})",
                                         qicad::ReadOptions{.validation = qicad::Validation::Lenient});
        REQUIRE_OK(read);
        const auto found = read->value.compatibility(KiCadRelease::V10);
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0: job record") != std::string::npos);
    }
}

TEST_CASE("settings for KiCad 10: schematic-PDF job options") {
    // The documented 10.0.0 baseline list, plus the two later members
    // `sheet_path` and `variant_names`, with the equivalences the jobset
    // format states for them.
    const auto compat = [](const std::string& settings) {
        auto read = qicad::Jobset::parse(R"({"meta": {"version": 1}, "jobs": [{"id": "3f0c2a1e-8b7d-4c55-9a21-0d6e4f9b1c01",
            "type": "sch_export_plot_pdf", "description": "", "settings": )" +
                                         settings + R"(}], "outputs": []})");
        REQUIRE_OK(read);
        return read->compatibility(KiCadRelease::V10);
    };
    // The documented defaults, and `format` "pdf" or absent, are what the
    // baseline job runs: exact.
    CHECK(compat(R"({"description": "", "output_filename": ""})").exact());
    CHECK(compat(R"({"format": "pdf", "plot_all": true})").exact());
    CHECK(compat(R"({"variant_name": "RevB"})").exact());
    // A key outside the baseline list and the two later members is not
    // established: `output_dir` is not an output setting of this
    // registration, and neither version saves a `plot_pages` list.
    {
        const auto found = compat(R"({"output_dir": "/tmp"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/output_dir") != std::string::npos);
    }
    // A different `format` can affect dispatch, so the record is not
    // established.
    {
        const auto found = compat(R"({"format": "ps"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/format") != std::string::npos);
    }
    // `sheet_path` and `variant_names`: an empty value or list is equivalent
    // to omission, and an explicit path is inactive while every sheet is
    // plotted; single-sheet mode and a list selection are not established.
    CHECK(compat(R"({"sheet_path": "", "variant_names": []})").exact());
    CHECK(compat(R"({"sheet_path": "sheet"})").exact());
    CHECK(compat(R"({"sheet_path": "sheet", "plot_all": true})").exact());
    {
        const auto found = compat(R"({"plot_all": false, "sheet_path": "sheet"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/sheet_path") != std::string::npos);
    }
    {
        const auto found = compat(R"({"variant_names": ["RevB"]})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/variant_names") != std::string::npos);
    }
    // A valid nonempty `variant_name` takes precedence: a well-typed list is
    // inert even when it names a different variant, and only an empty or
    // absent scalar leaves the list's selection to be established.
    CHECK(compat(R"({"variant_name": "RevB", "variant_names": ["RevA"]})").exact());
    {
        const auto found = compat(R"({"variant_name": "", "variant_names": ["RevB"]})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/variant_names") != std::string::npos);
    }
    {
        const auto found = compat(R"({"variant_name": "RevB", "variant_names": "RevA"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/variant_names") != std::string::npos);
    }
    // A known wrong type or unsupported value blocks the exact claim, and no
    // default is silently given to an invalid present value.
    CHECK(compat(R"({"plot_all": false, "page_size": "A4", "min_pen_width": 847})").exact());
    {
        const auto found = compat(R"({"page_size": "A3"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/page_size") != std::string::npos);
    }
    {
        const auto found = compat(R"({"min_pen_width": "wide"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/min_pen_width") != std::string::npos);
    }
    // An invalid `plot_all` leaves the sheet mode unknown, so the path's own
    // equivalence is not reached for it: one entry, on `plot_all`.
    {
        const auto found = compat(R"({"plot_all": "yes", "sheet_path": "sheet"})");
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(found.unverified[0].message.find("/jobs/0/plot_all") != std::string::npos);
    }
}

TEST_CASE("settings for KiCad 10: local state") {
    const auto shown = [](const std::string& items) {
        const auto read = qicad::LocalState::parse(R"({"meta": {"version": 7}, "board": {"visible_items": )" + items + "}}");
        REQUIRE_OK(read);
        const auto out = read->toJson(qicad::WriteOptions{.release = KiCadRelease::V10});
        REQUIRE_OK(out);
        CHECK_EQ((*out)["meta"]["version"].get<int>(), 5);
        return std::pair{(*out)["board"]["visible_items"], read->compatibility(KiCadRelease::V10).dropped.size()};
    };
    CHECK((shown(R"(["vias", "subgrids", "via_stitching"])") == std::pair{Json::array({"vias"}), std::size_t{2}}));
    CHECK((shown(R"(["subgrids"])") == std::pair{Json::array({"none"}), std::size_t{1}}));
    CHECK((shown(R"(["vias"])") == std::pair{Json::array({"vias"}), std::size_t{0}}));

    // KiCad 10 cannot group the inspector by net chain: the setting is left out
    // as a loss of UI state.
    {
        const auto read = qicad::LocalState::parse(R"({"meta": {"version": 7}, "net_inspector_panel": {"group_by_net_chain": true}})");
        REQUIRE_OK(read);
        const auto out = read->toJson(qicad::WriteOptions{.release = KiCadRelease::V10});
        REQUIRE_OK(out);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        CHECK(found.dropped.size() == 1);
        CHECK(found.dropped[0].message.find("group_by_net_chain") != std::string::npos);
        CHECK(!(*out)["net_inspector_panel"].contains("group_by_net_chain"));
    }

    // A missing or 0 root version is unverified here too.
    {
        const auto read = qicad::LocalState::parse(R"({"meta": {"version": 0}})");
        REQUIRE_OK(read);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        CHECK(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("not established") != std::string::npos);
    }

    // So is a member this library does not interpret: kept as opaque data,
    // with no established effect in either release.
    {
        const auto read = qicad::LocalState::parse(R"({"meta": {"version": 7}, "future": 1})");
        REQUIRE_OK(read);
        const auto found = read->compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        CHECK(found.unverified.size() == 1);
        CHECK(found.unverified[0].message.find("/future") != std::string::npos);
    }
}

TEST_CASE("settings upgrade: line widths take the place of text thicknesses") {
    const Json design = project(R"({"meta": {"version": 3}, "board": {"design_settings": {"meta": {"version": 3},
        "rule_severities": {"text_thickness": "error", "hole_near_hole": "error", "clearance": "warning"},
        "rules": {"min_text_thickness": 0.12}, "defaults": {"silk_text_thickness": 0.1}}}})")["board"]["design_settings"];
    CHECK_EQ(design["meta"]["version"].get<int>(), 4);
    CHECK((design["rule_severities"] == Json{{"line_width", "error"}, {"hole_to_hole", "error"}, {"clearance", "warning"}}));
    CHECK((design["rules"] == Json{{"min_silk_line_width", 0.12}}));
    CHECK(design["defaults"]["silk_text_thickness"] == 0.1);
    // The new name wins where both are given.
    const Json both = project(R"({"meta": {"version": 3}, "board": {"design_settings": {"meta": {"version": 3},
        "rule_severities": {"text_thickness": "error", "line_width": "ignore"}, "rules": {"min_text_thickness": 0.12, "min_silk_line_width": 0.2}}}})")
        ["board"]["design_settings"];
    CHECK((both["rule_severities"] == Json{{"line_width", "ignore"}}));
    CHECK((both["rules"] == Json{{"min_silk_line_width", 0.2}}));
}

TEST_CASE("settings upgrade: severities under older names") {
    const auto severities = [](const std::string& text, const std::string& beside = "") {
        const Json out =
            project(R"({"meta": {"version": 3}, "board": {"design_settings": {"meta": {"version": 3}, "rule_severities": )" + text + beside + "}}}");
        const Json& design = out["board"]["design_settings"];
        CHECK(!design.contains("rule_severitieslegacy_no_courtyard_defined"));
        CHECK(!design.contains("rule_severitieslegacy_courtyards_overlap"));
        return design["rule_severities"];
    };
    CHECK((severities(R"({"hole_near_hole": "ignore"})") == Json{{"hole_to_hole", "ignore"}}));
    CHECK((severities(R"({"hole_near_hole": "ignore", "hole_to_hole": "error"})") == Json{{"hole_to_hole", "error"}}));
    // The old settings of courtyards win over the new.
    CHECK((severities(R"({"legacy_no_courtyard_defined": true, "missing_courtyard": "warning", "legacy_courtyards_overlap": false})") ==
           Json{{"missing_courtyard", "error"}, {"courtyards_overlap", "ignore"}}));
    CHECK((severities("{}", R"(, "rule_severitieslegacy_no_courtyard_defined": true, "rule_severitieslegacy_courtyards_overlap": false)") == Json::object()));
}

TEST_CASE("settings upgrade: local state's old active layer, its mask of visible layers kept") {
    const Json board = localState(R"({"meta": {"version": 3}, "board": {"active_layer": 31, "visible_layers": "00000000_80000001"}})")["board"];
    CHECK(board["active_layer"] == 2);
    CHECK_EQ(board["visible_layers"].get<std::string>(), std::string("00000000_00000000_00000000_80000001"));
}

TEST_CASE("settings for KiCad 10: what KiCad 11 added") {
    // The silkscreen's line width is the text's, which tests less.
    const auto widths = qicad::Project::parse(R"({"meta": {"version": 4}, "board": {"design_settings": {"meta": {"version": 4},
        "rules": {"min_silk_line_width": 0.12}, "rule_severities": {"line_width": "error"}}}})");
    REQUIRE_OK(widths);
    CHECK(!widths->compatibility(KiCadRelease::V10).exact());
    const auto out = widths->toJson(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .release = KiCadRelease::V10});
    REQUIRE_OK(out);
    const Json& design = (*out)["board"]["design_settings"];
    CHECK(design["rules"]["min_text_thickness"] == 0.12);
    CHECK(!design["rules"].contains("min_silk_line_width"));
    CHECK(design["rule_severities"]["text_thickness"] == "error");
    CHECK(!design["rule_severities"].contains("line_width"));

    for (const char* settings :
         {R"({"meta": {"version": 4}, "schematic": {"meta": {"version": 1}, "annotation": {"reused_sheet_suffixes": true}}})",
          R"({"meta": {"version": 4}, "schematic": {"meta": {"version": 1}, "ngspice": {"meta": {"version": 0}, "options": {"method": "gear"}}}})",
          R"({"meta": {"version": 4}, "workspace": {"backend": "b", "workspace_id": "w"}})",
          R"({"meta": {"version": 4}, "erc": {"meta": {"version": 1}, "rule_severities": {"duplicate_sheet_suffix": "ignore"}}})"}) {
        const auto read = qicad::Project::parse(settings);
        REQUIRE_OK(read);
        if (read->compatibility(KiCadRelease::V10).exact()) {
            test::fail(__FILE__, __LINE__, std::string("taken to convert exactly: ") + settings);
        }
    }
}
