/// @file
/// Design rule reports in the form KiCad writes them to a file: drc::reportFile().
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::Point2d;
    using qicad::Severity;
    using qicad::board::ItemReference;
    using SourceKind = drc::RequirementSource::Kind;

    /// A board with one of most things a report names, the board's items being, in order: its
    /// outline, a track, a via, a blind via, a footprint, a zone on every copper layer, a teardrop,
    /// text on the silkscreen, a routed arc and a zone on two layers.  The footprint's children
    /// are its reference, a surface pad, a plated and a non-plated hole, a line on the edge and a
    /// keepout, its outline where it is on the board, as a footprint's zone is written.
    const std::string boardText = R"((kicad_pcb (version 20260206)
  (layers (0 "F.Cu" signal) (4 "In1.Cu" signal) (6 "In2.Cu" signal) (8 "In3.Cu" signal) (2 "B.Cu" signal)
          (1 "F.Mask" user) (3 "B.Mask" user) (5 "F.SilkS" user "F.Silkscreen") (25 "Edge.Cuts" user))
  (net 0 "") (net 1 "GND") (net 2 "/USB/Hub{slash}D-") (net 3 "HV_{R}") (net 4 "V_{+3.3}") (net 5 "VCC")
  (gr_rect (start -100 -100) (end 100 100) (stroke (width 0.1) (type solid)) (fill no) (layer "Edge.Cuts") (uuid "00000000-0000-0000-0000-0000000000ff"))
  (segment (start 10 20) (end 15 20) (width 0.2) (layer "F.Cu") (net "GND") (uuid "00000000-0000-0000-0000-000000000001"))
  (via (at 30 40) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu") (net "/USB/Hub{slash}D-") (uuid "00000000-0000-0000-0000-000000000002"))
  (via blind (at 31 40) (size 0.6) (drill 0.3) (layers "F.Cu" "In1.Cu") (net "GND") (uuid "00000000-0000-0000-0000-000000000003"))
  (footprint "L:R" (layer "F.Cu") (at 50 50) (uuid "00000000-0000-0000-0000-000000000004")
    (property "Reference" "R42" (at 0 -3) (layer "F.SilkS") (uuid "00000000-0000-0000-0000-000000000005") (effects (font (size 1 1) (thickness 0.15))))
    (pad "2" smd rect (at 1 0) (size 1 1) (layers "F.Cu" "F.Mask") (net "HV_{R}") (uuid "00000000-0000-0000-0000-000000000006"))
    (pad "1" thru_hole circle (at -1 0) (size 1 1) (drill 0.5) (layers "*.Cu" "*.Mask") (net "V_{+3.3}") (uuid "00000000-0000-0000-0000-000000000007"))
    (pad "" np_thru_hole circle (at 0 2) (size 1 1) (drill 1) (layers "*.Cu" "*.Mask") (uuid "00000000-0000-0000-0000-000000000008"))
    (fp_line (start -2 -2) (end 2 -2) (stroke (width 0.1) (type solid)) (layer "Edge.Cuts") (uuid "00000000-0000-0000-0000-000000000009"))
    (zone (layer "F.Cu") (uuid "00000000-0000-0000-0000-00000000000a") (keepout (tracks not_allowed) (vias not_allowed) (pads allowed) (copperpour allowed) (footprints allowed))
      (polygon (pts (xy 47 53) (xy 53 53) (xy 53 56) (xy 47 56)))))
  (zone (net "GND") (layers "*.Cu") (uuid "00000000-0000-0000-0000-00000000000b") (name "GND") (polygon (pts (xy 60 60) (xy 80 60) (xy 80 80) (xy 60 80))))
  (zone (net "GND") (layer "F.Cu") (uuid "00000000-0000-0000-0000-00000000000c") (attr (teardrop (type padvia))) (polygon (pts (xy 29 39) (xy 30 39) (xy 30 40))))
  (gr_text "I^{2}C A" (at 70 70) (layer "F.SilkS") (uuid "00000000-0000-0000-0000-00000000000d") (effects (font (size 1 1) (thickness 0.15))))
  (arc (start 5 0) (mid 3.535534 3.535534) (end 0 5) (width 0.2) (layer "F.Cu") (net "GND") (uuid "00000000-0000-0000-0000-00000000000e"))
  (zone (net "VCC") (layers "F.Cu" "B.Cu") (uuid "00000000-0000-0000-0000-00000000000f") (priority 2) (polygon (pts (xy 85 85) (xy 90 85) (xy 90 90))))
))";

    qicad::Board parsed(const std::string& text = boardText) {
        auto board = qicad::Board::parse(text);
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    const ItemReference track{1, std::nullopt};
    const ItemReference via{2, std::nullopt};
    const ItemReference blindVia{3, std::nullopt};
    const ItemReference footprint{4, std::nullopt};
    const ItemReference surfacePad{4, 1};
    const ItemReference platedPad{4, 2};
    const ItemReference holePad{4, 3};
    const ItemReference edgeLine{4, 4};
    const ItemReference keepout{4, 5};
    const ItemReference everyLayer{5, std::nullopt};
    const ItemReference teardrop{6, std::nullopt};
    const ItemReference silkText{7, std::nullopt};
    const ItemReference arc{8, std::nullopt};
    const ItemReference twoLayers{9, std::nullopt};

    drc::ViolationItem item(const ItemReference& reference, const std::string& net = {}, const std::string& text = {}) {
        return {reference, qicad::Uuid{}, drc::WholeItem{}, net, text};
    }

    drc::Violation violation(Check check, Severity severity, std::vector<drc::ViolationItem> items, const std::optional<std::string>& layer = "F.Cu") {
        drc::Violation out;
        out.check = check;
        out.severity = severity;
        out.items = std::move(items);
        out.locations = {drc::Location{std::nullopt, Point2d{1, 2}, layer, std::nullopt}};
        return out;
    }

    drc::Measurement measured(double measured, double required, drc::RequirementSource source, drc::Unit unit = drc::Unit::Millimetres) {
        return {measured, required, false, unit, std::move(source)};
    }

    drc::ReportFileOptions options(bool all = false) {
        drc::ReportFileOptions out;
        out.boardName = "Keyboard Hub.kicad_pcb";
        out.created = "2026-11-04T02:58:57";
        out.checks = {{Check::Clearance, Severity::Error}, {Check::FootprintFiltersMismatch, Severity::Ignore}, {Check::MissingCourtyard, Severity::Ignore}};
        out.all = all;
        return out;
    }

    /// Fails, saying what was written, unless `written` is `expected`.
    void same(const std::string& written, const std::string& expected, int line) {
        if (written != expected) {
            test::fail(__FILE__, line, "the report is\n" + written + "\nnot\n" + expected);
        }
    }

    /// Fails, saying what was written, unless `written` holds `expected`.
    void holds(const std::string& written, const std::string& expected, int line) {
        if (written.find(expected) == std::string::npos) {
            test::fail(__FILE__, line, "the report\n" + written + "\nhas no\n" + expected);
        }
    }

    /// The report of `found` alone, the part of it of the DRC violations.
    std::string violationsOf(const qicad::Board& board, std::vector<drc::Violation> found, bool all = false) {
        drc::Report report;
        for (auto& one : found) {
            report.violations.insert(std::move(one));
        }
        const std::string written = drc::reportFile(report, board, options(all));
        const std::size_t start = written.find(" DRC violations **\n");
        const std::size_t end = written.find("\n** Found ", start);
        return start == std::string::npos || end == std::string::npos ? written : written.substr(start + 19, end - start - 19);
    }

}  // namespace

