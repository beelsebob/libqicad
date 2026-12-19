/// @file
/// Documents written for KiCad 10 (WriteOptions::release, compatibility()), as
/// `docs/KiCad File-Format Conventions.md` describes under "Schematic and
/// symbol-library conversion to KiCad 10" and the sections after it.
#include <cmath>
#include <optional>
#include <string>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::KiCadRelease;

    const qicad::WriteOptions forTen{.release = KiCadRelease::V10};

    std::string schematicWith(const std::string& items, int version = 20261015) {
        return "(kicad_sch (version " + std::to_string(version) +
               ") (generator \"test\") (uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\") (lib_symbols) " + items + ")";
    }

    qicad::Schematic schematic(const std::string& items, int version = 20261015) {
        auto read = qicad::Schematic::parse(schematicWith(items, version));
        REQUIRE_OK(read);
        return std::move(*read);
    }

    /// The schematic with `items` as KiCad 10 is given it.
    std::string schematicForTen(const std::string& items) {
        const auto text = schematic(items).serialize(forTen);
        REQUIRE_OK(text);
        return *text;
    }

    bool has(const std::string& text, const std::string& part) {
        return text.find(part) != std::string::npos;
    }

    /// The gate the serialization no longer enforces itself: a caller that
    /// writes for the release composes compatibility() with refusal().
    template <class Doc>
    void refuses(const Doc& document, const std::string& why) {
        const auto error = qicad::refusal(document.compatibility(KiCadRelease::V10), KiCadRelease::V10, qicad::Validation::Strict);
        REQUIRE(error.has_value());
        CHECK(error->code == qicad::ErrorCode::ConversionRefused);
        if (!has(error->message, why)) {
            test::fail(__FILE__, __LINE__, "expected \"" + why + "\" in: " + error->message);
        }
    }

    const std::string uuid = "(uuid \"c0000000-0000-4000-8000-000000000001\")";
    const std::string stroke = "(stroke (width 0) (type default))";

    std::string boldText(const std::string& thickness, const std::string& size = "1.27 1.27") {
        return "(text \"T\" (exclude_from_sim no) (at 10 10 0) (effects (font (size " + size + ") " + thickness + " (bold yes))) " + uuid + ")";
    }

}  // namespace

TEST_CASE("downgrade: a schematic declares KiCad 10's version") {
    const std::string text = schematicForTen("");
    CHECK(has(text, "(version 20260306)"));
    // And reads as it was.
    const auto back = qicad::Schematic::parse(text);
    REQUIRE_OK(back);
    CHECK_EQ(back->version(), 20260306);
}

TEST_CASE("downgrade: bold text keeps the width it is drawn with") {
    // Base 0.15 mm is drawn 0.24 mm wide, which KiCad 10 stores.
    CHECK(has(schematicForTen(boldText("(thickness 0.15)")), "(thickness 0.24)"));
    // 1.6 times, rounded to the 100 nm grid: 0.1234 mm is 1234 units, 1974.4 of them.
    CHECK(has(schematicForTen(boldText("(thickness 0.1234)")), "(thickness 0.1974)"));
    // Clamped to a quarter of the smaller size.
    CHECK(has(schematicForTen(boldText("(thickness 0.5)", "1 1")), "(thickness 0.25)"));
    // Without a thickness of its own it is drawn as for its size in both.
    CHECK(!has(schematicForTen(boldText("")), "thickness"));
}

