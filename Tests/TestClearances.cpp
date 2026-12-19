/// @file
/// Evaluating rule conditions, and the clearances between copper items.
#include <algorithm>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "QiCad/Board.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Evaluation.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::customRules::Condition;
    using qicad::customRules::Value;

    /// An item with fixed properties, whose functions are `hasNetclass` alone.
    class FakeSubject : public qicad::customRules::Subject {
    public:
        explicit FakeSubject(std::map<std::string, Value> properties, const FakeSubject* parent = nullptr)
            : _properties(std::move(properties)), _parent(parent) {}

        Value property(std::string_view name, std::string_view) const override {
            const auto found = _properties.find(std::string(name));
            return found == _properties.end() ? Value::undefined() : found->second;
        }

        Value call(std::string_view name, std::span<const Value> arguments, std::string_view, const Subject*) const override {
            if (name == "hasnetclass" && arguments.size() == 1) {
                return Value::of(qicad::customRules::wildcardMatch(arguments[0].text, property("netclass", "").text));
            }
            return Value::undefined();
        }

        const Subject* parent() const override { return _parent; }

    private:
        std::map<std::string, Value> _properties;
        const FakeSubject* _parent;
    };

    bool holds(std::string_view expression, const FakeSubject& a, const FakeSubject* b = nullptr, std::string_view layer = "F.Cu") {
        const auto condition = Condition::compile(expression);
        if (!condition) {
            test::fail(__FILE__, __LINE__, "\"" + std::string(expression) + "\" does not compile: " + condition.error().message);
            return false;
        }
        return condition->test(a, b, layer);
    }

    const FakeSubject footprint({{"reference", Value::of(std::string("U1"))}});
    const FakeSubject pad({{"type", Value::of(std::string("Pad"))},
                           {"netclass", Value::of(std::string("Power"))},
                           {"hole_size_x", Value::of(0.8e6)},
                           {"text_number", Value::of(std::string(" 12.5 "))},
                           {"absent", Value::null()}},
                          &footprint);
    const FakeSubject track({{"type", Value::of(std::string("Track"))}, {"netclass", Value::of(std::string("Default"))}, {"line_width", Value::of(0.25e6)}});

}  // namespace

TEST_CASE("rule conditions: comparisons, units and logic") {
    CHECK(holds("", pad));
    CHECK(Condition{}.unconditional());
    CHECK(holds("A.Type == 'Pad'", pad));
    CHECK(holds("A.Type == 'pad'", pad));    // string equality ignores case
    CHECK(holds("A.TYPE != 'Track'", pad));  // names are not
    CHECK(holds("A.Hole_Size_X > 0.5mm && A.Hole_Size_X < 40mil", pad));
    CHECK(holds("A.Hole_Size_X == 0.4mm * 2", pad));
    CHECK(holds("A.Hole_Size_X == 800000", pad));  // a bare length is in nanometres
    CHECK(holds("A.Text_Number == 12.5", pad));    // a numeric string compares as a number
    CHECK(holds("A.Absent == null && !(A.Absent != null)", pad));
    CHECK(holds("A.Type == 'Track' || B.Type == 'Track'", pad, &track));
    CHECK(holds("B.Line_Width >= 0.25mm", pad, &track));
    CHECK(holds("L == 'In1.Cu' && L.Layer == 'In1.Cu'", pad, nullptr, "In1.Cu"));
    CHECK(holds("A.Parent.Reference == 'U1' && A.Reference == null || A.Parent.Reference == 'U1'", pad));
    CHECK(holds("A.hasNetclass('Pow*')", pad));
    CHECK(!holds("A.hasNetclass('Pow')", pad));

    // Undefined makes equality and inequality false, and coerces to zero.
    CHECK(!holds("A.Missing == 'x'", pad));
    CHECK(!holds("A.Missing != 'x'", pad));
    CHECK(holds("!(A.Missing == 'x')", pad));
    CHECK(holds("!A.Missing", pad));
    CHECK(holds("A.Missing < 1 && A.Missing + 2 == 2", pad));
    CHECK(holds("A.Missing || A.Type == 'Pad'", pad));
    CHECK(!holds("B.Type == 'Track'", pad));  // no B in a single-item test
    CHECK(!holds("A == null", pad));
    CHECK(!holds("A.Type < 'Track'", pad));  // text orders as zero
    CHECK(holds("A.Type <= 'Track'", pad));
    CHECK(!holds("A.intersectsArea('X')", pad));
    CHECK(!holds("A.Hole_Size_X / 0 > 1mm", pad));

    const auto compiled = Condition::compile("A.insideArea('X') || B.memberOf('G')");
    REQUIRE_OK(compiled);
    CHECK(compiled->refersToB());
    CHECK((compiled->functions() == std::vector<std::string>{"intersectskeepout", "memberofgroup"}));
    CHECK(!Condition::compile("A.Type = 'Pad'"));
}