TEST_CASE("report file: errors, warnings, missing connections apart, footprint errors and ignored checks") {
    const qicad::Board board = parsed();
    drc::Report report;
    report.violations.insert(violation(Check::UnconnectedItems, Severity::Error, {item(track, "GND"), item(everyLayer, "GND")}));
    drc::Violation clearance = violation(Check::Clearance, Severity::Error, {item(track, "GND"), item(surfacePad, "HV_{R}")});
    clearance.measurement = measured(0.1495, 0.15, {SourceKind::Rule, "Clearance"});
    report.violations.insert(clearance);
    report.violations.insert(violation(Check::TrackDangling, Severity::Warning, {item(track, "GND")}));
    report.violations.insert(violation(Check::MissingCourtyard, Severity::Ignore, {item(footprint)}, std::nullopt));
    drc::Violation excluded = violation(Check::Clearance, Severity::Error, {item(track, "GND"), item(via, "/USB/Hub{slash}D-")});
    excluded.measurement = measured(0.1, 0.2, {SourceKind::NetClass, "Default"});
    excluded.exclusion = drc::Exclusion{drc::Marker{}, "reviewed"};
    report.violations.insert(excluded);
    report.violations.insert(violation(Check::DuplicateFootprints, Severity::Error, {item(footprint)}, std::nullopt));

    same(drc::reportFile(report, board, options()),
         "** Drc report for Keyboard Hub.kicad_pcb **\n"
         "** Created on 2026-11-04T02:58:57 **\n"
         "** Report includes: Errors, Warnings **\n"
         "\n"
         "** Found 2 DRC violations **\n"
         "[clearance]: Clearance violation (rule 'Clearance' clearance 0.1500 mm; actual 0.1495 mm)\n"
         "    Rule: Clearance; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(51.0000 mm, 50.0000 mm): Pad 2 [HV_{R}] of R42 on F.Cu\n"
         "[track_dangling]: Track has unconnected end\n"
         "    Local override; warning\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "\n"
         "** Found 1 unconnected pads **\n"
         "[unconnected_items]: Missing connection between items\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(60.0000 mm, 60.0000 mm): Zone 'GND' [GND] on F.Cu, B.Cu and 3 more, priority 0\n"
         "\n"
         "** Found 1 Footprint errors **\n"
         "[duplicate_footprints]: Duplicate footprints\n"
         "    Local override; error\n"
         "    @(50.0000 mm, 50.0000 mm): Footprint R42\n"
         "\n"
         "** Ignored checks **\n"
         "    - Footprint has no courtyard defined\n"
         "    - Footprint doesn't match symbol's footprint filters\n"
         "\n"
         "** End of Report **\n",
         __LINE__);

    // All of them: those at ignore severity and the excluded after the warnings, and missing
    // connections still apart.
    same(drc::reportFile(report, board, options(true)),
         "** Drc report for Keyboard Hub.kicad_pcb **\n"
         "** Created on 2026-11-04T02:58:57 **\n"
         "** Report includes: Errors, Warnings, Ignored, Exclusions **\n"
         "\n"
         "** Found 4 DRC violations **\n"
         "[clearance]: Clearance violation (rule 'Clearance' clearance 0.1500 mm; actual 0.1495 mm)\n"
         "    Rule: Clearance; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(51.0000 mm, 50.0000 mm): Pad 2 [HV_{R}] of R42 on F.Cu\n"
         "[track_dangling]: Track has unconnected end\n"
         "    Local override; warning\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "[missing_courtyard]: Footprint has no courtyard defined\n"
         "    Local override; ignore\n"
         "    @(50.0000 mm, 50.0000 mm): Footprint R42\n"
         "[clearance]: Clearance violation (netclass 'Default' clearance 0.2000 mm; actual 0.1000 mm)\n"
         "    Rule: netclass 'Default'; excluded (reviewed)\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "\n"
         "** Found 1 unconnected pads **\n"
         "[unconnected_items]: Missing connection between items\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(60.0000 mm, 60.0000 mm): Zone 'GND' [GND] on F.Cu, B.Cu and 3 more, priority 0\n"
         "\n"
         "** Found 1 Footprint errors **\n"
         "[duplicate_footprints]: Duplicate footprints\n"
         "    Local override; error\n"
         "    @(50.0000 mm, 50.0000 mm): Footprint R42\n"
         "\n"
         "** Ignored checks **\n"
         "    - Footprint has no courtyard defined\n"
         "    - Footprint doesn't match symbol's footprint filters\n"
         "\n"
         "** End of Report **\n",
         __LINE__);

    // Nothing found, it says so, and lists only the checks it was told are ignored.
    drc::ReportFileOptions none = options();
    none.checks.clear();
    same(drc::reportFile(drc::Report{}, board, none),
         "** Drc report for Keyboard Hub.kicad_pcb **\n"
         "** Created on 2026-11-04T02:58:57 **\n"
         "** Report includes: Errors, Warnings **\n"
         "\n"
         "** Found 0 DRC violations **\n"
         "\n"
         "** Found 0 unconnected pads **\n"
         "\n"
         "** Found 0 Footprint errors **\n"
         "\n"
         "** Ignored checks **\n"
         "\n"
         "** End of Report **\n",
         __LINE__);
}