TEST_CASE("downgrade: what KiCad 10 has no place for in a schematic") {
    // Removing an effective lock is a known loss of editing behavior: an exact
    // conversion refuses it, and a permissive one writes it with the loss said.
    const qicad::Schematic locked = schematic("(wire (pts (xy 0 0) (xy 10 0)) " + stroke + " " + uuid + " (locked yes))");
    const auto found = locked.compatibility(KiCadRelease::V10);
    CHECK(found.refused.empty());
    CHECK(found.dropped.empty());
    REQUIRE(found.unverified.size() == std::size_t{1});
    CHECK(has(found.unverified[0].message, "known loss"));
    refuses(locked, "known loss of editing behavior");
    CHECK(!qicad::refusal(found, KiCadRelease::V10, qicad::Validation::Lenient).has_value());
    // An ineffective lock can be omitted.
    const qicad::Schematic unlocked = schematic("(wire (pts (xy 0 0) (xy 10 0)) " + stroke + " " + uuid + " (locked no))");
    CHECK(unlocked.compatibility(KiCadRelease::V10).exact());
    // KiCad 10 reads no editing-lock member on groups either.
    const qicad::Schematic lockedGroup =
        schematic("(group \"Block\" (uuid \"a0000000-0000-4000-8000-000000000099\") (locked yes) (members \"c0000000-0000-4000-8000-000000000001\"))");
    refuses(lockedGroup, "known loss of editing behavior");

    refuses(schematic("(polyline (pts (xy 0 0) (xy 10 0)) " + stroke + " " + uuid + " (custom_property \"Rev\" \"B\"))"), "no custom properties");
    refuses(schematic("(polyline (pts (xy 0 0) (xy 10 0)) " + stroke + " (start_shape arrow) " + uuid + ")"), "no line endings");
    refuses(schematic("(ellipse (center 10 10) (major_radius 4) (minor_radius 2) (rotation_angle 0) " + stroke + " " + uuid + ")"), "no ellipses");
    refuses(schematic("(net_chain \"C\" (from \"R1\" \"1\") (to \"R2\" \"2\"))"), "no net chains");
}

TEST_CASE("downgrade: a circular ellipse is a circle") {
    const std::string text = schematicForTen("(ellipse (center 10 10) (major_radius 4) (minor_radius 4) (rotation_angle 30) " + stroke + " " + uuid + ")");
    CHECK(has(text, "(circle"));
    CHECK(has(text, "(radius 4)"));
    CHECK(!has(text, "ellipse"));
    CHECK(!has(text, "rotation_angle"));
}

TEST_CASE("downgrade: a polyline's closing edge is written only where the source has one") {
    const auto count = [](const std::string& text, const std::string& point) {
        std::size_t found = 0;
        for (std::size_t i = text.find(point); i != std::string::npos; i = text.find(point, i + 1)) {
            ++found;
        }
        return found;
    };
    const auto at = [&](const std::string& text) { return count(text, "(xy 0 0)"); };
    const std::string fill = " (fill (type color) (color 0 0 0 1)) ";
    // A filled outline ending in two copies of the same point returns to its
    // first since 20260803; the older list carries that closing edge.
    const std::string closed = schematicForTen("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 10 10)) " + stroke + fill + uuid + ")");
    CHECK_EQ(at(closed), std::size_t{2});
    CHECK_EQ(count(closed, "(xy 10 10)"), std::size_t{1});
    REQUIRE_OK(qicad::Schematic::parse(closed));
    // Stroked or not.
    CHECK_EQ(at(schematicForTen("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 10 10))" + fill + uuid + ")")), std::size_t{2});
    // An open stroke keeps its open list though the fill encloses an area: the
    // fill alone adds no stroked closing edge.
    CHECK_EQ(at(schematicForTen("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10)) " + stroke + fill + uuid + ")")), std::size_t{1});
    // Unfilled, a repeated end point makes no closing edge, and stays.
    const std::string open = schematicForTen("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 10 10)) " + stroke + " " + uuid + ")");
    CHECK_EQ(at(open), std::size_t{1});
    // What is older than the normalization stays as it was: its filled open list
    // is the older format's own.
    const auto older = qicad::Schematic::parse(
        schematicWith("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 10 10)) " + stroke + fill + uuid + ")", 20260701));
    REQUIRE_OK(older);
    const auto olderText = older->serialize(forTen);
    REQUIRE_OK(olderText);
    CHECK_EQ(at(*olderText), std::size_t{1});
    // Hatched sheet polylines have no exact conversion: KiCad 10 renders no hatch
    // inside one.
    refuses(schematic("(polyline (pts (xy 0 0) (xy 10 0) (xy 10 10)) " + stroke + " (fill (type hatch)) " + uuid + ")"), "renders no hatch");
}

