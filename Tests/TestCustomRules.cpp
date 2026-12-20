/// @file
/// Reading, writing and validating .kicad_dru custom design rules.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/CustomRules/Expressions.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::customRules::ConstraintType;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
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

    void expectError(const std::string& text, ErrorCode code, const std::string& fragment, int line) {
        const auto result = qicad::CustomRules::parse(text);
        if (result) {
            test::fail(__FILE__, line, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, line,
                "unexpected error " + std::string(qicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

#define EXPECT_ERROR(text, code, fragment) expectError(text, code, fragment, __LINE__)

    /// The only rule of a strictly parsed document.
    qicad::customRules::RuleItem onlyRule(const std::string& text) {
        const auto parsed = qicad::CustomRules::parse(text);
        REQUIRE_OK(parsed);
        const auto rules = parsed->rules();
        REQUIRE(rules.size() == 1);
        return *rules.front();
    }

    const qicad::customRules::Constraint* find(const qicad::customRules::RuleItem& r, ConstraintType type) {
        for (const auto& c : r.constraints) {
            if (c.type == type) {
                return &c;
            }
        }
        return nullptr;
    }

    qicad::CustomRules onlyRulesDocument(const std::string& text) {
        auto parsed = qicad::CustomRules::parse(text);
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    /// A fresh, empty directory removed when the test ends.
    class TempDirectory {
    public:
        TempDirectory() : _path(fs::temp_directory_path() / ("qicad_dru_test_" + std::to_string(counter()++))) {
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _path;
    };

}  // namespace

// --- reading -------------------------------------------------------------------

TEST_CASE("dru: fixture is read with every clause typed") {
    const auto parsed = qicad::CustomRules::parse(fixture("full.kicad_dru"));
    REQUIRE_OK(parsed);
    const auto& doc = *parsed;
    CHECK_EQ(doc.version(), std::int64_t{2});
    REQUIRE(doc.leadingComments().size() == 1);
    const auto rules = doc.rules();
    REQUIRE(rules.size() == 14);
    for (const auto* r : rules) {
        CHECK(r->extra.empty());
    }

    const auto& hv = *rules[1];
    CHECK_EQ(hv.name, std::string("HV"));
    REQUIRE(hv.layer.has_value());
    CHECK(hv.layer->kind == qicad::customRules::LayerKind::Outer);
    CHECK(hv.severity == qicad::customRules::Severity::Warning);
    CHECK_EQ(*hv.condition, std::string("A.NetClass == 'HV' && B.NetClass != 'HV'"));
    REQUIRE(hv.constraints.size() == 2);
    CHECK_EQ(*hv.constraints[0].min, std::string("1.5mm + 0.5mm"));
    REQUIRE(hv.constraints[0].leadingComments.size() == 1);
    CHECK_EQ(hv.constraints[0].leadingComments[0].text, std::string(" 1.5 mm creepage-driven clearance"));

    const auto& tracks = *rules[2];
    CHECK(tracks.layer == (qicad::customRules::LayerSelector{qicad::customRules::LayerKind::Named, "F.Cu"}));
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
    CHECK(find(thermals, ConstraintType::ZoneConnection)->zoneConnection == qicad::customRules::ZoneConnection::ThermalReliefs);
    CHECK(find(thermals, ConstraintType::MinResolvedSpokes)->resolvedSpokes == std::int64_t{2});

    CHECK(find(*rules[5], ConstraintType::Skew)->withinDifferentialPairs);
    // Time units, and nested lists as grouping parentheses.
    CHECK_EQ(*find(*rules[6], ConstraintType::Length)->max, std::string("250ps"));
    CHECK_EQ(*find(*rules[6], ConstraintType::Skew)->max, std::string("(2ps + 500fs) * 2"));
    CHECK((find(*rules[7], ConstraintType::Disallow)->disallow ==
           std::vector<qicad::customRules::ItemKind>{
               qicad::customRules::ItemKind::ThroughVia, qicad::customRules::ItemKind::BlindVia, qicad::customRules::ItemKind::MicroVia}));
    CHECK(rules[10]->severity == qicad::customRules::Severity::Exclusion);
    CHECK_EQ(*find(*rules[11], ConstraintType::Assertion)->expression, std::string("A.Net_Class == 'DDR' || A.Net_Class == null"));
    const auto* ret = find(*rules[12], ConstraintType::ReturnPath);
    CHECK_EQ(*ret->layer, std::string("In1.Cu"));
    CHECK_EQ(*ret->net, std::string("GND*"));
    CHECK_EQ(*find(*rules[13], ConstraintType::Clearance)->min, std::string("-1mm"));

    // Comments between rules stay in place; a rule using project text
    // variables is kept as written.
    std::size_t comments = 0;
    const qicad::customRules::UnexpandedRuleItem* unexpanded = nullptr;
    for (const auto& item : doc.items()) {
        comments += qicad::holdsAlternative<qicad::Comment>(item) ? std::size_t{1} : std::size_t{0};
        if (const auto* u = qicad::getIf<qicad::customRules::UnexpandedRuleItem>(&item)) {
            unexpanded = u;
        }
    }
    CHECK_EQ(comments, std::size_t{1});
    // A comment after the last rule is the file's trailing comment.
    REQUIRE(doc.trailingComments().size() == 1U);
    CHECK_EQ(doc.trailingComments()[0].text, std::string(" end of file"));
    REQUIRE(unexpanded != nullptr);
    CHECK((unexpanded->variables == std::vector<std::string>{"POWER_NET", "MIN_POWER_WIDTH"}));
}

TEST_CASE("dru: leading and trailing comments") {
    const auto doc = qicad::CustomRules::parse(
        "# before\n(version 1)\n(rule a (constraint clearance (min 1mm)))\n# between\n"
        "(rule b (constraint clearance (min 2mm)))\n# after\n# the end\n");
    REQUIRE_OK(doc);
    REQUIRE(doc->leadingComments().size() == 1U);
    CHECK_EQ(doc->leadingComments()[0].text, std::string(" before"));
    CHECK_EQ(doc->items().size(), std::size_t{3});  // a, the comment between, b
    CHECK(qicad::holdsAlternative<qicad::Comment>(doc->items()[1]));
    REQUIRE(doc->trailingComments().size() == 2U);
    CHECK_EQ(doc->trailingComments()[1].text, std::string(" the end"));

    const auto text = doc->serialize();
    REQUIRE_OK(text);
    CHECK(text->starts_with("# before\n(version 2)"));
    CHECK(text->ends_with("# after\n# the end\n"));
    qicad::CustomRules expected{*doc};
    REQUIRE_OK(expected.transaction("Edit", [&](auto& m) { m.setVersion(qicad::customRules::versions::current); }));  // always written as current
    CHECK((qicad::CustomRules::parse(*text).value() == expected));

    // With no rules, comments after the version are trailing too.
    const auto empty = qicad::CustomRules::parse("(version 1)\n# nothing yet\n");
    REQUIRE_OK(empty);
    CHECK(empty->items().empty());
    CHECK_EQ(empty->trailingComments().size(), std::size_t{1});
}

TEST_CASE("dru: write then read is lossless and stable") {
    const auto parsed = qicad::CustomRules::parse(fixture("full.kicad_dru"));
    REQUIRE_OK(parsed);
    const auto text = parsed->serialize();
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

    const auto reread = qicad::CustomRules::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *parsed);
    const auto again = reread->serialize();
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
}

TEST_CASE("dru: minimal documents") {
    const auto empty = qicad::CustomRules::parse("(version 2)");
    REQUIRE_OK(empty);
    CHECK(empty->items().empty());
    const auto made = qicad::CustomRules().serialize();
    REQUIRE_OK(made);
    CHECK_EQ(*made, std::string("(version 2)\n"));

    // Any version is retained; the vocabulary is still validated.
    const auto newer = qicad::CustomRules::parse("(version 3) (rule x (constraint clearance (min 1mm)))");
    REQUIRE_OK(newer);
    CHECK_EQ(newer->version(), std::int64_t{3});
    EXPECT_ERROR("(version 3) (rule x (constraint future_thing (min 1mm)))", ErrorCode::InvalidValue, "unknown constraint type \"future_thing\"");
}

TEST_CASE("dru: lexical rules") {
    // Unknown escapes keep their backslash; \x needs a hexadecimal digit;
    // octal escapes keep their low eight bits.
    auto r = onlyRule(dru("(rule \"a\\qb\\xg\\x41\\101\\n\\501\")"));
    CHECK_EQ(r.name, std::string("a\\qb\\xgAA\nA"));

    // `#` starts a comment only at the start of a line.
    r = onlyRule(dru("(rule a#b\n   # a comment\n  (condition \"A.Net_Name == '#1'\"))"));
    CHECK_EQ(r.name, std::string("a#b"));
    CHECK_EQ(r.extra.size(), std::size_t{1});

    // Unquoted text is accepted where the grammar allows it.
    r = onlyRule(dru("(rule simple (layer B.Cu) (condition A.Type=='Via') (constraint track_width (min 1mm)))"));
    CHECK_EQ(r.layer->name, std::string("B.Cu"));
    CHECK_EQ(*r.condition, std::string("A.Type=='Via'"));
    r = onlyRule(dru("(rule \"\")"));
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
    auto r = onlyRule(rule("(condition \"A.Type == 'Via'\") (condition \"A.Type == 'Pad'\")"));
    CHECK_EQ(*r.condition, std::string("A.Type == 'Pad'"));
    EXPECT_ERROR(rule("(condition \"A.Type = 'Via'\") (condition \"A.Type == 'Pad'\")"), ErrorCode::InvalidValue, "invalid condition");
    // The last condition decides which items the rule tests.
    r =
        onlyRule(rule("(condition \"B.Type == 'Via'\") (condition \"A.Type == 'Pad'\") "
                      "(constraint track_segment_length (min 1mm))"));
    CHECK_EQ(r.constraints.size(), std::size_t{1});

    // Duplicate rule names are labels, not identifiers.
    const auto twice = qicad::CustomRules::parse(dru("(rule a) (rule a)"));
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
    EXPECT_ERROR(rule("(constraint track_angle (max 45mm))"), ErrorCode::InvalidValue, "track_angle");
    EXPECT_ERROR(rule("(constraint track_angle (max 45ps))"), ErrorCode::InvalidValue, "track_angle");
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
    auto r = onlyRule(rule("(constraint clearance (max 3mm) (opt 2mm) (min 1mm))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("3mm"));
    CHECK(!qicad::customRules::intendedValueClauses(ConstraintType::Clearance).max);

    // Value tokens keep their original whitespace; nested lists are grouping
    // parentheses; units may follow a space.
    r = onlyRule(rule("(constraint clearance (min 1.5mm  +\t2mm) (max (1 mm + 2mil)\n * 2))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1.5mm  +\t2mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("(1 mm + 2mil)\n * 2"));
    r = onlyRule(rule("(constraint clearance (min \"1mm\" + \"2mm\") (max ((1mm))))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1mm + 2mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("((1mm))"));

    // Anything but a lone unscaled number is accepted, even where it makes
    // no sense: signed or unscaled arithmetic, inferred units, other final
    // dimensions, non-numeric results and unlike units.
    for (const std::string value :
         {"-1", "\"2 * 3\"", "\"1 + 1\"", "\"1mil + 1\"", "\"2 * 3mm\"", "\"1mm * 1mm\"", "45deg", "\"'1mm'\"", "\"1mm < 2mm\"", "A.Width", "null",
          "\"1mm + 1deg\"", "\"1mm / 0\""}) {
        const auto parsed = qicad::CustomRules::parse(rule("(constraint clearance (min " + value + "))"));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "rejected " + value + ": " + parsed.error().message);
        }
    }
    // An empty assertion is accepted.
    r = onlyRule(rule("(constraint assertion \"\")"));
    CHECK_EQ(*r.constraints[0].expression, std::string());

    // Time units for length-like constraints; unitless and general values.
    r =
        onlyRule(rule("(constraint length (min 10mm) (max 1500fs)) (constraint stub_length (max 3ps))"
                      "(constraint via_count (max \"2 + 1\")) (constraint track_angle (min 45))"
                      "(constraint solder_paste_rel_margin (opt -0.05))"));
    CHECK_EQ(r.constraints.size(), std::size_t{5});

    // An empty numeric constraint.
    r = onlyRule(rule("(constraint clearance)"));
    CHECK(!r.constraints[0].min);

    // A number of spokes is converted towards zero; negative ones are read.
    r = onlyRule(rule("(constraint min_resolved_spokes 2.7)"));
    CHECK(r.constraints[0].resolvedSpokes == std::int64_t{2});
    r = onlyRule(rule("(constraint min_resolved_spokes -1)"));
    CHECK(r.constraints[0].resolvedSpokes == std::int64_t{-1});

    // An empty return path is an incomplete rule; unknown options are skipped.
    r = onlyRule(rule("(constraint return_path)"));
    CHECK(!r.constraints[0].layer);
    r = onlyRule(rule("(constraint return_path (layer \"In1.Cu\") (future 1))"));
    CHECK_EQ(r.constraints[0].extra.size(), std::size_t{1});

    // Item kinds and connection styles may be quoted; duplicates are harmless.
    r = onlyRule(rule("(constraint zone_connection \"solid\") (constraint disallow \"via\" track via)"));
    CHECK(r.constraints[0].zoneConnection == qicad::customRules::ZoneConnection::Solid);
    CHECK_EQ(r.constraints[1].disallow.size(), std::size_t{3});

    // A quoted layer keyword is a layer name.
    r = onlyRule(rule("(layer \"outer\")"));
    CHECK(r.layer == (qicad::customRules::LayerSelector{qicad::customRules::LayerKind::Named, "outer"}));
}

TEST_CASE("dru: conditions are validated") {
    const auto ok = [](const std::string& condition) {
        const auto result = qicad::customRules::checkExpression(condition);
        if (!result) {
            test::fail(__FILE__, __LINE__, "rejected \"" + condition + "\": " + result.error().message);
        }
        return result.value_or(qicad::customRules::ExpressionInfo{});
    };
    CHECK(!ok("").refersToB);
    CHECK(!ok("   ").refersToB);
    CHECK(!ok("A.Type == 'Via' && A.Hole_Size_X > 0.3mm").refersToB);
    CHECK(!ok("a.type == 'via' || A.ISMICROVIA()").refersToB);
    CHECK(ok("A.NetClass != B.NetClass").refersToB);
    CHECK(ok("B.Parent.Reference == 'U1'").refersToB);
    CHECK(!ok("AB.isCoupledDiffPair()").refersToB);
    CHECK(ok("AB.isCoupledDiffPair()").refersToAb);
    CHECK(!ok("A.memberOf('g') && A.memberOfGroup('h')").refersToB);
    CHECK(!ok("A.Parent.Reference == 'U1' && A.Parent.memberOfSheet('/x')").refersToB);
    CHECK(!ok("L == 'F.Cu' || l.layer == 'B.Cu' || A.existsOnLayer('B.Cu')").refersToB);
    CHECK(!ok("!(A.Line_Width + 2 * 0.1mm >= 1mm) && -A.Value <= +0.5").refersToB);
    CHECK(!ok("A.Value == NULL || A == null || (1 < 2) == (3 < 4)").refersToB);
    CHECK(!ok("A.getField('MPN') == 'x' && A.fromTo('U1-1', 'U2-1') && A.hasNetChain()").refersToB);
    CHECK(!ok("A.Length > 100ps && A.Angle == 45deg && A.Delay < 2000fs").refersToB);
    CHECK(!ok("A.insideCourtyard('U1')").refersToB);
    CHECK(!ok("A.insideCourtyard('U1')").warnings.empty());  // deprecated spelling
    // Arguments are not checked statically; unlike units are compared.
    CHECK(!ok("A.isPlated('x') || A.fromTo('U1-1') || A.memberOfGroup() || A.existsOnLayer(1)").warnings.empty());
    CHECK_EQ(ok("A.isPlated('x') || A.fromTo('U1-1') || A.memberOfGroup() || A.existsOnLayer(1)").warnings.size(), std::size_t{4});
    CHECK_EQ(ok("A.Width > 1mm + 1ps || 1mm < 1deg").warnings.size(), std::size_t{2});
    CHECK(ok("A.existsOnLayer('F.Cu') && A.fromTo('U1-1', 'U2-1')").warnings.empty());
    // ${Class:name} selectors belong in quoted footprint-selector arguments.
    CHECK(!ok("A.memberOfFootprint('${Class:Power}')").hasTextVariables);
    CHECK(ok("A.memberOfFootprint('${Class:Power}') || A.intersectsCourtyard('${Class:IO}')").warnings.empty());
    CHECK_EQ(ok("A.insideFrontCourtyard('${Class:IO}')").warnings.size(), std::size_t{1});  // deprecated only
    // Elsewhere it is ordinary literal text, and valid.
    CHECK(ok("A.Reference == '${Class:Power}' || A.getField('${Class:X}') == 'y'").warnings.empty());
    CHECK(!ok("A.Reference == '${Class:Power}'").hasTextVariables);
    CHECK(ok("A.Net_Name == '${NET}'").hasTextVariables);

    const auto bad = [](const std::string& condition, const std::string& fragment) {
        const auto result = qicad::customRules::checkExpression(condition);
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
        onlyRule(rule("(condition \"AB.isCoupledDiffPair()\") (constraint length (max 1mm)) "
                      "(constraint net_chain_length (max 1mm)) (constraint skew (max 1mm))"));
    CHECK_EQ(r.constraints.size(), std::size_t{3});
    r =
        onlyRule(rule("(condition \"A.NetClass != B.NetClass\") (constraint clearance (min 1mm)) "
                      "(constraint track_width (min 1mm)) (constraint zone_connection solid)"));
    CHECK_EQ(r.constraints.size(), std::size_t{3});
    CHECK(qicad::customRules::arity(ConstraintType::TrackWidth) == qicad::customRules::Arity::Pair);
    CHECK(qicad::customRules::arity(ConstraintType::Skew) == qicad::customRules::Arity::SingleItemAllowingAB);
    CHECK(qicad::customRules::arity(ConstraintType::StubLength) == qicad::customRules::Arity::SingleItem);
}

TEST_CASE("dru: text variables") {
    const std::string text =
        dru("# ${NOT_EXPANDED} in a comment\n"
            "(rule \"${NAME}\" (condition \"A.Net_Name == '${NET}' && "
            "A.memberOfFootprint('${Class:Power}')\") (constraint clearance (min ${CLR})))");
    // Without the variables, the rule is kept as written and not validated.
    auto parsed = qicad::CustomRules::parse(text);
    REQUIRE_OK(parsed);
    REQUIRE(parsed->items().size() == 2);
    const auto* kept = qicad::getIf<qicad::customRules::UnexpandedRuleItem>(&parsed->items()[1]);
    REQUIRE(kept != nullptr);
    CHECK((kept->variables == std::vector<std::string>{"NAME", "NET", "CLR"}));
    const auto written = parsed->serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(min ${CLR})") != std::string::npos);
    // Even an invalid rule is not rejected while it depends on variables.
    REQUIRE_OK(qicad::CustomRules::parse(rule("(condition \"${COND}\") (bogus)")));

    // With them, the rule is expanded before parsing and then validated.
    const qicad::ReadOptions options{.textVariables = std::map<std::string, std::string>{{"NAME", "Power"}, {"NET", "/VCC"}, {"CLR", "0.3mm"}}};
    auto expanded = qicad::CustomRules::parse(text, options);
    REQUIRE_OK(expanded);
    const auto rules = expanded->value.rules();
    REQUIRE(rules.size() == 1);
    CHECK_EQ(rules[0]->name, std::string("Power"));
    CHECK_EQ(*rules[0]->condition, std::string("A.Net_Name == '/VCC' && A.memberOfFootprint('${Class:Power}')"));
    CHECK_EQ(*rules[0]->constraints[0].min, std::string("0.3mm"));
    CHECK_EQ(expanded->value.items().size(), std::size_t{2});

    // An unresolved variable is an error (a diagnostic when lenient).
    const qicad::ReadOptions partial{.textVariables = std::map<std::string, std::string>{{"NAME", "x"}}};
    const auto failed = qicad::CustomRules::parse(text, partial);
    REQUIRE(!failed);
    CHECK(failed.error().message.find("unresolved text variable ${NET}") != std::string::npos);
    auto lenientOptions = partial;
    lenientOptions.validation = qicad::Validation::Lenient;
    const auto lenient = qicad::CustomRules::parse(text, lenientOptions);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), std::size_t{2});
    CHECK(qicad::holdsAlternative<qicad::customRules::UnexpandedRuleItem>(lenient->value.items()[1]));
}

TEST_CASE("dru: text variables are expanded once, on every line") {
    const qicad::ReadOptions options{.textVariables = std::map<std::string, std::string>{{"PROJECTNAME", "demo"}, {"W", "${W}"}, {"w", "0.1mm"}}};
    const auto parsed = qicad::CustomRules::parse(
        "# rules for ${PROJECTNAME}, ${UNKNOWN} is harmless here\n"
        "(version 2)\n(rule \"${PROJECTNAME}\" "
        "(constraint track_width (min ${w})))",
        options);
    REQUIRE_OK(parsed);
    REQUIRE(parsed->value.leadingComments().size() == 1);
    CHECK_EQ(parsed->value.leadingComments()[0].text, std::string(" rules for demo, ${UNKNOWN} is harmless here"));
    CHECK_EQ(parsed->value.rules()[0]->name, std::string("demo"));
    CHECK_EQ(*parsed->value.rules()[0]->constraints[0].min, std::string("0.1mm"));
    // Names are case-sensitive and results are not expanded again, so this
    // value stays an (unexpanded) variable reference.
    const auto again = qicad::CustomRules::parse(rule("(constraint track_width (min ${W}))"), options);
    REQUIRE_OK(again);
    CHECK(qicad::holdsAlternative<qicad::customRules::UnexpandedRuleItem>(again->value.items()[0]));
}

TEST_CASE("dru: semantic diagnostics") {
    const auto parsed = qicad::CustomRules::parse(
        fixture("full.kicad_dru") +
        "(rule notes (condition \"A.memberOf('g') && A.isPlated(1) && A.existsOnLayer(null)\") (constraint clearance (min 1mm) (max 45deg))"
        " (constraint assertion \"\"))");
    REQUIRE_OK(parsed);
    const auto notes = qicad::diagnoseCustomRules(*parsed);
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
        const auto v = qicad::customRules::analyzeValue(text);
        if (!v) {
            test::fail(__FILE__, __LINE__, "rejected " + text + ": " + v.error().message);
            return qicad::customRules::ValueInfo{};
        }
        return *v;
    };
    const auto near = [](std::optional<double> a, double b) {
        return a && std::abs(*a - b) < 1e-12;
    };
    using D = qicad::customRules::Dimension;
    CHECK(near(value("5mil").value, 0.127));
    CHECK(value("5mil").dimension == D::Length);
    CHECK(near(value("1in").value, 25.4));
    CHECK(near(value("-1").value, -1.0));
    CHECK(!value("-1").loneNumber);
    CHECK(value("1.5").loneNumber);
    CHECK(value("(1)").loneNumber);
    CHECK(value("+1").loneNumber);
    CHECK(value("(+(2.5))").loneNumber);
    CHECK(!value("-(1)").loneNumber);
    CHECK(value("-1").dimension == D::None);
    CHECK(near(value("1.5mm + 2mm").value, 3.5));
    CHECK(!value("1.5mm + 2mm").loneNumber);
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
    CHECK(inferred.infersUnits);
    CHECK(inferred.dimension == D::Length);
    CHECK(!inferred.value);
    // Non-numeric results, compound and mixed dimensions are accepted.
    CHECK(!value("'text'").numeric);
    CHECK(!value("1mm < 2mm").numeric);
    CHECK(value("'${CLEARANCE}'").hasTextVariables);
    CHECK(!qicad::customRules::analyzeValue("${CLEARANCE} + 1mm"));
    const auto compound = value("1mm * 1ps");
    CHECK(compound.numeric);
    CHECK(!compound.dimension);
    CHECK(!compound.warnings.empty());
    const auto mixed = value("1mm + 1deg");
    CHECK(mixed.mixesDimensions);
    CHECK(!mixed.dimension);
    CHECK(!value("1mm / 0").value);
    CHECK(!qicad::customRules::analyzeValue(""));
    CHECK(!qicad::customRules::analyzeValue("1mm 2mm"));
    CHECK(!qicad::customRules::analyzeValue("1e3"));

    CHECK(qicad::customRules::checkValue(ConstraintType::Skew, "10ps"));
    CHECK(!qicad::customRules::checkValue(ConstraintType::Clearance, "10ps"));
    CHECK(!qicad::customRules::checkValue(ConstraintType::Clearance, "0"));
    CHECK(qicad::customRules::checkValue(ConstraintType::Clearance, "-0"));
    CHECK(qicad::customRules::checkValue(ConstraintType::Clearance, "0mm"));
    CHECK(qicad::customRules::checkValue(ConstraintType::Clearance, "45deg"));
    CHECK(qicad::customRules::checkValue(ConstraintType::ViaCount, "3"));
    CHECK(!qicad::customRules::checkValue(ConstraintType::ViaCount, "3mm / 1mm"));

    // What a strict semantic validator may report about accepted values.
    const auto notes = [](ConstraintType type, const std::string& text) {
        const auto info = qicad::customRules::analyzeValue(text);
        return info ? qicad::customRules::valueDiagnostics(type, *info) : std::vector<std::string>{"error"};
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
    CHECK(!qicad::CustomRules::parse(text));
    const auto lenient = qicad::CustomRules::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), std::size_t{5});
    const auto& doc = lenient->value;
    REQUIRE(doc.items().size() == 4);
    CHECK(qicad::holdsAlternative<qicad::Unrecognized>(doc.items()[0]));
    const auto& good = qicad::get<qicad::customRules::RuleItem>(doc.items()[1]);
    CHECK_EQ(good.constraints.size(), std::size_t{1});
    CHECK_EQ(good.extra.size(), std::size_t{2});
    // A rule whose condition is invalid is not applied unconditionally: it
    // is kept as it is.
    CHECK(qicad::holdsAlternative<qicad::Unrecognized>(doc.items()[2]));
    // A unary constraint under a condition naming B is set aside.
    const auto& pair = qicad::get<qicad::customRules::RuleItem>(doc.items()[3]);
    REQUIRE(pair.constraints.size() == 1);
    CHECK(pair.constraints[0].type == ConstraintType::Clearance);
    CHECK_EQ(pair.extra.size(), std::size_t{1});

    // Kept material is written back by lenient writing and refused by strict.
    CHECK(!doc.serialize());
    const auto written = doc.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(written);
    CHECK(written->find("(future_setting 1)") != std::string::npos);
    CHECK(written->find("(priority 3)") != std::string::npos);
    CHECK(written->find("A.Type = 'Via'") != std::string::npos);
    CHECK(!doc.validate().empty());

    const auto missingVersion = qicad::CustomRules::parse("(rule x)", qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(missingVersion);
    CHECK_EQ(missingVersion->diagnostics.size(), std::size_t{1});
    CHECK_EQ(missingVersion->value.rules().size(), std::size_t{1});
}

// --- writing -------------------------------------------------------------------

TEST_CASE("dru: writer policy") {
    qicad::CustomRules doc = qicad::CustomRules();
    qicad::customRules::RuleItem r;
    r.name = "needs \"quotes\"";
    r.condition = "  ";
    qicad::customRules::Constraint width;
    width.type = ConstraintType::TrackWidth;
    width.min = "0.2mm";
    width.max = "(0.2mm + 1mil) * 2";
    r.constraints.push_back(width);
    REQUIRE_OK(doc.transaction("Edit", [&](auto& m) { m.addItem(r); }));
    auto text = doc.serialize();
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("(version 2)\n"
                                "(rule \"needs \\\"quotes\\\"\"\n"
                                "  (constraint track_width\n"
                                "    (min 0.2mm)\n"
                                "    (max \"(0.2mm + 1mil) * 2\")\n"
                                "  )\n"
                                ")\n"));
    CHECK(doc.validate().empty());

    // Writer-policy violations: refused strictly, listed by validation.
    qicad::CustomRules bad = qicad::CustomRules();
    qicad::customRules::RuleItem br;
    br.name = "bad";
    qicad::customRules::Constraint spokes;
    spokes.type = ConstraintType::MinResolvedSpokes;
    spokes.resolvedSpokes = -2;
    spokes.min = "1mm";  // not used by this type
    qicad::customRules::Constraint path;
    path.type = ConstraintType::ReturnPath;
    br.constraints = {spokes, path};
    REQUIRE_OK(bad.transaction("Edit", [&](auto& m) { m.addItem(br); }));
    const auto refused = bad.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().message.find("min, opt and max cannot be used") != std::string::npos);
    const auto problems = bad.validate();
    CHECK_EQ(problems.size(), std::size_t{3});

    // A value relying on an inferred unit is read but not written strictly.
    const auto inferred = qicad::CustomRules::parse(rule("(constraint clearance (min \"1mm + 1\"))"));
    REQUIRE_OK(inferred);
    const auto notWritten = inferred->serialize();
    REQUIRE(!notWritten);
    CHECK(notWritten.error().message.find("give every dimensional operand an explicit unit") != std::string::npos);
    // Nor the negative-literal loophole, for any general-evaluator type.
    for (const std::string body :
         {"(constraint clearance (min -1))", "(constraint solder_paste_rel_margin (opt -0.05))", "(constraint solder_paste_rel_margin (opt \"2 * 0.05\"))"}) {
        const auto unscaled = qicad::CustomRules::parse(rule(body));
        REQUIRE_OK(unscaled);
        const auto strict = unscaled->serialize();
        REQUIRE(!strict);
        CHECK(strict.error().message.find(body.find("rel_margin") != std::string::npos ? "cannot be written portably" : "explicit unit") != std::string::npos);
        // Lenient writing keeps the constraint exactly as it was.
        const auto kept = unscaled->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
        REQUIRE_OK(kept);
        const auto reread = qicad::CustomRules::parse(*kept);
        REQUIRE_OK(reread);
        CHECK(*reread == *unscaled);
        CHECK(unscaled->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
        CHECK(!qicad::diagnoseCustomRules(*unscaled).empty());
    }
    // Unitless types take plain numbers.
    REQUIRE_OK(onlyRulesDocument(rule("(constraint via_count (max 3))")).serialize());
    CHECK(bad.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient}));

    // Invalid expressions in the model are refused strictly.
    qicad::CustomRules expr = qicad::CustomRules();
    qicad::customRules::RuleItem er;
    er.name = "e";
    er.condition = "A.Type = 'x'";
    REQUIRE_OK(expr.transaction("Edit", [&](auto& m) { m.addItem(er); }));
    CHECK(!expr.serialize());

    // Versions newer than the supported one are not silently discarded.
    qicad::CustomRules newer = qicad::CustomRules();
    REQUIRE_OK(newer.transaction("Edit", [&](auto& m) { m.setVersion(3); }));
    const auto downgrade = newer.serialize();
    REQUIRE(!downgrade);
    CHECK(downgrade.error().code == ErrorCode::UnsupportedVersion);
    text = newer.serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("(version 2)\n"));
}

TEST_CASE("dru: vocabulary") {
    CHECK_EQ(qicad::customRules::to_string(ConstraintType::PhysicalHoleClearance), std::string_view("physical_hole_clearance"));
    CHECK(qicad::customRules::constraintType("mechanical_clearance") == ConstraintType::PhysicalClearance);
    CHECK(qicad::customRules::constraintType("hole") == ConstraintType::HoleSize);
    CHECK(!qicad::customRules::constraintType("nonsense"));
    CHECK(qicad::customRules::isNumeric(ConstraintType::Skew));
    CHECK(!qicad::customRules::isNumeric(ConstraintType::ReturnPath));
    CHECK(qicad::customRules::quantityKind(ConstraintType::TrackAngle) == qicad::customRules::QuantityKind::Angle);
    CHECK(qicad::customRules::quantityKind(ConstraintType::Skew) == qicad::customRules::QuantityKind::LengthOrTime);
    CHECK(qicad::customRules::quantityKind(ConstraintType::SolderPasteRelativeMargin) == qicad::customRules::QuantityKind::General);
    CHECK((qicad::customRules::intendedValueClauses(ConstraintType::HoleSize) == qicad::customRules::ValueClauses{true, true, true}));
    CHECK_EQ(qicad::customRules::to_string(qicad::customRules::ItemKind::MicroVia), std::string_view("micro_via"));
    CHECK_EQ(qicad::customRules::to_string(qicad::customRules::Severity::Exclusion), std::string_view("exclusion"));
}

// --- files ---------------------------------------------------------------------

TEST_CASE("dru: files") {
    TempDirectory directory;
    const auto source = qicad::CustomRules::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_dru");
    REQUIRE_OK(source);
    const fs::path target = directory.path() / "board.kicad_dru";
    REQUIRE_OK(source->write(target));
    CHECK(std::distance(fs::directory_iterator(directory.path()), fs::directory_iterator()) == 1);  // no temporary left
    const auto reread = qicad::CustomRules::read(target);
    REQUIRE_OK(reread);
    CHECK(*reread == *source);

    const auto wrong = qicad::CustomRules::read(directory.path() / "board.kicad_pcb");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = directory.path() / "newer.kicad_dru";
    std::ofstream(newer) << "(version 7)\n";
    const auto refused = source->write(newer);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(source->write(newer, qicad::WriteOptions{.allowVersionDowngrade = true}));

    // Errors name the file and the location.
    const fs::path broken = directory.path() / "broken.kicad_dru";
    std::ofstream(broken) << "(version 2)\n(rule x\n  (constraint clearance (min 1qq)))\n";
    const auto failed = qicad::CustomRules::read(broken);
    REQUIRE(!failed);
    CHECK(failed.error().message.find("broken.kicad_dru") != std::string::npos);
    CHECK(failed.error().message.find("rule[0]/constraint[0] clearance/min (line 3, column 25)") != std::string::npos);
}

TEST_CASE("dru: line_width, and text_thickness as it was spelled") {
    const auto current = qicad::CustomRules::parse(rule("(constraint line_width (min 0.1mm))"));
    REQUIRE_OK(current);
    const auto legacy = qicad::CustomRules::parse(rule("(constraint text_thickness (min 0.1mm))"));
    REQUIRE_OK(legacy);
    CHECK(find(*current->rules().front(), ConstraintType::LineWidth) != nullptr);
    CHECK(find(*legacy->rules().front(), ConstraintType::LineWidth) != nullptr);
    CHECK(current->serialize()->find("(constraint line_width") != std::string::npos);
    CHECK(legacy->serialize()->find("(constraint text_thickness") != std::string::npos);
    CHECK(qicad::customRules::constraintType("text_thickness") == ConstraintType::LineWidth);

    // KiCad 10 tests text alone by it, so it is the same rule there only if it says so.
    using qicad::KiCadRelease;
    CHECK_EQ(current->compatibility(KiCadRelease::V10).unverified.size(), 1U);
    CHECK(legacy->compatibility(KiCadRelease::V10).unverified.empty());
    const auto ofText = qicad::CustomRules::parse(rule("(constraint line_width (min 0.1mm)) (condition \"A.Type == 'Text'\")"));
    REQUIRE_OK(ofText);
    CHECK(ofText->compatibility(KiCadRelease::V10).unverified.empty());
    const auto ten = ofText->serialize(qicad::WriteOptions{.release = KiCadRelease::V10});
    REQUIRE_OK(ten);
    CHECK(ten->find("(constraint text_thickness") != std::string::npos);
}

TEST_CASE("dru: a track angle may say it is in degrees") {
    const auto parsed = qicad::CustomRules::parse(rule("(constraint track_angle (min 45deg) (max 135))"));
    REQUIRE_OK(parsed);
    CHECK(parsed->serialize()->find("45deg") != std::string::npos);
    const auto ten = parsed->serialize(qicad::WriteOptions{.release = qicad::KiCadRelease::V10});
    REQUIRE_OK(ten);
    CHECK(ten->find("(min 45)") != std::string::npos);
    CHECK(ten->find("deg") == std::string::npos);
}