TEST_CASE("report file: ignored checks in the order a report KiCad wrote lists them") {
    const qicad::Board board = parsed();
    drc::ReportFileOptions ignored = options();
    ignored.checks.clear();
    for (const Check check : {Check::LibraryFootprintMismatch, Check::FootprintTypeMismatch, Check::FootprintFiltersMismatch, Check::TuningProfileTrackGeometries,
                              Check::TrackNotCenteredOnVia, Check::MissingCourtyard, Check::Clearance, Check::TextThickness}) {
        ignored.checks[check] = Severity::Ignore;
    }
    holds(drc::reportFile(drc::Report{}, board, ignored),
          "** Ignored checks **\n"
          "    - Clearance violation\n"
          "    - Footprint has no courtyard defined\n"
          "    - Text thickness out of range\n"
          "    - Track endpoint not centered on via\n"
          "    - Tuning profile track geometries\n"
          "    - Footprint doesn't match symbol's footprint filters\n"
          "    - Footprint component type doesn't match footprint pads\n"
          "    - Footprint doesn't match copy in library\n"
          "\n"
          "** End of Report **\n",
          __LINE__);
}

TEST_CASE("report file: one severity by check, in the order a report KiCad wrote shows, then by where its items are in the file") {
    const qicad::Board board = parsed();
    const auto marked = [](drc::Violation found, const std::vector<std::string>& items, std::int64_t x, std::optional<std::string> layer = std::nullopt) {
        drc::Marker marker;
        for (const std::string& one : items) {
            marker.items.emplace_back(one);
        }
        marker.xNanometres = x;
        marker.layer = std::move(layer);
        found.marker = std::move(marker);
        return found;
    };
    // The markers' items are each the other way about from the file's order, and the report
    // holds them by check.  Checks a KiCad report showed go first, in its order, the rest by identifier.  Dangling tracks and vias go together, by where they are in the file;
    // copper slivers, with no items, by their markers' layers.  Footprint filters are not
    // schematic parity, so not footprint errors.
    const std::string written =
        violationsOf(board, {marked(violation(Check::TrackWidth, Severity::Error, {item(track, "GND")}), {"1"}, 0),
                             marked(violation(Check::AnnularWidth, Severity::Error, {item(blindVia, "GND")}), {"1"}, 0),
                             marked(violation(Check::AnnularWidth, Severity::Error, {item(via, "/USB/Hub{slash}D-")}), {"2"}, 0),
                             marked(violation(Check::Clearance, Severity::Error, {item(track, "GND"), item(surfacePad, "HV_{R}")}), {"1", "2"}, 0),
                             marked(violation(Check::Clearance, Severity::Error, {item(track, "GND"), item(via, "/USB/Hub{slash}D-")}), {"2", "1"}, 5),
                             marked(violation(Check::TrackDangling, Severity::Warning, {item(arc, "GND")}), {"1"}, 0),
                             marked(violation(Check::ViaDangling, Severity::Warning, {item(blindVia, "GND")}), {"2"}, 0),
                             marked(violation(Check::ViaDangling, Severity::Warning, {item(via, "/USB/Hub{slash}D-")}), {"3"}, 0),
                             marked(violation(Check::TrackDangling, Severity::Warning, {item(track, "GND")}), {"4"}, 0),
                             marked(violation(Check::CopperSliver, Severity::Warning, {}, "In1.Cu"), {}, 0, "BL_In1_Cu"),
                             marked(violation(Check::CopperSliver, Severity::Warning, {}, "B.Cu"), {}, 5, "BL_B_Cu"),
                             violation(Check::FootprintFiltersMismatch, Severity::Warning, {item(footprint)}, std::nullopt)});
    same(written,
         "[annular_width]: Annular width\n"
         "    Local override; error\n"
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "[annular_width]: Annular width\n"
         "    Local override; error\n"
         "    @(31.0000 mm, 40.0000 mm): Blind via [GND] on F.Cu - In1.Cu\n"
         "[clearance]: Clearance violation\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "[clearance]: Clearance violation\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "    @(51.0000 mm, 50.0000 mm): Pad 2 [HV_{R}] of R42 on F.Cu\n"
         "[track_width]: Track width\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "[track_dangling]: Track has unconnected end\n"
         "    Local override; warning\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         "[via_dangling]: Via is not connected or connected on only one layer\n"
         "    Local override; warning\n"
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "[via_dangling]: Via is not connected or connected on only one layer\n"
         "    Local override; warning\n"
         "    @(31.0000 mm, 40.0000 mm): Blind via [GND] on F.Cu - In1.Cu\n"
         "[track_dangling]: Track has unconnected end\n"
         "    Local override; warning\n"
         "    @(0.0000 mm, 0.0000 mm): Track (arc) [GND] on F.Cu, length 7.8540 mm\n"
         "[copper_sliver]: Copper sliver (B.Cu)\n"
         "    Local override; warning\n"
         "[copper_sliver]: Copper sliver (In1.Cu)\n"
         "    Local override; warning\n"
         "[footprint_filters_mismatch]: Footprint doesn't match symbol's footprint filters\n"
         "    Local override; warning\n"
         "    @(50.0000 mm, 50.0000 mm): Footprint R42\n",
         __LINE__);
}

