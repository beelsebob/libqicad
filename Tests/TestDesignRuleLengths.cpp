/// @file
/// Checking routes: the lengths of the routes rules select, in space and in time, their vias, the skew
/// between nets, and how differential pairs run together: length_out_of_range, too_many_vias,
/// skew_out_of_range, diff_pair_gap_out_of_range and diff_pair_uncoupled_length_too_long.  And what of
/// routes is not checked.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::board::ItemReference;

    /// A UUID ending in `n`, so that they sort as their numbers do.
    std::string uuid(int n) {
        std::string digits = std::to_string(n);
        return "00000000-0000-0000-0000-" + std::string(12 - digits.size(), '0') + digits;
    }

    const std::string twoLayers = "(0 \"F.Cu\" signal) (2 \"B.Cu\" signal)";
    const std::string fourLayers = "(0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal)";

    /// A board of `body`, with the nets `nets`, on the copper layers `layers`.
    qicad::Board parsed(const std::string& body, const std::vector<std::string>& nets, const std::string& layers = twoLayers) {
        std::string declared = "(net 0 \"\")";
        for (std::size_t i = 0; i < nets.size(); ++i) {
            declared += " (net " + std::to_string(i + 1) + " \"" + nets[i] + "\")";
        }
        auto board = qicad::Board::parse("(kicad_pcb (version 20260206)\n  (layers " + layers + " (25 \"Edge.Cuts\" user) (35 \"F.Fab\" user))\n  " + declared +
                                         "\n"
                                         "  (gr_rect (start -100 -100) (end 100 100) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid "
                                         "\"00000000-0000-0000-0000-0000000000ff\"))\n" +
                                         body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    qicad::Project project(const std::string& text) {
        auto read = qicad::Project::parse(text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + read.error().message);
            return qicad::Project{};
        }
        return std::move(*read);
    }

    qicad::CustomRules rulesOf(const std::string& text) {
        auto read = qicad::CustomRules::parse("(version 1)\n" + text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + read.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*read);
    }

    std::string number(double value) {
        return std::to_string(value);
    }

    std::string track(double x0, double y0, double x1, double y1, const std::string& net, int id, double width = 0.1, const std::string& layer = "F.Cu") {
        return "(segment (start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) + ") (width " + number(width) + ") (layer \"" +
               layer + "\") (net \"" + net + "\") (uuid \"" + uuid(id) + "\"))\n";
    }

    /// A routed arc from (x0, y0) through (xm, ym) to (x1, y1).
    std::string arc(double x0, double y0, double xm, double ym, double x1, double y1, const std::string& net, int id, double width = 0.1) {
        return "(arc (start " + number(x0) + " " + number(y0) + ") (mid " + number(xm) + " " + number(ym) + ") (end " + number(x1) + " " + number(y1) +
               ") (width " + number(width) + ") (layer \"F.Cu\") (net \"" + net + "\") (uuid \"" + uuid(id) + "\"))\n";
    }

    /// A through via 0.6 mm across.
    std::string via(double x, double y, const std::string& net, int id) {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"" + net + "\") (uuid \"" + uuid(id) +
               "\"))\n";
    }

    /// A footprint at (x, y) with one pad 1 mm square on F.Cu, of `net`, its `extra` members after its size.
    std::string padAt(double x, double y, const std::string& net, int id, const std::string& extra = "") {
        return "(footprint \"L:P\" (layer \"F.Cu\") (at " + number(x) + " " + number(y) + ") (uuid \"" + uuid(id + 1000) +
               "\") (property \"Reference\" \"P" + std::to_string(id) +
               "\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n"
               "  (pad \"1\" smd rect (at 0 0) (size 1 1) " +
               extra + " (layers \"F.Cu\") (net \"" + net + "\") (uuid \"" + uuid(id) + "\")))\n";
    }

    /// `board` checked for the checks of routes, under `rules`.
    drc::Report checked(const qicad::Board& board, const std::string& rules, const qicad::Project* inProject = nullptr) {
        const qicad::CustomRules parsedRules = rulesOf(rules);
        qicad::Environment environment;
        environment.project = inProject;
        drc::RuleSet set = board.designRules(environment, &parsedRules);
        set.checks = {{Check::LengthOutOfRange, qicad::Severity::Error},
                      {Check::SkewOutOfRange, qicad::Severity::Error},
                      {Check::TooManyVias, qicad::Severity::Error},
                      {Check::DifferentialPairGapOutOfRange, qicad::Severity::Error},
                      {Check::DifferentialPairUncoupledLengthTooLong, qicad::Severity::Error}};
        auto report = board.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        return std::move(*report);
    }

    bool near(double a, double b, double within = 1e-9) {
        return std::abs(a - b) < within;
    }

    drc::Violation only(const drc::Report& report, const std::source_location& from = std::source_location::current()) {
        if (report.violations.size() != 1) {
            test::fail(from.file_name(), static_cast<int>(from.line()), "expected one violation, not " + std::to_string(report.violations.size()));
            for (const auto& violation : report.violations) {
                std::cerr << "    " << drc::to_string(violation.check) << '\n';
            }
            throw test::Abort{};
        }
        return *report.violations.begin();
    }

    std::vector<drc::Violation> ofCheck(const drc::Report& report, Check check) {
        std::vector<drc::Violation> out;
        std::ranges::copy_if(report.violations, std::back_inserter(out), [&](const drc::Violation& violation) { return violation.check == check; });
        return out;
    }

    std::vector<std::string> markerItems(const drc::Violation& violation) {
        std::vector<std::string> out;
        for (const auto& item : violation.marker->items) {
            out.push_back(item.str());
        }
        return out;
    }

    bool warned(const drc::Report& report, std::string_view text) {
        return std::ranges::any_of(report.warnings, [&](const qicad::Error& warning) { return warning.message.find(text) != std::string::npos; });
    }

    const qicad::Project flat = project(R"({"board": {"design_settings": {"rules": {"use_height_for_length_calcs": false}}}})");

    /// A net "A": a straight track 10 mm long ending in a via 0.6 mm across, so 0.3 mm of it in the via's
    /// land, and a half circle of radius 5, as items 1, 3 and 2.
    const std::string routeA = track(0, 0, 10, 0, "A", 1) + arc(20, 0, 25, 5, 30, 0, "A", 2) + via(10, 0, "A", 3);
    const double lengthA = 9.7 + 5.0 * std::numbers::pi;

}  // namespace

