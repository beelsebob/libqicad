/// @file
/// Reading, writing and round-tripping .kicad_pro documents.
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <variant>

#include "Detail/DesignRules.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/ERCSettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Project/TuningProfiles.hpp"
#include "TestFramework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    qicad::Json parseJson(const std::string& text) {
        return qicad::Json::parse(text, nullptr, true, true);
    }

}  // namespace

TEST_CASE("project: full fixture parses with typed values") {
    const auto project = qicad::Project::parse(fixture("full.kicad_pro"));
    REQUIRE_OK(project);
    const qicad::Project& p = *project;

    REQUIRE(p.metadata() && p.metadata()->version);
    CHECK_EQ(*p.metadata()->version, 4);
    CHECK_EQ(*p.metadata()->filename, std::string("full.kicad_pro"));

    REQUIRE(!p._legacy().sheets().empty() && p._legacy().sheets().size() == 1);
    CHECK_EQ((p._legacy().sheets())[0].name, std::string("Root"));
    CHECK(p._legacy().boards().empty());

    REQUIRE(p.textVariables());
    CHECK_EQ(p.textVariables()->at("path/with/slash"), std::string("ok"));

    REQUIRE(p.schematicSettings() && p.schematicSettings()->drawing);
    const auto& drawing = *p.schematicSettings()->drawing;
    CHECK_EQ(*drawing.junctionSizeChoice, 3);
    REQUIRE(drawing.fieldNames);
    REQUIRE(qicad::holdsAlternative<std::vector<qicad::project::FieldNameTemplate>>(*drawing.fieldNames));
    CHECK_EQ(*std::get<0>(*drawing.fieldNames)[0].name, std::string("MPN"));
    CHECK_EQ(*drawing.defaultTextSize, 50.0);
    CHECK_EQ(*drawing.labelSizeRatio, 0.375);
    CHECK_EQ(*drawing.operatingPointOverlayVPrecision, 3);
    CHECK_EQ(*drawing.operatingPointOverlayIRange, std::string("~A"));
    CHECK_EQ(*drawing.intersheetsReferencePrefix, std::string("["));
    CHECK_EQ(*drawing.intersheetsReferenceSuffix, std::string("]"));
    CHECK(!drawing.extra.contains("intersheets_ref_prefix"));
    // Unknown members are preserved, not interpreted.
    CHECK(drawing.extra.at("future_drawing_member") == "kept");
    CHECK_EQ(*p.schematicSettings()->subpartFirstId, 65);
    REQUIRE(p.schematicSettings()->metadata);
    CHECK_EQ(*p.schematicSettings()->metadata->version, 1);
    // ngspice is typed now; its unknown member is kept inside it.
    REQUIRE(p.schematicSettings()->ngspiceSettings);
    CHECK(p.schematicSettings()->ngspiceSettings->extra.contains("opaque"));
    CHECK_EQ(p.schematicSettings()->busAliases->at("DATA").size(), 3U);

    REQUIRE(p.ercSettings() && p.ercSettings()->pinMap);
    CHECK(p.ercSettings()->conflict(qicad::project::PinType::Output, qicad::project::PinType::Output) == qicad::project::PinConflict::Error);
    CHECK(p.ercSettings()->conflict(qicad::project::PinType::Input, qicad::project::PinType::Unspecified) == qicad::project::PinConflict::Warning);
    CHECK(p.ercSettings()->ruleSeverities->at("future_rule") == qicad::Severity::Ignore);
    CHECK_EQ(p.ercSettings()->ercExclusions.size(), 3U);

    REQUIRE(p.netSettings() && !p.netSettings()->classes.empty());
    CHECK_EQ(p.netSettings()->classes.size(), 2U);
    CHECK_EQ(p.netClasses().size(), 2U);
    CHECK_EQ(p.netClasses()[0].name, p.netSettings()->classes[0].name);
    CHECK_EQ(p.netClassPatterns().size(), p.netSettings()->netclassPatterns.size());
    CHECK_EQ(p.netClassAssignments().size(), p.netSettings()->netclassAssignments.size());
    CHECK_EQ(*(p.netSettings()->classes)[0].priority, 2147483647);
    CHECK_EQ(*(p.netSettings()->classes)[0].wireWidth, 6.0);
    // null is read as an empty map and remembered.
    CHECK(p.netSettings()->netColors.empty());
    CHECK((p.netSettings()->nullMaps == std::set<std::string>{"net_colors", "net_chain_netclasses"}));
    CHECK_EQ(p.netSettings()->netChainClasses.at("chain"), std::string("Passives"));

    REQUIRE(p.componentClassSettings() && !p.componentClassSettings()->assignments.empty());
    const auto& assignment = (p.componentClassSettings()->assignments)[0];
    CHECK(*assignment.conditionsOperator == qicad::project::ConditionsOperator::Any);
    REQUIRE(!assignment.conditions.empty() && assignment.conditions.size() == 3);
    bool foundSuffixed = false;
    for (const auto& condition : assignment.conditions) {
        if (condition.key() == "REFERENCE-1") {
            foundSuffixed = true;
            CHECK(condition.kind == qicad::project::ConditionKind::Reference);
            CHECK_EQ(condition.suffix, std::string("1"));
        }
    }
    CHECK(foundSuffixed);

    REQUIRE(p.tuningProfiles() && !p.tuningProfiles()->tuningProfilesImpedanceGeometric.empty());
    const auto& profile = (p.tuningProfiles()->tuningProfilesImpedanceGeometric)[0];
    CHECK(*profile.type == qicad::project::TuningProfileType::SingleEnded);
    CHECK_EQ(*profile.frequency, 1e9);
    CHECK_EQ(*(profile.layerEntries)[0].width, 254000);
    CHECK_EQ(*(profile.viaOverrides)[0].viaLayerTo, std::string("B.Cu"));
    CHECK_EQ(*(profile.viaOverrides)[0].delay, 20);

    REQUIRE(p.boardSettings() && p.boardSettings()->designSettings);
    const auto& ds = *p.boardSettings()->designSettings;
    CHECK_EQ(ds.trackWidths.size(), 3U);
    REQUIRE(ds.rules);
    CHECK_EQ(ds.rules->minLimits.size(), 2U);
    CHECK_EQ(*ds.rules->minResolvedSpokes, 2);
    CHECK(!ds.rules->minLimits.contains("min_resolved_spokes"));
    CHECK_EQ(*ds.rules->solderPasteClearance, -0.01);
    CHECK(ds.rules->extra.contains("future_rule"));
    REQUIRE(ds.defaults);
    CHECK_EQ(*ds.defaults->silkscreenLineWidth, 0.12);
    CHECK_EQ(*ds.defaults->copperText.thickness, 0.3);
    CHECK_EQ(*ds.defaults->silkscreenText.italic, true);
    CHECK(!ds.defaults->fabricationText.horizontalSize.has_value());
    CHECK_EQ(*ds.defaults->applyDefaultsToFootprintBarcodes, false);
    CHECK(ds.defaults->extra.contains("future_default"));
    REQUIRE(ds.defaults && ds.defaults->zones);
    const auto& zones = *ds.defaults->zones;
    CHECK_EQ(*zones.minClearance, 0.5);
    CHECK_EQ(*zones.fillMode, 0);
    CHECK_EQ(*zones.hatchOrientation, qicad::Angled::degrees(45.0));
    CHECK_EQ(*zones.padConnection, 1);
    CHECK_EQ(*zones.minIslandArea, 10.0);
    CHECK(zones.extra.at("thermal_relief") == true);
    REQUIRE(ds.defaults->dimensions);
    const auto& dimensions = *ds.defaults->dimensions;
    CHECK_EQ(*dimensions.arrowLength, 1270000);
    CHECK_EQ(*dimensions.extensionOffset, 500000);
    CHECK_EQ(*dimensions.unitsFormat, 1);
    CHECK_EQ(*dimensions.suppressZeroes, false);
    CHECK_EQ(*dimensions.keepTextAligned, true);
    CHECK(dimensions.extra.empty());
    CHECK_EQ(*ds.defaults->dimensionUnits, 3);
    CHECK_EQ(*ds.defaults->dimensionPrecision, 4);
    REQUIRE(ds.teardropOptions);
    const auto& td = (*ds.teardropOptions)[0];
    CHECK_EQ(*td.curveSegmentCount, 5);
    CHECK_EQ(*td.onVia, true);
    CHECK_EQ(*td.maxHeight, 2.0);
    CHECK(td.extra.contains("other"));
    // Unknown td_* members of any type are preserved, not rejected.
    CHECK(td.extra.at("td_extension") == "string-valued");
    const auto& params = (*ds.teardropParameters)[0];
    CHECK_EQ(*params.targetName, std::string("round"));
    CHECK_EQ(*params.allowUseTwoTracks, true);
    CHECK(params.extra.at("td_future") == qicad::Json::array({1}));

    REQUIRE(!p.boardSettings()->viewports3d.empty());
    CHECK_EQ(*(p.boardSettings()->viewports3d)[0].matrix[14], -10.5);
    CHECK_EQ(*(p.boardSettings()->layerPresets)[0].activeLayer, 0);
    CHECK(!(p.boardSettings()->layerPairs)[1].name.has_value());

    REQUIRE(p.pcbnewSettings() && p.pcbnewSettings()->lastPaths);
    CHECK_EQ(*p.pcbnewSettings()->lastPaths->step, std::string("out.step"));

    CHECK(p.extra().contains("future_root_member"));
}

