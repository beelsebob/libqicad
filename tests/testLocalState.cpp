// Reading, writing and round-tripping .kicad_prl documents.
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include "kicad/kicad.hpp"
#include "testFramework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

}  // namespace

TEST_CASE("local state: full fixture parses with typed values") {
    const auto state = kicad::parseLocalState(fixture("full.kicad_prl"));
    REQUIRE_OK(state);
    const kicad::LocalState& s = *state;
    CHECK_EQ(*s.metadata()->version, 7);
    REQUIRE(s.board());
    // 0x...08_82002663: bits 0, 1, 5, 6, 9, 10, 13, 25, 31 and 35.
    const kicad::localState::LayerSet& layers = *s.board()->visibleLayers;
    CHECK_EQ(layers.count(), 10U);
    CHECK(layers.test(0) && layers.test(1) && !layers.test(2) && layers.test(5) && layers.test(31));
    CHECK(layers.test(35) && !layers.test(36));
    CHECK_EQ(*s.board()->opacity->zones, 0.6);
    CHECK_EQ(*s.board()->selectionFilter->gridItems, true);
    CHECK_EQ(*s.schematic()->selectionFilter->ruleAreas, true);
    REQUIRE(s.project() && !s.project()->files.empty());
    CHECK_EQ(*(s.project()->files)[0].window->posX, -10);
    CHECK_EQ(s.openJobsets().size(), 1U);
    REQUIRE(s.git());
    CHECK_EQ(s.git()->preferences.at("repo_username"), std::string("someone"));
    CHECK_EQ(*s.git()->integrationDisabled, false);
    CHECK(s.netInspectorPanel()->contains("col_order"));
}

TEST_CASE("local state: round trip is lossless") {
    const std::string original = fixture("full.kicad_prl");
    const auto first = kicad::parseLocalState(original);
    REQUIRE_OK(first);
    const auto text = kicad::serializeLocalState(*first);
    REQUIRE_OK(text);
    const auto second = kicad::parseLocalState(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // Everything is kept, except empty lists, which are not written.
    auto expected = kicad::Json::parse(original);
    expected["board"].erase("hidden_netclasses");
    expected["schematic"].erase("hierarchy_collapsed");
    CHECK(kicad::Json::parse(*text) == expected);
}

TEST_CASE("local state: git settings can be omitted") {
    const auto state = kicad::parseLocalState(fixture("full.kicad_prl"));
    REQUIRE_OK(state);
    const auto json = kicad::localStateToJson(*state, kicad::WriteOptions{.omitGitSettings = true});
    REQUIRE_OK(json);
    CHECK(!json->contains("git"));
    CHECK(json->contains("board"));
}

TEST_CASE("local state: visible_items \"none\" must be alone") {
    CHECK(kicad::parseLocalState(R"({"board": {"visible_items": ["none"]}})").has_value());
    const auto bad = kicad::parseLocalState(R"({"board": {"visible_items": ["none", "vias"]}})");
    REQUIRE(!bad);
    CHECK(bad.error().code == kicad::ErrorCode::InvalidValue);
}

TEST_CASE("local state: field validation") {
    const auto opacity = kicad::parseLocalState(R"({"board": {"opacity": {"vias": "1"}}})");
    REQUIRE(!opacity);
    CHECK(opacity.error().code == kicad::ErrorCode::TypeMismatch);
    CHECK(opacity.error().message.starts_with("/board/opacity/vias"));

    // Unusual values are the application's business, not the format's.
    CHECK(kicad::parseLocalState(R"({"board": {"opacity": {"vias": 1.5}}})").has_value());
    CHECK(kicad::parseLocalState(R"({"project": {"files": [{"window": {"size_x": -1}}]}})").has_value());

    const auto prefixed = kicad::parseLocalState(R"({"board": {"visible_layers": "0xff"}})");
    REQUIRE(!prefixed);
    CHECK(prefixed.error().code == kicad::ErrorCode::InvalidValue);
    const auto bareNone = kicad::parseLocalState(R"({"board": {"visible_items": "none"}})");
    REQUIRE(!bareNone);
    CHECK(bareNone.error().code == kicad::ErrorCode::TypeMismatch);

    const auto layers = kicad::parseLocalState(R"({"board": {"visible_layers": "xyz"}})");
    REQUIRE(!layers);
    CHECK(layers.error().code == kicad::ErrorCode::InvalidValue);

    const auto git = kicad::parseLocalState(R"({"git": {"repo_username": 3}})");
    REQUIRE(!git);
    CHECK(git.error().code == kicad::ErrorCode::TypeMismatch);

    const auto size = kicad::parseLocalState(R"({"project": {"files": [{"window": {"size_x": 1.5}}]}})");
    REQUIRE(!size);
    CHECK(size.error().code == kicad::ErrorCode::TypeMismatch);
}

TEST_CASE("local state: newer version is not written") {
    const auto state = kicad::parseLocalState(R"({"meta": {"version": 8}})");
    REQUIRE_OK(state);
    const auto refused = kicad::serializeLocalState(*state);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    const auto allowed = kicad::localStateToJson(*state, kicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(allowed);
    CHECK((*allowed)["meta"]["version"] == 7);
}

TEST_CASE("local state: visible_layers hexadecimal layer sets") {
    const auto read = [](const std::string& value) {
        return kicad::parseLocalState(R"({"board": {"visible_layers": ")" + value + R"("}})");
    };
    const auto written = [](const kicad::LocalState& state) {
        const auto json = kicad::localStateToJson(state);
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
    CHECK(tooWide.error().code == kicad::ErrorCode::OutOfRange);
    for (const std::string_view bad : std::initializer_list<std::string_view>{"0xff", "", "___", "12 34", "g1", "-1"}) {
        const auto r = read(std::string(bad));
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidValue);
    }
}