TEST_CASE("design rules: a route's length is its tracks' and arcs' outside its lands, curves measured exactly") {
    const qicad::Board board = parsed(routeA, {"A"});
    const drc::Violation violation = only(checked(board, "(rule long (constraint length (max 20mm)))", &flat));
    CHECK(violation.check == Check::LengthOutOfRange);
    REQUIRE(violation.measurement.has_value());
    CHECK(near(violation.measurement->measured, lengthA));
    CHECK(violation.measurement->required == 20.0);
    CHECK(violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Millimetres);
    CHECK(violation.measurement->source.name == "long");
    // Every piece of the route, its marker the UUIDs ascending at the first of them.
    CHECK(violation.items.size() == 3);
    CHECK(markerItems(violation) == (std::vector{uuid(1), uuid(2), uuid(3)}));
    CHECK(violation.marker->xNanometres == 0);
    CHECK(violation.marker->yNanometres == 0);
    CHECK(!violation.marker->layer.has_value());

    // Within its bounds, nothing; under a minimum, the minimum, which is tested first.
    CHECK(checked(board, "(rule long (constraint length (min 25mm) (max 26mm)))", &flat).violations.empty());
    const drc::Violation short_ = only(checked(board, "(rule long (constraint length (min 30mm) (max 20mm)))", &flat));
    CHECK(!short_.measurement->maximum);
    CHECK(short_.measurement->required == 30.0);
    // No rule, no requirement.
    CHECK(checked(board, "", &flat).violations.empty());
    // A via not selected keeps its land's part of the track.
    const drc::Violation unselected = only(checked(board, "(rule long (constraint length (max 20mm)) (condition \"A.Type != 'Via'\"))", &flat));
    CHECK(near(unselected.measurement->measured, lengthA + 0.3));
}

TEST_CASE("design rules: a via adds its height through the board, unless the project says not") {
    // A via a track ends in on one layer only is a stub, adding nothing.
    const qicad::Board board = parsed(routeA, {"A"});
    CHECK(near(only(checked(board, "(rule long (constraint length (max 20mm)))")).measurement->measured, lengthA));
    // Ends of tracks in its land on both faces: from face to face of the default 1.6 mm stackup.
    const qicad::Board through = parsed(routeA + track(10, 0, 15, 0, "A", 4, 0.1, "B.Cu"), {"A"});
    CHECK(near(only(checked(through, "(rule long (constraint length (max 20mm)))")).measurement->measured, lengthA + 4.7 + 1.6));
    // Tracks joining it on F.Cu and In1.Cu: only that far, the default stackup's foils 0.035 mm and its
    // dielectrics sharing the rest.
    const qicad::Board joined = parsed(track(0, 0, 10, 0, "A", 1) + via(10, 0, "A", 3) + track(10, 0, 20, 0, "A", 4, 0.1, "In1.Cu"), {"A"}, fourLayers);
    const double dielectric = (1.6 - 4 * 0.035) / 3.0;
    CHECK(near(only(checked(joined, "(rule long (constraint length (max 1mm)))")).measurement->measured, 19.4 + 0.035 + dielectric + 0.0175));
}

TEST_CASE("design rules: a pad selected adds its die length, and keeps its land's part of a track") {
    const qicad::Board board = parsed(padAt(0, 0, "A", 5, "(die_length 2.5)") + track(0, 0, 10, 0, "A", 1), {"A"});
    // 0.5 mm of the track is in the pad's land.
    CHECK(near(only(checked(board, "(rule long (constraint length (max 5mm)))")).measurement->measured, 9.5 + 2.5));
    // A net of pads alone is measured too.
    const qicad::Board pads = parsed(padAt(0, 0, "B", 5, "(die_length 3)"), {"B"});
    const drc::Violation violation = only(checked(pads, "(rule long (constraint length (min 5mm)))"));
    CHECK(near(violation.measurement->measured, 3.0));
    CHECK(markerItems(violation) == std::vector{uuid(5)});
}

