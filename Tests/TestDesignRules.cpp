/// @file
/// Checking a board's design rules: the rule set, how a check is asked for and what
/// it reports, and comparing copper.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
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

    const std::string header =
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\") (net 3 \"SIG\")\n";

    /// An outline nothing here comes near, last so as to leave items where they are: a board
    /// with none reports that.
    const std::string farOutline = "(gr_rect (start -1000 -1000) (end 1000 1000) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n";

    const char* const lowUuid = "00000000-0000-0000-0000-00000000000a";
    const char* const highUuid = "00000000-0000-0000-0000-00000000000b";

    /// The checks that run: copper's three, the fourteen of holes, pads' two, the edge's four,
    /// physical clearance, the nine of one item at a time, connectivity's four, the courtyards'
    /// five, the silkscreen's three, the six of footprints, text and layers, the mask's one, the
    /// eight of routes, chains and tuning profiles, and copper slivers.
    constexpr std::size_t checksImplemented = 61;

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(header + body + farOutline + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    qicad::Project project(const std::string& text = R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})") {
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

    /// A horizontal track, 0.2 mm wide, from (x0, y) to (x1, y).
    std::string track(double x0, double y, double x1, const std::string& net, const std::string& uuid = "", const std::string& layer = "F.Cu") {
        return "(segment (start " + std::to_string(x0) + " " + std::to_string(y) + ") (end " + std::to_string(x1) + " " + std::to_string(y) +
               ") (width 0.2) (layer \"" + layer + "\") (net \"" + net + "\")" + (uuid.empty() ? "" : " (uuid \"" + uuid + "\")") + ")\n";
    }

    /// A vertical track, 0.2 mm wide, from (x, y0) to (x, y1).
    std::string upright(double x, double y0, double y1, const std::string& net, const std::string& uuid = "") {
        return "(segment (start " + std::to_string(x) + " " + std::to_string(y0) + ") (end " + std::to_string(x) + " " + std::to_string(y1) +
               ") (width 0.2) (layer \"F.Cu\") (net \"" + net + "\")" + (uuid.empty() ? "" : " (uuid \"" + uuid + "\")") + ")\n";
    }

    std::string via(double x, double y, const std::string& net, const std::string& uuid = "") {
        return "(via (at " + std::to_string(x) + " " + std::to_string(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"" + net + "\")" +
               (uuid.empty() ? "" : " (uuid \"" + uuid + "\")") + ")\n";
    }

    /// A footprint with one 1 mm square SMD pad at (x, y), on `net` if it has one.
    std::string padFootprint(double x, double y, const std::string& net, const std::string& number = "1") {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at " + std::to_string(x) + " " + std::to_string(y) +
               ")\n"
               "  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
               "  (pad \"" +
               number + "\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\")" + (net.empty() ? "" : " (net \"" + net + "\")") + "))\n";
    }

    /// A 20 mm square zone, filled solid as a file holds it, without connecting anything.
    std::string filledZone(const std::string& net, const std::string& uuid = "") {
        const std::string corners = "(pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))";
        return "(zone (net \"" + net + "\") (layer \"F.Cu\")" + (uuid.empty() ? "" : " (uuid \"" + uuid + "\")") + " (connect_pads (clearance 0.1)) (polygon " +
               corners +
               ")"
               " (fill yes) (filled_polygon (layer \"F.Cu\") " +
               corners + "))\n";
    }

    /// Only the given checks, at error.
    drc::RuleSet checking(const qicad::Board& board, const qicad::Environment& environment, const std::vector<Check>& checks,
                          const qicad::CustomRules* rules = nullptr) {
        drc::RuleSet out = board.designRules(environment, rules);
        out.checks.clear();
        for (const Check check : checks) {
            out.checks.emplace(check, qicad::Severity::Error);
        }
        return out;
    }

    /// Whether `violation` is of how these boards' footprints are drawn: none has a courtyard.
    bool ofFootprintDrawing(const drc::Violation& violation) {
        return violation.check == Check::MissingCourtyard;
    }

    /// Whether `violation` is of how copper connects, which every lone track of these boards
    /// breaks, or of how their footprints are drawn: what tests of other things leave out.
    bool incidental(const drc::Violation& violation) {
        return violation.check == Check::UnconnectedItems || violation.check == Check::TrackDangling || violation.check == Check::IsolatedCopper ||
               violation.check == Check::StarvedThermal || ofFootprintDrawing(violation);
    }

    /// `report` but for what is incidental to these boards.
    drc::Report incidentalAside(const drc::Report& report) {
        drc::Report out = report;
        out.violations.clear();
        for (const auto& violation : report.violations) {
            if (!incidental(violation)) {
                out.violations.insert(violation);
            }
        }
        return out;
    }

    /// What a request reports, once it has.
    drc::Report checked(const qicad::Board& board, drc::RuleSet rules, const qicad::Environment& environment) {
        std::promise<qicad::Result<drc::Report>> promise;
        auto arrived = promise.get_future();
        board.checkDesignRules(std::move(rules), environment, [&](qicad::Result<drc::Report> report) { promise.set_value(std::move(report)); });
        qicad::Result<drc::Report> report = arrived.get();
        REQUIRE_OK(report);
        return std::move(*report);
    }

    /// The copper checks under `environment`.
    drc::Report copper(const qicad::Board& board, const qicad::Environment& environment, const qicad::CustomRules* rules = nullptr) {
        return checked(board, checking(board, environment, {Check::Clearance, Check::ShortingItems, Check::TracksCrossing}, rules), environment);
    }

    /// The copper checks, with the usual 0.2 mm net classes.
    drc::Report copper(const qicad::Board& board) {
        const qicad::Project p = project();
        qicad::Environment environment;
        environment.project = &p;
        return copper(board, environment);
    }

    std::vector<Check> checksIn(const drc::Report& report) {
        std::vector<Check> out;
        for (const auto& violation : report.violations) {
            out.push_back(violation.check);
        }
        return out;
    }

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-6;
    }

}  // namespace

TEST_CASE("design rules: the checks' tables") {
    CHECK(drc::to_string(Check::Clearance) == "clearance");
    CHECK(drc::check("clearance") == Check::Clearance);
    CHECK(drc::check("hole_near_hole") == Check::HoleToHole);
    CHECK(!drc::check("zones_intersect"));
    CHECK(drc::check("solder_mask_sliver") == Check::SolderMaskBridge);
    CHECK(drc::check("tuning_profile_implicit_rules") == Check::TuningProfileTrackGeometries);
    CHECK(!drc::check("no such check"));
    for (const Check check : drc::allChecks()) {
        CHECK(drc::check(drc::to_string(check)) == check);
    }
    CHECK(drc::defaultSeverity(Check::ShortingItems) == qicad::Severity::Error);
    CHECK(drc::defaultSeverity(Check::CopperOutsideBoard) == qicad::Severity::Warning);
    CHECK(drc::defaultSeverity(Check::MissingCourtyard) == qicad::Severity::Ignore);
    CHECK(drc::constraintTypes(Check::Clearance).size() == 1);
    CHECK(drc::constraintTypes(Check::Clearance)[0] == qicad::customRules::ConstraintType::Clearance);
    CHECK(drc::constraintTypes(Check::ShortingItems).empty());

    CHECK(drc::markerType(Check::Clearance) == drc::MarkerType::Clearance);
    CHECK(drc::markerType(Check::PhysicalClearance) == drc::MarkerType::Clearance);
    CHECK(!drc::markerType(Check::ViaStitchOverlap));
    CHECK(drc::markerType(Check::TuningProfileTrackGeometries) == drc::MarkerType::TuningProfileImplicitRules);
    CHECK(drc::defaultSeverity(Check::SilkscreenOverCopper) == qicad::Severity::Warning);
    CHECK(drc::markerType(Check::SolderMaskBridge) == drc::MarkerType::SolderMaskBridge);
    CHECK(drc::to_string(drc::MarkerType::ThroughHolePadWithNoHole) == "DRCET_PAD_TH_WITH_NO_HOLE");
    CHECK(drc::markerType("DRCET_ZONES_INTERSECT") == drc::MarkerType::ZonesIntersect);
    CHECK(drc::markerType("DRCET_COPPER_OUTSIDE_BOARD") == drc::MarkerType::CopperOutsideBoard);
    CHECK(!drc::markerType("DRCET_NO_SUCH"));
    CHECK(drc::markerCompatibility(Check::Clearance) == drc::MarkerCompatibility::StableItems);
    CHECK(drc::markerCompatibility(Check::ShortingItems) == drc::MarkerCompatibility::Unstable);
}

TEST_CASE("design rules: the rule set the files specify") {
    const qicad::Board board;
    const qicad::Project p = project(R"({
        "board": {"design_settings": {
            "rule_severities": {"clearance": "warning", "hole_near_hole": "error", "hole_to_hole": "ignore", "no_such_check": "ignore",
                                "physical_clearance": "ignore", "solder_mask_bridge": "ignore", "solder_mask_sliver": "warning"},
            "drc_exclusions": [{"marker": {"error_type": "DRCET_CLEARANCE", "items": [{"value": "x"}]}}, "legacy string"],
            "rules": {"min_clearance": 0.1},
            "defaults": {"zones": {"min_clearance": 0.3}}}},
        "net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules rules = rulesOf("(rule \"r\" (constraint clearance (min 1mm)))");
    const drc::RuleSet set = board.designRules(environment, &rules);

    CHECK(set.checks.at(Check::Clearance) == qicad::Severity::Warning);
    CHECK(set.checks.at(Check::HoleToHole) == qicad::Severity::Ignore);          // over its alias
    CHECK(set.checks.at(Check::SolderMaskBridge) == qicad::Severity::Ignore);    // likewise
    CHECK(set.checks.at(Check::PhysicalClearance) == qicad::Severity::Warning);  // clearance's, not its own
    CHECK(set.checks.at(Check::PhysicalHoleClearance) == qicad::Severity::Error);
    CHECK(set.clearanceEpsilon == 0.0005);
    CHECK(set.checks.at(Check::ShortingItems) == qicad::Severity::Error);
    CHECK(set.checks.size() == drc::allChecks().size());
    CHECK(set.customRules.has_value());
    CHECK(set.fallbacks.netSettings.classes.size() == 1);
    CHECK(set.fallbacks.projectLimits.minLimits.at("min_clearance") == 0.1);
    CHECK(set.fallbacks.zoneClearance == 0.3);
    REQUIRE(set.exclusions.size() == 1);
    CHECK(set.exclusions[0].marker.type == drc::MarkerType::Clearance);
    REQUIRE(set.warnings.size() == 1);
    CHECK(set.warnings[0].message.find("legacy string") != std::string::npos);

    const drc::RuleSet bare = board.designRules(qicad::Environment{}, nullptr);
    CHECK(bare.checks.at(Check::Clearance) == qicad::Severity::Error);
    CHECK(!bare.customRules.has_value());
    CHECK(bare.warnings.empty());
}

TEST_CASE("design rules: a clearance violation says all it knows") {
    const qicad::Board board = parsed(track(0, 0, 10, "GND", highUuid) + track(0, 0.3, 10, "VCC", lowUuid));
    const drc::Report report = copper(board);
    REQUIRE(report.violations.size() == 1);
    const drc::Violation& violation = *report.violations.begin();
    CHECK(violation.check == Check::Clearance);
    CHECK(violation.severity == qicad::Severity::Error);
    CHECK(report.measured == drc::MeasuredFills::Latest);

    // The items in their marker's order: the lower UUID first, here the later item.
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].reference == (ItemReference{1, std::nullopt}));
    CHECK(violation.items[0].uuid == qicad::Uuid(lowUuid));
    CHECK(violation.items[1].reference == (ItemReference{0, std::nullopt}));
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[0].part));

    // The nearest points, on each item: parallel tracks are equally near
    // everywhere, so the lexicographically least pair is taken.
    REQUIRE(violation.locations.size() == 2);
    CHECK(violation.locations[0].item == std::size_t{0});
    CHECK(near(violation.locations[0].point.x(), 0.0));
    CHECK(near(violation.locations[0].point.y(), 0.2));
    CHECK(violation.locations[1].item == std::size_t{1});
    CHECK(near(violation.locations[1].point.y(), 0.1));
    CHECK(violation.locations[0].layer == "F.Cu");
    CHECK(!violation.locations[0].region);

    REQUIRE(violation.measurement.has_value());
    CHECK(near(violation.measurement->measured, 0.1));
    CHECK(near(violation.measurement->required, 0.2));
    CHECK(!violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Millimetres);
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::NetClass);
    CHECK(violation.measurement->source.name == "Default");

    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::Clearance);
    CHECK(violation.marker->xNanometres == 0);
    CHECK(violation.marker->yNanometres == 200000);
    CHECK((violation.marker->items == std::vector{qicad::Uuid(lowUuid), qicad::Uuid(highUuid)}));
    CHECK(!violation.marker->layer);  // the layer is the location's
    CHECK(!violation.exclusion);

    const std::string text = drc::describe(violation, board);
    CHECK(text.find("Clearance violation") != std::string::npos);
    CHECK(text.find("net GND") != std::string::npos);
    CHECK(text.find("net VCC") != std::string::npos);
    CHECK(text.find("F.Cu") != std::string::npos);
    CHECK(text.find("0.1mm") != std::string::npos);
    CHECK(text.find("0.2mm") != std::string::npos);
    CHECK(text.find("net class Default") != std::string::npos);
}

