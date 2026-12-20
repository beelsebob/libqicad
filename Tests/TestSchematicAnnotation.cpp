/// @file
/// Annotating schematics: Schematic::annotate() and Schematic::clearAnnotation().
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/Annotation.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Annotation.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    namespace erc = qicad::erc;
    using qicad::detail::DesignatorHistory;
    using qicad::schematic::AnnotationNumbering;
    using qicad::schematic::AnnotationOptions;
    using qicad::schematic::AnnotationOrder;
    using qicad::schematic::AnnotationReport;
    using qicad::schematic::AnnotationScope;
    using qicad::schematic::SymbolInstanceItem;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    const std::string rootUuid = "a0000000-0000-4000-8000-000000000001";
    const std::string sheetA = "a0000000-0000-4000-8000-00000000000a";
    const std::string sheetB = "a0000000-0000-4000-8000-00000000000b";
    const std::string rootPath = "/" + rootUuid;

    /// The UUID of the symbol tests call `n`.
    std::string id(int n) {
        return "e0000000-0000-4000-8000-000000" + std::to_string(100000 + n);
    }

    /// A placed symbol, with a record for each of `uses`: path and reference.
    /// Its Reference field is the first's.
    struct Part {
        int n = 0;
        std::string reference;
        double x = 0;
        double y = 0;
        std::string library = "L:R";
        int unit = 1;
        std::string value = "v";
        std::vector<std::pair<std::string, std::string>> uses = {{rootPath, reference}};
        std::string project = "demo";
    };

    std::string text(const Part& part) {
        const std::string unit = std::to_string(part.unit);
        std::string out = "(symbol (lib_id \"" + part.library + "\") (at " + std::to_string(part.x) + " " + std::to_string(part.y) + " 0) (unit " + unit +
                          ") (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"" + id(part.n) +
                          "\") (property \"Reference\" \"" + part.reference + "\" (at 0 0 0) " + effects + ") (property \"Value\" \"" + part.value +
                          "\" (at 0 0 0) " + effects + ")";
        if (!part.uses.empty()) {
            out += " (instances (project \"" + part.project + "\"";
            for (const auto& [path, reference] : part.uses) {
                out += " (path \"" + path + "\" (reference \"" + reference + "\") (unit " + unit + "))";
            }
            out += "))";
        }
        return out + ")";
    }

    std::string parts(const std::vector<Part>& all) {
        std::string out;
        for (const Part& part : all) {
            out += text(part);
        }
        return out;
    }

    /// A sheet symbol at `x`, on the sheet at `parent`.
    std::string sheet(const std::string& uuid, const std::string& name, const std::string& file, const std::string& page, double x = 10,
                      const std::string& parent = rootPath) {
        return "(sheet (at " + std::to_string(x) +
               " 10) (size 10 10) (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) (stroke (width 0) (type solid)) (fill (color 0 0 0 0)) (uuid \"" +
               uuid + "\") (property \"Sheetname\" \"" + name + "\" (at 10 9 0) " + effects + ") (property \"Sheetfile\" \"" + file + "\" (at 10 21 0) " +
               effects + ") (instances (project \"demo\" (path \"" + parent + "\" (page \"" + page + "\")))))";
    }

    /// A schematic with a single-unit L:R and L:C, and an L:U of four units.
    std::string document(const std::string& items, const std::string& uuid = rootUuid, const std::string& page = "1") {
        const auto symbol = [](const std::string& name, int units) {
            std::string out = "(symbol \"L:" + name + "\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)";
            for (int unit = 1; unit <= units; ++unit) {
                out += " (symbol \"" + name + "_" + std::to_string(unit) + "_1\" (pin passive line (at 0 0 0) (length 1) (name \"\" " + effects +
                       ") (number \"" + std::to_string(unit) + "\" " + effects + ")))";
            }
            return out + ")";
        };
        return "(kicad_sch (version 20261130) (generator \"test\") (uuid \"" + uuid + "\") (paper \"A4\") (lib_symbols " + symbol("R", 1) + symbol("C", 1) +
               symbol("U", 4) + ")" + items + "(sheet_instances (path \"/\" (page \"" + page + "\"))))";
    }

    qicad::Schematic parsed(const std::string& items) {
        auto result = qicad::Schematic::parse(document(items));
        REQUIRE_OK(result);
        return std::move(*result);
    }

    qicad::Environment environment() {
        qicad::Environment out;
        out.projectPath = fs::temp_directory_path() / "qicad_annotation_test" / "demo.kicad_pro";
        return out;
    }

    /// The base reference recorded for symbol `n` of `schematic` on the sheet at `path`.
    std::string reference(const qicad::Schematic& schematic, int n, const std::string& path = rootPath) {
        for (const auto& item : schematic.items()) {
            const auto* symbol = qicad::getIf<SymbolInstanceItem>(&item);
            if (symbol && symbol->uuid() == qicad::Uuid(id(n))) {
                for (const auto& project : symbol->instances) {
                    for (const auto& instance : project.paths) {
                        if (instance.path == path) {
                            return instance.reference.value_or("(none)");
                        }
                    }
                }
                return "(no record)";
            }
        }
        return "(no symbol)";
    }

    /// The Reference field of symbol `n`.
    std::string field(const qicad::Schematic& schematic, int n) {
        for (const auto& item : schematic.items()) {
            const auto* symbol = qicad::getIf<SymbolInstanceItem>(&item);
            if (symbol && symbol->uuid() == qicad::Uuid(id(n))) {
                return std::ranges::find(symbol->properties, "Reference", &qicad::schematic::Property::name)->text.text;
            }
        }
        return "(no symbol)";
    }

    /// The references of symbols 1, 2, ... of `all` once annotated, in turn.
    std::string annotated(const std::vector<Part>& all, const AnnotationOptions& options = {}, const qicad::Project* project = nullptr,
                          AnnotationReport* report = nullptr) {
        qicad::Schematic schematic = parsed(parts(all));
        qicad::Environment where = environment();
        where.project = project;
        auto done = schematic.annotate(where, options);
        REQUIRE_OK(done);
        std::string out;
        for (const Part& part : all) {
            out += (out.empty() ? "" : " ") + reference(schematic, part.n);
        }
        if (report) {
            *report = std::move(*done);
        }
        return out;
    }

    qicad::Project project(const std::string& settings) {
        auto result = qicad::Project::parse("{\"schematic\": " + settings + "}");
        REQUIRE_OK(result);
        return std::move(*result);
    }

    AnnotationOptions resetting(bool regroup = false) {
        AnnotationOptions out;
        out.reset = true;
        out.regroupUnits = regroup;
        return out;
    }

    /// A root with R1 (page 1) over a sheet file placed twice, as A (page 3)
    /// and B (page 2), each with symbols 11 and 12.
    class Hierarchy {
    public:
        explicit Hierarchy(const std::string& child, const std::string& root = parts({{.n = 1, .reference = "R?"}}), const std::string& pageA = "3") {
            static int count = 0;
            _directory = fs::temp_directory_path() / ("qicad_annotation_test_" + std::to_string(count++));
            fs::remove_all(_directory);
            fs::create_directories(_directory);
            std::ofstream(_directory / "child.kicad_sch") << document(child, "b0000000-0000-4000-8000-000000000001");
            std::ofstream(path()) << document(root + sheet(sheetA, "A", "child.kicad_sch", pageA) + sheet(sheetB, "B", "child.kicad_sch", "2"));
            environment.projectPath = _directory / "demo.kicad_pro";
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

        /// The sheets' document as the hierarchy now has it.
        std::shared_ptr<const qicad::Schematic> child() const {
            auto read = environment.schematicCache->get(childPath(), "demo");
            REQUIRE_OK(read);
            return *read;
        }

        qicad::Schematic schematic;
        qicad::Environment environment;

    private:
        fs::path _directory;
    };

    const std::string pathA = rootPath + "/" + sheetA;
    const std::string pathB = rootPath + "/" + sheetB;

    std::vector<Part> childParts(const std::string& first, const std::string& second) {
        return {
            {.n = 11, .reference = first, .x = 10, .uses = {{pathA, first}, {pathB, first}}},
            {.n = 12, .reference = second, .x = 20, .uses = {{pathA, second}, {pathB, second}}}};
    }

}  // namespace

