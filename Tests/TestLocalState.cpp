/// @file
/// Reading, writing and round-tripping .kicad_prl documents.
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/LocalState/BoardState.hpp"
#include "TestFramework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

}  // namespace

TEST_CASE("local state: full fixture parses with typed values") {
    const auto state = qicad::LocalState::parse(fixture("full.kicad_prl"));
    REQUIRE_OK(state);
    const qicad::LocalState& s = *state;
    CHECK_EQ(*s.metadata()->version, 7);
    REQUIRE(s.board());
    // 0x...08_82002663: bits 0, 1, 5, 6, 9, 10, 13, 25, 31 and 35.
    const qicad::localState::LayerSet& layers = *s.board()->visibleLayers;
    CHECK_EQ(layers.count(), 10U);
    CHECK(layers.test(0) && layers.test(1) && !layers.test(2) && layers.test(5) && layers.test(31));
    CHECK(layers.test(35) && !layers.test(36));
    CHECK_EQ(*s.board()->opacity->zones, 0.6);
    CHECK_EQ(*s.board()->selectionFilter->gridItems, true);
    CHECK_EQ(*s.schematic()->selectionFilter->ruleAreas, true);
    REQUIRE(s.project() && !s.project()->files.empty());
    CHECK_EQ(*(s.project()->files)[0].window->positionX, -10);
    CHECK_EQ(s.openJobsets().size(), 1U);
    REQUIRE(s.gitSettings());
    CHECK_EQ(s.gitSettings()->preferences.at("repo_username"), std::string("someone"));
    CHECK_EQ(*s.gitSettings()->integrationDisabled, false);
    CHECK(s.netInspectorPanel()->contains("col_order"));
}