TEST_CASE("design rules: a clearance along runs of track is one violation for each stretch") {
    // A track, 0.2 mm wide, through `points` in turn, a segment between each two.
    const auto run = [](const std::vector<std::pair<double, double>>& points, const std::string& net) {
        std::string out;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            out += "(segment (start " + std::to_string(points[i].first) + " " + std::to_string(points[i].second) + ") (end " + std::to_string(points[i + 1].first) +
                   " " + std::to_string(points[i + 1].second) + ") (width 0.2) (layer \"F.Cu\") (net \"" + net + "\"))\n";
        }
        return out;
    };
    const auto clearances = [](const drc::Report& report) {
        std::vector<drc::Violation> out;
        for (const auto& violation : report.violations) {
            if (violation.check == Check::Clearance) {
                out.push_back(violation);
            }
        }
        return out;
    };
    const std::vector<std::pair<double, double>> straight = {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}};

    {
        // Two runs of short tracks side by side.
        // 0.15 mm apart, closest where the second comes in to 0.32 mm.
        const qicad::Board board = parsed(run(straight, "SIG") + run({{0, 0.35}, {1, 0.35}, {2, 0.35}, {2.5, 0.32}, {3, 0.35}, {4, 0.35}, {5, 0.35}}, "VCC"));
        const drc::Report report = copper(board);
        const auto found = clearances(report);
        // A report file lists the closest approach alone.
        drc::ReportFileOptions options;
        options.checks = {{Check::Clearance, qicad::Severity::Error}};
        const std::string file = drc::reportFile(report, board, options);
        std::size_t listed = 0;
        for (std::size_t at = file.find("    @("); at != std::string::npos; at = file.find("    @(", at + 1)) {
            ++listed;
        }
        CHECK(listed == 2);
        CHECK(file.find("actual 0.1200 mm") != std::string::npos);
        REQUIRE(found.size() == 1);
        const drc::Violation& violation = found[0];
        CHECK(near(violation.measurement->measured, 0.12));
        // Every track of both runs, the closest pair named first.
        CHECK(violation.items.size() == 11);
        CHECK(violation.principal == (std::vector<std::size_t>{0, 1}));
        const auto* stretches = std::get_if<drc::ClearanceStretches>(&violation.detail);
        REQUIRE(stretches != nullptr);
        for (std::size_t side = 0; side < 2; ++side) {
            CHECK(stretches->stretches[side].size() == 1);
            CHECK(!stretches->copper[side]);
        }
        // Along the SIG run, whichever side it is, the whole of it.
        const std::size_t sig = violation.items[0].net == "SIG" ? 0 : 1;
        const drc::TrackStretch& along = stretches->stretches[sig][0];
        CHECK(near(along.length(), 5.0));
        CHECK(near(std::min(along.start().x(), along.end().x()), 0.0));
        CHECK(near(std::max(along.start().x(), along.end().x()), 5.0));
        // Exact clearances anywhere along it.
        const double atTwoAndAHalf = std::abs(along.start().x() - 2.5);
        CHECK(near(stretches->clearanceAt(sig, atTwoAndAHalf), 0.12));
        CHECK(near(stretches->clearanceAt(sig, std::abs(along.start().x() - 1.0)), 0.15));
        // Text names the closest approach alone.
        const std::string text = drc::describe(violation, board);
        CHECK(text.find(" and ") == text.rfind(" and "));
    }

    {
        // A run that comes close twice is two violations.
        const qicad::Board board = parsed(run(straight, "SIG") + run({{0, 0.35}, {1, 0.35}, {1.5, 2}, {3.5, 2}, {4, 0.35}, {5, 0.35}}, "VCC"));
        const auto found = clearances(copper(board));
        REQUIRE(found.size() == 2);
        for (const auto& violation : found) {
            const auto& stretches = std::get<drc::ClearanceStretches>(violation.detail);
            const std::size_t sig = violation.items[violation.principal[0]].net == "SIG" ? 0 : 1;
            REQUIRE(stretches.stretches[sig].size() == 1);
            const double length = stretches.stretches[sig][0].length();
            CHECK(length > 1.0);
            CHECK(length < 2.0);
        }
    }

    {
        // A run past a pad keeps the pad's copper to measure against.
        const qicad::Board board = parsed(run(straight, "SIG") + padFootprint(2.5, 0.75, "VCC"));
        const auto found = clearances(copper(board));
        REQUIRE(found.size() == 1);
        const auto& stretches = std::get<drc::ClearanceStretches>(found[0].detail);
        const std::size_t pad = found[0].items[0].reference.child ? 0 : 1;
        CHECK(stretches.stretches[pad].empty());
        REQUIRE(stretches.copper[pad].has_value());
        REQUIRE(stretches.stretches[1 - pad].size() == 1);
        const drc::TrackStretch& along = stretches.stretches[1 - pad][0];
        // Where the centre line is within 0.3 of the pad, 0.25 above it: past each of its
        // corners by sqrt(0.3² - 0.25²), less the clearance's epsilon.
        const double corner = std::sqrt(0.3 * 0.3 - 0.25 * 0.25);
        CHECK(std::abs(along.length() - (1.0 + 2 * corner)) < 0.01);
        CHECK(near(stretches.clearanceAt(1 - pad, along.length() / 2), 0.15));
        CHECK(near(found[0].measurement->measured, 0.15));
    }

    {
        // Runs end at branches and at vias.
        // A stub off the middle of the run makes three runs, all close to VCC.
        const std::string stub = run({{2, 0}, {2, -1}}, "SIG");
        CHECK(clearances(copper(parsed(run(straight, "SIG") + stub + run({{0, 0.35}, {5, 0.35}}, "VCC")))).size() == 3);
        // A via on a joint ends the runs there.
        const std::string onJoint = "(via (at 2 0) (size 0.2) (drill 0.1) (layers \"F.Cu\" \"B.Cu\") (net \"SIG\"))\n";
        const auto viaFound = clearances(copper(parsed(run(straight, "SIG") + onJoint + run({{0, 0.35}, {5, 0.35}}, "VCC"))));
        CHECK(viaFound.size() == 3);
        // Without either, one.
        CHECK(clearances(copper(parsed(run(straight, "SIG") + run({{0, 0.35}, {5, 0.35}}, "VCC")))).size() == 1);
    }
}

TEST_CASE("design rules: what a clearance compares") {
    // Exactly the requirement passes, a micrometre less does not.
    CHECK(copper(parsed(track(0, 0, 10, "GND") + track(0, 0.4, 10, "VCC"))).violations.empty());
    CHECK(copper(parsed(track(0, 0, 10, "GND") + track(0, 0.399, 10, "VCC"))).violations.size() == 1);
    // Within the checker's own tolerance passes, unless asked to be stricter.
    const qicad::Board within = parsed(track(0, 0, 10, "GND") + track(0, 0.3997, 10, "VCC"));
    CHECK(copper(within).violations.empty());
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    drc::RuleSet strict = checking(within, environment, {Check::Clearance});
    strict.clearanceEpsilon = 0.0;
    const auto strictly = checked(within, strict, environment);
    REQUIRE(strictly.violations.size() == 1);
    CHECK(near(strictly.violations.begin()->measurement->required, 0.2));  // as stated, not as tested
    // One net, or another layer, or items too far apart.
    CHECK(copper(parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "GND"))).violations.empty());
    CHECK(copper(parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC", "", "B.Cu"))).violations.empty());
    CHECK(copper(parsed(track(0, 0, 10, "GND") + track(0, 5, 10, "VCC"))).violations.empty());
    // A via is on each layer it spans, each a violation of its own.
    const auto spanning = copper(parsed(via(5, 0.5, "GND") + track(0, 0, 10, "VCC") + track(0, 0, 10, "VCC", "", "B.Cu")));
    REQUIRE(spanning.violations.size() == 2);
    CHECK(spanning.violations.begin()->locations[0].layer != std::next(spanning.violations.begin())->locations[0].layer);
    // A routed arc comes as close as its curve does.
    const auto arc = copper(parsed("(arc (start 0 0) (mid 5 5) (end 10 0) (width 0.2) (layer \"F.Cu\") (net \"GND\"))\n" + track(0, 5.3, 10, "VCC")));
    REQUIRE(arc.violations.size() == 1);
    CHECK(near(arc.violations.begin()->measurement->measured, 0.1));
    // A pad, and its footprint's name for it.
    const qicad::Board pads = parsed(padFootprint(5, 0.75, "GND") + track(0, 0, 10, "VCC"));
    const auto padded = copper(pads);
    REQUIRE(padded.violations.size() == 1);
    CHECK(near(padded.violations.begin()->measurement->measured, 0.15));
    CHECK(padded.violations.begin()->items[0].reference != padded.violations.begin()->items[1].reference);
    CHECK(drc::describe(*padded.violations.begin(), pads).find("pad 1 of U7") != std::string::npos);
    // A netless item is compared with anything on a net, but not with another netless.
    CHECK(copper(parsed(padFootprint(5, 0.75, "") + track(0, 0, 10, "VCC"))).violations.size() == 1);
    CHECK(copper(parsed(padFootprint(5, 0.75, "") + padFootprint(5.8, 0.75, ""))).violations.empty());
    // A copper graphic takes part with or without a net.
    const std::string line = "(gr_line (start 0 0.3) (end 10 0.3) (stroke (width 0.2) (type solid)) (layer \"F.Cu\")";
    CHECK(copper(parsed(line + ")\n" + track(0, 0, 10, "VCC"))).violations.size() == 1);
    CHECK(copper(parsed(line + " (net \"GND\"))\n" + track(0, 0, 10, "VCC"))).violations.size() == 1);
    CHECK(copper(parsed(line + ")\n" + padFootprint(5, 0.75, ""))).violations.empty());  // but not netless against netless
    // A copper graphic of a footprint too.
    const std::string shapeInFootprint =
        "(footprint \"L:S\" (layer \"F.Cu\") (at 5 0.3)\n"
        "  (property \"Reference\" \"S1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (fp_line (start -5 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"F.Cu\")))\n";
    CHECK(copper(parsed(shapeInFootprint + track(0, 0, 10, "VCC"))).violations.size() == 1);
    // A barcode is an ordinary graphic.
    const std::string barcode = "(barcode (at 5 3) (size 4 4) (layer \"F.Cu\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\"))\n";
    CHECK(copper(parsed(barcode + track(0, 0.9, 10, "VCC"))).violations.size() == 1);
    CHECK(copper(parsed(barcode + track(0, -5, 10, "VCC"))).violations.empty());
    // Text is no copper-to-copper participant, whatever the rules.
    const std::string text = "(gr_text \"HI\" (at 5 0.5) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.1))))\n";
    CHECK(copper(parsed(text + track(0, 0, 10, "VCC"))).violations.empty());
    const qicad::CustomRules everything = rulesOf("(rule \"wide\" (constraint clearance (min 2mm)))");
    CHECK(copper(parsed(text + track(0, 0, 10, "VCC")), environment, &everything).violations.empty());
}

TEST_CASE("design rules: what a fill is compared with") {
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules wide = rulesOf("(rule \"wide\" (constraint clearance (min 0.5mm)))");
    const auto report = [&](const std::string& body, const qicad::CustomRules* rules = nullptr) {
        return copper(parsed(filledZone("GND") + body), environment, rules);
    };

    // Graphics and text inside a fill: as near as can be, against the fill's net class.
    const std::string line = "(gr_line (start 5 5) (end 10 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\"))\n";
    const std::string text = "(gr_text \"HI\" (at 7 7) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.1))))\n";
    for (const std::string& item : {line, text}) {
        const auto found = report(item);
        REQUIRE(found.violations.size() == 1);
        CHECK(found.violations.begin()->check == Check::Clearance);
        CHECK(found.violations.begin()->measurement->measured == 0.0);
        CHECK(near(found.violations.begin()->measurement->required, 0.2));
        CHECK(found.violations.begin()->measurement->source.kind == drc::RequirementSource::Kind::NetClass);
    }
    // A rule says otherwise.
    const auto ruled = report(line, &wide);
    REQUIRE(ruled.violations.size() == 1);
    CHECK(ruled.violations.begin()->measurement->source.name == "wide");

    // Footprint text and fields the same.
    const std::string footprintText =
        "(footprint \"L:T\" (layer \"F.Cu\") (at 7 7)\n"
        "  (property \"Reference\" \"T1\" (at 0 0) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.1))))\n"
        "  (fp_text user \"HI\" (at 2 2) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.1)))))\n";
    CHECK(report(footprintText).violations.size() == 2);
    CHECK(report(footprintText, &wide).violations.size() == 2);

    // A graphic on another defined net, under the fill, is a short.
    const std::string onNet = "(gr_line (start 5 5) (end 10 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"VCC\"))\n";
    REQUIRE(report(onNet).violations.size() == 1);
    CHECK(report(onNet).violations.begin()->check == Check::ShortingItems);
    // On the fill's own net it is nothing.
    const std::string onOwn = "(gr_line (start 5 5) (end 10 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"GND\"))\n";
    CHECK(report(onOwn, &wide).violations.empty());

    // Filling knocks out for these only by a rule, so a fresh fill over them breaks
    // the net class's clearance, as the specification says it does, but keeps to a rule's.
    const std::string plane = "(zone (net \"GND\") (layer \"F.Cu\") (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
    const auto freshly = [&](const std::string& body, const qicad::CustomRules* rules) {
        qicad::Board filled = parsed(plane + body);
        filled.setStandardInputs(environment, rules);
        filled.startJob<qicad::board::JobKind::DesignRules>();
        filled.waitForJobs();
        REQUIRE(filled.designRuleReport() != nullptr);
        // Nothing of the plane's net reaches it, which isolated copper says.
        return incidentalAside(*filled.designRuleReport()).violations.size();
    };
    CHECK(freshly(line + text + footprintText, nullptr) == 4);
    CHECK(freshly(line + text + footprintText, &wide) == 0);
    // But a barcode has a knockout of its own, further than the net class asks.
    const std::string barcode = "(barcode (at 5 5) (size 4 4) (layer \"F.Cu\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\"))\n";
    CHECK(freshly(barcode, nullptr) == 0);
    CHECK(report(barcode).violations.size() == 1);
}

TEST_CASE("design rules: a footprint's graphic against a fill") {
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    // The graphic is the footprint's last child.
    const auto footprint = [](const std::string& pads, const std::string& graphic) {
        return "(footprint \"L:G\" (layer \"F.Cu\") (at 10 10)\n"
               "  (property \"Reference\" \"G1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n" +
               pads + graphic + ")\n";
    };
    const auto pad = [](const std::string& number, double x, const std::string& net) {
        return "  (pad \"" + number + "\" smd rect (at " + std::to_string(x) + " 0) (size 2 2) (layers \"F.Cu\") (net \"" + net + "\"))\n";
    };
    const auto graphic = [](double x0, double x1, double y = 0.0) {
        return "  (fp_line (start " + std::to_string(x0) + " " + std::to_string(y) + ") (end " + std::to_string(x1) + " " + std::to_string(y) +
               ") (stroke (width 0.2) (type solid)) (layer \"F.Cu\"))\n";
    };
    // What the graphic, the footprint's child `child`, is reported for against the fill.
    const auto againstFill = [&](const std::string& fill, const std::string& body, std::size_t child) {
        std::vector<drc::Violation> out;
        for (const auto& violation : copper(parsed(fill + body), environment).violations) {
            const auto is = [&](const ItemReference& reference) {
                return std::ranges::any_of(violation.items, [&](const drc::ViolationItem& item) { return item.reference == reference; });
            };
            if (is(ItemReference{0, std::nullopt}) && is(ItemReference{1, child})) {
                out.push_back(violation);
            }
        }
        return out;
    };
    const std::string fill = filledZone("GND");

    // Wholly on a pad of the fill's net: allowed.
    CHECK(againstFill(fill, footprint(pad("1", 0, "GND"), graphic(-0.5, 0.5)), 2).empty());
    // Reaching beyond its land: what is beyond it is reported.
    const auto beyond = againstFill(fill, footprint(pad("1", 0, "GND"), graphic(0, 3)), 2);
    REQUIRE(beyond.size() == 1);
    CHECK(beyond[0].check == Check::Clearance);
    CHECK(beyond[0].marker->xNanometres == 11000000);
    CHECK(beyond[0].marker->yNanometres == 9900000);
    // On a pad of another net, nothing allows it.
    CHECK(againstFill(fill, footprint(pad("1", 0, "VCC"), graphic(-0.5, 0.5)), 2).size() == 1);
    // On a pad tied to one of the fill's net, it is allowed.
    const std::string tied =
        "(footprint \"L:G\" (layer \"F.Cu\") (at 10 10) (net_tie_pad_groups \"1, 2\")\n"
        "  (property \"Reference\" \"G1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n" +
        pad("1", 0, "VCC") + pad("2", 5, "GND") + graphic(-0.5, 0.5) + ")\n";
    CHECK(againstFill(fill, tied, 3).empty());
    // A board graphic has no such exception, on a pad or not.
    const std::string boardLine = "(gr_line (start 9.5 10) (end 10.5 10) (stroke (width 0.2) (type solid)) (layer \"F.Cu\"))\n";
    const auto onBoard = copper(parsed(fill + boardLine + footprint(pad("1", 0, "GND"), "")), environment);
    CHECK(checksIn(onBoard) == (std::vector{Check::Clearance, Check::Clearance}));

    // Near a fill ending at x = 10: inside the land is allowed, outside it is not.
    const std::string corners = "(pts (xy 0 0) (xy 10 0) (xy 10 20) (xy 0 20))";
    const std::string partial = "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon " + corners +
                                ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners + "))\n";
    const auto placedAt = [&](const std::string& body) {
        return "(footprint \"L:G\" (layer \"F.Cu\") (at 11 10)\n"
               "  (property \"Reference\" \"G1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n" +
               body + ")\n";
    };
    CHECK(againstFill(partial, placedAt(pad("1", 0, "GND") + graphic(-0.8, 0.5)), 2).empty());
    CHECK(againstFill(partial, placedAt(pad("1", 0, "GND") + graphic(-0.8, 0.5, 3)), 2).size() == 1);
}

TEST_CASE("design rules: only copper that is there is compared") {
    // A via's land on a layer it does not connect on is removed, so only near its
    // land, and not its hole, is the track on that layer clear of it.
    const std::string near_ = track(0, 5.5, 10, "SIG", "", "In1.Cu");
    const auto landed = [](const std::string& options) {
        return "(via (at 5 5) (size 1) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")" + options + " (net \"GND\"))\n" + track(0, 5, 4, "GND") +
               track(0, 5, 4, "GND", "", "B.Cu");
    };
    CHECK(copper(parsed(landed("") + near_)).violations.size() == 1);
    CHECK(copper(parsed(landed(" (remove_unused_layers yes)") + near_)).violations.empty());

    // A custom pad is its anchor and its primitives.
    const std::string custom =
        "(footprint \"L:C\" (layer \"F.Cu\") (at 5 5)\n"
        "  (property \"Reference\" \"C1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (options (clearance outline) (anchor rect))\n"
        "    (primitives (gr_rect (start 0 0) (end 4 1) (width 0) (fill yes)))))\n";
    const auto reaching = copper(parsed(custom + upright(9.25, 5, 6, "VCC")));
    REQUIRE(reaching.violations.size() == 1);
    CHECK(near(reaching.violations.begin()->measurement->measured, 0.15));
    CHECK(copper(parsed(custom + upright(12, 5, 6, "VCC"))).violations.empty());
}

TEST_CASE("design rules: where a clearance comes from") {
    const qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const auto underRules = [&](const std::string& text) {
        const qicad::CustomRules rules = rulesOf(text);
        return copper(board, environment, &rules);
    };
    // A rule raises it, naming itself, and lowers it, below even the net class.
    const auto raised = underRules("(rule \"wide\" (constraint clearance (min 0.5mm)))");
    REQUIRE(raised.violations.size() == 1);
    CHECK(near(raised.violations.begin()->measurement->required, 0.5));
    CHECK(raised.violations.begin()->measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(raised.violations.begin()->measurement->source.name == "wide");
    CHECK(underRules("(rule \"narrow\" (constraint clearance (min 0.05mm)))").violations.empty());
    // Only where its condition holds.
    CHECK(underRules("(rule \"wide\" (constraint clearance (min 0.5mm)) (condition \"A.NetName == 'SIG'\"))").violations.size() == 1);
    CHECK(near(underRules("(rule \"wide\" (constraint clearance (min 0.5mm)) (condition \"A.NetName == 'SIG'\"))").violations.begin()->measurement->required,
               0.2));

    // Tools can make their own limits, with no project.
    drc::RuleSet own = checking(board, qicad::Environment{}, {Check::Clearance});
    own.fallbacks.projectLimits.minLimits["min_clearance"] = 0.25;
    const auto report = checked(board, own, qicad::Environment{});
    REQUIRE(report.violations.size() == 1);
    CHECK(report.violations.begin()->measurement->source.kind == drc::RequirementSource::Kind::Project);
    CHECK(near(report.violations.begin()->measurement->required, 0.25));

    // Nor need it say what environment to work in.
    std::promise<qicad::Result<drc::Report>> promise;
    auto arrived = promise.get_future();
    board.checkDesignRules(own, std::nullopt, [&](qicad::Result<drc::Report> result) { promise.set_value(std::move(result)); });
    const auto withoutEnvironment = arrived.get();
    REQUIRE_OK(withoutEnvironment);
    CHECK(withoutEnvironment->violations.size() == 1);

    // Against an item with a net, a netless one brings no net class of its own.
    const qicad::Board netless = parsed(padFootprint(5, 0.75, "") + track(0, 0, 10, "VCC"));
    drc::RuleSet thin = checking(netless, qicad::Environment{}, {Check::Clearance});
    thin.fallbacks.netSettings.classes.push_back({.name = "Default", .clearance = 0.5});
    thin.fallbacks.netSettings.classes.push_back({.name = "Thin", .clearance = 0.2});
    thin.fallbacks.netSettings.netclassPatterns.emplace_back("VCC", "Thin");
    const auto thinly = checked(netless, thin, qicad::Environment{});
    REQUIRE(thinly.violations.size() == 1);
    CHECK(thinly.violations.begin()->measurement->source.name == "Thin");
    CHECK(near(thinly.violations.begin()->measurement->required, 0.2));

    // Own net classes, by pattern.
    drc::RuleSet classes = checking(board, qicad::Environment{}, {Check::Clearance});
    classes.fallbacks.netSettings.classes.push_back({.name = "Power", .clearance = 0.75});
    classes.fallbacks.netSettings.netclassPatterns.emplace_back("VC*", "Power");
    const auto classed = checked(board, classes, qicad::Environment{});
    REQUIRE(classed.violations.size() == 1);
    CHECK(classed.violations.begin()->measurement->source.name == "Power");
    CHECK(near(classed.violations.begin()->measurement->required, 0.75));
}

TEST_CASE("design rules: severities") {
    const qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    const qicad::Project p = project(R"({
        "board": {"design_settings": {"rule_severities": {"clearance": "warning"}}},
        "net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    qicad::Environment environment;
    environment.project = &p;

    // The project's severity.
    const auto warned = incidentalAside(checked(board, board.designRules(environment, nullptr), environment));
    REQUIRE(warned.violations.size() == 1);
    CHECK(warned.violations.begin()->severity == qicad::Severity::Warning);

    // A rule's own wins over it; a rule without one takes the check's.
    const auto ruled = [&](const std::string& text) {
        const qicad::CustomRules rules = rulesOf(text);
        return incidentalAside(checked(board, board.designRules(environment, &rules), environment));
    };
    const auto erred = ruled("(rule \"r\" (severity error) (constraint clearance (min 0.25mm)))");
    CHECK(erred.violations.begin()->severity == qicad::Severity::Error);
    const auto plain = ruled("(rule \"r\" (constraint clearance (min 0.25mm)))");
    CHECK(plain.violations.begin()->severity == qicad::Severity::Warning);

    // Ignored violations are found, and marked.
    const auto ignored = ruled("(rule \"r\" (severity ignore) (constraint clearance (min 0.25mm)))");
    REQUIRE(ignored.violations.size() == 1);
    CHECK(ignored.violations.begin()->severity == qicad::Severity::Ignore);
    drc::RuleSet quiet = board.designRules(environment, nullptr);
    quiet.checks[Check::Clearance] = qicad::Severity::Ignore;
    const auto quietly = incidentalAside(checked(board, quiet, environment));
    REQUIRE(quietly.violations.size() == 1);
    CHECK(quietly.violations.begin()->severity == qicad::Severity::Ignore);

    // A rule of severity exclusion reports it excluded, its check's severity kept.
    const auto excluded = ruled("(rule \"r\" (severity exclusion) (constraint clearance (min 0.25mm)))");
    REQUIRE(excluded.violations.size() == 1);
    CHECK(excluded.violations.begin()->severity == qicad::Severity::Warning);
    REQUIRE(excluded.violations.begin()->exclusion.has_value());
    CHECK(!excluded.violations.begin()->exclusion->comment);

    // A check left out is not run.
    drc::RuleSet without = board.designRules(environment, nullptr);
    without.checks.erase(Check::Clearance);
    CHECK(incidentalAside(checked(board, without, environment)).violations.empty());
}

TEST_CASE("design rules: overlapping copper is a short") {
    const qicad::Board board = parsed(padFootprint(5, 0, "GND") + track(0, 0, 10, "VCC"));
    const drc::Report report = copper(board);
    REQUIRE(report.violations.size() == 1);
    const drc::Violation& violation = *report.violations.begin();
    CHECK(violation.check == Check::ShortingItems);
    CHECK(violation.severity == qicad::Severity::Error);
    CHECK(!violation.measurement);
    REQUIRE(std::holds_alternative<drc::NetMismatch>(violation.detail));
    const auto& nets = std::get<drc::NetMismatch>(violation.detail);
    CHECK(((nets.expected == "GND" && nets.actual == "VCC") || (nets.expected == "VCC" && nets.actual == "GND")));

    // One location, on neither item: the overlap, 1 mm by the track's 0.2 mm.
    REQUIRE(violation.locations.size() == 1);
    CHECK(!violation.locations[0].item);
    REQUIRE(violation.locations[0].region.has_value());
    CHECK(near(std::abs(violation.locations[0].region->signedArea()), 0.2));
    // Its least point on the nanometre grid.
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::ShortingItems);
    CHECK(violation.marker->xNanometres == 4500000);
    CHECK(violation.marker->yNanometres == -100000);
    CHECK(drc::describe(violation, board).find("shorting") != std::string::npos);

    // Wholly inside: a via in a fill, with no boundaries meeting.
    const auto inside = copper(parsed(filledZone("GND") + via(5, 5, "VCC")));
    REQUIRE(inside.violations.size() == 1);
    CHECK(inside.violations.begin()->check == Check::ShortingItems);

    // Exact contact between defined nets is a short too, with no area to show.
    const auto touching = copper(parsed(padFootprint(5, 0.6, "GND") + track(0, 0, 10, "VCC")));
    REQUIRE(touching.violations.size() == 1);
    CHECK(touching.violations.begin()->check == Check::ShortingItems);
    CHECK(!touching.violations.begin()->measurement);
    CHECK(!touching.violations.begin()->locations[0].region);
    CHECK(touching.violations.begin()->marker->xNanometres == 4500000);
    CHECK(touching.violations.begin()->marker->yNanometres == 100000);

    // Whatever the clearance: a short needs none.
    const qicad::Project none = project(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0}]}})");
    qicad::Environment environment;
    environment.project = &none;
    CHECK(checksIn(copper(parsed(padFootprint(5, 0.6, "GND") + track(0, 0, 10, "VCC")), environment)) == std::vector{Check::ShortingItems});
    CHECK(checksIn(copper(parsed(padFootprint(5, 0.5, "GND") + track(0, 0, 10, "VCC")), environment)) == std::vector{Check::ShortingItems});

    // A netless item against a net's is only ever a clearance result, there being a
    // clearance to break; two netless items are nothing.
    const auto netless = copper(parsed(padFootprint(5, 0, "") + track(0, 0, 10, "VCC")));
    CHECK(checksIn(netless) == std::vector{Check::Clearance});
    CHECK(netless.violations.begin()->measurement->measured == 0.0);
    CHECK(copper(parsed(padFootprint(5, 0, "") + track(0, 0, 10, "VCC")), environment).violations.empty());
    CHECK(copper(parsed(padFootprint(5, 0, "") + padFootprint(5.5, 0, ""))).violations.empty());

    // One result for one overlap, unless its check is not run.
    const qicad::Board crossed = parsed(padFootprint(5, 0, "GND") + track(0, 0, 10, "VCC"));
    const qicad::Project p = project();
    environment.project = &p;
    const auto onlyClearance = checked(crossed, checking(crossed, environment, {Check::Clearance}), environment);
    REQUIRE(onlyClearance.violations.size() == 1);
    CHECK(onlyClearance.violations.begin()->check == Check::Clearance);
    CHECK(onlyClearance.violations.begin()->measurement->measured == 0.0);
    CHECK(checked(crossed, checking(crossed, environment, {Check::ShortingItems}), environment).violations.size() == 1);
}