TEST_CASE("annotation: references taken apart") {
    using qicad::detail::referenceParts;
    CHECK((referenceParts("R12") == qicad::detail::ReferenceParts{"R", true, 12}));
    CHECK((referenceParts("R01") == qicad::detail::ReferenceParts{"R", true, 1}));
    CHECK((referenceParts("R?") == qicad::detail::ReferenceParts{"R", false, std::nullopt}));
    CHECK((referenceParts("R??") == qicad::detail::ReferenceParts{"R?", false, std::nullopt}));
    CHECK((referenceParts("IC2A") == qicad::detail::ReferenceParts{"IC2A", false, std::nullopt}));
    CHECK((referenceParts("") == qicad::detail::ReferenceParts{"", false, std::nullopt}));
    // Too long for a number, but numbered.
    CHECK((referenceParts("R99999999999999999999") == qicad::detail::ReferenceParts{"R", true, std::nullopt}));
}

TEST_CASE("annotation: the history of references") {
    DesignatorHistory history("C1-3,R2,R5-7");
    CHECK(history.str() == "C1-3,R2,R5-7");
    CHECK(history.rangeEnd("C", 2) == 3);
    CHECK(!history.rangeEnd("C", 4));
    CHECK(!history.rangeEnd("c", 2));
    CHECK(!history.add("R", 6));
    CHECK(history.add("R", 4));
    CHECK(history.str() == "C1-3,R2,R4-7");
    CHECK(history.add("R", 3));
    CHECK(history.str() == "C1-3,R2-7");
    CHECK(history.add("C", 10));
    CHECK(history.str() == "C1-3,C10,R2-7");

    // Escapes, and overlapping ranges.
    CHECK(DesignatorHistory("X\\-Y1-2,A\\,B3,A\\\\4").str() == "A\\,B3,A\\\\4,X\\-Y1-2");
    CHECK(DesignatorHistory("X\\-Y1-2").rangeEnd("X-Y", 1) == 2);
    // Prefixes are in the order of their bytes, and one alone takes no number.
    CHECK(DesignatorHistory("r1,R,R3,IC2A1,IC10A1").str() == "IC10A1,IC2A1,R3,R,r1");
    CHECK(!DesignatorHistory("R").rangeEnd("R", 0));
    // 0 is written as that, and numbers with no prefix one by one.
    DesignatorHistory zero("R2");
    CHECK(zero.add("R", 0));
    CHECK(zero.add("R", 1));
    CHECK(!zero.add("R", 0));
    CHECK(zero.add("", 1));
    CHECK(zero.add("", 2));
    CHECK(zero.str() == "1,2,R1-2,R");
    CHECK(DesignatorHistory("R1-5,R3-9,R20,R10-12").str() == "R1-12,R20");
    // What cannot be read is kept.
    CHECK(DesignatorHistory("R5-3,,C-2,R1").str() == "R1,R5-3,C-2");
    CHECK(DesignatorHistory("").str().empty());
}

TEST_CASE("annotation: symbols are numbered by prefix and then position") {
    const std::vector<Part> all{
        {.n = 1, .reference = "R?", .x = 20, .y = 10},
        {.n = 2, .reference = "R?", .x = 10, .y = 30},
        {.n = 3, .reference = "R?", .x = 10, .y = 20},
        {.n = 4, .reference = "C?", .x = 50, .y = 50, .library = "L:C"},
        {.n = 5, .reference = "r?", .x = 5, .y = 5}};
    AnnotationReport report;
    CHECK_EQ(annotated(all, {}, nullptr, &report), std::string("R3 R2 R1 C1 r1"));
    CHECK(report.problems.empty());
    CHECK(report.warnings.empty());
    CHECK(report.sheets.empty());
    CHECK(report.usedDesignators == "C1,R1-3,r1");
    REQUIRE(report.changes.size() == 5);
    CHECK(report.changes[0].before == "R?");
    CHECK(report.changes[0].after == "R3");
    CHECK(report.changes[0].sheetPath == rootPath);
    CHECK(report.changes[0].sheetName == "/");
    CHECK(report.changes[0].uuid == qicad::Uuid(id(1)));
    CHECK(report.changes[0].unitSuffix.empty());

    AnnotationOptions byY;
    byY.order = AnnotationOrder::ByY;
    CHECK_EQ(annotated(all, byY), std::string("R1 R3 R2 C1 r1"));
    const qicad::Project asProject = project(R"({"annotation": {"sort_order": 1}})");
    CHECK_EQ(annotated(all, {}, &asProject), std::string("R1 R3 R2 C1 r1"));

    // The UUID decides between symbols in one place.
    CHECK_EQ(annotated({{.n = 2, .reference = "R?"}, {.n = 1, .reference = "R?"}}), std::string("R2 R1"));
}

TEST_CASE("annotation: existing references are kept, or numbered again") {
    // R01 takes 1 and keeps its zero; a reference without a number or `?` needs one.
    const std::vector<Part> all{
        {.n = 1, .reference = "R?", .x = 1},
        {.n = 2, .reference = "R01", .x = 2},
        {.n = 3, .reference = "R3", .x = 3},
        {.n = 4, .reference = "R", .x = 4},
        {.n = 5, .reference = "R?", .x = 5}};
    CHECK_EQ(annotated(all), std::string("R2 R01 R3 R4 R5"));
    CHECK_EQ(annotated(all, resetting()), std::string("R1 R2 R3 R4 R5"));

    AnnotationOptions after;
    after.firstFreeAfter = 2;
    CHECK_EQ(annotated(all, after), std::string("R4 R01 R3 R5 R6"));
    const qicad::Project asProject = project(R"({"annotate_start_num": 100})");
    CHECK_EQ(annotated(all, {}, &asProject), std::string("R101 R01 R3 R102 R103"));

    // A prefix ending in a digit has its own numbers: R1? is given 1, making
    // another R11, which the check finds.
    AnnotationReport report;
    CHECK_EQ(annotated({{.n = 1, .reference = "R1?"}, {.n = 2, .reference = "R11"}}, {}, nullptr, &report), std::string("R11 R11"));
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].check == erc::Check::DuplicateReference);
    CHECK(report.usedDesignators == "R11");
    // No prefix at all: a number alone.
    CHECK_EQ(annotated({{.n = 1, .reference = "?"}, {.n = 2, .reference = "?", .x = 1}}), std::string("1 2"));

    // Nothing needs numbering: nothing changes.
    qicad::Schematic done = parsed(parts({{.n = 1, .reference = "R1"}}));
    const auto nothing = done.annotate(environment());
    REQUIRE_OK(nothing);
    CHECK(nothing->changes.empty());
    CHECK(!nothing->usedDesignators);
    CHECK(!done.canUndo());
}

TEST_CASE("annotation: numbers below 1") {
    // Zero is a number like another; below it, a symbol is left without one.
    const std::vector<Part> all{
        {.n = 1, .reference = "R?", .x = 1}, {.n = 2, .reference = "R7", .x = 2}, {.n = 3, .reference = "R?", .x = 3}, {.n = 4, .reference = "R?", .x = 4}};
    AnnotationOptions options = resetting();
    options.firstFreeAfter = -3;
    AnnotationReport report;
    CHECK_EQ(annotated(all, options, nullptr, &report), std::string("R? R? R0 R1"));
    CHECK(report.changes.size() == 3);
    CHECK(report.usedDesignators == "R1,R");  // A prefix alone stands for 0.
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].check == erc::Check::Unannotated);
}

TEST_CASE("annotation: power symbols and symbols without definitions are not numbered") {
    AnnotationReport report;
    // The undefined symbol's R1 takes no number, but the check finds it.
    CHECK_EQ(annotated({{.n = 1, .reference = "#PWR?"},
                        {.n = 2, .reference = "R1", .library = "L:Gone"},
                        {.n = 3, .reference = "R?"},
                        {.n = 4, .reference = "X?", .library = "L:Gone"}},
                       {}, nullptr, &report),
             std::string("#PWR? R1 R1 X?"));
    REQUIRE(report.problems.size() == 2);
    CHECK(report.problems[0].check == erc::Check::Unannotated);
    CHECK(report.problems[0].items.at(0).reference == "X?");
    CHECK(report.problems[0].items.at(0).uuid == qicad::Uuid(id(4)));
    CHECK(report.problems[1].check == erc::Check::DuplicateReference);

    // Its number may still be in the history.
    const qicad::Project history = project(R"({"reuse_designators": false, "used_designators": "R1"})");
    CHECK_EQ(annotated({{.n = 1, .reference = "R1", .library = "L:Gone"}, {.n = 2, .reference = "R?"}}, {}, &history), std::string("R1 R2"));
}

