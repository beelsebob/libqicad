/// @file
/// Choosing placed symbols and changing their fields: Schematic::filterSymbols(),
/// mapSymbols() and modifyItems(), the expressions and transforms, their
/// types, and their text forms.
#include <cmath>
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
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SymbolModification.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using namespace qicad::schematic;
    using C = ConstantExpression;
    using V = FieldValueExpression;
    using F = FunctionApplicationExpression;
    using P = ParameterExpression;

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

    /// `value` as text, as a field set to it would be.
    std::string shown(const SymbolValue& value) {
        if (const auto* text = std::get_if<std::string>(&value)) {
            return *text;
        }
        if (const auto* number = std::get_if<Number>(&value)) {
            return numberString(*number);
        }
        if (const auto* array = qicad::getIf<SymbolArray>(&value)) {
            std::string out = "[";
            for (const auto& element : array->elements) {
                out += (out.size() == 1 ? "" : ", ") + shown(element);
            }
            return out + "]";
        }
        if (const auto* function = qicad::getIf<SymbolFunction>(&value)) {
            std::string out = "{";
            for (const auto& parameter : function->parameters) {
                out += (out.size() == 1 ? "" : ", ") + parameter;
            }
            return out + " -> ...}";
        }
        if (std::holds_alternative<SymbolNull>(value)) {
            return "null";
        }
        return std::get<bool>(value) ? "true" : "false";
    }

    /// The expression the transform `X = EXPRESSION` sets X to.
    SymbolExpression transformValue(const std::string& expression) {
        const auto transform = parseSymbolTransform("X = " + expression);
        REQUIRE_OK(transform);
        return std::get<FieldTransform>(*transform).value;
    }

    /// The expression `text`, of any type, as a transform reads it.
    SymbolExpression expressionOf(const std::string& text) {
        // Behind `if`, which a field may be set to whatever its values' types.
        const SymbolExpression chosen = transformValue("1 if true else (" + text + ")");
        return qicad::get<FunctionApplicationExpression>(chosen).arguments[2];
    }

    /// The value of `expression` for a symbol C1 with Value "v".
    SymbolValue valueOf(const std::string& expression) {
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        auto value = evaluate(expressionOf(expression), SymbolUse(symbolAt(schematic, 0)));
        REQUIRE_OK(value);
        return std::move(*value);
    }

    /// That value as text.
    std::string evaluated(const std::string& expression) {
        return shown(valueOf(expression));
    }

    /// The error evaluating `expression` gives, or "" if it gives none.
    std::string evaluationError(const std::string& expression) {
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        const auto value = evaluate(expressionOf(expression), SymbolUse(symbolAt(schematic, 0)));
        return value ? std::string() : value.error().message;
    }

    /// Whether predicate `text` passes a symbol C1 with Value "v".
    bool truth(const std::string& text) {
        const auto read = parseSymbolPredicate(text);
        REQUIRE_OK(read);
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        const auto passes = matches(*read, SymbolUse(symbolAt(schematic, 0)));
        REQUIRE_OK(passes);
        return *passes;
    }

    /// The error testing that gives, or "" if it gives none.
    std::string truthError(const std::string& text) {
        const auto read = parseSymbolPredicate(text);
        REQUIRE_OK(read);
        const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
        const auto passes = matches(*read, SymbolUse(symbolAt(schematic, 0)));
        return passes ? std::string() : passes.error().message;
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

    constexpr const char* childUuid = "b0000000-0000-4000-8000-000000000001";

    /// The document of `parts`, as document() makes it, each a two-pin
    /// resistor `L:R`, its pin 1 2.54 left of where it is placed and pin 2
    /// 2.54 right (so at (n * 10 - 2.54, 20) and (n * 10 + 2.54, 20)), with
    /// `more` besides.
    std::string wired(const std::vector<Part>& parts, const std::string& more, const std::string& uuid = rootUuid) {
        const std::string font = effects;
        const std::string library =
            "(lib_symbols (symbol \"L:R\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (symbol \"R_1_1\""
            " (pin passive line (at -2.54 0 0) (length 1) (name \"\" " +
            font + ") (number \"1\" " + font + ")) (pin passive line (at 2.54 0 180) (length 1) (name \"\" " + font + ") (number \"2\" " + font + ")))))";
        std::string out = document(parts, more, uuid);
        out.replace(out.find("(lib_symbols)"), std::string_view("(lib_symbols)").size(), library);
        for (std::size_t at = out.find("Device:C"); at != std::string::npos; at = out.find("Device:C", at)) {
            out.replace(at, std::string_view("Device:C").size(), "L:R");
        }
        return out;
    }

    /// A UUID for a wire or label, each different.
    std::string nextUuid() {
        static long long count = 0;
        return "(uuid \"f0000000-0000-4000-8000-" + std::to_string(100000000000LL + ++count) + "\")";
    }

    /// A wire from (x0, y) to (x1, y).
    std::string wire(const std::string& x0, const std::string& x1, const std::string& y = "20") {
        return "(wire (pts (xy " + x0 + " " + y + ") (xy " + x1 + " " + y + ")) (stroke (width 0) (type default)) " + nextUuid() + ")";
    }

    /// A label of `kind` (label or global_label) reading `text`, at (x, y).
    std::string label(const std::string& kind, const std::string& text, const std::string& x, const std::string& y = "20") {
        return "(" + kind + " \"" + text + "\"" + (kind == "global_label" ? " (shape input)" : "") + " (at " + x + " " + y + " 0) " + effects + " " +
               nextUuid() + ")";
    }

    /// A root with symbol 1 (R1), placing child.kicad_sch twice: as A (page 2,
    /// Gain 1) and B (page 3, Gain 2).  The child's symbol 11 has Value
    /// `${Gain}` and is X1 on A, X2 on B; its 12 is Y1 on both, recorded on A
    /// only.  Or the child is `child`, if that is given.
    class Hierarchy {
    public:
        explicit Hierarchy(const std::string& child = {}) {
            static int count = 0;
            _directory = fs::temp_directory_path() / ("qicad_symbols_test_" + std::to_string(count++));
            fs::remove_all(_directory);
            fs::create_directories(_directory);
            std::ofstream(childPath()) << (child.empty()
                                               ? document({{11, "X1", "${Gain}", {{pathA, "X1"}, {pathB, "X2"}}}, {12, "Y1", "fixed", {{pathA, "Y1"}}}}, {},
                                                          childUuid)
                                               : child);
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

        ItemScope files(std::vector<fs::path> paths, ItemScope::Extent extent = ItemScope::Extent::Files) const { return {extent, std::move(paths)}; }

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

    // Either side is any value: a field, as stored too, or worked out.
    const auto computed = parseSymbolPredicate("$(A) != $$(B) || number($(N)) + 1 >= 3 * 2 || true");
    REQUIRE_OK(computed);
    const SymbolPredicate both =
        F{"||", {F{"!=", {V{"A"}, V{"B", true}}}, F{">=", {F{"+", {F{"number", {V{"N"}}}, C{1.0}}}, F{"*", {C{3.0}, C{2.0}}}}}, C{true}}};
    CHECK(*computed == both);
}

TEST_CASE("symbol expressions bind ! and - tightest, and if loosest") {
    const auto tight = parseSymbolPredicate("!$(A) == 'x'");
    REQUIRE_OK(tight);
    CHECK(*tight == SymbolPredicate(F{"==", {F{"!", {V{"A"}}}, C{"x"}}}));

    const auto predicate = parseSymbolPredicate("$(A) == '1' || $(B) == \"2\" && !$(C) || !($(D) == 4.5)");
    REQUIRE_OK(predicate);
    const SymbolPredicate expected =
        F{"||",
          {
              F{"==", {V{"A"}, C{"1"}}},
              F{"&&", {F{"==", {V{"B"}, C{"2"}}}, F{"!", {V{"C"}}}}},
              F{"!", {F{"==", {V{"D"}, C{4.5}}}}},
          }};
    CHECK(*predicate == expected);

    // ++ is looser than + and -, which are looser than * and /, left to right.
    const auto joined = parseSymbolPredicate("'a' ++ 1 - 2 - 3 * -number($(Y)) / 4 ++ $(B) == 'x'");
    REQUIRE_OK(joined);
    const SymbolExpression three = C{3.0};
    const SymbolExpression sum = F{"-", {F{"-", {C{1.0}, C{2.0}}}, F{"/", {F{"*", {three, F{"-", {F{"number", {V{"Y"}}}}}}}, C{4.0}}}}};
    CHECK(*joined == SymbolPredicate(F{"==", {F{"++", {C{"a"}, sum, V{"B"}}}, C{"x"}}}));

    // `X if C else Y`, whose Y may be another; X and C are as loose as ||.
    const auto chosen = transform("Note = 'a' if $(A) == '1' else 'b' if $(B) || $(C) else 'c'");
    const SymbolExpression conditional = F{"if", {F{"==", {V{"A"}, C{"1"}}}, C{"a"}, F{"if", {F{"||", {V{"B"}, V{"C"}}}, C{"b"}, C{"c"}}}}};
    CHECK(std::get<FieldTransform>(chosen).value == conditional);
    const auto either = parseSymbolPredicate("$(A) || $(B) if $(C) else false");
    REQUIRE_OK(either);
    CHECK(*either == SymbolPredicate(F{"if", {V{"C"}, F{"||", {V{"A"}, V{"B"}}}, C{false}}}));
}

TEST_CASE("symbol transforms are read into their structure") {
    const auto transform =
        parseSymbolTransform("[Value = '1µF', Modification Count = number($(Modification Count)) + 1, Note = $$( Value ), 'Odd = Name' = $('Voltage (max)')]");
    REQUIRE_OK(transform);
    const SymbolTransform expected = MultiTransform{{
        FieldTransform{"Value", C{"1µF"}},
        FieldTransform{"Modification Count", F{"+", {F{"number", {V{"Modification Count"}}}, C{1.0}}}},
        FieldTransform{"Note", V{"Value", true}},
        FieldTransform{"Odd = Name", V{"Voltage (max)"}},
    }};
    CHECK(*transform == expected);

    // One change may leave its brackets off.
    const auto single = parseSymbolTransform("Footprint = $(Footprint) ++ \"_HandSolder\"");
    REQUIRE_OK(single);
    const SymbolTransform one = FieldTransform{"Footprint", F{"++", {V{"Footprint"}, C{"_HandSolder"}}}};
    CHECK(*single == one);
}

TEST_CASE("symbol expressions are text, true or false, or numbers, and say which they take") {
    CHECK_EQ(predicateError("number($(Value))"), std::string("at column 1: a predicate must be true or false, but number($(Value)) is a number"));
    CHECK(predicateError("$(DNP)").empty());  // text, taken as true or false
    CHECK_EQ(predicateError("$(A) == 'x' && 1"), std::string("at column 16: && takes true or false, but 1 is a number"));
    CHECK_EQ(predicateError("number($(A)) == true"),
             std::string("at column 17: == compares like with like, but number($(A)) is a number, and true is true or false"));
    CHECK_EQ(predicateError("$(A) < 2"), std::string("at column 1: < takes a number, but $(A) is text: number(...) reads text as one"));
    CHECK_EQ(transformError("A = $(B) + 1"), std::string("at column 5: + takes a number, but $(B) is text: number(...) reads text as one"));
    CHECK_EQ(transformError("A = $(B) == 'x'"),
             std::string("at column 5: a field is set to text, a number or null, but $(B) == 'x' is true or false: string(...) writes it as text"));
    CHECK(transformError("A = string($(B) == 'x')").empty());
    CHECK(transformError("A = 1 if true else 'x'").empty());  // checked as it is worked out
    CHECK(transformError("A = 1 if true else false").empty());
    CHECK(predicateError("1 if true else $(A)").empty());
    CHECK_EQ(transformError("A = 'x' if 1 else 'y'"), std::string("at column 12: if takes true or false, but 1 is a number"));
    CHECK_EQ(transformError("A = siString('4700')"), std::string("at column 14: siString takes a number, but '4700' is text: number(...) reads text as one"));
    CHECK_EQ(transformError("A = rkm(1)"), std::string("at column 5: rkm takes two or three arguments, not 1"));
    CHECK_EQ(transformError("A = siString(1, 'F', true, 2)"), std::string("at column 5: siString takes one to three arguments, not 4"));
    CHECK_EQ(transformError("A = inferredUnit('a', 'b')"), std::string("at column 5: inferredUnit takes one argument or none, not 2"));
    CHECK_EQ(transformError("A = frob(1)"),
             std::string("at column 5: there is no function frob: there are number, isNumeric, unit, inferredUnit, string, siString, rkm, round, floor, "
                         "ceil, e3 to e192, e3Exp to e192Exp, floorE3 to floorE192, ceilE3 to ceilE192, length, concat, filter, map, foldl, foldr, "
                         "containsMatching, contains, any, all, none and connectedNets, besides the operators"));
    CHECK_EQ(transformError("A = e5(1)").substr(0, 41), std::string("at column 5: there is no function e5: the"));
    CHECK_EQ(transformError("A = round()"), std::string("at column 5: round takes one or two arguments, not 0"));
    CHECK_EQ(transformError("A = ceilE12('1k')"), std::string("at column 13: ceilE12 takes a number, but '1k' is text: number(...) reads text as one"));
    CHECK(parseSymbolTransform("A = !1").error().code == qicad::ErrorCode::InvalidArgument);

    // Built by hand, they are checked too.
    CHECK(typeOf(F{"==", {C{1.0}, V{"A"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Boolean);
    CHECK(typeOf(F{"if", {C{true}, C{1.0}, C{2.0}}}).value_or(SymbolValueType::Text) == SymbolValueType::Number);
    CHECK(typeOf(F{"if", {C{true}, C{1.0}, C{"x"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Dynamic);
    CHECK(typeOf(F{"if", {C{true}, C{true}, C{"x"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Dynamic);
    CHECK(typeOf(F{"+", {F{"if", {C{true}, C{true}, C{"x"}}}, C{1.0}}}).value_or(SymbolValueType::Text) == SymbolValueType::Number);
    CHECK(typeOf(F{"inferredUnit", {}}).value_or(SymbolValueType::Number) == SymbolValueType::Text);
    CHECK_EQ(typeOf(F{"==", {C{true}, C{2.0}}}).error().message,
             std::string("== compares like with like, but argument 1 is true or false, and argument 2 is a number"));
    CHECK(typeOf(F{"number", {C{"1k"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Number);
    CHECK(typeOf(F{"isNumeric", {C{"1k"}}}).value_or(SymbolValueType::Text) == SymbolValueType::Boolean);
    const auto mixed = typeOf(F{"||", {C{true}, C{2.0}}});
    REQUIRE(!mixed);
    CHECK(mixed.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(mixed.error().message, std::string("|| takes true or false, but argument 2 is a number"));
    CHECK_EQ(typeOf(F{"!", {}}).error().message, std::string("! takes one argument, not 0"));
    CHECK_EQ(compile(C{1.0}).error().message, std::string("a predicate must be true or false, but it is a number"));

    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const auto answer = assignments(FieldTransform{"A", C{true}}, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!answer);
    CHECK_EQ(answer.error().message, std::string("setting A: its value must be text or null, but it is true or false: string(...) writes it as text"));
    const auto truth = evaluate(F{"!", {F{"~~", {V{"Value"}, C{"w.*"}}}}}, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(truth);
    CHECK(*truth == SymbolValue(true));
}

TEST_CASE("symbol text forms say where they are wrong") {
    CHECK_EQ(predicateError("$(Value) = '10k'"),
             std::string("at column 10: expected an operator or the end (== compares; = sets a field, in a transform), found ="));
    CHECK_EQ(predicateError("$(Value) # '10k'"), std::string("at column 10: unexpected #"));
    CHECK_EQ(predicateError("$(Value) ~ '10k'"), std::string("at column 10: unexpected ~"));
    CHECK_EQ(predicateError("$(Value) == 10k"), std::string("at column 13: 10k is not a number: number('10k') reads it as one"));
    // Fields' values are written $(...).
    CHECK_EQ(predicateError("Value == '10k'"), std::string("at column 1: Value is not a value: a field's value is written $(Value), and text is quoted"));
    CHECK_EQ(predicateError("$(Value) == Footprint"),
             std::string("at column 13: Footprint is not a value: a field's value is written $(Footprint), and text is quoted"));
    // A name of one word may follow $ directly, but not after a space.
    CHECK_EQ(predicateError("$ Value == 'x'"), std::string("at column 3: expected ( after $, found Value"));
    CHECK_EQ(predicateError("$() == 'x'"), std::string("at column 3: expected a field's name, found )"));
    CHECK_EQ(predicateError("$(Value == 'x'"), std::string("at column 15: expected ), found the end"));
    CHECK_EQ(predicateError("($(Value) == '1'"), std::string("at column 17: expected an operator or ), found the end"));
    CHECK_EQ(predicateError("$(Value) == 'open"), std::string("at column 13: the string is not closed with '"));
    CHECK_EQ(predicateError("$('') == 'x'"), std::string("at column 3: a field name cannot be empty"));
    CHECK_EQ(predicateError("'a' if $(A)"), std::string("at column 12: expected else, found the end"));
    CHECK_EQ(predicateError("if"), std::string("at column 1: expected a value: a quoted string, a number, true, false, null, $(FIELD), $$(FIELD), @ATTRIBUTE, "
                                               "an array [...], a function {x -> ...}, an application of one NAME(...), or (, found if"));
    // Columns count characters, not bytes.
    CHECK_EQ(predicateError("$(Value) == 'µ' $(Value)"), std::string("at column 17: expected an operator or the end, found $"));

    // A field to set is named as it is.
    CHECK_EQ(transformError("Value == '1'"), std::string("at column 7: expected = (== compares), found =="));
    CHECK_EQ(transformError("$(Value) = '1'"), std::string("at column 1: a field to set is named as it is, as Value, not $(Value)"));
    CHECK_EQ(transformError("$$( Value ) = '1'"), std::string("at column 1: a field to set is named as it is, as Value, not $$( Value )"));
    CHECK_EQ(transformError("A"), std::string("at column 2: expected = after the field's name, found the end"));
    CHECK_EQ(transformError("[A, B = 1]"), std::string("at column 3: expected = after the field's name, found ,"));
    CHECK_EQ(transformError("Value = Footprint"),
             std::string("at column 9: Footprint is not a value: a field's value is written $(Footprint), and text is quoted"));
    CHECK_EQ(transformError("Value = '1', B = '2'"), std::string("at column 12: expected the end (a list of changes is bracketed), found ,"));
    CHECK_EQ(transformError("[]"), std::string("at column 2: expected the name of a field to set, found ]"));
    CHECK_EQ(transformError("[A = 1"), std::string("at column 7: expected , or ], found the end"));
    CHECK_EQ(transformError("A = 1 +"), std::string("at column 8: expected a value: a quoted string, a number, true, false, null, $(FIELD), $$(FIELD), "
                                                    "@ATTRIBUTE, an array [...], a function {x -> ...}, an application of one NAME(...), or (, found the end"));
    CHECK_EQ(transformError("A = $$ A"), std::string("at column 8: expected ( after $$, found A"));
    const auto twice = parseSymbolTransform("[A = 1, B = $(A), A = 2]");
    REQUIRE(!twice);
    CHECK(twice.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(twice.error().message, std::string("at column 19: A is set twice: every change reads the symbol as it was, so set each once"));

    // A backslash stands for the quote or a backslash after it; others are kept.
    CHECK_EQ(evaluated("'it\\'s'"), std::string("it's"));
    CHECK_EQ(evaluated("'a\\\\b'"), std::string("a\\b"));
    CHECK_EQ(evaluated("'C\\d+\\.'"), std::string("C\\d+\\."));
    CHECK_EQ(evaluated("\"say \\\"hi\\\" \\'\""), std::string("say \"hi\" \\'"));
}

// --- evaluating ----------------------------------------------------------------------

TEST_CASE("symbol expressions work out numbers, and write them as text") {
    CHECK_EQ(evaluated("1 + 2 * -3"), std::string("-5"));
    CHECK_EQ(evaluated("7 / 2"), std::string("3.5"));
    CHECK_EQ(evaluated("6 / 3"), std::string("2"));
    CHECK_EQ(evaluated("0.1 + 0.2"), std::string("0.3"));  // to its place
    CHECK_EQ(evaluated("1e3 + 1"), std::string("1001"));
    CHECK_EQ(evaluated("2.5 * 2"), std::string("5"));
    CHECK_EQ(evaluated("-(0)"), std::string("0"));
    // Scientific notation past five zeros besides the digits.
    CHECK_EQ(evaluated("99999 + 1"), std::string("100000"));
    CHECK_EQ(evaluated("999999 + 1"), std::string("1e6"));
    CHECK_EQ(evaluated("0.00001"), std::string("0.00001"));
    CHECK_EQ(evaluated("0.000001"), std::string("1e-6"));
    CHECK_EQ(evaluated("1.5e-7"), std::string("1.5e-7"));
    CHECK_EQ(evaluated("123456789"), std::string("123456789"));
    CHECK_EQ(evaluated("1e300 * 10"), std::string("1e301"));
    // A field the symbol does not have is empty, and so 0.
    CHECK_EQ(evaluationError("number($(Count)) + 1"), std::string("number reads SI or RKM notation, and '' is not a number"));
    CHECK_EQ(evaluated("1 if $(Count) == '' else number($(Count)) + 1"), std::string("1"));
    CHECK_EQ(evaluated("$(Count)"), std::string());
    // ++ joins text, numbers written as text.
    CHECK_EQ(evaluated("$(Reference) ++ '-' ++ $(Value) ++ 2"), std::string("C1-v2"));
    CHECK_EQ(evaluated("'x' ++ 1e6 ++ 0.5"), std::string("x1e60.5"));
    CHECK_EQ(evaluated("string(1 == 1) ++ string(4700) ++ string('t')"), std::string("true4700t"));

    CHECK_EQ(evaluationError("1 / 0"), std::string("1 / 0 divides by zero"));
    CHECK_EQ(evaluationError("1e300 * 1e10"), std::string("1e300 * 1e10 is too large to be written"));

    // Each value of an if is looked at only when it is chosen.
    CHECK_EQ(evaluated("'big' if 2 > 1 else 'small'"), std::string("big"));
    CHECK_EQ(evaluated("'ok' if true else 1 / 0"), std::string("ok"));
    CHECK_EQ(evaluated("1 if true else 'x'"), std::string("1"));
    CHECK_EQ(evaluated("1 if '0' else 'x'"), std::string("x"));
    // When the values differ in type, the one chosen is checked where it is used.
    CHECK((valueOf("1 if true else 'x'") == SymbolValue(Number{1.0, 0})));
    CHECK((valueOf("1 if false else 'x'") == SymbolValue(std::string("x"))));
    CHECK_EQ(evaluated("(1 if true else 'x') + 1"), std::string("2"));
    CHECK_EQ(evaluationError("(1 if false else 'x') + 1"), std::string("+ takes a number, but 'x' is text: number(...) reads text as one"));
    CHECK_EQ(evaluated("'a' ++ (2 if true else false)"), std::string("a2"));
    CHECK_EQ(evaluationError("'a' ++ (2 if false else false)"), std::string("++ takes text, but false is true or false: string(...) writes it as text"));
    CHECK_EQ(evaluationError("siString(1, 'V', 1 if true else true)"), std::string("siString's third argument is true or false, but 1 is a number"));
    CHECK_EQ(evaluationError("number(true if true else 'x')"), std::string("number takes text, but true is true or false: string(...) writes it as text"));
    CHECK_EQ(evaluationError("'a' ++ (true if true else 1) * 2"), std::string("* takes a number, but true is true or false"));

    CHECK_EQ(numberString(100), std::string("100"));
    CHECK_EQ(numberString(0.1), std::string("0.1"));
    CHECK_EQ(numberString(-2.5), std::string("-2.5"));
    CHECK_EQ(numberString(-0.0), std::string("0"));
    CHECK_EQ(numberString(123456.5), std::string("123456.5"));
    CHECK_EQ(numberString(1.25e21), std::string("1.25e21"));
}

TEST_CASE("structured symbol expressions are checked as they are applied") {
    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const SymbolExpression wrong = F{"*", {C{1.0}}};
    const auto value = evaluate(wrong, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!value);
    CHECK(value.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(value.error().message, std::string("* takes two arguments, not 1"));
}

TEST_CASE("number, isNumeric and unit read SI and RKM notation") {
    // Value and unit; the place apart.
    const auto read = [](const std::string& text) {
        const Quantity quantity = parseQuantity(text).value_or(Quantity{-1.0, "(not a number)"});
        return Quantity{quantity.value, quantity.unit};
    };
    CHECK((read("100") == Quantity{100.0, ""}));
    CHECK((read("100.0") == Quantity{100.0, ""}));
    CHECK((read("1,000.0") == Quantity{1000.0, ""}));
    CHECK((read("12,345,678") == Quantity{12345678.0, ""}));
    CHECK((read("1e9") == Quantity{1e9, ""}));
    CHECK((read("100mF") == Quantity{0.1, "F"}));
    CHECK((read("1e6pΩ") == Quantity{1e-6, "Ω"}));
    CHECK((read("3V3") == Quantity{3.3, "V"}));
    CHECK((read("56nPoop") == Quantity{56e-9, "Poop"}));
    CHECK((read("4k7") == Quantity{4700.0, ""}));
    CHECK((read("4K7Ω") == Quantity{4700.0, "Ω"}));
    // R, as RKM notation writes ohms, is read as GREEK CAPITAL LETTER OMEGA.
    CHECK((read("2R2") == Quantity{2.2, "\u03A9"}));
    CHECK((read("R47") == Quantity{0.47, "\u03A9"}));
    CHECK((read("100R") == Quantity{100.0, "\u03A9"}));
    CHECK((read("1kR") == Quantity{1000.0, "\u03A9"}));
    // Ohms, however written, are Ω.
    CHECK((read("10kOhm") == Quantity{10000.0, "\u03A9"}));
    CHECK((read("10 kOhm") == Quantity{10000.0, "\u03A9"}));
    CHECK((read("100 ohms") == Quantity{100.0, "\u03A9"}));
    CHECK((read("4.7 MOHM") == Quantity{4.7e6, "\u03A9"}));
    CHECK((read("50mOhm") == Quantity{0.05, "\u03A9"}));
    CHECK((read("4k7Ohm") == Quantity{4700.0, "\u03A9"}));
    CHECK((read("2.2\u2126") == Quantity{2.2, "\u03A9"}));
    CHECK((read("4\u21267") == Quantity{4.7, "\u03A9"}));
    CHECK((read("1 Ohmic") == Quantity{1.0, "Ohmic"}));
    CHECK((read("1 Rpm") == Quantity{1.0, "Rpm"}));
    CHECK((read("10 Rpm") == Quantity{10.0, "Rpm"}));
    CHECK((read("4µ7") == Quantity{4.7e-6, ""}));
    CHECK((read("4u7F") == Quantity{4.7e-6, "F"}));
    CHECK((read("100 nF") == Quantity{1e-7, "F"}));
    CHECK((read(" -1.5k ") == Quantity{-1500.0, ""}));
    CHECK((read("10 %") == Quantity{10.0, "%"}));
    // Not numbers: a comma not before three digits (a decimal comma, perhaps),
    // a unit with digits, and others.
    for (const std::string text : {"", "  ", "4,7", "1,0000", "abc", "1N4148", "2N2222", ".", "-", "10k 1%", "inf", "1e999", "V5"}) {
        CHECK_EQ(parseQuantity(text) ? text : std::string(), std::string());
    }

    CHECK_EQ(evaluated("number('100mF')"), std::string("0.1"));
    CHECK((valueOf("number('1e6pΩ')") == SymbolValue(Number{1e-6, -6})));
    // As precise as written, but to 12 significant digits at most.
    const auto place = [](const std::string& text) {
        return parseQuantity(text).value_or(Quantity{0.0, "", 999}).place;
    };
    CHECK_EQ(place("4k7"), 2);
    CHECK_EQ(place("4.70k"), 1);
    CHECK_EQ(place("30R0"), -1);
    CHECK_EQ(place("100nF"), -9);
    CHECK_EQ(place("100"), 0);
    CHECK_EQ(place("1e3"), 3);
    CHECK_EQ(place("1,000.00"), -2);
    CHECK_EQ(place("29.99999999999951"), -10);
    CHECK_EQ(evaluated("unit('100')"), std::string());
    CHECK_EQ(evaluated("unit('100mF')"), std::string("F"));
    CHECK_EQ(evaluated("unit('1e6pΩ')"), std::string("Ω"));
    CHECK_EQ(evaluated("unit('56nPoop')"), std::string("Poop"));
    CHECK_EQ(evaluated("unit('3V3')"), std::string("V"));
    CHECK_EQ(evaluated("unit('2R2')"), std::string("\u03A9"));
    CHECK_EQ(evaluated("unit('4.7kOhm')"), std::string("\u03A9"));
    CHECK(truth("number('10kOhm') == number('10k') && '10kOhm' == 10000 && '100 ohms' == number('100R')"));
    CHECK_EQ(evaluationError("number('4,7')"), std::string("number reads SI or RKM notation, and '4,7' is not a number"));
    CHECK_EQ(evaluationError("unit($(Value))"), std::string("unit reads SI or RKM notation, and 'v' is not a number"));

    // isNumeric tells whether number() reads a value without reading it: the same
    // texts as above, and a number, which number() writes and reads back.  It is
    // true or false, so a predicate, and not a field to set.
    for (const std::string text : {"100",    "100.0", "1,000.0", "12,345,678", "1e9", "100mF", "1e6pΩ",  "3V3",     "56nPoop", "4k7", "4K7Ω", "2R2",
                                   "R47",    "100R",  "1kR",     "10 Rpm",     "4µ7", "4u7F",  "100 nF", " -1.5k ", "10 %",    "",    "  ",   "4,7",
                                   "1,0000", "abc",   "1N4148",  "2N2222",     ".",   "-",     "10k 1%", "inf",     "1e999",   "V5"}) {
        CHECK_EQ(truth("isNumeric('" + text + "')"), parseQuantity(text).has_value());
    }
    CHECK(truth("isNumeric(1.5)"));
    CHECK(truth("isNumeric(number('4k7') * 1.5)"));
    CHECK(!truth("isNumeric($(Value))"));  // 'v'
    // An `if` whose values differ in type is looked at as it is worked out.
    CHECK(truth("isNumeric(1 if true else 'x')"));
    CHECK(!truth("isNumeric(1 if false else 'x')"));
    CHECK_EQ(predicateError("isNumeric(true)"), std::string("at column 11: isNumeric takes text, but true is true or false: string(...) writes it as text"));
    CHECK_EQ(transformError("A = isNumeric('1k')"),
             std::string("at column 5: a field is set to text, a number or null, but isNumeric('1k') is true or false: string(...) writes it as text"));
}

TEST_CASE("siString and rkm write numbers in SI and RKM notation") {
    CHECK_EQ(siString(1000), std::string("1k"));
    CHECK_EQ(siString(4700), std::string("4.7k"));
    CHECK_EQ(siString(12345), std::string("12.345k"));
    CHECK_EQ(siString(999), std::string("999"));
    CHECK_EQ(siString(0.1), std::string("100m"));
    CHECK_EQ(siString(1e-6), std::string("1µ"));
    CHECK_EQ(siString(1e-6, "", true), std::string("1u"));
    CHECK_EQ(siString(4.7e-6, "F"), std::string("4.7µF"));
    CHECK_EQ(siString(-3300, "Ω"), std::string("-3.3kΩ"));
    CHECK_EQ(siString(3.3, "V"), std::string("3.3V"));
    CHECK_EQ(siString(0), std::string("0"));
    CHECK_EQ(siString(0, "V"), std::string("0V"));
    // Past the prefixes, more digits.
    CHECK_EQ(siString(1e15), std::string("1000T"));
    CHECK_EQ(siString(1e18), std::string("1e6T"));
    CHECK_EQ(siString(1e-18), std::string("0.001f"));

    const auto rkm = [](double value, const std::string& unit, bool plainMicro = false) {
        const auto out = rkmString(value, unit, plainMicro);
        REQUIRE_OK(out);
        return *out;
    };
    CHECK_EQ(rkm(4700, "Ω"), std::string("4k7"));
    CHECK_EQ(rkm(2.2, "Ω"), std::string("2R2"));
    CHECK_EQ(rkm(100, "Ω"), std::string("100R"));
    CHECK_EQ(rkm(1000, "Ω"), std::string("1k"));
    CHECK_EQ(rkm(0.47, "Ω"), std::string("470m"));
    CHECK_EQ(rkm(-2.2, "Ω"), std::string("-2R2"));
    CHECK_EQ(rkm(0, "Ω"), std::string("0R"));
    // Ohms are R however the unit writes them, and Ω in SI notation.
    CHECK_EQ(rkm(2.2, "Ohm"), std::string("2R2"));
    CHECK_EQ(rkm(100, "ohms"), std::string("100R"));
    CHECK_EQ(rkm(2.2, "\u2126"), std::string("2R2"));
    CHECK_EQ(rkm(2.2, "R"), std::string("2R2"));
    CHECK_EQ(siString(1000, "Ohm"), std::string("1k\u03A9"));
    CHECK_EQ(siString(1000, "R"), std::string("1k\u03A9"));
    CHECK_EQ(siString(1000, "\u2126"), std::string("1k\u03A9"));
    CHECK_EQ(siString(1000, "Ohmic"), std::string("1kOhmic"));
    CHECK_EQ(rkm(3.3, "V"), std::string("3V3"));
    CHECK_EQ(rkm(4.7e-9, "F"), std::string("4n7"));
    CHECK_EQ(rkm(4.7e-6, "F"), std::string("4µ7"));
    CHECK_EQ(rkm(4.7e-6, "F", true), std::string("4u7"));
    CHECK_EQ(rkm(47, ""), std::string("47"));
    CHECK_EQ(rkm(1e-6, ""), std::string("1µ"));
    const auto lost = rkmString(3.3, "");
    REQUIRE(!lost);
    CHECK(lost.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(lost.error().message, std::string("rkm: 3.3 has a fraction and no prefix, so needs a unit, whose letter stands for its decimal point"));
    // What they write reads back.
    for (const double value : {4.7e-9, 2.2, 0.47, 4700.0, 1e-6, 12345.0, 1e18}) {
        CHECK(parseQuantity(siString(value, "F")).value_or(Quantity{}).value == value);
        CHECK(parseQuantity(rkm(value, "Ω")).value_or(Quantity{}).value == value);
    }

    CHECK_EQ(evaluated("siString(1000)"), std::string("1k"));
    CHECK_EQ(evaluated("siString(4.7e-6, 'F', true)"), std::string("4.7uF"));
    CHECK_EQ(evaluated("siString(number('1,000.0'), 'Ω')"), std::string("1kΩ"));
    CHECK_EQ(evaluated("rkm(number('4k7') * 2, 'Ω')"), std::string("9k4"));
    CHECK_EQ(evaluated("rkm(2.2, 'Ohm')"), std::string("2R2"));
    CHECK_EQ(evaluated("siString(number('4k7Ohm'), unit('4k7Ohm'))"), std::string("4.7k\u03A9"));
    CHECK_EQ(evaluated("siString(4700, 'ohm')"), std::string("4.7k\u03A9"));
    CHECK_EQ(evaluated("rkm(4.7e-6, 'F', '1')"), std::string("4u7"));
    CHECK_EQ(evaluationError("rkm(3.3, '')"), lost.error().message);
    CHECK_EQ(evaluationError("rkm(3.3, 'V', 'maybe')"),
             std::string("rkm's third argument is true or false, and 'maybe' is neither (true and 1 are true, false and 0 false)"));
}

TEST_CASE("numbers keep track of where their digits end") {
    // As written, or as string() would write them.
    CHECK((valueOf("1.00") == SymbolValue(Number{1.0, -2})));
    CHECK((valueOf("4700") == SymbolValue(Number{4700.0, 0})));
    CHECK((valueOf("1e3") == SymbolValue(Number{1000.0, 3})));
    CHECK((Number::of(4700) == Number{4700.0, 0}));
    CHECK((Number::of(0.25) == Number{0.25, -2}));
    CHECK((Number::of(1e6) == Number{1e6, 6}));
    CHECK((Number::of(0) == Number{0.0, 0}));
    CHECK((Number::of(0.30000000000000004) == Number{0.30000000000000004, -1}));
    CHECK((ConstantExpression(4.5) == ConstantExpression(Number{4.5, -1})));

    // Sums to the finer place, products to the sum of the places, quotients to
    // 12 significant digits; negation keeps it.
    CHECK((valueOf("0.1 + 0.25") == SymbolValue(Number{0.35, -2})));
    CHECK((valueOf("1.00 * 3") == SymbolValue(Number{3.0, -2})));
    CHECK((valueOf("number('4.70k') * 2") == SymbolValue(Number{9400.0, 1})));
    CHECK((valueOf("number('4k7') * 1.5") == SymbolValue(Number{7050.0, 1})));
    CHECK((valueOf("-number('4k7')") == SymbolValue(Number{-4700.0, 2})));
    CHECK((valueOf("number('1k') + 4.7") == SymbolValue(Number{1004.7, -1})));
    CHECK((valueOf("4700 / 2") == SymbolValue(Number{2350.0, -8})));
    CHECK((valueOf("0 / 7") == SymbolValue(Number{0.0, 0})));

    // Written rounded to the place, without zeros past the last digit.
    CHECK_EQ(evaluated("4700 / 3"), std::string("1566.66666667"));
    CHECK_EQ(evaluated("1 / 3"), std::string("0.333333333333"));
    CHECK_EQ(evaluated("number('4k7') / 3 * 3"), std::string("4700"));
    CHECK_EQ(evaluated("1.00 * 3"), std::string("3"));
    CHECK_EQ(evaluated("(0.1 + 0.2) * 10"), std::string("3"));
    CHECK_EQ(evaluated("siString(0.1 + 0.2)"), std::string("300m"));
    CHECK_EQ(evaluated("siString(number('100n') / 3, 'F')"), std::string("33.3333333333nF"));
    CHECK_EQ(evaluated("rkm(number('4k7') * 1.5, 'R')"), std::string("7k05"));
    CHECK_EQ(numberString(Number{0.30000000000000004, -1}), std::string("0.3"));
    CHECK_EQ(numberString(Number{4700.0, 2}), std::string("4700"));
    CHECK_EQ(numberString(Number{1.0, -2}), std::string("1"));
    CHECK_EQ(numberString(Number{2.675, -2}), std::string("2.68"));  // the decimal 2.675 stands for
    CHECK_EQ(numberString(Number{1.6e7, 5}), std::string("1.6e7"));
    CHECK_EQ(siString(Number{4.7000000000000002e-6, -7}, "F"), std::string("4.7\u00B5F"));
    CHECK_EQ(rkmString(Number{0.47000000000000003, -2}, "\u03A9").value_or(""), std::string("470m"));
    CHECK_EQ(rkmString(Number{2.2000000000000002, -1}, "\u03A9").value_or(""), std::string("2R2"));
}

TEST_CASE("round, floor and ceil round to decimal places") {
    CHECK_EQ(evaluated("round(2.5)"), std::string("3"));
    CHECK_EQ(evaluated("round(-2.5)"), std::string("-3"));  // halves away from zero
    CHECK_EQ(evaluated("round(2.675, 2)"), std::string("2.68"));
    CHECK_EQ(evaluated("round(1234, -2)"), std::string("1200"));
    CHECK_EQ(evaluated("round(0.4)"), std::string("0"));
    CHECK_EQ(evaluated("round(9.96, 1)"), std::string("10"));
    CHECK_EQ(evaluated("floor(2.7)"), std::string("2"));
    CHECK_EQ(evaluated("floor(-0.4)"), std::string("-1"));
    CHECK_EQ(evaluated("ceil(-0.4)"), std::string("0"));
    CHECK_EQ(evaluated("ceil(1.2345, 2)"), std::string("1.24"));
    CHECK_EQ(evaluated("floor(-1.2345, 2)"), std::string("-1.24"));
    CHECK_EQ(evaluated("ceil(number('4.7u'), 6)"), std::string("5e-6"));
    CHECK_EQ(evaluated("ceil(number('4.7u'), 5)"), std::string("0.00001"));
    CHECK_EQ(evaluated("floor(number('100n') / 3, 9)"), std::string("3.3e-8"));
    CHECK_EQ(evaluated("ceil((0.1 + 0.2) * 10)"), std::string("3"));  // not 4: 3 to its place
    CHECK((valueOf("round(2.5)") == SymbolValue(Number{3.0, 0})));
    CHECK((valueOf("round(number('4k7'))") == SymbolValue(Number{4700.0, 2})));  // no more precise than it was
    CHECK((valueOf("round(1234, -2)") == SymbolValue(Number{1200.0, 2})));
    CHECK_EQ(evaluationError("round(1.5, 0.5)"), std::string("round's second argument is a whole number of decimal places, fewer than 1000, and 0.5 is not"));
    CHECK_EQ(evaluationError("floor(1.5, 1000)"), std::string("floor's second argument is a whole number of decimal places, fewer than 1000, and 1000 is not"));
    CHECK_EQ(evaluationError("ceil(1e300, -400)"), std::string("ceil(1e300, -400) is too large to be written"));

    CHECK((rounded(Number{2.675, -3}, Rounding::Nearest, 2) == Number{2.68, -2}));
    CHECK((rounded(Number{-0.4, -1}, Rounding::Down) == Number{-1.0, 0}));
    CHECK((rounded(Number{-0.4, -1}, Rounding::Up) == Number{0.0, 0}));
    CHECK((rounded(Number{4700.0, 2}, Rounding::Up, 1) == Number{4700.0, 2}));
}

TEST_CASE("e3 to e192 give standard values") {
    CHECK_EQ(evaluated("e12(5140)"), std::string("4700"));
    CHECK_EQ(evaluated("e12(5160)"), std::string("5600"));  // nearest by difference
    CHECK_EQ(evaluated("e24(1.15)"), std::string("1.2"));   // halves up
    CHECK_EQ(evaluated("e12(4700)"), std::string("4700"));
    CHECK_EQ(evaluated("e3(9000)"), std::string("10000"));
    CHECK_EQ(evaluated("e12(9600)"), std::string("10000"));
    CHECK_EQ(evaluated("ceilE12(4701)"), std::string("5600"));
    CHECK_EQ(evaluated("ceilE12(4700)"), std::string("4700"));
    CHECK_EQ(evaluated("ceilE12(8300)"), std::string("10000"));
    CHECK_EQ(evaluated("floorE12(4699)"), std::string("3900"));
    CHECK_EQ(evaluated("floorE12(4700)"), std::string("4700"));
    CHECK_EQ(evaluated("floorE12(1)"), std::string("1"));
    CHECK_EQ(evaluated("e96(4.9e-9)"), std::string("4.87e-9"));
    CHECK_EQ(evaluated("e192(0.0919)"), std::string("0.092"));
    CHECK_EQ(evaluated("e48(1)"), std::string("1"));
    CHECK_EQ(evaluated("e6(number('4k7') * 1.5)"), std::string("6800"));
    CHECK_EQ(evaluated("e12(0)"), std::string("0"));
    CHECK_EQ(evaluated("e12(-5140)"), std::string("-4700"));
    CHECK_EQ(evaluated("floorE12(-4701)"), std::string("-5600"));  // toward minus infinity
    CHECK_EQ(evaluated("ceilE12(-4701)"), std::string("-4700"));
    CHECK_EQ(evaluated("ceilE12(number('4k7') / 3 * 3)"), std::string("4700"));  // 4700 to its place
    CHECK_EQ(evaluated("rkm(e24(number('4k7') * 1.5), 'R')"), std::string("6k8"));
    CHECK_EQ(evaluated("siString(e24(number('100n') / 3), 'F')"), std::string("33nF"));
    // As precise as the series' digits.
    CHECK((valueOf("e12(5140)") == SymbolValue(Number{4700.0, 2})));
    CHECK((valueOf("e12(9600)") == SymbolValue(Number{10000.0, 3})));
    CHECK((valueOf("e96(4.9e-9)") == SymbolValue(Number{4.87e-9, -11})));

    // Each series, walked up a decade.
    const auto walked = [](int series) {
        std::vector<long> out;
        const int figures = series <= 24 ? 2 : 3;
        const double scale = figures == 2 ? 10.0 : 100.0;
        double value = 1.0;
        while (value < 10.0) {
            out.push_back(std::lround(value * scale));
            const auto next = standardValue(Number{value + 1e-6, -9}, series, Rounding::Up);
            REQUIRE_OK(next);
            value = next->value;
        }
        CHECK(value == 10.0);
        return out;
    };
    CHECK((walked(3) == std::vector<long>{10, 22, 47}));
    CHECK((walked(6) == std::vector<long>{10, 15, 22, 33, 47, 68}));
    CHECK((walked(12) == std::vector<long>{10, 12, 15, 18, 22, 27, 33, 39, 47, 56, 68, 82}));
    CHECK((walked(24) == std::vector<long>{10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91}));
    CHECK((walked(48) == std::vector<long>{100, 105, 110, 115, 121, 127, 133, 140, 147, 154, 162, 169, 178, 187, 196, 205,
                                           215, 226, 237, 249, 261, 274, 287, 301, 316, 332, 348, 365, 383, 402, 422, 442,
                                           464, 487, 511, 536, 562, 590, 619, 649, 681, 715, 750, 787, 825, 866, 909, 953}));
    const std::vector<long> e96 = {100, 102, 105, 107, 110, 113, 115, 118, 121, 124, 127, 130, 133, 137, 140, 143, 147, 150, 154, 158, 162, 165, 169, 174,
                                   178, 182, 187, 191, 196, 200, 205, 210, 215, 221, 226, 232, 237, 243, 249, 255, 261, 267, 274, 280, 287, 294, 301, 309,
                                   316, 324, 332, 340, 348, 357, 365, 374, 383, 392, 402, 412, 422, 432, 442, 453, 464, 475, 487, 499, 511, 523, 536, 549,
                                   562, 576, 590, 604, 619, 634, 649, 665, 681, 698, 715, 732, 750, 768, 787, 806, 825, 845, 866, 887, 909, 931, 953, 976};
    CHECK(walked(96) == e96);
    const std::vector<long> e192 = walked(192);
    REQUIRE(e192.size() == 192);
    for (std::size_t i = 0; i < e96.size(); ++i) {
        CHECK_EQ(e192[2 * i], e96[i]);
    }
    CHECK_EQ(e192[185], 920L);
    CHECK_EQ(e192[191], 988L);

    // e3Exp to e192Exp are nearest by ratio: they turn at the geometric mean.
    CHECK_EQ(evaluated("e12Exp(5140)"), std::string("5600"));  // e12: 4700
    CHECK_EQ(evaluated("e12Exp(5120)"), std::string("4700"));
    CHECK_EQ(evaluated("e24Exp(1.1495)"), std::string("1.2"));  // e24: 1.1
    CHECK_EQ(evaluated("e12Exp(9080)"), std::string("10000"));  // e12: 8200
    CHECK_EQ(evaluated("e12Exp(9000)"), std::string("8200"));
    CHECK_EQ(evaluated("e3Exp(3.3)"), std::string("4.7"));       // above √(2.2 × 4.7), about 3.22; e3: 2.2
    CHECK_EQ(evaluated("e6Exp(1.83)"), std::string("2.2"));      // above √(1.5 × 2.2), about 1.82; e6: 1.5
    CHECK_EQ(evaluated("e48Exp(1.0249)"), std::string("1.05"));  // above √1.05, about 1.02470; e48: 1
    CHECK_EQ(evaluated("e48(1.0249)"), std::string("1"));
    CHECK_EQ(evaluated("e96Exp(1.012)"), std::string("1.02"));
    CHECK_EQ(evaluated("e192Exp(4.7e-9)"), std::string("4.7e-9"));
    CHECK_EQ(evaluated("e12Exp(-5140)"), std::string("-5600"));
    CHECK_EQ(evaluated("e3Exp(0)"), std::string("0"));
    CHECK_EQ(evaluated("rkm(e24Exp(number('4k7') * 1.5), 'R')"), std::string("6k8"));  // e24: 7k5
    CHECK((valueOf("e12Exp(5140)") == SymbolValue(Number{5600.0, 2})));
    CHECK_EQ(transformError("A = e12Exp(1, 2)"), std::string("at column 5: e12Exp takes one argument, not 2"));
    CHECK_EQ(transformError("A = e12Exp('1k')"), std::string("at column 12: e12Exp takes a number, but '1k' is text: number(...) reads text as one"));
    // No series E5, and floor and ceil are the same by ratio.
    for (const std::string missing : {"e5Exp", "eExp", "e012Exp", "floorE12Exp", "ceilE12Exp", "nearestExp"}) {
        CHECK_EQ(transformError("A = " + missing + "(1)").substr(0, 36 + missing.size()), "at column 5: there is no function " + missing + ": ");
    }
    // Each turns just past the geometric mean of each two neighbours, the next
    // decade's first included.
    for (const int series : {3, 6, 12, 24, 48, 96, 192}) {
        double value = 1.0;
        while (value < 10.0) {
            const double next = standardValue(Number{value + 1e-6, -9}, series, Rounding::Up).value_or(Number{100.0, 0}).value;
            const double mean = std::sqrt(value * next);
            CHECK_EQ(standardValueByRatio(Number::of(mean * (1 - 1e-9)), series).value_or(Number{}).value, value);
            CHECK_EQ(standardValueByRatio(Number::of(mean * (1 + 1e-9)), series).value_or(Number{}).value, next);
            value = next;
        }
    }
    CHECK(!standardValueByRatio(Number{1.0, 0}, 5));

    const auto none = standardValue(Number{1.0, 0}, 5);
    REQUIRE(!none);
    CHECK(none.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(none.error().message, std::string("there is no series E5: there are E3, E6, E12, E24, E48, E96 and E192"));
}

TEST_CASE("inferredUnit takes a field's own unit, or its kind's") {
    const qicad::Schematic schematic =
        parsed({{1, "C1", "100n"}, {2, "R5", "10kohm"}, {3, "RT1", "10k"}, {4, "BT1", "3V"}, {5, "U1", "LM358"}, {6, "R6", "0.1 V/A"}});
    const auto unit = [&](std::size_t index, const std::string& field) {
        return inferredUnit(SymbolUse(symbolAt(schematic, index)), field);
    };
    CHECK_EQ(unit(0, "Value"), std::string("F"));
    CHECK_EQ(unit(0, "Voltage"), std::string("V"));
    CHECK_EQ(unit(0, "maximum voltage"), std::string("V"));  // names ignore case
    CHECK_EQ(unit(0, "Tolerance"), std::string());
    CHECK_EQ(unit(1, "Value"), std::string("\u03A9"));  // ohm, read as Ω
    CHECK_EQ(unit(5, "Value"), std::string("V/A"));     // its own first
    CHECK_EQ(unit(1, "Power"), std::string("W"));
    CHECK_EQ(unit(2, "Value"), std::string("\u03A9"));
    CHECK_EQ(unit(3, "Value"), std::string("V"));
    CHECK_EQ(unit(3, "Capacity"), std::string("Ah"));
    CHECK_EQ(unit(4, "Value"), std::string());  // not a number, and U says nothing

    const auto onC1 =
        evaluate(transformValue("rkm(number($(Value)), inferredUnit('Value')) ++ ' ' ++ inferredUnit('Voltage')"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(onC1);
    CHECK((*onC1 == SymbolValue(std::string("100n V"))));

    // With no field, that of the field holding the quantity the kind is chosen
    // by, else Value's.
    const auto principal = [&](std::size_t index) {
        return inferredUnit(SymbolUse(symbolAt(schematic, index)));
    };
    CHECK_EQ(principal(0), std::string("F"));       // Capacitance, from C
    CHECK_EQ(principal(1), std::string("\u03A9"));  // Resistance, from R, not Value's own
    CHECK_EQ(principal(2), std::string("\u03A9"));  // Resistance, from RT
    CHECK_EQ(principal(3), std::string("Ah"));      // Capacity, from BT, not Value's V
    CHECK_EQ(principal(4), std::string());          // U has none, nor has Value
    // Others' fields are not looked at.
    const auto clocked = transformed(transform("[Frequency = '16 MHz', Capacitance = '1nF', Value = '3V3']"), SymbolUse(symbolAt(schematic, 4)));
    REQUIRE_OK(clocked);
    CHECK_EQ(inferredUnit(SymbolUse(clocked->symbol)), std::string("V"));
    const auto capacitor = transformed(transform("[Capacitance = '1 mAh', Resistance = '1R']"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(capacitor);
    CHECK_EQ(inferredUnit(SymbolUse(capacitor->symbol)), std::string("Ah"));  // its own, past the prefix, though odd
    const qicad::Schematic others = parsed({{1, "VR1", "5V"}, {2, "Y1", "16M"}, {3, "L1", "10u"}, {4, "F1", "500m"}, {5, "D1", "1N4148"}});
    CHECK_EQ(inferredUnit(SymbolUse(symbolAt(others, 0))), std::string("V"));  // Value, from VR
    CHECK_EQ(inferredUnit(SymbolUse(symbolAt(others, 1))), std::string("Hz"));
    CHECK_EQ(inferredUnit(SymbolUse(symbolAt(others, 2))), std::string("H"));
    CHECK_EQ(inferredUnit(SymbolUse(symbolAt(others, 3))), std::string("A"));
    CHECK_EQ(inferredUnit(SymbolUse(symbolAt(others, 4))), std::string());
    const auto onR5 = evaluate(transformValue("siString(number($(Value)) * 2, inferredUnit())"), SymbolUse(symbolAt(schematic, 1)));
    REQUIRE_OK(onR5);
    CHECK((*onR5 == SymbolValue(std::string("20k\u03A9"))));
}

TEST_CASE("text is taken as true or false where one is wanted") {
    CHECK(truth("' TRUE ' && '1' && !'0' && !' False'"));
    CHECK(!truth("false && 'yes'"));  // not looked at
    CHECK_EQ(truthError("'yes' && true"), std::string("&& takes true or false, and 'yes' is neither (true and 1 are true, false and 0 false)"));
    CHECK_EQ(truthError("!$(Value) == 'x'"), std::string("! takes true or false, and 'v' is neither (true and 1 are true, false and 0 false)"));

    // == compares numbers as numbers, true or false as such, and others as text.
    CHECK(truth("1 == 1.0 && '1.0' != '1' && true == '1' && false != ' true '"));
    CHECK(truth("number('4k7') > 4699 && number('4k7') <= 4700 && number('1k') == 1000 && -1 < 0"));
    CHECK_EQ(truthError("true == 'x'"), std::string("== takes true or false, and 'x' is neither (true and 1 are true, false and 0 false)"));
    CHECK_EQ(truthError("(1 if true else 'x') == true"), std::string("== compares like with like, but 1 is a number, and true is true or false"));
    CHECK_EQ(truthError("(true if true else 'x') ~~ 'x'"), std::string("~~ takes text, but true is true or false: string(...) writes it as text"));
    CHECK_EQ(truthError("1 if true else 'x'"), std::string("a predicate must be true or false, but 1 is a number"));
    CHECK_EQ(truthError("true && (2 if true else 'x')"), std::string("&& takes true or false, but 2 is a number"));
    CHECK(truth("'1' if true else 2"));

    // A number and text, when the text reads as the number, with its prefix or
    // without.
    CHECK(truth("'100' == 100 && '100µF' == 100 && '23u6' == 0.0000236 && '3V3' == 3.3"));
    CHECK(truth("100 == ' 100.0 ' && 1 == '1.0' && 1.5 == '1.50' && '1,000' == 1000 && '1e3' == 1000"));
    CHECK(truth("'100µF' == 0.0001 && '4k7' == 4700 && '4k7' == 4.7 && '1e6pΩ' == 1e-6 && '1e6pΩ' == 1e6 && '2R2' == 2.2"));
    CHECK(truth("'10k' != 10.5 && '4,7' != 4.7 && 'abc' != 0 && '' != 0 && ' ' != 0 && '-1k' == -1000"));

    // Numbers agree to one place past the finer: those differing in a digit
    // written are not equal.
    CHECK(truth("29.9 == 29.89999999999965 && 29.99999999999951 == '30R0' && 29.9 != '30R0' && 29.9 != 30"));
    CHECK(truth("0.1 + 0.2 == 0.3 && number('4k7') * 3 / 3 == 4700 && 1 / 3 != 0.3333 && 1 / 3 == 0.3333333333333333"));
    CHECK(truth("1 != 1.04 && 1 != 1.004 && 1000 != 1040 && 1000 != 1001 && 1e6 != 1000001 && 4700 != 4700.04"));
    CHECK(truth("'4k7' != 4700.04 && '4k7' != 4704 && '1k' != 1020 && '1k' != 1000.5 && '1k02' == 1020 && '100nF' == 1.0000000000000001e-7"));
    CHECK(truth("'4k75' == 4.75 && '4k75' == 4750 && '4k75' != 4751 && '4.70k' != 4700.004 && '4.70k' == 4700 && '1.000k' != 1000.4"));
    CHECK(truth("1e17 == 100000000000000016 && 1e17 != 100000000001000000 && 1e17 == 100000000000000100"));  // past 12 digits is error
    CHECK(truth("2.5e-9 == 2.5e-9 && 2.5e-9 != 2.6e-9 && 1e-300 != 2e-300"));
    // A number is precise to 12 significant digits at most: past them is the
    // error arithmetic leaves, which may be on both sides.
    CHECK(truth("29.9999999999957 == 30.00000000000000016 && 29.9999999999957 == 30.0000000000036"));
    CHECK(truth("29.9999999999957 == 30 && 29.9999999999957 != 30.04 && 29.89999999999965 == 29.90000000000041"));
    CHECK(truth("29.89999999999965 != 29.91 && 0.09999999999999964 == 0.1000000000000036 && 0.0999999999 != 0.1000000001"));
    CHECK(truth("(1.1 - 1) * 1000 == 100 && number('4k7') / 7 * 7 == number('4k7') / 3 * 3 && 1 == 1.0000000000001"));
    // As is error past where arithmetic's digits end, as subtracting nearly
    // equal numbers leaves.
    CHECK(truth("1e6 + 0.1 - 1e6 == 0.1 && 0.1 + 0.2 - 0.3 == 0 && 1.00 != 1.004"));
    CHECK(truth("123456.789012 != 123456.789013 && 1234567.89012 == 1234567.890123 && 1234567.890123 == 1234567.8901234 && 2.5e-9 == 2.4999999999997e-9"));
    // Orders take those == finds equal as equal.
    CHECK(truth("0.1 + 0.2 <= 0.3 && !(0.1 + 0.2 > 0.3) && 0.3 >= 0.1 + 0.2 && !(0.3 < 0.1 + 0.2) && 1 < 1.04 && !(1 < 1.0000000000001)"));
    CHECK(truth("'100nF' === 100 && !('100nF' !== 1e-7)"));

    const qicad::Schematic schematic = parsed({{1, "C1", "1"}, {2, "C2", "v"}});
    CHECK(matches(predicate("$(Value)"), SymbolUse(symbolAt(schematic, 0))).value_or(false));
    CHECK(matches(predicate("!$(Value) == 'false'"), SymbolUse(symbolAt(schematic, 0))).value_or(false));
    const auto neither = matches(predicate("$(Value)"), SymbolUse(symbolAt(schematic, 1)));
    REQUIRE(!neither);
    CHECK(neither.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(neither.error().message, std::string("a predicate must be true or false, and 'v' is neither (true and 1 are true, false and 0 false)"));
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
    // Fields with fields, and with what is worked out.
    CHECK(check("$(Reference) == 'C' ++ 6 * 2", 1));
    CHECK(!check("$(Reference) == $(Value)", 1));
    CHECK(check("$(Reference) ~~ '[' ++ 'C' ++ ']' ++ '\\d+'", 1));
    CHECK(check("$(Reference) ++ $(Value) == 'C12100nF'", 1));
    CHECK(check("number($(Value)) == 100e-9 && unit($(Value)) == 'F'", 1));

    // && and || look no further than they need, and give up when what they
    // need cannot be worked out.
    CHECK(!check("$(Value) == 'x' && number($(Reference)) == 2", 0));
    CHECK(check("$(Value) == '100nF' || number($(Reference)) == 2", 0));
    const auto failing = matches(predicate("$(Value) == '100nF' && number($(Reference)) == 2"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!failing);
    CHECK_EQ(failing.error().message, std::string("number reads SI or RKM notation, and 'C1' is not a number"));

    // A pattern is compiled once when it is written, else when it is worked out.
    const auto bad = compile(F{"~~", {V{"Value"}, C{"(unclosed"}}});
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
    const auto test = compile(predicate("$(Reference) ~~ '(' ++ $(Value)"));
    REQUIRE_OK(test);
    const auto badLater = (*test)(SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!badLater);
    CHECK(badLater.error().code == qicad::ErrorCode::InvalidValue);
    CHECK(badLater.error().message.starts_with("'(100nF' is not a regular expression"));

    CHECK(matches(F{"&&", {}}, SymbolUse(symbolAt(schematic, 0))).value_or(false));
    CHECK(!matches(F{"||", {}}, SymbolUse(symbolAt(schematic, 0))).value_or(true));
}

TEST_CASE("arrays hold values of any types, numbered from 0") {
    CHECK_EQ(evaluated("[4, 'a', true]"), std::string("[4, a, true]"));
    CHECK_EQ(evaluated("[]"), std::string("[]"));
    CHECK_EQ(evaluated("[4, 'a', true][1]"), std::string("a"));
    CHECK_EQ(evaluated("[4, 'a', true][0] + 1"), std::string("5"));  // of its value's type
    CHECK_EQ(evaluated("[[1, 2], [3]][0][1]"), std::string("2"));
    CHECK_EQ(evaluated("-[4, 5][1]"), std::string("-5"));  // [N] binds tightest
    CHECK_EQ(evaluated("[4, 5][2 / 2]"), std::string("5"));
    CHECK_EQ(evaluated("[4, 5][number('1')]"), std::string("5"));
    CHECK_EQ(evaluated("[$(Value), $(Reference)][1]"), std::string("C1"));
    CHECK((valueOf("[1, 'a']") == SymbolValue(SymbolArray{{Number{1.0, 0}, std::string("a")}})));
    CHECK((valueOf("[[1.0]]") == SymbolValue(SymbolArray{{SymbolArray{{Number{1.0, -1}}}}})));

    CHECK_EQ(evaluationError("[1, 2][2]"), std::string("[1, 2] has no element 2: its elements are numbered 0 to 1"));
    CHECK_EQ(evaluationError("[][0]"), std::string("[] has no element 0: it is empty"));
    CHECK_EQ(evaluationError("[1, 2][-1]"), std::string("an array's elements are numbered 0, 1, 2 and on, and -1 is not one of those numbers"));
    CHECK_EQ(evaluationError("[1, 2][0.5]"), std::string("an array's elements are numbered 0, 1, 2 and on, and 0.5 is not one of those numbers"));
    CHECK_EQ(evaluationError("[1, 'a'][1] + 1"), std::string("+ takes a number, but 'a' is text: number(...) reads text as one"));
    CHECK_EQ(evaluationError("string([1, [2, 'x']][1])"), std::string("string writes text, true or false, or a number, but [2, 'x'] is an array"));

    // Compared element by element.
    CHECK(truth("[1, '2'] == ['1', 2] && [1, 2] != [1, 2, 3] && [1, 2] != [2, 1] && [[1]] == [[1.0]] && [] == []"));
    CHECK_EQ(truthError("[1, true] == [1, 1]"), std::string("== compares like with like, but true is true or false, and 1 is a number"));

    CHECK_EQ(transformError("A = [1, 2]"), std::string("at column 5: a field is set to text, a number or null, but [1, 2] is an array"));
    CHECK_EQ(transformError("A = $(B)[0]"), std::string("at column 5: [] takes an array, but $(B) is text"));
    CHECK_EQ(transformError("A = [1, 2]['a']"), std::string("at column 12: [] takes a number, but 'a' is text: number(...) reads text as one"));
    CHECK_EQ(transformError("A = [1, 2] ++ 'x'"), std::string("at column 5: ++ takes text, but [1, 2] is an array"));
    CHECK_EQ(transformError("A = string([1])"), std::string("at column 12: string writes text, true or false, or a number, but [1] is an array"));
    CHECK_EQ(transformError("A = [1, 2"), std::string("at column 10: expected , or ], found the end"));
    CHECK_EQ(transformError("A = [1][0"), std::string("at column 10: expected an operator or ], found the end"));
    CHECK_EQ(predicateError("[1] == 1"), std::string("at column 8: == compares like with like, but [1] is an array, and 1 is a number"));
    CHECK_EQ(predicateError("[true]"), std::string("at column 1: a predicate must be true or false, but [true] is an array"));

    // In a list of changes too.
    const auto both = parseSymbolTransform("[A = [1, 'x'][1], B = [2][0]]");
    REQUIRE_OK(both);
    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const auto made = assignments(*both, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(made);
    CHECK((made->fields == std::vector<FieldAssignment>{{"A", "x"}, {"B", "2"}}));
}

TEST_CASE("functions are written {PARAMETER -> VALUE}, and called on each element") {
    CHECK_EQ(evaluated("filter([1, 'x', '4k7', 2], {element -> isNumeric(element)})"), std::string("[1, 4k7, 2]"));
    CHECK_EQ(evaluated("map([1, 2, 3], {n -> n * 2})"), std::string("[2, 4, 6]"));
    CHECK_EQ(evaluated("map(['1k', '4k7'], {v -> rkm(number(v) * 2, 'R')})"), std::string("[2k, 9k4]"));
    CHECK_EQ(evaluated("map([], {n -> n})"), std::string("[]"));
    CHECK_EQ(evaluated("filter(['a', 'b'], {x -> 'true' if x == 'a' else '0'})"), std::string("[a]"));  // text taken as true or false
    CHECK_EQ(evaluated("{x -> x}"), std::string("{x -> ...}"));

    // A function reads the parameters of those it is written in, the innermost
    // of a name first, and the use's fields.
    CHECK_EQ(evaluated("map([1, 2], {a -> map([10, 20], {b -> a + b})})"), std::string("[[11, 21], [12, 22]]"));
    CHECK_EQ(evaluated("map([1, 2], {a -> map([10, 20], {a -> a + 1})})"), std::string("[[11, 21], [11, 21]]"));
    CHECK_EQ(evaluated("map(['x'], {f -> f ++ $(Value)})"), std::string("[xv]"));
    CHECK_EQ(evaluated("map(['2'], {number -> number(number) + 1})"), std::string("[3]"));  // a function's name is no parameter's

    // A function worked out is called as one written there is, with the
    // parameters it was made among.
    CHECK_EQ(evaluated("map([3, 4], [{x -> x * 2}][0])"), std::string("[6, 8]"));
    CHECK_EQ(evaluated("filter([1, 2], {x -> x > 1} if true else 0)"), std::string("[2]"));
    CHECK_EQ(evaluated("map([1, 2], {a -> map([10], [{b -> a * b}][0])[0]})"), std::string("[10, 20]"));
    CHECK((valueOf("{x -> x}") == SymbolValue(SymbolFunction{{"x"}, P{"x"}, {}})));
    CHECK((valueOf("map([1], {a -> {b -> a}})[0]") == SymbolValue(SymbolFunction{{"b"}, P{"a"}, {{"a", Number{1.0, 0}}}})));

    // containsMatching calls it on no element after the first it gives true for.
    CHECK(truth("containsMatching([1, 'x', 3], {e -> e == 'x'})"));
    CHECK(truth("containsMatching([1, 'x'], {e -> e > 0})"));
    CHECK(!truth("containsMatching([], {e -> e})"));
    CHECK(!truth("containsMatching([1, 2], {e -> e > 2})"));
    CHECK_EQ(truthError("containsMatching(['x', 1], {e -> e > 0})"), std::string("> takes a number, but 'x' is text: number(...) reads text as one"));
    CHECK(truth("containsMatching(['R1', 'C1'], {r -> $(Reference) == r})"));

    CHECK_EQ(evaluationError("filter([1, 2], [{x -> x}][0])"), std::string("filter's function must give true or false, but 1 is a number"));
    CHECK_EQ(evaluationError("filter([1, 2], {x -> [x] if x > 1 else true})"), std::string("filter's function must give true or false, but [2] is an array"));
    CHECK_EQ(evaluationError("map([1], [1][0])"), std::string("map takes a function, but 1 is a number"));
    CHECK_EQ(evaluationError("map([1][0], {x -> x})"), std::string("map takes an array, but 1 is a number"));

    CHECK_EQ(transformError("A = filter([1], {x -> 1})[0]"),
             std::string("at column 17: filter's function must give true or false, but {x -> 1} gives a number"));
    CHECK_EQ(transformError("A = string(containsMatching([1], {x -> [x]}))"),
             std::string("at column 34: containsMatching's function must give true or false, but {x -> [x]} gives an array"));
    CHECK_EQ(transformError("A = map([1], 1)[0]"), std::string("at column 14: map takes a function, but 1 is a number"));
    CHECK_EQ(transformError("A = map(1, {x -> x})[0]"), std::string("at column 9: map takes an array, but 1 is a number"));
    CHECK_EQ(transformError("A = map([1], {x -> y})[0]"),
             std::string("at column 20: y is not a value: a field's value is written $(y), and text is quoted; the parameter here is x"));
    CHECK_EQ(transformError("A = map([1], {x -> map([2], {y -> z})})[0]"),
             std::string("at column 35: z is not a value: a field's value is written $(z), and text is quoted; the parameters here are x and y"));
    CHECK_EQ(transformError("A = map([1], {true -> 1})[0]"),
             std::string("at column 15: expected the name of the function's parameter, as in {element -> isNumeric(element)}, found true"));
    CHECK_EQ(transformError("A = map([1], {a -> a -> 1})[0]"), std::string("at column 22: expected an operator or }, found ->"));
    CHECK_EQ(transformError("A = map([1], {a -> 1)[0]"), std::string("at column 21: expected an operator or }, found )"));
    CHECK_EQ(transformError("A = {x -> x}"), std::string("at column 5: a field is set to text, a number or null, but {x -> x} is a function"));
    CHECK_EQ(predicateError("{x -> x} == {x -> x}"), std::string("at column 1: == compares no functions, and {x -> x} is one"));
    CHECK_EQ(predicateError("contains([{x -> x}], {x -> x})"), std::string());  // never equal, but not refused
}

TEST_CASE("any, all, none and contains look through arrays") {
    CHECK(truth("any([false, true]) && !any([false]) && !any([])"));
    CHECK(truth("all([true, '1']) && !all([true, false]) && all([])"));
    CHECK(truth("none([false, '0']) && !none([false, true]) && none([])"));
    CHECK(truth("any(map(['C1', 'R5'], {r -> r ~~ 'R.*'}))"));
    // Every element is looked at.
    CHECK_EQ(truthError("any([true, 1])"), std::string("any's elements must be true or false, but 1 is a number"));
    CHECK_EQ(truthError("all([false, 'x'])"), std::string("all's elements must be true or false, and 'x' is neither (true and 1 are true, false and 0 false)"));
    CHECK_EQ(truthError("none([[true]])"), std::string("none's elements must be true or false, but [true] is an array"));

    // As == finds them, where it compares them.
    CHECK(truth("contains([1, 'a', true, [2]], '1') && contains([1, 'a', true, [2]], [2]) && contains(['4k7'], 4700)"));
    CHECK(truth("contains(['R1', 'C1'], $(Reference)) && contains([1, 'x'], 'x')"));
    CHECK(!truth("contains([true], 1) || contains([], 1) || contains([{x -> x}], 1) || contains(['1k'], 1020)"));

    CHECK_EQ(predicateError("any([1], [2])"), std::string("at column 1: any takes one argument, not 2"));
    CHECK_EQ(predicateError("contains('a', 'a')"), std::string("at column 10: contains takes an array, but 'a' is text"));
}

TEST_CASE("arrays and functions built by hand are checked and evaluated") {
    using A = ArrayExpression;
    using Fn = FunctionExpression;
    const qicad::Schematic schematic = parsed({{1, "C1", "v"}});
    const SymbolUse use(symbolAt(schematic, 0));
    const SymbolExpression array = A{{C{1.0}, V{"Value"}}};
    CHECK(typeOf(array).value_or(SymbolValueType::Text) == SymbolValueType::Array);
    CHECK(typeOf(F{"[]", {array, C{1.0}}}).value_or(SymbolValueType::Text) == SymbolValueType::Dynamic);
    CHECK(typeOf(Fn{{"n"}, P{"n"}}).value_or(SymbolValueType::Text) == SymbolValueType::Function);
    CHECK((evaluate(F{"[]", {array, C{1.0}}}, use).value_or(SymbolValue()) == SymbolValue(std::string("v"))));
    const auto marked = evaluate(F{"map", {array, Fn{{"n"}, F{"++", {P{"n"}, C{"!"}}}}}}, use);
    REQUIRE_OK(marked);
    CHECK((*marked == SymbolValue(SymbolArray{{std::string("1!"), std::string("v!")}})));

    const auto unbound = typeOf(F{"map", {array, Fn{{"n"}, P{"m"}}}});
    REQUIRE(!unbound);
    CHECK_EQ(unbound.error().message, std::string("there is no parameter m here"));
    const auto unnamed = evaluate(Fn{{"a", ""}, C{1.0}}, use);
    REQUIRE(!unnamed);
    CHECK_EQ(unnamed.error().message, std::string("a function's parameters must have names"));
    const auto none = evaluate(Fn{{}, C{1.0}}, use);
    REQUIRE(!none);
    CHECK_EQ(none.error().message, std::string("a function must have a parameter"));
    const auto twice = typeOf(Fn{{"a", "b", "a"}, C{1.0}});
    REQUIRE(!twice);
    CHECK_EQ(twice.error().message, std::string("a names two of a function's parameters"));
    const auto folded = evaluate(F{"foldl", {array, Fn{{"s", "x"}, F{"++", {P{"x"}, P{"s"}}}}}}, use);
    REQUIRE_OK(folded);
    CHECK((*folded == SymbolValue(std::string("v1"))));
    const auto counted = typeOf(F{"foldr", {array, Fn{{"x"}, P{"x"}}}});
    REQUIRE(!counted);
    CHECK_EQ(counted.error().message,
             std::string("foldr calls its function with two values, an element and the value so far, but argument 2 has one parameter"));
    const auto gives = typeOf(F{"filter", {array, Fn{{"n"}, C{1.0}}}});
    REQUIRE(!gives);
    CHECK_EQ(gives.error().message, std::string("filter's function must give true or false, but argument 2 gives a number"));

    // As the text form reads them.
    const auto read = parseSymbolTransform("A = map([1, 'a'], {x -> x ++ $(B)})[0]");
    REQUIRE_OK(read);
    const SymbolExpression expected = F{"[]", {F{"map", {A{{C{Number{1.0, 0}}, C{"a"}}}, Fn{{"x"}, F{"++", {P{"x"}, V{"B"}}}}}}, C{Number{0.0, 0}}}};
    CHECK((std::get<FieldTransform>(*read).value == expected));
    const auto two = parseSymbolTransform("A = foldl([1], {a, x -> a})");
    REQUIRE_OK(two);
    CHECK((std::get<FieldTransform>(*two).value == SymbolExpression(F{"foldl", {A{{C{Number{1.0, 0}}}}, Fn{{"a", "x"}, P{"a"}}}})));
}

TEST_CASE("a function takes several parameters, each named once") {
    CHECK_EQ(evaluated("{a, b -> a}"), std::string("{a, b -> ...}"));
    CHECK((valueOf("{a, b -> b}") == SymbolValue(SymbolFunction{{"a", "b"}, P{"b"}, {}})));
    CHECK_EQ(transformError("A = map([1], {a, a -> 1})[0]"), std::string("at column 18: a names two of the function's parameters"));
    CHECK_EQ(transformError("A = map([1], {a, -> 1})[0]"),
             std::string("at column 18: expected the name of the function's parameter, as in {element -> isNumeric(element)}, found ->"));
    CHECK_EQ(transformError("A = map([1], {a b -> 1})[0]"), std::string("at column 17: expected , or -> after the parameters' names, found b"));
    CHECK_EQ(transformError("A = map([1], {a, if -> 1})[0]"),
             std::string("at column 18: expected the name of the function's parameter, as in {element -> isNumeric(element)}, found if"));
    // An inner function's parameter hides an outer's, and is named once.
    CHECK_EQ(transformError("A = foldl([1], {a, x -> map([2], {a -> y})})"),
             std::string("at column 40: y is not a value: a field's value is written $(y), and text is quoted; the parameters here are a and x"));

    // Each takes as many values as its function is called with.
    CHECK_EQ(transformError("A = map([1], {a, b -> 1})[0]"),
             std::string("at column 14: map calls its function with one value, an element, but {a, b -> 1} has two parameters"));
    CHECK_EQ(transformError("A = string(filter([1], {a, b -> true}))"),
             std::string("at column 24: filter calls its function with one value, an element, but {a, b -> true} has two parameters"));
    CHECK_EQ(transformError("A = foldl([1], {a -> a})"),
             std::string("at column 16: foldl calls its function with two values, the value so far and an element, but {a -> a} has one parameter"));
    CHECK_EQ(evaluationError("map([1], [{a, b -> a}][0])"),
             std::string("map calls its function with one value, an element, but {a, b -> ...} has two parameters"));
    CHECK_EQ(evaluationError("foldr([1, 2], [{a -> a}][0])"),
             std::string("foldr calls its function with two values, an element and the value so far, but {a -> ...} has one parameter"));
}

TEST_CASE("foldl and foldr fold an array with a function of two parameters") {
    CHECK_EQ(evaluated("foldl([1, 2, 3, 4], {a, x -> a - x})"), std::string("-8"));  // ((1 - 2) - 3) - 4
    CHECK_EQ(evaluated("foldr([1, 2, 3, 4], {x, a -> x - a})"), std::string("-2"));  // 1 - (2 - (3 - 4))
    CHECK_EQ(evaluated("foldl(['a', 'b', 'c'], {s, x -> '(' ++ s ++ x ++ ')'})"), std::string("((ab)c)"));
    CHECK_EQ(evaluated("foldr(['a', 'b', 'c'], {x, s -> '(' ++ x ++ s ++ ')'})"), std::string("(a(bc))"));
    CHECK_EQ(evaluated("foldl(['4k7', '1k', '10k'], {m, x -> x if number(x) > number(m) else m})"), std::string("10k"));

    // One element is the value, the function not called.
    CHECK_EQ(evaluated("foldl([[7]], {a, x -> 0})"), std::string("[7]"));
    CHECK_EQ(evaluated("foldr([7], {x, a -> [x]})"), std::string("7"));
    CHECK_EQ(evaluationError("foldl([], {a, x -> a})"), std::string("foldl folds an array from its first element, and [] has none"));
    CHECK_EQ(evaluationError("foldr(filter([1], {x -> false}), {x, a -> a})"), std::string("foldr folds an array from its last element, and [] has none"));

    // What it gives is known only when it is worked out.
    CHECK_EQ(evaluated("foldl([1, 2], {a, x -> a + x}) * 10"), std::string("30"));
    CHECK_EQ(evaluationError("foldl(['a', 'b'], {a, x -> a ++ x}) * 10"), std::string("* takes a number, but 'ab' is text: number(...) reads text as one"));
    CHECK(typeOf(expressionOf("foldl([1], {a, x -> a})")).value_or(SymbolValueType::Text) == SymbolValueType::Dynamic);

    // As other functions are, a function worked out, and one written in another.
    CHECK_EQ(evaluated("foldl([2, 3, 4], [{a, x -> a * x}][0])"), std::string("24"));
    CHECK_EQ(evaluated("foldl([1, 2, 3], map([10], {k -> {a, x -> a + x + k}})[0])"), std::string("26"));
    CHECK_EQ(evaluated("map([1, 2], {k -> foldl([10, 20], {a, x -> a + x * k})})"), std::string("[30, 50]"));
    CHECK_EQ(evaluated("foldl([[1, 2], [3]], {a, x -> string(length(a)) ++ string(length(x))})"), std::string("21"));

    CHECK_EQ(transformError("A = foldl('ab', {a, x -> a})"), std::string("at column 11: foldl takes an array, but 'ab' is text"));
    CHECK_EQ(transformError("A = foldr([1], 1)"), std::string("at column 16: foldr takes a function, but 1 is a number"));
    CHECK_EQ(transformError("A = foldr([1])"), std::string("at column 5: foldr takes two arguments, not 1"));
}

TEST_CASE("concat joins text and numbers, and length counts elements") {
    CHECK_EQ(evaluated("concat([1, 'b', 2.50, '4k7'], ', ')"), std::string("1, b, 2.5, 4k7"));
    CHECK_EQ(evaluated("concat(map([1, 2], {n -> n * 1000}), '/')"), std::string("1000/2000"));
    CHECK_EQ(evaluated("concat(['a', 'b'], '')"), std::string("ab"));
    CHECK_EQ(evaluated("concat(['a', 'b'], 1)"), std::string("a1b"));  // the separator as ++ takes text
    CHECK_EQ(evaluated("concat(['a'], '-')"), std::string("a"));
    CHECK_EQ(evaluated("concat([], '-')"), std::string(""));
    CHECK_EQ(evaluationError("concat(['a', true], ', ')"),
             std::string("concat joins text, and numbers as text, but true is true or false: string(...) writes it as text"));
    CHECK_EQ(evaluationError("concat([[1]], ', ')"), std::string("concat joins text, and numbers as text, but [1] is an array"));
    CHECK_EQ(evaluationError("concat([{x -> x}], ', ')"), std::string("concat joins text, and numbers as text, but {x -> ...} is a function"));
    CHECK_EQ(transformError("A = concat('a')"), std::string("at column 5: concat takes two arguments, not 1"));
    CHECK_EQ(transformError("A = concat('ab', ',')"), std::string("at column 12: concat takes an array, but 'ab' is text"));
    CHECK_EQ(transformError("A = concat(['a'], [','])"), std::string("at column 19: concat takes text, but [','] is an array"));

    CHECK_EQ(evaluated("length([1, [2, 3], {x -> x}])"), std::string("3"));
    CHECK_EQ(evaluated("length([])"), std::string("0"));
    CHECK_EQ(evaluated("length(filter([1, 2, 3], {n -> n > 1})) + 1"), std::string("3"));
    CHECK((valueOf("length([1, 2])") == SymbolValue(Number{2.0, 0})));
    CHECK_EQ(transformError("A = length('abc')"), std::string("at column 12: length takes an array, but 'abc' is text"));
    CHECK_EQ(transformError("A = length()"), std::string("at column 5: length takes one argument, not 0"));
}

TEST_CASE("connectedNets reads the connectivity a use is given") {
    CHECK_EQ(evaluationError("connectedNets()"),
             std::string("connectedNets has no nets to read: the symbol's use was given no connectivity (SymbolUse::connectivity)"));
    CHECK(typeOf(F{"connectedNets", {}}).value_or(SymbolValueType::Text) == SymbolValueType::Array);
    CHECK_EQ(transformError("A = connectedNets(1)"), std::string("at column 5: connectedNets takes no arguments, not 1"));
    CHECK_EQ(transformError("A = connectedNets"),
             std::string("at column 5: connectedNets is not a value: a field's value is written $(connectedNets), and text is quoted"));

    // R1 pin 2 and R2 pin 1 are on MID.
    auto read = qicad::Schematic::parse(wired({{1, "R1", "1k"}, {3, "R2", "1k"}}, wire("12.54", "27.46") + label("label", "MID", "20")));
    REQUIRE_OK(read);
    qicad::Schematic schematic = std::move(*read);
    schematic.setStandardInputs(qicad::Environment{});
    schematic.startJob<JobKind::Connectivity>();
    schematic.waitForJobs();
    const auto nets = schematic.connectivity();
    REQUIRE(nets != nullptr);
    REQUIRE(nets->sheets.size() == 1);
    SymbolUse use(symbolAt(schematic, 1), nets->sheets[0].path);
    use.connectivity = nets.get();
    use.item = 1;
    const auto found = evaluate(expressionOf("connectedNets()"), use);
    REQUIRE_OK(found);
    CHECK((*found == SymbolValue(SymbolArray{{std::string("/MID"), std::string("unconnected-(R2-Pad2)")}})));
    use.sheetPath = "/elsewhere";
    const auto elsewhere = evaluate(expressionOf("connectedNets()"), use);
    REQUIRE(!elsewhere);
    CHECK_EQ(elsewhere.error().message, std::string("connectedNets has no nets to read: the connectivity given has no sheet '/elsewhere'"));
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
    CHECK(check("$(Value) ++ '!' === '${CAP}!'", onA));
    CHECK(check("$(Value) == '100nF' && $(Value) === '${CAP}'", onA));
    CHECK(check("number($(Value)) == 1e-7", onA));
    CHECK(check("$(Value) == 1e-7 && $(Value) == 100", onA));
    CHECK(!check("$(Value) === 100", onA));  // ${CAP} is not a number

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
    const auto swapped = transformed(transform("[Value = $(Reference), Reference = $(Value), Count = number($(Value)) + 1]"), use);
    REQUIRE_OK(swapped);
    CHECK_EQ(field(swapped->symbol, "Value"), std::string("C1"));
    CHECK_EQ(field(swapped->symbol, "Reference"), std::string("1"));
    CHECK_EQ(field(swapped->symbol, "Count"), std::string("2"));

    const auto made = assignments(transform("[B = 1, A = $(B)]"), use);
    REQUIRE_OK(made);
    CHECK((made->fields == std::vector<FieldAssignment>{{"B", "1"}, {"A", ""}}));

    // Built by hand, a field set twice or with no name is refused as it is applied.
    const auto twice = assignments(MultiTransform{{FieldTransform{"A", C{"1"}}, FieldTransform{"A", C{"2"}}}}, use);
    REQUIRE(!twice);
    CHECK_EQ(twice.error().message, std::string("A is set twice: every change reads the symbol as it was, so set each once"));
    const auto unnamed = transformed(FieldTransform{"", C{"1"}}, use);
    REQUIRE(!unnamed);
    CHECK(unnamed.error().code == qicad::ErrorCode::InvalidArgument);
    const auto failing = transformed(transform("[A = 1, B = number($(Value)) / 0]"), use);
    REQUIRE(!failing);
    CHECK_EQ(failing.error().message, std::string("setting B: 1 / 0 divides by zero"));
}

TEST_CASE("setting a symbol's Reference on a use sets that use's") {
    const qicad::Schematic schematic = parsed({{1, "C1", "1"}, {2, "C2", "2", {{rootPath + "/a", "C2"}, {rootPath + "/b", "C102"}}}, {3, "C3", "3", {}}});
    const SymbolTransform rename = transform("Reference = 'C' ++ number($(Value)) + 10");

    // With one use, the record and the property.
    const auto one = transformed(rename, SymbolUse(symbolAt(schematic, 0)));
    REQUIRE_OK(one);
    CHECK_EQ(field(one->symbol, "Reference"), std::string("C11"));
    CHECK_EQ(recorded(one->symbol, rootPath), std::string("C11"));
    const auto none = transformed(rename, SymbolUse(symbolAt(schematic, 2)));
    REQUIRE_OK(none);
    CHECK_EQ(field(none->symbol, "Reference"), std::string("C13"));

    // With several, the use given, and not the property, which may be another's.
    const auto onB = transformed(rename, SymbolUse(symbolAt(schematic, 1), rootPath + "/b", "demo"));
    REQUIRE_OK(onB);
    CHECK_EQ(recorded(onB->symbol, rootPath + "/b"), std::string("C12"));
    CHECK_EQ(recorded(onB->symbol, rootPath + "/a"), std::string("C2"));
    CHECK_EQ(field(onB->symbol, "Reference"), std::string("C2"));
    // A use not recorded is recorded, beside the others.
    const auto onC = transformed(rename, SymbolUse(symbolAt(schematic, 1), rootPath + "/c", "demo"));
    REQUIRE_OK(onC);
    CHECK_EQ(recorded(onC->symbol, rootPath + "/c"), std::string("C12"));
    CHECK_EQ(onC->symbol.instances.size(), std::size_t{1});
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

TEST_CASE("modifyItems changes the fields of the symbols chosen") {
    qicad::Schematic schematic = example();
    const SymbolTransform count = transform("[Value = '1µF', Modification Count = 1 if $(Modification Count) == '' else number($(Modification Count)) + 1]");
    const auto report = schematic.modifyItems({}, predicate("$(Value) == '100nF' && $(Reference) ~~ 'C.*' && $(Reference) != 'C12'"), count);
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{1});
    CHECK_EQ(report->changed, std::size_t{1});
    CHECK(report->sheets.empty());
    REQUIRE(report->changes.size() == 2);
    const ItemChange expected{std::nullopt, "SymbolInstance", symbolAt(schematic, 0).uuid(), rootPath, "/", "C1", "Value", "100nF", "1µF"};
    CHECK(report->changes[0] == expected);
    CHECK_EQ(report->changes[1].field, std::string("Modification Count"));
    CHECK(!report->changes[1].before);
    CHECK(report->changes[1].after == std::optional<std::string>("1"));
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("1µF"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Value"), std::string("100nF"));
    CHECK_EQ(field(symbolAt(schematic, 3), "Value"), std::string("100nF"));
    CHECK_EQ(schematic.undoName().value_or(""), std::string("Modify items"));

    // The new field is hidden, at the symbol, in the default font.
    const Property& added = symbolAt(schematic, 0).properties.back();
    CHECK_EQ(added.name, std::string("Modification Count"));
    CHECK(added.hide == std::optional<bool>(true));
    CHECK(added.position.position == symbolAt(schematic, 0).position().position);
    CHECK(added.text.font.height == std::optional<double>(1.27));

    // It counts on, and is written and read back.
    REQUIRE_OK(schematic.modifyItems({}, predicate("$(Reference) == 'C1'"), count));
    CHECK_EQ(field(symbolAt(schematic, 0), "Modification Count"), std::string("2"));
    const auto written = schematic.serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(property \"Modification Count\" \"2\" (at 10 20 0) (hide yes) (effects (font (size 1.27 1.27))))") != std::string::npos);
    const auto reread = qicad::Schematic::parse(*written);
    REQUIRE_OK(reread);
    CHECK(reread->items() == schematic.items());

    // Nothing chosen, nothing changed.
    const auto none = schematic.modifyItems({}, predicate("$(Value) == 'nothing'"), count);
    REQUIRE_OK(none);
    CHECK_EQ(none->matched, std::size_t{0});
    REQUIRE(schematic.undo());
    CHECK_EQ(field(symbolAt(schematic, 0), "Modification Count"), std::string("1"));
}

TEST_CASE("modifyItems reads text variables expanded") {
    qicad::Schematic schematic = parsed({{1, "C1", "${CAP}"}, {2, "C2", "100nF"}, {3, "C3", "${OTHER}"}});
    const auto project = qicad::Project::parse(R"({"text_variables": {"CAP": "100nF", "OTHER": "1nF"}})");
    REQUIRE_OK(project);
    qicad::Environment environment;
    environment.project = &*project;
    const auto expanded = schematic.modifyItems(environment, predicate("$(Value) == '100nF'"), transform("Note = $(Value) ++ '/' ++ $$(Value)"));
    REQUIRE_OK(expanded);
    CHECK_EQ(expanded->matched, std::size_t{2});
    CHECK_EQ(field(symbolAt(schematic, 0), "Note"), std::string("100nF/${CAP}"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Note"), std::string("100nF/100nF"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Note"), std::string());

    const auto literal = schematic.modifyItems(environment, predicate("$(Value) ~~~ '\\$\\{.*\\}'"), transform("Value = '10nF'"));
    REQUIRE_OK(literal);
    CHECK_EQ(literal->changed, std::size_t{2});
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("10nF"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Value"), std::string("100nF"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Value"), std::string("10nF"));
}

TEST_CASE("modifyItems changes nothing when a symbol cannot be changed") {
    qicad::Schematic schematic = parsed({{1, "C1", "1"}, {2, "C2", "two"}, {3, "C3", "3"}});
    const auto changed = schematic.modifyItems({}, predicate("@type == 'SymbolInstance'"), transform("Value = number($(Value)) * 2"));
    REQUIRE(!changed);
    CHECK_EQ(changed.error().message, std::string("C2 on /: setting Value: number reads SI or RKM notation, and 'two' is not a number"));
    CHECK(!schematic.canUndo());
    CHECK_EQ(field(symbolAt(schematic, 0), "Value"), std::string("1"));

    const auto badPattern = schematic.modifyItems({}, F{"~~", {V{"Value"}, C{"["}}}, transform("Value = 1"));
    REQUIRE(!badPattern);
    CHECK(badPattern.error().code == qicad::ErrorCode::InvalidValue);
}

TEST_CASE("modifyItems looks at each use of a sheet") {
    Hierarchy project;
    const auto passed = project.schematic.modifyItems(project.environment, predicate("$(Value) == '2'"), transform("Reference = 'G' ++ $(Value)"),
                                                        project.files({project.childPath()}));
    REQUIRE_OK(passed);
    CHECK_EQ(passed->matched, std::size_t{1});
    REQUIRE(passed->changes.size() == 1);
    CHECK_EQ(passed->changes[0].sheetName, std::string("/B/"));
    CHECK_EQ(passed->changes[0].name, std::string("X2"));
    CHECK(passed->changes[0].file && fs::equivalent(*passed->changes[0].file, project.childPath()));
    REQUIRE(passed->sheets.size() == 1);
    CHECK(!project.schematic.canUndo());  // the root has nothing in scope
    const SymbolInstanceItem& x = symbolAt(*project.child(), 0);
    CHECK_EQ(recorded(x, pathA), std::string("X1"));
    CHECK_EQ(recorded(x, pathB), std::string("G2"));
    CHECK_EQ(field(x, "Reference"), std::string("X1"));  // A's, first by page number

    // Y1 is recorded on A only: once a reference changes, every use is.
    const auto renamed = project.schematic.modifyItems(project.environment, predicate("$(Reference) == 'Y1'"), transform("Reference = 'Z9'"),
                                                         project.files({project.childPath()}));
    REQUIRE_OK(renamed);
    CHECK_EQ(renamed->changes.size(), std::size_t{2});
    const SymbolInstanceItem& y = symbolAt(*project.child(), 1);
    CHECK_EQ(recorded(y, pathA), std::string("Z9"));
    CHECK_EQ(recorded(y, pathB), std::string("Z9"));
    CHECK_EQ(field(y, "Reference"), std::string("Z9"));
}

TEST_CASE("modifyItems refuses to give a shared field two values") {
    Hierarchy project;
    const auto clash = project.schematic.modifyItems(project.environment, predicate("$(Reference) ~~ 'X.*'"), transform("Note = $(Value)"),
                                                       project.files({project.childPath()}));
    REQUIRE(!clash);
    CHECK(clash.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK_EQ(clash.error().message, std::string("X1: Note would be '1' on /A/ and '2' on /B/, but it is one field, shared by every use of the sheet"));
    CHECK_EQ(field(symbolAt(*project.child(), 0), "Note"), std::string());

    // As stored, they agree.
    const auto stored = project.schematic.modifyItems(project.environment, predicate("$(Reference) ~~ 'X.*'"), transform("Note = $$(Value)"),
                                                        project.files({project.childPath()}));
    REQUIRE_OK(stored);
    CHECK_EQ(stored->changes.size(), std::size_t{1});
    CHECK_EQ(stored->changes[0].sheetName, std::string("/A/"));
    CHECK_EQ(field(symbolAt(*project.child(), 0), "Note"), std::string("${Gain}"));
}

TEST_CASE("modifyItems gives connectedNets the nets of each use") {
    // R1 pin 2 and R2 pin 1 on MID, R2 pin 2 on the global VOUT, both of R3's
    // pins on LOOP; R1 pin 1 alone.
    auto read = qicad::Schematic::parse(wired({{1, "R1", "1k"}, {3, "R2", "1k"}, {6, "R3", "1k"}},
                                              wire("12.54", "27.46") + label("label", "MID", "20") + wire("32.54", "40") + label("global_label", "VOUT", "40") +
                                                  wire("57.46", "62.54") + label("label", "LOOP", "60")));
    REQUIRE_OK(read);
    qicad::Schematic schematic = std::move(*read);
    const auto report =
        schematic.modifyItems({}, predicate("$(Reference) ~~ 'R.*'"), transform("[Nets = concat(connectedNets(), ' '), Count = length(connectedNets())]"));
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{3});
    CHECK_EQ(field(symbolAt(schematic, 0), "Nets"), std::string("unconnected-(R1-Pad1) /MID"));
    CHECK_EQ(field(symbolAt(schematic, 0), "Count"), std::string("2"));
    CHECK_EQ(field(symbolAt(schematic, 1), "Nets"), std::string("/MID VOUT"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Nets"), std::string("/LOOP"));
    CHECK_EQ(field(symbolAt(schematic, 2), "Count"), std::string("1"));

    // The predicate reads them too, and a function in an array does.
    const auto out = schematic.modifyItems({}, predicate("contains(connectedNets(), 'VOUT')"), transform("Mark = 'out'"));
    REQUIRE_OK(out);
    CHECK_EQ(out->matched, std::size_t{1});
    CHECK_EQ(field(symbolAt(schematic, 1), "Mark"), std::string("out"));
    const auto inside = schematic.modifyItems({}, predicate("any(map([1], [{x -> contains(connectedNets(), '/LOOP')}][0]))"), transform("Mark = 'loop'"));
    REQUIRE_OK(inside);
    CHECK_EQ(inside->matched, std::size_t{1});
    CHECK_EQ(field(symbolAt(schematic, 2), "Mark"), std::string("loop"));
    const auto alone = schematic.modifyItems({}, predicate("containsMatching(connectedNets(), {n -> n ~~ 'unconnected-.*'})"), transform("Mark = 'alone'"));
    REQUIRE_OK(alone);
    CHECK_EQ(alone->matched, std::size_t{1});
    CHECK_EQ(field(symbolAt(schematic, 0), "Mark"), std::string("alone"));
}

TEST_CASE("modifyItems reads connectedNets on each use of a sheet") {
    // The child's X1 (X2 on B) has pin 2 on the local label OUT, pin 1 alone.
    Hierarchy project(wired({{1, "X1", "1k", {{pathA, "X1"}, {pathB, "X2"}}}}, wire("12.54", "20") + label("label", "OUT", "20"), childUuid));
    const auto clash = project.schematic.modifyItems(project.environment, predicate("$(Value) == '1k'"), transform("Nets = concat(connectedNets(), ' ')"),
                                                       project.files({project.childPath()}));
    REQUIRE(!clash);
    CHECK_EQ(clash.error().message, std::string("X1: Nets would be 'unconnected-(X1-Pad1) /A/OUT' on /A/ and 'unconnected-(X2-Pad1) /B/OUT' on /B/, "
                                                "but it is one field, shared by every use of the sheet"));

    const auto renamed = project.schematic.modifyItems(project.environment, predicate("contains(connectedNets(), '/B/OUT')"),
                                                         transform("Reference = 'Q' ++ string(length(connectedNets()))"), project.files({project.childPath()}));
    REQUIRE_OK(renamed);
    CHECK_EQ(renamed->matched, std::size_t{1});
    const SymbolInstanceItem& x = symbolAt(*project.child(), 0);
    CHECK_EQ(recorded(x, pathA), std::string("X1"));
    CHECK_EQ(recorded(x, pathB), std::string("Q2"));
}

TEST_CASE("modifyItems takes the files, the hierarchy below them, or the project") {
    // Every placed symbol: sheets, which have fields too, are left alone.
    const SymbolPredicate all = predicate("@type == 'SymbolInstance'");
    const SymbolTransform mark = transform("Mark = 'yes'");
    {
        Hierarchy project;
        const auto root = project.schematic.modifyItems(project.environment, all, mark);
        REQUIRE_OK(root);
        CHECK_EQ(root->changed, std::size_t{1});
        CHECK(root->sheets.empty());
        CHECK_EQ(field(symbolAt(project.schematic, 0), "Mark"), std::string("yes"));
    }
    {
        Hierarchy project;
        const auto below = project.schematic.modifyItems(project.environment, all, mark, project.files({project.path()}, ItemScope::Extent::Hierarchy));
        REQUIRE_OK(below);
        CHECK_EQ(below->changed, std::size_t{3});
        CHECK_EQ(below->sheets.size(), std::size_t{1});
        CHECK_EQ(field(symbolAt(*project.child(), 1), "Mark"), std::string("yes"));
        CHECK(project.schematic.canUndo());
    }
    {
        Hierarchy project;
        const auto everything = project.schematic.modifyItems(project.environment, all, mark, {ItemScope::Extent::Project, {}});
        REQUIRE_OK(everything);
        CHECK_EQ(everything->changed, std::size_t{3});
        // The child's symbols, used twice, are each counted once.
        CHECK_EQ(everything->changes.size(), std::size_t{3});
    }
    {
        Hierarchy project;
        const auto nowhere = project.schematic.modifyItems(project.environment, all, mark, project.files({project.path().parent_path() / "other.kicad_sch"}));
        REQUIRE(!nowhere);
        CHECK(nowhere.error().code == qicad::ErrorCode::InvalidArgument);
        CHECK(nowhere.error().message.ends_with("other.kicad_sch is not a sheet of the project"));
    }
}

// --- attributes and replacing symbols --------------------------------------------------

namespace {

    using A = AttributeValueExpression;

    std::string libraryPin(const std::string& number, const std::string& at) {
        return "(pin passive line (at " + at + ") (length 1.27) (name \"~\" " + std::string(effects) + ") (number \"" + number + "\" " + effects + "))";
    }

    std::string libraryField(const std::string& name, const std::string& value, const std::string& at) {
        return "(property \"" + name + "\" \"" + value + "\" (at " + at + ") " + effects + ")";
    }

    /// The cached definitions of the tests below: a capacitor, a resistor with
    /// pins 1 and 3, left out of the BoM, and a part of two units.
    std::string definitions() {
        return "(symbol \"Device:C\" (pin_names (offset 0.254)) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " +
               libraryField("Reference", "C", "0 2.54 0") + libraryField("Value", "C", "0 -2.54 0") +
               libraryField("Footprint", "Capacitor_SMD:C_0402", "1 2 0") + " (symbol \"C_1_1\" " + libraryPin("1", "0 3.81 270") +
               libraryPin("2", "0 -3.81 90") + "))" + "(symbol \"Device:R\" (exclude_from_sim no) (in_bom no) (on_board yes) (in_pos_files yes) " +
               libraryField("Reference", "R", "0 2.54 0") + libraryField("Value", "R", "0 -2.54 0") +
               libraryField("Footprint", "Resistor_SMD:R_0603", "0 0 0") + libraryField("Tolerance", "1%", "2 0 0") + " (symbol \"R_1_1\" " +
               libraryPin("1", "0 3.81 270") + libraryPin("3", "0 -3.81 90") + "))" +
               "(symbol \"Device:Dual\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " +
               libraryField("Reference", "U", "0 2.54 0") + libraryField("Value", "Dual", "0 -2.54 0") + " (symbol \"Dual_1_1\" " +
               libraryPin("1", "0 3.81 270") + ") (symbol \"Dual_2_1\" " + libraryPin("2", "0 3.81 270") + "))";
    }

    /// A capacitor C`n` at (n * 10, 20), with pins 1 and 2 (UUIDs ...a1 and
    /// ...a2), its Reference at (x, 18) and Value at (x, 22), and `more`.
    std::string capacitor(int n, const std::string& libraryId = "Device:C", const std::string& more = "") {
        const std::string x = std::to_string(n * 10);
        return "(symbol (lib_id \"" + libraryId + "\") (at " + x +
               " 20 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom no) (on_board yes) (in_pos_files yes) (dnp no) "
               "(uuid \"e0000000-0000-4000-8000-0000000000" +
               std::to_string(10 + n) + "\") (property \"Reference\" \"C" + std::to_string(n) + "\" (at " + x + " 18 0) " + effects +
               ") (property \"Value\" \"100n\" (at " + x + " 22 0) " + effects + ") (property \"Extra\" \"x\" (at " + x + " 24 0) " + effects +
               ")" + more + " (pin \"1\" (uuid \"f0000000-0000-4000-8000-0000000000a" + std::to_string(n) +
               "\")) (pin \"2\" (uuid \"f0000000-0000-4000-8000-0000000000b" + std::to_string(n) + "\")) (instances (project \"demo\" (path \"" +
               rootPath + "\" (reference \"C" + std::to_string(n) + "\") (unit 1)))))";
    }

    qicad::Schematic withDefinitions(const std::string& items) {
        auto result = qicad::Schematic::parse("(kicad_sch (version 20261015) (generator \"test\") (uuid \"" + rootUuid +
                                              "\") (paper \"A4\") (lib_symbols " + definitions() + ")" + items +
                                              " (sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE_OK(result);
        return std::move(*result);
    }

    /// The use of `schematic`'s symbol at `index` on the root, with its definition.
    SymbolUse useOf(const qicad::Schematic& schematic, std::size_t index) {
        SymbolUse use(symbolAt(schematic, index), rootPath, "demo");
        use.definition = schematic.librarySymbol(symbolAt(schematic, index));
        return use;
    }

    /// Whether `predicate` passes on `use`.
    bool passes(const std::string& text, const SymbolUse& use) {
        const auto passed = matches(predicate(text), use);
        REQUIRE_OK(passed);
        return *passed;
    }

    const Property* propertyOf(const SymbolInstanceItem& symbol, const std::string& name) {
        const auto found = std::ranges::find(symbol.properties, name, &Property::name);
        return found == symbol.properties.end() ? nullptr : &*found;
    }

    bool near(const qicad::Point2d& point, double x, double y) {
        return std::abs(point.x() - x) < 1e-9 && std::abs(point.y() - y) < 1e-9;
    }

    /// The definitions of `withDefinitions()`, by library ID, as a library would give them.
    SymbolDefinitions library() {
        auto schematic = std::make_shared<qicad::Schematic>(withDefinitions(""));
        return [schematic](std::string_view id) -> qicad::Result<std::shared_ptr<const qicad::Symbol>> {
            const qicad::Symbol* found = schematic->librarySymbol(id);
            if (found == nullptr) {
                return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument, std::string("no symbol ") + std::string(id)});
            }
            return std::make_shared<const qicad::Symbol>(*found);
        };
    }

}  // namespace

TEST_CASE("@ attributes read the placed symbol and its definition") {
    const qicad::Schematic schematic = withDefinitions(capacitor(1));
    const SymbolUse use = useOf(schematic, 0);
    CHECK(passes("@symbol == 'Device:C' && @library == 'Device' && @name == 'C' && @sheetPath == '" + rootPath + "'", use));
    CHECK(passes("@positionX == 10 && @positionY == 20 && @orientation == 0 && !@mirrorX && !@mirrorY", use));
    CHECK(passes("@unit == 1 && @bodyStyle == 1", use));
    CHECK(passes("@excludeFromBoM && !@excludeFromSimulation && !@excludeFromBoard && !@excludeFromPositionFiles && !@doNotPopulate", use));
    CHECK(passes("@showsPinNumbers && @showsPinNames && @pinNamePositionOffset == 0.254", use));
    // A definition's attribute needs the definition.
    const auto without = matches(predicate("@showsPinNames"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!without);
    CHECK_EQ(without.error().message, std::string("@showsPinNames is of the symbol's definition, and it has none"));

    CHECK((typeOf(A{"orientation"}) == qicad::Result<SymbolValueType>(SymbolValueType::Number)));
    CHECK_EQ(predicateError("@nope"), std::string("at column 1: there is no attribute @nope (a field's value is written $(...))"));
    CHECK_EQ(predicateError("@ == 1"), std::string("at column 2: expected an attribute's name right after @"));
}

TEST_CASE("transforms set @ attributes, and null resets") {
    const SymbolTransform expected = MultiTransform{{
        AttributeTransform{"positionX", F{"+", {A{"positionX"}, C{5.0}}}},
        FieldTransform{"Footprint", C{SymbolNull{}}},
        AttributeTransform{"mirrorX", C{true}},
    }};
    CHECK((transform("[@positionX = @positionX + 5, Footprint = null, @mirrorX = true]") == expected));

    CHECK_EQ(transformError("@nope = 1"), std::string("at column 1: there is no attribute @nope (a field's value is written $(...))"));
    CHECK_EQ(transformError("@sheetPath = 'x'"), std::string("at column 1: @sheetPath cannot be set"));
    CHECK_EQ(transformError("@symbol = null"), std::string("at column 11: @symbol is set to text, but null is null"));
    CHECK_EQ(transformError("@unit = 'x'"), std::string("at column 9: @unit is set to a number, but 'x' is text: number(...) reads text as one"));
    CHECK_EQ(transformError("[@symbol = 'a:b', @name = 'c']"),
             std::string("at column 19: @symbol and @name both replace the symbol: set one of @symbol, @library and @name"));
    CHECK_EQ(transformError("[@unit = 1, @unit = 2]"), std::string("at column 13: @unit is set twice: every change reads the symbol as it was, so set each once"));
    CHECK_EQ(transformError("Value = null"), std::string("at column 9: Value cannot be reset: every symbol has one"));
    // A field may be named so, quoted.
    CHECK((transform("'@unit' = 1") == SymbolTransform(FieldTransform{"@unit", C{1.0}})));
    CHECK_EQ(transformError("X = {null -> 1}"), std::string("at column 6: expected the name of the function's parameter, as in {element -> isNumeric(element)}, found null"));
    // Null equals null alone; nothing else takes it.
    CHECK((valueOf("null == null") == SymbolValue(true)));
    CHECK((valueOf("(1 if false else null) != 'x'") == SymbolValue(true)));
    CHECK((valueOf("(1 if false else null) == ''") == SymbolValue(false)));
    CHECK_EQ(evaluationError("string(1 if false else null)"), std::string("string writes text, true or false, or a number, but null is null"));

    // Made as it is applied, a type it cannot take is refused.
    const qicad::Schematic schematic = withDefinitions(capacitor(1));
    const auto wrong = assignments(AttributeTransform{"unit", C{"x"}}, useOf(schematic, 0));
    REQUIRE(!wrong);
    CHECK_EQ(wrong.error().message, std::string("setting @unit: its value must be a number, but it is text: number(...) reads text as one"));
    CHECK_EQ(transformError("@doNotPopulate = null"), std::string("at column 18: @doNotPopulate is set to true or false, but null is null"));
    CHECK_EQ(transformError("@unit = null"), std::string("at column 9: @unit is set to a number, but null is null"));
    const auto unreset = assignments(transform("@unit = 1 if false else null"), useOf(schematic, 0));
    REQUIRE(!unreset);
    CHECK_EQ(unreset.error().message, std::string("setting @unit: @unit cannot be reset"));
    const auto made = assignments(transform("[@doNotPopulate = 'true', @unit = 1, Extra = null]"), useOf(schematic, 0));
    REQUIRE_OK(made);
    CHECK((made->attributes == std::vector<AttributeAssignment>{{"doNotPopulate", true}, {"unit", Number{1.0, 0}}}));
    CHECK((made->fields == std::vector<FieldAssignment>{{"Extra", std::nullopt}}));
}

TEST_CASE("moving a symbol moves its fields with it") {
    const qicad::Schematic schematic = withDefinitions(capacitor(1));
    const auto moved = transformed(transform("[@positionX = 30, @orientation = 90]"), useOf(schematic, 0));
    REQUIRE_OK(moved);
    const SymbolInstanceItem& symbol = moved->symbol;
    CHECK(near(symbol.position().position, 30, 20));
    CHECK_EQ(symbol.position().angle.degrees(), 90.0);
    // Reference was 2 above; turned anticlockwise, it is 2 to the left.
    CHECK(near(propertyOf(symbol, "Reference")->position.position, 28, 20));
    CHECK(near(propertyOf(symbol, "Value")->position.position, 32, 20));
    CHECK(!moved->definition);

    const auto flipped = transformed(transform("@mirrorX = true"), useOf(schematic, 0));
    REQUIRE_OK(flipped);
    CHECK((flipped->symbol.mirror == std::optional<Mirror>(Mirror{true, false})));
    CHECK(near(propertyOf(flipped->symbol, "Value")->position.position, 10, 18));

    // Any angle, as given.
    const auto skewed = transformed(transform("@orientation = 45"), useOf(schematic, 0));
    REQUIRE_OK(skewed);
    CHECK_EQ(skewed->symbol.position().angle.degrees(), 45.0);
    CHECK(near(propertyOf(skewed->symbol, "Reference")->position.position, 10 - std::sqrt(2.0), 20 - std::sqrt(2.0)));
}

TEST_CASE("flags, units and fields set and reset") {
    const qicad::Schematic schematic = withDefinitions(capacitor(1) + capacitor(2, "Device:Dual"));
    const auto flags = transformed(transform("[@excludeFromBoM = null, @doNotPopulate = true, @excludeFromBoard = 'true']"), useOf(schematic, 0));
    REQUIRE_OK(flags);
    CHECK(flags->symbol.inBom);  // as Device:C has it
    CHECK(flags->symbol.doNotPopulate);
    CHECK(!flags->symbol.onBoard);

    // A field reset takes the definition's, placed as the symbol is; one the
    // definition has not goes.
    const auto reset = transformed(transform("[Footprint = null, Extra = null]"), useOf(schematic, 0));
    REQUIRE_OK(reset);
    const Property* footprint = propertyOf(reset->symbol, "Footprint");
    REQUIRE(footprint != nullptr);
    CHECK_EQ(footprint->text.text, std::string("Capacitor_SMD:C_0402"));
    CHECK(near(footprint->position.position, 11, 18));
    CHECK(propertyOf(reset->symbol, "Extra") == nullptr);
    const auto orphan = transformed(transform("Extra = null"), SymbolUse(symbolAt(schematic, 0)));
    REQUIRE(!orphan);
    CHECK_EQ(orphan.error().message, std::string("setting Extra: the symbol has no definition to reset it from"));

    // Units are the definition's, and set for the use (and the symbol, which
    // records no other).
    const auto second = transformed(transform("@unit = 2"), useOf(schematic, 1));
    REQUIRE_OK(second);
    CHECK((second->symbol.unit == std::optional<std::int64_t>(2)));
    CHECK((second->symbol.instances[0].paths[0].unit == std::optional<std::int64_t>(2)));
    CHECK(passes("@unit == 2", SymbolUse(second->symbol, rootPath, "demo")));
    const auto third = transformed(transform("@unit = 3"), useOf(schematic, 1));
    REQUIRE(!third);
    CHECK_EQ(third.error().message, std::string("setting @unit: Device:Dual has no unit 3"));
    const auto noStyle = transformed(transform("@bodyStyle = 2"), useOf(schematic, 0));
    REQUIRE(!noStyle);
    CHECK_EQ(noStyle.error().message, std::string("setting @bodyStyle: Device:C has no body style 2"));

    // The pin display is the definition's, so changes a copy of it.
    const auto hidden = transformed(transform("[@showsPinNumbers = false, @pinNamePositionOffset = 0]"), useOf(schematic, 0));
    REQUIRE_OK(hidden);
    REQUIRE(hidden->definition != nullptr);
    CHECK((hidden->definition->pinNumbers()->hide == std::optional<bool>(true)));
    CHECK((hidden->definition->pinNames()->offset == std::optional<double>(0.0)));
    CHECK(passes("!@showsPinNumbers && @pinNamePositionOffset == 0", [&] {
        SymbolUse after(hidden->symbol);
        after.definition = hidden->definition.get();
        return after;
    }()));
}

TEST_CASE("replacing a symbol keeps its placement and fields, and remakes its pins") {
    const qicad::Schematic schematic = withDefinitions(capacitor(1));
    const auto replaced = transformed(transform("@symbol = 'Device:R'"), useOf(schematic, 0), library());
    REQUIRE_OK(replaced);
    const SymbolInstanceItem& symbol = replaced->symbol;
    CHECK_EQ(symbol.libraryId, std::string("Device:R"));
    CHECK(!symbol.libraryName);
    REQUIRE(replaced->definition != nullptr);
    CHECK_EQ(replaced->definition->libraryId(), std::string("Device:R"));
    CHECK(near(symbol.position().position, 10, 20));
    // Its fields kept, the new ones added where the definition puts them.
    CHECK_EQ(field(symbol, "Value"), std::string("100n"));
    CHECK_EQ(field(symbol, "Extra"), std::string("x"));
    CHECK_EQ(field(symbol, "Tolerance"), std::string("1%"));
    CHECK(near(propertyOf(symbol, "Tolerance")->position.position, 12, 20));
    CHECK_EQ(field(symbol, "Footprint"), std::string("Resistor_SMD:R_0603"));
    // Pin 1 keeps its identity; pin 3 takes pin 2's.
    REQUIRE(symbol.pins.size() == 2);
    CHECK_EQ(symbol.pins[0].number, std::string("1"));
    CHECK_EQ(symbol.pins[0].uuid->str(), std::string("f0000000-0000-4000-8000-0000000000a1"));
    CHECK_EQ(symbol.pins[1].number, std::string("3"));
    CHECK_EQ(symbol.pins[1].uuid->str(), std::string("f0000000-0000-4000-8000-0000000000b1"));
    // Its flags kept, unless reset from the new definition.
    CHECK(!symbol.inBom);
    const auto withFlags = transformed(transform("[@name = 'R', @excludeFromBoM = null, Footprint = null]"), useOf(schematic, 0), library());
    REQUIRE_OK(withFlags);
    CHECK(!withFlags->symbol.inBom);
    CHECK_EQ(field(withFlags->symbol, "Footprint"), std::string("Resistor_SMD:R_0603"));

    const auto missing = transformed(transform("@library = 'Other'"), useOf(schematic, 0), library());
    REQUIRE(!missing);
    CHECK_EQ(missing.error().message, std::string("setting @library: no symbol Other:C"));
    const auto unfound = transformed(transform("@symbol = 'Device:R'"), useOf(schematic, 0));
    REQUIRE(!unfound);
    CHECK_EQ(unfound.error().message, std::string("setting @symbol: replacing a symbol needs its symbol libraries, and there are none"));
    // Its unit must be the new definition's.
    const qicad::Schematic dual = withDefinitions(capacitor(1, "Device:Dual", "").replace(capacitor(1, "Device:Dual", "").find("(unit 1)"), 8, "(unit 2)"));
    const auto lost = transformed(transform("@symbol = 'Device:C'"), useOf(dual, 0), library());
    REQUIRE(!lost);
    CHECK_EQ(lost.error().message, std::string("setting @symbol: Device:C has no unit 2"));
}

TEST_CASE("modifyItems caches the definitions symbols are given") {
    const fs::path directory = fs::temp_directory_path() / "qicad_modify_symbols_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    {
        std::ofstream out(directory / "Device.kicad_sym", std::ios::binary);
        out << "(kicad_symbol_lib (version 20261015) (generator \"test\") (symbol \"R\" (exclude_from_sim no) (in_bom yes) (on_board yes) "
               "(in_pos_files yes) "
            << libraryField("Reference", "R", "0 2.54 0") << libraryField("Value", "R", "0 -2.54 0") << " (symbol \"R_1_1\" "
            << libraryPin("1", "0 3.81 270") << libraryPin("2", "0 -3.81 90") << ")))";
    }
    {
        std::ofstream out(directory / "sym-lib-table", std::ios::binary);
        out << "(sym_lib_table (version 7) (lib (name \"Device\")(type \"KiCad\")(uri \"" << (directory / "Device.kicad_sym").generic_string()
            << "\")(options \"\")(descr \"\")))";
    }
    auto opened = qicad::SymbolLibraries::open(std::nullopt, directory / "sym-lib-table");
    REQUIRE_OK(opened);
    qicad::Environment environment;
    environment.symbolLibraries = opened->value;

    qicad::Schematic schematic = withDefinitions(capacitor(1) + capacitor(2) + capacitor(3));
    const auto cacheNames = [&schematic] {
        std::vector<std::string> out;
        for (const auto& entry : schematic.librarySymbols()) {
            out.push_back(qicad::get<qicad::Symbol>(entry).libraryId());
        }
        return out;
    };

    // Replaced, it caches the library's definition beside the one others use.
    const auto replaced = schematic.modifyItems(environment, predicate("$(Reference) == 'C1'"), transform("@symbol = 'Device:R'"));
    REQUIRE_OK(replaced);
    CHECK_EQ(replaced->changed, std::size_t{1});
    REQUIRE(!replaced->changes.empty());
    CHECK_EQ(replaced->changes[0].field, std::string("@symbol"));
    CHECK((replaced->changes[0].before == std::optional<std::string>("Device:C")));
    CHECK((replaced->changes[0].after == std::optional<std::string>("Device:R")));
    CHECK_EQ(symbolAt(schematic, 0).libraryId, std::string("Device:R"));
    CHECK(!symbolAt(schematic, 0).libraryName);
    // The cached R is the library's, which differs from the one cached before,
    // still used by none: it is replaced.
    CHECK((cacheNames() == std::vector<std::string>{"Device:C", "Device:R", "Device:Dual"}));
    CHECK((schematic.librarySymbol("Device:R")->inBom() == std::optional<bool>(true)));
    REQUIRE(symbolAt(schematic, 0).pins.size() == 2);

    // A definition's attribute set on one of two sharing it gives that one its
    // own; set on the other, they share it again.
    const auto one = schematic.modifyItems(environment, predicate("$(Reference) == 'C2'"), transform("@showsPinNumbers = false"));
    REQUIRE_OK(one);
    CHECK_EQ(symbolAt(schematic, 1).libraryId, std::string("Device:C"));
    CHECK((symbolAt(schematic, 1).libraryName == std::optional<std::string>("C_1")));
    CHECK((cacheNames() == std::vector<std::string>{"Device:C", "Device:R", "Device:Dual", "C_1"}));
    const qicad::Symbol* own = schematic.librarySymbol("C_1");
    REQUIRE(own != nullptr);
    CHECK((own->pinNumbers()->hide == std::optional<bool>(true)));
    bool renamed = false;
    for (const auto& item : own->items()) {
        if (const auto* body = qicad::getIf<SymbolBody>(&item)) {
            renamed = body->name == "C_1_1_1";
        }
    }
    CHECK(renamed);
    CHECK(!passes("@showsPinNumbers", useOf(schematic, 1)));
    CHECK(passes("@showsPinNumbers", useOf(schematic, 2)));

    const auto other = schematic.modifyItems(environment, predicate("$(Reference) == 'C3'"), transform("@showsPinNumbers = false"));
    REQUIRE_OK(other);
    CHECK((symbolAt(schematic, 2).libraryName == std::optional<std::string>("C_1")));
    CHECK((cacheNames() == std::vector<std::string>{"Device:R", "Device:Dual", "C_1"}));

    // Written and read back, it is the same.
    const auto written = schematic.serialize();
    REQUIRE_OK(written);
    auto reread = qicad::Schematic::parse(*written);
    REQUIRE_OK(reread);
    CHECK((reread->librarySymbols() == schematic.librarySymbols()));
    CHECK((symbolAt(*reread, 2).libraryName == std::optional<std::string>("C_1")));
    fs::remove_all(directory);
}