TEST_CASE("local state: round trip is lossless") {
    const std::string original = fixture("full.kicad_prl");
    const auto first = qicad::LocalState::parse(original);
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = qicad::LocalState::parse(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // Everything is kept, except empty lists, which are not written.
    auto expected = qicad::Json::parse(original);
    expected["board"].erase("hidden_netclasses");
    expected["schematic"].erase("hierarchy_collapsed");
    CHECK(qicad::Json::parse(*text) == expected);
}

TEST_CASE("local state: git settings can be omitted") {
    const auto state = qicad::LocalState::parse(fixture("full.kicad_prl"));
    REQUIRE_OK(state);
    const auto json = state->toJson(qicad::WriteOptions{.omitGitSettings = true});
    REQUIRE_OK(json);
    CHECK(!json->contains("git"));
    CHECK(json->contains("board"));
}

TEST_CASE("local state: visible_items \"none\" must be alone") {
    CHECK(qicad::LocalState::parse(R"({"board": {"visible_items": ["none"]}})").has_value());
    const auto bad = qicad::LocalState::parse(R"({"board": {"visible_items": ["none", "vias"]}})");
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("local state: field validation") {
    const auto opacity = qicad::LocalState::parse(R"({"board": {"opacity": {"vias": "1"}}})");
    REQUIRE(!opacity);
    CHECK(opacity.error().code == qicad::ErrorCode::TypeMismatch);
    CHECK(opacity.error().message.starts_with("/board/opacity/vias"));

    // Unusual values are the application's business, not the format's.
    CHECK(qicad::LocalState::parse(R"({"board": {"opacity": {"vias": 1.5}}})").has_value());
    CHECK(qicad::LocalState::parse(R"({"project": {"files": [{"window": {"size_x": -1}}]}})").has_value());

    const auto prefixed = qicad::LocalState::parse(R"({"board": {"visible_layers": "0xff"}})");
    REQUIRE(!prefixed);
    CHECK(prefixed.error().code == qicad::ErrorCode::InvalidValue);
    const auto bareNone = qicad::LocalState::parse(R"({"board": {"visible_items": "none"}})");
    REQUIRE(!bareNone);
    CHECK(bareNone.error().code == qicad::ErrorCode::TypeMismatch);

    const auto layers = qicad::LocalState::parse(R"({"board": {"visible_layers": "xyz"}})");
    REQUIRE(!layers);
    CHECK(layers.error().code == qicad::ErrorCode::InvalidValue);

    const auto git = qicad::LocalState::parse(R"({"git": {"repo_username": 3}})");
    REQUIRE(!git);
    CHECK(git.error().code == qicad::ErrorCode::TypeMismatch);

    const auto size = qicad::LocalState::parse(R"({"project": {"files": [{"window": {"size_x": 1.5}}]}})");
    REQUIRE(!size);
    CHECK(size.error().code == qicad::ErrorCode::TypeMismatch);
}

TEST_CASE("local state: newer version is not written") {
    const auto state = qicad::LocalState::parse(R"({"meta": {"version": 8}})");
    REQUIRE_OK(state);
    const auto refused = state->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    const auto allowed = state->toJson(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(allowed);
    CHECK((*allowed)["meta"]["version"] == 7);
}

TEST_CASE("local state: upgradeVersions stamps an older version") {
    const auto state = qicad::LocalState::parse(R"({"meta": {"version": 5}})");
    REQUIRE_OK(state);
    const auto upgraded = state->toJson(qicad::WriteOptions{.upgradeVersions = true});
    REQUIRE_OK(upgraded);
    CHECK((*upgraded)["meta"]["version"] == qicad::localState::versions::current);
    // An ordinary write retains the older version.
    const auto plain = state->toJson();
    REQUIRE_OK(plain);
    CHECK((*plain)["meta"]["version"] == 5);
    // A newer version is still refused: upgrading it would be a downgrade.
    const auto newer = qicad::LocalState::parse(R"({"meta": {"version": 8}})");
    REQUIRE_OK(newer);
    const auto refused = newer->toJson(qicad::WriteOptions{.upgradeVersions = true});
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
}

TEST_CASE("local state: visible_layers hexadecimal layer sets") {
    const auto read = [](const std::string& value) {
        return qicad::LocalState::parse(R"({"board": {"visible_layers": ")" + value + R"("}})");
    };
    const auto written = [](const qicad::LocalState& state) {
        const auto json = state.toJson();
        return json ? (*json)["board"]["visible_layers"].get<std::string>() : std::string("(error)");
    };
    // The reported value is accepted unchanged and written back canonically.
    const auto reported = read("00000000_00000000_00000008_82002663");
    REQUIRE_OK(reported);
    CHECK_EQ(written(*reported), std::string("00000000_00000000_00000008_82002663"));
    // Either case and any underscore placement read the same bits.
    const auto mixed = read("8_8200_2663");
    REQUIRE_OK(mixed);
    CHECK(*mixed->board()->visibleLayers == *reported->board()->visibleLayers);
    const auto upper = read("FFFFFFFF");
    REQUIRE_OK(upper);
    CHECK_EQ(written(*upper), std::string("00000000_00000000_00000000_ffffffff"));
    // Older, shorter values are padded to 128 bits on write.
    const auto shortValue = read("fff");
    REQUIRE_OK(shortValue);
    CHECK_EQ(written(*shortValue), std::string("00000000_00000000_00000000_00000fff"));
    // Leading zero digits beyond 128 bits are harmless; set bits are not.
    CHECK(read("0_00000000_00000000_00000000_00000001").has_value());
    const auto tooWide = read("1_00000000_00000000_00000000_00000000");
    REQUIRE(!tooWide);
    CHECK(tooWide.error().code == qicad::ErrorCode::OutOfRange);
    for (const std::string_view bad : std::initializer_list<std::string_view>{"0xff", "", "___", "12 34", "g1", "-1"}) {
        const auto r = read(std::string(bad));
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::InvalidValue);
    }
}

TEST_CASE("local state: the workspace, and opacity outside a group") {
    const std::string text = R"({"meta": {"version": 7}, "board": {"opacity": {"outside_group": 0.25}},
        "workspace": {"disabled_here": true, "items": {"a.kicad_sch": "item"}, "accounts": {"mdw": "me"}, "login_endpoint": "e",
            "items_binding": {"backend": "mdw", "workspace_id": "w", "binding": "b"},
            "bases": {"a.kicad_sch": {"revision_id": "r", "revision_label": "v2"}}, "later": 1}})";
    const auto read = qicad::LocalState::parse(text);
    REQUIRE_OK(read);
    CHECK_EQ(*read->board()->opacity->outsideGroup, 0.25);
    REQUIRE(read->workspace());
    CHECK(read->workspace()->disabledHere == std::optional(true));
    CHECK_EQ(read->workspace()->items->at("a.kicad_sch"), std::string("item"));
    CHECK_EQ(*read->workspace()->bases->at("a.kicad_sch").revisionLabel, std::string("v2"));
    CHECK_EQ(*read->workspace()->itemsBinding->workspaceId, std::string("w"));
    const auto out = read->toJson();
    REQUIRE_OK(out);
    CHECK(out->at("workspace") == qicad::Json::parse(text).at("workspace"));
    CHECK(out->at("board") == qicad::Json::parse(text).at("board"));
}