TEST_CASE("project: round trip is lossless") {
    const std::string original = fixture("full.kicad_pro");
    const auto first = qicad::Project::parse(original);
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = qicad::Project::parse(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);

    // Everything is kept, except empty lists: a list's default is empty, so an
    // empty one is not written.
    auto expected = parseJson(original);
    expected.erase("boards");
    expected["libraries"].erase("pinned_footprint_libs");
    CHECK(parseJson(*text) == expected);
}

TEST_CASE("project: unknown members survive and typed members win") {
    auto project = qicad::Project::parse(R"({
        "meta": {"version": 4, "x-meta": 1},
        "net_settings": {"classes": [{"name": "Default", "x-class": {"a": 1}}], "x-net": "kept"},
        "x-root": [1, 2]
    })");
    REQUIRE_OK(project);
    CHECK((*project).netSettings()->extra.at("x-net") == "kept");
    CHECK((*project).netSettings()->classes.at(0).extra.at("x-class").at("a") == 1);

    // A typed member overrides an `extra` member with the same name.
    {
        auto changed = *project->netSettings();
        changed.classes.at(0).extra["name"] = "Shadowed";
        REQUIRE_OK(project->transaction("Edit", [&](auto& m) { m.setNetSettings(changed); }));
    }
    const auto json = project->toJson();
    REQUIRE_OK(json);
    CHECK((*json)["net_settings"]["classes"][0]["name"] == "Default");
    CHECK((*json)["meta"]["x-meta"] == 1);
    CHECK((*json)["x-root"] == qicad::Json::array({1, 2}));
}