TEST_CASE("annotation: the annotation check afterwards") {
    AnnotationReport report;
    CHECK_EQ(annotated({{.n = 1, .reference = "R1"}, {.n = 2, .reference = "R1", .x = 5}}, {}, nullptr, &report), std::string("R1 R1"));
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].check == erc::Check::DuplicateReference);
    CHECK(report.problems[0].items.size() == 2);

    (void)annotated({{.n = 1, .reference = "U1", .library = "L:U", .unit = 5}}, {}, nullptr, &report);
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].check == erc::Check::ExtraUnits);

    (void)annotated({{.n = 1, .reference = "U1", .library = "L:U", .value = "a"}, {.n = 2, .reference = "U1", .library = "L:U", .unit = 2, .value = "b"}}, {},
                    nullptr, &report);
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].check == erc::Check::UnitValueMismatch);
    CHECK((std::get<erc::Names>(report.problems[0].detail).names == std::vector<std::string>{"a", "b"}));
}

TEST_CASE("annotation: numbers given before are not given again without reuse") {
    const std::vector<Part> all{{.n = 1, .reference = "R?", .x = 1}, {.n = 2, .reference = "R2", .x = 2}, {.n = 3, .reference = "R?", .x = 3}};
    const std::string history = R"("used_designators": "R1-4,R6")";
    const qicad::Project reusing = project("{" + history + "}");
    const qicad::Project notReusing = project("{\"reuse_designators\": false, " + history + "}");
    AnnotationReport report;
    CHECK_EQ(annotated(all, {}, &reusing, &report), std::string("R1 R2 R3"));
    CHECK(!report.usedDesignators);  // They were there already.
    CHECK_EQ(annotated(all, {}, &notReusing, &report), std::string("R5 R2 R7"));
    CHECK(report.usedDesignators == "R1-7");
    AnnotationOptions reuse;
    reuse.reuseReferences = true;
    CHECK_EQ(annotated(all, reuse, &notReusing), std::string("R1 R2 R3"));

    // A free unit of a package that has a symbol is still given.
    const qicad::Project units = project(R"({"reuse_designators": false, "used_designators": "U1-3"})");
    CHECK_EQ(annotated({{.n = 1, .reference = "U2", .library = "L:U"},
                        {.n = 2, .reference = "U?", .library = "L:U", .unit = 2},
                        {.n = 3, .reference = "U?", .x = 5, .library = "L:U", .unit = 2}},
                       {}, &units),
             std::string("U2 U2 U4"));
    // Joining a package puts nothing in the history.
    CHECK_EQ(annotated({{.n = 1, .reference = "U1", .library = "L:U"}, {.n = 2, .reference = "U?", .library = "L:U", .unit = 2}}, {}, nullptr, &report),
             std::string("U1 U1"));
    CHECK(!report.usedDesignators);

    // A vast range is passed over at once, whatever the prefix.
    const qicad::Project vast = project(R"({"reuse_designators": false, "used_designators": "R1-99999999999999999"})");
    CHECK_EQ(annotated({{.n = 1, .reference = "R?"}}, {}, &vast), std::string("R100000000000000000"));
    // After `R1`, the first number that reads as one past the range.
    CHECK_EQ(annotated({{.n = 1, .reference = "R1?"}}, {}, &vast), std::string("R110000000000000000"));
    const qicad::Project full = project(R"({"reuse_designators": false, "used_designators": "R1-999999999999999999"})");
    qicad::Schematic none = parsed(parts({{.n = 1, .reference = "R?"}}));
    qicad::Environment where = environment();
    where.project = &full;
    const auto refused = none.annotate(where);
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::OutOfRange);
    CHECK(reference(none, 1) == "R?");
}

TEST_CASE("annotation: units share a package where they can") {
    const auto unit = [](int n, const std::string& reference, int index, const std::string& value = "v") {
        return Part{.n = n, .reference = reference, .x = static_cast<double>(n), .library = "L:U", .unit = index, .value = value};
    };
    // Two of unit A need two packages, the B's one each.
    CHECK_EQ(annotated({unit(1, "U?", 1), unit(2, "U?", 1), unit(3, "U?", 2), unit(4, "U?", 2)}), std::string("U1 U2 U1 U2"));
    // Values apart (an empty one is `~`), packages apart.
    CHECK_EQ(annotated({unit(1, "U?", 1, "a"), unit(2, "U?", 2, "b"), unit(3, "U?", 2, "a")}), std::string("U1 U2 U1"));
    CHECK_EQ(annotated({unit(1, "U?", 1, ""), unit(2, "U?", 2, "~")}), std::string("U1 U1"));
    // Values are compared as resolved.
    CHECK_EQ(annotated({unit(1, "U?", 1, "${SYMBOL_NAME}"), unit(2, "U?", 2, "U")}), std::string("U1 U1"));
    // A free unit of a package already there, unless it is before the first number.
    CHECK_EQ(annotated({unit(1, "U3", 1), unit(2, "U?", 2)}), std::string("U3 U1"));
    CHECK_EQ(annotated({unit(1, "U1", 1), unit(2, "U?", 2)}), std::string("U1 U1"));
    AnnotationOptions after;
    after.firstFreeAfter = 5;
    CHECK_EQ(annotated({unit(1, "U1", 1), unit(2, "U?", 2)}, after), std::string("U1 U6"));
    // A single-unit symbol shares with nothing.
    CHECK_EQ(annotated({unit(1, "U1", 1), {.n = 2, .reference = "U?"}}), std::string("U1 U2"));
}

TEST_CASE("annotation: resetting keeps packages together unless regrouping") {
    const auto unit = [](int n, const std::string& reference, int index) {
        return Part{.n = n, .reference = reference, .x = static_cast<double>(n), .library = "L:U", .unit = index};
    };
    // U7 has A and B, U9 A and B, interleaved.
    const std::vector<Part> all{unit(1, "U7", 1), unit(2, "U9", 2), unit(3, "U7", 2), unit(4, "U9", 1)};
    CHECK_EQ(annotated(all, resetting()), std::string("U1 U2 U1 U2"));
    // Afresh, the first A and the first B go together.
    CHECK_EQ(annotated(all, resetting(true)), std::string("U1 U1 U2 U2"));
    // Two of unit A make U7 no package: each is numbered on its own.
    CHECK_EQ(annotated({unit(1, "U7", 1), unit(2, "U7", 1), unit(3, "U7", 2)}, resetting()), std::string("U1 U2 U1"));
    // The first unit looks for room for them all: U1 has an A already.
    const std::vector<Part> partial{unit(1, "U7", 2), unit(2, "U7", 1), unit(3, "U1", 1)};
    AnnotationOptions some = resetting();
    some.scope.extent = AnnotationScope::Extent::Selection;
    some.scope.sheetPath = rootPath;
    some.scope.selected = {qicad::Uuid(id(1)), qicad::Uuid(id(2))};
    CHECK_EQ(annotated(partial, some), std::string("U2 U2 U1"));
    // Only one unit reset: its package's other stays, and it goes where it can.
    some.scope.selected = {qicad::Uuid(id(1))};
    CHECK_EQ(annotated(partial, some), std::string("U1 U7 U1"));

    // A and B of one Value stay together, so cannot join U1, which has a B;
    // unless another Value's A repeats a unit of their reference, which parts
    // them all.
    std::vector<Part> mixed{unit(1, "U7", 1), unit(2, "U7", 2), unit(3, "U1", 2), unit(4, "U7", 3)};
    mixed[3].value = "other";
    some.scope.selected = {qicad::Uuid(id(1)), qicad::Uuid(id(2)), qicad::Uuid(id(4))};
    CHECK_EQ(annotated(mixed, some), std::string("U2 U2 U1 U3"));
    mixed[3].unit = 1;
    CHECK_EQ(annotated(mixed, some), std::string("U1 U2 U1 U3"));
}