TEST_CASE("design rules: what a short shares with a fill of many holes") {
    qicad::Board board = parsed(
        "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 0 0) (xy 40 0) (xy 40 40) (xy 0 40))))\n"
        "(footprint \"L:F\" (layer \"F.Cu\") (at 11.5 11.5)\n"
        "  (property \"Reference\" \"U1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"VCC\")))\n");
    const auto rectangle = [](double x0, double y0, double x1, double y1) {
        using qicad::Point2d;
        using qicad::geo::Line2d;
        qicad::geo::BRep2d::Loop loop;
        loop.edges.emplace_back(Line2d{Point2d{x0, y0}, Point2d{x1, y0}});
        loop.edges.emplace_back(Line2d{Point2d{x1, y0}, Point2d{x1, y1}});
        loop.edges.emplace_back(Line2d{Point2d{x1, y1}, Point2d{x0, y1}});
        loop.edges.emplace_back(Line2d{Point2d{x0, y1}, Point2d{x0, y0}});
        return loop;
    };
    // Holes all over, one of them under the pad: a shape many edges long, which
    // is looked at only where the pad is.
    qicad::geo::BRep2d fill;
    fill.loops.push_back(rectangle(0, 0, 40, 40));
    for (int x = 0; x < 8; ++x) {
        for (int y = 0; y < 8; ++y) {
            fill.loops.push_back(rectangle(5.0 * x + 1, 5.0 * y + 1, 5.0 * x + 2, 5.0 * y + 2).reversed());
        }
    }
    qicad::board::FilledPolygon polygon;
    polygon.layer = "F.Cu";
    polygon.shape = std::move(fill);
    REQUIRE_OK(board.setZoneFill(*board.zones(), {std::move(polygon)}));

    const drc::Report report = copper(board);
    REQUIRE(report.violations.size() == 1);
    const drc::Violation& violation = *report.violations.begin();
    CHECK(violation.check == Check::ShortingItems);
    REQUIRE(violation.locations[0].region.has_value());
    // The pad, less the hole under it.
    CHECK(near(std::abs(violation.locations[0].region->signedArea()), 3.0));
    // The least point of that on the grid is the pad's own corner, on the fill.
    CHECK(violation.marker->xNanometres == 10500000);
    CHECK(violation.marker->yNanometres == 10500000);
    const auto& items = violation.items;
    const auto& zoneItem = items[0].reference.child ? items[1] : items[0];
    REQUIRE(std::holds_alternative<drc::FillPart>(zoneItem.part));
    CHECK(std::get<drc::FillPart>(zoneItem.part).filledPolygon == 0);
}

TEST_CASE("design rules: tracks crossing") {
    const qicad::Board board = parsed(track(0, 5, 10, "GND", highUuid) + upright(5, 0, 10, "VCC", lowUuid));
    const drc::Report report = copper(board);
    REQUIRE(report.violations.size() == 1);
    const drc::Violation& violation = *report.violations.begin();
    CHECK(violation.check == Check::TracksCrossing);
    CHECK(violation.marker->type == drc::MarkerType::TracksCrossing);
    CHECK(violation.marker->xNanometres == 5000000);
    CHECK(violation.marker->yNanometres == 5000000);
    CHECK((violation.marker->items == std::vector{qicad::Uuid(lowUuid), qicad::Uuid(highUuid)}));
    REQUIRE(violation.locations.size() == 1);
    CHECK(violation.locations[0].region.has_value());

    // A netless track has no crossing with one on a net, only a clearance result.
    const std::string netlessUpright = "(segment (start 5 0) (end 5 10) (width 0.2) (layer \"F.Cu\"))\n";
    CHECK(checksIn(copper(parsed(track(0, 5, 10, "GND") + netlessUpright))) == std::vector{Check::Clearance});
    // Overlapping side by side, the centre lines apart, is an ordinary short.
    CHECK(checksIn(copper(parsed(track(0, 0, 10, "GND") + track(0, 0.1, 10, "VCC")))) == std::vector{Check::ShortingItems});
    // As they are too if the check for crossings is not run.
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    CHECK(checksIn(checked(board, checking(board, environment, {Check::ShortingItems}), environment)) == std::vector{Check::ShortingItems});
}