TEST_CASE("design rules: each rule measures the part of a net it selects") {
    const qicad::Board board = parsed(track(0, 0, 10, 0, "A", 1) + track(0, 5, 4, 5, "A", 2, 0.1, "B.Cu"), {"A"});
    const drc::Violation violation = only(checked(board, "(rule back (constraint length (max 3mm)) (condition \"A.Layer == 'B.Cu'\"))", &flat));
    CHECK(near(violation.measurement->measured, 4.0));
    CHECK(markerItems(violation) == std::vector{uuid(2)});
    // A later rule takes what it selects from an earlier one, which measures the rest.
    const drc::Report both = checked(board,
                                     "(rule all (constraint length (max 3mm)))\n"
                                     "(rule back (constraint length (max 1mm)) (condition \"A.Layer == 'B.Cu'\"))",
                                     &flat);
    CHECK(both.violations.size() == 2);
}

TEST_CASE("design rules: a length in time, by the net class's tuning profile") {
    const qicad::Project profiled = project(R"({"net_settings": {"classes": [{"name": "Default", "tuning_profile": "fast"}]},
        "tuning_profiles": {"tuning_profiles_impedance_geometric": [{"profile_name": "fast", "layer_entries": [{"signal_layer": "F.Cu", "delay": 6}]}]}})");
    // 9.5 mm of track outside the pad, at 6 ps a millimetre, and the pad's own 5 ps.
    const qicad::Board board = parsed(padAt(0, 0, "A", 5, "(die_delay 5)") + track(0, 0, 10, 0, "A", 1), {"A"});
    const drc::Violation violation = only(checked(board, "(rule timed (constraint length (max 50ps)))", &profiled));
    CHECK(near(violation.measurement->measured, 62.0));
    CHECK(violation.measurement->unit == drc::Unit::Picoseconds);
    CHECK(violation.measurement->required == 50.0);
    // With no profile, the tracks add no delay, and the pad its own.
    CHECK(near(only(checked(board, "(rule timed (constraint length (min 10ps)))")).measurement->measured, 5.0));
    // One constraint cannot mix the two.
    const drc::Report mixed = checked(board, "(rule mixed (constraint length (min 1mm) (max 50ps)))", &profiled);
    CHECK(mixed.violations.empty());
    CHECK(warned(mixed, "both lengths and times"));
}

TEST_CASE("design rules: too many vias on a net, or too few") {
    const qicad::Board board = parsed(via(0, 0, "V", 1) + via(5, 0, "V", 2) + via(10, 0, "V", 3) + track(0, 0, 10, 0, "V", 4), {"V"});
    const drc::Violation many = only(checked(board, "(rule vias (constraint via_count (max 2)))"));
    CHECK(many.check == Check::TooManyVias);
    CHECK(many.measurement->measured == 3.0);
    CHECK(many.measurement->required == 2.0);
    CHECK(many.measurement->unit == drc::Unit::Count);
    CHECK(many.measurement->maximum);
    const drc::Violation few = only(checked(board, "(rule vias (constraint via_count (min 4)))"));
    CHECK(!few.measurement->maximum);
    CHECK(checked(board, "(rule vias (constraint via_count (min 3) (max 3)))").violations.empty());
    // Without heights, vias are not counted.
    CHECK(checked(board, "(rule vias (constraint via_count (max 2)))", &flat).violations.empty());
}

TEST_CASE("design rules: skew is how far a net is from the longest a rule selects with it") {
    const qicad::Board board = parsed(track(0, 0, 10, 0, "S1", 1) + track(0, 5, 9, 5, "S2", 2) + track(0, 10, 7, 10, "S3", 3), {"S1", "S2", "S3"});
    const drc::Violation violation = only(checked(board, "(rule matched (constraint skew (max 2mm)))"));
    CHECK(violation.check == Check::SkewOutOfRange);
    CHECK(near(violation.measurement->measured, 3.0));
    CHECK(markerItems(violation) == std::vector{uuid(3)});
    // Each rule's nets apart.
    CHECK(checked(board, "(rule matched (constraint skew (max 2mm)) (condition \"A.NetName != 'S1'\"))").violations.empty());
    // The longest is not held to a minimum.
    CHECK(checked(board, "(rule matched (constraint skew (min 0.5mm)))").violations.empty());
}

TEST_CASE("design rules: skew within differential pairs takes each pair apart") {
    const qicad::Board board =
        parsed(track(0, 0, 10, 0, "/E+", 1) + track(0, 5, 9.5, 5, "/E-", 2) + track(0, 10, 7, 10, "/F+", 3) + track(0, 15, 7, 15, "/F-", 4) +
                   track(0, 20, 1, 20, "S", 5),
               {"/E+", "/E-", "/F+", "/F-", "S"});
    const drc::Violation violation = only(checked(board, "(rule pairs (constraint skew (max 0.2mm) (within_diff_pairs)))"));
    CHECK(near(violation.measurement->measured, 0.5));
    CHECK(markerItems(violation) == std::vector{uuid(2)});
    // inDiffPair() selects by the pair's base name.
    CHECK(checked(board, "(rule pairs (constraint skew (max 0.2mm)) (condition \"A.inDiffPair('/F')\"))").violations.empty());
    CHECK(checked(board, "(rule pairs (constraint skew (max 0.2mm)) (condition \"A.inDiffPair('/E')\"))").violations.size() == 1);
}

