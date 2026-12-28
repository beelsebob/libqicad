/// @file
/// Checking footprints' courtyards: whether each footprint has one, whether it is one, whether
/// two overlap, and the holes of other footprints inside one.
#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// The courtyard layers, front then back.
        const std::array<std::string, 2> courtyardLayers{"F.CrtYd", "B.CrtYd"};

        /// How far KiCad shrinks a courtyard before testing it (drc::KiCadQuirk::CourtyardInset).
        constexpr double kicadCourtyardInset = 0.005;

        /// What a footprint's courtyard on one side is, as a check compares it.
        struct Courtyard {
            /// The footprint, a top-level item.
            board::ItemReference footprint;
            Uuid uuid;
            LayerItem body;
        };

        /// One thing wrong with a footprint's courtyard on one side.
        struct Malformed {
            std::size_t footprint = 0;
            std::size_t side = 0;
            OutlineFault fault;
        };

        /// A pad's hole and a footprint whose courtyard it may be in: by side, the position
        /// of that courtyard among the closed regions of those there.
        struct HoleNearCourtyard {
            board::ItemReference pad;
            std::size_t footprint = 0;
            std::array<std::optional<std::size_t>, 2> courtyards{};
        };

        /// The check a pad's hole inside another's courtyard breaks, if it has a hole.
        std::optional<Check> holeCheckOf(const board::PadItem& pad) {
            if (!pad.drill) {
                return std::nullopt;
            }
            if (pad.type == board::PadType::ThroughHole) {
                return Check::PthInsideCourtyard;
            }
            if (pad.type == board::PadType::NonPlatedThroughHole) {
                return Check::NpthInsideCourtyard;
            }
            return std::nullopt;
        }

        const board::PadItem* padAt(const Board& board, const board::ItemReference& reference) {
            if (!reference.child) {
                return nullptr;
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&board.items()[reference.item]);
            return footprint ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*reference.child]) : nullptr;
        }

        /// `shape` as one of a pair is measured, with a Measure if it has many edges.
        LayerItem bodyOf(BRep2d shape) {
            LayerItem out = holeItem(std::move(shape));
            if (out.edges >= manyEdges) {
                out.measure.emplace(out.shape);
            }
            return out;
        }

        bool exempt(const board::FootprintInstanceItem& footprint) {
            return std::ranges::find(footprint.footprint.attributes, "allow_missing_courtyard") != footprint.footprint.attributes.end();
        }

    }  // namespace

    /// What the checks hold while they run.
    struct CourtyardChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        /// By side: each footprint's whole courtyard there, if it has one with nothing wrong,
        /// and the pairs of them near enough to compare.
        std::array<std::vector<Courtyard>, 2> courtyards;
        std::array<std::vector<std::pair<std::size_t, std::size_t>>, 2> pairs;
        /// The footprints with no valid courtyard on either side and nothing malformed, and
        /// what is wrong with the rest.
        std::vector<std::size_t> missing;
        std::vector<Malformed> malformed;
        /// By side: what each footprint's closed loops there enclose, whatever is wrong with
        /// the rest, which the holes are compared with; and the holes near one, with each
        /// pad's primary drill.
        std::array<std::vector<Courtyard>, 2> closedRegions;
        std::vector<HoleNearCourtyard> holes;
        std::map<board::ItemReference, LayerItem> drills;
        std::size_t footprints = 0;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// Adds a violation if two footprints' courtyards on a side overlap, or come nearer
        /// than a `courtyard_clearance` rule allows.
        void compare(std::size_t side, const std::pair<std::size_t, std::size_t>& pair, std::vector<drc::Violation>& found) const {
            const std::string& layer = courtyardLayers[side];
            const Courtyard* first = &courtyards[side][pair.first];
            const Courtyard* second = &courtyards[side][pair.second];
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::CourtyardClearance, first->footprint, second->footprint, layer);
            const Requirement requirement = bounds.min ? requirementOf(*bounds.min) : Requirement{0.0, {SourceKind::BuiltIn, {}}};
            // A negative clearance permits overlap, and an ignored one is no comparison.
            if (requirement.value < 0.0 || requirement.severity == customRules::Severity::Ignore) {
                return;
            }
            // The marker's order: UUIDs ascending, or failing that, as on the board.
            if (std::tie(first->uuid, first->footprint) > std::tie(second->uuid, second->footprint)) {
                std::swap(first, second);
            }
            const double required = quantized(requirement.value);
            std::optional<Separation> apart;
            if (required > 0.0) {
                if (gapBetween(first->body.box, second->body.box) >= required) {
                    return;
                }
                apart = separationOf(first->body, second->body, required);
                // Exactly its distance passes, with no epsilon, and no less.
                if (!apart || apart->distance >= required - arithmeticNoise) {
                    return;
                }
            } else {
                // Nothing required: only area shared, a touch passing.
                std::optional<BRep2d> overlap = overlapOf(first->body, second->body);
                if (!overlap) {
                    return;
                }
                const auto least = overlap->leastGridPoint(nanometre);
                const Point2d point = least ? *least : overlap->boundingBox().start;
                apart = Separation{0.0, point, point, true, std::move(overlap)};
            }
            const Reporting reporting = reportingOf(inputs, Check::CourtyardsOverlap, requirement.severity);
            drc::Violation violation = pairViolation(inputs.board, Check::CourtyardsOverlap, reporting.severity, {first->footprint, first->uuid, apart->first},
                                                     {second->footprint, second->uuid, apart->second}, apart->first, layer);
            if (apart->contact) {
                violation.locations = {drc::Location{std::nullopt, apart->first, layer, apart->overlap}};
            }
            // Nothing required, there is nothing to measure by.
            if (required > 0.0) {
                violation.measurement = drc::Measurement{apart->distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            } else {
                violation.source = requirement.source;
            }
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Adds a violation if a pad's hole touches or overlaps another footprint's courtyard:
        /// on the front's, if it is in both.
        void compare(const HoleNearCourtyard& near, std::vector<drc::Violation>& found) const {
            const board::PadItem* pad = padAt(inputs.board, near.pad);
            const auto drill = drills.find(near.pad);
            if (!pad || drill == drills.end()) {
                return;
            }
            const Check check = *holeCheckOf(*pad);
            for (std::size_t side = 0; side < 2; ++side) {
                if (!near.courtyards[side]) {
                    continue;
                }
                const Courtyard& courtyard = closedRegions[side][*near.courtyards[side]];
                // A touch is as much a collision as an overlap.
                if (!touching(drill->second, courtyard.body)) {
                    continue;
                }
                const Point2d point = positionOn(inputs.board, near.pad);
                const std::string& layer = courtyardLayers[side];
                const Reporting reporting = reportingOf(inputs, check, std::nullopt);
                // The pad and then the footprint, as fixed roles, at the pad.
                drc::Violation violation = pairViolation(inputs.board, check, reporting.severity, {near.pad, uuidOf(inputs.board, near.pad), point, drc::Hole{}},
                                                         {courtyard.footprint, courtyard.uuid, point}, point, layer);
                violation.locations = {drc::Location{std::nullopt, point, layer, sharedArea(drill->second, courtyard.body)}};
                finish(inputs, std::move(violation), reporting.excluded, found);
                return;
            }
        }

        /// Reports the footprints with no courtyard.
        void reportMissing(std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::MissingCourtyard, std::nullopt);
            for (const std::size_t footprint : missing) {
                const board::ItemReference reference{footprint, std::nullopt};
                drc::Violation violation =
                    itemViolation(inputs.board, Check::MissingCourtyard, reporting.severity, {reference, uuidOf(inputs.board, reference), positionOn(inputs.board, reference)});
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }

        /// Reports each thing wrong with a courtyard, as one with the board's outline is: the
        /// footprint alone, at the fault, on the courtyard layer.
        void reportMalformed(std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::MalformedCourtyard, std::nullopt);
            for (const Malformed& one : malformed) {
                const board::ItemReference reference{one.footprint, std::nullopt};
                const std::string& layer = courtyardLayers[one.side];
                // With no shape to go by, at the footprint.
                const Point2d marker = one.fault.cuts.empty() ? positionOn(inputs.board, reference) : one.fault.marker;
                drc::Violation violation = itemViolation(inputs.board, Check::MalformedCourtyard, reporting.severity, {reference, uuidOf(inputs.board, reference), marker});
                violation.locations.clear();
                for (const Point2d& point : one.fault.points) {
                    violation.locations.push_back({0, point, layer, std::nullopt});
                }
                if (violation.locations.empty()) {
                    violation.locations.push_back({0, marker, layer, std::nullopt});
                }
                violation.detail = drc::OutlineProblem{one.fault.condition};
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }
    };

    bool CourtyardChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::CourtyardsOverlap:
            case Check::MalformedCourtyard:
            case Check::MissingCourtyard:
            case Check::PthInsideCourtyard:
            case Check::NpthInsideCourtyard:
                return true;
            default:
                return false;
        }
    }

    CourtyardChecks::CourtyardChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        const bool overlap = data.runs(Check::CourtyardsOverlap);
        const bool holes = !stack.empty() && (data.runs(Check::PthInsideCourtyard) || data.runs(Check::NpthInsideCourtyard));
        if (!overlap && !holes && !data.runs(Check::MalformedCourtyard) && !data.runs(Check::MissingCourtyard)) {
            return;
        }

        // Each footprint's courtyard on each side, made as the board's outline is.
        const auto& items = board.items();
        std::vector<std::size_t> footprints;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (qicad::holdsAlternative<board::FootprintInstanceItem>(items[i])) {
                footprints.push_back(i);
            }
        }
        data.footprints = footprints.size();
        struct Found {
            std::array<BoardOutline, 2> outlines;
        };
        std::vector<Found> found(footprints.size());
        threadPool().forEach(footprints.size(), [&](std::size_t k) {
            const auto& footprint = qicad::get<board::FootprintInstanceItem>(items[footprints[k]]);
            for (std::size_t side = 0; side < 2; ++side) {
                const std::vector<EdgeCut> cuts = courtyardCuts(footprint, footprints[k], courtyardLayers[side]);
                if (!cuts.empty()) {
                    found[k].outlines[side] = boardOutline(cuts, courtyardJoinGap);
                }
            }
        });
        // *Shrunk as KiCad shrinks it, where the rules ask for that defect of KiCad's.
        const bool inset = inputs.rules.kicadQuirks.contains(drc::KiCadQuirk::CourtyardInset);
        const auto tested = [&](BRep2d region) { return inset ? region.expanded(-kicadCourtyardInset, BRep2d::Join::square) : region; };
        for (std::size_t k = 0; k < footprints.size(); ++k) {
            const board::ItemReference reference{footprints[k], std::nullopt};
            const Uuid uuid = uuidOf(board, reference);
            const auto& footprint = qicad::get<board::FootprintInstanceItem>(items[footprints[k]]);
            // A courtyard with nothing that closes is none, unless it is malformed, which says so instead.
            const auto none = [](const BoardOutline& outline) { return outline.region.loops.empty() && outline.faults.empty(); };
            if (none(found[k].outlines[0]) && none(found[k].outlines[1]) && !exempt(footprint)) {
                data.missing.push_back(footprints[k]);
            }
            for (std::size_t side = 0; side < 2; ++side) {
                BoardOutline& outline = found[k].outlines[side];
                const bool sound = outline.faults.empty();
                for (OutlineFault& fault : outline.faults) {
                    data.malformed.push_back({footprints[k], side, std::move(fault)});
                }
                if (outline.region.loops.empty() || !(sound || holes)) {
                    continue;
                }
                BRep2d region = tested(std::move(outline.region));
                if (region.loops.empty()) {
                    continue;
                }
                // The hole checks take what closes of a malformed one.
                if (holes) {
                    data.closedRegions[side].push_back({reference, uuid, bodyOf(region)});
                }
                if (sound) {
                    data.courtyards[side].push_back({reference, uuid, bodyOf(std::move(region))});
                }
            }
        }

        // The courtyards near enough each other on a side to compare.
        if (overlap) {
            const double reach = std::max(inputs.clearances.largestRuleValue(ConstraintType::CourtyardClearance).value_or(0.0), 0.0);
            const Vector2d margin{reach, reach};
            for (std::size_t side = 0; side < 2; ++side) {
                const auto& here = data.courtyards[side];
                std::vector<geo::Box2d> boxes;
                boxes.reserve(here.size());
                for (const Courtyard& courtyard : here) {
                    boxes.push_back(courtyard.body.box);
                }
                const geo::BoxTree<2, double> tree(boxes);
                for (std::size_t i = 0; i < here.size(); ++i) {
                    (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                        if (j > i) {
                            data.pairs[side].emplace_back(i, j);
                        }
                        return false;
                    });
                }
                std::ranges::sort(data.pairs[side]);
            }
        }

        // The holes of other footprints' pads near a courtyard, with their primary drills.
        if (holes) {
            std::map<std::pair<board::ItemReference, std::size_t>, HoleNearCourtyard> near;
            for (std::size_t side = 0; side < 2; ++side) {
                for (std::size_t c = 0; c < data.closedRegions[side].size(); ++c) {
                    const Courtyard& courtyard = data.closedRegions[side][c];
                    for (const auto& entry : inputs.index.overlappingHoles(courtyard.body.box)) {
                        const board::PadItem* pad = padAt(board, entry.reference);
                        const std::optional<Check> check = pad ? holeCheckOf(*pad) : std::nullopt;
                        // A hole is not compared with its own footprint's courtyard.
                        if (!check || !data.runs(*check) || entry.reference.item == courtyard.footprint.item) {
                            continue;
                        }
                        auto& one = near.try_emplace({entry.reference, courtyard.footprint.item}, HoleNearCourtyard{entry.reference, courtyard.footprint.item}).first->second;
                        one.courtyards[side] = c;
                    }
                }
            }
            data.holes.reserve(near.size());
            std::vector<std::size_t> holding;
            for (auto& [key, one] : near) {
                holding.push_back(one.pad.item);
                data.holes.push_back(one);
            }
            std::ranges::sort(holding);
            holding.erase(std::ranges::unique(holding).begin(), holding.end());
            std::vector<std::vector<std::pair<std::optional<std::size_t>, BRep2d>>> drilled(holding.size());
            threadPool().forEach(holding.size(), [&](std::size_t k) { drilled[k] = drilledHoles(items[holding[k]], stack.front(), stack); });
            for (std::size_t k = 0; k < holding.size(); ++k) {
                for (auto& [child, shape] : drilled[k]) {
                    if (child && !shape.loops.empty()) {
                        data.drills.emplace(board::ItemReference{holding[k], child}, holeItem(std::move(shape)));
                    }
                }
            }
        }
    }

    CourtyardChecks::~CourtyardChecks() = default;

    std::size_t CourtyardChecks::total() const noexcept {
        return _data->footprints + _data->pairs[0].size() + _data->pairs[1].size() + _data->holes.size();
    }

    bool CourtyardChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        std::vector<drc::Violation> found;
        if (data.runs(Check::MissingCourtyard)) {
            data.reportMissing(found);
        }
        if (data.runs(Check::MalformedCourtyard)) {
            data.reportMalformed(found);
        }
        report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        if (advanced) {
            advanced(data.footprints);
        }
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& pairs = data.pairs[side];
            KeptWork work(data.inputs, RuleWork::Courtyards, courtyardLayers[side], pairs.size(),
                          [&](std::size_t k) { return WorkKey{data.courtyards[side][pairs[k].first].footprint, data.courtyards[side][pairs[k].second].footprint}; });
            if (!inBatches(
                    data.inputs, report, work, [&](std::size_t k, std::vector<drc::Violation>& out) { data.compare(side, pairs[k], out); }, advanced)) {
                return false;
            }
        }
        KeptWork work(data.inputs, RuleWork::HoleInCourtyard, {}, data.holes.size(),
                      [&](std::size_t k) { return WorkKey{data.holes[k].pad, board::ItemReference{data.holes[k].footprint, std::nullopt}}; });
        return inBatches(data.inputs, report, work, [&](std::size_t k, std::vector<drc::Violation>& out) { data.compare(data.holes[k], out); }, advanced);
    }

}  // namespace qicad::detail