TEST_CASE("project: the zone-fillets member lives in design_settings, and a stray one stays put") {
    // KiCad 10.0.0 and the current schema read it from design_settings; a
    // member of the same name directly under board has no effect, and nothing
    // moves it, as moving it into design_settings would activate it.
    const auto project = qicad::Project::parse(R"({"meta": {"version": 4}, "board": {"zones_allow_external_fillets": true,
        "design_settings": {"zones_allow_external_fillets": false}}})");
    REQUIRE_OK(project);
    REQUIRE(project->boardSettings() && project->boardSettings()->designSettings);
    CHECK_EQ(*project->boardSettings()->designSettings->zonesAllowExternalFillets, false);
    CHECK(project->boardSettings()->extra.contains("zones_allow_external_fillets"));
    const auto out = project->toJson();
    REQUIRE_OK(out);
    CHECK_EQ((*out)["board"]["zones_allow_external_fillets"].get<bool>(), true);
    CHECK_EQ((*out)["board"]["design_settings"]["zones_allow_external_fillets"].get<bool>(), false);
}

TEST_CASE("project: comments are accepted, output is plain JSON") {
    const auto project = qicad::Project::parse(R"({
        // line comment
        "meta": { "version": 4 /* block comment */ }
    })");
    REQUIRE_OK(project);
    const auto text = project->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("//") == std::string::npos);
    CHECK(qicad::Json::accept(*text));
}

TEST_CASE("project: writer retains an existing version and stamps a missing one") {
    auto project = qicad::Project::parse(R"({"meta": {"version": 1}})");
    REQUIRE_OK(project);
    const auto json = project->toJson();
    REQUIRE_OK(json);
    CHECK((*json)["meta"]["version"] == 1);

    const auto empty = qicad::Project{}.toJson();
    REQUIRE_OK(empty);
    CHECK((*empty)["meta"]["version"] == qicad::project::versions::current);
}