TEST_CASE("design rules: which nets are a differential pair") {
    // Digits and underscores after the polarity are kept, and the base is what comes before it.
    const qicad::Board board = parsed(track(0, 0, 10, 0, "DATA_P1", 1) + track(0, 5, 9.5, 5, "DATA_N1", 2) + track(0, 10, 7, 10, "DATA_P2", 3),
                                      {"DATA_P1", "DATA_N1", "DATA_P2"});
    const drc::Violation violation = only(checked(board, "(rule pairs (constraint skew (max 0.2mm)) (condition \"A.inDiffPair('DATA_')\"))"));
    CHECK(near(violation.measurement->measured, 0.5));
}

TEST_CASE("design rules: the gap where a differential pair runs together") {
    // Centre lines 0.3 mm apart, each 0.1 mm wide: a gap of 0.2 mm.
    const std::string pair = track(0, 0, 10, 0, "/D+", 2) + track(0, 0.3, 10, 0.3, "/D-", 1);
    const qicad::Board board = parsed(pair, {"/D+", "/D-"});
    const drc::Violation narrow = only(checked(board, "(rule gap (constraint diff_pair_gap (min 0.25mm)) (condition \"A.inDiffPair('/D')\"))"));
    CHECK(narrow.check == Check::DifferentialPairGapOutOfRange);
    CHECK(near(narrow.measurement->measured, 0.2));
    CHECK(!narrow.measurement->maximum);
    // The positive net's, then the negative's, whatever their UUIDs, at the middle of the positive one.
    CHECK(markerItems(narrow) == (std::vector{uuid(2), uuid(1)}));
    CHECK(narrow.marker->xNanometres == 5000000);
    CHECK(narrow.marker->yNanometres == 0);
    CHECK(narrow.locations.front().layer == std::optional<std::string>("F.Cu"));

    const drc::Violation wide = only(checked(board, "(rule gap (constraint diff_pair_gap (min 0.1mm) (max 0.15mm)) (condition \"AB.isCoupledDiffPair()\"))"));
    CHECK(wide.measurement->maximum);
    CHECK(near(wide.measurement->measured, 0.2));
    // There is no limit to how far apart they can be and still run together.
    CHECK(only(checked(board, "(rule gap (constraint diff_pair_gap (max 0.05mm)))")).measurement->maximum);
    // The clearance the two keep is the least gap, with no rule.
    const qicad::Project cleared = project(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.25}]}})");
    const drc::Violation clear = only(checked(board, "", &cleared));
    CHECK(clear.measurement->required == 0.25);
    CHECK(clear.measurement->source.kind == drc::RequirementSource::Kind::NetClass);
    // Two nets that are no pair have no gap to keep.
    const qicad::Board unpaired = parsed(track(0, 0, 10, 0, "/D+", 2) + track(0, 0.3, 10, 0.3, "/X", 1), {"/D+", "/X"});
    CHECK(checked(unpaired, "(rule gap (constraint diff_pair_gap (min 0.25mm)))").violations.empty());
}

TEST_CASE("design rules: copper between two tracks of a pair parts them") {
    const std::string pair = track(0, 0, 10, 0, "/D+", 2) + track(0, 2, 10, 2, "/D-", 1);
    CHECK(checked(parsed(pair, {"/D+", "/D-", "GND"}), "(rule gap (constraint diff_pair_gap (max 1mm)))").violations.size() == 1);
    // Across the line joining where they come nearest.
    const qicad::Board between = parsed(pair + track(-1, 1, 11, 1, "GND", 3), {"/D+", "/D-", "GND"});
    CHECK(checked(between, "(rule gap (constraint diff_pair_gap (max 1mm)))").violations.empty());
    // But not route of either net running on from them.
    const qicad::Board onward = parsed(pair + track(10, 0, 12, -1, "/D+", 4), {"/D+", "/D-"});
    CHECK(checked(onward, "(rule gap (constraint diff_pair_gap (max 1mm)))").violations.size() == 1);
}

TEST_CASE("design rules: only parallel tracks of a pair run together") {
    const std::string rule = "(rule gap (constraint diff_pair_gap (min 0.25mm)))";
    const auto gaps = [&](const std::string& tracks) {
        return ofCheck(checked(parsed(tracks, {"/D+", "/D-"}), rule), Check::DifferentialPairGapOutOfRange).size();
    };
    // Parallel, 0.2 mm apart.
    CHECK(gaps(track(0, 0, 10, 0, "/D+", 2) + track(0, 0.3, 10, 0.3, "/D-", 1)) == 1);
    // Turned a little, the lines they lie on meet: no span, close as they are.
    CHECK(gaps(track(0, 0, 10, 0, "/D+", 2) + track(0, 0.3, 10, 0.31, "/D-", 1)) == 0);
    // 45 degrees, rounded to the board's grid a nanometre apart in direction over 1.2 mm: parallel.
    CHECK(gaps(track(0, 0, 1.2341, 1.234099, "/D+", 2) + track(0, 0.4243, 1.6806, 2.1049, "/D-", 1)) == 1);
    // Ten nanometres apart over a millimetre: not.
    CHECK(gaps(track(0, 0, 1, 1, "/D+", 2) + track(0, 0.4243, 1, 1.42431, "/D-", 1)) == 0);
    // On one line, they are not beside each other either.
    CHECK(gaps(track(0, 0, 4, 0, "/D+", 2) + track(5, 0, 10, 0, "/D-", 1)) == 0);
    // However little they overlap across, on the board's grid.
    CHECK(gaps(track(0, 0, 1, 0, "/D+", 2) + track(0.999999, 0.3, 3, 0.3, "/D-", 1)) == 1);
    CHECK(gaps(track(0, 0, 1, 0, "/D+", 2) + track(1, 0.3, 3, 0.3, "/D-", 1)) == 0);
}

