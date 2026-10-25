// Reading, writing and validating .kicad_dru custom design rules.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

namespace fs = std::filesystem;
using kicad::DrcConstraintType;
using kicad::ErrorCode;

std::string fixture(const std::string& name) {
    std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// A version-2 document with `body` after the version list.
std::string dru(const std::string& body) { return "(version 2)\n" + body + "\n"; }

/// A document holding one rule with the given clauses.
std::string rule(const std::string& clauses) { return dru("(rule \"r\" " + clauses + ")"); }

void expect_error(const std::string& text, ErrorCode code, const std::string& fragment, int line) {
    const auto result = kicad::parse_custom_rules(text);
    if (result) {
        test::fail(__FILE__, line, "expected failure for: " + text);
        return;
    }
    if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
        test::fail(__FILE__, line,
                   "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " +
                       result.error().message + " (wanted \"" + fragment + "\")");
    }
}
#define EXPECT_ERROR(text, code, fragment) expect_error(text, code, fragment, __LINE__)

/// The only rule of a strictly parsed document.
kicad::DrcRule only_rule(const std::string& text) {
    const auto parsed = kicad::parse_custom_rules(text);
    REQUIRE_OK(parsed);
    const auto rules = parsed->rules();
    REQUIRE(rules.size() == 1);
    return *rules.front();
}

const kicad::DrcConstraint* find(const kicad::DrcRule& r, DrcConstraintType type) {
    for (const auto& c : r.constraints) {
        if (c.type == type) {
            return &c;
        }
    }
    return nullptr;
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

} // namespace

// --- reading -------------------------------------------------------------------

TEST_CASE("dru: fixture is read with every clause typed") {
    const auto parsed = kicad::parse_custom_rules(fixture("full.kicad_dru"));
    REQUIRE_OK(parsed);
    const auto& doc = *parsed;
    CHECK_EQ(doc.version, std::int64_t{2});
    REQUIRE(doc.leading_comments.size() == 1);
    const auto rules = doc.rules();
    REQUIRE(rules.size() == 13);
    for (const auto* r : rules) {
        CHECK(r->extra.empty());
    }

    const auto& hv = *rules[1];
    CHECK_EQ(hv.name, std::string("HV"));
    REQUIRE(hv.layer.has_value());
    CHECK(hv.layer->kind == kicad::DrcLayerKind::Outer);
    CHECK(hv.severity == kicad::DrcSeverity::Warning);
    CHECK_EQ(*hv.condition, std::string("A.NetClass == 'HV' && B.NetClass != 'HV'"));
    REQUIRE(hv.constraints.size() == 2);
    CHECK_EQ(*hv.constraints[0].min, std::string("1.5mm + 0.5mm"));
    REQUIRE(hv.constraints[0].leading_comments.size() == 1);
    CHECK_EQ(hv.constraints[0].leading_comments[0].text, std::string(" 1.5 mm creepage-driven clearance"));

    const auto& tracks = *rules[2];
    CHECK(tracks.layer == (kicad::DrcLayerSelector{kicad::DrcLayerKind::Named, "F.Cu"}));
    const auto* width = find(tracks, DrcConstraintType::TrackWidth);
    REQUIRE(width != nullptr);
    CHECK_EQ(*width->min, std::string("5mil"));
    CHECK_EQ(*width->opt, std::string("0.3mm"));
    CHECK_EQ(*width->max, std::string("0.01in"));

    // Deprecated spellings are read as the current types.
    CHECK(find(*rules[3], DrcConstraintType::HoleSize) != nullptr);
    CHECK(find(*rules[7], DrcConstraintType::PhysicalClearance) != nullptr);
    CHECK(find(*rules[7], DrcConstraintType::PhysicalHoleClearance) != nullptr);

    const auto& thermals = *rules[4];
    CHECK(find(thermals, DrcConstraintType::ZoneConnection)->zone_connection ==
          kicad::DrcZoneConnection::ThermalReliefs);
    CHECK(find(thermals, DrcConstraintType::MinResolvedSpokes)->resolved_spokes == std::int64_t{2});

    CHECK(find(*rules[5], DrcConstraintType::Skew)->within_diff_pairs);
    CHECK((find(*rules[6], DrcConstraintType::Disallow)->disallow ==
           std::vector<kicad::DrcItemKind>{kicad::DrcItemKind::ThroughVia, kicad::DrcItemKind::BlindVia,
                                            kicad::DrcItemKind::MicroVia}));
    CHECK(rules[9]->severity == kicad::DrcSeverity::Exclusion);
    CHECK_EQ(*find(*rules[10], DrcConstraintType::Assertion)->expression,
             std::string("A.Net_Class == 'DDR' || A.Net_Class == null"));
    const auto* ret = find(*rules[11], DrcConstraintType::ReturnPath);
    CHECK_EQ(*ret->layer, std::string("In1.Cu"));
    CHECK_EQ(*ret->net, std::string("GND*"));
    CHECK_EQ(*find(*rules[12], DrcConstraintType::Clearance)->min, std::string("-1"));

    // Comments between rules stay in place.
    std::size_t comments = 0;
    for (const auto& item : doc.items) {
        comments += std::holds_alternative<kicad::sexpr::Node>(item) ? std::size_t{1} : std::size_t{0};
    }
    CHECK_EQ(comments, std::size_t{2});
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
    CHECK(text->find("(rule \"HV\"") != std::string::npos);                 // names are quoted
    CHECK(text->find("(min \"1.5mm + 0.5mm\")") != std::string::npos);     // spaced values quoted
    CHECK(text->find("(min 0.2mm)") != std::string::npos);                  // atoms are not
    CHECK(text->find("(layer \"F.Cu\")") != std::string::npos);
    CHECK(text->find("(layer outer)") != std::string::npos);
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
    EXPECT_ERROR("(version 3) (rule x (constraint future_thing (min 1mm)))", ErrorCode::InvalidValue,
                 "unknown constraint type \"future_thing\"");
}