TEST_CASE("project: upgradeVersions stamps the root and the setting groups") {
    auto project = qicad::Project::parse(R"({
        "meta": {"version": 1},
        "net_settings": {"meta": {"version": 3}, "classes": []},
        "erc": {"meta": {"version": 1}},
        "board": {"design_settings": {"meta": {"version": 1}}}
    })");
    REQUIRE_OK(project);

    const auto upgraded = project->toJson(qicad::WriteOptions{.upgradeVersions = true});
    REQUIRE_OK(upgraded);
    CHECK((*upgraded)["meta"]["version"] == qicad::project::versions::current);
    CHECK((*upgraded)["net_settings"]["meta"]["version"] == qicad::project::versions::netSettings);
    CHECK((*upgraded)["board"]["design_settings"]["meta"]["version"] == qicad::project::versions::designSettings);
    CHECK((*upgraded)["erc"]["meta"]["version"] == qicad::project::versions::erc);

    // An ordinary write retains the older versions.
    const auto plain = project->toJson();
    REQUIRE_OK(plain);
    CHECK((*plain)["meta"]["version"] == 1);
    CHECK((*plain)["net_settings"]["meta"]["version"] == 3);
}

TEST_CASE("project: upgradeVersions does not overwrite a newer version") {
    auto project = qicad::Project::parse(R"({"meta": {"version": 5}, "net_settings": {"meta": {"version": 6}}})");
    REQUIRE_OK(project);
    const auto refused = project->toJson(qicad::WriteOptions{.upgradeVersions = true});
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    // With the downgrade allowed, both are written as the current versions.
    const auto written = project->toJson(qicad::WriteOptions{.allowVersionDowngrade = true, .upgradeVersions = true});
    REQUIRE_OK(written);
    CHECK((*written)["meta"]["version"] == qicad::project::versions::current);
    CHECK((*written)["net_settings"]["meta"]["version"] == qicad::project::versions::netSettings);
}

TEST_CASE("project: a new project emits the minimal interoperable members") {
    const auto json = qicad::Project().toJson();
    REQUIRE_OK(json);
    CHECK((*json)["meta"]["version"] == qicad::project::versions::current);
    CHECK((*json)["text_variables"] == qicad::Json::object());
    CHECK((*json)["net_settings"]["meta"]["version"] == qicad::project::versions::netSettings);
    CHECK_EQ(json->size(), 3U);
}

TEST_CASE("project: null net_settings maps") {
    const std::string text = R"({"net_settings": {"net_colors": null, "netclass_assignments": null,
                                 "net_chain_classes": null, "net_chain_netclasses": null}})";
    auto project = qicad::Project::parse(text);
    REQUIRE_OK(project);  // null is valid for these four maps, even strictly
    auto net = *project->netSettings();
    CHECK(net.netclassAssignments.empty());
    CHECK_EQ(net.nullMaps.size(), 4U);

    // Untouched maps are written back as null.
    const auto unchanged = project->toJson();
    REQUIRE_OK(unchanged);
    CHECK((*unchanged)["net_settings"]["net_colors"].is_null());
    CHECK((*unchanged)["net_settings"]["netclass_assignments"].is_null());

    // An edited map is written as an object.
    net.netclassAssignments["/GND"] = qicad::StringList{"Power"};
    REQUIRE_OK(project->transaction("Edit", [&](auto& m) { m.setNetSettings(net); }));
    const auto edited = project->toJson();
    REQUIRE_OK(edited);
    CHECK((*edited)["net_settings"]["netclass_assignments"]["/GND"][0] == "Power");
    CHECK((*edited)["net_settings"]["net_chain_classes"].is_null());

    // Only the four nullable maps may be listed.
    net.nullMaps.insert("classes");
    REQUIRE_OK(project->transaction("Edit", [&](auto& m) { m.setNetSettings(net); }));
    const auto bad = project->toJson();
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("project: building a project from code") {
    qicad::Project project = qicad::Project();
    qicad::project::NetSettings net;
    net.metadata = qicad::Metadata{.version = qicad::project::versions::netSettings, .filename = std::nullopt, .extra = qicad::Json::object()};
    qicad::project::NetClass cls;
    cls.name = "Default";
    cls.clearance = 0.2;
    net.classes = std::vector{cls};
    net.netclassAssignments["/GND"] = qicad::StringList{"Default"};
    REQUIRE_OK(project.transaction("Edit", [&](auto& m) { m.setNetSettings(net); }));

    qicad::project::ErcSettings erc;
    qicad::project::PinMap map{};
    map[1][1] = qicad::project::PinConflict::Error;
    erc.pinMap = map;
    REQUIRE_OK(project.transaction("Edit", [&](auto& m) { m.setErcSettings(erc); }));

    qicad::project::ComponentClassAssignment assignment;
    assignment.conditionsOperator = qicad::project::ConditionsOperator::All;
    qicad::project::ComponentClassCondition first;
    first.kind = qicad::project::ConditionKind::SheetName;
    first.primary = "/power/";
    qicad::project::ComponentClassCondition second = first;
    second.suffix = "2";
    assignment.conditions = std::vector{first, second};
    REQUIRE_OK(project.transaction("Edit", [&](auto& m) { m.setComponentClassSettings(qicad::project::ComponentClassSettings{}); }));
    {
        auto changed = *project.componentClassSettings();
        changed.assignments = std::vector{assignment};
        REQUIRE_OK(project.transaction("Edit", [&](auto& m) { m.setComponentClassSettings(changed); }));
    }

    const auto text = project.serialize();
    REQUIRE_OK(text);
    const auto json = parseJson(*text);
    CHECK(json["net_settings"]["netclass_assignments"].is_object());
    CHECK(json["erc"]["pin_map"][1][1] == 2);
    CHECK(json["component_class_settings"]["assignments"][0]["conditions"].contains("SHEET_NAME-2"));
    const auto reread = qicad::Project::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == project);
}