TEST_CASE("design rules: what comes between a pair's tracks, as the specification has it") {
    // Centre lines 1 mm apart across x from 0 to 10, a gap of 0.9 mm; tested across the middle, x = 5.
    const std::string pair = track(0, 0, 10, 0, "/D+", 2) + track(0, 1, 10, 1, "/D-", 1);
    const std::string rule = "(rule gap (constraint diff_pair_gap (max 0.5mm)))";
    const auto gaps = [&](const std::string& more, const std::string& layers = twoLayers) {
        return ofCheck(checked(parsed(pair + more, {"/D+", "/D-", "GND"}, layers), rule), Check::DifferentialPairGapOutOfRange).size();
    };
    CHECK(gaps("") == 1);
    // A via of any net between them parts them.
    CHECK(gaps(via(5, 0.5, "GND", 3)) == 0);
    // Route covering an end of either clipped member does not, whatever its net.
    CHECK(gaps(track(10, 0, 5, 0.5, "GND", 3)) == 1);
    CHECK(gaps(track(9.5, 0.3, 5, 0.5, "GND", 3)) == 0);
    // Touching the line is enough: copper reaching x = 5 exactly, and a little short of it.
    CHECK(gaps(track(6, 0.5, 5.05, 0.5, "GND", 3)) == 0);
    CHECK(gaps(track(6, 0.5, 5.2, 0.5, "GND", 3)) == 1);
    // A zone's fill is not looked at.
    const std::string band = "(pts (xy 0 0.4) (xy 10 0.4) (xy 10 0.6) (xy 0 0.6))";
    CHECK(gaps("(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + uuid(3) + "\") (polygon " + band + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + band + "))\n") == 1);
}

TEST_CASE("design rules: a pad a pair's track exits does not part them, one holding all of it does") {
    // The positive track from x 0 to 5, the negative from 0 to 10, 1 mm apart; tested across x = 2.5.
    const std::string pair = track(0, 0, 5, 0, "/D+", 2) + track(0, 1, 10, 1, "/D-", 1);
    const std::string rule = "(rule gap (constraint diff_pair_gap (max 0.5mm)))";
    const auto gaps = [&](const std::string& more) {
        return ofCheck(checked(parsed(pair + more, {"/D+", "/D-", "GND"}), rule), Check::DifferentialPairGapOutOfRange).size();
    };
    CHECK(gaps("") == 1);
    // A GND pad `width` by 0.6 mm at (x, 0.3).
    const auto pad = [](double x, double width) {
        return "(footprint \"L:P\" (layer \"F.Cu\") (at " + std::to_string(x) + " 0.3) (uuid \"" + uuid(1003) +
               "\") (property \"Reference\" \"P3\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n"
               "  (pad \"1\" smd rect (at 0 0) (size " + std::to_string(width) + " 0.6) (layers \"F.Cu\") (net \"GND\") (uuid \"" + uuid(3) + "\")))\n";
    };
    // From x 2.4 to 7.6 it holds the positive track's end at x = 5 but not its start: the track exits it.
    CHECK(gaps(pad(5, 5.2)) == 1);
    // From x -0.5 to 5.5 it holds both its ends.
    CHECK(gaps(pad(2.5, 6)) == 0);
}

TEST_CASE("design rules: what comes between a pair's arcs is not route of the pair") {
    // Half circles of radii 5 and 6, 0.9 mm apart; tested between their middles, (0, 5) and (0, 6).
    const std::string arcs = arc(5, 0, 0, 5, -5, 0, "/D+", 1) + arc(6, 0, 0, 6, -6, 0, "/D-", 2);
    const std::string rule = "(rule gap (constraint diff_pair_gap (max 0.5mm)))";
    const auto gaps = [&](const std::string& more) {
        return ofCheck(checked(parsed(arcs + more, {"/D+", "/D-", "GND"}), rule), Check::DifferentialPairGapOutOfRange).size();
    };
    CHECK(gaps("") == 1);
    CHECK(gaps(track(-0.5, 5.5, 0.5, 5.5, "/D+", 3)) == 1);
    CHECK(gaps(track(-0.5, 5.5, 0.5, 5.5, "GND", 3)) == 0);
}