TEST_CASE("report file: each item where the board has it and as it is known") {
    const qicad::Board board = parsed();
    const std::string written = violationsOf(
        board, {violation(Check::GenericError, Severity::Error,
                          {item(track, "GND"), item(via, "/USB/Hub{slash}D-"), item(blindVia, "GND"), item(surfacePad, "HV_{R}"), item(platedPad, "V_{+3.3}"),
                           item(holePad), item(edgeLine), item(keepout), item(everyLayer, "GND"), item(teardrop, "GND"), item(silkText, {}, "I^{2}C A"),
                           item(arc, "GND"), item(twoLayers, "VCC"), item({4, 0}, {}, "R42")})});
    same(written,
         "[generic_error]: Error\n"
         "    Local override; error\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n"
         // Its net as the characters its name's spellings stand for.
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "    @(31.0000 mm, 40.0000 mm): Blind via [GND] on F.Cu - In1.Cu\n"
         "    @(51.0000 mm, 50.0000 mm): Pad 2 [HV_{R}] of R42 on F.Cu\n"
         // A hole through the board has no one layer.
         "    @(49.0000 mm, 50.0000 mm): PTH pad 1 [V_{+3.3}] of R42\n"
         "    @(50.0000 mm, 52.0000 mm): NPTH pad of R42\n"
         "    @(48.0000 mm, 48.0000 mm): Segment of R42 on Edge.Cuts\n"
         "    @(47.0000 mm, 53.0000 mm): Rule area of R42 on F.Cu\n"
         // Layers by their numbers in the table, which puts B.Cu after F.Cu.
         "    @(60.0000 mm, 60.0000 mm): Zone 'GND' [GND] on F.Cu, B.Cu and 3 more, priority 0\n"
         "    @(29.0000 mm, 39.0000 mm): Teardrop [GND] on F.Cu\n"
         // Text as it is drawn, its markup and all, on the layer as the board shows it.
         "    @(70.0000 mm, 70.0000 mm): PCB text 'I^{2}C A' on F.Silkscreen\n"
         // A routed arc is where its centre is, and as long as it runs.
         "    @(0.0000 mm, 0.0000 mm): Track (arc) [GND] on F.Cu, length 7.8540 mm\n"
         "    @(85.0000 mm, 85.0000 mm): Zone [VCC] on F.Cu and B.Cu, priority 2\n"
         "    @(50.0000 mm, 47.0000 mm): Reference field of R42 (R42)\n",
         __LINE__);
    // Text goes to the end of its first line.
    holds(violationsOf(board, {violation(Check::GenericError, Severity::Error, {item(silkText, {}, "first\nsecond")})}), "PCB text 'first...' on F.Silkscreen\n",
          __LINE__);
}