TEST_CASE("project: legacy single-string field_names form") {
    const auto project = qicad::Project::parse(R"({"schematic": {"drawing": {"field_names": "legacy"}}})");
    REQUIRE_OK(project);
    CHECK(qicad::get<std::string>(*project->schematicSettings()->drawing->fieldNames) == "legacy");
    const auto json = project->toJson();
    REQUIRE_OK(json);
    CHECK((*json)["schematic"]["drawing"]["field_names"] == "legacy");
}

TEST_CASE("project: net-class accessors are empty without net_settings") {
    qicad::Project project;
    CHECK(project.netClasses().empty());
    CHECK(project.netClassAssignments().empty());
    CHECK(project.netClassPatterns().empty());
}

TEST_CASE("project: environment names the project and its file") {
    namespace fs = std::filesystem;
    const qicad::Project unread;
    const auto bare = unread.environment();
    CHECK(bare.project == &unread);
    CHECK(!bare.projectPath.has_value());

    const fs::path file = fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pro";
    auto project = qicad::Project::read(file);
    REQUIRE_OK(project);
    CHECK(project->path() == fs::absolute(file).lexically_normal());
    const auto environment = project->environment();
    CHECK(environment.project == &*project);
    CHECK(environment.projectPath == project->path());
    REQUIRE(environment.textVariables.size() == 1U);
    CHECK(environment.textVariables[0] == *project->textVariables());
    CHECK(environment.schematicCache != nullptr);

    qicad::Project copy{*project};
    copy.setPath(std::nullopt);
    CHECK(copy == *project);
}

TEST_CASE("project: a net-class pattern's braces, and the name it is matched against") {
    const auto matches = [](const std::string& pattern, const std::string& net) {
        return std::regex_match(net, qicad::project::NetClassPattern::compile(pattern));
    };
    // Braces that are not a numeric repetition count are literal, as the stored name has them,
    // `{slash}` and all.
    CHECK(matches(".*/USB/.*_{Rx}.*", "/MCU/USB/Upstream{slash}Hub_SS_{Rx}-"));
    CHECK(!matches(".*/USB/.*/.*Rx.*", "/MCU/USB/Upstream{slash}Hub_SS_{Rx}-"));
    CHECK(matches(".*[{]slash[}].*", "/MCU/USB/Upstream{slash}Hub_SS_{Rx}-"));
    CHECK(matches("~{RESET}", "~{RESET}"));
    CHECK(matches("A{x", "A{x"));
    CHECK(matches("A}", "A}"));
    // Numeric counts repeat, in each of their forms.
    CHECK(matches("D[0-9]{2}", "D12"));
    CHECK(!matches("D[0-9]{2}", "D123"));
    CHECK(matches("D[0-9]{1,}", "D123"));
    CHECK(matches("D[0-9]{1,2}", "D1"));
    CHECK(!matches("D[0-9]{1,2}", "D123"));
    // Within a set, braces are as they are; and an escaped one is literal.
    CHECK(matches("N[{}]", "N{"));
    CHECK(matches("N\\{2\\}", "N{2}"));
    // The whole name, either way.
    CHECK(!matches("USB", "/USB/D+"));
    CHECK(matches("*USB*", "/USB/D+"));
    // A regular expression that is not one leaves the wildcard: `(` unclosed, `.` literal.
    CHECK(matches("V(.*", "V(.x"));
    CHECK(!matches("V(.*", "V(xx"));
}