TEST_CASE("dru: lexical rules") {
    // Unknown escapes keep their backslash; \x needs a hexadecimal digit.
    auto r = only_rule(dru("(rule \"a\\qb\\xg\\x41\\101\\n\")"));
    CHECK_EQ(r.name, std::string("a\\qb\\xgAA\n"));
    // The default S-expression reader is unchanged.
    CHECK(!kicad::sexpr::parse("(a \"\\q\")"));

    // `#` starts a comment only at the start of a line.
    r = only_rule(dru("(rule a#b\n   # a comment\n  (condition \"A.Net_Name == '#1'\"))"));
    CHECK_EQ(r.name, std::string("a#b"));
    CHECK_EQ(r.extra.size(), std::size_t{1});

    // Unquoted text is accepted where the grammar allows it.
    r = only_rule(dru("(rule simple (layer B.Cu) (condition A.Type=='Via') (constraint track_width (min 1mm)))"));
    CHECK_EQ(r.layer->name, std::string("B.Cu"));
    CHECK_EQ(*r.condition, std::string("A.Type=='Via'"));

    // A quoted keyword is a layer name.
    r = only_rule(rule("(layer \"outer\")"));
    CHECK(r.layer == (kicad::DrcLayerSelector{kicad::DrcLayerKind::Named, "outer"}));

    EXPECT_ERROR("(version 2) (rule \"x)", ErrorCode::InvalidSyntax, "unterminated string");
    EXPECT_ERROR("(version 2) (rule x", ErrorCode::InvalidSyntax, "is not closed");
    EXPECT_ERROR("(version 2) )", ErrorCode::InvalidSyntax, "unexpected");
    EXPECT_ERROR("(version 2) loose", ErrorCode::InvalidSyntax, "inside a list");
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
    EXPECT_ERROR(rule("(condition \"A.Type == 'Via'\") (condition \"A.Type == 'Pad'\")"),
                 ErrorCode::DuplicateEntry, "more than one condition");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm)) (constraint clearance (min 2mm))"),
                 ErrorCode::DuplicateEntry, "already has a clearance");
    EXPECT_ERROR(rule("(constraint hole (min 1mm)) (constraint hole_size (max 2mm))"), ErrorCode::DuplicateEntry,
                 "already has a hole_size");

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
    EXPECT_ERROR(rule("(constraint clearance (min (1mm)))"), ErrorCode::TypeMismatch, "cannot contain");
    EXPECT_ERROR(rule("(constraint clearance (min 1qq))"), ErrorCode::InvalidValue, "unknown unit \"qq\"");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm +))"), ErrorCode::InvalidValue, "expected a number");
    EXPECT_ERROR(rule("(constraint clearance (min \"1mm + 1\"))"), ErrorCode::InvalidValue,
                 "combines a length with a plain number");
    EXPECT_ERROR(rule("(constraint clearance (min \"1mm * 1mm\"))"), ErrorCode::InvalidValue,
                 "neither a length nor a plain number");
    EXPECT_ERROR(rule("(constraint via_count (max 2mm))"), ErrorCode::InvalidValue, "via_count is unitless");
    EXPECT_ERROR(rule("(constraint clearance (min 1mm) (within_diff_pairs))"), ErrorCode::InvalidValue,
                 "only skew");
    EXPECT_ERROR(rule("(constraint skew (within_diff_pairs) (within_diff_pairs))"), ErrorCode::DuplicateEntry,
                 "more than once");
    EXPECT_ERROR(rule("(constraint skew (within_diff_pairs 1))"), ErrorCode::InvalidDimensions, "no value");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes)"), ErrorCode::InvalidDimensions, "takes one number");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes (min 2))"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(rule("(constraint min_resolved_spokes \"2\")"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(rule("(constraint zone_connection)"), ErrorCode::InvalidDimensions, "solid, thermal_reliefs");
    EXPECT_ERROR(rule("(constraint zone_connection thermal)"), ErrorCode::InvalidValue, "not one of");
    EXPECT_ERROR(rule("(constraint disallow)"), ErrorCode::InvalidDimensions, "at least one");
    EXPECT_ERROR(rule("(constraint disallow track keepout)"), ErrorCode::InvalidValue, "\"keepout\" is not one of");
    EXPECT_ERROR(rule("(constraint via_dangling yes)"), ErrorCode::InvalidDimensions, "takes no values");
    EXPECT_ERROR(rule("(constraint bridged_mask (min 1))"), ErrorCode::InvalidDimensions, "takes no values");
    EXPECT_ERROR(rule("(constraint assertion)"), ErrorCode::InvalidDimensions, "one quoted expression");
    EXPECT_ERROR(rule("(constraint assertion \"\")"), ErrorCode::InvalidValue, "the assertion is empty");
    EXPECT_ERROR(rule("(constraint assertion \"A.Type ==\")"), ErrorCode::InvalidValue, "invalid assertion");
    EXPECT_ERROR(rule("(constraint assertion \"B.Type == 'Via'\")"), ErrorCode::InvalidValue, "cannot refer to B");
    EXPECT_ERROR(rule("(constraint return_path GND)"), ErrorCode::InvalidValue, "expected (layer ...)");
    EXPECT_ERROR(rule("(constraint return_path (layer In1.Cu) (layer In2.Cu))"), ErrorCode::DuplicateEntry,
                 "more than once");
    EXPECT_ERROR(rule("(constraint return_path (net))"), ErrorCode::InvalidDimensions, "takes one value");
}

TEST_CASE("dru: accepted constraint variations") {
    // Every numeric type accepts min, opt and max, in any order.
    auto r = only_rule(rule("(constraint clearance (max 3mm) (opt 2mm) (min 1mm))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1mm"));
    CHECK_EQ(*r.constraints[0].max, std::string("3mm"));
    CHECK(!kicad::intended_value_clauses(DrcConstraintType::Clearance).max);

    // Unquoted multi-token values are collected into one expression.
    r = only_rule(rule("(constraint clearance (min 1.5mm + 2mm))"));
    CHECK_EQ(*r.constraints[0].min, std::string("1.5mm + 2mm"));

    // An empty numeric constraint, plain numbers and text variables.
    r = only_rule(rule("(constraint clearance) (constraint track_width (min 0.2) (max ${MAX_W}))"));
    CHECK(!r.constraints[0].min);
    CHECK_EQ(*r.constraints[1].max, std::string("${MAX_W}"));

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

    // Quoted keywords are accepted.
    r = only_rule(rule("(severity \"warning\") (constraint \"zone_connection\" \"solid\")"));
    CHECK(r.severity == kicad::DrcSeverity::Warning);
    CHECK(r.constraints[0].zone_connection == kicad::DrcZoneConnection::Solid);
}

TEST_CASE("dru: conditions are validated") {
    const auto ok = [](const std::string& condition) {
        const auto result = kicad::check_drc_expression(condition);
        if (!result) {
            test::fail(__FILE__, __LINE__, "rejected \"" + condition + "\": " + result.error().message);
        }
        return result.value_or(kicad::DrcExpressionInfo{});
    };
    CHECK(!ok("").refers_to_b);
    CHECK(!ok("   ").refers_to_b);
    CHECK(!ok("A.Type == 'Via' && A.Hole_Size_X > 0.3mm").refers_to_b);
    CHECK(!ok("a.type == 'via' || A.ISMICROVIA()").refers_to_b);
    CHECK(ok("A.NetClass != B.NetClass").refers_to_b);
    CHECK(ok("AB.isCoupledDiffPair()").refers_to_b);
    CHECK(!ok("A.memberOf('g') && A.memberOfGroup('h')").refers_to_b);
    CHECK(!ok("A.Parent.Reference == 'U1' && A.Parent.memberOfSheet('/x')").refers_to_b);
    CHECK(!ok("L == 'F.Cu' || A.existsOnLayer('B.Cu')").refers_to_b);
    CHECK(!ok("!(A.Line_Width + 2 * 0.1mm >= 1mm) && -A.Value <= +.5 && 3 % 2 == 1").refers_to_b);
    CHECK(!ok("A.Value == null || A.Value != 1e-3").refers_to_b);
    CHECK(!ok("A.getField('MPN') == 'x' && A.fromTo('U1-1', 'U2-1')").refers_to_b);
    CHECK(ok("A.memberOfFootprint('${Class:Power}')").has_text_variables == false);
    CHECK(ok("A.Width > ${MIN_WIDTH}").has_text_variables);

    const auto bad = [](const std::string& condition, const std::string& fragment) {
        const auto result = kicad::check_drc_expression(condition);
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
    bad("A.Type ==", "expected a value");
    bad("A.Type == 'Via')", "unexpected \")\"");
    bad("(A.Type == 'Via'", "expected \")\"");
    bad("A == 'x'", "must be followed by");
    bad("C.Type == 'Via'", "unknown name \"C\"");
    bad("A.isFancy()", "unknown function \"isFancy\"");
    bad("A.Parent.Parent.Reference", "only once");
    bad("AB.Parent.Reference == 'x'", "only A.Parent and B.Parent");
    bad("A.Net.Name == 'x'", "may be followed by another member");
    bad("A.Width > 1furlong", "unknown unit");
    bad("A.Width > ${W", "unterminated text variable");
    bad("A.inDiffPair('x',)", "expected a value");

    // In a rule: the condition is validated and B is refused with unary tests.
    EXPECT_ERROR(rule("(condition \"A.Type ==== 'x'\")"), ErrorCode::InvalidValue, "invalid condition");
    EXPECT_ERROR(rule("(condition \"A.NetClass != B.NetClass\") (constraint track_width (min 1mm))"),
                 ErrorCode::InvalidValue, "track_width constraint tests a single item");
    const auto pair = only_rule(rule("(condition \"A.NetClass != B.NetClass\") (constraint clearance (min 1mm))"));
    CHECK_EQ(pair.constraints.size(), std::size_t{1});
}

TEST_CASE("dru: value expressions are evaluated with units") {
    const auto value = [](const std::string& text) {
        const auto v = kicad::evaluate_drc_value(text);
        if (!v || !*v) {
            test::fail(__FILE__, __LINE__, "no value for " + text);
            return kicad::DrcQuantity{};
        }
        return **v;
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-12; };
    CHECK(near(value("5mil").value, 0.127));
    CHECK_EQ(value("5mil").length_power, 1);
    CHECK(near(value("1in").value, 25.4));
    CHECK(near(value("-1").value, -1.0));
    CHECK_EQ(value("-1").length_power, 0);
    CHECK(near(value("1.5mm + 2mm").value, 3.5));
    CHECK(near(value("2 * 3mm").value, 6.0));
    CHECK_EQ(value("6mm / 2mm").length_power, 0);
    CHECK(near(value("(1mm + 1mil) * 2").value, 2.0508));
    CHECK(near(value("1 mm").value, 1.0));
    CHECK(near(value(".5").value, 0.5));
    CHECK(near(value("1.").value, 1.0));
    CHECK(near(value("1e-3mm").value, 0.001));
    const auto unknown = kicad::evaluate_drc_value("${CLEARANCE} + 1mm");
    REQUIRE_OK(unknown);
    CHECK(!unknown->has_value());
    CHECK(!kicad::evaluate_drc_value(""));
    CHECK(!kicad::evaluate_drc_value("1mm / 0"));
    CHECK(!kicad::evaluate_drc_value("A.Width"));
    CHECK(!kicad::evaluate_drc_value("1mm 2mm"));
}

// --- lenient reading -----------------------------------------------------------

TEST_CASE("dru: lenient reading keeps what it cannot interpret") {
    const std::string text = dru("(future_setting 1)\n"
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
    const auto& good = std::get<kicad::DrcRule>(doc.items[1]);
    CHECK_EQ(good.constraints.size(), std::size_t{1});
    CHECK_EQ(good.extra.size(), std::size_t{2});
    // A rule whose condition is invalid is not applied unconditionally: it
    // is kept as it is.
    CHECK(std::holds_alternative<kicad::sexpr::Node>(doc.items[2]));
    // A unary constraint under a condition naming B is set aside.
    const auto& pair = std::get<kicad::DrcRule>(doc.items[3]);
    REQUIRE(pair.constraints.size() == 1);
    CHECK(pair.constraints[0].type == DrcConstraintType::Clearance);
    CHECK_EQ(pair.extra.size(), std::size_t{1});

    // Kept material is written back by lenient writing and refused by strict.
    CHECK(!kicad::serialize_custom_rules(doc));
    const auto written =
        kicad::serialize_custom_rules(doc, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(written);
    CHECK(written->find("(future_setting 1)") != std::string::npos);
    CHECK(written->find("(priority 3)") != std::string::npos);
    CHECK(written->find("A.Type = 'Via'") != std::string::npos);
    CHECK(!kicad::validate_custom_rules(doc).empty());

    const auto missing_version =
        kicad::parse_custom_rules("(rule x)", kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(missing_version);
    CHECK_EQ(missing_version->diagnostics.size(), std::size_t{1});
    CHECK_EQ(missing_version->value.rules().size(), std::size_t{1});
}

// --- writing -------------------------------------------------------------------

TEST_CASE("dru: writer policy") {
    kicad::CustomRules doc = kicad::CustomRules::make_new();
    kicad::DrcRule r;
    r.name = "needs \"quotes\"";
    r.condition = "  ";
    kicad::DrcConstraint width;
    width.type = DrcConstraintType::TrackWidth;
    width.min = "0.2mm";
    width.max = "(0.2mm + 1mil) * 2";
    r.constraints.push_back(width);
    doc.items.emplace_back(r);
    auto text = kicad::serialize_custom_rules(doc);
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("(version 2)\n(rule \"needs \\\"quotes\\\"\" (constraint track_width (min 0.2mm) "
                                "(max \"(0.2mm + 1mil) * 2\")))\n"));
    CHECK(kicad::validate_custom_rules(doc).empty());

    // Writer-policy violations: refused strictly, listed by validation.
    kicad::CustomRules bad = kicad::CustomRules::make_new();
    kicad::DrcRule br;
    br.name = "bad";
    kicad::DrcConstraint spokes;
    spokes.type = DrcConstraintType::MinResolvedSpokes;
    spokes.resolved_spokes = -2;
    spokes.min = "1mm"; // not used by this type
    kicad::DrcConstraint path;
    path.type = DrcConstraintType::ReturnPath;
    br.constraints = {spokes, path};
    bad.items.emplace_back(br);
    const auto refused = kicad::serialize_custom_rules(bad);
    REQUIRE(!refused);
    CHECK(refused.error().message.find("min, opt and max cannot be used") != std::string::npos);
    const auto problems = kicad::validate_custom_rules(bad);
    CHECK_EQ(problems.size(), std::size_t{3});
    CHECK(kicad::serialize_custom_rules(bad, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));

    // Invalid expressions in the model are refused strictly.
    kicad::CustomRules expr = kicad::CustomRules::make_new();
    kicad::DrcRule er;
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
    CHECK_EQ(kicad::to_string(DrcConstraintType::PhysicalHoleClearance), std::string_view("physical_hole_clearance"));
    CHECK(kicad::drc_constraint_type("mechanical_clearance") == DrcConstraintType::PhysicalClearance);
    CHECK(kicad::drc_constraint_type("hole") == DrcConstraintType::HoleSize);
    CHECK(!kicad::drc_constraint_type("nonsense"));
    CHECK(kicad::is_numeric(DrcConstraintType::Skew));
    CHECK(!kicad::is_numeric(DrcConstraintType::ReturnPath));
    CHECK(kicad::quantity_kind(DrcConstraintType::TrackAngle) == kicad::DrcQuantityKind::Unitless);
    CHECK((kicad::intended_value_clauses(DrcConstraintType::HoleSize) == kicad::DrcValueClauses{true, true, true}));
    CHECK_EQ(kicad::to_string(kicad::DrcItemKind::MicroVia), std::string_view("micro_via"));
    CHECK_EQ(kicad::to_string(kicad::DrcSeverity::Exclusion), std::string_view("exclusion"));
}

// --- files ---------------------------------------------------------------------

TEST_CASE("dru: files") {
    TempDir dir;
    const auto source = kicad::read_custom_rules(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_dru");
    REQUIRE_OK(source);
    const fs::path target = dir.path() / "board.kicad_dru";
    REQUIRE_OK(kicad::write_custom_rules(target, *source));
    CHECK(!fs::exists(dir.path() / "board.kicad_dru.tmp"));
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
    CHECK(failed.error().message.find("rule[0]/constraint[0] clearance/min (line 3, column 25)") !=
          std::string::npos);
}