TEST_CASE("design rules: what lets copper meet") {
    // A net tie, between the pads of its group alone.
    const std::string tie =
        "(footprint \"L:Tie\" (layer \"F.Cu\") (at 15 15) (net_tie_pad_groups \"1, 2\")\n"
        "  (property \"Reference\" \"NT1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\"))\n"
        "  (pad \"2\" smd rect (at 0.5 0) (size 1 1) (layers \"F.Cu\") (net \"VCC\"))\n"
        "  (pad \"3\" smd rect (at 0.75 0) (size 1 1) (layers \"F.Cu\") (net \"SIG\")))\n";
    const drc::Report tied = copper(parsed(tie));
    REQUIRE(tied.violations.size() == 2);  // pad 3 overlaps both
    for (const auto& violation : tied.violations) {
        CHECK(violation.check == Check::ShortingItems);
        CHECK((violation.items[0].reference == ItemReference{0, 3} || violation.items[1].reference == ItemReference{0, 3}));
    }

    // A track may enter the land of the tied pad on its own net, but no further.
    // Pads 1 and 2 are tied by a bridging shape, from x = 15 to x = 25, on y = 15.
    const std::string bridged =
        "(footprint \"L:Tie\" (layer \"F.Cu\") (at 15 15) (net_tie_pad_groups \"1, 2\")\n"
        "  (property \"Reference\" \"NT1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\"))\n"
        "  (pad \"2\" smd rect (at 10 0) (size 2 2) (layers \"F.Cu\") (net \"VCC\"))\n"
        "  (fp_line (start 0 0) (end 10 0) (stroke (width 0.5) (type solid)) (layer \"F.Cu\")))\n";
    CHECK(copper(parsed(bridged)).violations.empty());
    // A track ending on its own pad, over the bridge there.
    CHECK(copper(parsed(bridged + track(5, 15, 15, "GND"))).violations.empty());
    // Going on over the bridge beyond that pad's land: what is beyond it is reported.
    const auto beyond = copper(parsed(bridged + track(5, 15, 20, "GND")));
    REQUIRE(beyond.violations.size() == 1);
    CHECK(beyond.violations.begin()->check == Check::Clearance);
    CHECK(beyond.violations.begin()->marker->xNanometres == 16000000);
    CHECK(beyond.violations.begin()->marker->yNanometres == 14900000);
    // Entering the other tied pad is not exempt, from it or from the bridge there.
    CHECK(checksIn(copper(parsed(bridged + upright(25, 5, 15, "GND")))) == (std::vector{Check::ShortingItems, Check::Clearance}));
    // Across the bridge, away from either pad: nothing allows that.
    CHECK(checksIn(copper(parsed(bridged + upright(20, 5, 15, "GND")))) == std::vector{Check::Clearance});
    // Beside the other tied pad, not entering it: no more allowed than anywhere.
    CHECK(checksIn(copper(parsed(bridged + upright(26.2, 15, 25, "GND")))) == std::vector{Check::Clearance});
    // A via follows the same rule as a track.
    CHECK(copper(parsed(bridged + via(15, 15, "GND"))).violations.empty());
    CHECK(checksIn(copper(parsed(bridged + via(25, 15, "GND")))) == (std::vector{Check::ShortingItems, Check::Clearance}));
    // But no other copper has it: another footprint's pad on the tied net,
    CHECK(checksIn(copper(parsed(bridged + padFootprint(15, 15, "GND")))) == std::vector{Check::Clearance});
    // a board graphic on it,
    const std::string graphicOnTiedNet = "(gr_line (start 14.5 15) (end 15.5 15) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"GND\"))\n";
    CHECK(checksIn(copper(parsed(bridged + graphicOnTiedNet))) == std::vector{Check::Clearance});
    // or a fill on it, against the other tied pad; though the bridge, a footprint
    // graphic, has its own exception against the fill, over either tied pad's land.
    const std::string plate = "(pts (xy 0 0) (xy 40 0) (xy 40 40) (xy 0 40))";
    const std::string plane = "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon " + plate +
                              ") (fill yes) (filled_polygon (layer \"F.Cu\") " + plate + "))\n";
    const auto overPlane = copper(parsed(plane + bridged));
    CHECK(checksIn(overPlane) == (std::vector{Check::ShortingItems, Check::Clearance}));
    const auto& bridgeOverPlane = *std::next(overPlane.violations.begin());
    CHECK(bridgeOverPlane.marker->xNanometres == 16000000);
    CHECK(bridgeOverPlane.marker->yNanometres == 14750000);
    // A net the tie has nothing to do with is held to everything.
    CHECK(copper(parsed(bridged + track(5, 15, 15, "SIG"))).violations.size() == 2);

    // A negative clearance permits any overlap, but only where it applies.
    const qicad::Board board = parsed(padFootprint(5, 0, "GND") + track(0, 0, 10, "VCC"));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules allowed = rulesOf("(rule \"overlap\" (constraint clearance (min -0.1mm)))");
    CHECK(copper(board, environment, &allowed).violations.empty());
    const qicad::CustomRules elsewhere = rulesOf("(rule \"overlap\" (constraint clearance (min -0.1mm)) (condition \"A.NetName == 'SIG'\"))");
    CHECK(copper(board, environment, &elsewhere).violations.size() == 1);
}

TEST_CASE("design rules: stored zone fills") {
    // As they are, not as they would be: a fill over another net's copper is a short.
    const auto stale = copper(parsed(filledZone("GND") + via(5, 0.2, "VCC")));
    REQUIRE(stale.violations.size() == 1);
    // Even under `fill no`.
    const std::string corners = "(pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))";
    const std::string notFilled = "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon " + corners +
                                  ") (fill no) (filled_polygon (layer \"F.Cu\") " + corners + "))\n";
    CHECK(copper(parsed(notFilled + via(5, 5, "VCC"))).violations.size() == 1);
    // A zone without a fill has no copper.
    const std::string empty = "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
    CHECK(copper(parsed(empty + via(5, 5, "VCC"))).violations.empty());
    // A rule area has none either, whatever it stores.
    const std::string keepout =
        "(zone (net \"GND\") (layer \"F.Cu\") (keepout (tracks not_allowed) (vias not_allowed) (pads allowed) (copperpour not_allowed) (footprints allowed))"
        " (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
    CHECK(copper(parsed(keepout + via(5, 5, "VCC"))).violations.empty());

    // A fill is where it is stored, even outside an outline since moved.
    const std::string moved =
        "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 100 100) (xy 101 100) (xy 101 101)))"
        " (fill yes) (filled_polygon (layer \"F.Cu\") (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))))\n";
    const auto found = copper(parsed(moved + via(5, 5, "VCC")));
    REQUIRE(found.violations.size() == 1);

    // Near a part of a fill, which is named.
    const std::string parts =
        "(zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))) (fill yes)"
        " (filled_polygon (layer \"F.Cu\") (pts (xy 0 0) (xy 5 0) (xy 5 5) (xy 0 5)))"
        " (filled_polygon (layer \"F.Cu\") (pts (xy 10 0) (xy 15 0) (xy 15 5) (xy 10 5))))\n";
    const auto nearPart = copper(parsed(parts + upright(15.25, 0, 5, "VCC")));
    REQUIRE(nearPart.violations.size() == 1);
    const auto& items = nearPart.violations.begin()->items;
    const auto& zoneItem = items[0].reference.item == 0 ? items[0] : items[1];
    REQUIRE(std::holds_alternative<drc::FillPart>(zoneItem.part));
    CHECK(std::get<drc::FillPart>(zoneItem.part).filledPolygon == 1);

    // Between the fills of two zones.
    const std::string other =
        "(zone (net \"VCC\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 20.1 0) (xy 30 0) (xy 30 20) (xy 20.1 20)))"
        " (fill yes) (filled_polygon (layer \"F.Cu\") (pts (xy 20.1 0) (xy 30 0) (xy 30 20) (xy 20.1 20))))\n";
    const auto zones = copper(parsed(filledZone("GND") + other));
    REQUIRE(zones.violations.size() == 1);
    CHECK(near(zones.violations.begin()->measurement->measured, 0.1));
    CHECK(near(zones.violations.begin()->measurement->required, 0.2));

    // A zone in a footprint, turned with it: the file gives both in board coordinates.
    const std::string held =
        "(footprint \"L:Z\" (layer \"F.Cu\") (at 50 50 90)\n"
        "  (property \"Reference\" \"Z1\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
        "  (zone (net \"GND\") (layer \"F.Cu\") (connect_pads (clearance 0.1)) (polygon (pts (xy 50 50) (xy 55 50) (xy 55 55) (xy 50 55))) (fill yes)"
        "    (filled_polygon (layer \"F.Cu\") (pts (xy 50 50) (xy 55 50) (xy 55 55) (xy 50 55)))))\n";
    const auto inFootprint = copper(parsed(held + upright(55.25, 50, 55, "VCC")));
    REQUIRE(inFootprint.violations.size() == 1);
    CHECK(near(inFootprint.violations.begin()->measurement->measured, 0.15));
    const auto& inFootprintItems = inFootprint.violations.begin()->items;
    const auto& footprintZone = inFootprintItems[0].reference.child ? inFootprintItems[0] : inFootprintItems[1];
    REQUIRE(footprintZone.reference.child.has_value());
    REQUIRE(std::holds_alternative<drc::FillPart>(footprintZone.part));
    CHECK(std::get<drc::FillPart>(footprintZone.part).filledPolygon == 0);
}

TEST_CASE("design rules: fills this library makes pass") {
    const std::string body =
        "(zone (net \"GND\") (layer \"F.Cu\") (name \"plane\") (polygon (pts (xy 0 0) (xy 40 0) (xy 40 40) (xy 0 40))))\n" +
        std::string("(zone (net \"VCC\") (layer \"F.Cu\") (name \"island\") (priority 1) (polygon (pts (xy 10 10) (xy 20 10) (xy 20 20) (xy 10 20))))\n") +
        via(5, 5, "SIG") + via(15, 15, "SIG") + track(2, 30, 38, "SIG") + padFootprint(30, 10, "SIG") + padFootprint(30, 20, "GND") + padFootprint(17, 12, "VCC");
    qicad::Board board = parsed(body);
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;

    // The job asks for fills first, and is labelled as having done so.
    board.setStandardInputs(environment, nullptr);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    REQUIRE(!board.jobError(qicad::board::JobKind::DesignRules));
    const auto report = board.designRuleReport();
    REQUIRE(report != nullptr);
    CHECK(report->measured == drc::MeasuredFills::Authoritative);
    // These vias, the track and the pad of SIG connect to nothing, which is true whatever is
    // filled round them; and the fills, each reaching a pad of its net, leave no island, and
    // give the pads their spokes.
    // How the footprints are drawn is no matter here.
    std::vector<drc::Violation> reported;
    std::ranges::copy_if(report->violations, std::back_inserter(reported), [](const drc::Violation& violation) { return !ofFootprintDrawing(violation); });
    CHECK(std::ranges::all_of(reported, [](const drc::Violation& violation) {
        return violation.check == Check::ViaDangling || violation.check == Check::TrackDangling || violation.check == Check::UnconnectedItems;
    }));
    CHECK(std::ranges::all_of(reported, [](const drc::Violation& violation) { return violation.items.front().net == "SIG"; }));
    CHECK(board.isCurrent(*report));
    for (const auto& zone : board.zones()) {
        CHECK(!board.filledPolygons(zone).empty());
    }

    // A request measures the same fills.
    CHECK(copper(board, environment).violations.empty());

    // And they pass written to a file and read back, flattened.
    auto text = board.serialize();
    REQUIRE_OK(text);
    auto again = qicad::Board::parse(*text);
    REQUIRE_OK(again);
    CHECK(copper(*again, environment).violations.empty());
}

TEST_CASE("design rules: exclusions") {
    const qicad::Board board = parsed(track(0, 0, 10, "GND", lowUuid) + track(0, 0.3, 10, "VCC", highUuid));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const drc::Report first = copper(board, environment);
    REQUIRE(first.violations.size() == 1);
    const drc::Violation& violation = *first.violations.begin();

    // Made from a violation, in the form the project holds.
    const auto exclusion = drc::exclusion(violation, "reviewed");
    REQUIRE(exclusion.has_value());
    const qicad::Json entry = drc::encode(*exclusion);
    CHECK(entry["comment"] == "reviewed");
    CHECK(entry["marker"]["error_type"] == "DRCET_CLEARANCE");
    CHECK(entry["marker"]["position"]["x_nm"] == "0");
    CHECK(entry["marker"]["position"]["y_nm"] == "100000");
    CHECK(entry["marker"]["items"][0]["value"] == lowUuid);
    CHECK(entry["marker"]["items"][1]["value"] == highUuid);
    CHECK(!entry["marker"].contains("layer"));
    CHECK(drc::decodeExclusion(entry) == exclusion);

    // What is not a marker does not decode.
    CHECK(!drc::decodeExclusion(qicad::Json("legacy")));
    CHECK(!drc::decodeExclusion(qicad::Json{{"marker", {{"error_type", "DRCET_NO_SUCH"}}}}));
    CHECK(!drc::decodeExclusion(qicad::Json{{"marker", {{"error_type", "DRCET_CLEARANCE"}, {"position", {{"x_nm", "not a number"}}}}}}));
    CHECK(drc::decodeExclusion(qicad::Json{{"marker", {{"error_type", "DRCET_CLEARANCE"}, {"position", {{"x_nm", 5}}}}}})->marker.xNanometres == 5);

    // Marking the next run's, severity untouched, the comment brought along.
    drc::RuleSet rules = checking(board, environment, {Check::Clearance});
    rules.exclusions.push_back(*exclusion);
    const drc::Report second = checked(board, rules, environment);
    REQUIRE(second.violations.size() == 1);
    REQUIRE(second.violations.begin()->exclusion.has_value());
    CHECK(second.violations.begin()->exclusion->comment == "reviewed");
    CHECK(second.violations.begin()->severity == qicad::Severity::Error);

    // The identity is everything: another item order or layer does not match.
    drc::Exclusion swapped = *exclusion;
    std::ranges::reverse(swapped.marker.items);
    CHECK(!drc::matches(swapped, *violation.marker));
    drc::Exclusion layered = *exclusion;
    layered.marker.layer = "BL_B_Cu";
    CHECK(!drc::matches(layered, *violation.marker));
    drc::Exclusion moved = *exclusion;
    moved.marker.xNanometres += 1;
    CHECK(!drc::matches(moved, *violation.marker));
    // The comment is not.
    drc::Exclusion commented = *exclusion;
    commented.comment = "another";
    CHECK(drc::matches(commented, *violation.marker));
    // Unconnected items match on any layer.
    drc::Exclusion unconnected = *exclusion;
    unconnected.marker.type = drc::MarkerType::UnconnectedItems;
    unconnected.marker.layer = "BL_F_Cu";
    drc::Marker elsewhere = unconnected.marker;
    elsewhere.layer = "BL_B_Cu";
    CHECK(drc::matches(unconnected, elsewhere));

    // Through the project, as it is saved.
    const std::string withExclusions = "{\"board\": {\"design_settings\": {\"drc_exclusions\": [" + entry.dump() +
                                       "]}}, \"net_settings\": {\"classes\": [{\"name\": \"Default\", \"clearance\": 0.2}]}}";
    const qicad::Project saved = project(withExclusions);
    environment.project = &saved;
    const drc::Report third = incidentalAside(checked(board, board.designRules(environment, nullptr), environment));
    REQUIRE(third.violations.size() == 1);
    CHECK(third.violations.begin()->exclusion.has_value());
}

TEST_CASE("design rules: one marker can cover the same items on several layers") {
    // The same via beside the same zone on both sides, the same place on each.
    const std::string corners = "(pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20))";
    const std::string zone = "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (uuid \"" + std::string(lowUuid) + "\") (connect_pads (clearance 0.1)) (polygon " +
                             corners + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners + ") (filled_polygon (layer \"B.Cu\") " + corners + "))\n";
    const qicad::Board board = parsed(zone + via(20.4, 5, "VCC", highUuid));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const drc::Report first = copper(board, environment);
    REQUIRE(first.violations.size() == 2);
    const drc::Violation& front = *first.violations.begin();
    const drc::Violation& back = *std::next(first.violations.begin());
    CHECK(front.marker == back.marker);
    CHECK(front.locations[0].layer != back.locations[0].layer);

    // So one exclusion covers both.
    drc::RuleSet rules = checking(board, environment, {Check::Clearance});
    rules.exclusions.push_back(*drc::exclusion(front, "both"));
    const drc::Report second = checked(board, rules, environment);
    REQUIRE(second.violations.size() == 2);
    for (const auto& violation : second.violations) {
        CHECK(violation.exclusion.has_value());
    }
}