TEST_CASE("annotation: each use of a sheet has its own references") {
    Hierarchy hierarchy(parts(childParts("R?", "R?")));
    const auto before = hierarchy.child();
    const auto report = hierarchy.schematic.annotate(hierarchy.environment);
    REQUIRE_OK(report);
    // The root is page 1, B page 2 and A page 3.
    CHECK(reference(hierarchy.schematic, 1) == "R1");
    REQUIRE(report->sheets.size() == 1);
    CHECK(fs::equivalent(report->sheets[0].path, hierarchy.childPath()));
    const qicad::Schematic& child = *report->sheets[0].schematic;
    CHECK_EQ(reference(child, 11, pathB) + reference(child, 12, pathB) + reference(child, 11, pathA) + reference(child, 12, pathA), std::string("R2R3R4R5"));
    CHECK(field(child, 11) == "R2");  // The first use's, B's.
    CHECK(report->changes.size() == 5);
    CHECK(report->changes[1].sheetName == "/B/");
    CHECK(report->problems.empty());

    // The shared document is as it was; the hierarchy has the new one.
    CHECK(reference(*before, 11, pathA) == "R?");
    CHECK(hierarchy.child() == report->sheets[0].schematic);
    CHECK(child.undoName() == "Annotate schematic");
    CHECK(hierarchy.schematic.undoName() == "Annotate schematic");
    CHECK(hierarchy.schematic.undo());
    CHECK(reference(hierarchy.schematic, 1) == "R?");
    CHECK(hierarchy.schematic.redo());

    // Annotating again finds nothing to do, in what was written too.
    REQUIRE_OK(hierarchy.schematic.write(hierarchy.path()));
    REQUIRE_OK(child.write(hierarchy.childPath()));
    auto again = qicad::Schematic::read(hierarchy.path());
    REQUIRE_OK(again);
    hierarchy.environment.schematicCache->clear();
    const auto nothing = again->annotate(hierarchy.environment);
    REQUIRE_OK(nothing);
    CHECK(nothing->changes.empty());
    CHECK(nothing->problems.empty());
}

TEST_CASE("annotation: numbering from the sheet's number") {
    AnnotationOptions options;
    options.numbering = AnnotationNumbering::SheetTimes100;
    Hierarchy hierarchy(parts(childParts("R?", "R?")), parts({{.n = 1, .reference = "R?"}, {.n = 2, .reference = "R201", .x = 1}}));
    REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, options));
    CHECK(reference(hierarchy.schematic, 1) == "R101");
    CHECK(reference(*hierarchy.child(), 11, pathB) == "R202");  // R201 is taken.
    CHECK(reference(*hierarchy.child(), 12, pathB) == "R203");
    CHECK(reference(*hierarchy.child(), 11, pathA) == "R301");

    // A page that is no number counts by its place among the pages: after 1 and 2.
    Hierarchy named(parts(childParts("R?", "R?")), parts({{.n = 1, .reference = "R?"}}), "A1");
    const qicad::Project settings = project(R"({"annotation": {"method": 2}})");
    named.environment.project = &settings;
    REQUIRE_OK(named.schematic.annotate(named.environment));
    CHECK(reference(*named.child(), 11, pathA) == "R3001");

    Hierarchy vast(parts(childParts("R?", "R?")), "", "9000000000000000000");
    const auto refused = vast.schematic.annotate(vast.environment, options);
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::InvalidValue);

    // Page 0 starts at 1, and page -1 at -99.
    Hierarchy zero(parts(childParts("R?", "R?")), "", "0");
    REQUIRE_OK(zero.schematic.annotate(zero.environment, options));
    CHECK(reference(*zero.child(), 11, pathA) == "R1");
    Hierarchy negative(parts(childParts("R5", "R6")), "", "-1");
    options.reset = true;
    REQUIRE_OK(negative.schematic.annotate(negative.environment, options));
    CHECK(reference(*negative.child(), 11, pathA) == "R?");
    CHECK(reference(*negative.child(), 11, pathB) == "R201");
}

TEST_CASE("annotation: pages of one number are taken as they are written") {
    qicad::Environment where = environment();
    const fs::path directory = where.projectPath->parent_path();
    const auto cache = [&](const std::string& file, const std::string& items) {
        auto result = qicad::Schematic::parse(document(items, "b0000000-0000-4000-8000-000000000001"));
        REQUIRE_OK(result);
        where.schematicCache->set(directory / file, std::make_shared<const qicad::Schematic>(std::move(*result)));
    };
    const auto child = [&] {
        auto read = where.schematicCache->get(directory / "child.kicad_sch", "demo");
        REQUIRE_OK(read);
        return *read;
    };
    AnnotationOptions options;
    options.numbering = AnnotationNumbering::SheetTimes100;
    {
        // x01 is before x1, though B is right of A and after it in the file.
        cache("child.kicad_sch", parts(childParts("R?", "R?")));
        qicad::Schematic root = parsed(sheet(sheetA, "A", "child.kicad_sch", "x1", 20) + sheet(sheetB, "B", "child.kicad_sch", "x01", 50));
        REQUIRE_OK(root.annotate(where, options));
        CHECK(reference(*child(), 11, pathB) == "R201");
        CHECK(reference(*child(), 11, pathA) == "R301");
        // The field follows the first use in that order.
        CHECK(field(*child(), 11) == "R201");
    }
    {
        // A, page 2, has the child at page 9; B is the child at page 5, which is
        // before it by number though A's sheets are walked first.
        const std::string inner = "a0000000-0000-4000-8000-00000000000c";
        const std::string pathInner = pathA + "/" + inner;
        std::string both = parts({{.n = 11, .reference = "U?", .library = "L:U", .uses = {{pathInner, "U?"}, {pathB, "U?"}}}});
        // The use on B is of unit 2.
        const std::string was = "(path \"" + pathB + "\" (reference \"U?\") (unit 1))";
        both.replace(both.find(was), was.size(), "(path \"" + pathB + "\" (reference \"U?\") (unit 2))");
        cache("child.kicad_sch", both);
        cache("middle.kicad_sch", sheet(inner, "C", "child.kicad_sch", "9", 10, pathA));
        qicad::Schematic root = parsed(sheet(sheetA, "A", "middle.kicad_sch", "2") + sheet(sheetB, "B", "child.kicad_sch", "5"));
        REQUIRE_OK(root.annotate(where, options));
        CHECK(reference(*child(), 11, pathInner) == "U901");
        CHECK(reference(*child(), 11, pathB) == "U501");
        CHECK(field(*child(), 11) == "U501");
        CHECK(qicad::get<SymbolInstanceItem>(child()->items()[0]).unit == 2);
    }
}