TEST_CASE("rule conditions: wildcards") {
    using qicad::customRules::wildcardMatch;
    CHECK(wildcardMatch("*", ""));
    CHECK(wildcardMatch("U?", "U1"));
    CHECK(!wildcardMatch("U?", "U12"));
    CHECK(wildcardMatch("*Cu", "In1.Cu"));
    CHECK(wildcardMatch("a*b*c", "aXXbYbc"));
    CHECK(!wildcardMatch("a*b*c", "aXXbYbcd"));
    CHECK(!wildcardMatch("u1", "U1"));
    // A quoted string on the right of `==` or `!=` is a pattern: `*` and `?`
    // match the whole string, ignoring case.
    CHECK(holds("A.Type == 'Pad*'", pad));
    CHECK(holds("A.Type == '*ad'", pad));
    CHECK(holds("A.Type == 'Pa?'", pad));
    CHECK(holds("A.NetClass == 'Pow*'", pad));
    CHECK(holds("A.Type != 'Via*'", pad));
    CHECK(!holds("A.Type == 'Track*'", pad));
    CHECK(!holds("A.Type == 'Pad?'", pad));  // `?` wants one more character
}

namespace {

    const std::string header =
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\") (net 3 \"SIG\")\n";

    qicad::Board board(const std::string& body) {
        auto parsed = qicad::Board::parse(header + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::Project project() {
        auto parsed = qicad::Project::parse(R"({
            "board": {"design_settings": {"defaults": {"zones": {"min_clearance": 0.3}}}},
            "net_settings": {"classes": [{"name": "Default", "clearance": 0.2}, {"name": "Power", "clearance": 0.5}, {"name": "Thin"}],
                             "netclass_assignments": {"VCC": ["Power"]},
                             "netclass_patterns": [{"pattern": "SIG*", "netclass": "Thin"}]}})");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + parsed.error().message);
            return qicad::Project{};
        }
        return std::move(*parsed);
    }

    qicad::CustomRules rules(const std::string& text) {
        auto parsed = qicad::CustomRules::parse("(version 1)\n" + text);
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + parsed.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*parsed);
    }

    const std::string zone =
        "(zone (net \"GND\") (layers \"F.Cu\" \"In1.Cu\") (uuid \"00000000-0000-0000-0000-000000000001\") (connect_pads (clearance 0.25))"
        " (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";

    /// Items 1 (VCC track), 2 (SIG via), 3 (GND track), 4 (unconnected
    /// track, far away) and 5 (a footprint with pads 0 (SIG, own clearance)
    /// and 1 (unconnected), clearance 0.15).
    const std::string items =
        "(segment (start 1 1) (end 5 1) (width 0.2) (layer \"F.Cu\") (net \"VCC\"))\n"
        "(via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"SIG\"))\n"
        "(segment (start 1 2) (end 5 2) (width 0.2) (layer \"F.Cu\") (net \"GND\"))\n"
        "(segment (start 100 100) (end 105 100) (width 0.2) (layer \"F.Cu\"))\n"
        "(footprint \"L:F\" (layer \"F.Cu\") (at 15 15) (clearance 0.15)\n"
        "  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"SIG\") (clearance 0.4))\n"
        "  (pad \"2\" thru_hole circle (at 2 0) (size 1 1) (drill 0.5) (layers \"*.Cu\")))\n";

}  // namespace