TEST_CASE("design rules: markers leave out what has no UUID") {
    const auto markerOf = [](const qicad::Board& board) {
        const drc::Report report = copper(board);
        REQUIRE(report.violations.size() == 1);
        return *report.violations.begin()->marker;
    };
    CHECK(markerOf(parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"))).items.empty());
    CHECK((markerOf(parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC", highUuid))).items == std::vector{qicad::Uuid(highUuid)}));
    const std::string nil = "00000000-0000-0000-0000-000000000000";
    CHECK((markerOf(parsed(track(0, 0, 10, "GND", nil) + track(0, 0.3, 10, "VCC", highUuid))).items == std::vector{qicad::Uuid(highUuid)}));
    // The report still has its items, all of them.
    const qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    CHECK(copper(board).violations.begin()->items.size() == 2);
}

TEST_CASE("design rules: legacy exclusions") {
    const std::string item = "00000000-0000-0000-0000-00000000000a";
    const std::string nil = "00000000-0000-0000-0000-000000000000";
    const std::string text = "clearance|1000|-2000|" + item + "|" + highUuid;

    // A string.
    const auto plain = drc::decodeExclusion(qicad::Json(text));
    REQUIRE(plain.has_value());
    CHECK(plain->marker.type == drc::MarkerType::Clearance);
    CHECK(plain->marker.xNanometres == 1000);
    CHECK(plain->marker.yNanometres == -2000);
    CHECK((plain->marker.items == std::vector{qicad::Uuid(item), qicad::Uuid(highUuid)}));
    CHECK(!plain->marker.layer);
    CHECK(!plain->comment);
    // An array of that and a comment, or none.
    const auto commented = drc::decodeExclusion(qicad::Json::array({text, "reviewed"}));
    REQUIRE(commented.has_value());
    CHECK(commented->comment == "reviewed");
    CHECK(commented->marker == plain->marker);
    CHECK(!drc::decodeExclusion(qicad::Json::array({text}))->comment);
    // No item is left out, and a layer is kept where its type has one.
    CHECK((drc::decodeExclusion(qicad::Json("clearance|0|0|" + item + "|" + nil))->marker.items == std::vector{qicad::Uuid(item)}));
    CHECK(drc::decodeExclusion(qicad::Json("clearance|0|0|" + item + "|"))->marker.items.size() == 1);
    CHECK(drc::decodeExclusion(qicad::Json("starved_thermal|0|0|" + item + "|" + nil + "|F.Cu"))->marker.layer == "BL_F_Cu");
    CHECK(drc::decodeExclusion(qicad::Json("starved_thermal|0|0|" + item + "|" + nil + "|In1.Cu"))->marker.layer == "BL_In1_Cu");
    CHECK(!drc::decodeExclusion(qicad::Json("unconnected_items|0|0|" + item + "|" + nil + "|F.Cu"))->marker.layer);
    CHECK(!drc::decodeExclusion(qicad::Json("clearance|0|0|" + item + "|" + nil + "|F.Cu"))->marker.layer);
    // An API name is no legacy spelling, nor is a layer there is no such thing as.
    CHECK(!drc::decodeExclusion(qicad::Json("unconnected_items|0|0|" + item + "|" + nil + "|BL_F_Cu")));
    CHECK(!drc::decodeExclusion(qicad::Json("unconnected_items|0|0|" + item + "|" + nil + "|No.Such")));
    CHECK(!drc::decodeExclusion(qicad::Json("clearance|0|0|" + item + "|" + nil + "|BL_F_Cu")));

    // Layer names are an enumeration, not a way of spelling.
    CHECK(drc::markerLayer("F.Cu") == "BL_F_Cu");
    CHECK(drc::markerLayer("In1.Cu") == "BL_In1_Cu");
    CHECK(drc::markerLayer("In30.Cu") == "BL_In30_Cu");
    CHECK(drc::markerLayer("Edge.Cuts") == "BL_Edge_Cuts");
    CHECK(drc::markerLayer("User.1") == "BL_User_1");
    CHECK(drc::markerLayer("User.45") == "BL_User_45");
    CHECK(!drc::markerLayer("In31.Cu"));
    CHECK(!drc::markerLayer("User.46"));
    CHECK(!drc::markerLayer("BL_F_Cu"));
    CHECK(!drc::markerLayer("Signals"));
    // So too for an object's layer.
    const auto objectWith = [](const std::string& layer) {
        return qicad::Json{{"marker", {{"error_type", "DRCET_UNCONNECTED_ITEMS"}, {"layer", layer}}}};
    };
    CHECK(drc::decodeExclusion(objectWith("BL_F_Cu"))->marker.layer == "BL_F_Cu");
    CHECK(!drc::decodeExclusion(objectWith("F.Cu")));
    // The whole vocabulary: each layer's name, and the sentinels, which no layer gives.
    for (const auto& [layer, name] : std::vector<std::pair<std::string, std::string>>{
             {"F.Cu", "BL_F_Cu"},           {"B.Cu", "BL_B_Cu"},           {"In15.Cu", "BL_In15_Cu"},     {"B.Adhes", "BL_B_Adhes"},
             {"F.Adhes", "BL_F_Adhes"},     {"B.Paste", "BL_B_Paste"},     {"F.Paste", "BL_F_Paste"},     {"B.SilkS", "BL_B_SilkS"},
             {"F.SilkS", "BL_F_SilkS"},     {"B.Mask", "BL_B_Mask"},       {"F.Mask", "BL_F_Mask"},       {"Dwgs.User", "BL_Dwgs_User"},
             {"Cmts.User", "BL_Cmts_User"}, {"Eco1.User", "BL_Eco1_User"}, {"Eco2.User", "BL_Eco2_User"}, {"Edge.Cuts", "BL_Edge_Cuts"},
             {"Margin", "BL_Margin"},       {"B.CrtYd", "BL_B_CrtYd"},     {"F.CrtYd", "BL_F_CrtYd"},     {"B.Fab", "BL_B_Fab"},
             {"F.Fab", "BL_F_Fab"},         {"Rescue", "BL_Rescue"},       {"User.20", "BL_User_20"}}) {
        CHECK(drc::markerLayer(layer) == name);
        CHECK(drc::decodeExclusion(objectWith(name))->marker.layer == name);
    }
    for (const std::string sentinel : {"BL_UNKNOWN", "BL_UNDEFINED", "BL_UNSELECTED"}) {
        CHECK(drc::decodeExclusion(objectWith(sentinel))->marker.layer == sentinel);
        CHECK(!drc::markerLayer(sentinel));
    }
    CHECK(!drc::decodeExclusion(objectWith("BL_No_Such")));

    // Aliases, and what no check is now.
    CHECK(drc::decodeExclusion(qicad::Json("hole_near_hole|0|0|" + item + "|"))->marker.type == drc::MarkerType::DrilledHolesTooClose);
    CHECK(drc::decodeExclusion(qicad::Json("zones_intersect|0|0|" + item + "|"))->marker.type == drc::MarkerType::ZonesIntersect);

    // What is not valid has no marker made up for it.
    for (const std::string& bad :
         {std::string("legacy string"), "clearance|1|2|" + item, "no_such_check|1|2|" + item + "|", "clearance|x|2|" + item + "|",
          "clearance|1|2.5|" + item + "|", std::string("clearance|1|2|not-a-uuid|"), "via_stitch_overlap|1|2|" + item + "|",
          "clearance|1|2|" + item + "||L|extra"}) {
        CHECK(!drc::decodeExclusion(qicad::Json(bad)));
    }
    CHECK(!drc::decodeExclusion(qicad::Json::array()));
    CHECK(!drc::decodeExclusion(qicad::Json::array({text, "comment", "third"})));
    CHECK(!drc::decodeExclusion(qicad::Json::array({text, 5})));
    CHECK(!drc::decodeExclusion(qicad::Json(5)));

    // Reading a project turns what is valid into objects, and keeps the rest.
    const qicad::Json entries = qicad::Json::array({text, qicad::Json::array({text, "reviewed"}), "legacy string", qicad::Json::array({"bad", "comment"})});
    const std::string settings = "{\"board\": {\"design_settings\": {\"drc_exclusions\": " + entries.dump() + "}}}";
    const qicad::Project p = project(settings);
    const qicad::Json& read = *p.boardSettings()->designSettings->drcExclusions;
    REQUIRE(read.size() == 4);
    CHECK(read[0]["marker"]["error_type"] == "DRCET_CLEARANCE");
    CHECK(read[0]["marker"]["position"]["x_nm"] == "1000");
    CHECK(!read[0].contains("comment"));
    CHECK(read[1]["comment"] == "reviewed");
    CHECK(read[2] == "legacy string");
    CHECK(read[3] == qicad::Json::array({"bad", "comment"}));
    // Written so, and read back the same.
    auto written = p.serialize();
    REQUIRE_OK(written);
    CHECK(project(*written).boardSettings()->designSettings->drcExclusions == read);
    // And what is left is warned of when it would be used.
    qicad::Environment environment;
    environment.project = &p;
    const qicad::Board board;
    const drc::RuleSet rules = board.designRules(environment, nullptr);
    CHECK(rules.exclusions.size() == 2);
    CHECK(rules.warnings.size() == 2);
}

TEST_CASE("design rules: reports are the same however the board is laid out") {
    const std::string a = padFootprint(5, 0, "GND");
    const std::string b = track(0, 0, 10, "VCC", lowUuid);
    const std::string c = track(0, 0.3, 10, "SIG", highUuid);
    const drc::Report first = copper(parsed(a + b + c));
    const drc::Report second = copper(parsed(a + b + c));
    CHECK(first.violations == second.violations);
    CHECK(first.violations.size() == 3);
    // By the markers, what is found does not depend on the order of the file.
    const drc::Report reordered = copper(parsed(c + b + a));
    std::vector<drc::Marker> markers;
    std::vector<drc::Marker> others;
    for (const auto& violation : first.violations) {
        markers.push_back(*violation.marker);
    }
    for (const auto& violation : reordered.violations) {
        others.push_back(*violation.marker);
    }
    std::ranges::sort(markers);
    std::ranges::sort(others);
    CHECK(markers == others);
    // Each entry says what is wrong once, whatever found it.
    CHECK(checksIn(first) == (std::vector{Check::ShortingItems, Check::ShortingItems, Check::Clearance}));
}

TEST_CASE("design rules: what is not checked yet is said so") {
    const qicad::Board board = parsed(track(0, 0, 10, "GND"));
    const qicad::Environment environment;
    const drc::Report report = checked(board, board.designRules(environment, nullptr), environment);
    CHECK(report.skipped.size() == drc::allChecks().size() - checksImplemented);
    CHECK(std::ranges::find(report.skipped, drc::SkippedCheck{Check::DuplicateFootprints, drc::Unavailability::NotImplemented}) != report.skipped.end());
    CHECK(std::ranges::find_if(report.skipped, [](const drc::SkippedCheck& skipped) { return skipped.check == Check::Clearance; }) == report.skipped.end());
    CHECK(std::ranges::find_if(report.skipped, [](const drc::SkippedCheck& skipped) { return skipped.check == Check::HoleClearance; }) == report.skipped.end());

    // With only those asked for, the rest is not mentioned.
    drc::RuleSet one = checking(board, environment, {Check::DuplicateFootprints});
    const drc::Report only = checked(board, one, environment);
    CHECK(only.skipped.size() == 1);
    CHECK(only.violations.empty());

    // Rules it cannot use are warned of.
    const qicad::CustomRules rules = rulesOf("(rule \"area\" (constraint clearance (min 3mm)) (condition \"A.intersectsArea('Keep')\"))");
    const drc::Report warned = checked(board, board.designRules(environment, &rules), environment);
    REQUIRE(warned.warnings.size() == 1);
    CHECK(warned.warnings[0].message.find("\"area\"") != std::string::npos);
}

TEST_CASE("design rules: progress") {
    std::string body;
    for (int i = 0; i < 100; ++i) {
        body += track(0, i * 0.3, 10, i % 2 == 0 ? "GND" : "VCC");
    }
    const qicad::Board board = parsed(body);
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    std::vector<std::pair<std::size_t, std::size_t>> seen;
    std::size_t lastViolations = 0;
    bool grew = true;
    std::promise<qicad::Result<drc::Report>> promise;
    auto arrived = promise.get_future();
    board.checkDesignRules(
        environment, nullptr, [&](qicad::Result<drc::Report> report) { promise.set_value(std::move(report)); },
        [&](const drc::Progress& progress) {
            seen.emplace_back(progress.checked, progress.total);
            grew = grew && progress.report.violations.size() >= lastViolations;
            lastViolations = progress.report.violations.size();
        });
    auto report = arrived.get();
    REQUIRE_OK(report);
    REQUIRE(!seen.empty());
    // The total is known from the first call and stands, and the last call has it all.
    CHECK(seen.front().first == 0);
    const std::size_t total = seen.front().second;
    CHECK(total > 0);
    for (std::size_t i = 0; i < seen.size(); ++i) {
        CHECK(seen[i].second == total);
        CHECK(i == 0 || seen[i].first >= seen[i - 1].first);
    }
    CHECK(seen.back().first == total);
    CHECK(grew);
    CHECK(lastViolations == report->violations.size());
    CHECK(incidentalAside(*report).violations.size() == 99);
}

TEST_CASE("design rules: a report knows if it still describes the board") {
    qicad::Board board = parsed(filledZone("GND") + via(5, 5, "VCC") + track(30, 0, 40, "SIG"));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const drc::Report report = copper(board, environment);
    CHECK(board.isCurrent(report));

    // Changing the fills it measured.
    REQUIRE_OK(board.setZoneFill(*board.zones(), {}));
    CHECK(!board.isCurrent(report));
    const drc::Report refilled = copper(board, environment);
    CHECK(refilled.violations.empty());
    CHECK(board.isCurrent(refilled));

    // An edit.
    REQUIRE_OK(board.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { REQUIRE_OK(change.removeItem(board.itemIds()[2])); }));
    CHECK(!board.isCurrent(refilled));
    CHECK(!board.isCurrent(drc::Report{}));
}

TEST_CASE("design rules: the job's report stands until the board changes") {
    qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    CHECK(board.designRuleReport() == nullptr);
    board.setStandardInputs(environment, nullptr);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    const auto report = board.designRuleReport();
    REQUIRE(report != nullptr);
    CHECK(incidentalAside(*report).violations.size() == 1);
    CHECK(report->measured == drc::MeasuredFills::Authoritative);

    REQUIRE_OK(board.transaction("Move", [&](qicad::Mutable<qicad::Board>& change) {
        qicad::board::SegmentItem moved{qicad::geo::RigidTransform{{0, 1}}, "F.Cu"};
        moved.end = qicad::Vector2d{10, 0};
        moved.width = 0.2;
        moved.net = qicad::NetName{"VCC"};
        REQUIRE_OK(change.replaceItem(board.itemIds()[1], moved));
    }));
    CHECK(board.designRuleReport() == nullptr);
    CHECK(!board.isCurrent(*report));
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    REQUIRE(board.designRuleReport() != nullptr);
    CHECK(incidentalAside(*board.designRuleReport()).violations.empty());

    // What it is made under changes it too.
    const qicad::CustomRules rules = rulesOf("(rule \"wide\" (constraint clearance (min 2mm)))");
    board.setStandardInputs(environment, &rules);
    CHECK(board.designRuleReport() == nullptr);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    REQUIRE(board.designRuleReport() != nullptr);
    CHECK(incidentalAside(*board.designRuleReport()).violations.size() == 1);
}

TEST_CASE("design rules: a request outlives its board") {
    std::promise<qicad::Result<drc::Report>> promise;
    auto arrived = promise.get_future();
    {
        qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
        const qicad::Project p = project();
        qicad::Environment environment;
        environment.project = &p;
        board.checkDesignRules(environment, nullptr, [&](qicad::Result<drc::Report> report) { promise.set_value(std::move(report)); });
    }
    auto report = arrived.get();
    REQUIRE_OK(report);
    CHECK(incidentalAside(*report).violations.size() == 1);
}

TEST_CASE("design rules: the full fixture can be checked") {
    auto board = qicad::Board::read(std::string(QICAD_TEST_DATA_DIR) + "/full.kicad_pcb");
    REQUIRE_OK(board);
    const qicad::Environment environment;
    const drc::Report report = checked(*board, board->designRules(environment, nullptr), environment);
    CHECK(report.skipped.size() == drc::allChecks().size() - checksImplemented);
    for (const auto& violation : report.violations) {
        CHECK(!drc::describe(violation, *board).empty());
    }
}

TEST_CASE("design rules: grouping violations") {
    // Between GND and VCC: on each side, the nets each way about, and a crossing. Then
    // between SIG and VCC.
    const qicad::Board board =
        parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC") + track(0, 20, 10, "VCC", "", "B.Cu") + track(0, 20.3, 10, "GND", "", "B.Cu") +
               track(0, 40, 10, "SIG") + track(0, 40.3, 10, "VCC") + upright(60, 0, 10, "GND") + track(55, 5, 65, "VCC"));
    const drc::Report report = copper(board);
    REQUIRE(report.violations.size() == 4);

    // Each violation knows its items' nets.
    for (const auto& violation : report.violations) {
        REQUIRE(violation.items.size() == 2);
        CHECK(!violation.items[0].net.empty());
        CHECK(violation.items[0].net != violation.items[1].net);
    }

    // By check and then nets, each violation once.
    const std::vector<drc::ViolationGroup> groups = drc::groupViolations(report);
    REQUIRE(groups.size() == 3);
    CHECK(groups[0].check == Check::TracksCrossing);
    CHECK((groups[0].nets == std::vector<std::string>{"GND", "VCC"}));
    CHECK(groups[0].violations.size() == 1);
    CHECK(groups[1].check == Check::Clearance);
    CHECK((groups[1].nets == std::vector<std::string>{"GND", "VCC"}));
    CHECK((groups[2].nets == std::vector<std::string>{"SIG", "VCC"}));
    CHECK(groups[2].violations.size() == 1);
    // Whatever the layer, in the report's order.
    REQUIRE(groups[1].violations.size() == 2);
    CHECK(groups[1].violations[0].locations[0].layer == "F.Cu");
    CHECK(groups[1].violations[1].locations[0].layer == "B.Cu");
    CHECK(near(groups[1].violations[0].locations[0].point.y(), 0.1));
    CHECK(near(groups[1].violations[1].locations[0].point.y(), 20.1));
    CHECK(drc::describe(groups[0]) == "Tracks crossing in GND and VCC");
    CHECK(drc::describe(groups[1]) == "Clearance violations in GND and VCC");

    // Nothing to group, and a netless item among them.
    CHECK(drc::groupViolations(drc::Report{}).empty());
    const auto netless = drc::groupViolations(copper(parsed(padFootprint(5, 0.75, "") + track(0, 0, 10, "VCC"))));
    REQUIRE(netless.size() == 1);
    CHECK((netless[0].nets == std::vector<std::string>{"", "VCC"}));
    CHECK(drc::describe(netless[0]) == "Clearance violation in (no net) and VCC");
    REQUIRE(netless[0].violations.size() == 1);
    CHECK(netless[0].violations[0].items[0].net.empty());

    // Severity is no part of a group: a rule makes one side's a warning.
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules rules = rulesOf("(rule \"back\" (layer \"B.Cu\") (severity warning) (constraint clearance (min 0.25mm)))");
    const drc::Report mixed = copper(board, environment, &rules);
    const auto mixedGroups = drc::groupViolations(mixed);
    REQUIRE(mixedGroups.size() == 3);
    REQUIRE(mixedGroups[1].violations.size() == 2);
    CHECK(mixedGroups[1].violations[0].severity == qicad::Severity::Error);
    CHECK(mixedGroups[1].violations[1].severity == qicad::Severity::Warning);

    // How a group is called: in the singular for one, and its nets shortened.
    const auto shown = [](Check check, std::vector<std::string> nets) {
        return drc::describe(drc::ViolationGroup{check, std::move(nets), {}});
    };
    CHECK(shown(Check::Clearance, {"/MCU/USB/Downstream 1{slash}D-", "/MCU/USB/Downstream 1{slash}D+"}) ==
          "Clearance violations in /MCU/USB/Downstream 1/{D-, D+}");
    CHECK(shown(Check::ShortingItems, {"A", "B"}) == "Short in A and B");
    CHECK(shown(Check::Clearance, {"A", "B", "C"}) == "Clearance violations in A, B and C");
    CHECK(shown(Check::Clearance, {"A"}) == "Clearance violations in A");
    CHECK(shown(Check::Clearance, {}) == "Clearance violations");
    CHECK(shown(Check::HoleClearance, {"A", "B"}) == "Hole clearance violations in A and B");
    CHECK(shown(Check::TrackWidth, {"A", "B"}) == "Track widths out of range in A and B");
    CHECK(shown(Check::CourtyardsOverlap, {}) == "Overlapping courtyards");
    CHECK(shown(Check::LengthOutOfRange, {"A", "B"}) == "length out of range in A and B");
    CHECK(drc::groupTitle(drc::ViolationGroup{Check::Clearance, {}, std::vector<drc::Violation>(1)}) == "Clearance violation");
    CHECK(drc::groupTitle(drc::ViolationGroup{Check::ShortingItems, {}, std::vector<drc::Violation>(1)}) == "Short");
    CHECK(drc::groupTitle(drc::ViolationGroup{Check::ShortingItems, {}, std::vector<drc::Violation>(2)}) == "Short");
    // Spellings stand for what they spell, but for what would break a line, or are none.
    CHECK(shown(Check::Clearance, {"a{backslash}b", "c{dblquote}{lt}{gt}{bar}{colon}"}) == "Clearance violations in a\\b and c\"<>|:");
    CHECK(shown(Check::Clearance, {"a{tab}b", "{return}", "{nonsense}"}) == "Clearance violations in a{tab}b, {return} and {nonsense}");
    // A name with a space is quoted where it stands in a list.
    CHECK(shown(Check::Clearance, {"Power Rail", "GND"}) == "Clearance violations in \"Power Rail\" and GND");
    CHECK(shown(Check::Clearance, {"/A/Power Rail", "/A/GND"}) == "Clearance violations in /A/{\"Power Rail\", GND}");

    // What nets share: up to a slash, and more than the first.
    const auto shortened = [](std::vector<std::string> nets) {
        return drc::shortenNets(nets);
    };
    CHECK(shortened({"/A/B", "/A/C/D"}).shared == "/A/");
    CHECK((shortened({"/A/B", "/A/C/D"}).names == std::vector<std::string>{"B", "C/D"}));
    CHECK(shortened({"/x/y", "/x/y/z"}).shared == "/x/");
    CHECK((shortened({"/x/y", "/x/y/z"}).names == std::vector<std::string>{"y", "y/z"}));
    CHECK(shortened({"/A", "/B"}).shared.empty());  // only the first slash
    CHECK((shortened({"/A", "/B"}).names == std::vector<std::string>{"/A", "/B"}));
    CHECK(shortened({"NET1", "NET2"}).shared.empty());  // no slash to stop at
    CHECK(shortened({"/same/net"}).shared.empty());     // nothing to share with
    CHECK((shortened({"", "/A/B"}).names == std::vector<std::string>{"", "/A/B"}));
    CHECK(shortened({"", "/A/B"}).shared.empty());
    CHECK(shortened({}).names.empty());
    // A shared path may run through a slash in a net's own name.
    CHECK(shortened({"/U/Port 1{slash}D+", "/U/Port 1{slash}D-"}).shared == "/U/Port 1/");
    // But it stops short of one inside brackets, which would split the brackets.
    CHECK(shortened({"/MCU/~{PSU/En}", "/MCU/~{PSU/Off}"}).shared == "/MCU/");
    CHECK((shortened({"/MCU/~{PSU/En}", "/MCU/~{PSU/Off}"}).names == std::vector<std::string>{"~{PSU/En}", "~{PSU/Off}"}));
    CHECK(shortened({"/~{A/B}", "/~{A/C}"}).shared.empty());
    CHECK(shortened({"Net-(U1/A-Pad1)", "Net-(U1/A-Pad2)"}).shared.empty());
    CHECK(shown(Check::Clearance, {"/MCU/~{PSU/En}", "/MCU/~{PSU/Off}"}) == "Clearance violations in /MCU/{~{PSU/En}, ~{PSU/Off}}");
    // Told how to show each, given what the board holds and what is left of it.
    const std::vector<std::string> decorated{"/A/x{slash}1", "/A/x{slash}2"};
    CHECK(drc::describeNets(decorated, [](const std::string& net, const std::string& name) { return "<" + net + "=" + name + ">"; }) ==
          "/A/x/{<" + decorated[0] + "=1>, <" + decorated[1] + "=2>}");
    const std::vector<std::string> withNone{"", "GND"};
    CHECK(drc::describeNets(withNone, [](const std::string&, const std::string& name) { return "<" + name + ">"; }) == "(no net) and <GND>");

    // What nets go by once seen in full: the last of a path, or as much as tells them apart.
    const auto leaves = [](std::vector<std::string> nets) {
        return drc::netLeaves(nets);
    };
    CHECK((leaves({"/MCU/DS_{1}/HV_Sync", "GND"}) == std::vector<std::string>{"HV_Sync", "GND"}));
    CHECK((leaves({"/USB/Port 1{slash}D+", "/USB/Port 1{slash}D-"}) == std::vector<std::string>{"D+", "D-"}));
    CHECK((leaves({"", "/A/B"}) == std::vector<std::string>{"", "B"}));
    CHECK((leaves({"/A/SDA", "/B/SDA", "/C/SCL"}) == std::vector<std::string>{"A/SDA", "B/SDA", "SCL"}));
    CHECK((leaves({"/X/A/SDA", "/Y/A/SDA"}) == std::vector<std::string>{"X/A/SDA", "Y/A/SDA"}));
    CHECK((leaves({"/MCU/GND", "GND"}) == std::vector<std::string>{"MCU/GND", "GND"}));
    CHECK((leaves({"/GND", "GND"}) == std::vector<std::string>{"/GND", "GND"}));
    // A slash inside brackets is part of a name, not of its path.
    CHECK((leaves({"/MCU/~{PSU/En}", "GND"}) == std::vector<std::string>{"~{PSU/En}", "GND"}));
    CHECK((leaves({"/MCU/~{PSU{slash}En}"}) == std::vector<std::string>{"~{PSU/En}"}));
    CHECK((leaves({"/A/x(1/2)", "/A/y[3/4]"}) == std::vector<std::string>{"x(1/2)", "y[3/4]"}));
    CHECK((leaves({"/A/~{x_{1/2}/y}/z"}) == std::vector<std::string>{"z"}));
    CHECK((leaves({"/A/~{x_{1/2}/y}"}) == std::vector<std::string>{"~{x_{1/2}/y}"}));
    CHECK((leaves({"/A/~{x/y}", "/B/~{x/y}"}) == std::vector<std::string>{"A/~{x/y}", "B/~{x/y}"}));
    CHECK((leaves({"/~{A/B}"}) == std::vector<std::string>{"~{A/B}"}));
    // A bracket left open keeps the rest whole; one closed too often is no bracket.
    CHECK((leaves({"/A/x(y/z"}) == std::vector<std::string>{"x(y/z"}));
    CHECK((leaves({"/A/x)y/z"}) == std::vector<std::string>{"z"}));
    // Only a hierarchical name is a path, and not all of one ends in a name.
    CHECK((leaves({"Net-(U1/A-Pad1)", "A{slash}B", "/A/"}) == std::vector<std::string>{"Net-(U1/A-Pad1)", "A/B", "/A/"}));
    // Those that cannot be told apart at all still give an answer.
    CHECK((leaves({"/A{slash}B", "/A/B"}) == std::vector<std::string>{"/A/B", "/A/B"}));
    CHECK(leaves({}).empty());

    // Figures to two places, or as many more as tell them apart, to the nanometre.
    const auto figures = [](double measured, double required) {
        drc::Measurement measurement;
        measurement.measured = measured;
        measurement.required = required;
        const drc::MeasurementText text = drc::measurementText(measurement);
        return text.measured + " " + text.required;
    };
    CHECK(figures(0.1, 0.2) == "0.1mm 0.2mm");
    CHECK(figures(0.1875, 0.2) == "0.19mm 0.2mm");
    CHECK(figures(0.145, 0.15) == "0.145mm 0.15mm");
    CHECK(figures(0.1996, 0.2) == "0.1996mm 0.2mm");
    CHECK(figures(0.1999995, 0.2) == "0.2mm 0.2mm");
    CHECK(figures(0.1, 1.0) == "0.1mm 1mm");
    CHECK(figures(0.104, 0.125) == "0.1mm 0.13mm");
    CHECK(figures(-0.1, 0.2) == "-0.1mm 0.2mm");
    CHECK(figures(0.0, 0.2) == "0mm 0.2mm");

    // Items by name, and what a measurement says.
    const drc::Violation& clearance = groups[1].violations[0];
    CHECK(drc::itemName(clearance.items[0], board) == "track");
    const drc::MeasurementText said = drc::measurementText(*clearance.measurement);
    CHECK(said.measured == "0.1mm");
    CHECK(said.required == "0.2mm");
    CHECK(said.source == "net class Default");
    const qicad::Board pads = parsed(padFootprint(5, 0.75, "GND") + track(0, 0, 10, "VCC"));
    const auto padded = drc::groupViolations(copper(pads));
    REQUIRE(padded.size() == 1);
    CHECK(drc::itemName(padded[0].violations[0].items[0], pads) == "pad 1 of U7");
    CHECK(drc::itemName(padded[0].violations[0].items[1], pads) == "track");
    // Those that only meet a fill have names too.
    const qicad::Board texts = parsed(filledZone("GND") + "(gr_text \"HI\" (at 7 7) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.1))))\n");
    const auto textGroups = drc::groupViolations(copper(texts));
    REQUIRE(textGroups.size() == 1);
    CHECK(drc::describe(textGroups[0].violations[0], texts).find("text \"HI\" (no net)") != std::string::npos);

    // In JSON, by position, under the names as the board holds them.
    const qicad::Json json = drc::encode(report, board);
    REQUIRE(json["groups"].size() == 3);
    const qicad::Json& group = json["groups"][1];
    CHECK(group["check"] == "clearance");
    CHECK(group["description"] == "Clearance violations in GND and VCC");
    REQUIRE(group["nets"].size() == 2);
    CHECK(group["nets"][0] == "GND");
    REQUIRE(group["violations"].size() == 2);
    const qicad::Json& member = json["violations"][group["violations"][1].get<std::size_t>()];
    CHECK(member["check"] == "clearance");
    CHECK(member["locations"][0]["layer"] == "B.Cu");
    CHECK(member["items"][0].contains("net"));
    const qicad::Board netlessBoard = parsed(padFootprint(5, 0.75, "") + track(0, 0, 10, "VCC"));
    const qicad::Json netlessJson = drc::encode(copper(netlessBoard), netlessBoard);
    CHECK(netlessJson["groups"][0]["nets"][0] == "");
}

TEST_CASE("design rules: text is named by what it shows") {
    /// What the check for text on the board's edge calls what it finds in `body`, in order.
    const auto named = [](const std::string& body, const qicad::Environment& environment = qicad::Environment{}) {
        const qicad::Board board = parsed(body);
        const drc::Report report = checked(board, checking(board, environment, {Check::TextOnEdgeCuts}), environment);
        std::vector<std::string> names;
        for (const auto& violation : report.violations) {
            REQUIRE(violation.items.size() == 1);
            names.push_back(drc::itemName(violation.items[0], board));
        }
        std::ranges::sort(names);
        return names;
    };
    const auto gr = [](const std::string& holding) { return "(gr_text \"" + holding + "\" (at 7 7) (layer \"Edge.Cuts\") (effects (font (size 1 1))))\n"; };
    const auto text = [&](const std::string& holding, const qicad::Environment& environment = qicad::Environment{}) {
        const std::vector<std::string> names = named(gr(holding), environment);
        REQUIRE(names.size() == 1);
        return names[0];
    };
    CHECK(text("I^{2}C SDA") == "text \"I^{2}C SDA\"");

    // Its variables expanded, as it is drawn, and any with no value left as they are.
    qicad::Environment variables;
    variables.textVariables = {{{"REV", "B"}, {"LONG", "Blah blah blah blah blah blah"}, {"LINES", "one\ntwo"}, {"A_VERY_LONG_VARIABLE_NAME", "short"}}};
    CHECK(text("rev ${REV}", variables) == "text \"rev B\"");
    CHECK(text("${NO_SUCH_VARIABLE}", variables) == "text \"${NO_SUCH_VARIABLE}\"");
    // What is cut is what it shows, not what is stored.
    CHECK(text("${LONG}", variables) == "text \"Blah blah blah blah...\"");
    CHECK(text("${LINES}", variables) == "text \"one...\"");
    CHECK(text("${A_VERY_LONG_VARIABLE_NAME}", variables) == "text \"short\"");

    // Too long, up to twenty characters and not the space after them.
    CHECK(text("12345678901234567890") == "text \"12345678901234567890\"");
    CHECK(text("123456789012345678901") == "text \"12345678901234567890...\"");
    std::string blahs = "Blah";
    for (int i = 0; i < 100; ++i) {
        blahs += " blah";
    }
    CHECK(text(blahs) == "text \"Blah blah blah blah...\"");
    // Characters, not bytes: twenty of two bytes each, and one more.
    std::string omegas;
    for (int i = 0; i < 20; ++i) {
        omegas += "\xCE\xA9";
    }
    CHECK(text(omegas) == "text \"" + omegas + "\"");
    CHECK(text(omegas + "\xCE\xA9") == "text \"" + omegas + "...\"");

    // Several lines, up to the end of the first, however short.
    CHECK(text("Blah blah blah blah\\nblah blah blah blah\\nblah blah blah blah") == "text \"Blah blah blah blah...\"");
    CHECK(text("A\\nB") == "text \"A...\"");
    CHECK(text("A \\r\\nB") == "text \"A...\"");
    // The space around it leaves nothing out.
    CHECK(text("  rev A\\n") == "text \"rev A\"");
    CHECK(text("\\n\\nrev A") == "text \"rev A\"");
    CHECK(text("") == "text \"\"");
    CHECK(text(" \\n ") == "text \"\"");

    // A text box, and in a footprint text and its fields, each with what it has to go on.
    CHECK(named("(gr_text_box \"box ${REV}\" (start 0 0) (end 5 5) (layer \"Edge.Cuts\") (effects (font (size 1 1))))\n", variables) ==
          (std::vector<std::string>{"text box \"box B\""}));
    CHECK(named("(footprint \"L:F\" (at 0 0) (layer \"F.Cu\")\n"
                "  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                "  (property \"Value\" \"10k\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                "  (property \"Part Code\" \"PC-${VALUE}\" (at 1 0) (layer \"Edge.Cuts\") (effects (font (size 1 1))))\n"
                "  (fp_text user \"on ${REFERENCE}\" (at 2 0) (layer \"Edge.Cuts\") (effects (font (size 1 1)))))\n") ==
          (std::vector<std::string>{"field Part Code \"PC-10k\" of U7", "text \"on U7\" of U7"}));

    // A table's cell says what it shows; the table has no text of its own.
    CHECK(named("(table (column_count 1) (layer \"Edge.Cuts\") (column_widths 10) (row_heights 5 5) (cells "
                "(table_cell \"at ${ADDR}\" (start 4 2) (end 14 7) (span 1 1) (layer \"Edge.Cuts\") (effects (font (size 1 1)))) "
                "(table_cell \"\" (start 4 7) (end 14 12) (span 1 1) (layer \"Edge.Cuts\") (effects (font (size 1 1))))))\n") ==
          (std::vector<std::string>{"cell 1 \"at A1\" of table", "cell 2 \"\" of table", "table"}));

    // In words the same, and in full for programs, with no environment needed to say it.
    const qicad::Board board = parsed(gr("rev ${REV}: ${LONG}"));
    const drc::Report report = checked(board, checking(board, variables, {Check::TextOnEdgeCuts}), variables);
    REQUIRE(report.violations.size() == 1);
    const drc::Violation& found = *report.violations.begin();
    CHECK(found.items[0].text == "rev B: Blah blah blah blah blah blah");
    CHECK(drc::describe(found, board).find("text \"rev B: Blah blah bla...\" (no net)") != std::string::npos);
    const qicad::Json json = drc::encode(report, board);
    CHECK(json["violations"][0]["items"][0]["name"] == "text \"rev B: Blah blah bla...\" (no net)");
    CHECK(json["violations"][0]["items"][0]["text"] == "rev B: Blah blah blah blah blah blah");

    // Nothing else has any.
    const qicad::Board tracks = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    const drc::Report clearance = copper(tracks);
    REQUIRE(clearance.violations.size() == 1);
    CHECK(clearance.violations.begin()->items[0].text.empty());
    CHECK(!drc::encode(clearance, tracks)["violations"][0]["items"][0].contains("text"));
}

TEST_CASE("design rules: layers are shown by the names the board gives them") {
    auto read = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal \"Bottom Copper\") (37 \"F.SilkS\" user \"F.Silkscreen\") (38 \"B.SilkS\" user \"\") (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\") (net 3 \"SIG\")\n" +
        track(0, 0, 10, "GND", "", "B.Cu") + track(0, 0.3, 10, "VCC", "", "B.Cu") + track(0, 20, 10, "GND") + track(0, 20.3, 10, "VCC") + farOutline + ")");
    REQUIRE_OK(read);
    const qicad::Board& board = *read;

    CHECK(drc::layerName("F.SilkS", board) == "F.Silkscreen");
    CHECK(drc::layerName("B.Cu", board) == "Bottom Copper");
    // With no display name, or an empty one, the canonical name; so too for what is no layer of the board.
    CHECK(drc::layerName("F.Cu", board) == "F.Cu");
    CHECK(drc::layerName("B.SilkS", board) == "B.SilkS");
    CHECK(drc::layerName("Inner", board) == "Inner");

    // In words, as one word; for programs, the canonical name.
    const drc::Report report = copper(board);
    const auto onLayer = [&](const std::string& layer) {
        const auto found = std::ranges::find_if(report.violations, [&](const drc::Violation& violation) { return drc::layersOf(violation) == std::vector<std::string>{layer}; });
        REQUIRE(found != report.violations.end());
        return found;
    };
    CHECK(drc::describe(*onLayer("B.Cu"), board).find(" on \"Bottom Copper\"") != std::string::npos);
    CHECK(drc::describe(*onLayer("F.Cu"), board).find(" on F.Cu") != std::string::npos);
    const qicad::Json json = drc::encode(report, board);
    const qicad::Json& back = json["violations"][static_cast<std::size_t>(onLayer("B.Cu") - report.violations.begin())];
    CHECK(back["locations"][0]["layer"] == "B.Cu");
    CHECK(back["description"].get<std::string>().find("Bottom Copper") != std::string::npos);
}

TEST_CASE("design rules: asking and waiting") {
    qicad::Board board = parsed(track(0, 0, 10, "GND") + track(0, 0.3, 10, "VCC"));
    const qicad::Project p = project();
    qicad::Environment environment;
    environment.project = &p;

    // The same as asking for it to arrive, but here.
    auto waited = board.checkDesignRulesAndWait(environment, nullptr);
    REQUIRE_OK(waited);
    CHECK(waited->violations == checked(board, board.designRules(environment, nullptr), environment).violations);
    CHECK(waited->measured == drc::MeasuredFills::Latest);
    CHECK(board.isCurrent(*waited));

    // Under any rules, with no environment; progress reported on this thread.
    const std::thread::id here = std::this_thread::get_id();
    bool told = false;
    bool onThisThread = true;
    auto own = board.checkDesignRulesAndWait(checking(board, environment, {Check::Clearance}), std::nullopt, [&](const drc::Progress&) {
        told = true;
        onThisThread = onThisThread && std::this_thread::get_id() == here;
    });
    REQUIRE_OK(own);
    CHECK(told);
    CHECK(onThisThread);
    CHECK(own->violations.size() == 1);

    // It works from its own copy, so what it made outlasts an edit, and knows it.
    REQUIRE_OK(board.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { REQUIRE_OK(change.removeItem(board.itemIds()[1])); }));
    CHECK(!board.isCurrent(*waited));
    CHECK(incidentalAside(*waited).violations.size() == 1);
}

TEST_CASE("design rules: a report's totals and JSON") {
    // An error, a warning by a rule, one ignored by a rule and one excluded by the project.
    const std::string body = track(0, 0, 10, "GND", lowUuid) + track(0, 0.3, 10, "VCC", highUuid) +  // error
                             track(0, 20, 10, "SIG") + track(0, 20.3, 10, "GND") +                   // warning
                             track(0, 40, 10, "SIG") + track(0, 40.3, 10, "VCC") +                   // ignored
                             track(0, 60, 10, "GND", "00000000-0000-0000-0000-000000000011") +       // excluded
                             track(0, 60.3, 10, "VCC", "00000000-0000-0000-0000-000000000012") + padFootprint(30, 0, "GND") + track(25, 0, 35, "VCC");
    const qicad::Board board = parsed(body);
    const std::string settings =
        R"({"board": {"design_settings": {"drc_exclusions": ["clearance|0|60100000|00000000-0000-0000-0000-000000000011|00000000-0000-0000-0000-000000000012"]}},
                                     "net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})";
    const qicad::Project p = project(settings);
    qicad::Environment environment;
    environment.project = &p;
    const qicad::CustomRules rules = rulesOf(
        "(rule \"warned\" (severity warning) (constraint clearance (min 0.25mm)) (condition \"A.NetName == 'SIG' && B.NetName == 'GND' || A.NetName == 'GND' "
        "&& B.NetName == 'SIG'\"))\n"
        "(rule \"ignored\" (severity ignore) (constraint clearance (min 0.25mm)) (condition \"A.NetName == 'SIG' && B.NetName == 'VCC' || A.NetName == 'VCC' "
        "&& B.NetName == 'SIG'\"))\n");
    auto all = board.checkDesignRulesAndWait(environment, &rules);
    REQUIRE_OK(all);
    const drc::Report report = incidentalAside(*all);
    CHECK((drc::totals(report) == drc::Totals{2, 1, 1, 1}));

    const qicad::Json json = drc::encode(report, board);
    CHECK(json["fills"] == "latest");
    CHECK(json["totals"]["errors"] == 2);
    CHECK(json["totals"]["warnings"] == 1);
    CHECK(json["totals"]["ignored"] == 1);
    CHECK(json["totals"]["excluded"] == 1);
    REQUIRE(json["violations"].size() == report.violations.size());
    CHECK(json["skipped"].size() == report.skipped.size());
    CHECK(json["skipped"][0]["reason"] == "needs_generated_data");
    CHECK(std::ranges::any_of(json["skipped"], [](const qicad::Json& entry) { return entry["reason"] == "not_implemented"; }));

    const auto findViolation = [&](const std::string& check, const std::string& severity) -> const qicad::Json* {
        for (const auto& entry : json["violations"]) {
            if (entry["check"] == check && entry["severity"] == severity && !entry.contains("exclusion")) {
                return &entry;
            }
        }
        return nullptr;
    };

    // A clearance, its measure and where that comes from.
    const qicad::Json* clearance = findViolation("clearance", "error");
    REQUIRE(clearance != nullptr);
    CHECK((*clearance)["description"].get<std::string>().find("Clearance violation") != std::string::npos);
    REQUIRE((*clearance)["items"].size() == 2);
    CHECK((*clearance)["items"][0]["uuid"] == lowUuid);
    CHECK((*clearance)["items"][0]["item"] == 0);
    CHECK(!(*clearance)["items"][0].contains("child"));
    CHECK((*clearance)["items"][0]["name"] == "track (net GND)");
    REQUIRE((*clearance)["locations"].size() == 2);
    CHECK((*clearance)["locations"][0]["item"] == 0);
    CHECK((*clearance)["locations"][0]["layer"] == "F.Cu");
    CHECK(near((*clearance)["locations"][0]["y"].get<double>(), 0.1));
    CHECK(near((*clearance)["measurement"]["measured"].get<double>(), 0.1));
    CHECK(near((*clearance)["measurement"]["required"].get<double>(), 0.2));
    CHECK((*clearance)["measurement"]["maximum"] == false);
    CHECK((*clearance)["measurement"]["unit"] == "mm");
    CHECK((*clearance)["measurement"]["source"]["kind"] == "net_class");
    CHECK((*clearance)["measurement"]["source"]["name"] == "Default");
    // A rule's name is its source.
    const qicad::Json* warned = findViolation("clearance", "warning");
    REQUIRE(warned != nullptr);
    CHECK((*warned)["measurement"]["source"]["kind"] == "rule");
    CHECK((*warned)["measurement"]["source"]["name"] == "warned");
    CHECK(findViolation("clearance", "ignore") != nullptr);

    // A short, its nets, a child's place, and the area it shares.
    const qicad::Json* short_ = findViolation("shorting_items", "error");
    REQUIRE(short_ != nullptr);
    CHECK(!short_->contains("measurement"));
    REQUIRE((*short_)["nets"].size() == 2);
    // Neither has a UUID, so they are in board order: the pad, then the track.
    CHECK((*short_)["nets"][0] == "GND");
    CHECK((*short_)["nets"][1] == "VCC");
    CHECK((*short_)["items"][0]["child"] == 1);
    CHECK((*short_)["items"][0]["name"].get<std::string>().find("pad 1 of U7") == 0);
    REQUIRE((*short_)["locations"].size() == 1);
    CHECK(!(*short_)["locations"][0].contains("item"));
    CHECK(near((*short_)["locations"][0]["region"]["area"].get<double>(), 0.2));
    CHECK(near((*short_)["locations"][0]["region"]["min"][0].get<double>(), 29.5));

    // A marker is what to add to a project to exclude a violation; that which did so is named.
    const auto decoded = drc::decodeExclusion(qicad::Json{{"marker", (*clearance)["marker"]}});
    REQUIRE(decoded.has_value());
    CHECK(decoded->marker.type == drc::MarkerType::Clearance);
    CHECK((decoded->marker.items == std::vector{qicad::Uuid(lowUuid), qicad::Uuid(highUuid)}));
    std::size_t excludedSeen = 0;
    for (const auto& entry : json["violations"]) {
        if (entry.contains("exclusion")) {
            ++excludedSeen;
            CHECK(entry["exclusion"]["marker"] == entry["marker"]);
        }
    }
    CHECK(excludedSeen == 1);

    // A fill's part, and what could not be taken into account.
    const qicad::CustomRules unusable = rulesOf("(rule \"area\" (constraint clearance (min 3mm)) (condition \"A.intersectsArea('Keep')\"))");
    const qicad::Board filled = parsed(filledZone("GND") + upright(20.25, 0, 5, "VCC"));
    auto withFill = filled.checkDesignRulesAndWait(environment, &unusable);
    REQUIRE_OK(withFill);
    const qicad::Json fillJson = drc::encode(incidentalAside(*withFill), filled);
    REQUIRE(fillJson["violations"].size() == 1);
    const qicad::Json& fillItems = fillJson["violations"][0]["items"];
    CHECK((fillItems[0].contains("fill_part") ? fillItems[0] : fillItems[1])["fill_part"] == 0);
    REQUIRE(fillJson["warnings"].size() == 1);
    CHECK(fillJson["warnings"][0].get<std::string>().find("\"area\"") != std::string::npos);
}

TEST_CASE("geometry: measuring one shape against another") {
    using qicad::Point2d;
    using qicad::geo::BRep2d;
    const auto least = [](const BRep2d& a, const BRep2d& b, double within) {
        std::optional<BRep2d::Approach> best;
        const BRep2d::Measure measure(a);
        measure.forEachApproach(b, within, [&](const BRep2d::Approach& approach) {
            if (!best || approach.distance < best->distance) {
                best = approach;
            }
        });
        return best;
    };
    const auto stroke = [](double x0, double y0, double x1, double y1, double width) {
        return qicad::geo::Line2d{Point2d{x0, y0}, Point2d{x1, y1}}.strokeBrep(width);
    };

    // Between straight sides.
    const auto sides = least(stroke(0, 0, 10, 0, 0.2), stroke(0, 1, 10, 1, 0.2), 1.0);
    REQUIRE(sides.has_value());
    CHECK(near(sides->distance, 0.8));
    CHECK(near(sides->here.y(), 0.1));
    CHECK(near(sides->there.y(), 0.9));
    // Round ends, which is where an arc's own point comes in.
    const auto ends = least(stroke(0, 0, 10, 0, 0.2), stroke(11, 0, 20, 0, 0.2), 1.0);
    REQUIRE(ends.has_value());
    CHECK(near(ends->distance, 0.8));
    CHECK(near(ends->here.x(), 10.1));
    CHECK(near(ends->there.x(), 10.9));
    // Too far to be looked for.
    CHECK(!least(stroke(0, 0, 10, 0, 0.2), stroke(0, 5, 10, 5, 0.2), 1.0));
    // Crossing, they come to nothing.
    const auto crossing = least(stroke(0, 0, 10, 0, 0.2), stroke(5, -5, 5, 5, 0.2), 1.0);
    REQUIRE(crossing.has_value());
    CHECK(crossing->distance < 1e-9);

    // Curves other than lines and arcs: a square to an ellipse, flat side on.
    BRep2d ellipse;
    const qicad::geo::EllipseArc<double> whole{
        Point2d{0, 0}, qicad::Vector2d{3.0, 1.0}, qicad::Angled::radians(0), qicad::Angled::radians(0), qicad::Angled::radians(2 * 3.14159265358979323846)};
    ellipse.loops.push_back({{BRep2d::Edge{whole}}});
    const auto curved = least(ellipse, stroke(-5, 2, 5, 2, 0.2), 2.0);
    REQUIRE(curved.has_value());
    CHECK(std::abs(curved->distance - 0.9) < 1e-4);
    CHECK(std::abs(curved->here.x()) < 1e-2);

    // A Measure counts windings as the shape does, however many edges it has.
    std::vector<qicad::Vector2d> corners;
    BRep2d many;
    {
        BRep2d::Loop loop;
        const int count = 200;
        for (int i = 0; i < count; ++i) {
            const double a = 2 * 3.14159265358979323846 * i / count;
            const double b = 2 * 3.14159265358979323846 * (i + 1) / count;
            loop.edges.emplace_back(qicad::geo::Line2d{Point2d{10 * std::cos(a), 10 * std::sin(a)}, Point2d{10 * std::cos(b), 10 * std::sin(b)}});
        }
        many.loops.push_back(std::move(loop));
    }
    const BRep2d::Measure measure(many);
    for (const auto& point : {Point2d{0, 0}, Point2d{9, 0}, Point2d{11, 0}, Point2d{-9, 1}, Point2d{0, 12}, Point2d{-20, -20}}) {
        CHECK(measure.windingAt(point) == many.windingAt(point));
    }
    const auto round = least(many, stroke(-5, 11, 5, 11, 0.2), 2.0);
    REQUIRE(round.has_value());
    CHECK(std::abs(round->distance - 0.9) < 1e-2);
}

TEST_CASE("geometry: a loop simplified is closed where two arcs end a little apart") {
    using qicad::geo::Angled;
    using qicad::geo::Arc2d;
    using qicad::geo::BRep2d;
    using qicad::geo::Line2d;
    // A quarter circle of radius 1 about (100, 100) ending at (101, 100), then an arc of
    // radius 1.5 about (99.5, 100), the circles touching there, and a line back.  The second
    // starts 2 nm above where the first ends, as where arcs on circles touching each other
    // are cut, each a little apart.  Simplified at 5 nm, which takes the gap for closed,
    // the loop must still be closed at the finer tolerance it is measured at by default.
    const Arc2d first{qicad::Point2d{100, 100}, 1, Angled::degrees(90), Angled::degrees(-90)};
    const Arc2d second{qicad::Point2d{99.5, 100.000002}, 1.5, Angled::degrees(0), Angled::degrees(-60)};
    BRep2d shape;
    shape.loops.push_back({{first, second, Line2d{second.endPoint(), first.startPoint()}}});
    const BRep2d simplified = shape.simplified(5e-6);
    // A point inside, whose ray to the right passes between where the arcs end, winds as
    // one well inside does; past them, not at all.
    const int within = simplified.windingAt(qicad::Point2d{100.5, 99.5});
    CHECK(within != 0);
    const qicad::Point2d inside{100.5, 100.000001};
    CHECK(simplified.windingAt(inside) == within);
    CHECK(BRep2d::Measure(simplified).windingAt(inside) == within);
    CHECK(simplified.windingAt(qicad::Point2d{102, 100.000001}) == 0);
}

TEST_CASE("geometry: a union keeps one piece of a line all but along an arc, not both") {
    using qicad::geo::Angled;
    using qicad::geo::Arc2d;
    using qicad::geo::BRep2d;
    using qicad::geo::Line2d;
    using qicad::Point2d;
    // Clearances round five track pieces from a board, and a disc far off that sets the
    // tolerance.  The first track's edge runs within 1e-11 mm of the last shape's arc between two
    // places 9 µm apart where it crosses it, leaving a scrap of the line along the arc.
    const auto arc = [](double x, double y, double radius, double start, double sweep) { return Arc2d{Point2d{x, y}, radius, Angled::radians(start), Angled::radians(sweep)}; };
    const auto line = [](double x0, double y0, double x1, double y1) { return Line2d{Point2d{x0, y0}, Point2d{x1, y1}}; };
    std::vector<BRep2d> shapes(6);
    shapes[0].loops.push_back({{arc(200.43211700000001, 67.018613999999999, 0.4, 0, 6.2831853071795862)}});
    shapes[1].loops.push_back({{line(153.7569671791008, 56.985479842115495, 153.6463881791008, 57.087973842115495),
                                arc(153.45264900000001, 56.878951999999998, 0.285, 0.82332471006633523, 3.1415926535897931),
                                line(153.25890982089922, 56.669930157884501, 153.36948882089922, 56.567436157884501),
                                arc(153.56322800000001, 56.776457999999998, 0.285, -2.3182679435234581, 3.1415926535897931)}});
    shapes[2].loops.push_back({{line(157.11329823295131, 56.483677241115522, 157.09816723295131, 56.498080241115517),
                                arc(156.901669, 56.291649999999997, 0.285, 0.81004272929815058, 3.1415926535897931),
                                line(156.70517076704868, 56.085219758884477, 156.72030176704868, 56.070816758884483),
                                arc(156.91679999999999, 56.277247000000003, 0.285, -2.3315499242916427, 3.1415926535897931)}});
    shapes[3].loops.push_back({{line(153.76824143263798, 56.974495432638371, 153.76475343263797, 56.977983432638368),
                                arc(153.56322800000001, 56.776457999999998, 0.285, 0.78539816339846691, 3.1415926535897931),
                                line(153.36170256736204, 56.574932567361628, 153.36519056736205, 56.571444567361631),
                                arc(153.56671600000001, 56.772970000000001, 0.285, -2.3561944901913265, 3.1415926535897931)}});
    shapes[4].loops.push_back({{line(156.816418, 56.624504999999999, 154.613193, 56.624504999999999),
                                arc(154.613193, 56.339505000000003, 0.285, 1.5707963267948966, 3.1415926535897931),
                                line(154.613193, 56.054505000000006, 156.816418, 56.054505000000006),
                                arc(156.816418, 56.339505000000003, 0.285, -1.5707963267948966, 3.1415926535897931)}});
    shapes[5].loops.push_back({{arc(154.61319407438367, 57.819449478088863, 1.7649444780892496, -2.3561938195121384, 0.78539676675509185),
                                arc(154.613193, 56.339505000000003, 0.285, -1.5707970527570465, 3.1415926535897931),
                                arc(154.61319407438367, 57.819449478088863, 1.1949444780892493, -1.5707970527570465, -0.78539676675509185),
                                arc(153.56671600000001, 56.772970000000001, 0.285, 0.78539883407765487, 3.1415926535897931)}});
    // One loop round the five, as uniting them one at a time gives, the disc apart.
    const BRep2d all = BRep2d::united(std::span<const BRep2d>(shapes));
    REQUIRE(all.loops.size() == 2);
    for (const auto& loop : all.loops) {
        CHECK(loop.signedArea() > 0.0);
    }
    const BRep2d oneByOne = shapes[0].united(shapes[1]).united(shapes[2]).united(shapes[3]).united(shapes[4]).united(shapes[5]);
    CHECK(std::abs(all.signedArea() - oneByOne.signedArea()) < 1e-5);
    // At any tolerance it might be given.
    const std::span<const BRep2d> five(shapes.data() + 1, 5);
    for (const double tolerance : {1e-8, 1e-7, 2e-7, 1e-6}) {
        const BRep2d some = BRep2d::united(five, tolerance);
        CHECK(some.loops.size() == 1);
        CHECK(std::abs(some.signedArea() - 2.329274) < 1e-5);
    }
}

TEST_CASE("geometry: the least grid point of a region") {
    using qicad::Point2d;
    using qicad::geo::BRep2d;
    const auto square = [](double x0, double y0, double x1, double y1) {
        BRep2d out;
        BRep2d::Loop loop;
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{x0, y0}, Point2d{x1, y0}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{x1, y0}, Point2d{x1, y1}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{x1, y1}, Point2d{x0, y1}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{x0, y1}, Point2d{x0, y0}});
        out.loops.push_back(std::move(loop));
        return out;
    };
    // A corner on the grid.
    const auto corner = square(1, 2, 3, 4).leastGridPoint(1.0);
    REQUIRE(corner.has_value());
    CHECK(*corner == (Point2d{1, 2}));
    // Off it: the next column, and the next row up, inside.
    const auto off = square(0.5, 0.5, 3, 3).leastGridPoint(1.0);
    REQUIRE(off.has_value());
    CHECK(*off == (Point2d{1, 1}));
    // A diamond's least column has only its tip, on the grid.
    BRep2d diamond;
    {
        BRep2d::Loop loop;
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{0, 0.5}, Point2d{2, -1}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{2, -1}, Point2d{4, 0.5}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{4, 0.5}, Point2d{2, 2}});
        loop.edges.emplace_back(qicad::geo::Line2d{Point2d{2, 2}, Point2d{0, 0.5}});
        diamond.loops.push_back(std::move(loop));
    }
    const auto tip = diamond.leastGridPoint(1.0);
    REQUIRE(tip.has_value());
    CHECK(*tip == (Point2d{1, 0}));
    // Thinner than the grid: nothing to find.
    CHECK(!square(0.25, 0.25, 0.75, 0.75).leastGridPoint(1.0));
    CHECK(!BRep2d{}.leastGridPoint(1.0));
    // A whole region's least point is unaffected by what is cut out above it.
    const auto holed = square(0, 0, 10, 10).subtracted(square(0.5, 0.5, 9.5, 9.5)).leastGridPoint(1.0);
    REQUIRE(holed.has_value());
    CHECK(*holed == (Point2d{0, 0}));
}