TEST_CASE("annotation: scopes") {
    const auto sheetScope = [](const std::string& path, bool recursive) {
        AnnotationOptions out;
        out.scope.extent = AnnotationScope::Extent::Sheet;
        out.scope.sheetPath = path;
        out.scope.recursive = recursive;
        return out;
    };
    {
        // R1 and R2 outside the scope are taken, in the same file too.
        Hierarchy hierarchy(parts({{.n = 11, .reference = "R?", .uses = {{pathA, "R?"}, {pathB, "R2"}}}}), parts({{.n = 1, .reference = "R1"}}));
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, sheetScope(pathA, true)));
        CHECK(reference(*hierarchy.child(), 11, pathA) == "R3");
        CHECK(reference(*hierarchy.child(), 11, pathB) == "R2");
        CHECK(field(*hierarchy.child(), 11) == "R2");
        CHECK(!hierarchy.schematic.canUndo());
    }
    {
        Hierarchy hierarchy(parts(childParts("R?", "R?")));
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, sheetScope(rootPath, false)));
        CHECK(reference(hierarchy.schematic, 1) == "R1");
        CHECK(reference(*hierarchy.child(), 11, pathA) == "R?");
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, sheetScope(rootPath, true)));
        CHECK(reference(*hierarchy.child(), 12, pathA) == "R5");
        const auto missing = hierarchy.schematic.annotate(hierarchy.environment, sheetScope("/nowhere", true));
        REQUIRE(!missing);
        CHECK(missing.error().code == qicad::ErrorCode::InvalidArgument);
    }
    {
        // A sheet by the name people give it, if it is the only one of that name.
        Hierarchy hierarchy(parts(childParts("R?", "R?")));
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, sheetScope("/A/", true)));
        CHECK(reference(*hierarchy.child(), 11, pathA) == "R1");
        CHECK(reference(*hierarchy.child(), 11, pathB) == "R?");
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, sheetScope("/B", true)));
        CHECK(reference(*hierarchy.child(), 11, pathB) == "R3");
        Hierarchy twins("", sheet("a0000000-0000-4000-8000-00000000000d", "A", "child.kicad_sch", "4"));
        const auto either = twins.schematic.annotate(twins.environment, sheetScope("/A/", true));
        REQUIRE(!either);
        CHECK(either.error().message.find(pathA) != std::string::npos);
    }
    {
        // A group's symbols, and those below a selected sheet when recursive,
        // though not below one in a group.
        const std::string inner = "c0000000-0000-4000-8000-000000000001";
        const std::string outer = "c0000000-0000-4000-8000-000000000002";
        const std::string root = parts({{.n = 1, .reference = "R?", .x = 1}, {.n = 2, .reference = "R?", .x = 2}, {.n = 3, .reference = "R?", .x = 3}}) +
                                 "(group \"\" (uuid \"" + inner + "\") (members \"" + id(3) + "\")) (group \"\" (uuid \"" + outer + "\") (members \"" + inner +
                                 "\" \"" + sheetA + "\"))";
        AnnotationOptions options;
        options.scope.extent = AnnotationScope::Extent::Selection;
        options.scope.sheetPath = rootPath;
        options.scope.selected = {qicad::Uuid(id(2)), qicad::Uuid(outer), qicad::Uuid(sheetB)};
        options.scope.recursive = false;
        Hierarchy hierarchy(parts(childParts("R?", "R?")), root);
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, options));
        CHECK_EQ(reference(hierarchy.schematic, 1) + reference(hierarchy.schematic, 2) + reference(hierarchy.schematic, 3), std::string("R?R1R2"));
        CHECK(reference(*hierarchy.child(), 11, pathB) == "R?");
        options.scope.recursive = true;
        REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, options));
        CHECK(reference(*hierarchy.child(), 11, pathB) == "R3");
        CHECK(reference(*hierarchy.child(), 11, pathA) == "R?");
    }
}

TEST_CASE("annotation: a sheet that cannot be read changes nothing") {
    qicad::Schematic schematic = parsed(parts({{.n = 1, .reference = "R?"}}) + sheet(sheetA, "A", "missing.kicad_sch", "2"));
    CHECK(!schematic.annotate(environment()));
    CHECK(!schematic.clearAnnotation(environment()));
    CHECK(!schematic.canUndo());
}

TEST_CASE("annotation: references are recorded under the project") {
    // With no record, a symbol has its field's reference, and is given one.
    qicad::Schematic schematic = parsed(parts({{.n = 1, .reference = "R?", .uses = {}}}));
    REQUIRE_OK(schematic.annotate(environment()));
    const auto& bare = qicad::get<SymbolInstanceItem>(schematic.items()[0]);
    REQUIRE(bare.instances.size() == 1);
    CHECK(bare.instances[0].name == "demo");
    CHECK(reference(schematic, 1) == "R1");
    CHECK(bare.instances[0].paths[0].unit == 1);
    CHECK(field(schematic, 1) == "R1");

    // Another project's record of the same sheet is left, behind this one's.
    qicad::Schematic copied = parsed(parts({{.n = 1, .reference = "R?", .uses = {{rootPath, "R?"}}, .project = "old"}}));
    REQUIRE_OK(copied.annotate(environment()));
    const auto& both = qicad::get<SymbolInstanceItem>(copied.items()[0]);
    REQUIRE(both.instances.size() == 2);
    CHECK(both.instances[0].name == "demo");
    CHECK(both.instances[0].paths[0].reference == "R1");
    CHECK(both.instances[1].paths[0].reference == "R?");

    // With no project, the record there is.
    qicad::Schematic alone = parsed(parts({{.n = 1, .reference = "R?", .uses = {{rootPath, "R?"}}, .project = "old"}}));
    REQUIRE_OK(alone.annotate(qicad::Environment{}));
    CHECK(qicad::get<SymbolInstanceItem>(alone.items()[0]).instances.size() == 1);
    CHECK(reference(alone, 1) == "R1");

    // The other use of a symbol that has only its field keeps what it shows.
    Hierarchy hierarchy(parts({{.n = 11, .reference = "R7", .uses = {}}}));
    AnnotationOptions options = resetting();
    options.scope.extent = AnnotationScope::Extent::Sheet;
    options.scope.sheetPath = pathB;
    REQUIRE_OK(hierarchy.schematic.annotate(hierarchy.environment, options));
    CHECK(reference(*hierarchy.child(), 11, pathB) == "R1");
    CHECK(reference(*hierarchy.child(), 11, pathA) == "R7");
}

TEST_CASE("annotation: repeated UUIDs are replaced") {
    const std::string group = "(group \"\" (uuid \"c0000000-0000-4000-8000-000000000001\") (members \"" + id(1) + "\"))";
    // The sheets' file has the root's symbol 1 over again, in a group.
    Hierarchy hierarchy(parts({{.n = 1, .reference = "R?", .uses = {{pathA, "R?"}, {pathB, "R?"}}}}) + group);
    const auto report = hierarchy.schematic.annotate(hierarchy.environment);
    REQUIRE_OK(report);
    REQUIRE(report->warnings.size() == 1);
    CHECK(report->warnings[0].code == qicad::ErrorCode::DuplicateEntry);
    CHECK(reference(hierarchy.schematic, 1) == "R1");
    const auto child = hierarchy.child();
    const auto& symbol = qicad::get<SymbolInstanceItem>(child->items()[0]);
    CHECK(symbol.uuid() != qicad::Uuid(id(1)));
    CHECK(symbol.uuid()->isCanonical());
    CHECK((qicad::get<qicad::GroupItem>(child->items()[1]).members == qicad::UuidList{*symbol.uuid()}));
    CHECK(report->changes[1].uuid == symbol.uuid());

    // A pin's is not looked at, whatever else has it.
    const std::string pinned = text({.n = 1, .reference = "R1"});
    const std::string shared = "c0000000-0000-4000-8000-000000000009";
    qicad::Schematic pins = parsed(pinned.substr(0, pinned.find("(instances")) + "(pin \"1\" (uuid \"" + shared + "\")) " +
                                   pinned.substr(pinned.find("(instances")) + "(junction (at 1 1) (diameter 0) (color 0 0 0 0) (uuid \"" + shared + "\"))");
    const auto ignored = pins.annotate(environment());
    REQUIRE_OK(ignored);
    CHECK(ignored->warnings.empty());

    // A sheet keeps its UUID, which references are recorded under.
    Hierarchy repeated("", parts({{.n = 1, .reference = "R1"}}) + "(junction (at 1 1) (diameter 0) (color 0 0 0 0) (uuid \"" + sheetA + "\"))");
    const auto kept = repeated.schematic.annotate(repeated.environment);
    REQUIRE_OK(kept);
    CHECK(kept->warnings.size() == 1);
    CHECK(!repeated.schematic.canUndo());
}