TEST_CASE("project: net colours and net-class patterns") {
    const std::string text = R"json({"net_settings": {"net_colors": {"GND": "rgba(12, 34, 56, 0.500)"},
                                 "netclass_patterns": [{"pattern": "+*V", "netclass": "Power"}, {"pattern": "D[0-9]+", "netclass": "Data"}]}})json";
    auto project = qicad::Project::parse(text);
    REQUIRE_OK(project);
    const auto& net = *project->netSettings();
    CHECK((net.netColors.at("GND") == qicad::Color4f(12, 34, 56, 0.5f)));
    REQUIRE(net.netclassPatterns.size() == 2U);
    CHECK(std::regex_match("+3V3V", net.netclassPatterns[0].pattern));
    CHECK(!std::regex_match("3V3", net.netclassPatterns[0].pattern));
    CHECK(std::regex_match("D12", net.netclassPatterns[1].pattern));

    const auto json = project->toJson();
    REQUIRE_OK(json);
    CHECK((*json)["net_settings"]["net_colors"]["GND"] == "rgba(12, 34, 56, 0.500)");
    CHECK((*json)["net_settings"]["netclass_patterns"][0]["pattern"] == "+*V");

    CHECK(!qicad::Project::parse(R"({"net_settings": {"net_colors": {"GND": "red"}}})").has_value());
}