TEST_CASE("design rules: two parallel tracks of a pair too close are kept end to end") {
    // The negative track from x 2 to 8 beside the positive one from 0 to 10: 0.2 mm apart from 2 to 8.
    const qicad::Board board = parsed(track(0, 0, 10, 0, "/D+", 2) + track(2, 0.3, 8, 0.3, "/D-", 1), {"/D+", "/D-"});
    const drc::Violation narrow = only(checked(board, "(rule gap (constraint diff_pair_gap (min 0.25mm)))"));
    const auto* stretches = std::get_if<drc::ClearanceStretches>(&narrow.detail);
    REQUIRE(stretches != nullptr);
    for (std::size_t side = 0; side < 2; ++side) {
        REQUIRE(stretches->stretches[side].size() == 1);
        const drc::TrackStretch& stretch = stretches->stretches[side][0];
        CHECK(near(std::min(stretch.start().x(), stretch.end().x()), 2.0));
        CHECK(near(std::max(stretch.start().x(), stretch.end().x()), 8.0));
        CHECK(near(stretches->clearanceAt(side, 1.0), 0.2));
    }
    // Put at its middle, where its marker stays at the positive track's.
    CHECK(near(narrow.locations[0].point.x(), 5.0));
    CHECK(near(narrow.locations[0].point.y(), 0.0));
    CHECK(near(narrow.locations[1].point.x(), 5.0));
    CHECK(near(narrow.locations[1].point.y(), 0.3));
    CHECK(narrow.marker->xNanometres == 5000000);
}

TEST_CASE("design rules: arcs of a pair are measured as arcs") {
    // Half circles about one centre, of radii 5 and 5.3, each 0.1 mm wide: a gap of 0.2 mm all round.
    const std::string arcs = arc(5, 0, 0, 5, -5, 0, "/D+", 1) + arc(5.3, 0, 0, 5.3, -5.3, 0, "/D-", 2);
    const qicad::Board board = parsed(arcs, {"/D+", "/D-"});
    const drc::Violation narrow = only(checked(board, "(rule gap (constraint diff_pair_gap (min 0.25mm)))"));
    CHECK(near(narrow.measurement->measured, 0.2));
    // Where each leaves the other: the positive net straight on 3 mm, the negative off the other way at 45
    // degrees, facing nothing.  What runs together is measured along the negative net's arc, and taken from
    // the longer net's tracks.
    const qicad::Board fanned = parsed(arcs + track(5, 0, 5, -3, "/D+", 3) + track(5.3, 0, 8.3, 3, "/D-", 4), {"/D+", "/D-"});
    const double apart = 3.0 * std::numbers::sqrt2;
    const drc::Violation violation = only(checked(fanned, "(rule apart (constraint diff_pair_uncoupled (max 4mm)))"));
    CHECK(violation.check == Check::DifferentialPairUncoupledLengthTooLong);
    CHECK(near(violation.measurement->measured, apart));
    CHECK(violation.measurement->maximum);
    CHECK(markerItems(violation) == (std::vector{uuid(1), uuid(2), uuid(3), uuid(4)}));
    CHECK(checked(fanned, "(rule apart (constraint diff_pair_uncoupled (max 4.25mm)))").violations.empty());
}

TEST_CASE("design rules: arcs of a pair are measured where both run, not along the other's circle") {
    // Two arcs of a pair from a board, their centres 0.11 mm apart, of radii 0.50 and 0.83.  The nearest
    // point of the negative arc's circle to the positive arc's end lies beyond the negative arc's common
    // sweep; where both run, they come no nearer than 0.1617 mm between their 0.1636 mm widths.
    const std::string arcs = arc(66.344694, 32.636506, 66.38266, 32.445638, 66.490778, 32.283828, "/D+", 1, 0.1636) +
                             arc(65.944694, 32.724558, 66.007963, 32.406483, 66.188138, 32.136832, "/D-", 2, 0.1636);
    const drc::Violation narrow = only(checked(parsed(arcs, {"/D+", "/D-"}), "(rule gap (constraint diff_pair_gap (min 0.2032mm)))"));
    CHECK(std::abs(narrow.measurement->measured - 0.1617) < 0.0001);
}

TEST_CASE("design rules: an uncoupled length that passes hides the pair's gaps") {
    const std::string pair = track(0, 0, 10, 0, "/D+", 2) + track(0, 0.3, 10, 0.3, "/D-", 1);
    const qicad::Board board = parsed(pair, {"/D+", "/D-"});
    // A gap outside its bounds runs apart, so all 10 mm are uncoupled.
    const std::string gap = "(rule gap (constraint diff_pair_gap (min 0.25mm)))\n";
    CHECK(checked(board, gap + "(rule apart (constraint diff_pair_uncoupled (max 11mm)))").violations.empty());
    const drc::Report failing = checked(board, gap + "(rule apart (constraint diff_pair_uncoupled (max 9mm)))");
    CHECK(ofCheck(failing, Check::DifferentialPairUncoupledLengthTooLong).size() == 1);
    CHECK(ofCheck(failing, Check::DifferentialPairGapOutOfRange).size() == 1);
    CHECK(near(ofCheck(failing, Check::DifferentialPairUncoupledLengthTooLong).front().measurement->measured, 10.0));
}