TEST_CASE("annotation: net chains follow the symbols they end at") {
    const auto chained = [](const std::vector<Part>& all, const std::string& from, const std::string& to) {
        return parsed(parts(all) + "(net_chain \"N\" (from " + from + ") (to " + to + "))");
    };
    const auto ends = [](const qicad::Schematic& schematic) {
        const auto& chain = qicad::get<qicad::schematic::NetChainItem>(schematic.items().back());
        return chain.from->reference + " " + chain.to->reference;
    };
    qicad::Schematic both = chained({{.n = 1, .reference = "R5"}, {.n = 2, .reference = "C7", .library = "L:C"}}, R"("C7" "1")", R"("R5" "1")");
    const auto report = both.annotate(environment(), resetting());
    REQUIRE_OK(report);
    CHECK(report->warnings.empty());
    CHECK_EQ(ends(both), std::string("C1 R1"));
    CHECK(both.undo());
    CHECK_EQ(ends(both), std::string("C7 R5"));

    // The pin tells which unit is meant, here of two that part.
    const std::vector<Part> units{
        {.n = 1, .reference = "U1", .library = "L:U"},
        {.n = 2, .reference = "U1", .x = 5, .library = "L:U"},
        {.n = 3, .reference = "U1", .x = 9, .library = "L:U", .unit = 2, .value = "w"}};
    qicad::Schematic parted = chained(units, R"("U1" "2")", R"("U1" "1")");
    const auto doubtful = parted.annotate(environment(), resetting());
    REQUIRE_OK(doubtful);
    CHECK_EQ(reference(parted, 1) + reference(parted, 2) + reference(parted, 3), std::string("U1U2U3"));
    CHECK_EQ(ends(parted), std::string("U3 U1"));  // Either of two A's has pin 1.
    CHECK(doubtful->warnings.size() == 1);

    // A pin the symbol does not have, and a reference no symbol has.
    qicad::Schematic lost = chained({{.n = 1, .reference = "R5"}}, R"("R5" "8")", R"("R9" "1")");
    const auto left = lost.annotate(environment(), resetting());
    REQUIRE_OK(left);
    CHECK_EQ(ends(lost), std::string("R5 R9"));
    CHECK(left->warnings.size() == 1);

    // Cleared, one R? cannot be told from another.
    qicad::Schematic cleared =
        chained({{.n = 1, .reference = "R5"}, {.n = 2, .reference = "C7", .library = "L:C"}, {.n = 3, .reference = "R6"}}, R"("R5" "1")", R"("C7" "1")");
    const auto clear = cleared.clearAnnotation(environment());
    REQUIRE_OK(clear);
    CHECK_EQ(ends(cleared), std::string("R? C?"));
    CHECK(clear->warnings.size() == 1);
}

TEST_CASE("annotation: all of a project's top-level sheets together") {
    const std::string logicUuid = "a0000000-0000-4000-8000-000000000002";
    const std::string logicPath = "/" + logicUuid;
    const std::string timingPath = logicPath + "/" + sheetA;
    const qicad::Project settings =
        project("{\"top_level_sheets\": [{\"uuid\": \"" + logicUuid + "\", \"name\": \"Logic\", \"filename\": \"logic/logic.kicad_sch\"}, {\"uuid\": \"" +
                rootUuid + "\", \"name\": \"\", \"filename\": \"power.kicad_sch\"}]}");
    // Power, page 1, has R? and a net chain; Logic, page 2, has R1 and R? and,
    // on Timing, page 3, two more.  Logic's files are in a directory of their own.
    const std::string power = document(parts({{.n = 1, .reference = "R?"}}) + R"((net_chain "N" (from "C9" "1") (to "R1" "1")))");
    const std::string logic =
        document(parts({{.n = 2, .reference = "R1", .uses = {{logicPath, "R1"}}}, {.n = 3, .reference = "R?", .x = 5, .uses = {{logicPath, "R?"}}}}) +
                     sheet(sheetA, "Timing", "timing.kicad_sch", "3", 10, logicPath),
                 logicUuid, "2");
    const std::string timing = document(
        parts({{.n = 11, .reference = "R?", .uses = {{timingPath, "R?"}}}, {.n = 12, .reference = "C9", .library = "L:C", .uses = {{timingPath, "C9"}}}}),
        "b0000000-0000-4000-8000-000000000001");
    const fs::path directory = environment().projectPath->parent_path();
    const auto read = [](const std::string& from) {
        auto result = qicad::Schematic::parse(from);
        REQUIRE_OK(result);
        return std::move(*result);
    };
    const auto around = [&](const std::string& logicFile = "logic/logic.kicad_sch") {
        qicad::Environment where = environment();
        where.project = &settings;
        where.schematicCache->set(directory / "power.kicad_sch", std::make_shared<const qicad::Schematic>(read(power)));
        where.schematicCache->set(directory / logicFile, std::make_shared<const qicad::Schematic>(read(logic)));
        where.schematicCache->set(directory / "logic/timing.kicad_sch", std::make_shared<const qicad::Schematic>(read(timing)));
        return where;
    };
    const auto shown = [&](const qicad::Environment& where, const std::string& file, int n, const std::string& path) {
        auto found = where.schematicCache->get(directory / file, "demo");
        REQUIRE_OK(found);
        return reference(**found, n, path);
    };

    // From Power, which is found by its UUID.
    const qicad::Environment where = around();
    qicad::Schematic one = read(power);
    const auto report = one.annotate(where);
    REQUIRE_OK(report);
    CHECK(report->warnings.empty());
    CHECK(report->problems.empty());
    CHECK(reference(one, 1) == "R2");  // R1 is Logic's.
    CHECK(shown(where, "logic/logic.kicad_sch", 3, logicPath) == "R3");
    CHECK(shown(where, "logic/timing.kicad_sch", 11, timingPath) == "R4");
    CHECK(report->usedDesignators == "R2-4");
    REQUIRE(report->sheets.size() == 2);
    CHECK(report->sheets[0].path == (fs::absolute(directory) / "logic/logic.kicad_sch").lexically_normal());
    CHECK((report->sheetNames == qicad::StringMap{{rootPath, "/power/"}, {logicPath, "/Logic/"}, {timingPath, "/Logic/Timing/"}}));
    REQUIRE(report->changes.size() == 3);
    CHECK(report->changes[0].sheetName == "/power/");  // By page, not as they are listed.

    // From Logic, by its file, all are given the same.
    qicad::Environment other = around();
    other.schematicPath = directory / "logic/logic.kicad_sch";
    qicad::Schematic two = read(logic);
    REQUIRE_OK(two.annotate(other));
    CHECK(reference(two, 3, logicPath) == "R3");
    CHECK(shown(other, "power.kicad_sch", 1, rootPath) == "R2");
    CHECK(shown(other, "logic/timing.kicad_sch", 11, timingPath) == "R4");

    // One of them alone, the others' references still taken.
    AnnotationOptions options;
    options.scope.extent = AnnotationScope::Extent::Sheet;
    options.scope.sheetPath = "/Logic/";
    const qicad::Environment scoped = around();
    qicad::Schematic three = read(power);
    REQUIRE_OK(three.annotate(scoped, options));
    CHECK(reference(three, 1) == "R?");
    CHECK(shown(scoped, "logic/timing.kicad_sch", 11, timingPath) == "R3");
    CHECK(!three.canUndo());

    // A net chain follows symbols below another top-level sheet, and clearing
    // takes in every one.
    const qicad::Environment cleared = around();
    qicad::Schematic four = read(power);
    const auto clear = four.clearAnnotation(cleared);
    REQUIRE_OK(clear);
    CHECK(shown(cleared, "logic/logic.kicad_sch", 2, logicPath) == "R?");
    CHECK(shown(cleared, "logic/timing.kicad_sch", 12, timingPath) == "C?");
    const auto& chain = qicad::get<qicad::schematic::NetChainItem>(four.items().back());
    CHECK(chain.from->reference == "C?");
    CHECK(chain.to->reference == "R?");

    // One that cannot be read changes nothing.
    const qicad::Environment missing = around("elsewhere.kicad_sch");
    qicad::Schematic five = read(power);
    CHECK(!five.annotate(missing));
    CHECK(!five.canUndo());

    // A schematic that is not one of them is by itself.
    qicad::Environment apart = around();
    apart.schematicPath = directory / "copy.kicad_sch";
    qicad::Schematic six = read(power);
    const auto alone = six.annotate(apart);
    REQUIRE_OK(alone);
    CHECK(alone->warnings.size() == 1);
    CHECK(alone->sheets.empty());
    CHECK(reference(six, 1) == "R1");
    CHECK((alone->sheetNames == qicad::StringMap{{rootPath, "/"}}));
}

