// Choosing placed symbols and changing their fields: Schematic::filterSymbols(),
// mapSymbols() and modifySymbols(), the expressions and transforms, their
// types, and their text forms.
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SymbolModification.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using namespace qicad::schematic;
    using C = ConstantExpression;
    using V = FieldValueExpression;
    using F = FunctionApplicationExpression;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    const std::string rootUuid = "a0000000-0000-4000-8000-000000000001";
    const std::string rootPath = "/" + rootUuid;
    const std::string sheetA = "a0000000-0000-4000-8000-00000000000a";
    const std::string sheetB = "a0000000-0000-4000-8000-00000000000b";
    const std::string pathA = rootPath + "/" + sheetA;
    const std::string pathB = rootPath + "/" + sheetB;

    /// A placed symbol `n`, at (n * 10, 20), with a record for each of `uses`:
    /// its path and reference.  Its Reference property is `reference`.
    struct Part {
        int n = 0;
        std::string reference;
        std::string value;
        std::vector<std::pair<std::string, std::string>> uses = {{rootPath, reference}};
    };

    std::string text(const Part& part) {
        const std::string x = std::to_string(part.n * 10);
        std::string out = "(symbol (lib_id \"Device:C\") (at " + x +
                          " 20 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) "
                          "(uuid \"e0000000-0000-4000-8000-0000000000" +
                          std::to_string(10 + part.n) + "\") (property \"Reference\" \"" + part.reference + "\" (at " + x + " 18 0) " + effects +
                          ") (property \"Value\" \"" + part.value + "\" (at " + x + " 22 0) " + effects + ")";
        if (!part.uses.empty()) {
            out += " (instances (project \"demo\"";
            for (const auto& [path, reference] : part.uses) {
                out += " (path \"" + path + "\" (reference \"" + reference + "\") (unit 1))";
            }
            out += ")";
            out += ")";
        }
        return out + ")";
    }

    std::string document(const std::vector<Part>& parts, const std::string& more = {}, const std::string& uuid = rootUuid) {
        std::string items;
        for (const Part& part : parts) {
            items += text(part);
        }
        return "(kicad_sch (version 20261015) (generator \"test\") (uuid \"" + uuid + "\") (paper \"A4\") (lib_symbols)" + items + more +
               " (sheet_instances (path \"/\" (page \"1\"))))";
    }

    qicad::Schematic parsed(const std::vector<Part>& parts) {
        auto result = qicad::Schematic::parse(document(parts));
        REQUIRE_OK(result);
        return std::move(*result);
    }

    /// A sheet symbol placing `file`, with a field Gain of `gain`.
    std::string sheet(const std::string& uuid, const std::string& name, const std::string& file, const std::string& page, const std::string& gain) {
        return "(sheet (at 10 10) (size 10 10) (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) (stroke (width 0) (type solid)) (fill (color 0 0 0 "
               "0)) (uuid \"" +
               uuid + "\") (property \"Sheetname\" \"" + name + "\" (at 10 9 0) " + effects + ") (property \"Sheetfile\" \"" + file + "\" (at 10 21 0) " +
               effects + ") (property \"Gain\" \"" + gain + "\" (at 10 22 0) " + effects + ") (instances (project \"demo\" (path \"" + rootPath +
               "\" (page \"" + page + "\")))))";
    }

    /// The four symbols of the user's example: C1 and C12 are 100nF, C3 10nF,
    /// and R1, not a capacitor, 100nF too.
    qicad::Schematic example() {
        return parsed({{1, "C1", "100nF"}, {2, "C12", "100nF"}, {3, "C3", "10nF"}, {4, "R1", "100nF"}});
    }

    const SymbolInstanceItem& symbolAt(const qicad::Schematic& schematic, std::size_t index) {
        return qicad::get<SymbolInstanceItem>(schematic.items()[index]);
    }

    /// The text of `symbol`'s property `name`, or "".
    std::string field(const SymbolInstanceItem& symbol, const std::string& name) {
        return SymbolUse(symbol).field(name, true);
    }

    /// The reference `symbol` records for the use at `path`.
    std::string recorded(const SymbolInstanceItem& symbol, const std::string& path) {
        for (const auto& project : symbol.instances) {
            for (const auto& instance : project.paths) {
                if (instance.path == path) {
                    return instance.reference.value_or("(none)");
                }
            }
        }
        return "(no record)";
    }

    /// The value of `expression`, text, for a symbol C1 with Value "v".
    std::string evaluated(const std::string& expression) {
        const auto transform = parseSymbolTransform("$(X) = " + expression);
        REQUIRE_OK(transform);
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        const auto value = evaluate(std::get<FieldTransform>(*transform).value, SymbolUse(symbolAt(schematic, 0)));
        REQUIRE_OK(value);
        return std::get<std::string>(*value);
    }

    /// The error evaluating `expression` gives, or "" if it gives none.
    std::string evaluationError(const std::string& expression) {
        const auto transform = parseSymbolTransform("$(X) = " + expression);
        REQUIRE_OK(transform);
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        const auto value = evaluate(std::get<FieldTransform>(*transform).value, SymbolUse(symbolAt(schematic, 0)));
        return value ? std::string() : value.error().message;
    }

    /// The error parsing `text` as a predicate gives, or "" if it gives none.
    std::string predicateError(const std::string& text) {
        const auto parsedPredicate = parseSymbolPredicate(text);
        return parsedPredicate ? std::string() : parsedPredicate.error().message;
    }

    std::string transformError(const std::string& text) {
        const auto parsedTransform = parseSymbolTransform(text);
        return parsedTransform ? std::string() : parsedTransform.error().message;
    }

    SymbolPredicate predicate(const std::string& text) {
        auto out = parseSymbolPredicate(text);
        REQUIRE_OK(out);
        return std::move(*out);
    }

    SymbolTransform transform(const std::string& text) {
        auto out = parseSymbolTransform(text);
        REQUIRE_OK(out);
        return std::move(*out);
    }

    /// A root with symbol 1 (R1), placing child.kicad_sch twice: as A (page 2,
    /// Gain 1) and B (page 3, Gain 2).  The child's symbol 11 has Value
    /// `${Gain}` and is X1 on A, X2 on B; its 12 is Y1 on both, recorded on A
    /// only.
    class Hierarchy {
    public:
        Hierarchy() {
            static int count = 0;
            _directory = fs::temp_directory_path() / ("qicad_symbols_test_" + std::to_string(count++));
            fs::remove_all(_directory);
            fs::create_directories(_directory);
            std::ofstream(childPath()) << document({{11, "X1", "${Gain}", {{pathA, "X1"}, {pathB, "X2"}}}, {12, "Y1", "fixed", {{pathA, "Y1"}}}}, {},
                                                   "b0000000-0000-4000-8000-000000000001");
            std::ofstream(path()) << document({{1, "R1", "10k"}},
                                              sheet(sheetA, "A", "child.kicad_sch", "2", "1") + sheet(sheetB, "B", "child.kicad_sch", "3", "2"));
            environment.projectPath = _directory / "demo.kicad_pro";
            environment.schematicPath = path();
            auto read = qicad::Schematic::read(path());
            REQUIRE_OK(read);
            schematic = std::move(*read);
        }

        ~Hierarchy() {
            std::error_code ignored;
            fs::remove_all(_directory, ignored);
        }

        Hierarchy(const Hierarchy&) = delete;
        Hierarchy& operator=(const Hierarchy&) = delete;

        fs::path path() const { return _directory / "demo.kicad_sch"; }

        fs::path childPath() const { return _directory / "child.kicad_sch"; }

        /// The child's document as the hierarchy now has it.
        std::shared_ptr<const qicad::Schematic> child() const {
            auto read = environment.schematicCache->get(childPath(), "demo");
            REQUIRE_OK(read);
            return *read;
        }

        SymbolScope files(std::vector<fs::path> paths, SymbolScope::Extent extent = SymbolScope::Extent::Files) const { return {extent, std::move(paths)}; }

        qicad::Schematic schematic;
        qicad::Environment environment;

    private:
        fs::path _directory;
    };

}  // namespace