TEST_CASE("design rules: what of routes is not checked") {
    const qicad::Board board = parsed(routeA, {"A"});
    const qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::NetChainTuningProfiles, qicad::Severity::Error}, {Check::Creepage, qicad::Severity::Error}, {Check::LengthOutOfRange, qicad::Severity::Error}};
    auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    CHECK(report->skipped.size() == 2);
    for (const auto& skipped : report->skipped) {
        CHECK(skipped.reason == drc::Unavailability::NeedsGeneratedData);
    }
}

namespace {

    /// A chain C of nets N1 and N2: J1's pad at (0, 0) runs on N1 to R1, whose pads at (15, 0) and (17, 0)
    /// bridge it to N2, which runs on to J2's pad at (32, 0).  From the middle of N1's track a stub runs 3 mm
    /// off it.  Each pad is 1 mm square, so 0.5 mm of each track's end is in a land.
    std::string chain(bool terminals = true, double n2Start = 17) {
        const auto pads = [](double x, const std::string& reference, const std::vector<std::pair<double, std::pair<std::string, int>>>& at) {
            std::string out = "(footprint \"L:P\" (layer \"F.Cu\") (at " + number(x) + " 0) (uuid \"" + uuid(900 + at.front().second.second) +
                              "\") (property \"Reference\" \"" + reference + "\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n";
            for (std::size_t k = 0; k < at.size(); ++k) {
                out += "  (pad \"" + std::to_string(k + 1) + "\" smd rect (at " + number(at[k].first) + " 0) (size 1 1) (layers \"F.Cu\") (net \"" +
                       at[k].second.first + "\") (uuid \"" + uuid(at[k].second.second) + "\"))\n";
            }
            return out + ")\n";
        };
        return pads(0, "J1", {{0, {"N1", 50}}}) + pads(16, "R1", {{-1, {"N1", 51}}, {1, {"N2", 52}}}) + pads(32, "J2", {{0, {"N2", 53}}}) +
               track(0, 0, 15, 0, "N1", 1) + track(7, 0, 7, 3, "N1", 2) + track(n2Start, 0, 32, 0, "N2", 3) +
               "(net_chains (net_chain (name \"C\") (members (net \"N1\") (net \"N2\"))" +
               (terminals ? " (terminal_pad \"" + uuid(50) + "\") (terminal_pad \"" + uuid(53) + "\")" : std::string()) + "))\n";
    }

}  // namespace

TEST_CASE("design rules: a net chain's trunk runs from terminal to terminal, through its bridges") {
    const qicad::Board board = parsed(chain(), {"N1", "N2"});
    // 14 mm of each net's track outside the lands, and 2 mm across R1.  The rule selects only the tracks,
    // which its result names, but the trunk runs through the chain's pads all the same.
    const drc::Violation violation =
        only(checked(board, "(rule chain (constraint net_chain_length (max 25mm)) (condition \"A.inNetChain('C') && A.Type == 'Track'\"))"));
    CHECK(violation.check == Check::LengthOutOfRange);
    CHECK(near(violation.measurement->measured, 30.0));
    CHECK(markerItems(violation) == (std::vector{uuid(1), uuid(2), uuid(3)}));
    CHECK(checked(board, "(rule chain (constraint net_chain_length (max 30mm)) (condition \"A.hasNetChain()\"))").violations.empty());
    // A route ends joins a pad only at its centre: N2's track starting off R1's pad's centre, though in its
    // land, leaves the terminals apart, so the chain is measured as a whole.
    const qicad::Board apart = parsed(chain(true, 17.2), {"N1", "N2"});
    const drc::Report whole = checked(apart, "(rule chain (constraint net_chain_length (max 25mm)) (condition \"A.inNetChain('C')\"))");
    CHECK(warned(whole, "measured as a whole"));
    CHECK(near(only(whole).measurement->measured, 17.0 + 14.0 + 2.0));
}

TEST_CASE("design rules: a net chain's class") {
    const qicad::Project classes = project(R"({"net_settings": {"classes": [{"name": "Default"}], "net_chain_classes": {"C": "Fast"}}})");
    const qicad::Board board = parsed(chain(), {"N1", "N2"});
    CHECK(checked(board, "(rule chain (constraint net_chain_length (max 25mm)) (condition \"A.inNetChainClass('F*')\"))", &classes).violations.size() == 1);
    CHECK(checked(board, "(rule chain (constraint net_chain_length (max 25mm)) (condition \"A.inNetChainClass('Slow')\"))", &classes).violations.empty());
}

TEST_CASE("design rules: a via's rules are those of its declared start layer") {
    const std::string vias = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"V\") (uuid \"" + uuid(1) +
                             "\"))\n(via (at 5 0) (size 0.6) (drill 0.3) (layers \"B.Cu\" \"F.Cu\") (net \"V\") (uuid \"" + uuid(2) + "\"))\n";
    const qicad::Board board = parsed(vias, {"V"});
    const drc::Violation violation = only(checked(board, "(rule back (layer \"B.Cu\") (constraint via_count (max 0)))"));
    CHECK(violation.measurement->measured == 1.0);
    CHECK(markerItems(violation) == std::vector{uuid(2)});
}

