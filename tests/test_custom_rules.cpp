// Reading, writing and validating .kicad_dru custom design rules.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;
    using kicad::custom_rules::ConstraintType;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// A version-2 document with `body` after the version list.
    std::string dru(const std::string& body) {
        return "(version 2)\n" + body + "\n";
    }

    /// A document holding one rule with the given clauses.
    std::string rule(const std::string& clauses) {
        return dru("(rule \"r\" " + clauses + ")");
    }

    void expect_error(const std::string& text, ErrorCode code, const std::string& fragment, int line) {
        const auto result = kicad::parse_custom_rules(text);
        if (result) {
            test::fail(__FILE__, line, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, line,
                "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

#define EXPECT_ERROR(text, code, fragment) expect_error(text, code, fragment, __LINE__)

    /// The only rule of a strictly parsed document.
    kicad::custom_rules::Rule only_rule(const std::string& text) {
        const auto parsed = kicad::parse_custom_rules(text);
        REQUIRE_OK(parsed);
        const auto rules = parsed->rules();
        REQUIRE(rules.size() == 1);
        return *rules.front();
    }

    const kicad::custom_rules::Constraint* find(const kicad::custom_rules::Rule& r, ConstraintType type) {
        for (const auto& c : r.constraints) {
            if (c.type == type) {
                return &c;
            }
        }
        return nullptr;
    }

    kicad::CustomRules only_rules_document(const std::string& text) {
        auto parsed = kicad::parse_custom_rules(text);
        REQUIRE_OK(parsed);
        return *parsed;
    }

    /// A fresh, empty directory removed when the test ends.
    class TempDir {
    public:
        TempDir() : path_(fs::temp_directory_path() / ("kicad_rw_dru_test_" + std::to_string(counter()++))) {
            fs::remove_all(path_);
            fs::create_directories(path_);
        }

        ~TempDir() {
            std::error_code ignored;
            fs::remove_all(path_, ignored);
        }

        TempDir(const TempDir&) = delete;
        TempDir& operator=(const TempDir&) = delete;

        [[nodiscard]] const fs::path& path() const { return path_; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path path_;
    };

}  // namespace

// --- reading -------------------------------------------------------------------

TEST_CASE("dru: fixture is read with every clause typed") {
    const auto parsed = kicad::parse_custom_rules(fixture("full.kicad_dru"));
    REQUIRE_OK(parsed);
    const auto& doc = *parsed;
    CHECK_EQ(doc.version, std::int64_t{2});
    REQUIRE(doc.leading_comments.size() == 1);
    const auto rules = doc.rules();
    REQUIRE(rules.size() == 14);
    for (const auto* r : rules) {
        CHECK(r->extra.empty());
    }

    const auto& hv = *rules[1];
    CHECK_EQ(hv.name, std::string("HV"));
    REQUIRE(hv.layer.has_value());
    CHECK(hv.layer->kind == kicad::custom_rules::LayerKind::Outer);
    CHECK(hv.severity == kicad::custom_rules::Severity::Warning);
    CHECK_EQ(*hv.condition, std::string("A.NetClass == 'HV' && B.NetClass != 'HV'"));
    REQUIRE(hv.constraints.size() == 2);
    CHECK_EQ(*hv.constraints[0].min, std::string("1.5mm + 0.5mm"));
    REQUIRE(hv.constraints[0].leading_comments.size() == 1);
    CHECK_EQ(hv.constraints[0].leading_comments[0].text, std::string(" 1.5 mm creepage-driven clearance"));

    const auto& tracks = *rules[2];
    CHECK(tracks.layer == (kicad::custom_rules::LayerSelector{kicad::custom_rules::LayerKind::Named, "F.Cu"}));
    const auto* width = find(tracks, ConstraintType::TrackWidth);
    REQUIRE(width != nullptr);
    CHECK_EQ(*width->min, std::string("5mil"));
    CHECK_EQ(*width->opt, std::string("0.3mm"));
    CHECK_EQ(*width->max, std::string("0.01in"));

    // Deprecated spellings are read as the current types.
    CHECK(find(*rules[3], ConstraintType::HoleSize) != nullptr);
    CHECK(find(*rules[8], ConstraintType::PhysicalClearance) != nullptr);
    CHECK(find(*rules[8], ConstraintType::PhysicalHoleClearance) != nullptr);

    const auto& thermals = *rules[4];
    CHECK(find(thermals, ConstraintType::ZoneConnection)->zone_connection == kicad::custom_rules::ZoneConnection::ThermalReliefs);
    CHECK(find(thermals, ConstraintType::MinResolvedSpokes)->resolved_spokes == std::int64_t{2});

    CHECK(find(*rules[5], ConstraintType::Skew)->within_diff_pairs);
    // Time units, and nested lists as grouping parentheses.
    CHECK_EQ(*find(*rules[6], ConstraintType::Length)->max, std::string("250ps"));
    CHECK_EQ(*find(*rules[6], ConstraintType::Skew)->max, std::string("(2ps + 500fs) * 2"));
    CHECK((find(*rules[7], ConstraintType::Disallow)->disallow ==
           std::vector<kicad::custom_rules::ItemKind>{
               kicad::custom_rules::ItemKind::ThroughVia, kicad::custom_rules::ItemKind::BlindVia, kicad::custom_rules::ItemKind::MicroVia}));
    CHECK(rules[10]->severity == kicad::custom_rules::Severity::Exclusion);
    CHECK_EQ(*find(*rules[11], ConstraintType::Assertion)->expression, std::string("A.Net_Class == 'DDR' || A.Net_Class == null"));
    const auto* ret = find(*rules[12], ConstraintType::ReturnPath);
    CHECK_EQ(*ret->layer, std::string("In1.Cu"));
    CHECK_EQ(*ret->net, std::string("GND*"));
    CHECK_EQ(*find(*rules[13], ConstraintType::Clearance)->min, std::string("-1mm"));

    // Comments between rules stay in place; a rule using project text
    // variables is kept as written.
    std::size_t comments = 0;
    const kicad::custom_rules::UnexpandedRule* unexpanded = nullptr;
    for (const auto& item : doc.items) {
        comments += std::holds_alternative<kicad::sexpr::Node>(item) ? std::size_t{1} : std::size_t{0};
        if (const auto* u = std::get_if<kicad::custom_rules::UnexpandedRule>(&item)) {
            unexpanded = u;
        }
    }
    CHECK_EQ(comments, std::size_t{2});
    REQUIRE(unexpanded != nullptr);
    CHECK((unexpanded->variables == std::vector<std::string>{"POWER_NET", "MIN_POWER_WIDTH"}));
}

TEST_CASE("dru: write then read is lossless and stable") {
    const auto parsed = kicad::parse_custom_rules(fixture("full.kicad_dru"));
    REQUIRE_OK(parsed);
    const auto text = kicad::serialize_custom_rules(*parsed);
    REQUIRE_OK(text);
    CHECK(text->starts_with("# Hand-written"));
    CHECK(text->find("(version 2)") != std::string::npos);
    CHECK(text->find("hole_size") != std::string::npos);
    CHECK(text->find("mechanical_clearance") == std::string::npos);
    CHECK(text->find("(constraint hole ") == std::string::npos);
    CHECK(text->find("(rule \"HV\"") != std::string::npos);             // names are quoted
    CHECK(text->find("(min \"1.5mm + 0.5mm\")") != std::string::npos);  // spaced values quoted
    CHECK(text->find("(min 0.2mm)") != std::string::npos);              // atoms are not
    CHECK(text->find("(layer \"F.Cu\")") != std::string::npos);
    CHECK(text->find("(layer outer)") != std::string::npos);
    CHECK(text->find("(max \"(2ps + 500fs) * 2\")") != std::string::npos);
    CHECK(text->find("(min ${MIN_POWER_WIDTH})") != std::string::npos);  // unexpanded rules unchanged
    CHECK(text->back() == '\n');

    const auto reread = kicad::parse_custom_rules(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *parsed);
    const auto again = kicad::serialize_custom_rules(*reread);
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
}

TEST_CASE("dru: minimal documents") {
    const auto empty = kicad::parse_custom_rules("(version 2)");
    REQUIRE_OK(empty);
    CHECK(empty->items.empty());
    const auto made = kicad::serialize_custom_rules(kicad::CustomRules::make_new());
    REQUIRE_OK(made);
    CHECK_EQ(*made, std::string("(version 2)\n"));

    // Any version is retained; the vocabulary is still validated.
    const auto newer = kicad::parse_custom_rules("(version 3) (rule x (constraint clearance (min 1mm)))");
    REQUIRE_OK(newer);
    CHECK_EQ(newer->version, std::int64_t{3});
    EXPECT_ERROR("(version 3) (rule x (constraint future_thing (min 1mm)))", ErrorCode::InvalidValue, "unknown constraint type \"future_thing\"");
}

TEST_CASE("dru: lexical rules") {
    // Unknown escapes keep their backslash; \x needs a hexadecimal digit;
    // octal escapes keep their low eight bits.
    auto r = only_rule(dru("(rule \"a\\qb\\xg\\x41\\101\\n\\501\")"));
    CHECK_EQ(r.name, std::string("a\\qb\\xgAA\nA"));
    // The default S-expression reader is unchanged.
    CHECK(!kicad::sexpr::parse("(a \"\\q\")"));
    CHECK(!kicad::sexpr::parse("(a \"\\501\")"));
    CHECK(!kicad::sexpr::parse("(a (\"x\"))"));

    // `#` starts a comment only at the start of a line.
    r = only_rule(dru("(rule a#b\n   # a comment\n  (condition \"A.Net_Name == '#1'\"))"));
    CHECK_EQ(r.name, std::string("a#b"));
    CHECK_EQ(r.extra.size(), std::size_t{1});

    // Unquoted text is accepted where the grammar allows it.
    r = only_rule(dru("(rule simple (layer B.Cu) (condition A.Type=='Via') (constraint track_width (min 1mm)))"));
    CHECK_EQ(r.layer->name, std::string("B.Cu"));
    CHECK_EQ(*r.condition, std::string("A.Type=='Via'"));
    r = only_rule(dru("(rule \"\")"));
    CHECK(r.name.empty());

    EXPECT_ERROR("(version 2) (rule \"x)", ErrorCode::InvalidSyntax, "unterminated string");
    EXPECT_ERROR("(version 2) (rule \"x\ny\")", ErrorCode::InvalidSyntax, "line break");
    EXPECT_ERROR("(version 2) (rule \"a\"b)", ErrorCode::InvalidSyntax, "followed by a separator");
    EXPECT_ERROR("(version 2) (rule x", ErrorCode::InvalidSyntax, "is not closed");
    EXPECT_ERROR("(version 2) )", ErrorCode::InvalidSyntax, "unexpected");
    EXPECT_ERROR("(version 2) loose", ErrorCode::InvalidSyntax, "inside a list");
    EXPECT_ERROR("(version 2) ((rule x))", ErrorCode::InvalidValue, "a list without a keyword");
    EXPECT_ERROR(rule("((constraint clearance))"), ErrorCode::InvalidValue, "unknown rule clause");
}

TEST_CASE("dru: document structure is validated") {
    EXPECT_ERROR("", ErrorCode::MissingRequiredField, "version");
    EXPECT_ERROR("(rule x)", ErrorCode::MissingRequiredField, "(version ...) must come before the first rule");
    EXPECT_ERROR("(version 2) (version 2)", ErrorCode::InvalidValue, "more than one (version ...)");
    EXPECT_ERROR("(version 2) (rule x) (version 2)", ErrorCode::InvalidValue, "more than one");
    EXPECT_ERROR("(version two)", ErrorCode::TypeMismatch, "expected an integer");
    EXPECT_ERROR("(version 2 3)", ErrorCode::InvalidDimensions, "takes 1 value");
    EXPECT_ERROR("(version 2) (rules x)", ErrorCode::InvalidValue, "unknown top-level form (rules ...)");
    EXPECT_ERROR("(version 2) (rule)", ErrorCode::MissingRequiredField, "no name");
    EXPECT_ERROR(rule("(priority 1)"), ErrorCode::InvalidValue, "unknown rule clause (priority ...)");
    EXPECT_ERROR(rule("stray"), ErrorCode::InvalidValue, "unexpected the atom stray");
    EXPECT_ERROR(rule("(layer outer) (layer inner)"), ErrorCode::DuplicateEntry, "more than one layer");
    EXPECT_ERROR(rule("(layer F.Cu B.Cu)"), ErrorCode::InvalidDimensions, "takes one layer");
    EXPECT_ERROR(rule("(layer \"\")"), ErrorCode::InvalidValue, "empty");
    EXPECT_ERROR(rule("(severity warning) (severity error)"), ErrorCode::DuplicateEntry, "more than one severity");
    EXPECT_ERROR(rule("(severity)"), ErrorCode::InvalidDimensions, "severity");
    EXPECT_ERROR(rule("(severity fatal)"), ErrorCode::InvalidValue, "not one of: error, warning, ignore, exclusion");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm)) (constraint clearance (min 2mm))"), ErrorCode::DuplicateEntry, "already has a clearance");
    EXPECT_ERROR(rule("(constraint hole (min 1mm)) (constraint hole_size (max 2mm))"), ErrorCode::DuplicateEntry, "already has a hole_size");

    // Constraint and severity keywords cannot be quoted.
    EXPECT_ERROR(rule("(severity \"warning\")"), ErrorCode::TypeMismatch, "unquoted keyword");
    EXPECT_ERROR(rule("(constraint \"clearance\" (min 1mm))"), ErrorCode::TypeMismatch, "unquoted keyword");

    // Repeated conditions: each is validated and the last one applies.
    auto r = only_rule(rule("(condition \"A.Type == 'Via'\") (condition \"A.Type == 'Pad'\")"));
    CHECK_EQ(*r.condition, std::string("A.Type == 'Pad'"));
    EXPECT_ERROR(rule("(condition \"A.Type = 'Via'\") (condition \"A.Type == 'Pad'\")"), ErrorCode::InvalidValue, "invalid condition");
    // The last condition decides which items the rule tests.
    r =
        only_rule(rule("(condition \"B.Type == 'Via'\") (condition \"A.Type == 'Pad'\") "
                       "(constraint track_segment_length (min 1mm))"));
    CHECK_EQ(r.constraints.size(), std::size_t{1});

    // Duplicate rule names are labels, not identifiers.
    const auto twice = kicad::parse_custom_rules(dru("(rule a) (rule a)"));
    REQUIRE_OK(twice);
    CHECK_EQ(twice->rules().size(), std::size_t{2});
}

TEST_CASE("dru: constraint forms are validated") {
    EXPECT_ERROR(rule("(constraint)"), ErrorCode::MissingRequiredField, "no type");
    EXPECT_ERROR(rule("(constraint widths (min 1mm))"), ErrorCode::InvalidValue, "unknown constraint type");
    EXPECT_ERROR(rule("(constraint clearance 1mm)"), ErrorCode::InvalidValue, "expected (min ...)");
    EXPECT_ERROR(rule("(constraint clearance (minimum 1mm))"), ErrorCode::InvalidValue, "unknown value clause");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm) (min 2mm))"), ErrorCode::DuplicateEntry, "more than once");
    EXPECT_ERROR(rule("(constraint clearance (min))"), ErrorCode::MissingRequiredField, "has no value");
    EXPECT_ERROR(rule("(constraint clearance (min (+ 1mm 2mm)))"), ErrorCode::InvalidValue, "expected \")\"");
    EXPECT_ERROR(rule("(constraint clearance (min 1qq))"), ErrorCode::InvalidValue, "unknown unit \"qq\"");
    EXPECT_ERROR(rule("(constraint clearance (min 1MM))"), ErrorCode::InvalidValue, "unknown unit \"MM\"");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm +))"), ErrorCode::InvalidValue, "expected a value");
    EXPECT_ERROR(rule("(constraint clearance (min 0.2))"), ErrorCode::InvalidValue, "missing units");
    EXPECT_ERROR(rule("(constraint clearance (min (0)))"), ErrorCode::InvalidValue, "missing units");
    EXPECT_ERROR(rule("(constraint clearance (min +1))"), ErrorCode::InvalidValue, "missing units");
    EXPECT_ERROR(rule("(constraint solder_paste_rel_margin (opt 0.05))"), ErrorCode::InvalidValue, "missing units");
    EXPECT_ERROR(rule("(constraint clearance (min .5mm))"), ErrorCode::InvalidValue, "must begin with a digit");
    EXPECT_ERROR(rule("(constraint clearance (min 1e-3mm))"), ErrorCode::InvalidValue, "unknown unit \"e\"");
    EXPECT_ERROR(rule("(constraint clearance (min \"5mm % 2mm\"))"), ErrorCode::InvalidValue, "no remainder operator");
    EXPECT_ERROR(rule("(constraint clearance (min \"1mm + 1ps\"))"), ErrorCode::InvalidValue, "time units");
    EXPECT_ERROR(rule("(constraint clearance (min 10ps))"), ErrorCode::InvalidValue, "time units");
    EXPECT_ERROR(rule("(constraint via_count (max 2deg))"), ErrorCode::InvalidValue, "unitless");
    EXPECT_ERROR(rule("(constraint via_count (max 2mm))"), ErrorCode::InvalidValue, "via_count is unitless");
    EXPECT_ERROR(rule("(constraint track_angle (max 45deg))"), ErrorCode::InvalidValue, "track_angle is unitless");
    EXPECT_ERROR(rule("(constraint hole_aspect_ratio (max \"4mm / 1mm\"))"), ErrorCode::InvalidValue, "unitless");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm) (within_diff_pairs))"), ErrorCode::InvalidValue, "only skew");
    EXPECT_ERROR(rule("(constraint skew (within_diff_pairs) (within_diff_pairs))"), ErrorCode::DuplicateEntry, "more than once");
    EXPECT_ERROR(rule("(constraint skew (within_diff_pairs 1))"), ErrorCode::InvalidDimensions, "no value");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes)"), ErrorCode::InvalidDimensions, "takes one number");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes (min 2))"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes \"2\")"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes 2mm)"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(rule("(constraint zone_connection)"), ErrorCode::InvalidDimensions, "solid, thermal_reliefs");
    EXPECT_ERROR(rule("(constraint zone_connection thermal)"), ErrorCode::InvalidValue, "not one of");
    EXPECT_ERROR(rule("(constraint disallow)"), ErrorCode::InvalidDimensions, "at least one");
    EXPECT_ERROR(rule("(constraint disallow track keepout)"), ErrorCode::InvalidValue, "\"keepout\" is not one of");
    EXPECT_ERROR(rule("(constraint via_dangling yes)"), ErrorCode::InvalidDimensions, "takes no values");
    EXPECT_ERROR(rule("(constraint bridged_mask (min 1))"), ErrorCode::InvalidDimensions, "takes no values");
    EXPECT_ERROR(rule("(constraint assertion)"), ErrorCode::InvalidDimensions, "one quoted expression");
    EXPECT_ERROR(rule("(constraint assertion \"A.Type ==\")"), ErrorCode::InvalidValue, "invalid assertion");
    EXPECT_ERROR(rule("(constraint assertion \"B.Type == 'Via'\")"), ErrorCode::InvalidValue, "cannot refer to B");
    EXPECT_ERROR(rule("(constraint assertion \"AB.isCoupledDiffPair()\")"), ErrorCode::InvalidValue, "cannot refer to B or AB");
    EXPECT_ERROR(rule("(constraint return_path GND)"), ErrorCode::InvalidValue, "expected (layer ...)");
    EXPECT_ERROR(rule("(constraint return_path (layer In1.Cu) (layer In2.Cu))"), ErrorCode::DuplicateEntry, "more than once");
    EXPECT_ERROR(rule("(constraint return_path (net))"), ErrorCode::InvalidDimensions, "takes one value");
}