TEST_CASE("clearances: net classes, zones and local overrides") {
    const qicad::Board b = board(zone + items);
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::ClearanceResolver resolver(b, environment, nullptr);
    CHECK(resolver.warnings().empty());
    using qicad::board::ClearanceSource;
    using qicad::board::ItemReference;
    const auto at = [&](ItemReference other, const std::string& layer = "F.Cu") {
        return resolver.clearance({0, std::nullopt}, other, layer);
    };

    // The zone's own 0.25 against VCC's net class 0.5.
    REQUIRE(at({1, std::nullopt}));
    CHECK(at({1, std::nullopt})->value == 0.5);
    CHECK(at({1, std::nullopt})->source == ClearanceSource::NetClass);
    // SIG's class "Thin" has no clearance, so falls back on Default's 0.2: the zone's 0.25 wins.
    CHECK(at({2, std::nullopt})->value == 0.25);
    CHECK(at({2, std::nullopt})->source == ClearanceSource::Zone);
    CHECK(at({2, std::nullopt}, "In1.Cu")->value == 0.25);
    CHECK(!at({2, std::nullopt}, "F.SilkS"));
    CHECK(!at({1, std::nullopt}, "In1.Cu"));  // the track is not there
    CHECK(!at({3, std::nullopt}));            // the same net
    CHECK(!at({0, std::nullopt}));            // the same item
    // A pad's own clearance, then its footprint's, even below the zone's.
    CHECK(at({5, 1})->value == 0.4);
    CHECK(at({5, 1})->source == ClearanceSource::Pad);
    CHECK(at({5, 2})->value == 0.15);
    CHECK(at({5, 2})->source == ClearanceSource::Footprint);

    // Without connect_pads, the project's zone default applies.
    const qicad::Board plain = board("(zone (net \"GND\") (layer \"F.Cu\") (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20))))\n" + items);
    const qicad::ClearanceResolver defaults(plain, environment, nullptr);
    CHECK(defaults.clearance({0, std::nullopt}, {2, std::nullopt}, "F.Cu")->value == 0.3);
    // Without a project, only the zone's own.
    const qicad::ClearanceResolver bare(b, qicad::Environment{}, nullptr);
    CHECK(bare.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu")->value == 0.25);
    CHECK(bare.largestClearance() == 0.4);

    // The zone's near neighbours: not the far track, nor its own net.
    const auto near = resolver.zoneClearances({0, std::nullopt});
    std::vector<std::pair<ItemReference, std::string>> found;
    for (const auto& entry : near) {
        found.emplace_back(entry.item, entry.layer);
    }
    CHECK(
        found ==
        (std::vector<std::pair<ItemReference, std::string>>{
            {{1, std::nullopt}, "F.Cu"}, {{2, std::nullopt}, "F.Cu"}, {{5, 1}, "F.Cu"}, {{5, 2}, "F.Cu"}, {{2, std::nullopt}, "In1.Cu"}, {{5, 2}, "In1.Cu"}}));
    CHECK(resolver.zoneClearances({1, std::nullopt}).empty());  // not a zone
    CHECK(resolver.zoneClearances().size() == 1);
}

TEST_CASE("clearances: custom rules") {
    const qicad::Board b = board(zone + items);
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules r = rules(
        "(rule \"zones to power\" (constraint clearance (min 1mm)) (condition \"A.Type == 'Zone' && B.hasNetclass('Pow*')\"))\n"
        "(rule \"power inner\" (layer inner) (constraint clearance (min 2mm)) (condition \"A.NetClass == 'Power' || B.NetClass == 'Power'\"))\n"
        "(rule \"U7\" (constraint clearance (min 0.05mm)) (condition \"A.memberOfFootprint('U?') && A.Pad_Number == '2'\"))\n"
        "(rule \"overlap\" (constraint clearance (min -0.1mm)) (condition \"A.isPlated() && A.Type == 'Via'\"))\n"
        "(rule \"no min\" (constraint clearance (max 9mm)))\n"
        "(rule \"area\" (constraint clearance (min 3mm)) (condition \"A.intersectsArea('Keep')\"))\n");
    const qicad::ClearanceResolver resolver(b, environment, &r);
    using qicad::board::ClearanceSource;
    const auto at = [&](qicad::board::ItemReference other, const std::string& layer = "F.Cu") {
        return resolver.clearance({0, std::nullopt}, other, layer);
    };

    // The rule matches with the items in either order.
    CHECK(at({1, std::nullopt})->value == 1.0);
    CHECK(at({1, std::nullopt})->source == ClearanceSource::Rule);
    CHECK(at({1, std::nullopt})->rule == "zones to power");
    // A rule replaces a smaller implicit clearance, and a negative one is kept.
    CHECK(at({2, std::nullopt})->value == -0.1);
    CHECK(at({2, std::nullopt}, "In1.Cu")->value == -0.1);
    // A pad's override beats the rules.
    CHECK(at({5, 2})->value == 0.15);
    CHECK(at({5, 2})->source == ClearanceSource::Footprint);
    CHECK(at({5, 1})->value == 0.4);
    CHECK(resolver.largestClearance() == 3.0);
    // The rule calling a function that cannot be evaluated is reported.
    REQUIRE(resolver.warnings().size() == 1);
    CHECK(resolver.warnings()[0].message.find("\"area\"") != std::string::npos);
}

TEST_CASE("clearances: a teardrop is a track to conditions, of either kind, and a zone for all else") {
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules r = rules(
        "(rule \"tracks\" (constraint clearance (min 1mm)) (condition \"A.Type == 'Track' && B.NetClass == 'Power'\"))\n"
        "(rule \"zones\" (constraint clearance (min 2mm)) (condition \"A.Type == 'Zone' && B.NetClass == 'Power'\"))\n");
    using qicad::board::ClearanceSource;
    using qicad::board::ItemReference;
    for (const std::string kind : {"padvia", "track_end"}) {
        const std::string teardrop = "(zone (net \"GND\") (layers \"F.Cu\" \"In1.Cu\") (uuid \"00000000-0000-0000-0000-000000000001\") (connect_pads (clearance 0.25))"
                                     " (attr (teardrop (type " +
                                     kind + "))) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
        const qicad::Board b = board(teardrop + items);
        // Against the VCC track, of class Power: the rule for tracks, though the one for zones
        // comes later.
        const qicad::ClearanceResolver resolver(b, environment, &r);
        const auto against = resolver.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu");
        REQUIRE(against);
        CHECK(against->value == 1.0);
        CHECK(against->rule == "tracks");
        // Filling asks the same of the rules.
        const auto knockouts = resolver.zoneClearances({0, std::nullopt});
        const auto aroundTrack = std::ranges::find_if(knockouts, [](const qicad::board::ZoneClearance& c) { return c.item == ItemReference{1, std::nullopt}; });
        REQUIRE(aroundTrack != knockouts.end());
        CHECK(aroundTrack->clearance.rule == "tracks");
        // Without rules it is a zone still: its own clearance raises its net class's.
        const qicad::ClearanceResolver plain(b, environment, nullptr);
        CHECK(plain.clearance({0, std::nullopt}, {2, std::nullopt}, "F.Cu")->value == 0.25);
        CHECK(plain.clearance({0, std::nullopt}, {2, std::nullopt}, "F.Cu")->source == ClearanceSource::Zone);
    }
    // Any other zone is a zone to conditions.
    const qicad::Board ordinaryBoard = board(zone + items);
    const qicad::ClearanceResolver ordinary(ordinaryBoard, environment, &r);
    CHECK(ordinary.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu")->rule == "zones");
}

TEST_CASE("clearances: a zone's name is a condition's property") {
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules r = rules("(rule \"named\" (constraint clearance (min 3mm)) (condition \"A.Type == 'Zone' && A.Name == '*FP'\"))\n");
    const auto namedZone = [](const std::string& name) {
        return "(zone (net \"GND\") (name \"" + name +
               "\") (layers \"F.Cu\") (uuid \"00000000-0000-0000-0000-000000000001\")"
               " (connect_pads (clearance 0.25)) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
    };
    // The pattern matches the stored name, ignoring case: the rule applies.
    const qicad::Board matching = board(namedZone("KeepoutFP") + items);
    const qicad::ClearanceResolver resolver(matching, environment, &r);
    const auto against = resolver.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu");
    REQUIRE(against);
    CHECK(against->rule == "named");
    CHECK(against->value == 3.0);
    // A name the pattern does not match leaves the net class's clearance.
    const qicad::Board unmatched = board(namedZone("Keepout") + items);
    const qicad::ClearanceResolver other(unmatched, environment, &r);
    CHECK(other.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu")->value == 0.5);
}

TEST_CASE("clearances: groups, sheets and component classes in conditions") {
    const qicad::Board b = board(zone +
                                 "(footprint \"L:Reg\" (layer \"F.Cu\") (at 5 5) (uuid \"00000000-0000-0000-0000-0000000000f1\") (sheetname \"/Power/Reg/\") "
                                 "(sheetfile \"r.kicad_sch\")\n"
                                 "  (property \"Reference\" \"U3\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                                 "  (property \"Rating\" \"400\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                                 "  (component_classes (class \"HV\"))\n"
                                 "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"SIG\")))\n"
                                 "(group \"Inner\" (uuid \"00000000-0000-0000-0000-0000000000a1\") (members \"00000000-0000-0000-0000-0000000000f1\"))\n"
                                 "(group \"Outer\" (uuid \"00000000-0000-0000-0000-0000000000a2\") (members \"00000000-0000-0000-0000-0000000000a1\"))\n");
    const auto clearance = [&](const std::string& condition) {
        const qicad::CustomRules r = rules("(rule \"r\" (constraint clearance (min 5mm)) (condition \"" + condition + "\"))");
        const qicad::ClearanceResolver resolver(b, qicad::Environment{}, &r);
        CHECK(resolver.warnings().empty());
        return resolver.clearance({0, std::nullopt}, {1, 2}, "F.Cu").value().value;
    };
    CHECK(clearance("A.memberOfGroup('Out*')") == 5.0);
    CHECK(clearance("A.memberOfGroup('Nope')") == 0.25);
    CHECK(clearance("A.memberOfSheet('/Power/Reg')") == 5.0);
    CHECK(clearance("A.memberOfSheet('/Power')") == 0.25);
    CHECK(clearance("A.memberOfSheetOrChildren('/Power')") == 5.0);
    CHECK(clearance("A.memberOfSheetOrChildren('/Pow')") == 0.25);
    CHECK(clearance("A.hasComponentClass('H*')") == 5.0);
    CHECK(clearance("A.memberOfFootprint('${Class:HV}')") == 5.0);
    CHECK(clearance("A.memberOfFootprint('L:R*')") == 5.0);
    CHECK(clearance("A.Parent.getField('Rating') > 300") == 5.0);
    CHECK(clearance("A.Rating == '400' && A.Parent.Orientation == 0deg") == 5.0);
    CHECK(clearance("A.existsOnLayer('F.*') && !A.existsOnLayer('B.Cu')") == 5.0);
}

TEST_CASE("clearances: the board minimum, net ties and item properties") {
    auto parsed = qicad::Project::parse(R"({
        "board": {"design_settings": {"rules": {"min_clearance": 0.3}}},
        "net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsed);
    qicad::Environment environment;
    environment.project = &*parsed;
    const qicad::Board b = board(
        "(segment (start 1 1) (end 5 1) (width 0.2) (layer \"F.Cu\") (net \"VCC\"))\n"
        "(arc (start 1 3) (mid 3 4) (end 5 3) (width 0.2) (layer \"F.Cu\") (net \"GND\"))\n"
        "(footprint \"L:Tie\" (layer \"F.Cu\") (at 15 15) (net_tie_pad_groups \"1, 2\")\n"
        "  (property \"Reference\" \"NT1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (clearance 0.1))\n"
        "  (pad \"2\" smd rect (at 2 0) (size 1 1) (layers \"F.Cu\") (net \"VCC\"))\n"
        "  (pad \"3\" smd rect (at 4 0) (size 1 1) (layers \"F.Cu\") (net \"SIG\")))\n");
    const qicad::ClearanceResolver resolver(b, environment, nullptr);
    using qicad::board::ClearanceSource;
    // The minimum raises the net classes' clearance and a pad's override.
    CHECK(resolver.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu")->value == 0.3);
    CHECK(resolver.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu")->source == ClearanceSource::Board);
    CHECK(resolver.clearance({0, std::nullopt}, {2, 1}, "F.Cu")->value == 0.3);
    // Pads of one net-tie group need none; a pad outside it does.
    CHECK(resolver.clearance({2, 1}, {2, 2}, "F.Cu")->value == 0.0);
    CHECK(resolver.clearance({2, 1}, {2, 2}, "F.Cu")->source == ClearanceSource::NetTie);
    CHECK(resolver.clearance({2, 2}, {2, 3}, "F.Cu")->source == ClearanceSource::Board);
    // A rule is not raised to the minimum.
    const auto ruled = [&](const std::string& condition) {
        const qicad::CustomRules r = rules("(rule \"r\" (constraint clearance (min 0.1mm)) (condition \"" + condition + "\"))");
        const qicad::ClearanceResolver withRules(b, environment, &r);
        return withRules.clearance({0, std::nullopt}, {1, std::nullopt}, "F.Cu").value().value;
    };
    CHECK(ruled("") == 0.1);
    CHECK(ruled("A.Type == 'Track' && B.Type == 'Track'") == 0.1);  // a routed arc is a Track
    CHECK(ruled("A.NetName == 'VCC'") == 0.1);
    CHECK(ruled("A.Net == 2 || B.Net == 2") == 0.1);  // nets count from GND, 1
    CHECK(ruled("A.Net_Name == 'VCC' || B.Net_Name == 'VCC'") == 0.3);
    CHECK(ruled("A.NetName == B.NetName") == 0.3);
    CHECK(ruled("A.Line_Width == 0.2mm") == 0.1);
}

TEST_CASE("clearances: display values of pads and vias") {
    const qicad::Board b = board(
        "(via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"SIG\"))\n"
        "(footprint \"L:F\" (layer \"F.Cu\") (at 15 15)\n"
        "  (property \"Reference\" \"U1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" thru_hole roundrect (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (roundrect_rratio 0.25) (chamfer_ratio 0.2) (chamfer top_left)"
        " (net \"GND\")))\n");
    const auto holds = [&](const std::string& condition) {
        const qicad::CustomRules r = rules("(rule \"r\" (constraint clearance (min 5mm)) (condition \"" + condition + "\"))");
        const qicad::ClearanceResolver resolver(b, qicad::Environment{}, &r);
        return resolver.clearance({0, std::nullopt}, {1, 1}, "F.Cu").value().value == 5.0;
    };
    CHECK(holds("A.Via_Type == 'Through' || B.Via_Type == 'Through'"));
    CHECK(holds("A.Pad_Type == 'Through-hole' || B.Pad_Type == 'Through-hole'"));
    CHECK(holds("A.Pad_Shape == 'Chamfered rectangle' || B.Pad_Shape == 'Chamfered rectangle'"));
    CHECK(!holds("A.Pad_Type == 'thru_hole' || B.Pad_Type == 'thru_hole'"));
    // KiCad 11's.
    const qicad::Board bare = board("(via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"SIG\"))\n"
                                    "(footprint \"L:F\" (layer \"F.Cu\") (at 15 15) (pad \"1\" non_component rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\")))\n");
    const qicad::CustomRules named = rules("(rule \"r\" (constraint clearance (min 5mm)) (condition \"A.Pad_Type == 'Non-component' || B.Pad_Type == 'Non-component'\"))");
    CHECK(qicad::ClearanceResolver(bare, qicad::Environment{}, &named).clearance({0, std::nullopt}, {1, 0}, "F.Cu").value().value == 5.0);
}

TEST_CASE("clearances: a net in several classes, in conditions and as a clearance's source") {
    // VCC is in HighSpeed and Power, GND in Power alone.
    auto read = qicad::Project::parse(R"({"net_settings": {
        "classes": [{"name": "Default", "priority": 2147483647, "clearance": 0.2}, {"name": "HighSpeed", "priority": 1, "clearance": 0.4},
                    {"name": "Power", "priority": 2, "clearance": 0.3}],
        "netclass_assignments": {"VCC": ["Power", "HighSpeed"], "GND": ["Power"]}}})");
    REQUIRE_OK(read);
    const qicad::Project p = std::move(*read);
    qicad::Environment environment;
    environment.project = &p;
    const qicad::Board b = board(items);
    using qicad::board::ItemReference;
    const ItemReference vcc{0, std::nullopt};
    const ItemReference gnd{2, std::nullopt};

    // VCC's clearance is HighSpeed's, the first of its classes, and named for it.
    const qicad::ClearanceResolver resolver(b, environment, nullptr);
    const auto clearance = resolver.clearance(vcc, gnd, "F.Cu");
    REQUIRE(clearance);
    CHECK(clearance->value == 0.4);
    CHECK(clearance->source == qicad::board::ClearanceSource::NetClass);
    CHECK_EQ(clearance->rule, std::string{"HighSpeed"});

    // Whether a rule with `condition` selects the track at `item`.
    const auto selects = [&](const std::string& condition, ItemReference item) {
        const qicad::CustomRules custom = rules("(rule \"r\" (condition \"" + condition + "\") (constraint track_width (min 1mm)))");
        const qicad::ClearanceResolver withRules(b, environment, &custom);
        return withRules.ruleBounds(qicad::customRules::ConstraintType::TrackWidth, item, "F.Cu").selected();
    };
    // NetClass is the whole name, and equal to each of its classes, as a wildcard too.
    CHECK(selects("A.NetClass == 'HighSpeed,Power'", vcc));
    CHECK(selects("A.NetClass == 'Power'", vcc));
    CHECK(selects("A.NetClass == 'power'", vcc));
    CHECK(selects("A.NetClass == 'High*'", vcc));
    CHECK(!selects("A.NetClass == 'Default'", vcc));
    CHECK(!selects("A.NetClass != 'Power'", vcc));
    // hasNetclass tries each class; hasExactNetclass the whole name.
    CHECK(selects("A.hasNetclass('Pow*')", vcc));
    CHECK(!selects("A.hasNetclass('Default')", vcc));
    CHECK(!selects("A.hasExactNetclass('Power')", vcc));
    CHECK(selects("A.hasExactNetclass('HighSpeed,Power')", vcc));
    CHECK(selects("A.hasExactNetclass('Power')", gnd));
}