// --- the text forms ----------------------------------------------------------------

TEST_CASE("symbol predicates are read into their structure") {
    const auto predicate = parseSymbolPredicate("$(Value) == '100nF' && $(Reference) ~~ 'C.*' && $(Reference) != 'C12'");
    REQUIRE_OK(predicate);
    const SymbolPredicate expected =
        F{"&&",
          {
              F{"==", {V{"Value"}, C{"100nF"}}},
              F{"~~", {V{"Reference"}, C{"C.*"}}},
              F{"!=", {V{"Reference"}, C{"C12"}}},
          }};
    CHECK(*predicate == expected);

    // The literal comparisons, longest operators first.
    const auto literal = parseSymbolPredicate("$(A) === '${X}' && $(B) !== 'y' && $(C) ~~~ '\\$\\{.*' && $(D) !~~ 'z' && $(E) !~ 'w'");
    REQUIRE_OK(literal);
    const SymbolPredicate stored =
        F{"&&",
          {
              F{"===", {V{"A"}, C{"${X}"}}},
              F{"!==", {V{"B"}, C{"y"}}},
              F{"~~~", {V{"C"}, C{"\\$\\{.*"}}},
              F{"!~~", {V{"D"}, C{"z"}}},
              F{"!~", {V{"E"}, C{"w"}}},
          }};
    CHECK(*literal == stored);

    // Either side is any text: a field, as stored too, or worked out.
    const auto computed = parseSymbolPredicate("$(A) != $$(B) || $(N) + 1 == 3 * 2");
    REQUIRE_OK(computed);
    const SymbolPredicate both = F{"||", {F{"!=", {V{"A"}, V{"B", true}}}, F{"==", {F{"+", {V{"N"}, C{"1"}}}, F{"*", {C{"3"}, C{"2"}}}}}}};
    CHECK(*computed == both);
}

TEST_CASE("symbol predicates bind comparisons before ! before && before ||") {
    const auto predicate = parseSymbolPredicate("$(A) == '1' || $(B) == \"2\" && !$(C) !~ 'x' || ($('D E') == 4.5 && !($(F) == -3))");
    REQUIRE_OK(predicate);
    const SymbolPredicate expected =
        F{"||",
          {
              F{"==", {V{"A"}, C{"1"}}},
              F{"&&", {F{"==", {V{"B"}, C{"2"}}}, F{"!", {F{"!~", {V{"C"}, C{"x"}}}}}}},
              F{"&&", {F{"==", {V{"D E"}, C{"4.5"}}}, F{"!", {F{"==", {V{"F"}, C{"-3"}}}}}}},
          }};
    CHECK(*predicate == expected);
}