TEST_CASE("dru: accepted constraint variations") {
    // Every numeric type accepts min, opt and max, in any order.
    auto r = only_rule(rule("(constraint clearance (max 3mm) (opt 2mm) (min 1mm))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("3mm"));
    CHECK(!kicad::custom_rules::intended_value_clauses(ConstraintType::Clearance).max);

    // Value tokens keep their original whitespace; nested lists are grouping
    // parentheses; units may follow a space.
    r = only_rule(rule("(constraint clearance (min 1.5mm  +\t2mm) (max (1 mm + 2mil)\n * 2))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1.5mm  +\t2mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("(1 mm + 2mil)\n * 2"));
    r = only_rule(rule("(constraint clearance (min \"1mm\" + \"2mm\") (max ((1mm))))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1mm + 2mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("((1mm))"));

    // Anything but a lone unscaled number is accepted, even where it makes
    // no sense: signed or unscaled arithmetic, inferred units, other final
    // dimensions, non-numeric results and unlike units.
    for (const std::string value :
         {"-1", "\"2 * 3\"", "\"1 + 1\"", "\"1mil + 1\"", "\"2 * 3mm\"", "\"1mm * 1mm\"", "45deg", "\"'1mm'\"", "\"1mm < 2mm\"", "A.Width", "null",
          "\"1mm + 1deg\"", "\"1mm / 0\""}) {
        const auto parsed = kicad::parse_custom_rules(rule("(constraint clearance (min " + value + "))"));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "rejected " + value + ": " + parsed.error().message);
        }
    }
    // An empty assertion is accepted.
    r = only_rule(rule("(constraint assertion \"\")"));
    CHECK_EQ(*r.constraints[0].expression, std::string());

    // Time units for length-like constraints; unitless and general values.
    r =
        only_rule(rule("(constraint length (min 10mm) (max 1500fs)) (constraint stub_length (max 3ps))"
                       "(constraint via_count (max \"2 + 1\")) (constraint track_angle (min 45))"
                       "(constraint solder_paste_rel_margin (opt -0.05))"));
    CHECK_EQ(r.constraints.size(), std::size_t{5});

    // An empty numeric constraint.
    r = only_rule(rule("(constraint clearance)"));
    CHECK(!r.constraints[0].min);

    // A number of spokes is converted towards zero; negative ones are read.
    r = only_rule(rule("(constraint min_resolved_spokes 2.7)"));
    CHECK(r.constraints[0].resolved_spokes == std::int64_t{2});
    r = only_rule(rule("(constraint min_resolved_spokes -1)"));
    CHECK(r.constraints[0].resolved_spokes == std::int64_t{-1});

    // An empty return path is an incomplete rule; unknown options are skipped.
    r = only_rule(rule("(constraint return_path)"));
    CHECK(!r.constraints[0].layer);
    r = only_rule(rule("(constraint return_path (layer \"In1.Cu\") (future 1))"));
    CHECK_EQ(r.constraints[0].extra.size(), std::size_t{1});

    // Item kinds and connection styles may be quoted; duplicates are harmless.
    r = only_rule(rule("(constraint zone_connection \"solid\") (constraint disallow \"via\" track via)"));
    CHECK(r.constraints[0].zone_connection == kicad::custom_rules::ZoneConnection::Solid);
    CHECK_EQ(r.constraints[1].disallow.size(), std::size_t{3});

    // A quoted layer keyword is a layer name.
    r = only_rule(rule("(layer \"outer\")"));
    CHECK(r.layer == (kicad::custom_rules::LayerSelector{kicad::custom_rules::LayerKind::Named, "outer"}));
}

TEST_CASE("dru: conditions are validated") {
    const auto ok = [](const std::string& condition) {
        const auto result = kicad::custom_rules::check_expression(condition);
        if (!result) {
            test::fail(__FILE__, __LINE__, "rejected \"" + condition + "\": " + result.error().message);
        }
        return result.value_or(kicad::custom_rules::ExpressionInfo{});
    };
    CHECK(!ok("").refers_to_b);
    CHECK(!ok("   ").refers_to_b);
    CHECK(!ok("A.Type == 'Via' && A.Hole_Size_X > 0.3mm").refers_to_b);
    CHECK(!ok("a.type == 'via' || A.ISMICROVIA()").refers_to_b);
    CHECK(ok("A.NetClass != B.NetClass").refers_to_b);
    CHECK(ok("B.Parent.Reference == 'U1'").refers_to_b);
    CHECK(!ok("AB.isCoupledDiffPair()").refers_to_b);
    CHECK(ok("AB.isCoupledDiffPair()").refers_to_ab);
    CHECK(!ok("A.memberOf('g') && A.memberOfGroup('h')").refers_to_b);
    CHECK(!ok("A.Parent.Reference == 'U1' && A.Parent.memberOfSheet('/x')").refers_to_b);
    CHECK(!ok("L == 'F.Cu' || l.layer == 'B.Cu' || A.existsOnLayer('B.Cu')").refers_to_b);
    CHECK(!ok("!(A.Line_Width + 2 * 0.1mm >= 1mm) && -A.Value <= +0.5").refers_to_b);
    CHECK(!ok("A.Value == NULL || A == null || (1 < 2) == (3 < 4)").refers_to_b);
    CHECK(!ok("A.getField('MPN') == 'x' && A.fromTo('U1-1', 'U2-1') && A.hasNetChain()").refers_to_b);
    CHECK(!ok("A.Length > 100ps && A.Angle == 45deg && A.Delay < 2000fs").refers_to_b);
    CHECK(!ok("A.insideCourtyard('U1')").refers_to_b);
    CHECK(!ok("A.insideCourtyard('U1')").warnings.empty());  // deprecated spelling
    // Arguments are not checked statically; unlike units are compared.
    CHECK(!ok("A.isPlated('x') || A.fromTo('U1-1') || A.memberOfGroup() || A.existsOnLayer(1)").warnings.empty());
    CHECK_EQ(ok("A.isPlated('x') || A.fromTo('U1-1') || A.memberOfGroup() || A.existsOnLayer(1)").warnings.size(), std::size_t{4});
    CHECK_EQ(ok("A.Width > 1mm + 1ps || 1mm < 1deg").warnings.size(), std::size_t{2});
    CHECK(ok("A.existsOnLayer('F.Cu') && A.fromTo('U1-1', 'U2-1')").warnings.empty());
    // ${Class:name} selectors belong in quoted footprint-selector arguments.
    CHECK(!ok("A.memberOfFootprint('${Class:Power}')").has_text_variables);
    CHECK(ok("A.memberOfFootprint('${Class:Power}') || A.intersectsCourtyard('${Class:IO}')").warnings.empty());
    CHECK_EQ(ok("A.insideFrontCourtyard('${Class:IO}')").warnings.size(), std::size_t{1});  // deprecated only
    // Elsewhere it is ordinary literal text, and valid.
    CHECK(ok("A.Reference == '${Class:Power}' || A.getField('${Class:X}') == 'y'").warnings.empty());
    CHECK(!ok("A.Reference == '${Class:Power}'").has_text_variables);
    CHECK(ok("A.Net_Name == '${NET}'").has_text_variables);

    const auto bad = [](const std::string& condition, const std::string& fragment) {
        const auto result = kicad::custom_rules::check_expression(condition);
        if (result) {
            test::fail(__FILE__, __LINE__, "accepted \"" + condition + "\"");
        } else if (result.error().message.find(fragment) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "\"" + condition + "\": " + result.error().message);
        }
    };
    bad("A.Net_Name = 'x'", "did you mean \"==\"");
    bad("A.Type == 'Via' & B.Type", "did you mean \"&&\"");
    bad("A.Net_Name == \"x\"", "single quotes");
    bad("A.Net_Name == 'x", "unterminated string");
    bad("A.Net_Name == 'it\\'s'", "unterminated string");
    bad("A.Type ==", "expected a value");
    bad("A.Type == 'Via')", "unexpected \")\"");
    bad("(A.Type == 'Via'", "expected \")\"");
    bad("1 < 2 < 3", "cannot be chained");
    bad("A.Width == 1 == 1", "cannot be chained");
    bad("3 % 2 == 1", "no remainder operator");
    bad("A.Width > .5mm", "must begin with a digit");
    bad("A.Width > 1e-3", "unknown unit \"e\"");
    bad("true", "unknown name \"true\"");
    bad("C.Type == 'Via'", "unknown name \"C\"");
    bad("A.isFancy()", "unknown function \"isFancy\"");
    bad("A.Parent.Parent.Reference", "may appear once");
    bad("AB.Parent.Reference == 'x'", "only A.Parent and B.Parent");
    bad("A.Net.Name == 'x'", "only navigation member");
    bad("L.Name == 'x'", "L or L.Layer");
    bad("A.Width > 1furlong", "unknown unit");
    bad("A.Width > ${MIN_WIDTH}", "unexpected \"$\" (an unexpanded text variable?)");
    bad("A.ComponentClass == ${Class:Power}", "belongs inside a quoted argument");
    bad("A.Width > ${W", "unexpected \"$\"");
    bad("A.inDiffPair('x',)", "expected a value");

    // In a rule: B and AB are refused with single-item tests.
    EXPECT_ERROR(rule("(condition \"A.Type ==== 'x'\")"), ErrorCode::InvalidValue, "invalid condition");
    EXPECT_ERROR(rule("(condition \"A.NetClass != B.NetClass\") (constraint via_diameter (min 1mm))"), ErrorCode::InvalidValue,
                 "refers to B, but the via_diameter constraint tests a single item");
    EXPECT_ERROR(rule("(condition \"AB.isCoupledDiffPair()\") (constraint hole_size (min 1mm))"), ErrorCode::InvalidValue, "refers to AB, but the hole_size");
    EXPECT_ERROR(rule("(condition \"B.Type == 'Via'\") (constraint length (max 1mm))"), ErrorCode::InvalidValue, "refers to B, but the length");
    EXPECT_ERROR(rule("(condition \"B.Type == 'Via'\") (constraint disallow via)"), ErrorCode::InvalidValue, "disallow");
    // length, net_chain_length and skew allow AB; pair-capable types allow both.
    auto r =
        only_rule(rule("(condition \"AB.isCoupledDiffPair()\") (constraint length (max 1mm)) "
                       "(constraint net_chain_length (max 1mm)) (constraint skew (max 1mm))"));
    CHECK_EQ(r.constraints.size(), std::size_t{3});
    r =
        only_rule(rule("(condition \"A.NetClass != B.NetClass\") (constraint clearance (min 1mm)) "
                       "(constraint track_width (min 1mm)) (constraint zone_connection solid)"));
    CHECK_EQ(r.constraints.size(), std::size_t{3});
    CHECK(kicad::custom_rules::arity(ConstraintType::TrackWidth) == kicad::custom_rules::Arity::Pair);
    CHECK(kicad::custom_rules::arity(ConstraintType::Skew) == kicad::custom_rules::Arity::SingleItemAllowingAB);
    CHECK(kicad::custom_rules::arity(ConstraintType::StubLength) == kicad::custom_rules::Arity::SingleItem);
}

TEST_CASE("dru: text variables") {
    const std::string text =
        dru("# ${NOT_EXPANDED} in a comment\n"
            "(rule \"${NAME}\" (condition \"A.Net_Name == '${NET}' && "
            "A.memberOfFootprint('${Class:Power}')\") (constraint clearance (min ${CLR})))");
    // Without the variables, the rule is kept as written and not validated.
    auto parsed = kicad::parse_custom_rules(text);
    REQUIRE_OK(parsed);
    REQUIRE(parsed->items.size() == 2);
    const auto* kept = std::get_if<kicad::custom_rules::UnexpandedRule>(&parsed->items[1]);
    REQUIRE(kept != nullptr);
    CHECK((kept->variables == std::vector<std::string>{"NAME", "NET", "CLR"}));
    const auto written = kicad::serialize_custom_rules(*parsed);
    REQUIRE_OK(written);
    CHECK(written->find("(min ${CLR})") != std::string::npos);
    // Even an invalid rule is not rejected while it depends on variables.
    REQUIRE_OK(kicad::parse_custom_rules(rule("(condition \"${COND}\") (bogus)")));

    // With them, the rule is expanded before parsing and then validated.
    const kicad::ReadOptions options{.text_variables = std::map<std::string, std::string>{{"NAME", "Power"}, {"NET", "/VCC"}, {"CLR", "0.3mm"}}};
    auto expanded = kicad::parse_custom_rules(text, options);
    REQUIRE_OK(expanded);
    const auto rules = expanded->value.rules();
    REQUIRE(rules.size() == 1);
    CHECK_EQ(rules[0]->name, std::string("Power"));
    CHECK_EQ(*rules[0]->condition, std::string("A.Net_Name == '/VCC' && A.memberOfFootprint('${Class:Power}')"));
    CHECK_EQ(*rules[0]->constraints[0].min, std::string("0.3mm"));
    CHECK_EQ(expanded->value.items.size(), std::size_t{2});

    // An unresolved variable is an error (a diagnostic when lenient).
    const kicad::ReadOptions partial{.text_variables = std::map<std::string, std::string>{{"NAME", "x"}}};
    const auto failed = kicad::parse_custom_rules(text, partial);
    REQUIRE(!failed);
    CHECK(failed.error().message.find("unresolved text variable ${NET}") != std::string::npos);
    auto lenient_options = partial;
    lenient_options.validation = kicad::Validation::Lenient;
    const auto lenient = kicad::parse_custom_rules(text, lenient_options);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), std::size_t{2});
    CHECK(std::holds_alternative<kicad::custom_rules::UnexpandedRule>(lenient->value.items[1]));
}

TEST_CASE("dru: text variables are expanded once, on every line") {
    const kicad::ReadOptions options{.text_variables = std::map<std::string, std::string>{{"PROJECTNAME", "demo"}, {"W", "${W}"}, {"w", "0.1mm"}}};
    const auto parsed = kicad::parse_custom_rules(
        "# rules for ${PROJECTNAME}, ${UNKNOWN} is harmless here\n"
        "(version 2)\n(rule \"${PROJECTNAME}\" "
        "(constraint track_width (min ${w})))",
        options);
    REQUIRE_OK(parsed);
    REQUIRE(parsed->value.leading_comments.size() == 1);
    CHECK_EQ(parsed->value.leading_comments[0].text, std::string(" rules for demo, ${UNKNOWN} is harmless here"));
    CHECK_EQ(parsed->value.rules()[0]->name, std::string("demo"));
    CHECK_EQ(*parsed->value.rules()[0]->constraints[0].min, std::string("0.1mm"));
    // Names are case-sensitive and results are not expanded again, so this
    // value stays an (unexpanded) variable reference.
    const auto again = kicad::parse_custom_rules(rule("(constraint track_width (min ${W}))"), options);
    REQUIRE_OK(again);
    CHECK(std::holds_alternative<kicad::custom_rules::UnexpandedRule>(again->value.items[0]));
}

TEST_CASE("dru: semantic diagnostics") {
    const auto parsed = kicad::parse_custom_rules(
        fixture("full.kicad_dru") +
        "(rule notes (condition \"A.memberOf('g') && A.isPlated(1) && A.existsOnLayer(null)\") (constraint clearance (min 1mm) (max 45deg))"
        " (constraint assertion \"\"))");
    REQUIRE_OK(parsed);
    const auto notes = kicad::diagnose_custom_rules(*parsed);
    const auto has = [&](const std::string& path, const std::string& fragment) {
        for (const auto& n : notes) {
            if (n.message.starts_with(path) && n.message.find(fragment) != std::string::npos) {
                return true;
            }
        }
        test::fail(__FILE__, __LINE__, "no note " + path + " ... " + fragment);
        return false;
    };
    has("rule[14]: ", "not validated: the rule uses text variables ${POWER_NET}, ${MIN_POWER_WIDTH}");
    has("rule[13]/condition: ", "memberOf() is a deprecated spelling of memberOfGroup()");
    has("rule[15]/condition: ", "isPlated() takes 0 argument(s), found 1");
    has("rule[15]/condition: ", "memberOf() is a deprecated spelling");
    has("rule[15]/constraint[0] clearance/max: ", "(max ...) is not used by clearance");
    has("rule[15]/constraint[0] clearance/max: ", "the value is an angle, but clearance is a length");
    has("rule[15]/constraint[1] assertion: ", "the assertion is empty");
    has("rule[15]/condition: ", "existsOnLayer() expects a name, found null");
    has("rule[7]/condition: ", "insideCourtyard() is a deprecated spelling of intersectsCourtyard()");
    CHECK_EQ(notes.size(), std::size_t{9});
}

TEST_CASE("dru: value expressions are analysed with units") {
    const auto value = [](const std::string& text) {
        const auto v = kicad::custom_rules::analyze_value(text);
        if (!v) {
            test::fail(__FILE__, __LINE__, "rejected " + text + ": " + v.error().message);
            return kicad::custom_rules::ValueInfo{};
        }
        return *v;
    };
    const auto near = [](std::optional<double> a, double b) {
        return a && std::abs(*a - b) < 1e-12;
    };
    using D = kicad::custom_rules::Dimension;
    CHECK(near(value("5mil").value, 0.127));
    CHECK(value("5mil").dimension == D::Length);
    CHECK(near(value("1in").value, 25.4));
    CHECK(near(value("-1").value, -1.0));
    CHECK(!value("-1").lone_number);
    CHECK(value("1.5").lone_number);
    CHECK(value("(1)").lone_number);
    CHECK(value("+1").lone_number);
    CHECK(value("(+(2.5))").lone_number);
    CHECK(!value("-(1)").lone_number);
    CHECK(value("-1").dimension == D::None);
    CHECK(near(value("1.5mm + 2mm").value, 3.5));
    CHECK(!value("1.5mm + 2mm").lone_number);
    CHECK(near(value("2 * 3mm").value, 6.0));
    CHECK(value("6mm / 2mm").dimension == D::None);
    CHECK(near(value("(1mm + 1mil) * 2").value, 2.0508));
    CHECK(near(value("1 mm").value, 1.0));
    CHECK(near(value("1.").value, 1.0));
    CHECK(near(value("2ps + 500fs").value, 2.5));
    CHECK(value("250fs").dimension == D::Time);
    CHECK(value("45deg").dimension == D::Angle);
    // A bare number added to a quantity takes an inferred unit: the
    // dimension is known, the value is not.
    const auto inferred = value("1mil + 1");
    CHECK(inferred.infers_units);
    CHECK(inferred.dimension == D::Length);
    CHECK(!inferred.value);
    // Non-numeric results, compound and mixed dimensions are accepted.
    CHECK(!value("'text'").numeric);
    CHECK(!value("1mm < 2mm").numeric);
    CHECK(value("'${CLEARANCE}'").has_text_variables);
    CHECK(!kicad::custom_rules::analyze_value("${CLEARANCE} + 1mm"));
    const auto compound = value("1mm * 1ps");
    CHECK(compound.numeric);
    CHECK(!compound.dimension);
    CHECK(!compound.warnings.empty());
    const auto mixed = value("1mm + 1deg");
    CHECK(mixed.mixes_dimensions);
    CHECK(!mixed.dimension);
    CHECK(!value("1mm / 0").value);
    CHECK(!kicad::custom_rules::analyze_value(""));
    CHECK(!kicad::custom_rules::analyze_value("1mm 2mm"));
    CHECK(!kicad::custom_rules::analyze_value("1e3"));

    CHECK(kicad::custom_rules::check_value(ConstraintType::Skew, "10ps"));
    CHECK(!kicad::custom_rules::check_value(ConstraintType::Clearance, "10ps"));
    CHECK(!kicad::custom_rules::check_value(ConstraintType::Clearance, "0"));
    CHECK(kicad::custom_rules::check_value(ConstraintType::Clearance, "-0"));
    CHECK(kicad::custom_rules::check_value(ConstraintType::Clearance, "0mm"));
    CHECK(kicad::custom_rules::check_value(ConstraintType::Clearance, "45deg"));
    CHECK(kicad::custom_rules::check_value(ConstraintType::ViaCount, "3"));
    CHECK(!kicad::custom_rules::check_value(ConstraintType::ViaCount, "3mm / 1mm"));

    // What a strict semantic validator may report about accepted values.
    const auto notes = [](ConstraintType type, const std::string& text) {
        const auto info = kicad::custom_rules::analyze_value(text);
        return info ? kicad::custom_rules::value_diagnostics(type, *info) : std::vector<std::string>{"error"};
    };
    CHECK(notes(ConstraintType::Clearance, "0.2mm").empty());
    CHECK(notes(ConstraintType::Skew, "10ps").empty());
    CHECK(!notes(ConstraintType::Clearance, "-1").empty());
    CHECK(!notes(ConstraintType::Clearance, "1mil + 1").empty());
    CHECK(!notes(ConstraintType::Clearance, "45deg").empty());
    CHECK(!notes(ConstraintType::Clearance, "A.Width").empty());
    CHECK(!notes(ConstraintType::Clearance, "1mm * 1mm").empty());
    CHECK(notes(ConstraintType::ViaCount, "2 + 1").empty());
}

// --- lenient reading -----------------------------------------------------------

TEST_CASE("dru: lenient reading keeps what it cannot interpret") {
    const std::string text =
        dru("(future_setting 1)\n"
            "(rule good (constraint clearance (min 1mm)) (priority 3)\n"
            "  (constraint track_width (min 1mm) (min 2mm)))\n"
            "(rule bad_condition (condition \"A.Type = 'Via'\") (constraint clearance (min 1mm)))\n"
            "(rule pair (condition \"B.Type == 'Pad'\") (constraint via_diameter (min 1mm))"
            " (constraint clearance (min 1mm)))");
    CHECK(!kicad::parse_custom_rules(text));
    const auto lenient = kicad::parse_custom_rules(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), std::size_t{5});
    const auto& doc = lenient->value;
    REQUIRE(doc.items.size() == 4);
    CHECK(std::holds_alternative<kicad::sexpr::Node>(doc.items[0]));
    const auto& good = std::get<kicad::custom_rules::Rule>(doc.items[1]);
    CHECK_EQ(good.constraints.size(), std::size_t{1});
    CHECK_EQ(good.extra.size(), std::size_t{2});
    // A rule whose condition is invalid is not applied unconditionally: it
    // is kept as it is.
    CHECK(std::holds_alternative<kicad::sexpr::Node>(doc.items[2]));
    // A unary constraint under a condition naming B is set aside.
    const auto& pair = std::get<kicad::custom_rules::Rule>(doc.items[3]);
    REQUIRE(pair.constraints.size() == 1);
    CHECK(pair.constraints[0].type == ConstraintType::Clearance);
    CHECK_EQ(pair.extra.size(), std::size_t{1});

    // Kept material is written back by lenient writing and refused by strict.
    CHECK(!kicad::serialize_custom_rules(doc));
    const auto written = kicad::serialize_custom_rules(doc, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(written);
    CHECK(written->find("(future_setting 1)") != std::string::npos);
    CHECK(written->find("(priority 3)") != std::string::npos);
    CHECK(written->find("A.Type = 'Via'") != std::string::npos);
    CHECK(!kicad::validate_custom_rules(doc).empty());

    const auto missing_version = kicad::parse_custom_rules("(rule x)", kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(missing_version);
    CHECK_EQ(missing_version->diagnostics.size(), std::size_t{1});
    CHECK_EQ(missing_version->value.rules().size(), std::size_t{1});
}

// --- writing -------------------------------------------------------------------

TEST_CASE("dru: writer policy") {
    kicad::CustomRules doc = kicad::CustomRules::make_new();
    kicad::custom_rules::Rule r;
    r.name = "needs \"quotes\"";
    r.condition = "  ";
    kicad::custom_rules::Constraint width;
    width.type = ConstraintType::TrackWidth;
    width.min = "0.2mm";
    width.max = "(0.2mm + 1mil) * 2";
    r.constraints.push_back(width);
    doc.items.emplace_back(r);
    auto text = kicad::serialize_custom_rules(doc);
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("(version 2)\n"
                                "(rule \"needs \\\"quotes\\\"\"\n"
                                "  (constraint track_width\n"
                                "    (min 0.2mm)\n"
                                "    (max \"(0.2mm + 1mil) * 2\")\n"
                                "  )\n"
                                ")\n"));
    CHECK(kicad::validate_custom_rules(doc).empty());

    // Writer-policy violations: refused strictly, listed by validation.
    kicad::CustomRules bad = kicad::CustomRules::make_new();
    kicad::custom_rules::Rule br;
    br.name = "bad";
    kicad::custom_rules::Constraint spokes;
    spokes.type = ConstraintType::MinResolvedSpokes;
    spokes.resolved_spokes = -2;
    spokes.min = "1mm";  // not used by this type
    kicad::custom_rules::Constraint path;
    path.type = ConstraintType::ReturnPath;
    br.constraints = {spokes, path};
    bad.items.emplace_back(br);
    const auto refused = kicad::serialize_custom_rules(bad);
    REQUIRE(!refused);
    CHECK(refused.error().message.find("min, opt and max cannot be used") != std::string::npos);
    const auto problems = kicad::validate_custom_rules(bad);
    CHECK_EQ(problems.size(), std::size_t{3});

    // A value relying on an inferred unit is read but not written strictly.
    const auto inferred = kicad::parse_custom_rules(rule("(constraint clearance (min \"1mm + 1\"))"));
    REQUIRE_OK(inferred);
    const auto not_written = kicad::serialize_custom_rules(*inferred);
    REQUIRE(!not_written);
    CHECK(not_written.error().message.find("give every dimensional operand an explicit unit") != std::string::npos);
    // Nor the negative-literal loophole, for any general-evaluator type.
    for (const std::string body :
         {"(constraint clearance (min -1))", "(constraint solder_paste_rel_margin (opt -0.05))", "(constraint solder_paste_rel_margin (opt \"2 * 0.05\"))"}) {
        const auto unscaled = kicad::parse_custom_rules(rule(body));
        REQUIRE_OK(unscaled);
        const auto strict = kicad::serialize_custom_rules(*unscaled);
        REQUIRE(!strict);
        CHECK(strict.error().message.find(body.find("rel_margin") != std::string::npos ? "cannot be written portably" : "explicit unit") != std::string::npos);
        // Lenient writing keeps the constraint exactly as it was.
        const auto kept = kicad::serialize_custom_rules(*unscaled, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE_OK(kept);
        const auto reread = kicad::parse_custom_rules(*kept);
        REQUIRE_OK(reread);
        CHECK(*reread == *unscaled);
        CHECK(kicad::serialize_custom_rules(*unscaled, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
        CHECK(!kicad::diagnose_custom_rules(*unscaled).empty());
    }
    // Unitless types take plain numbers.
    REQUIRE_OK(kicad::serialize_custom_rules(only_rules_document(rule("(constraint via_count (max 3))"))));
    CHECK(kicad::serialize_custom_rules(bad, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));

    // Invalid expressions in the model are refused strictly.
    kicad::CustomRules expr = kicad::CustomRules::make_new();
    kicad::custom_rules::Rule er;
    er.name = "e";
    er.condition = "A.Type = 'x'";
    expr.items.emplace_back(er);
    CHECK(!kicad::serialize_custom_rules(expr));

    // Versions newer than the supported one are not silently discarded.
    kicad::CustomRules newer = kicad::CustomRules::make_new();
    newer.version = 3;
    const auto downgrade = kicad::serialize_custom_rules(newer);
    REQUIRE(!downgrade);
    CHECK(downgrade.error().code == ErrorCode::UnsupportedVersion);
    text = kicad::serialize_custom_rules(newer, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("(version 2)\n"));
}

TEST_CASE("dru: vocabulary") {
    CHECK_EQ(kicad::custom_rules::to_string(ConstraintType::PhysicalHoleClearance), std::string_view("physical_hole_clearance"));
    CHECK(kicad::custom_rules::constraint_type("mechanical_clearance") == ConstraintType::PhysicalClearance);
    CHECK(kicad::custom_rules::constraint_type("hole") == ConstraintType::HoleSize);
    CHECK(!kicad::custom_rules::constraint_type("nonsense"));
    CHECK(kicad::custom_rules::is_numeric(ConstraintType::Skew));
    CHECK(!kicad::custom_rules::is_numeric(ConstraintType::ReturnPath));
    CHECK(kicad::custom_rules::quantity_kind(ConstraintType::TrackAngle) == kicad::custom_rules::QuantityKind::Unitless);
    CHECK(kicad::custom_rules::quantity_kind(ConstraintType::Skew) == kicad::custom_rules::QuantityKind::LengthOrTime);
    CHECK(kicad::custom_rules::quantity_kind(ConstraintType::SolderPasteRelMargin) == kicad::custom_rules::QuantityKind::General);
    CHECK((kicad::custom_rules::intended_value_clauses(ConstraintType::HoleSize) == kicad::custom_rules::ValueClauses{true, true, true}));
    CHECK_EQ(kicad::custom_rules::to_string(kicad::custom_rules::ItemKind::MicroVia), std::string_view("micro_via"));
    CHECK_EQ(kicad::custom_rules::to_string(kicad::custom_rules::Severity::Exclusion), std::string_view("exclusion"));
}

// --- files ---------------------------------------------------------------------

TEST_CASE("dru: files") {
    TempDir dir;
    const auto source = kicad::read_custom_rules(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_dru");
    REQUIRE_OK(source);
    const fs::path target = dir.path() / "board.kicad_dru";
    REQUIRE_OK(kicad::write_custom_rules(target, *source));
    CHECK(std::distance(fs::directory_iterator(dir.path()), fs::directory_iterator()) == 1);  // no temporary left
    const auto reread = kicad::read_custom_rules(target);
    REQUIRE_OK(reread);
    CHECK(*reread == *source);

    const auto wrong = kicad::read_custom_rules(dir.path() / "board.kicad_pcb");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = dir.path() / "newer.kicad_dru";
    std::ofstream(newer) << "(version 7)\n";
    const auto refused = kicad::write_custom_rules(newer, *source);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(kicad::write_custom_rules(newer, *source, kicad::WriteOptions{.allow_version_downgrade = true}));

    // Errors name the file and the location.
    const fs::path broken = dir.path() / "broken.kicad_dru";
    std::ofstream(broken) << "(version 2)\n(rule x\n  (constraint clearance (min 1qq)))\n";
    const auto failed = kicad::read_custom_rules(broken);
    REQUIRE(!failed);
    CHECK(failed.error().message.find("broken.kicad_dru") != std::string::npos);
    CHECK(failed.error().message.find("rule[0]/constraint[0] clearance/min (line 3, column 25)") != std::string::npos);
}
