/// @file
/// Board::layerShapes() and Board::layerShape(): what each layer is as
/// manufactured, its masks' openings and stencils' apertures included.
#include "Detail/LayerShapes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using geo::BRep2d;

        /// The board's geometric approximation error when the project gives none.
        constexpr double defaultMaxError = 0.005;

        bool isMask(std::string_view layer) {
            return layer.ends_with(".Mask");
        }

        bool isPaste(std::string_view layer) {
            return layer.ends_with(".Paste");
        }

        /// `length` to the nearest nanometre, halves away from zero.
        double toNanometre(double length) {
            return std::round(length * 1e6) / 1e6;
        }

        /// The board's geometric approximation error.
        double maxError(const Project* project) {
            if (project && project->boardSettings() && project->boardSettings()->designSettings && project->boardSettings()->designSettings->rules) {
                return project->boardSettings()->designSettings->rules->maxError.value_or(defaultMaxError);
            }
            return defaultMaxError;
        }

        /// The least web of mask the board keeps.
        double leastWeb(const Board& board) {
            return board.setup() ? board.setup()->solderMaskMinWidth.value_or(0.0) : 0.0;
        }

        /// Whether `rules` give any constraint that sets an opening.
        bool setMargins(const CustomRules& rules) {
            return std::ranges::any_of(rules.items(), [](const customRules::Item& item) {
                const auto* rule = qicad::getIf<customRules::RuleItem>(&item);
                return rule && std::ranges::any_of(rule->constraints, [](const customRules::Constraint& constraint) {
                           return constraint.type == ConstraintType::SolderMaskExpansion || constraint.type == ConstraintType::SolderPasteAbsoluteMargin ||
                                  constraint.type == ConstraintType::SolderPasteRelativeMargin;
                       });
            });
        }

        /// Whether the top-level `item`, or its footprint's child `child`, is a zone.
        bool isZone(const board::Item& item, const std::optional<std::size_t>& child) {
            const auto* footprint = child ? qicad::getIf<board::FootprintInstanceItem>(&item) : nullptr;
            return footprint ? qicad::holdsAlternative<board::ZoneItem>(footprint->footprint.items[*child]) : qicad::holdsAlternative<board::ZoneItem>(item);
        }

    }  // namespace

    LayerShapes::LayerShapes(const Board& board, const Environment& environment, const CustomRules* rules) : _board(board), _environment(environment) {
        if (rules && setMargins(*rules)) {
            _rules.emplace(board, environment, rules);
        }
    }

    Result<std::vector<LayerPart>> LayerShapes::of(const board::Item& item, std::optional<std::size_t> index, const std::string& layer,
                                                           std::vector<board::UndrawnItem>* undrawn) const {
        // Rules know no item past the board's last, so none selects one not on it.
        const std::size_t position = index.value_or(_board.items().size());
        auto drawn = BoardAccess::drawnShapes(_board, item, layer, _environment, undrawn);
        if (!drawn) {
            return std::unexpected(drawn.error());
        }
        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
        std::vector<LayerPart> out;
        out.reserve(drawn->size());
        for (auto& part : *drawn) {
            if (const auto* pad = footprint && part.child ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*part.child]) : nullptr) {
                const board::ItemReference reference{position, part.child};
                if (isMask(layer)) {
                    if (const double margin = maskMargin(_board, _rules ? &*_rules : nullptr, item, reference, layer); margin != 0.0) {
                        part.shape = part.shape.expanded(margin);
                    }
                } else if (isPaste(layer)) {
                    part.shape = pasteShape(*pad, *footprint, reference, layer, std::move(part.shape));
                }
            }
            if (!part.shape.loops.empty()) {
                const bool zone = isZone(item, part.child);
                out.push_back({std::move(part), zone});
            }
        }
        if (isMask(layer)) {
            if (auto added = addOpenings(item, position, layer, out, undrawn); !added) {
                return std::unexpected(added.error());
            }
        }
        return out;
    }

    Result<void> LayerShapes::addOpenings(const board::Item& item, std::size_t index, const std::string& mask, std::vector<LayerPart>& out,
                                          std::vector<board::UndrawnItem>* undrawn) const {
        const std::string copper = mask.starts_with("F.") ? "F.Cu" : "B.Cu";
        const auto* via = qicad::getIf<board::ViaItem>(&item);
        if ((!via && !holdsExposing(item, mask)) || std::ranges::find(_board.layers(), copper, &board::LayerDefinition::name) == _board.layers().end()) {
            return {};
        }
        if (via) {
            if (auto opening = viaOpening(_board, *via, copper)) {
                out.push_back({{std::nullopt, via->net, std::move(*opening)}});
            }
            return {};
        }
        // Copper showing through the mask.
        std::vector<board::UndrawnItem> unshown;
        auto shown = _board.copperShapes(item, copper, _environment, undrawn ? &unshown : nullptr);
        if (!shown) {
            return std::unexpected(shown.error());
        }
        // Copper that stays under the mask is not missing from it.
        for (auto& missing : unshown) {
            if (exposedMaskOf(item, missing.item.child) == mask) {
                missing.layer = mask;
                undrawn->push_back(std::move(missing));
            }
        }
        for (auto& part : *shown) {
            if (exposedMaskOf(item, part.child) != mask) {
                continue;
            }
            if (const double margin = maskMargin(_board, _rules ? &*_rules : nullptr, item, {index, part.child}, mask); margin != 0.0) {
                part.shape = part.shape.expanded(margin);
            }
            if (!part.shape.loops.empty()) {
                out.push_back({std::move(part)});
            }
        }
        return {};
    }

    double LayerShapes::ruled(ConstraintType constraint, const board::ItemReference& reference, const std::string& layer, double margin) const {
        if (!_rules || !_rules->hasRule(constraint)) {
            return margin;
        }
        const board::RuleBounds bounds = _rules->ruleBounds(constraint, reference, layer);
        return bounds.opt ? bounds.opt->value : 0.0;
    }

    // Grown by the margins `mx` and `my` along the pad's own axes, from the
    // absolute margin and the ratio of the pad's size.
    BRep2d LayerShapes::pasteShape(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const board::ItemReference& reference,
                                   const std::string& layer, BRep2d land) const {
        if (std::ranges::none_of(pad.layers, [](const std::string& name) { return name.ends_with(".Cu"); })) {
            return land;
        }
        const auto& setup = _board.setup();
        const double absolute = ruled(
            ConstraintType::SolderPasteAbsoluteMargin, reference, layer,
            pad.solderPasteMargin.value_or(footprint.footprint.solderPasteMargin.value_or(setup ? setup->padToPasteClearance.value_or(0.0) : 0.0)));
        const double ratio = ruled(ConstraintType::SolderPasteRelativeMargin, reference, layer,
                                   pad.solderPasteMarginRatio.value_or(footprint.footprint.solderPasteMarginRatio.value_or(
                                       setup ? setup->padToPasteClearanceRatio.value_or(0.0) : 0.0)));
        const Vector2d size = pad.size.value_or(Vector2d{});
        double mx = absolute + toNanometre(size.x() * ratio);
        double my = absolute + toNanometre(size.y() * ratio);
        const bool custom = pad.shape == board::PadShape::Custom;
        if (!custom) {
            // At least minus half the size, by integer division in nanometres.
            const auto half = [](double length) {
                return static_cast<double>(std::llround(length * 1e6) / 2) / 1e6;
            };
            mx = std::max(mx, -half(size.x()));
            my = std::max(my, -half(size.y()));
        }
        if (custom || pad.shape == board::PadShape::Trapezoid || std::abs(mx - my) < 5e-7) {
            return mx == 0.0 ? land : land.expanded(mx);
        }
        // Unequal margins: the shape resized in the pad's axes.
        const Vector2d grown{size.x() + 2.0 * mx, size.y() + 2.0 * my};
        if (!(grown.x() > 0.0) || !(grown.y() > 0.0)) {
            return {};
        }
        double radius = 0.0;
        switch (pad.shape) {
            case board::PadShape::Rectangle:
                radius = std::max(mx, 0.0);
                break;
            case board::PadShape::RoundRectangle:
                radius = std::clamp(pad.roundrectRratio.value_or(0.0), 0.0, 0.5) * std::min(grown.x(), grown.y());
                break;
            default:  // Circles and ovals: round ends.
                radius = std::min(grown.x(), grown.y()) / 2.0;
                break;
        }
        const Point2d offset = pad.drill ? pad.drill->offset.value_or(Point2d{}) : Point2d{};
        BRep2d shape = geo::RoundBox2d{geo::Box2d{offset - grown / 2.0, offset + grown / 2.0}, radius}.brep();
        return detail::placedShape(std::move(shape), detail::footprintFrame(footprint) * pad.position().matrix());
    }

    bool LayerShapes::heals(const std::string& layer) const {
        return isMask(layer) && leastWeb(_board) > 0.0;
    }

    BRep2d LayerShapes::healed(std::vector<LayerPart> openings) const {
        // Each opening grown as a polygon (a zone's fill with chamfered joins), the
        // growths united and shrunk with chamfered joins, and the openings
        // themselves added back.
        const double reach = leastWeb(_board) / 2.0 - 1e-6;
        const double tolerance = maxError(_environment.project);
        std::vector<BRep2d> shapes;
        std::vector<BRep2d> grown;
        for (auto& [part, zone] : openings) {
            if (reach > 0.0) {
                grown.push_back((zone ? part.shape.expanded(reach, BRep2d::Join::square, tolerance) : part.shape.expanded(reach)).flattened(tolerance));
            }
            shapes.push_back(std::move(part.shape));
        }
        BRep2d all = BRep2d::united(shapes);
        return reach > 0.0 ? BRep2d::united(grown).expanded(-reach, BRep2d::Join::square, tolerance).united(all) : all;
    }

    Result<BRep2d> LayerShapes::all(const std::string& layer, std::vector<board::UndrawnItem>* undrawn) const {
        std::vector<LayerPart> parts;
        const auto& items = _board.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            auto made = of(items[i], i, layer, undrawn);
            if (!made) {
                return std::unexpected(made.error());
            }
            std::ranges::move(*made, std::back_inserter(parts));
        }
        if (heals(layer) && !parts.empty()) {
            return healed(std::move(parts));
        }
        std::vector<BRep2d> shapes;
        shapes.reserve(parts.size());
        for (auto& [part, zone] : parts) {
            shapes.push_back(std::move(part.shape));
        }
        return BRep2d::united(shapes);
    }

}  // namespace qicad::detail

namespace qicad {

    Result<std::vector<board::CopperShape>> Board::layerShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                               const CustomRules* rules, std::vector<board::UndrawnItem>* undrawn) const {
        const std::optional<std::size_t> index = rules ? detail::positionOf(*this, item) : std::nullopt;
        return detail::LayerShapes(*this, environment, rules).of(item, index, layer, undrawn).transform([](std::vector<detail::LayerPart> parts) {
            std::vector<board::CopperShape> out;
            out.reserve(parts.size());
            for (auto& part : parts) {
                out.push_back(std::move(part.part));
            }
            return out;
        });
    }

    Result<geo::BRep2d> Board::layerShape(const std::string& layer, const Environment& environment, const CustomRules* rules,
                                              std::vector<board::UndrawnItem>* undrawn) const {
        if (std::ranges::find(layers(), layer, &board::LayerDefinition::name) == layers().end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a layer of the board"});
        }
        return detail::LayerShapes(*this, environment, rules).all(layer, undrawn);
    }

}  // namespace qicad