TEST_CASE("annotation: top-level sheets that do not match the project's list") {
    const std::string otherUuid = "a0000000-0000-4000-8000-000000000002";
    const auto annotatedWith = [&](const std::string& list, AnnotationReport& report) {
        const qicad::Project settings = project("{\"top_level_sheets\": [" + list + "]}");
        qicad::Environment where = environment();
        where.project = &settings;
        // Both claim page 1, from the same place in their own trees, so the first
        // in the list keeps it.
        auto other = qicad::Schematic::parse(document(parts({{.n = 2, .reference = "R?", .uses = {{"/" + otherUuid, "R?"}}}}), otherUuid, "1"));
        REQUIRE_OK(other);
        where.schematicCache->set(where.projectPath->parent_path() / "b.kicad_sch", std::make_shared<const qicad::Schematic>(std::move(*other)));
        auto result = qicad::Schematic::parse(document(parts({{.n = 1, .reference = "R?"}}), rootUuid, "1"));
        REQUIRE_OK(result);
        qicad::Schematic schematic = std::move(*result);
        auto done = schematic.annotate(where);
        REQUIRE_OK(done);
        report = std::move(*done);
        return reference(schematic, 1);
    };
    const std::string first = "{\"uuid\": \"" + rootUuid + "\", \"name\": \"A\", \"filename\": \"a.kicad_sch\"}";
    const std::string second = R"({"name": "B", "filename": "b.kicad_sch"})";
    AnnotationReport report;
    CHECK_EQ(annotatedWith(first + ", " + second, report), std::string("R1"));
    CHECK_EQ(annotatedWith(second + ", " + first, report), std::string("R2"));
    CHECK(report.warnings.empty());
    // Listed twice, each counts once.
    CHECK_EQ(annotatedWith(second + ", " + first + ", " + second + ", " + first, report), std::string("R2"));
    CHECK(report.changes.size() == 2);
    // The list has another UUID for the file, so the references are under that.
    CHECK_EQ(annotatedWith(first + ", {\"uuid\": \"" + sheetA + "\", \"name\": \"B\", \"filename\": \"b.kicad_sch\"}", report), std::string("R1"));
    CHECK(report.warnings.size() == 1);
    REQUIRE(report.changes.size() == 2);
    CHECK(report.changes[1].sheetPath == "/" + sheetA);
    REQUIRE(report.sheets.size() == 1);
    CHECK(reference(*report.sheets[0].schematic, 2, "/" + sheetA) == "R2");
    CHECK(reference(*report.sheets[0].schematic, 2, "/" + otherUuid) == "R?");
    // All zeros is no UUID.
    const std::string nil = "00000000-0000-0000-0000-000000000000";
    CHECK_EQ(annotatedWith(first + ", {\"uuid\": \"" + nil + "\", \"name\": \"B\", \"filename\": \"b.kicad_sch\"}", report), std::string("R1"));
    CHECK(report.warnings.empty());
    CHECK(reference(*report.sheets[0].schematic, 2, "/" + otherUuid) == "R2");
}

TEST_CASE("annotation: clearing") {
    const std::vector<Part> all{
        {.n = 1, .reference = "R12"},
        {.n = 2, .reference = "U4", .library = "L:U", .unit = 3},
        {.n = 3, .reference = "#PWR01"},
        {.n = 4, .reference = "X1", .library = "L:Gone"},
        {.n = 5, .reference = "C?"}};
    qicad::Schematic schematic = parsed(parts(all));
    const auto report = schematic.clearAnnotation(environment());
    REQUIRE_OK(report);
    CHECK_EQ(reference(schematic, 1) + reference(schematic, 2) + reference(schematic, 3) + reference(schematic, 4) + reference(schematic, 5),
             std::string("R?U?#PWR?X?C?"));
    CHECK(field(schematic, 1) == "R?");
    CHECK(qicad::get<SymbolInstanceItem>(schematic.items()[1]).instances[0].paths[0].unit == 3);
    CHECK(report->changes.size() == 4);
    CHECK(report->changes[1].unitSuffix == "C");
    CHECK(report->problems.empty());
    CHECK(!report->usedDesignators);
    CHECK(schematic.undoName() == "Clear annotation");

    Hierarchy hierarchy(parts(childParts("R1", "R2")));
    AnnotationScope scope;
    scope.extent = AnnotationScope::Extent::Sheet;
    scope.sheetPath = pathA;
    REQUIRE_OK(hierarchy.schematic.clearAnnotation(hierarchy.environment, scope));
    CHECK(reference(*hierarchy.child(), 11, pathA) == "R?");
    CHECK(reference(*hierarchy.child(), 11, pathB) == "R1");
    CHECK(field(*hierarchy.child(), 11) == "R1");
}

TEST_CASE("annotation: the project's settings") {
    const std::string text = R"({"schematic": {"reuse_designators": false, "used_designators": "C1-3,X\\-Y2"}})";
    auto read = qicad::Project::parse(text);
    REQUIRE_OK(read);
    REQUIRE(read->schematicSettings().has_value());
    CHECK(read->schematicSettings()->reuseDesignators == false);
    CHECK(read->schematicSettings()->usedDesignators == "C1-3,X\\-Y2");
    CHECK(read->schematicSettings()->extra.empty());
    const auto written = read->serialize();
    REQUIRE_OK(written);
    CHECK(written->find(R"("reuse_designators": false)") != std::string::npos);
    CHECK(written->find(R"("used_designators": "C1-3,X\\-Y2")") != std::string::npos);
    const auto wrong = qicad::Project::parse(R"({"schematic": {"used_designators": 3}})");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == qicad::ErrorCode::TypeMismatch);
}

namespace {

    /// A root with a child sheet file placed twice, as A and B, with `suffixA` and `suffixB`.
    std::string suffixed(const std::string& suffixA, const std::string& suffixB) {
        const auto placing = [](const std::string& uuid, const std::string& name, const std::string& page, const std::string& suffix, double x) {
            std::string out = sheet(uuid, name, "child.kicad_sch", page, x);
            const std::string field = " (property \"Reference Suffix\" \"" + suffix + "\" (at 10 23 0) " + effects + ")";
            return out.insert(out.find(" (instances"), field);
        };
        return placing(sheetA, "A", "2", suffixA, 20) + placing(sheetB, "B", "3", suffixB, 50);
    }

    /// Annotates the child of suffixed() in memory, and gives it back.
    std::shared_ptr<const qicad::Schematic> annotatedChild(const std::string& root, const std::string& child, const qicad::Project* project,
                                                           const AnnotationOptions& options = {}) {
        qicad::Environment where = environment();
        where.project = project;
        const fs::path file = where.projectPath->parent_path() / "child.kicad_sch";
        auto parsedChild = qicad::Schematic::parse(document(child, "b0000000-0000-4000-8000-000000000001"));
        REQUIRE_OK(parsedChild);
        where.schematicCache->set(file, std::make_shared<const qicad::Schematic>(std::move(*parsedChild)));
        qicad::Schematic schematic = parsed(root);
        REQUIRE_OK(schematic.annotate(where, options));
        auto read = where.schematicCache->get(file, "demo");
        REQUIRE_OK(read);
        return *read;
    }

}  // namespace

TEST_CASE("annotation: references end in the suffix of their sheet") {
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(childParts("R?", "R?")), nullptr);
    CHECK_EQ(reference(*child, 11, pathA), std::string("R1_A"));
    CHECK_EQ(reference(*child, 12, pathA), std::string("R2_A"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("R3_B"));
    CHECK_EQ(reference(*child, 12, pathB), std::string("R4_B"));
}

TEST_CASE("annotation: reused sheets share their symbols' numbers, where the project says so") {
    const auto reusing = project(R"({"annotation": {"reused_sheet_suffixes": true}})");
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(childParts("R?", "R?")), &reusing);
    CHECK_EQ(reference(*child, 11, pathA), std::string("R1_A"));
    CHECK_EQ(reference(*child, 12, pathA), std::string("R2_A"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("R1_B"));
    CHECK_EQ(reference(*child, 12, pathB), std::string("R2_B"));
    // But they are not free for another symbol, whose sheet has no suffix.
    const auto beside = annotatedChild(suffixed("_A", "_B") + parts({{.n = 1, .reference = "R1"}}), parts(childParts("R?", "R?")), &reusing);
    CHECK_EQ(reference(*beside, 11, pathA) + reference(*beside, 12, pathA) + reference(*beside, 11, pathB) + reference(*beside, 12, pathB),
             std::string("R2_AR3_AR2_BR3_B"));
    // The first use's number replaces a later one's, whichever is annotated.
    const std::vector<Part> had = {
        {.n = 11, .reference = "R5_A", .x = 10, .uses = {{pathA, "R5_A"}, {pathB, "R9_B"}}},
        {.n = 12, .reference = "R?", .x = 20, .uses = {{pathA, "R?"}, {pathB, "R8_B"}}}};
    AnnotationOptions later;
    later.scope.extent = AnnotationScope::Extent::Sheet;
    later.scope.sheetPath = pathB;
    for (const AnnotationOptions& options : {AnnotationOptions{}, later}) {
        const auto shared = annotatedChild(suffixed("_A", "_B"), parts(had), &reusing, options);
        CHECK_EQ(reference(*shared, 11, pathA) + reference(*shared, 11, pathB), std::string("R5_AR5_B"));
        CHECK_EQ(reference(*shared, 12, pathA) + reference(*shared, 12, pathB), std::string("R1_AR1_B"));
    }
}