TEST_CASE("symbol transforms are read into their structure") {
    const auto transform = parseSymbolTransform("[$(Value) = '1µF', $('Modification Count') = 1 + $('Modification Count'), $(Note) = $$(Value)]");
    REQUIRE_OK(transform);
    const SymbolTransform expected = MultiTransform{{
        FieldTransform{"Value", C{"1µF"}},
        FieldTransform{"Modification Count", F{"+", {C{"1"}, V{"Modification Count"}}}},
        FieldTransform{"Note", V{"Value", true}},
    }};
    CHECK(*transform == expected);

    // One change may leave its brackets off.
    const auto single = parseSymbolTransform("$(Footprint) = concat($(Footprint), \"_HandSolder\")");
    REQUIRE_OK(single);
    const SymbolTransform one = FieldTransform{"Footprint", F{"concat", {V{"Footprint"}, C{"_HandSolder"}}}};
    CHECK(*single == one);
}

TEST_CASE("symbol expressions bind * and / before + and -, left to right") {
    const SymbolExpression three = C{"3"};
    const SymbolExpression expected = F{"-", {F{"-", {C{"1"}, C{"2"}}}, F{"/", {F{"*", {three, F{"-", {V{"Y"}}}}}, C{"4"}}}}};
    CHECK(std::get<FieldTransform>(transform("$(X) = 1 - 2 - 3 * -$(Y) / 4")).value == expected);

    // A negative number is as written; a negated one is worked out.
    CHECK((std::get<FieldTransform>(transform("$(X) = -4.50")).value == SymbolExpression(C{"-4.50"})));
    CHECK((std::get<FieldTransform>(transform("$(X) = -(4.50)")).value == SymbolExpression(F{"-", {C{"4.50"}}})));
    CHECK_EQ(evaluated("-(4.50)"), std::string("-4.5"));
}