TEST_CASE("geometry: flattening a shape without adding to it") {
    using qicad::Point2d;
    using qicad::geo::BRep2d;
    const auto loopOf = [](const qicad::geo::Arc2d& arc) {
        BRep2d out;
        out.loops.push_back({{BRep2d::Edge{arc}}});
        return out;
    };
    constexpr double tolerance = 0.005;
    constexpr double turn = 2 * 3.14159265358979323846;
    const auto distanceFromCentre = [](const BRep2d& flat, double& least, double& most) {
        least = 1e9;
        most = 0;
        for (const auto& edge : flat.loops[0].edges) {
            const auto& line = std::get<qicad::geo::Line2d>(edge);
            const Point2d middle = (line.start + line.end) * 0.5;
            for (const Point2d& point : {line.start, middle}) {
                const double radius = point.magnitude();
                least = std::min(least, radius);
                most = std::max(most, radius);
            }
        }
    };
    // A plate with a round hole: lines round the hole stay outside the circle, so
    // the plate stays out of it, and within the tolerance of it.
    BRep2d plate;
    {
        BRep2d::Loop outer;
        outer.edges.emplace_back(qicad::geo::Line2d{Point2d{-10, -10}, Point2d{10, -10}});
        outer.edges.emplace_back(qicad::geo::Line2d{Point2d{10, -10}, Point2d{10, 10}});
        outer.edges.emplace_back(qicad::geo::Line2d{Point2d{10, 10}, Point2d{-10, 10}});
        outer.edges.emplace_back(qicad::geo::Line2d{Point2d{-10, 10}, Point2d{-10, -10}});
        plate.loops.push_back(std::move(outer));
        plate.loops.push_back(loopOf(qicad::geo::Arc2d{Point2d{0, 0}, 2.0, qicad::Angled::radians(0), qicad::Angled::radians(-turn)}).loops[0]);
    }
    const BRep2d within = plate.flattenedWithin(tolerance);
    BRep2d hole;
    hole.loops.push_back(within.loops[1]);
    double least = 0;
    double most = 0;
    distanceFromCentre(hole, least, most);
    CHECK(least >= 2.0 - 1e-12);
    CHECK(most <= 2.0 + tolerance + 1e-12);
    // Where plain flattening's chords reach into the hole.
    BRep2d chords;
    chords.loops.push_back(plate.flattened(tolerance).loops[1]);
    distanceFromCentre(chords, least, most);
    CHECK(least < 2.0 - tolerance / 2);

    // The loop still closes, starting and ending as the arc did.
    CHECK(BRep2d::startPoint(hole.loops[0].edges.front()) == Point2d(2, 0));
    CHECK(hole.closed(1e-9));
    // An arc bulging out of the shape is flattened as ever: its chords add nothing.
    const BRep2d disc = loopOf(qicad::geo::Arc2d{Point2d{0, 0}, 2.0, qicad::Angled::radians(0), qicad::Angled::radians(turn)});
    CHECK(disc.flattenedWithin(tolerance) == disc.flattened(tolerance));
    // A shape turned the other way holds it on the other side.
    const BRep2d backward = loopOf(qicad::geo::Arc2d{Point2d{0, 0}, 2.0, qicad::Angled::radians(0), qicad::Angled::radians(-turn)});
    CHECK(backward.flattenedWithin(tolerance) == backward.flattened(tolerance));
    // Lines are lines, and no tolerance leaves it as it is.
    CHECK(plate.flattenedWithin(0) == plate);
}

TEST_CASE("design rules: a track's width is put down to its net class's rule, the board's minimum broken") {
    // A 0.2 mm track under the board's 0.3: GND's class sets no width, so Default's rule is selected.
    const qicad::Project p = project(R"({"board": {"design_settings": {"rules": {"min_track_width": 0.3}}},
        "net_settings": {"classes": [{"name": "Default", "priority": 2147483647, "track_width": 0.25}, {"name": "Ground", "priority": 1}],
                         "netclass_assignments": {"GND": ["Ground"]}}})");
    qicad::Environment environment;
    environment.project = &p;
    const auto widthOf = [&](const std::string& net) {
        const qicad::Board board = parsed(track(0, 0, 5, net));
        const drc::Report report = checked(board, checking(board, environment, {Check::TrackWidth}), environment);
        REQUIRE(report.violations.size() == 1);
        return *report.violations.begin()->measurement;
    };
    const drc::Measurement grounded = widthOf("GND");
    CHECK(grounded.source.kind == drc::RequirementSource::Kind::Project);
    CHECK((grounded.rule == drc::RequirementSource{drc::RequirementSource::Kind::NetClass, "Default"}));
}