TEST_CASE("report file: what sets a violation apart, and the rule it breaks") {
    const qicad::Board board = parsed();
    const auto one = [&](drc::Violation found) { return violationsOf(board, {std::move(found)}, true); };

    // The nets shorted as the board holds them.
    drc::Violation shorted = violation(Check::ShortingItems, Severity::Error, {item(via, "/USB/Hub{slash}D-"), item(track, "GND")});
    shorted.detail = drc::NetMismatch{"GND", "/USB/Hub{slash}D-"};
    same(one(shorted),
         "[shorting_items]: Items shorting two nets (nets GND and /USB/Hub{slash}D-)\n"
         "    Local override; error\n"
         "    @(30.0000 mm, 40.0000 mm): Via [/USB/Hub/D-] on F.Cu - B.Cu\n"
         "    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm\n",
         __LINE__);

    // The board's own settings, named for what they are.
    drc::Violation hole = violation(Check::HoleClearance, Severity::Error, {item(platedPad, "V_{+3.3}"), item(via, "/USB/Hub{slash}D-")});
    hole.measurement = measured(0.0, 0.25, {SourceKind::Project, {}});
    holds(one(hole), "[hole_clearance]: Hole clearance violation (board setup constraints hole clearance 0.2500 mm; actual 0.0000 mm)\n    Rule: board setup constraints hole; error\n",
          __LINE__);
    drc::Violation holes = violation(Check::HoleToHole, Severity::Warning, {item(via, "/USB/Hub{slash}D-"), item(platedPad, "V_{+3.3}")});
    holes.measurement = measured(0.1769, 0.2495, {SourceKind::BuiltIn, {}});
    holds(one(holes), "[hole_to_hole]: Drilled hole too close to other hole (board setup constraints min 0.2495 mm; actual 0.1769 mm)\n    Rule: board setup constraints; warning\n",
          __LINE__);
    drc::Violation annular = violation(Check::AnnularWidth, Severity::Error, {item(via, "/USB/Hub{slash}D-")});
    annular.measurement = measured(0.075, 0.1, {SourceKind::Project, {}});
    holds(one(annular), "[annular_width]: Annular width (board setup constraints min annular width 0.1000 mm; actual 0.0750 mm)\n    Rule: board setup constraints; error\n",
          __LINE__);
    drc::Violation width = violation(Check::TrackWidth, Severity::Error, {item(track, "GND")});
    width.measurement = measured(0.15, 0.1636, {SourceKind::Rule, "Superspeed trace width (outer)"});
    holds(one(width),
          "[track_width]: Track width (rule 'Superspeed trace width (outer)' min width 0.1636 mm; actual 0.1500 mm)\n    Rule: Superspeed trace width (outer); error\n",
          __LINE__);
    drc::Violation diameter = violation(Check::ViaDiameter, Severity::Error, {item(via, "/USB/Hub{slash}D-")});
    diameter.measurement = measured(0.45, 0.5, {SourceKind::NetClass, "Default"});
    holds(one(diameter), "[via_diameter]: Via diameter (netclass 'Default' min diameter 0.5000 mm; actual 0.4500 mm)\n    Rule: netclass 'Default'; error\n", __LINE__);
    // Of a maximum, and of what is not a length.
    drc::Violation segment = violation(Check::TrackSegmentLength, Severity::Error, {item(track, "GND")});
    segment.measurement = drc::Measurement{20.0, 15.0, true, drc::Unit::Millimetres, {SourceKind::Rule, "short"}};
    holds(one(segment), "(rule 'short' max length 15.0000 mm; actual 20.0000 mm)\n", __LINE__);
    drc::Violation spokes = violation(Check::StarvedThermal, Severity::Error, {item(everyLayer, "GND"), item(surfacePad, "HV_{R}")});
    spokes.measurement = measured(1, 2, {SourceKind::Project, {}}, drc::Unit::Count);
    holds(one(spokes), "[starved_thermal]: Starved thermal relief (board setup constraints min spoke count 2; actual 1)\n", __LINE__);
    drc::Violation angle = violation(Check::TrackAngle, Severity::Error, {item(track, "GND")});
    angle.measurement = measured(90, 135, {SourceKind::Rule, "gentle"}, drc::Unit::Degrees);
    holds(one(angle), "(rule 'gentle' min angle 135.0000 deg; actual 90.0000 deg)\n", __LINE__);
    drc::Violation ratio = violation(Check::HoleAspectRatio, Severity::Error, {item(via, "/USB/Hub{slash}D-")});
    ratio.measurement = drc::Measurement{10.6667, 8, true, drc::Unit::Ratio, {SourceKind::Rule, "deep"}};
    holds(one(ratio), "(rule 'deep' max aspect ratio 8.0000; actual 10.6667)\n", __LINE__);
    // A pad's own clearance is a local override.
    drc::Violation own = violation(Check::Clearance, Severity::Error, {item(track, "GND"), item(surfacePad, "HV_{R}")});
    own.measurement = measured(0.1, 0.3, {SourceKind::Pad, {}});
    holds(one(own), "[clearance]: Clearance violation (local override clearance 0.3000 mm; actual 0.1000 mm)\n    Local override; error\n", __LINE__);
    // A differential pair's rule as the report this form is taken from names it.
    drc::Violation gap = violation(Check::DifferentialPairGapOutOfRange, Severity::Error, {item(track, "GND")});
    gap.measurement = measured(0.2019, 0.2032, {SourceKind::Rule, "90-ohm SuperSpeed diff pair gap"});
    holds(one(gap), "(90-ohm SuperSpeed diff pair gap minimum gap 0.2032 mm; actual 0.2019 mm)\n    Rule: 90-ohm SuperSpeed diff pair gap; error\n", __LINE__);

    // With nothing measured, what required it.
    drc::Violation silk = violation(Check::SilkscreenOverlap, Severity::Warning, {item(silkText, {}, "I^{2}C A"), item(edgeLine)}, "F.SilkS");
    silk.source = drc::RequirementSource{SourceKind::BuiltIn, {}};
    holds(one(silk), "[silk_overlap]: Silkscreen clearance\n    Rule: board setup constraints silk; warning\n", __LINE__);
    drc::Violation courtyards = violation(Check::CourtyardsOverlap, Severity::Error, {item(footprint), item(footprint)}, "F.CrtYd");
    courtyards.source = drc::RequirementSource{SourceKind::BuiltIn, {}};
    holds(one(courtyards), "[courtyards_overlap]: Courtyards overlap\n    Rule: board setup constraints courtyard; error\n", __LINE__);
    // Silk on a mask opening, with no rule selecting a clearance, is held to the mask's floor alone.
    drc::Violation clipped = violation(Check::SilkscreenOverCopper, Severity::Warning, {item(silkText, {}, "I^{2}C A"), item(surfacePad, "HV_{R}")}, "F.SilkS");
    clipped.source = drc::RequirementSource{SourceKind::BuiltIn, {}};
    holds(one(clipped), "[silk_over_copper]: Silkscreen clipped by solder mask\n    Local override; warning\n", __LINE__);
    drc::Violation thin = violation(Check::TextThickness, Severity::Warning, {item(silkText, {}, "I^{2}C A")}, "F.SilkS");
    thin.source = drc::RequirementSource{SourceKind::Project, {}};
    same(one(thin),
         "[text_thickness]: Text thickness out of range (TrueType font characters with insufficient stroke weight)\n"
         "    Rule: board setup constraints silk text thickness; warning\n"
         "    @(70.0000 mm, 70.0000 mm): PCB text 'I^{2}C A' on F.Silkscreen\n",
         __LINE__);
    drc::Violation disallowed = violation(Check::ItemsNotAllowed, Severity::Error, {item(via, "/USB/Hub{slash}D-")});
    disallowed.detail = drc::DisallowedKind{qicad::customRules::ItemKind::Via};
    disallowed.source = drc::RequirementSource{SourceKind::Rule, "no vias"};
    holds(one(disallowed), "[items_not_allowed]: Items not allowed (rule 'no vias')\n    Rule: no vias; error\n", __LINE__);

    // A bridge on the side it is on, by the board's least width of mask.
    for (const auto& [layer, side] : {std::pair{"F.Mask", "Front"}, std::pair{"B.Mask", "Back"}}) {
        holds(one(violation(Check::SolderMaskBridge, Severity::Error, {item(track, "GND"), item(surfacePad, "HV_{R}")}, layer)),
              "[solder_mask_bridge]: " + std::string(side) + " solder mask aperture bridges items with different nets\n    Rule: board setup solder mask min width; error\n",
              __LINE__);
    }
    // Why an outline is malformed.
    drc::Violation open = violation(Check::InvalidOutline, Severity::Error, {item(edgeLine), item(edgeLine)}, "Edge.Cuts");
    open.detail = drc::OutlineProblem{drc::OutlineCondition::Open};
    same(one(open),
         "[invalid_outline]: Board has malformed outline (not a closed shape)\n"
         "    Local override; error\n"
         "    @(48.0000 mm, 48.0000 mm): Segment of R42 on Edge.Cuts\n"
         "    @(48.0000 mm, 48.0000 mm): Segment of R42 on Edge.Cuts\n",
         __LINE__);
    // A sliver by its layer, with no items to name.
    same(one(violation(Check::CopperSliver, Severity::Warning, {}, "In2.Cu")), "[copper_sliver]: Copper sliver (In2.Cu)\n    Local override; warning\n", __LINE__);
}