TEST_CASE("symbol expressions are text or true or false, and say which they take") {
    CHECK_EQ(predicateError("$(Value)"), std::string("at column 1: a predicate must be true or false, but $(Value) is text: compare it, with ==, !=, ~~ "
                                                     "or !~, or as stored ===, !==, ~~~ or !~~"));
    CHECK_EQ(predicateError("$(A) == 'x' && $(B)"), std::string("at column 16: && takes true or false, but $(B) is text"));
    CHECK_EQ(predicateError("!$(A)"), std::string("at column 2: ! takes true or false, but $(A) is text"));
    CHECK_EQ(predicateError("$(A) == 'x' == 'y'"), std::string("at column 1: == takes text, but $(A) == 'x' is true or false"));
    CHECK_EQ(predicateError("($(A) == 'x') + 1 == 2"), std::string("at column 1: + takes text, but ($(A) == 'x') is true or false"));
    CHECK_EQ(predicateError("concat($(A) == 'x') == 'true'"), std::string("at column 8: concat takes text, but $(A) == 'x' is true or false"));
    CHECK_EQ(transformError("$(A) = $(B) == 'x'"), std::string("at column 8: a field is set to text, but $(B) == 'x' is true or false"));
    CHECK(parseSymbolTransform("$(A) = !$(B)").error().code == qicad::ErrorCode::InvalidArgument);

    // Built by hand, they are checked too.
    CHECK(typeOf(F{"==", {C{"1"}, V{"A"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Boolean);
    CHECK(typeOf(F{"concat", {}}).value_or(SymbolValueType::Boolean) == SymbolValueType::Text);
    CHECK(typeOf(F{"&&", {}}).value_or(SymbolValueType::Text) == SymbolValueType::Boolean);
    const auto mixed = typeOf(F{"||", {F{"==", {C{"1"}, C{"1"}}}, C{"x"}}});
    REQUIRE(!mixed);
    CHECK(mixed.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(mixed.error().message, std::string("|| takes true or false, but argument 2 is text"));
    CHECK_EQ(typeOf(F{"!", {}}).error().message, std::string("! takes one argument, not 0"));
    CHECK_EQ(typeOf(F{"frob", {}}).error().message, std::string("there is no function frob: there is concat, besides the operators"));
    CHECK_EQ(compile(C{"x"}).error().message, std::string("a predicate must be true or false, but it is text"));

    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const auto answer = assignments(FieldTransform{"A", F{"==", {C{"1"}, C{"1"}}}}, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!answer);
    CHECK_EQ(answer.error().message, std::string("setting A: its value must be text, but it is true or false"));
    const auto truth = evaluate(F{"!", {F{"~~", {V{"Value"}, C{"w.*"}}}}}, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(truth);
    CHECK(*truth == SymbolValue(true));
}

TEST_CASE("symbol text forms say where they are wrong") {
    CHECK_EQ(predicateError("$(Value) = '10k'"),
             std::string("at column 10: expected an operator or the end (== compares; = sets a field, in a transform), found ="));
    CHECK_EQ(predicateError("$(Value) <> '10k'"), std::string("at column 10: unexpected <>"));
    CHECK_EQ(predicateError("$(Value) ~ '10k'"), std::string("at column 10: unexpected ~"));
    CHECK_EQ(predicateError("$(Value) == 10k"), std::string("at column 13: 10k is not a number: quote text, as '10k'"));
    // Fields are written $(...) everywhere.
    CHECK_EQ(predicateError("Value == '10k'"), std::string("at column 1: Value is not a value: a field's value is written $(Value), and text is quoted"));
    CHECK_EQ(predicateError("$(Value) == Footprint"),
             std::string("at column 13: Footprint is not a value: a field's value is written $(Footprint), and text is quoted"));
    // A quoted name is text, so this compares two texts, if pointlessly.
    CHECK(predicateError("'Value' == '10k'").empty());
    CHECK_EQ(predicateError("$Value == 'x'"), std::string("at column 2: expected ( after $, found Value"));
    CHECK_EQ(predicateError("($(Value) == '1'"), std::string("at column 17: expected an operator or ), found the end"));
    CHECK_EQ(predicateError("$(Value) == 'open"), std::string("at column 13: the string is not closed with '"));
    CHECK_EQ(predicateError("$('') == 'x'"), std::string("at column 3: a field name cannot be empty"));
    // Columns count characters, not bytes.
    CHECK_EQ(predicateError("$(Value) == 'µ' $(Value)"), std::string("at column 17: expected an operator or the end, found $"));

    CHECK_EQ(transformError("$(Value) == '1'"), std::string("at column 10: expected = (== compares), found =="));
    CHECK_EQ(transformError("Value = '1'"), std::string("at column 1: a field to set is written $(Value), not Value"));
    CHECK_EQ(transformError("'Modification Count' = 1"),
             std::string("at column 1: a field to set is written $('Modification Count'), not 'Modification Count'"));
    CHECK_EQ(transformError("$$(A) = 1"),
             std::string("at column 1: a field to set is written $(...): $$(...) only reads one as stored, and every field is set as stored"));
    CHECK_EQ(transformError("$(Value) = Footprint"),
             std::string("at column 12: Footprint is not a value: a field's value is written $(Footprint), and text is quoted"));
    CHECK_EQ(transformError("$(Value) = frob(1)"), std::string("at column 12: there is no function frob: there is concat, besides the operators"));
    CHECK_EQ(transformError("$(Value) = '1', $(B) = '2'"), std::string("at column 15: expected the end (a list of changes is bracketed), found ,"));
    CHECK_EQ(transformError("[]"), std::string("at column 2: expected $(FIELD), the field to set, found ]"));
    CHECK_EQ(transformError("[$(A) = 1"), std::string("at column 10: expected , or ], found the end"));
    CHECK_EQ(transformError("$(A) = 1 +"),
             std::string("at column 11: expected a value: a quoted string, a number, $(FIELD), $$(FIELD), a function or (, found the end"));
    CHECK_EQ(transformError("$(A) = $$A"), std::string("at column 10: expected ( after $$, found A"));
    const auto twice = parseSymbolTransform("[$(A) = 1, $(B) = $(A), $(A) = 2]");
    REQUIRE(!twice);
    CHECK(twice.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(twice.error().message, std::string("at column 25: A is set twice: every change reads the symbol as it was, so set each field once"));

    // A backslash stands for the quote or a backslash after it; others are kept.
    CHECK_EQ(evaluated("'it\\'s'"), std::string("it's"));
    CHECK_EQ(evaluated("'a\\\\b'"), std::string("a\\b"));
    CHECK_EQ(evaluated("'C\\d+\\.'"), std::string("C\\d+\\."));
    CHECK_EQ(evaluated("\"say \\\"hi\\\" \\'\""), std::string("say \"hi\" \\'"));
}

// --- evaluating ----------------------------------------------------------------------

TEST_CASE("symbol expressions do arithmetic on text") {
    CHECK_EQ(evaluated("1 + 2 * -3"), std::string("-5"));
    CHECK_EQ(evaluated("7 / 2"), std::string("3.5"));
    CHECK_EQ(evaluated("6 / 3"), std::string("2"));
    CHECK_EQ(evaluated("0.1 + 0.2"), std::string("0.30000000000000004"));
    CHECK_EQ(evaluated("1e3 + 1"), std::string("1001"));
    CHECK_EQ(evaluated("999999 + 1"), std::string("1000000"));
    CHECK_EQ(evaluated("2.5 * 2"), std::string("5"));
    CHECK_EQ(evaluated("'-0' * 1"), std::string("0"));
    CHECK_EQ(evaluated("9007199254740993 + 0"), std::string("9007199254740993"));  // past a double's exact integers
    CHECK_EQ(evaluated("1e300 * 10"), std::string("1e+301"));
    // A field the symbol does not have is empty, and so 0.
    CHECK_EQ(evaluated("$(Count) + 1"), std::string("1"));
    CHECK_EQ(evaluated("$(Count)"), std::string());
    CHECK_EQ(evaluated("concat($(Reference), '-', $(Value), 2)"), std::string("C1-v2"));
    CHECK_EQ(evaluated("concat()"), std::string());

    CHECK_EQ(evaluationError("$(Value) + 1"), std::string("+ takes numbers, and 'v' is not one"));
    CHECK_EQ(evaluationError("'inf' + 1"), std::string("+ takes numbers, and 'inf' is not one"));
    CHECK_EQ(evaluationError("1 / 0"), std::string("'1' / '0' divides by zero"));
    CHECK_EQ(evaluationError("1 / ''"), std::string("'1' / '' divides by zero"));
    CHECK_EQ(evaluationError("1e300 * 1e10"), std::string("'1e300' * '1e10' is too large to be written"));
}

TEST_CASE("structured symbol expressions are checked as they are applied") {
    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const SymbolExpression wrong = F{"*", {C{"1"}}};
    const auto value = evaluate(wrong, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!value);
    CHECK(value.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(value.error().message, std::string("* takes two arguments, not 1"));
}

TEST_CASE("symbol predicates compare text") {
    const qicad::Schematic schematic = example();
    const auto check = [&](const std::string& text, std::size_t index) {
        const auto passes = matches(predicate(text), SymbolUse(symbolAt(schematic, index)));
        REQUIRE_OK(passes);
        return *passes;
    };
    CHECK(check("$(Reference) ~~ 'C.*'", 1));
    CHECK(!check("$(Reference) ~~ 'C1'", 1));  // the whole value must match
    CHECK(check("$(Reference) !~ 'C1'", 1));
    CHECK(check("$(Reference) ~~ 'C\\d+'", 1));
    CHECK(check("$(Value) != '10nF'", 0));
    CHECK(check("$(Missing) == ''", 0));
    CHECK(!check("$(Missing) ~~ '.+'", 0));
    CHECK(check("!($(Value) == '100nF') || $(Reference) == 'C1'", 0));
    CHECK(check("!$(Value) == '10nF'", 0));
    // Fields with fields, and with what is worked out.
    CHECK(check("$(Reference) == concat('C', 6 * 2)", 1));
    CHECK(!check("$(Reference) == $(Value)", 1));
    CHECK(check("$(Reference) ~~ concat('[', 'C', ']', '\\d+')", 1));
    CHECK(check("concat($(Reference), $(Value)) == 'C12100nF'", 1));

    // && and || look no further than they need, and give up when what they
    // need cannot be worked out.
    CHECK(!check("$(Value) == 'x' && $(Value) + 1 == 2", 0));
    CHECK(check("$(Value) == '100nF' || $(Value) + 1 == 2", 0));
    const auto failing = matches(predicate("$(Value) == '100nF' && $(Value) + 1 == 2"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!failing);
    CHECK_EQ(failing.error().message, std::string("+ takes numbers, and '100nF' is not one"));

    // A pattern is compiled once when it is written, else when it is worked out.
    const auto bad = compile(F{"~~", {V{"Value"}, C{"(unclosed"}}});
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
    const auto test = compile(predicate("$(Reference) ~~ concat('(', $(Value))"));
    REQUIRE_OK(test);
    const auto badLater = (*test)(SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!badLater);
    CHECK(badLater.error().code == qicad::ErrorCode::InvalidValue);
    CHECK(badLater.error().message.starts_with("'(100nF' is not a regular expression"));

    CHECK(matches(F{"&&", {}}, SymbolUse(symbolAt(schematic, 0))).value_or(false));
    CHECK(!matches(F{"||", {}}, SymbolUse(symbolAt(schematic, 0))).value_or(true));
}

TEST_CASE("a symbol's fields are read expanded on a use, or as stored") {
    const qicad::Schematic schematic = parsed({{1, "C1", "${CAP}", {{rootPath + "/a", "C1"}, {rootPath + "/b", "C101"}}}, {2, "C2", "${CAP} ${UNSET}", {}}});
    qicad::Environment environment;
    environment.textVariables.push_back({{"CAP", "100nF"}});
    environment.schematic = &schematic;
    const SymbolUse onA(symbolAt(schematic, 0), rootPath + "/a", "demo", &environment);
    const SymbolUse onB(symbolAt(schematic, 0), rootPath + "/b", "demo", &environment);
    CHECK_EQ(onA.field("Value"), std::string("100nF"));
    CHECK_EQ(onA.field("Value", true), std::string("${CAP}"));
    // Each use's Reference is its own; without a sheet path, the property's.
    CHECK_EQ(onA.field("Reference"), std::string("C1"));
    CHECK_EQ(onB.field("Reference", true), std::string("C101"));
    CHECK_EQ(SymbolUse(symbolAt(schematic, 0)).field("Reference"), std::string("C1"));
    CHECK_EQ(SymbolUse(symbolAt(schematic, 0)).field("Value"), std::string("${CAP}"));  // nothing to expand with

    const auto check = [](const std::string& text, const SymbolUse& use) {
        const auto passes = matches(predicate(text), use);
        REQUIRE_OK(passes);
        return *passes;
    };
    CHECK(check("$(Value) == '100nF'", onA));
    CHECK(!check("$(Value) === '100nF'", onA));
    CHECK(check("$(Value) === '${CAP}'", onA));
    CHECK(check("$$(Value) == '${CAP}'", onA));
    CHECK(check("$(Value) !== '100nF'", onA));
    CHECK(check("$(Value) ~~~ '\\$\\{CAP\\}'", onA));
    CHECK(check("$(Value) !~~ '1.*'", onA));
    CHECK(check("$(Reference) == 'C101'", onB));
    CHECK(!check("$(Reference) == 'C101'", onA));
    // A literal comparison reads every field in either side as stored.
    CHECK(!check("$(Value) == $$(Value)", onA));
    CHECK(check("$(Value) === $$(Value)", onA));
    CHECK(check("concat($(Value), '!') === '${CAP}!'", onA));
    CHECK(check("$(Value) == '100nF' && $(Value) === '${CAP}'", onA));

    const auto expanded = evaluate(V{"Value"}, onA);
    const auto stored = evaluate(V{"Value", true}, onA);
    REQUIRE_OK(expanded);
    REQUIRE_OK(stored);
    CHECK_EQ(std::get<std::string>(*expanded), std::string("100nF"));
    CHECK_EQ(std::get<std::string>(*stored), std::string("${CAP}"));
}

TEST_CASE("every change a transform makes reads the symbol as it was") {
    const qicad::Schematic schematic = parsed({{1, "C1", "1"}});
    const SymbolUse use(symbolAt(schematic, 0));
    const auto swapped = transformed(transform("[$(Value) = $(Reference), $(Reference) = $(Value), $(Count) = $(Value) + 1]"), use);
    REQUIRE_OK(swapped);
    CHECK_EQ(field(*swapped, "Value"), std::string("C1"));
    CHECK_EQ(field(*swapped, "Reference"), std::string("1"));
    CHECK_EQ(field(*swapped, "Count"), std::string("2"));

    const auto made = assignments(transform("[$(B) = 1, $(A) = $(B)]"), use);
    REQUIRE_OK(made);
    CHECK((*made == std::vector<FieldAssignment>{{"B", "1"}, {"A", ""}}));

    // Built by hand, a field set twice or with no name is refused as it is applied.
    const auto twice = assignments(MultiTransform{{FieldTransform{"A", C{"1"}}, FieldTransform{"A", C{"2"}}}}, use);
    REQUIRE(!twice);
    CHECK_EQ(twice.error().message, std::string("A is set twice: every change reads the symbol as it was, so set each field once"));
    const auto unnamed = transformed(FieldTransform{"", C{"1"}}, use);
    REQUIRE(!unnamed);
    CHECK(unnamed.error().code == qicad::ErrorCode::InvalidArgument);
    const auto failing = transformed(transform("[$(A) = 1, $(B) = $(Value) / 0]"), use);
    REQUIRE(!failing);
    CHECK_EQ(failing.error().message, std::string("setting B: '1' / '0' divides by zero"));
}

TEST_CASE("setting a symbol's Reference on a use sets that use's") {
    const qicad::Schematic schematic = parsed({{1, "C1", "1"}, {2, "C2", "2", {{rootPath + "/a", "C2"}, {rootPath + "/b", "C102"}}}, {3, "C3", "3", {}}});
    const SymbolTransform rename = transform("$(Reference) = concat('C', $(Value) + 10)");

    // With one use, the record and the property.
    const auto one = transformed(rename, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(one);
    CHECK_EQ(field(*one, "Reference"), std::string("C11"));
    CHECK_EQ(recorded(*one, rootPath), std::string("C11"));
    const auto none = transformed(rename, SymbolUse(symbolAt(schematic, 2)));
    REQUIRE_OK(none);
    CHECK_EQ(field(*none, "Reference"), std::string("C13"));

    // With several, the use given, and not the property, which may be another's.
    const auto onB = transformed(rename, SymbolUse(symbolAt(schematic, 1), rootPath + "/b", "demo"));
    REQUIRE_OK(onB);
    CHECK_EQ(recorded(*onB, rootPath + "/b"), std::string("C12"));
    CHECK_EQ(recorded(*onB, rootPath + "/a"), std::string("C2"));
    CHECK_EQ(field(*onB, "Reference"), std::string("C2"));
    // A use not recorded is recorded, beside the others.
    const auto onC = transformed(rename, SymbolUse(symbolAt(schematic, 1), rootPath + "/c", "demo"));
    REQUIRE_OK(onC);
    CHECK_EQ(recorded(*onC, rootPath + "/c"), std::string("C12"));
    CHECK_EQ(onC->instances.size(), std::size_t{1});
    // No use given, there is no telling which.
    const auto unknown = transformed(rename, SymbolUse(symbolAt(schematic, 1)));
    REQUIRE(!unknown);
    CHECK(unknown.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK(unknown.error().message.starts_with("setting Reference: the symbol records 2 uses of its sheet"));
}

// --- one document --------------------------------------------------------------------

TEST_CASE("filterSymbols finds placed symbols as it is walked") {
    const qicad::Schematic schematic = example();
    std::size_t tested = 0;
    const qicad::Schematic::SymbolRange chosen = schematic.filterSymbols([&tested](const SymbolInstanceItem& symbol) {
        ++tested;
        return field(symbol, "Value") == "100nF";
    });
    CHECK_EQ(tested, std::size_t{1});  // only as far as the first
    std::vector<const SymbolInstanceItem*> found;
    for (const SymbolInstanceItem& symbol : chosen) {
        found.push_back(&symbol);
    }
    CHECK((found == std::vector<const SymbolInstanceItem*>{&symbolAt(schematic, 0), &symbolAt(schematic, 1), &symbolAt(schematic, 3)}));
    CHECK_EQ(chosen.size(), std::size_t{3});
    CHECK(!chosen.empty());
    CHECK(schematic.filterSymbols([](const SymbolInstanceItem& /*symbol*/) { return false; }).empty());
    static_assert(std::ranges::forward_range<qicad::Schematic::SymbolRange>);
}

TEST_CASE("mapSymbols replaces the symbols given in one transaction") {
    qicad::Schematic schematic = example();
    std::vector<std::string> seen;
    // C3 is given twice and counted once; it is left as it is, so not changed.
    const std::vector<std::size_t> order = {2, 0, 2, 1};
    const auto given = order | std::views::transform([&schematic](std::size_t index) -> const SymbolInstanceItem& { return symbolAt(schematic, index); });
    const qicad::ItemId first = schematic.itemIds()[0];
    const auto changed = schematic.mapSymbols(
        [&seen](const SymbolInstanceItem& symbol) {
            seen.push_back(field(symbol, "Reference"));
            SymbolInstanceItem out = symbol;
            if (field(symbol, "Value") == "100nF") {
                out.doNotPopulate = true;
            }
            return out;
        },
        given);
    REQUIRE_OK(changed);
    CHECK_EQ(*changed, std::size_t{2});
    CHECK(seen == std::vector<std::string>({"C3", "C1", "C12"}));
    CHECK(symbolAt(schematic, 0).doNotPopulate);
    CHECK(symbolAt(schematic, 1).doNotPopulate);
    CHECK(!symbolAt(schematic, 2).doNotPopulate);
    CHECK(!symbolAt(schematic, 3).doNotPopulate);  // R1 was not given
    CHECK_EQ(schematic.undoName().value_or(""), std::string("Modify symbols"));
    CHECK(schematic.itemIds()[0] == first);  // identifiers are kept

    REQUIRE(schematic.undo());
    CHECK(!symbolAt(schematic, 0).doNotPopulate);
    CHECK(!schematic.canUndo());

    // What filterSymbols() gives, mapSymbols() takes.
    const auto marked = schematic.mapSymbols(
        [](const SymbolInstanceItem& symbol) {
            SymbolInstanceItem out = symbol;
            out.doNotPopulate = true;
            return out;
        },
        schematic.filterSymbols([](const SymbolInstanceItem& symbol) { return field(symbol, "Reference").starts_with("C1"); }));
    REQUIRE_OK(marked);
    CHECK_EQ(*marked, std::size_t{2});
    CHECK(symbolAt(schematic, 1).doNotPopulate);
    CHECK(!symbolAt(schematic, 2).doNotPopulate);
}

TEST_CASE("mapSymbols changes nothing when given what is not its own placed symbol") {
    qicad::Schematic schematic = example();
    const qicad::Schematic other = example();
    const auto changed = schematic.mapSymbols([](const SymbolInstanceItem& symbol) { return symbol; },
                                              other.filterSymbols([](const SymbolInstanceItem& /*symbol*/) { return true; }));
    REQUIRE(!changed);
    CHECK(changed.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(changed.error().message, std::string("C1 is not a placed symbol of this schematic (a copy of one is not)"));
    CHECK(!schematic.canUndo());

    // With nothing changed by the function, nothing is recorded.
    const auto unchanged = schematic.mapSymbols([](const SymbolInstanceItem& symbol) { return symbol; });
    REQUIRE_OK(unchanged);
    CHECK_EQ(*unchanged, std::size_t{0});
    CHECK(!schematic.canUndo());
}

// --- across a project ----------------------------------------------------------------

TEST_CASE("modifySymbols changes the fields of the symbols chosen") {
    qicad::Schematic schematic = example();
    const SymbolTransform count = transform("[$(Value) = '1µF', $('Modification Count') = 1 + $('Modification Count')]");
    const auto report = schematic.modifySymbols({}, predicate("$(Value) == '100nF' && $(Reference) ~~ 'C.*' && $(Reference) != 'C12'"), count);
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{1});
    CHECK_EQ(report->changed, std::size_t{1});
    CHECK(report->sheets.empty());
    REQUIRE(report->changes.size() == 2);
    const FieldChange expected{std::nullopt, symbolAt(schematic, 0).uuid(), rootPath, "/", "C1", "Value", "100nF", "1µF"};
    CHECK(report->changes[0] == expected);
    CHECK_EQ(report->changes[1].field, std::string("Modification Count"));
    CHECK(!report->changes[1].before);
    CHECK_EQ(report->changes[1].after, std::string("1"));
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("1µF"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Value"), std::string("100nF"));
    CHECK_EQ(field(symbolAt(schematic, 3), "Value"), std::string("100nF"));
    CHECK_EQ(schematic.undoName().value_or(""), std::string("Modify symbols"));

    // The new field is hidden, at the symbol, in the default font.
    const Property& added = symbolAt(schematic, 0).properties.back();
    CHECK_EQ(added.name, std::string("Modification Count"));
    CHECK(added.hide == std::optional<bool>(true));
    CHECK(added.position.position == symbolAt(schematic, 0).position().position);
    CHECK(added.text.font.height == std::optional<double>(1.27));

    // It counts on, and is written and read back.
    REQUIRE_OK(schematic.modifySymbols({}, predicate("$(Reference) == 'C1'"), count));
    CHECK_EQ(field(symbolAt(schematic, 0), "Modification Count"), std::string("2"));
    const auto written = schematic.serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(property \"Modification Count\" \"2\" (at 10 20 0) (hide yes) (effects (font (size 1.27 1.27))))") != std::string::npos);
    const auto reread = qicad::Schematic::parse(*written);
    REQUIRE_OK(reread);
    CHECK(reread->items() == schematic.items());

    // Nothing chosen, nothing changed.
    const auto none = schematic.modifySymbols({}, predicate("$(Value) == 'nothing'"), count);
    REQUIRE_OK(none);
    CHECK_EQ(none->matched, std::size_t{0});
    REQUIRE(schematic.undo());
    CHECK_EQ(field(symbolAt(schematic, 0), "Modification Count"), std::string("1"));
}

TEST_CASE("modifySymbols reads text variables expanded") {
    qicad::Schematic schematic = parsed({{1, "C1", "${CAP}"}, {2, "C2", "100nF"}, {3, "C3", "${OTHER}"}});
    const auto project = qicad::Project::parse(R"({"text_variables": {"CAP": "100nF", "OTHER": "1nF"}})");
    REQUIRE_OK(project);
    qicad::Environment environment;
    environment.project = &*project;
    const auto expanded = schematic.modifySymbols(environment, predicate("$(Value) == '100nF'"), transform("$(Note) = concat($(Value), '/', $$(Value))"));
    REQUIRE_OK(expanded);
    CHECK_EQ(expanded->matched, std::size_t{2});
    CHECK_EQ(field(symbolAt(schematic, 0), "Note"), std::string("100nF/${CAP}"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Note"), std::string("100nF/100nF"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Note"), std::string());

    const auto literal = schematic.modifySymbols(environment, predicate("$(Value) ~~~ '\\$\\{.*\\}'"), transform("$(Value) = '10nF'"));
    REQUIRE_OK(literal);
    CHECK_EQ(literal->changed, std::size_t{2});
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("10nF"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Value"), std::string("100nF"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Value"), std::string("10nF"));
}

TEST_CASE("modifySymbols changes nothing when a symbol cannot be changed") {
    qicad::Schematic schematic = parsed({{1, "C1", "1"}, {2, "C2", "two"}, {3, "C3", "3"}});
    const auto changed = schematic.modifySymbols({}, F{"&&", {}}, transform("$(Value) = $(Value) * 2"));
    REQUIRE(!changed);
    CHECK_EQ(changed.error().message, std::string("C2 on /: setting Value: * takes numbers, and 'two' is not one"));
    CHECK(!schematic.canUndo());
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("1"));

    const auto badPattern = schematic.modifySymbols({}, F{"~~", {V{"Value"}, C{"["}}}, transform("$(Value) = 1"));
    REQUIRE(!badPattern);
    CHECK(badPattern.error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("modifySymbols looks at each use of a sheet") {
    Hierarchy project;
    const auto passed = project.schematic.modifySymbols(project.environment, predicate("$(Value) == '2'"), transform("$(Reference) = concat('G', $(Value))"),
                                                        project.files({project.childPath()}));
    REQUIRE_OK(passed);
    CHECK_EQ(passed->matched, std::size_t{1});
    REQUIRE(passed->changes.size() == 1);
    CHECK_EQ(passed->changes[0].sheetName, std::string("/B/"));
    CHECK_EQ(passed->changes[0].reference, std::string("X2"));
    CHECK(passed->changes[0].file && fs::equivalent(*passed->changes[0].file, project.childPath()));
    REQUIRE(passed->sheets.size() == 1);
    CHECK(!project.schematic.canUndo());  // the root has nothing in scope
    const SymbolInstanceItem& x = symbolAt(*project.child(), 0);
    CHECK_EQ(recorded(x, pathA), std::string("X1"));
    CHECK_EQ(recorded(x, pathB), std::string("G2"));
    CHECK_EQ(field(x, "Reference"), std::string("X1"));  // A's, first by page number

    // Y1 is recorded on A only: once a reference changes, every use is.
    const auto renamed = project.schematic.modifySymbols(project.environment, predicate("$(Reference) == 'Y1'"), transform("$(Reference) = 'Z9'"),
                                                         project.files({project.childPath()}));
    REQUIRE_OK(renamed);
    CHECK_EQ(renamed->changes.size(), std::size_t{2});
    const SymbolInstanceItem& y = symbolAt(*project.child(), 1);
    CHECK_EQ(recorded(y, pathA), std::string("Z9"));
    CHECK_EQ(recorded(y, pathB), std::string("Z9"));
    CHECK_EQ(field(y, "Reference"), std::string("Z9"));
}

TEST_CASE("modifySymbols refuses to give a shared field two values") {
    Hierarchy project;
    const auto clash = project.schematic.modifySymbols(project.environment, predicate("$(Reference) ~~ 'X.*'"), transform("$(Note) = $(Value)"),
                                                       project.files({project.childPath()}));
    REQUIRE(!clash);
    CHECK(clash.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(clash.error().message, std::string("X1: Note would be '1' on /A/ and '2' on /B/, but it is one field, shared by every use of the sheet"));
    CHECK_EQ(field(symbolAt(*project.child(), 0), "Note"), std::string());

    // As stored, they agree.
    const auto stored = project.schematic.modifySymbols(project.environment, predicate("$(Reference) ~~ 'X.*'"), transform("$(Note) = $$(Value)"),
                                                        project.files({project.childPath()}));
    REQUIRE_OK(stored);
    CHECK_EQ(stored->changes.size(), std::size_t{1});
    CHECK_EQ(stored->changes[0].sheetName, std::string("/A/"));
    CHECK_EQ(field(symbolAt(*project.child(), 0), "Note"), std::string("${Gain}"));
}

TEST_CASE("modifySymbols takes the files, the hierarchy below them, or the project") {
    const SymbolPredicate all = F{"&&", {}};
    const SymbolTransform mark = transform("$(Mark) = 'yes'");
    {
        Hierarchy project;
        const auto root = project.schematic.modifySymbols(project.environment, all, mark);
        REQUIRE_OK(root);
        CHECK_EQ(root->changed, std::size_t{1});
        CHECK(root->sheets.empty());
        CHECK_EQ(field(symbolAt(project.schematic, 0), "Mark"), std::string("yes"));
    }
    {
        Hierarchy project;
        const auto below = project.schematic.modifySymbols(project.environment, all, mark, project.files({project.path()}, SymbolScope::Extent::Hierarchy));
        REQUIRE_OK(below);
        CHECK_EQ(below->changed, std::size_t{3});
        CHECK_EQ(below->sheets.size(), std::size_t{1});
        CHECK_EQ(field(symbolAt(*project.child(), 1), "Mark"), std::string("yes"));
        CHECK(project.schematic.canUndo());
    }
    {
        Hierarchy project;
        const auto everything = project.schematic.modifySymbols(project.environment, all, mark, {SymbolScope::Extent::Project, {}});
        REQUIRE_OK(everything);
        CHECK_EQ(everything->changed, std::size_t{3});
        // The child's symbols, used twice, are each counted once.
        CHECK_EQ(everything->changes.size(), std::size_t{3});
    }
    {
        Hierarchy project;
        const auto nowhere = project.schematic.modifySymbols(project.environment, all, mark, project.files({project.path().parent_path() / "other.kicad_sch"}));
        REQUIRE(!nowhere);
        CHECK(nowhere.error().code == qicad::ErrorCode::InvalidArgument);
        CHECK(nowhere.error().message.ends_with("other.kicad_sch is not a sheet of the project"));
    }
}