TEST_CASE("project: a net in several classes is in their composite") {
    auto project = qicad::Project::parse(R"json({"net_settings": {
        "classes": [{"name": "Default", "priority": 2147483647, "clearance": 0.2, "track_width": 0.25, "pcb_color": "rgb(1, 1, 1)"},
                    {"name": "HighSpeed", "priority": 1, "clearance": 0.1, "pcb_color": "rgb(2, 2, 2)"},
                    {"name": "Power", "priority": 2, "clearance": 0.3, "track_width": 0.5, "pcb_color": "rgb(3, 3, 3)"},
                    {"name": "Quiet"},
                    {"name": "Bare", "priority": 5, "clearance": 0.15, "track_width": 0.15}],
        "net_colors": {"HSPWR_OWN": "rgb(9, 9, 9)"},
        "netclass_assignments": {"GHOSTLY": ["Ghost"]},
        "netclass_patterns": [{"pattern": "*HS*", "netclass": "HighSpeed"}, {"pattern": "*PWR*", "netclass": "Power"},
                              {"pattern": "Q*", "netclass": "Quiet"}, {"pattern": "BARE", "netclass": "Bare"}]}})json");
    REQUIRE_OK(project);
    const auto nameOf = [&](const char* net) { return project->effectiveNetClassName(qicad::NetName{net}); };
    const auto classesOf = [&](const char* net) {
        std::vector<std::string> out;
        for (const auto& netClass : project->netClasses(qicad::NetName{net})) {
            out.push_back(netClass.name);
        }
        return out;
    };
    // Its classes in priority order, joined; one class is just its name.
    CHECK_EQ(nameOf("HSPWR"), std::string{"HighSpeed,Power"});
    CHECK_EQ(nameOf("BARE"), std::string{"Bare"});
    // Default only where it fills in a required setting none of them has: here the track width.
    CHECK_EQ(nameOf("HS1"), std::string{"HighSpeed,Default"});
    // A class with no priority has -1, before all others.
    CHECK_EQ(nameOf("QHS"), std::string{"Quiet,HighSpeed,Default"});
    // One named but not configured is a class all the same, just before Default.
    CHECK_EQ(nameOf("GHOSTLY"), std::string{"Ghost,Default"});
    // No class at all is Default.
    CHECK_EQ(nameOf("OTHER"), std::string{"Default"});

    // The classes it belongs to: never a Default that only fills in a setting.
    CHECK((classesOf("HSPWR") == std::vector<std::string>{"HighSpeed", "Power"}));
    CHECK((classesOf("HS1") == std::vector<std::string>{"HighSpeed"}));
    CHECK((classesOf("QHS") == std::vector<std::string>{"Quiet", "HighSpeed"}));
    CHECK((classesOf("GHOSTLY") == std::vector<std::string>{"Ghost"}));
    CHECK((classesOf("OTHER") == std::vector<std::string>{"Default"}));
    CHECK_EQ(project->primaryNetClass(qicad::NetName{"HSPWR"}).name, std::string{"HighSpeed"});
    CHECK_EQ(project->primaryNetClass(qicad::NetName{"QHS"}).name, std::string{"Quiet"});
    CHECK_EQ(project->primaryNetClass(qicad::NetName{"OTHER"}).name, std::string{"Default"});

    // Each setting from the first of its classes to have it.
    const auto effective = qicad::detail::effectiveNetClass(*project->netSettings(), qicad::NetName{"HSPWR"});
    CHECK(effective.settings.clearance == 0.1);
    CHECK(effective.settings.trackWidth == 0.5);
    CHECK_EQ(effective.from.at("clearance"), std::string{"HighSpeed"});
    CHECK_EQ(effective.from.at("track_width"), std::string{"Power"});
    CHECK_EQ(qicad::detail::effectiveNetClass(*project->netSettings(), qicad::NetName{"HS1"}).from.at("track_width"), std::string{"Default"});

    // The same in public: the settings, and the class each came from.
    const qicad::EffectiveNetClass hsPwr = project->effectiveNetClass(qicad::NetName{"HSPWR"});
    CHECK((hsPwr.classes == std::vector<qicad::NetClass>{{"HighSpeed"}, {"Power"}}));
    CHECK_EQ(hsPwr.name, std::string{"HighSpeed,Power"});
    CHECK(hsPwr.settings.clearance == 0.1);
    CHECK(hsPwr.settings.trackWidth == 0.5);
    CHECK(hsPwr.settings.pcbColor == std::optional<std::string>{"rgb(2, 2, 2)"});
    CHECK_EQ(hsPwr.from.at("clearance"), qicad::NetClass{"HighSpeed"});
    CHECK_EQ(hsPwr.from.at("track_width"), qicad::NetClass{"Power"});
    CHECK_EQ(hsPwr.from.at("pcb_color"), qicad::NetClass{"HighSpeed"});
    CHECK(!hsPwr.from.contains("via_diameter"));
    CHECK(!hsPwr.filledFromDefault());
    // Default fills in HS1's track width without being one of its classes.
    const qicad::EffectiveNetClass hs1 = project->effectiveNetClass(qicad::NetName{"HS1"});
    CHECK((hs1.classes == std::vector<qicad::NetClass>{{"HighSpeed"}}));
    CHECK_EQ(hs1.name, std::string{"HighSpeed,Default"});
    CHECK(hs1.settings.trackWidth == 0.25);
    CHECK_EQ(hs1.from.at("track_width"), qicad::NetClass{"Default"});
    CHECK(hs1.filledFromDefault());
    // A net in Default alone takes everything from it, as a member.
    const qicad::EffectiveNetClass other = project->effectiveNetClass(qicad::NetName{"OTHER"});
    CHECK((other.classes == std::vector<qicad::NetClass>{{"Default"}}));
    CHECK(other.settings.clearance == 0.2);
    CHECK_EQ(other.from.at("pcb_color"), qicad::NetClass{"Default"});
    CHECK(!other.filledFromDefault());
    // With no net settings, Default with nothing resolved.
    const qicad::EffectiveNetClass bare = qicad::Project{}.effectiveNetClass(qicad::NetName{"GND"});
    CHECK((bare.classes == std::vector<qicad::NetClass>{{"Default"}}));
    CHECK_EQ(bare.name, std::string{"Default"});
    CHECK(!bare.settings.clearance);
    CHECK(bare.from.empty());

    // Its own colour, else the first of its classes', Default's only where it is one of them.
    CHECK(project->netColour(qicad::NetName{"HSPWR_OWN"}) == qicad::Color4f(9, 9, 9, 1));
    CHECK(project->netColour(qicad::NetName{"HSPWR"}) == qicad::Color4f(2, 2, 2, 1));
    CHECK(project->netColour(qicad::NetName{"GHOSTLY"}) == qicad::Color4f(1, 1, 1, 1));
    CHECK(!project->netColour(qicad::NetName{"BARE"}));
}