TEST_CASE("design rules: a net chain's stubs branch off its trunk") {
    const qicad::Board board = parsed(chain(), {"N1", "N2"});
    qicad::Environment environment;
    const qicad::CustomRules rules = rulesOf("(rule stubs (constraint stub_length (max 2mm)) (condition \"A.hasNetChain()\"))");
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::NetChainStubLength, qicad::Severity::Error}};
    const auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    const drc::Violation violation = only(*report);
    CHECK(violation.check == Check::NetChainStubLength);
    CHECK(near(violation.measurement->measured, 3.0));
    CHECK(markerItems(violation) == std::vector{uuid(2)});
    // At the branch point, on its layer.
    CHECK(violation.marker->xNanometres == 7000000);
    CHECK(violation.marker->yNanometres == 0);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));

    // A stub ending in a pad takes in its land and its die length, but is named by its route alone.
    const qicad::Board ended = parsed(chain() + padAt(7, 3, "N1", 60, "(die_length 1)"), {"N1", "N2"});
    drc::RuleSet again = ended.designRules(environment, &rules);
    again.checks = {{Check::NetChainStubLength, qicad::Severity::Error}};
    const auto withPad = ended.checkDesignRulesAndWait(std::move(again), environment);
    REQUIRE_OK(withPad);
    const drc::Violation padded = only(*withPad);
    CHECK(near(padded.measurement->measured, 2.5 + 1.0));
    CHECK(markerItems(padded) == std::vector{uuid(2)});
}

TEST_CASE("design rules: a net chain with no trunk to follow is measured as a whole") {
    const qicad::Board board = parsed(chain(false), {"N1", "N2"});
    // Each net, 17 mm and 14 mm, and the bridge.
    const drc::Report report = checked(board, "(rule chain (constraint net_chain_length (max 25mm)) (condition \"A.inNetChain('C')\"))");
    CHECK(near(only(report).measurement->measured, 33.0));
    CHECK(warned(report, "measured as a whole"));
    // Each member net with no terminal a stub.
    qicad::Environment environment;
    const qicad::CustomRules rules = rulesOf("(rule stubs (constraint stub_length (max 2mm)) (condition \"A.hasNetChain()\"))");
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::NetChainStubLength, qicad::Severity::Error}};
    const auto stubs = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(stubs);
    CHECK(stubs->violations.size() == 2);
}

TEST_CASE("design rules: where a net chain runs off its return path") {
    // A GND zone on B.Cu under all but the end of N2, unfilled, so its outline stands for it.
    const std::string zone = "(zone (net \"GND\") (layer \"B.Cu\") (uuid \"" + uuid(80) + "\") (polygon (pts (xy -5 -5) (xy 20 -5) (xy 20 5) (xy -5 5))))\n";
    const qicad::Board board = parsed(chain() + zone, {"N1", "N2", "GND"});
    qicad::Environment environment;
    const qicad::CustomRules rules = rulesOf("(rule ground (constraint return_path (layer \"B.Cu\") (net \"GND\")) (condition \"A.inNetChain('C')\"))");
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::NetChainReturnPath, qicad::Severity::Error}};
    const auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    const drc::Violation violation = only(*report);
    CHECK(violation.check == Check::NetChainReturnPath);
    CHECK(markerItems(violation) == std::vector{uuid(3)});
    // At the middle of the box round what is uncovered: from the zone's edge to the track's rounded end.
    CHECK(violation.marker->xNanometres == 26025000);
    CHECK(violation.marker->yNanometres == 0);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));
    // A zone of another net is no return path: each net's copper is uncovered, apart, N1's two tracks one
    // place.
    const qicad::CustomRules other = rulesOf("(rule ground (constraint return_path (layer \"B.Cu\") (net \"VCC\")) (condition \"A.inNetChain('C')\"))");
    drc::RuleSet otherSet = board.designRules(environment, &other);
    otherSet.checks = {{Check::NetChainReturnPath, qicad::Severity::Error}};
    const auto whole = board.checkDesignRulesAndWait(std::move(otherSet), environment);
    REQUIRE_OK(whole);
    CHECK(whole->violations.size() == 2);
    CHECK(std::ranges::any_of(whole->violations, [](const drc::Violation& v) { return markerItems(v) == std::vector{uuid(1), uuid(2)}; }));
}

TEST_CASE("design rules: a net class naming a tuning profile the project has not got") {
    const qicad::Project project_ = project(R"({"net_settings": {"classes": [{"name": "Default", "tuning_profile": "fast"}, {"name": "HS", "tuning_profile": "faster"}]},
        "tuning_profiles": {"tuning_profiles_impedance_geometric": [{"profile_name": "fast"}]}})");
    const qicad::Board board = parsed(routeA, {"A"});
    qicad::Environment environment;
    environment.project = &project_;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::MissingTuningProfile, drc::defaultSeverity(Check::MissingTuningProfile)}};
    const auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    const drc::Violation violation = only(*report);
    CHECK(violation.severity == qicad::Severity::Warning);
    CHECK(violation.items.empty());
    CHECK(violation.locations.empty());
    CHECK(!violation.marker.has_value());
    CHECK((violation.detail == drc::Detail{drc::MissingProfile{"HS", "faster"}}));
    CHECK(!drc::describe(violation, board).empty());
}
