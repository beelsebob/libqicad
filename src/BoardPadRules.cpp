// Checking how a board's pads are made: what cannot be built as it stands
// (`padstack_invalid`), and what is questionable (`padstack`).
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/Pads.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using drc::Check;
        using drc::PadCondition;
        using geo::BRep2d;

        /// A chamfer or a round rectangle's radius past this is too much.
        constexpr double halfway = 0.5;
        /// A drill no wider than this, in nanometres, cannot be made: 0.000004 mm.
        constexpr std::int64_t narrowestDrill = 4;

        /// Whether `layers` lists `name`, by itself or by a wildcard taking it.
        bool lists(const StringList& layers, std::string_view name) {
            const std::string_view wildcard = name.ends_with(".Cu") ? "*.Cu" : name.ends_with(".Mask") ? "*.Mask" : name.ends_with(".Paste") ? "*.Paste" : "";
            const bool outer = name == "F.Cu" || name == "B.Cu";
            return std::ranges::any_of(layers, [&](const std::string& listed) { return listed == name || (!wildcard.empty() && listed == wildcard) || (outer && listed == "F&B.Cu"); });
        }

        /// What shapes `pad`: its own members, and each layer of a padstack that has them.
        std::vector<PadOutline> outlinesOf(const board::PadItem& pad) {
            const PadOutline own = padOutline(pad);
            std::vector<PadOutline> out{own};
            if (pad.padstack && pad.padstack->mode && *pad.padstack->mode != board::PadstackMode::Normal) {
                for (const auto& layer : pad.padstack->layers) {
                    out.push_back(layerOutline(layer, own));
                }
            }
            return out;
        }

        bool notPositive(double length) {
            return onGrid(length) <= 0;
        }

        /// What is wrong with how a footprint's pads are made.
        class PadCheck {
        public:
            PadCheck(const DrcInputs& inputs, const std::vector<std::string>& stack, std::size_t item, const board::FootprintInstanceItem& footprint, std::vector<drc::Violation>& found)
                : _inputs(inputs), _stack(stack), _item(item), _footprint(footprint), _found(found) {}

            /// Checks each pad.  What cannot be drawn is added to `warnings`.
            void run(std::vector<Error>& warnings, std::mutex& warningsHeld) {
                findShapes(warnings, warningsHeld);
                const auto& children = _footprint.footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&children[c])) {
                        _child = c;
                        _pad = pad;
                        checkMembers();
                        checkLayers();
                        checkShapes();
                        checkMargins();
                        checkProperty();
                    }
                }
            }

        private:
            /// The shapes drilling and custom pads need, of what has either.
            void findShapes(std::vector<Error>& warnings, std::mutex& warningsHeld) {
                const auto& children = _footprint.footprint.items;
                const bool needed = std::ranges::any_of(children, [](const auto& child) {
                    const auto* pad = qicad::getIf<board::PadItem>(&child);
                    return pad && (pad->drill || pad->shape == board::PadShape::Custom || (pad->padstack && !pad->padstack->layers.empty()));
                });
                if (!needed || _stack.empty()) {
                    return;
                }
                const board::Item& item = _inputs.board.items()[_item];
                for (auto& [child, shape] : drilledHoles(item, _stack.front(), _stack)) {
                    if (child) {
                        _holes.emplace(*child, std::move(shape));
                    }
                }
                for (const auto& layer : _stack) {
                    auto lands = BoardAccess::wholeLands(_inputs.board, item, layer, _inputs.environment);
                    if (!lands) {
                        const std::scoped_lock lock(warningsHeld);
                        warnings.push_back({lands.error().code, "item " + std::to_string(_item) + "'s lands on " + drc::layerName(layer, _inputs.board) + " could not be found, so were not checked: " + lands.error().message});
                        continue;
                    }
                    for (auto& land : *lands) {
                        if (land.child) {
                            _lands[*land.child].push_back(std::move(land.shape));
                        }
                    }
                }
            }

            /// Adds a violation of `condition`, of the check it belongs to, if that is run.
            void found(Check check, PadCondition condition) {
                if (!_inputs.rules.checks.contains(check)) {
                    return;
                }
                const board::ItemReference reference{_item, _child};
                const Point2d at = geo::transformPoint(footprintFrame(_footprint), _pad->position().position);
                const Reporting reporting = reportingOf(_inputs, check, std::nullopt);
                drc::Violation violation = itemViolation(_inputs.board, check, reporting.severity, {reference, uuidOf(_inputs.board, reference), at, drc::WholeItem{}});
                violation.detail = drc::PadProblem{condition};
                finish(_inputs, std::move(violation), false, _found);
            }

            [[nodiscard]] bool drilled() const { return _pad->type == board::PadType::ThroughHole || _pad->type == board::PadType::NonPlatedThroughHole; }

            void checkMembers() {
                bool noSize = false;
                bool negativeRatio = false;
                bool tooChamfered = false;
                bool tooRound = false;
                bool deltaTooLarge = false;
                for (const auto& outline : outlinesOf(*_pad)) {
                    noSize = noSize || notPositive(outline.size.x()) || (outline.shape != board::PadShape::Circle && notPositive(outline.size.y()));
                    negativeRatio = negativeRatio || outline.roundrectRratio < 0.0 || outline.chamferRatio < 0.0;
                    tooChamfered = tooChamfered || outline.chamferRatio > halfway;
                    tooRound = tooRound || (outline.shape == board::PadShape::RoundRectangle && outline.roundrectRratio > halfway);
                    // Half of each delta's component narrows the far side's other way.
                    deltaTooLarge = deltaTooLarge || (outline.shape == board::PadShape::Trapezoid && (onGrid(std::abs(outline.rectangleDelta.x())) > onGrid(outline.size.y()) ||
                                                                                                      onGrid(std::abs(outline.rectangleDelta.y())) > onGrid(outline.size.x())));
                }
                if (noSize) {
                    found(Check::PadstackInvalid, PadCondition::NonPositiveLand);
                }
                if (negativeRatio) {
                    found(Check::PadstackInvalid, PadCondition::NegativeRatio);
                }
                if (tooChamfered) {
                    found(Check::PadstackInvalid, PadCondition::ExcessiveChamfer);
                }
                if (deltaTooLarge) {
                    found(Check::PadstackInvalid, PadCondition::TrapezoidDeltaTooLarge);
                }
                if (tooRound) {
                    found(Check::Padstack, PadCondition::ExcessiveRadius);
                }
                if (_pad->drill) {
                    const Vector2d size = drillSize(*_pad, _footprint);
                    // One with no width is a pad with no hole: another check's to report.
                    if (onGrid(size.x()) > 0 && (onGrid(size.x()) <= narrowestDrill || onGrid(size.y()) <= narrowestDrill)) {
                        found(Check::PadstackInvalid, PadCondition::DrillTooSmall);
                    }
                    if (!drilled() && (onGrid(size.x()) > 0 || onGrid(size.y()) > 0)) {
                        found(Check::PadstackInvalid, PadCondition::DrillOnSurfacePad);
                    }
                }
                const bool negativeClearance = _pad->clearance.value_or(0.0) < 0.0 || (_pad->padstack && std::ranges::any_of(_pad->padstack->layers, [](const board::PadstackLayer& layer) {
                                                                                           return layer.clearance.value_or(0.0) < 0.0;
                                                                                       }));
                if (negativeClearance) {
                    found(Check::Padstack, PadCondition::NegativeClearance);
                }
            }

            void checkLayers() {
                const bool front = lists(_pad->layers, "F.Cu");
                const bool back = lists(_pad->layers, "B.Cu");
                const bool paste = lists(_pad->layers, "F.Paste") || lists(_pad->layers, "B.Paste");
                if (_pad->type == board::PadType::ThroughHole && _holes.contains(_child) && !front && !back) {
                    found(Check::Padstack, PadCondition::NoOuterCopper);
                }
                if (_pad->type == board::PadType::Connect && paste) {
                    found(Check::Padstack, PadCondition::ConnectorWithPaste);
                }
                if (_pad->type != board::PadType::Smd) {
                    return;
                }
                if (front && back) {
                    found(Check::Padstack, PadCondition::SmdOnBothSides);
                } else if (front || back) {
                    const std::string_view mask = front ? "B.Mask" : "F.Mask";
                    const std::string_view otherPaste = front ? "B.Paste" : "F.Paste";
                    if (lists(_pad->layers, mask) || lists(_pad->layers, otherPaste)) {
                        found(Check::Padstack, PadCondition::SmdWithWrongSideLayers);
                    }
                } else if (std::ranges::any_of(_stack, [&](const std::string& layer) { return lists(_pad->layers, layer); })) {
                    found(Check::Padstack, PadCondition::SmdOnlyOnInnerLayers);
                }
            }

            void checkShapes() {
                const auto lands = _lands.find(_child);
                if (lands == _lands.end()) {
                    return;
                }
                // Each custom land, primitives and anchor together.
                const bool custom = std::ranges::any_of(outlinesOf(*_pad), [](const PadOutline& outline) { return outline.shape == board::PadShape::Custom; });
                if (custom && std::ranges::any_of(lands->second, [](const BRep2d& land) {
                        return std::ranges::count_if(land.loops, [](const auto& loop) { return loop.signedArea() > 0.0; }) != 1;
                    })) {
                    found(Check::PadstackInvalid, PadCondition::CustomPadNotOnePolygon);
                }
                const auto hole = _holes.find(_child);
                if (hole == _holes.end()) {
                    return;
                }
                if (_pad->type == board::PadType::ThroughHole) {
                    if (std::ranges::any_of(lands->second, [&](const BRep2d& land) { return std::abs(land.subtracted(hole->second).signedArea()) < leastOverlap; })) {
                        found(Check::Padstack, PadCondition::DrillLeavesNoCopper);
                    }
                } else if (_pad->type == board::PadType::NonPlatedThroughHole) {
                    const geo::Box2d box = hole->second.boundingBox();
                    const Point2d centre{(box.start.x() + box.end.x()) / 2.0, (box.start.y() + box.end.y()) / 2.0};
                    if (std::ranges::any_of(lands->second, [&](const BRep2d& land) { return land.windingAt(centre) == 0 && land.distanceTo(centre) > meeting; })) {
                        found(Check::Padstack, PadCondition::NonPlatedDrillOffLand);
                    }
                }
            }

            /// How wide and high a land of `outline` is, in the pad's own axes: for a custom
            /// one, round its anchor and its primitives.
            [[nodiscard]] Vector2d dimensionsOf(const PadOutline& outline) const {
                const double height = outline.shape == board::PadShape::Circle ? outline.size.x() : outline.size.y();
                if (outline.shape != board::PadShape::Custom) {
                    return {outline.size.x(), height};
                }
                const double anchorHeight = outline.anchor == PadAnchor::Circle ? outline.size.x() : outline.size.y();
                Point2d low{-outline.size.x() / 2.0, -anchorHeight / 2.0};
                Point2d high{outline.size.x() / 2.0, anchorHeight / 2.0};
                for (const auto& primitive : *outline.primitives) {
                    if (const auto* shape = std::get_if<board::ShapeItem>(&primitive)) {
                        if (const auto box = shape->boundingBox(_inputs.environment)) {
                            low = Point2d{std::min(low.x(), box->min().x()), std::min(low.y(), box->min().y())};
                            high = Point2d{std::max(high.x(), box->max().x()), std::max(high.y(), box->max().y())};
                        }
                    }
                }
                return high - low;
            }

            /// By the pad's own margins alone: neither its footprint's nor the project's.
            void checkMargins() {
                if (_pad->solderMaskMargin && *_pad->solderMaskMargin < 0.0) {
                    const std::int64_t magnitude = onGrid(-*_pad->solderMaskMargin);
                    bool tooMuch = false;
                    for (const auto& outline : outlinesOf(*_pad)) {
                        tooMuch = tooMuch || magnitude > onGrid(outline.size.x()) || (outline.shape != board::PadShape::Circle && magnitude > onGrid(outline.size.y()));
                        for (const auto& primitive : *outline.primitives) {
                            if (const auto* shape = std::get_if<board::ShapeItem>(&primitive)) {
                                const auto box = shape->boundingBox(_inputs.environment);
                                tooMuch = tooMuch || (box && (magnitude > onGrid(box->size().x()) || magnitude > onGrid(box->size().y())));
                            }
                        }
                    }
                    if (tooMuch) {
                        found(Check::Padstack, PadCondition::MaskMarginTooNegative);
                    }
                }
                if (_pad->solderPasteMargin || _pad->solderPasteMarginRatio) {
                    const double margin = _pad->solderPasteMargin.value_or(0.0);
                    const double ratio = _pad->solderPasteMarginRatio.value_or(0.0);
                    const auto gone = [&](double dimension) {
                        return onGrid(dimension) + onGrid(margin) + std::llround(static_cast<double>(onGrid(dimension)) * ratio) <= 0;
                    };
                    if (std::ranges::any_of(outlinesOf(*_pad), [&](const PadOutline& outline) {
                            const Vector2d dimensions = dimensionsOf(outline);
                            return gone(dimensions.x()) || gone(dimensions.y());
                        })) {
                        found(Check::Padstack, PadCondition::NoPasteLeft);
                    }
                }
            }

            void checkProperty() {
                if (!_pad->property) {
                    return;
                }
                const bool plated = _pad->type == board::PadType::ThroughHole;
                bool fits = true;
                switch (*_pad->property) {
                    case board::PadProperty::FiducialGlobal:
                    case board::PadProperty::FiducialLocal:
                    case board::PadProperty::Testpoint:
                    case board::PadProperty::Heatsink:
                        fits = _pad->type != board::PadType::NonPlatedThroughHole;
                        break;
                    case board::PadProperty::Castellated:
                    case board::PadProperty::Mechanical:
                        fits = plated;
                        break;
                    case board::PadProperty::Bga:
                        fits = _pad->type == board::PadType::Smd;
                        break;
                    case board::PadProperty::Pressfit:
                        fits = plated && _pad->drill && !_pad->drill->oval;
                        break;
                }
                if (!fits) {
                    found(Check::Padstack, PadCondition::PropertyDoesNotFit);
                }
            }

            const DrcInputs& _inputs;
            const std::vector<std::string>& _stack;
            std::size_t _item;
            const board::FootprintInstanceItem& _footprint;
            std::vector<drc::Violation>& _found;
            /// By child: its hole, and its lands whole on each layer it has one.
            std::map<std::size_t, BRep2d> _holes;
            std::map<std::size_t, std::vector<BRep2d>> _lands;
            std::size_t _child = 0;
            const board::PadItem* _pad = nullptr;
        };

        /// The positions on the board of its footprints, if a check of them is run.
        std::vector<std::size_t> footprintsToCheck(const DrcInputs& inputs) {
            std::vector<std::size_t> out;
            if (!inputs.rules.checks.contains(Check::Padstack) && !inputs.rules.checks.contains(Check::PadstackInvalid)) {
                return out;
            }
            const auto& items = inputs.board.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (qicad::holdsAlternative<board::FootprintInstanceItem>(items[i])) {
                    out.push_back(i);
                }
            }
            return out;
        }

    }  // namespace

    std::size_t padConstructionWork(const DrcInputs& inputs) {
        return footprintsToCheck(inputs).size();
    }

    bool checkPadConstruction(const DrcInputs& inputs, const std::vector<std::string>& stack, drc::Report& report, const Advanced& advanced) {
        const std::vector<std::size_t> footprints = footprintsToCheck(inputs);
        std::mutex warningsHeld;
        return inBatches(
            inputs, report, footprints.size(),
            [&](std::size_t k, std::vector<drc::Violation>& found) {
                const std::size_t i = footprints[k];
                PadCheck(inputs, stack, i, qicad::get<board::FootprintInstanceItem>(inputs.board.items()[i]), found).run(report.warnings, warningsHeld);
            },
            advanced);
    }

}  // namespace qicad::detail