TEST_CASE("project: a net's classes are in priority order, whichever way it got them") {
    // Assigned A explicitly, matched by B's pattern; B has the higher priority.
    auto project = qicad::Project::parse(R"json({"net_settings": {
        "classes": [{"name": "Default", "priority": 2147483647, "clearance": 0.2}, {"name": "A", "priority": 5}, {"name": "B", "priority": 1},
                    {"name": "Comma,Class", "priority": 0}],
        "netclass_assignments": {"SIG": ["A"], "ODD": ["Comma,Class"]},
        "netclass_patterns": [{"pattern": "S*", "netclass": "B"}]}})json");
    REQUIRE_OK(project);
    const qicad::NetName sig{"SIG"};
    CHECK((project->netClasses(sig) == std::vector<qicad::NetClass>{{"B"}, {"A"}}));
    CHECK_EQ(project->primaryNetClass(sig), qicad::NetClass{"B"});
    // Default fills in the clearance, so the display name has it; membership does not.
    CHECK_EQ(project->effectiveNetClassName(sig), std::string{"B,A,Default"});
    // Each is a class of the project's.
    for (const auto& netClass : project->netClasses(sig)) {
        CHECK(std::ranges::find(project->netClasses(), netClass.name, &qicad::project::NetClass::name) != project->netClasses().end());
    }
    // A class whose name has a comma is still one class.
    CHECK((project->netClasses(qicad::NetName{"ODD"}) == std::vector<qicad::NetClass>{{"Comma,Class"}}));
    // Matched by nothing, Default.
    CHECK((project->netClasses(qicad::NetName{"GND"}) == std::vector<qicad::NetClass>{{"Default"}}));
    // With no net settings at all, Default.
    CHECK((qicad::Project{}.netClasses(sig) == std::vector<qicad::NetClass>{{"Default"}}));
    CHECK_EQ(qicad::Project{}.primaryNetClass(sig), qicad::NetClass{"Default"});
    CHECK_EQ(qicad::Project{}.effectiveNetClassName(sig), std::string{"Default"});
}

TEST_CASE("project: the colour of a net") {
    auto project = qicad::Project::parse(R"json({"net_settings": {
        "classes": [{"name": "Default", "pcb_color": "rgb(1, 2, 3)"}, {"name": "Power", "pcb_color": "#C80000"}, {"name": "Clear", "pcb_color": "rgba(9, 9, 9, 0)"}],
        "net_colors": {"OWN": "rgba(10, 20, 30, 1)", "CLEAR": "rgba(10, 20, 30, 0)"},
        "netclass_assignments": {"OWN": ["Power"], "VCC": ["Power"], "CLEAR": ["Power"], "NONE": ["Clear"]}}})json");
    REQUIRE_OK(project);
    // Its own, over its class's.
    CHECK(project->netColour(qicad::NetName{"OWN"}) == qicad::Color4f(10, 20, 30, 1));
    // Its class's, and the Default class's for any other.
    CHECK(project->netColour(qicad::NetName{"VCC"}) == qicad::Color4f(200, 0, 0, 1));
    CHECK(project->netColour(qicad::NetName{"SIG"}) == qicad::Color4f(1, 2, 3, 1));
    // A fully transparent colour counts as none.
    CHECK(project->netColour(qicad::NetName{"CLEAR"}) == qicad::Color4f(200, 0, 0, 1));
    CHECK(!project->netColour(qicad::NetName{"NONE"}));
    // With nothing to say, none.
    CHECK(!qicad::Project{}.netColour(qicad::NetName{"GND"}));
}

TEST_CASE("project: workspace, annotation and simulator options") {
    const std::string text = R"({"meta": {"version": 4},
        "schematic": {"annotation": {"reused_sheet_suffixes": true, "increment_pasted_suffix": false}, "ngspice": {"options": {"reltol": "1e-4"}}},
        "workspace": {"backend": "mdw", "workspace_id": "ws", "binding": "b", "later": 1, "library_sources": [
            {"id": "i", "backend_id": "mdw", "locator": "loc", "name": "Parts", "prefix": "P_", "pin": {"token": "t", "label": "v1"}}]}})";
    const auto read = qicad::Project::parse(text);
    REQUIRE_OK(read);
    REQUIRE(read->workspace());
    CHECK_EQ(*read->workspace()->backend, std::string("mdw"));
    CHECK_EQ(*read->workspace()->workspaceId, std::string("ws"));
    CHECK(read->workspace()->extra.contains("later"));
    REQUIRE(read->workspace()->librarySources && read->workspace()->librarySources->size() == 1U);
    const auto& source = read->workspace()->librarySources->front();
    CHECK_EQ(*source.prefix, std::string("P_"));
    CHECK_EQ(*source.pin->label, std::string("v1"));
    CHECK(read->schematicSettings()->annotationSettings->reusedSheetSuffixes == std::optional(true));
    CHECK(read->schematicSettings()->annotationSettings->incrementPastedSuffix == std::optional(false));
    CHECK_EQ(read->schematicSettings()->ngspiceSettings->options->at("reltol"), std::string("1e-4"));
    const auto out = read->toJson();
    REQUIRE_OK(out);
    CHECK(out->at("workspace") == parseJson(text).at("workspace"));
    CHECK(out->at("schematic").at("annotation") == parseJson(text).at("schematic").at("annotation"));
}