TEST_CASE("report file: a keepout an item is in is what it breaks, and not listed as an item") {
    qicad::Board board = parsed(R"((kicad_pcb (version 20260206)
  (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (25 "Edge.Cuts" user))
  (net 0 "") (net 1 "GND")
  (footprint "L:J" (layer "F.Cu") (at 10 10) (uuid "00000000-0000-0000-0000-000000000001")
    (property "Reference" "J1" (at 0 -3) (layer "F.SilkS") (uuid "00000000-0000-0000-0000-000000000002") (effects (font (size 1 1) (thickness 0.15))))
    (zone (layer "F.Cu") (uuid "00000000-0000-0000-0000-000000000003") (keepout (tracks not_allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed))
      (polygon (pts (xy 8 8) (xy 12 8) (xy 12 12) (xy 8 12)))))
  (segment (start 5 10) (end 15 10) (width 0.2) (layer "F.Cu") (net "GND") (uuid "00000000-0000-0000-0000-000000000004"))
  (zone (layer "F.Cu") (uuid "00000000-0000-0000-0000-000000000005") (name "no copper") (keepout (tracks not_allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed))
    (polygon (pts (xy 30 0) (xy 40 0) (xy 40 20) (xy 30 20))))
  (segment (start 25 10) (end 35 10) (width 0.2) (layer "F.Cu") (net "GND") (uuid "00000000-0000-0000-0000-000000000006"))
))");
    const qicad::Environment environment;
    drc::RuleSet rules = board.designRules(environment, nullptr);
    rules.checks = {{Check::ItemsNotAllowed, Severity::Error}};
    auto report = board.checkDesignRulesAndWait(std::move(rules), environment);
    REQUIRE_OK(report);
    const std::string written = drc::reportFile(*report, board, options());
    holds(written,
          "[items_not_allowed]: Items not allowed (keepout area of J1)\n"
          "    Rule: keepout area of J1; error\n"
          "    @(5.0000 mm, 10.0000 mm): Track [GND] on F.Cu, length 10.0000 mm\n",
          __LINE__);
    holds(written,
          "[items_not_allowed]: Items not allowed (keepout area 'no copper')\n"
          "    Rule: keepout area 'no copper'; error\n"
          "    @(25.0000 mm, 10.0000 mm): Track [GND] on F.Cu, length 10.0000 mm\n",
          __LINE__);
    CHECK(written.find("Rule area") == std::string::npos);
}