TEST_CASE("annotation: reused sheets with the same suffix cannot share numbers") {
    const auto reusing = project(R"({"annotation": {"reused_sheet_suffixes": true}})");
    for (const char* suffix : {"_A", ""}) {
        qicad::Environment where = environment();
        where.project = &reusing;
        auto child = qicad::Schematic::parse(document(parts(childParts("R?", "R?")), "b0000000-0000-4000-8000-000000000001"));
        REQUIRE_OK(child);
        where.schematicCache->set(where.projectPath->parent_path() / "child.kicad_sch", std::make_shared<const qicad::Schematic>(std::move(*child)));
        qicad::Schematic schematic = parsed(suffixed(suffix, suffix) + parts({{.n = 1, .reference = "R?"}}));
        const auto report = schematic.annotate(where);
        REQUIRE(!report);
        CHECK(report.error().message.find("/A/ and /B/") != std::string::npos);
        CHECK(reference(schematic, 1) == "R?");
        // The root alone has no file used twice.
        AnnotationOptions root;
        root.scope.extent = AnnotationScope::Extent::Sheet;
        root.scope.sheetPath = rootPath;
        root.scope.recursive = false;
        REQUIRE_OK(schematic.annotate(where, root));
        CHECK(reference(schematic, 1) == "R1");
    }
}

TEST_CASE("annotation: copies that show different units are numbered apart, and packaged") {
    const auto reusing = project(R"({"annotation": {"reused_sheet_suffixes": true}})");
    std::string copies = parts(
        {{.n = 11, .reference = "U?", .x = 10, .library = "L:U", .uses = {{pathA, "U?"}, {pathB, "U?"}}},
         {.n = 12, .reference = "U?", .x = 20, .library = "L:U", .unit = 2, .uses = {{pathA, "U?"}, {pathB, "U?"}}}});
    // Both symbols are unit 1 and 2 on A, and 2 and 1 on B.
    const auto setUnit = [&](std::size_t from, const std::string& unit) {
        const auto at = copies.find("(unit ", copies.find(pathB, from));
        copies[at + 6] = unit.front();
        return at;
    };
    setUnit(setUnit(0, "2"), "1");
    const auto child = annotatedChild(suffixed("_A", "_B"), copies, &reusing);
    CHECK_EQ(reference(*child, 11, pathA) + reference(*child, 12, pathA), std::string("U1_AU1_A"));
    CHECK_EQ(reference(*child, 11, pathB) + reference(*child, 12, pathB), std::string("U2_BU2_B"));
}

TEST_CASE("annotation: a number whose suffixed reference is taken is passed over") {
    // On a sheet of suffix 1, R1 would be R11, which the root has.
    const auto child = annotatedChild(suffixed("1", "_B") + parts({{.n = 1, .reference = "R11"}}), parts(childParts("R?", "R?")), nullptr);
    CHECK_EQ(reference(*child, 11, pathA) + reference(*child, 12, pathA), std::string("R21R31"));
}

TEST_CASE("annotation: annotated power symbols have their sheet's suffix") {
    const std::vector<Part> had = {{.n = 11, .reference = "#PWR01", .x = 10, .uses = {{pathA, "#PWR01"}, {pathB, "#PWR?"}}}};
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(had), nullptr);
    CHECK_EQ(reference(*child, 11, pathA), std::string("#PWR01_A"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("#PWR?"));
}

TEST_CASE("annotation: the units of a package on suffixed sheets keep its number, each with its own suffix") {
    // Unit 2 is on B, but records A's suffix with unit 1, as older files do.
    const std::vector<Part> had = {
        {.n = 11, .reference = "U4_A", .x = 10, .library = "L:U", .uses = {{pathA, "U4_A"}, {pathB, "U5_B"}}},
        {.n = 12, .reference = "U4_A", .x = 20, .library = "L:U", .unit = 2, .uses = {{pathA, "U?"}, {pathB, "U4_A"}}}};
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(had), nullptr);
    CHECK_EQ(reference(*child, 11, pathA) + reference(*child, 12, pathB), std::string("U4_AU4_B"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("U5_B"));
}

TEST_CASE("annotation: references annotated with their suffix are kept") {
    const std::vector<Part> had = {{.n = 11, .reference = "R7_A", .x = 10, .uses = {{pathA, "R7_A"}, {pathB, "R?"}}}};
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(had), nullptr);
    CHECK_EQ(reference(*child, 11, pathA), std::string("R7_A"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("R1_B"));
}

TEST_CASE("annotation: a suffix is made of those of the sheets above, the outermost first") {
    using namespace qicad::detail;
    CHECK_EQ(withReferenceSuffix("R1", "_A"), std::string("R1_A"));
    CHECK_EQ(withReferenceSuffix("R?", "_A"), std::string("R?"));
    CHECK_EQ(withoutReferenceSuffix("R1_A", "_A"), std::string("R1"));
    CHECK_EQ(withReferenceSuffix("#PWR1", "_A"), std::string("#PWR1_A"));
    CHECK_EQ(withoutReferenceSuffix("R_A", "_A"), std::string("R"));
    CHECK_EQ(withoutReferenceSuffix("_A", "_A"), std::string("_A"));
    CHECK_EQ(withoutReferenceSuffix("R?", "?"), std::string("R?"));
    CHECK_EQ(withoutReferenceSuffix("R1_B", "_A"), std::string("R1_B"));
    CHECK_EQ(displayedReference("U7", "A", "_B"), std::string("U7A_B"));
    CHECK_EQ(displayedReference("U?", "A", "_B"), std::string("U?A"));
}

TEST_CASE("annotation: a package's suffix is the least of its units', unless one is there twice") {
    using qicad::detail::packageSuffixes;
    CHECK((packageSuffixes({{"U7", "L:U", 1, "_B"}, {"U7", "L:U", 2, "_A"}, {"U8", "L:U", 3, "_C"}, {"U7", "M:U", 3, "_D"}}) ==
           std::vector<std::string>{"_A", "_A", "_C", "_D"}));
    CHECK((packageSuffixes({{"U7", "L:U", 1, "_B"}, {"U7", "L:U", 2, ""}}) == std::vector<std::string>{"", ""}));
    CHECK((packageSuffixes({{"U7", "L:U", 1, "_B"}, {"U7", "L:U", 2, "_B"}, {"U7", "L:U", 1, "_A"}}) == std::vector<std::string>{"_B", "_B", "_A"}));
}

TEST_CASE("annotation: references recorded without their sheet's suffix are given it, and numbered again if they have no number") {
    // R7_B has the suffix the other sheet has now, and R8 was annotated before there were any.
    const std::vector<Part> had = {
        {.n = 11, .reference = "R7_B", .x = 10, .uses = {{pathA, "R7_B"}, {pathB, "R9_B"}}},
        {.n = 12, .reference = "R8", .x = 20, .uses = {{pathA, "R8"}, {pathB, "R?"}}}};
    const auto child = annotatedChild(suffixed("_A", "_B"), parts(had), nullptr);
    CHECK_EQ(reference(*child, 11, pathA), std::string("R7_B1_A"));
    CHECK_EQ(reference(*child, 12, pathA), std::string("R8_A"));
    CHECK_EQ(reference(*child, 11, pathB), std::string("R9_B"));
    CHECK_EQ(reference(*child, 12, pathB), std::string("R1_B"));
}