TEST_CASE("downgrade: a form from a newer file that is not known here") {
    // Read leniently, it is kept, and there is no telling whether KiCad 10 has it.
    auto read = qicad::Schematic::parse(schematicWith("(gizmo 1)"), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(read);
    const auto found = read->value.compatibility(KiCadRelease::V10);
    REQUIRE(found.refused.size() == std::size_t{1});
    CHECK(has(found.refused[0].message, "gizmo"));
}

TEST_CASE("downgrade: stacked pin numbers lose escapes only where that changes nothing") {
    const auto library = [](const std::string& number) {
        auto read = qicad::SymbolLibrary::parse(
            "(kicad_symbol_lib (version 20261015) (generator \"test\") (symbol \"S\" (in_bom yes) (on_board yes) (symbol \"S_1_1\" (pin passive line (at 0 0 0) "
            "(length 2.54) (name \"A\" (effects (font (size 1.27 1.27)))) (number \"" +
            number + "\" (effects (font (size 1.27 1.27))))))))");
        REQUIRE_OK(read);
        return std::move(*read);
    };
    const auto plain = library("[1-4]").serialize(forTen);
    REQUIRE_OK(plain);
    CHECK(has(*plain, "\"[1-4]\""));
    // A literal backslash needs no escape in KiCad 10's.
    const auto slash = library("[A\\\\\\\\B]").serialize(forTen);
    REQUIRE_OK(slash);
    CHECK(has(*slash, "\"[A\\\\B]\""));
    // A literal comma would be two pins there.
    refuses(library("[1\\\\,2]"), "would stand for other pins");
}

TEST_CASE("downgrade: a symbol library declares KiCad 10's version") {
    auto read = qicad::SymbolLibrary::parse("(kicad_symbol_lib (version 20261015) (generator \"test\") (symbol \"S\" (in_bom yes) (on_board yes) (in_pos_files yes)))");
    REQUIRE_OK(read);
    const auto text = read->serialize(forTen);
    REQUIRE_OK(text);
    CHECK(has(*text, "(version 20251024)"));
    // A placed symbol's own default.
    CHECK(!has(*text, "in_pos_files"));
    // The other value is not known to be there.
    auto excluded = qicad::SymbolLibrary::parse("(kicad_symbol_lib (version 20261015) (generator \"test\") (symbol \"S\" (in_pos_files no)))");
    REQUIRE_OK(excluded);
    const auto found = excluded->compatibility(KiCadRelease::V10);
    CHECK(found.refused.empty());
    CHECK_EQ(found.unverified.size(), std::size_t{1});
    CHECK(!qicad::refusal(found, KiCadRelease::V10, qicad::Validation::Lenient).has_value());
}

TEST_CASE("downgrade: definitions keep their font-embedding flags") {
    // KiCad 10 generates `embedded_fonts` on the outer cached definitions and
    // on the standalone library's definitions, and the 10.0.0 baselines have
    // both, so the conversion keeps each flag at its owner and reports
    // nothing.  A placed symbol instance has no such member, so on a newer
    // schema it stays the unknown form it was read as.
    const auto library = qicad::SymbolLibrary::parse(
        "(kicad_symbol_lib (version 20261015) (generator \"test\") "
        "(symbol \"S\" (in_bom yes) (embedded_fonts yes)))");
    REQUIRE_OK(library);
    CHECK(library->compatibility(KiCadRelease::V10).exact());
    const auto libText = library->serialize(forTen);
    REQUIRE_OK(libText);
    CHECK(has(*libText, "(version 20251024)"));
    CHECK(has(*libText, "(embedded_fonts yes)"));

    const auto schematic = qicad::Schematic::parse(
        "(kicad_sch (version 20261015) (generator \"test\") "
        "(uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\") "
        "(lib_symbols (symbol \"L:Q4\" (embedded_fonts yes))) "
        "(symbol (lib_id \"L:Q4\") (at 0 0 0) (unit 1) (body_style 0) "
        "(exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) "
        "(uuid \"a0000000-0000-4000-8000-0000000000bb\")))");
    REQUIRE_OK(schematic);
    CHECK(schematic->compatibility(KiCadRelease::V10).exact());
    const auto schText = schematic->serialize(forTen);
    REQUIRE_OK(schText);
    CHECK(has(*schText, "(version 20260306)"));
    CHECK(has(*schText, "(embedded_fonts yes)"));

    const auto placed = qicad::Schematic::parse(
        "(kicad_sch (version 20261015) (generator \"test\") "
        "(uuid \"a0000000-0000-4000-8000-000000000001\") (paper \"A4\") "
        "(lib_symbols (symbol \"L:Q4\")) "
        "(symbol (lib_id \"L:Q4\") (at 0 0 0) (unit 1) (body_style 0) "
        "(exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) "
        "(uuid \"a0000000-0000-4000-8000-0000000000bb\") (embedded_fonts yes)))");
    REQUIRE_OK(placed);
    refuses(*placed, "embedded_fonts");
}

TEST_CASE("downgrade: a newer board is written in KiCad 10's format, without what it does not know") {
    const std::string body = R"((layers (0 "F.Cu" signal) (2 "B.Cu" signal) (25 "Edge.Cuts" user))
        (gr_line (start 0 0) (end 10 0) (stroke (width 0.1) (type solid)) (layer "Edge.Cuts")))";
    const auto board = qicad::Board::parse("(kicad_pcb (version 20261018) (generator \"test\") " + body + ")");
    REQUIRE_OK(board);
    // Not without being asked.
    CHECK(!board->serialize().has_value());
    const auto text = board->serialize(forTen);
    REQUIRE_OK(text);
    CHECK(has(*text, "(version 20260206)"));

    auto unknown = qicad::Board::parse("(kicad_pcb (version 20261018) (generator \"test\") " + body + " (gizmo 1))",
                                       qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(unknown);
    const auto found = unknown->value.compatibility(KiCadRelease::V10);
    REQUIRE(found.refused.size() == std::size_t{1});
    CHECK(has(found.refused[0].message, "gizmo"));
    // From a file KiCad 10 reads, it is as it was there.
    auto older = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\") " + body + " (gizmo 1))",
                                     qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(older);
    CHECK(older->value.compatibility(KiCadRelease::V10).exact());
}

TEST_CASE("downgrade: design rules KiCad 10 has, lacks, or may not") {
    const auto rules = [](const std::string& text) {
        auto read = qicad::CustomRules::parse("(version 2)\n" + text);
        REQUIRE_OK(read);
        return std::move(*read);
    };
    const auto plain = rules("(rule \"Width\" (constraint track_width (min 0.2mm)))");
    CHECK(plain.compatibility(KiCadRelease::V10).exact());
    CHECK(plain.serialize(forTen).has_value());
    // KiCad 10's design rules say `(version 1)`, whatever the source header said.
    CHECK(has(*plain.serialize(forTen), "(version 1)"));

    refuses(rules("(rule \"Ratio\" (constraint hole_aspect_ratio (max 10)))"), "no hole_aspect_ratio constraint");
    refuses(rules("(rule \"Stacked\" (condition \"A.isStackedVia()\") (constraint via_diameter (min 0.3mm)))"), "no function isstackedvia()");
    refuses(rules("(rule \"Keepout\" (condition \"A.intersectsKeepout('K')\") (constraint clearance (min 0.3mm)))"), "no function intersectskeepout()");

    // A pad type test reads a property of the documented baseline: exact when
    // the rest of the rule is.
    const auto typed = rules("(rule \"Pads\" (condition \"A.Type == 'Pad'\") (constraint clearance (min 0.3mm)))");
    CHECK(typed.compatibility(KiCadRelease::V10).exact());
    CHECK(typed.serialize(forTen).has_value());

    // A zone's name is a documented baseline property too, and a quoted
    // pattern compares against it.
    const auto named = rules("(rule \"Named\" (condition \"A.Type == 'Zone' && A.Name == '*FP'\") (constraint clearance (min 0.3mm)))");
    CHECK(named.compatibility(KiCadRelease::V10).exact());
    // Wherever the read decides the result, its item is a zone or a rule area,
    // whichever side of the conjunction says so and on each item of a pair.
    for (const std::string& condition :
         {std::string("A.Name == 'K' && A.Type == 'zone'"), std::string("A.Type == 'Zone' && B.Type == 'Zone' && A.Name == 'K' && B.Name == 'L'")}) {
        CHECK(rules("(rule \"Zones\" (condition \"" + condition + "\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10).exact());
    }
    // `Name` is documented for zones only: read on anything else, or on an item
    // that may be anything else, what KiCad 10 makes of it is not established.
    for (const std::string& condition :
         {std::string("A.Name == 'K'"), std::string("A.Type == 'Pad' && A.Name == 'K'"), std::string("A.Type == 'Zone' || A.Name == 'K'"),
          std::string("B.Type == 'Zone' && A.Name == 'K'"), std::string("(A.Type == 'Zone' || A.Type == 'Pad') && A.Name == 'K'"),
          std::string("A.Type == 'Zone' && A.Name == 'K' && B.Name == 'L'")}) {
        const auto found = rules("(rule \"Unzoned\" (condition \"" + condition + "\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10);
        CHECK(found.refused.empty());
        REQUIRE(found.unverified.size() == std::size_t{1});
        if (!has(found.unverified[0].message, "not established as a zone")) {
            test::fail(__FILE__, __LINE__, condition + ": " + found.unverified[0].message);
        }
    }

    // KiCad 10.0.0 can miss a collision a later release finds for a zone
    // receiver, and the two are not known to agree for the rule's scope: the
    // spelling is accepted, the result is unverified.
    const auto inside = rules("(rule \"Inside\" (condition \"A.insideArea('K')\") (constraint clearance (min 0.3mm)))");
    const auto area = inside.compatibility(KiCadRelease::V10);
    CHECK(area.refused.empty());
    REQUIRE(area.unverified.size() == std::size_t{1});
    refuses(inside, "zone receiver");
    CHECK(!qicad::refusal(area, KiCadRelease::V10, qicad::Validation::Lenient).has_value());

    // A guard on the call's own item, or a consumer that binds no zone,
    // completes the receiver check; what the selector matches, and whether an
    // area belongs to a footprint, remain conditional on the board, so a
    // standalone rule file leaves the call unverified with the receiver
    // reported as verified.  `Track` does not establish the receiver, as a
    // teardrop zone can satisfy `Type == 'Track'`, and a guard on the other
    // item of a pair proves nothing about this one.
    for (const std::string& text :
         {std::string("(rule \"Guarded\" (condition \"A.Type == 'Pad' && A.insideArea('K')\") (constraint clearance (min 0.3mm)))"),
          std::string("(rule \"Crossed\" (condition \"A.Type == 'Via' && A.intersectsArea('K')\") (constraint clearance (min 0.3mm)))"),
          std::string("(rule \"Routed\" (condition \"A.insideArea('K')\") (constraint track_segment_length (min 1mm)))")}) {
        const auto found = rules(text).compatibility(KiCadRelease::V10);
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(has(found.unverified[0].message, "receiver is established as non-zone"));
    }
    for (const std::string& text :
         {std::string("(rule \"Track\" (condition \"A.Type == 'Track' && A.insideArea('K')\") (constraint clearance (min 0.3mm)))"),
          std::string("(rule \"Other\" (condition \"B.Type == 'Pad' && A.insideArea('K')\") (constraint clearance (min 0.3mm)))"),
          std::string("(rule \"Either\" (condition \"(A.Type == 'Pad' || A.Type == 'Track') && A.insideArea('K')\") (constraint clearance (min 0.3mm)))")}) {
        const auto found = rules(text).compatibility(KiCadRelease::V10);
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(has(found.unverified[0].message, "zone receiver"));
    }
    // A selector that can match several names, or is not a name at all, is not
    // resolved without the board; `AB` is undefined here, and what KiCad 10
    // makes of the call is not established.
    {
        const auto found = rules("(rule \"Pattern\" (condition \"A.Type == 'Pad' && A.insideArea('K*')\") (constraint clearance (min 0.3mm)))")
                               .compatibility(KiCadRelease::V10);
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(has(found.unverified[0].message, "does not name a single rule area"));
    }
    {
        const auto found = rules("(rule \"Paired\" (condition \"AB.insideArea('K')\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10);
        REQUIRE(found.unverified.size() == std::size_t{1});
        CHECK(has(found.unverified[0].message, "tests the area of `AB`"));
    }

    // Explicit parent navigation and properties needing later support are
    // unsupported in KiCad 10.
    refuses(rules("(rule \"Parent\" (condition \"A.Parent.Type == 'Pad'\") (constraint clearance (min 0.3mm)))"), "no explicit parent navigation");
    refuses(rules("(rule \"Scale\" (condition \"A.Scale_X > 1\") (constraint clearance (min 0.3mm)))"), "requires later data and rule support");

    // Which properties KiCad 10's items have beyond the baseline is not
    // documented, so those are refused exactly, or kept with a warning.
    const auto referenced = rules("(rule \"Ref\" (condition \"A.Reference == 'R1'\") (constraint clearance (min 0.3mm)))");
    const auto found = referenced.compatibility(KiCadRelease::V10);
    CHECK(found.refused.empty());
    REQUIRE(found.unverified.size() == std::size_t{1});
    CHECK(has(found.unverified[0].message, "`reference`"));
    refuses(referenced, "which item properties KiCad 10 has is not documented");
    CHECK(!qicad::refusal(found, KiCadRelease::V10, qicad::Validation::Lenient).has_value());
}

TEST_CASE("downgrade: an area check settled by its board") {
    const auto rules = [](const std::string& text) {
        auto read = qicad::CustomRules::parse("(version 2)\n" + text);
        REQUIRE_OK(read);
        return std::move(*read);
    };
    const auto board = [](const std::string& items) {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20261018) (generator \"test\") "
                                          "(layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user)) " +
                                          items + ")");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    };
    const std::string outline = "(polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))";
    const auto area = [&](const std::string& name, const std::string& id) {
        return "(zone (layers \"F.Cu\") (uuid \"" + id + "\") (name \"" + name +
               "\") (keepout (tracks not_allowed) (vias not_allowed) (copperpour allowed) (pads allowed) (footprints allowed)) " + outline + ")";
    };
    const auto footprint = [&](const std::string& angle) {
        return "(footprint \"L:F\" (layer \"F.Cu\") (uuid \"00000000-0000-4000-8000-0000000000f1\") (transform (translate 20 20) (rotate " + angle +
               ") (scale 1 1)) " + area("K", "00000000-0000-4000-8000-0000000000f2") + ")";
    };
    const std::string id = "00000000-0000-4000-8000-0000000000a1";
    const auto guarded = rules("(rule \"Guarded\" (condition \"A.Type == 'Pad' && A.insideArea('K')\") (constraint clearance (min 0.3mm)))");
    const auto unguarded = rules("(rule \"Inside\" (condition \"A.insideArea('K')\") (constraint clearance (min 0.3mm)))");
    const auto unverified = [](const qicad::Compatibility& found, const std::string& why) {
        REQUIRE(found.refused.empty());
        REQUIRE(found.unverified.size() == std::size_t{1});
        if (!has(found.unverified[0].message, why)) {
            test::fail(__FILE__, __LINE__, "expected \"" + why + "\" in: " + found.unverified[0].message);
        }
    };

    // A selector that matches no zone or rule area of the board leaves the call
    // false in both releases, whatever its receiver.
    const qicad::Board empty = board("");
    CHECK(guarded.compatibility(KiCadRelease::V10, empty).exact());
    CHECK(unguarded.compatibility(KiCadRelease::V10, empty).exact());
    CHECK(rules("(rule \"Pattern\" (condition \"A.Type == 'Pad' && A.insideArea('K*')\") (constraint clearance (min 0.3mm)))")
              .compatibility(KiCadRelease::V10, empty)
              .exact());

    // An ordinary rule area of the board's own keeps the guarded call's
    // result; the unguarded one may have a zone receiver.
    const qicad::Board ruleArea = board(area("K", id));
    CHECK(guarded.compatibility(KiCadRelease::V10, ruleArea).exact());
    unverified(unguarded.compatibility(KiCadRelease::V10, ruleArea), "zone receiver");
    // The selector is matched ignoring case, by pattern, and by UUID.
    unverified(rules("(rule \"Pattern\" (condition \"A.insideArea('k*')\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10, ruleArea),
               "zone receiver");
    unverified(rules("(rule \"Id\" (condition \"A.insideArea('" + id + "')\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10, ruleArea),
               "zone receiver");

    // A copper zone the selector can pick is not established to be tested alike.
    const qicad::Board copper = board("(zone (net \"GND\") (layers \"F.Cu\") (uuid \"" + id + "\") (name \"K\") (connect_pads (clearance 0.25)) " + outline + ")");
    unverified(guarded.compatibility(KiCadRelease::V10, copper), "can select the copper zone \"K\"");

    // A footprint's rule area keeps its outline through the conversion to KiCad
    // 10's frame when the footprint is turned by whole right angles only.
    CHECK(guarded.compatibility(KiCadRelease::V10, board(footprint("90"))).exact());
    unverified(guarded.compatibility(KiCadRelease::V10, board(footprint("30"))), "not turned by a whole number of right angles");

    // `AB` is undefined, and a selector that is not a name or pattern does not
    // resolve, board or not.
    unverified(rules("(rule \"Paired\" (condition \"AB.insideArea('K')\") (constraint clearance (min 0.3mm)))").compatibility(KiCadRelease::V10, empty),
               "tests the area of `AB`");
    unverified(rules("(rule \"Numbered\" (condition \"A.Type == 'Pad' && A.insideArea(1)\") (constraint clearance (min 0.3mm)))")
                   .compatibility(KiCadRelease::V10, empty),
               "does not name a single rule area");
}

TEST_CASE("downgrade: what KiCad 10 cannot read is left out of what is written") {
    // Writing for the release does not enforce the findings; whatever they
    // are, what the release cannot read is left out, so that it opens the
    // file, and compatibility() says what that loses.
    const std::string forced = schematicForTen(
        "(net_chain \"C\" (from \"R1\" \"1\") (to \"R2\" \"2\")) "
        "(ellipse (center 10 10) (major_radius 4) (minor_radius 2) (rotation_angle 0) " +
        stroke + " " + uuid + ") (polyline (pts (xy 0 0) (xy 10 0)) " + stroke +
        " (uuid \"c0000000-0000-4000-8000-000000000002\") (custom_property \"Rev\" \"B\"))");
    CHECK(has(forced, "(version 20260306)"));
    CHECK(!has(forced, "net_chain"));
    CHECK(!has(forced, "ellipse"));
    CHECK(!has(forced, "custom_property"));
    CHECK(has(forced, "(polyline"));
    REQUIRE_OK(qicad::Schematic::parse(forced));

    // Forms kept unread from a newer board are left out too.
    auto unknown = qicad::Board::parse(
        "(kicad_pcb (version 20261018) (generator \"test\") (layers (0 \"F.Cu\" signal) (25 \"Edge.Cuts\" user)) (gizmo 1))",
        qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(unknown);
    const auto board = unknown->value.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .release = KiCadRelease::V10});
    REQUIRE_OK(board);
    CHECK(!has(*board, "gizmo"));
    // From a file KiCad 10 reads, they stay.
    auto older = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (generator \"test\") (layers (0 \"F.Cu\" signal) (25 \"Edge.Cuts\" user)) (gizmo 1))",
        qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(older);
    const auto olderBoard = older->value.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .release = KiCadRelease::V10});
    REQUIRE_OK(olderBoard);
    CHECK(has(*olderBoard, "gizmo"));

    // A design rule KiCad 10 cannot load is left out, and the others kept.
    auto rules = qicad::CustomRules::parse(
        "(version 2)\n(rule \"Stacked\" (condition \"A.isStackedVia()\") (constraint via_diameter (min 0.3mm)))\n"
        "(rule \"Ratio\" (constraint hole_aspect_ratio (max 10)))\n(rule \"Width\" (constraint track_width (min 0.2mm)))");
    REQUIRE_OK(rules);
    const auto written = rules->serialize(forTen);
    REQUIRE_OK(written);
    CHECK(!has(*written, "Stacked"));
    CHECK(!has(*written, "Ratio"));
    CHECK(has(*written, "(rule \"Width\""));
}

TEST_CASE("downgrade: an image keeps the size KiCad 10 draws it at") {
    // As in TestSchematic.cpp: 96 PPI now, 94 by the older reckoning.
    const std::string png96 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    const auto scaleAfter = [&](const std::string& scale) -> std::optional<double> {
        const std::string text = schematicForTen("(image (at 0 0)" + scale + " " + uuid + " (data " + png96 + "))");
        CHECK(has(text, "(scale "));
        const auto back = qicad::Schematic::parse(text);
        REQUIRE_OK(back);
        for (const auto& item : back->items()) {
            if (const auto* image = qicad::getIf<qicad::schematic::ImageItem>(&item)) {
                return image->scale;
            }
        }
        return std::nullopt;
    };
    // Written as 2 x 94 / 96, which KiCad 10 draws as 2 is drawn now.
    const auto written = schematicForTen("(image (at 0 0) (scale 2) " + uuid + " (data " + png96 + "))");
    CHECK(has(written, "(scale 1.958333"));
    const auto twice = scaleAfter(" (scale 2)");
    CHECK(twice && std::abs(*twice - 2.0) < 1e-12);
    // A missing scale is 1.
    const auto once = scaleAfter("");
    CHECK(!once || std::abs(*once - 1.0) < 1e-12);
    // An image that cannot be read has no resolution to go by.
    refuses(schematic("(image (at 0 0) (scale 2) " + uuid + " (data AAAA))"), "its image cannot be read");
}
