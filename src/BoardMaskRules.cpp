/// @file
/// Checking the solder mask: openings in it that join copper of two nets, or come nearer each other than
/// the board's least web of mask; and the openings themselves, which the silkscreen's checks share.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// `visit` called with the top-level item `top`, or the footprint's child `child` in it, as its
        /// own type, and the footprint holding it, if any.
        template <class F>
        auto visitAt(const board::Item& top, const std::optional<std::size_t>& child, F&& visit) {
            const auto* footprint = child ? qicad::getIf<board::FootprintInstanceItem>(&top) : nullptr;
            if (footprint) {
                return qicad::visit([&](const auto& value) { return visit(value, footprint); }, footprint->footprint.items[*child]);
            }
            return qicad::visit([&](const auto& value) { return visit(value, static_cast<const board::FootprintInstanceItem*>(nullptr)); }, top);
        }

        template <class F>
        auto visitAt(const Board& board, const board::ItemReference& reference, F&& visit) {
            return visitAt(board.items()[reference.item], reference.child, std::forward<F>(visit));
        }

        /// `shape` as measuring takes it, with a Measure if it has many edges.
        LayerItem measured(BRep2d shape) {
            LayerItem out = holeItem(std::move(shape));
            if (out.edges >= manyEdges) {
                out.measure.emplace(out.shape);
            }
            return out;
        }

        geo::Box2d grownBy(const geo::Box2d& box, double amount) {
            return {box.start - Vector2d{amount, amount}, box.end + Vector2d{amount, amount}};
        }

        /// Whether two items are in UUID order, or failing that board order.
        bool before(const Board& board, const board::ItemReference& a, const board::ItemReference& b) {
            return std::tuple(uuidOf(board, a), a) < std::tuple(uuidOf(board, b), b);
        }

        /// The mask layer and local margin of a track, routed arc or graphic that shows through the mask.
        struct Exposing {
            const std::optional<std::string>* maskLayer = nullptr;
            const std::optional<double>* margin = nullptr;
        };

        template <class T>
        Exposing exposingOfValue(const T& value) {
            if constexpr (requires {
                              value.maskLayer;
                              value.solderMaskMargin;
                          }) {
                return {&value.maskLayer, &value.solderMaskMargin};
            } else {
                return {};
            }
        }

        /// That of an item of the board or of a footprint.
        template <class Variant>
        Exposing exposingOf(const Variant& item) {
            return qicad::visit([](const auto& value) { return exposingOfValue(value); }, item);
        }

        /// The margin `solder_mask_expansion` rules give the item at `reference`, if the rules give the
        /// constraint at all: then they decide every pad's and exposed copper's, the `opt` of one selecting
        /// it, else 0, and no margin of the item, its footprint or the board is consulted.
        std::optional<double> ruledMargin(const ClearanceResolver* rules, const board::ItemReference& reference, const std::string& mask) {
            if (!rules || !rules->hasRule(ConstraintType::SolderMaskExpansion)) {
                return std::nullopt;
            }
            const board::RuleBounds bounds = rules->ruleBounds(ConstraintType::SolderMaskExpansion, reference, mask);
            return bounds.opt ? bounds.opt->value : 0.0;
        }

    }  // namespace

    // --- openings in the mask ---------------------------------------------------------

    bool holdsExposing(const board::Item& item, const std::string& mask) {
        const auto shows = [&](const Exposing& exposing) {
            return exposing.maskLayer && *exposing.maskLayer == mask;
        };
        if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
            return std::ranges::any_of(footprint->footprint.items, [&](const board::FootprintItem& child) { return shows(exposingOf(child)); });
        }
        return shows(exposingOf(item));
    }

    double boardMaskMargin(const Board& board) {
        const auto& setup = board.setup();
        return setup ? setup->padToMaskClearance.value_or(0.0) : 0.0;
    }

    std::optional<std::string> exposedMaskOf(const board::Item& item, const std::optional<std::size_t>& child) {
        return visitAt(item, child, [](const auto& value, const board::FootprintInstanceItem*) -> std::optional<std::string> {
            const Exposing exposing = exposingOfValue(value);
            return exposing.maskLayer ? *exposing.maskLayer : std::nullopt;
        });
    }

    std::optional<std::string> exposedMaskOf(const Board& board, const board::ItemReference& reference) {
        return exposedMaskOf(board.items()[reference.item], reference.child);
    }

    double maskMargin(const Board& board, const ClearanceResolver* rules, const board::Item& item, const board::ItemReference& reference, const std::string& mask) {
        return visitAt(item, reference.child, [&](const auto& value, const board::FootprintInstanceItem* footprint) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, board::PadItem>) {
                // A pad on technical layers alone is the mask shape it stores.
                if (std::ranges::none_of(value.layers, [](const std::string& layer) { return layer.ends_with(".Cu"); })) {
                    return 0.0;
                }
                if (const auto ruled = ruledMargin(rules, reference, mask)) {
                    return *ruled;
                }
                if (value.solderMaskMargin) {
                    return *value.solderMaskMargin;
                }
                if (footprint && footprint->footprint.solderMaskMargin) {
                    return *footprint->footprint.solderMaskMargin;
                }
                return boardMaskMargin(board);
            } else {
                if (const Exposing exposing = exposingOfValue(value); exposing.maskLayer && *exposing.maskLayer) {
                    if (const auto ruled = ruledMargin(rules, reference, mask)) {
                        return *ruled;
                    }
                    if (*exposing.margin) {
                        return **exposing.margin;
                    }
                }
                return boardMaskMargin(board);
            }
        });
    }

    double maskMargin(const DrcInputs& inputs, const board::ItemReference& reference, const std::string& mask) {
        return maskMargin(inputs.board, &inputs.clearances, inputs.board.items()[reference.item], reference, mask);
    }

    std::optional<BRep2d> viaOpening(const Board& board, const board::ViaItem& via, const std::string& copper) {
        const board::ResolvedViaProtection protection = board.protection(via);
        const board::ViaLayers span = via.layers.value_or(board::ViaLayers{"F.Cu", "B.Cu"});
        const double diameter = via.diameter(copper).value_or(0.0);
        if ((copper == "F.Cu" ? protection.tentedFront : protection.tentedBack) || (span.start != copper && span.end != copper) || !(diameter > 0.0)) {
            return std::nullopt;
        }
        const double radius = diameter / 2.0 + boardMaskMargin(board);
        return radius > 0.0 ? std::optional(geo::Circle2d{via.position().position, radius}.brep()) : std::nullopt;
    }

    double widestMaskMargin(const DrcInputs& inputs) {
        const Board& board = inputs.board;
        double out = std::max({inputs.clearances.largestRuleValue(ConstraintType::SolderMaskExpansion).value_or(0.0), boardMaskMargin(inputs.board), 0.0});
        const auto take = [&](const auto& item) {
            qicad::visit(
                [&](const auto& value) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::PadItem>) {
                        out = std::max(out, value.solderMaskMargin.value_or(0.0));
                    } else if (const Exposing exposing = exposingOfValue(value); exposing.maskLayer && *exposing.maskLayer) {
                        out = std::max(out, exposing.margin->value_or(0.0));
                    }
                },
                item);
        };
        for (const auto& item : board.items()) {
            take(item);
            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                out = std::max(out, footprint->footprint.solderMaskMargin.value_or(0.0));
                for (const auto& child : footprint->footprint.items) {
                    take(child);
                }
            }
        }
        return out;
    }

    bool opensMask(const Board& board, const board::ItemReference& reference) {
        const CopperKind kind = copperKind(board, reference);
        return kind == CopperKind::Graphic || kind == CopperKind::Text || (kind == CopperKind::Land && reference.child);
    }

    LayerCopper viaOpenings(const DrcInputs& inputs, const std::vector<std::string>& stack, const std::string& copper) {
        LayerCopper out;
        if (std::ranges::find(stack, copper) == stack.end()) {
            return out;
        }
        const auto& items = inputs.board.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto* via = qicad::getIf<board::ViaItem>(&items[i]);
            if (auto shape = via ? viaOpening(inputs.board, *via, copper) : std::nullopt) {
                LayerItem opening = measured(std::move(*shape));
                opening.kind = CopperKind::Land;
                out.emplace(board::ItemReference{i, std::nullopt}, std::move(opening));
            }
        }
        return out;
    }

    LayerCopper maskOpenings(const DrcInputs& inputs, const std::string& mask, const std::string& copper, const std::vector<std::size_t>& items,
                             std::vector<Error>& warnings) {
        LayerCopper out;
        const auto grow = [&](const board::ItemReference& reference, LayerItem& item) {
            const double margin = maskMargin(inputs, reference, mask);
            BRep2d grown = margin == 0.0 ? std::move(item.shape) : item.shape.expanded(margin);
            if (!grown.loops.empty()) {
                LayerItem opening = measured(std::move(grown));
                opening.kind = item.kind;
                out.emplace(reference, std::move(opening));
            }
        };
        LayerCopper drawn = copperOn(inputs, mask, items, warnings);
        for (auto& [reference, item] : drawn) {
            // Graphics, text and zones' stored fills open the mask as they are drawn there.
            if (item.kind == CopperKind::Graphic || item.kind == CopperKind::Text || item.kind == CopperKind::Zone) {
                out.emplace(reference, std::move(item));
            } else if (item.kind == CopperKind::Land && reference.child) {
                grow(reference, item);
            }
        }
        // Outer copper showing through the mask: its copper, grown by its margin.
        if (copper.empty()) {
            return out;
        }
        std::vector<std::size_t> exposing;
        for (const std::size_t i : items) {
            if (holdsExposing(inputs.board.items()[i], mask)) {
                exposing.push_back(i);
            }
        }
        if (exposing.empty()) {
            return out;
        }
        LayerCopper shown = copperOn(inputs, copper, exposing, warnings);
        for (auto& [reference, item] : shown) {
            if (exposedMaskOf(inputs.board, reference) == mask) {
                grow(reference, item);
            }
        }
        return out;
    }

    // --- checking the mask --------------------------------------------------------------

    namespace {

        /// An opening in one side's mask, as it is known before it is drawn.
        struct Opening {
            board::ItemReference owner;
            /// Where it can be: its owner's box, grown by the most its margin can be.
            geo::Box2d box;
        };

        /// How two openings stand: apart, meeting, or apart by less than the board's least web.
        enum class Pairing : std::int64_t {
            Apart,
            Meet,
            TooNear,
        };

        /// What one opening, drawn, reaches.
        struct Exposed {
            bool drawn = false;
            /// Whether it is the opening of copper that shows through it, a pad, a via or outer copper
            /// naming the mask, rather than a simple aperture of the mask alone: a graphic, text, a zone's
            /// fill, or a pad with no copper here.
            bool own = false;
            /// Copper of other items: what shows, and what is nearer than the mask-to-copper clearance.
            std::vector<board::ItemReference> others{};
        };

        /// One side of the board: its mask and outer copper, and what is to be compared there.
        struct Side {
            std::string mask;
            std::string copper;
            bool front = true;
            std::vector<Opening> openings{};
            /// The openings vias not tented on this side make, by via.
            LayerCopper vias{};
            /// The top-level items whose openings, and whose copper, are needed.
            std::vector<std::size_t> maskItems{};
            std::vector<std::size_t> copperItems{};
            /// By opening: the other copper near enough to be reached by it.
            std::vector<std::vector<board::ItemReference>> near{};
            /// Openings near enough to meet or to come nearer than the least web, first first.
            std::vector<std::pair<std::size_t, std::size_t>> pairs{};
        };

        /// A bridge to report: the simple aperture it was found through, if one, the two items it joins,
        /// and what was found of them.
        struct Bridge {
            std::optional<board::ItemReference> aperture;
            board::ItemReference first;
            board::ItemReference second;
            /// The two shapes whose overlap is where it is, of two found directly: an opening, and
            /// another opening or else copper.
            std::optional<board::ItemReference> opening{};
            board::ItemReference other{};
            bool otherIsCopper = false;
        };

    }  // namespace

    /// What the checks hold while they run.
    struct MaskChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        bool runs = false;
        /// The least web of mask two openings may leave between them, the board's `solder_mask_min_width`:
        /// with none, or 0, openings are not compared with each other at all.
        double width = 0.0;
        /// How near copper must come to an opening to be reached by it: the board's
        /// `solder_mask_to_copper_clearance`, if more than nothing.
        double toCopper = 0.0;
        std::vector<Side> sides;

        [[nodiscard]] const Board& board() const { return inputs.board; }

        /// The footprint of the item at `reference`, if it is in one.
        [[nodiscard]] const board::FootprintInstanceItem* footprintOf(const board::ItemReference& reference) const {
            return reference.child ? qicad::getIf<board::FootprintInstanceItem>(&board().items()[reference.item]) : nullptr;
        }

        /// Whether what is found through the opening of the item at `reference` is not reported: it is
        /// of a footprint with `allow_soldermask_bridges`.
        [[nodiscard]] bool allowedThrough(const board::ItemReference& reference) const {
            const auto* footprint = footprintOf(reference);
            return footprint && std::ranges::find(footprint->footprint.attributes, "allow_soldermask_bridges") != footprint->footprint.attributes.end();
        }

        /// Whether `a` and `b` may share an opening: pads of one net-tie group, pads of one footprint and
        /// number, which are one pad, or items of one footprint where the board allows bridges in them.
        [[nodiscard]] bool exempt(const board::ItemReference& a, const board::ItemReference& b) const {
            if (inputs.clearances.netTied(a, b)) {
                return true;
            }
            if (!a.child || !b.child || a.item != b.item) {
                return false;
            }
            const auto& setup = board().setup();
            if (setup && setup->allowSoldermaskBridgesInFootprints.value_or(false)) {
                return true;
            }
            const auto& children = footprintOf(a)->footprint.items;
            const auto* first = qicad::getIf<board::PadItem>(&children[*a.child]);
            const auto* second = qicad::getIf<board::PadItem>(&children[*b.child]);
            return first && second && !first->number.empty() && first->number == second->number;
        }

        /// Whether a `bridged_mask` rule of `(severity ignore)` is the last such rule selecting `reference`
        /// tested on `layer`: the mask for an opening, the outer copper for copper an opening reaches.
        [[nodiscard]] bool ignored(const board::ItemReference& reference, const std::string& layer) const {
            const auto rule = inputs.clearances.ruleSelecting(ConstraintType::BridgedMask, reference, layer);
            return rule && rule->severity == customRules::Severity::Ignore;
        }

        /// Whether two items found directly, by an opening reaching the other's copper or by two openings,
        /// are a candidate: not on one net, an item with none being on none in common, and not exempt.
        [[nodiscard]] bool directCandidate(const board::ItemReference& a, const board::ItemReference& b) const {
            const std::string first = netOf(board(), a);
            return a != b && (first.empty() || first != netOf(board(), b)) && !exempt(a, b);
        }

        /// Whether `opening` reaches `copper` of another item: showing some of it, or nearer to it than
        /// the mask-to-copper clearance.
        [[nodiscard]] bool reaches(const LayerItem& opening, const LayerItem& copper) const {
            if (overlapOf(opening, copper)) {
                return true;
            }
            // Exactly that far does not.
            if (toCopper > 0.0 && gapBetween(opening.box, copper.box) < toCopper) {
                const std::optional<Separation> apart = separationOf(copper, opening, toCopper);
                return apart && (apart->contact || apart->distance < toCopper - arithmeticNoise);
            }
            return false;
        }

        /// How two openings stand to each other.
        [[nodiscard]] Pairing pairingOf(const LayerItem& first, const LayerItem& second) const {
            const double within = std::max(width, meeting);
            if (gapBetween(first.box, second.box) > within) {
                return Pairing::Apart;
            }
            const std::optional<Separation> apart = separationOf(first, second, within);
            if (!apart) {
                return Pairing::Apart;
            }
            if (apart->contact) {
                return Pairing::Meet;
            }
            // Exactly the width passes.
            return apart->distance < width - arithmeticNoise ? Pairing::TooNear : Pairing::Apart;
        }

        /// The opening of the item at `reference` in the mask of `side`, if it is among those drawn.
        [[nodiscard]] static const LayerItem* openingOf(const Side& side, const board::ItemReference& reference, const LayerCopper& openings) {
            if (const auto via = side.vias.find(reference); via != side.vias.end()) {
                return &via->second;
            }
            const auto opening = openings.find(reference);
            return opening == openings.end() ? nullptr : &opening->second;
        }

        /// Adds the violation of `bridge`, on the side's mask at the middle of where its two items come
        /// nearest: by their copper on the outer layer, or for one with none, its opening.
        void reportBridge(const Side& side, const Bridge& bridge, const LayerCopper& copper, const LayerCopper& openings,
                          std::vector<drc::Violation>& found) const {
            const auto [first, second] =
                before(board(), bridge.second, bridge.first) ? std::pair(bridge.second, bridge.first) : std::pair(bridge.first, bridge.second);
            const auto bodyOf = [&](const board::ItemReference& reference) -> const LayerItem* {
                if (const auto at = copper.find(reference); at != copper.end()) {
                    return &at->second;
                }
                if (const auto at = side.vias.find(reference); at != side.vias.end()) {
                    return &at->second;
                }
                const auto at = openings.find(reference);
                return at == openings.end() ? nullptr : &at->second;
            };
            const LayerItem* one = bodyOf(first);
            const LayerItem* other = bodyOf(second);
            Point2d point;
            if (one && other) {
                const geo::Box2d both{
                    Point2d{std::min(one->box.start.x(), other->box.start.x()), std::min(one->box.start.y(), other->box.start.y())},
                    Point2d{std::max(one->box.end.x(), other->box.end.x()), std::max(one->box.end.y(), other->box.end.y())}};
                const std::optional<Nearest> nearest = nearestBetween(*one, *other, (both.end - both.start).magnitude());
                point = nearest ? (nearest->first + nearest->second) / 2.0 : one->box.start;
            } else {
                point = positionOn(board(), first);
            }
            const Reporting reporting = reportingOf(inputs, Check::SolderMaskBridge, std::nullopt);
            drc::Violation violation;
            violation.check = Check::SolderMaskBridge;
            violation.severity = reporting.severity;
            // The simple aperture, if there is one, and then the two items, ascending.
            std::vector<board::ItemReference> items;
            if (bridge.aperture) {
                items.push_back(*bridge.aperture);
            }
            items.push_back(first);
            items.push_back(second);
            std::vector<Uuid> uuids;
            for (const board::ItemReference& reference : items) {
                const Uuid uuid = uuidOf(board(), reference);
                violation.items.push_back({reference, uuid, drc::WholeItem{}, netOf(board(), reference)});
                uuids.push_back(uuid);
            }
            // Where the opening overlaps what it was found to.
            std::optional<BRep2d> region;
            if (bridge.opening) {
                const LayerItem* opening = openingOf(side, *bridge.opening, openings);
                const auto shown = copper.find(bridge.other);
                const LayerItem* met = !bridge.otherIsCopper ? openingOf(side, bridge.other, openings) : shown != copper.end() ? &shown->second : nullptr;
                region = opening && met ? overlapOf(*opening, *met) : std::nullopt;
            }
            violation.locations = {drc::Location{std::nullopt, point, side.mask, std::move(region)}};
            // The mask layer is where it shows, not part of what it is: the marker has none.
            // A bridge carries no measurement: how near the openings came only made them a candidate.
            violation.marker = markerOf(Check::SolderMaskBridge, point, uuids);
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Adds to `found` the bridges on `side`, from what each opening reaches and which openings meet
        /// or come too near.
        void findBridges(const Side& side, const std::vector<Exposed>& exposed, const std::vector<Pairing>& pairings, std::vector<Bridge>& found) const {
            // Two items found directly, each pair once however often it is found: first by two openings
            // nearer than the least web, then by an opening reaching another's copper.
            std::map<std::pair<board::ItemReference, board::ItemReference>, Bridge> direct;
            const auto keep = [&](const board::ItemReference& a, const board::ItemReference& b, bool copper) {
                const auto ordered = before(board(), b, a) ? std::pair(b, a) : std::pair(a, b);
                direct.try_emplace(ordered, Bridge{std::nullopt, ordered.first, ordered.second, a, b, copper});
            };
            for (std::size_t k = 0; k < pairings.size(); ++k) {
                const auto [a, b] = side.pairs[k];
                // Only two openings of copper are compared: a simple aperture has no copper of its own to
                // bridge, and is found through what it collects.
                if (pairings[k] == Pairing::Apart || !exposed[a].own || !exposed[b].own) {
                    continue;
                }
                const board::ItemReference& ownerA = side.openings[a].owner;
                const board::ItemReference& ownerB = side.openings[b].owner;
                // *Evaluated through the first of the two by UUID, whose footprint's allowance alone counts:
                // KiCad's direction follows its own traversal, which no file says, so may differ.
                // `bridged_mask` tested on the mask for both.
                const board::ItemReference& through = before(board(), ownerB, ownerA) ? ownerB : ownerA;
                if (directCandidate(ownerA, ownerB) && !allowedThrough(through) && !(ignored(ownerA, side.mask) && ignored(ownerB, side.mask))) {
                    keep(ownerA, ownerB, false);
                }
            }
            for (std::size_t k = 0; k < exposed.size(); ++k) {
                if (!exposed[k].own) {
                    continue;
                }
                const board::ItemReference& owner = side.openings[k].owner;
                for (const board::ItemReference& reached : exposed[k].others) {
                    // Evaluated through the opening's item; `bridged_mask` tested on the mask for it, and on the
                    // outer copper for the copper it reaches.
                    if (directCandidate(owner, reached) && !allowedThrough(owner) &&
                        !(ignored(owner, side.mask) && ignored(reached, side.copper))) {
                        keep(owner, reached, true);
                    }
                }
            }
            for (const auto& [items, bridge] : direct) {
                found.push_back(bridge);
            }
        }

        /// Adds to `found` the bridges simple apertures on `side` make.
        void findApertures(const Side& side, const std::vector<Exposed>& exposed, const std::vector<Pairing>& pairings, std::vector<Bridge>& found) const {
            // A simple aperture collects what it reaches, copper and the pads, vias and outer copper whose
            // openings it meets, touching included, and joins each two items of two named nets among them.
            std::vector<std::vector<board::ItemReference>> reached(exposed.size());
            for (std::size_t k = 0; k < exposed.size(); ++k) {
                reached[k] = exposed[k].others;
            }
            for (std::size_t k = 0; k < pairings.size(); ++k) {
                const auto [a, b] = side.pairs[k];
                if (pairings[k] == Pairing::Meet && exposed[a].own != exposed[b].own) {
                    const std::size_t aperture = exposed[a].own ? b : a;
                    reached[aperture].push_back(side.openings[exposed[a].own ? a : b].owner);
                }
            }
            for (std::size_t k = 0; k < exposed.size(); ++k) {
                const board::ItemReference& aperture = side.openings[k].owner;
                if (!exposed[k].drawn || exposed[k].own || reached[k].size() < 2 || allowedThrough(aperture) || ignored(aperture, side.mask)) {
                    continue;
                }
                // What it collects, once each, by UUID; reporting all of a track's errors is not offered, so it
                // keeps no more than one track or routed arc, *the first by UUID.
                std::vector<board::ItemReference> collected = reached[k];
                std::ranges::sort(collected, [&](const board::ItemReference& a, const board::ItemReference& b) { return before(board(), a, b); });
                collected.erase(std::unique(collected.begin(), collected.end()), collected.end());
                bool track = false;
                std::erase_if(collected, [&](const board::ItemReference& reference) {
                    if (copperKind(board(), reference) != CopperKind::Track) {
                        return false;
                    }
                    return std::exchange(track, true);
                });
                // Each two of them on two named nets, not exempt, is a bridge of the two with the aperture.
                for (std::size_t i = 0; i < collected.size(); ++i) {
                    const std::string first = netOf(board(), collected[i]);
                    if (first.empty()) {
                        continue;
                    }
                    for (std::size_t j = i + 1; j < collected.size(); ++j) {
                        const std::string second = netOf(board(), collected[j]);
                        if (!second.empty() && second != first && !exempt(collected[i], collected[j])) {
                            found.push_back(Bridge{aperture, collected[i], collected[j]});
                        }
                    }
                }
            }
        }
    };

    bool MaskChecks::covers(Check check) noexcept {
        return check == Check::SolderMaskBridge;
    }

    MaskChecks::MaskChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        data.runs = inputs.rules.checks.contains(Check::SolderMaskBridge);
        if (!data.runs) {
            return;
        }
        const Board& board = inputs.board;
        const board::SpatialIndex& index = inputs.index;
        const auto& setup = board.setup();
        data.width = quantized(std::max(setup ? setup->solderMaskMinWidth.value_or(0.0) : 0.0, 0.0));
        data.toCopper = quantized(std::max(setup ? setup->solderMaskToCopperClearance.value_or(0.0) : 0.0, 0.0));
        const double widest = widestMaskMargin(inputs);
        const auto hasLayer = [&](const std::string& name) {
            return std::ranges::find(board.layers(), name, &board::LayerDefinition::name) != board.layers().end();
        };

        for (const bool front : {true, false}) {
            Side side{front ? "F.Mask" : "B.Mask", front ? "F.Cu" : "B.Cu", front};
            // With no mask on the side, nothing is open in it.
            if (!hasLayer(side.mask)) {
                continue;
            }
            const bool hasCopper = std::ranges::find(stack, side.copper) != stack.end();
            if (!hasCopper) {
                side.copper.clear();
            }
            for (const auto& entry : index.entries(side.mask)) {
                if (opensMask(board, entry.reference)) {
                    const bool pad = copperKind(board, entry.reference) == CopperKind::Land;
                    side.openings.push_back({entry.reference, pad ? grownBy(entry.box, widest) : entry.box});
                    side.maskItems.push_back(entry.reference.item);
                }
            }
            // A zone's stored fill there is an opening too, where the fill is.
            for (const FilledZone& zone : filledZonesOn(inputs, side.mask)) {
                side.openings.push_back({zone.reference, zone.box});
                side.maskItems.push_back(zone.reference.item);
            }
            // So is outer copper naming the mask, grown from its copper.
            if (hasCopper) {
                for (const auto& entry : index.entries(side.copper)) {
                    if (exposedMaskOf(board, entry.reference) == side.mask) {
                        side.openings.push_back({entry.reference, grownBy(entry.box, widest)});
                        side.maskItems.push_back(entry.reference.item);
                    }
                }
            }
            side.vias = viaOpenings(inputs, stack, side.copper);
            for (const auto& [reference, opening] : side.vias) {
                side.openings.push_back({reference, opening.box});
            }
            if (side.openings.empty()) {
                continue;
            }
            std::vector<geo::Box2d> boxes;
            boxes.reserve(side.openings.size());
            for (const Opening& opening : side.openings) {
                boxes.push_back(opening.box);
                side.copperItems.push_back(opening.owner.item);
            }
            const geo::BoxTree<2, double> tree(boxes);

            // Openings that may meet, or come nearer than the least web.
            for (std::size_t i = 0; i < side.openings.size(); ++i) {
                for (const std::size_t j : tree.overlapping(grownBy(side.openings[i].box, data.width + meeting))) {
                    if (j > i) {
                        side.pairs.emplace_back(i, j);
                    }
                }
            }
            std::ranges::sort(side.pairs);

            // The copper that each may reach.
            side.near.resize(side.openings.size());
            if (hasCopper) {
                const std::vector<FilledZone> zones = filledZonesOn(inputs, side.copper);
                for (std::size_t i = 0; i < side.openings.size(); ++i) {
                    const Opening& opening = side.openings[i];
                    for (const auto& entry : index.overlapping(side.copper, grownBy(opening.box, data.toCopper + meeting))) {
                        const CopperKind kind = copperKind(board, entry.reference);
                        if (entry.reference != opening.owner && kind != CopperKind::None && kind != CopperKind::Zone) {
                            side.near[i].push_back(entry.reference);
                            side.copperItems.push_back(entry.reference.item);
                        }
                    }
                    for (const FilledZone& zone : zones) {
                        if (gapBetween(zone.box, opening.box) <= data.toCopper + meeting) {
                            side.near[i].push_back(zone.reference);
                            side.copperItems.push_back(zone.reference.item);
                        }
                    }
                }
            } else {
                side.copperItems.clear();
            }
            for (auto* items : {&side.maskItems, &side.copperItems}) {
                std::ranges::sort(*items);
                items->erase(std::ranges::unique(*items).begin(), items->end());
            }
            data.sides.push_back(std::move(side));
        }
    }

    MaskChecks::~MaskChecks() = default;

    std::size_t MaskChecks::total() const noexcept {
        std::size_t out = 0;
        for (const Side& side : _data->sides) {
            out += side.openings.size() + side.pairs.size();
        }
        return out;
    }

    bool MaskChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        std::vector<drc::Violation> found;
        // By what was found, its side: 0 the back, 1 the front.
        std::vector<std::size_t> sides;
        for (const Side& side : data.sides) {
            if (stopped(data.inputs)) {
                return false;
            }
            const DrcInputs& inputs = data.inputs;
            const DrcScope* scope = inputs.scope;
            // Whether each opening is that of copper showing through it, 1 for one drawn and 2 more for
            // that; whether each copper near one is reached; and how each two stand.
            KeptWork ownWork(inputs, RuleWork::MaskOwn, side.mask, side.openings.size(), [&](std::size_t k) { return WorkKey{side.openings[k].owner, side.openings[k].owner}; },
                             [&](std::size_t k) -> std::optional<DrcScope::Was> {
                                 const board::ItemReference& owner = side.openings[k].owner;
                                 if (!scope->stands(owner) || !scope->fillStands(owner, side.mask) || !scope->fillStands(owner, side.copper)) {
                                     return std::nullopt;
                                 }
                                 return DrcScope::Was{{scope->before(owner), scope->before(owner)}};
                             });
            std::vector<std::pair<std::size_t, board::ItemReference>> reaching;
            for (std::size_t k = 0; k < side.near.size(); ++k) {
                for (const board::ItemReference& reference : side.near[k]) {
                    reaching.emplace_back(k, reference);
                }
            }
            const auto reachOf = [&](std::size_t k) { return WorkKey{side.openings[reaching[k].first].owner, reaching[k].second}; };
            KeptWork reachWork(inputs, RuleWork::MaskReach, side.mask, reaching.size(), reachOf, [&](std::size_t k) {
                const WorkKey key = reachOf(k);
                return scope->was(key.a, side.mask, key.b, side.copper);
            });
            KeptWork pairWork(inputs, RuleWork::MaskPair, side.mask, side.pairs.size(),
                              [&](std::size_t k) { return WorkKey{side.openings[side.pairs[k].first].owner, side.openings[side.pairs[k].second].owner}; });
            // What of them has to be drawn.
            std::vector<std::size_t> maskItems = side.maskItems;
            std::vector<std::size_t> copperItems = side.copperItems;
            if (scope) {
                maskItems.clear();
                copperItems.clear();
                const auto open = [&](std::size_t k) {
                    if (!side.vias.contains(side.openings[k].owner)) {
                        maskItems.push_back(side.openings[k].owner.item);
                    }
                };
                for (std::size_t k = 0; k < side.openings.size(); ++k) {
                    if (!ownWork.stands(k)) {
                        open(k);
                        copperItems.push_back(side.openings[k].owner.item);
                    }
                }
                for (std::size_t k = 0; k < reaching.size(); ++k) {
                    if (!reachWork.stands(k)) {
                        open(reaching[k].first);
                        copperItems.push_back(reaching[k].second.item);
                    }
                }
                for (std::size_t k = 0; k < side.pairs.size(); ++k) {
                    if (!pairWork.stands(k)) {
                        open(side.pairs[k].first);
                        open(side.pairs[k].second);
                    }
                }
                for (auto* items : {&maskItems, &copperItems}) {
                    std::ranges::sort(*items);
                    items->erase(std::ranges::unique(*items).begin(), items->end());
                }
                if (side.copperItems.empty()) {
                    copperItems.clear();
                }
            }
            const LayerCopper drawn = maskOpenings(inputs, side.mask, side.copper, maskItems, report.warnings);
            const LayerCopper copper = copperItems.empty() ? LayerCopper{} : copperOn(inputs, side.copper, copperItems, report.warnings);
            const auto shapeOf = [&](std::size_t k) { return Data::openingOf(side, side.openings[k].owner, drawn); };
            const auto own = [&](std::size_t k, std::vector<drc::Violation>&) {
                if (const LayerItem* opening = shapeOf(k)) {
                    const auto at = copper.find(side.openings[k].owner);
                    ownWork.note(k, at != copper.end() && overlapOf(*opening, at->second) ? 3 : 1);
                }
            };
            const auto reach = [&](std::size_t k, std::vector<drc::Violation>&) {
                const LayerItem* opening = shapeOf(reaching[k].first);
                const auto other = copper.find(reaching[k].second);
                reachWork.note(k, opening && other != copper.end() && data.reaches(*opening, other->second) ? 1 : 0);
            };
            const auto pair = [&](std::size_t k, std::vector<drc::Violation>&) {
                const LayerItem* first = shapeOf(side.pairs[k].first);
                const LayerItem* second = shapeOf(side.pairs[k].second);
                pairWork.note(k, static_cast<std::int64_t>(first && second ? data.pairingOf(*first, *second) : Pairing::Apart));
            };
            // What is reached is counted with its openings.
            const Advanced uncounted = [](std::size_t) {};
            if (!inBatches(inputs, report, ownWork, own, advanced) || !inBatches(inputs, report, reachWork, reach, uncounted) || !inBatches(inputs, report, pairWork, pair, advanced)) {
                return false;
            }
            std::vector<Exposed> exposed(side.openings.size());
            for (std::size_t k = 0; k < exposed.size(); ++k) {
                exposed[k].drawn = ownWork.value(k) != 0;
                exposed[k].own = ownWork.value(k) == 3;
            }
            for (std::size_t k = 0; k < reaching.size(); ++k) {
                if (reachWork.value(k) != 0) {
                    exposed[reaching[k].first].others.push_back(reaching[k].second);
                }
            }
            std::vector<Pairing> pairings(side.pairs.size());
            for (std::size_t k = 0; k < pairings.size(); ++k) {
                pairings[k] = static_cast<Pairing>(pairWork.value(k));
            }
            // Openings meeting or too near are compared only where the board sets a least web; a simple
            // aperture's meeting a pad's opening is what it reaches either way.
            std::vector<Bridge> bridges;
            data.findBridges(side, exposed, data.width > 0.0 ? pairings : std::vector<Pairing>(pairings.size(), Pairing::Apart), bridges);
            data.findApertures(side, exposed, pairings, bridges);
            // Where each is takes the shapes of what it joins, some of which may not have been drawn.
            if (scope && !bridges.empty()) {
                std::vector<std::size_t> joinedItems;
                for (const Bridge& bridge : bridges) {
                    joinedItems.push_back(bridge.first.item);
                    joinedItems.push_back(bridge.second.item);
                }
                std::ranges::sort(joinedItems);
                joinedItems.erase(std::ranges::unique(joinedItems).begin(), joinedItems.end());
                const LayerCopper openings = maskOpenings(inputs, side.mask, side.copper, joinedItems, report.warnings);
                const LayerCopper joinedCopper = side.copper.empty() ? LayerCopper{} : copperOn(inputs, side.copper, joinedItems, report.warnings);
                for (const Bridge& bridge : bridges) {
                    data.reportBridge(side, bridge, joinedCopper, openings, found);
                }
            } else {
                for (const Bridge& bridge : bridges) {
                    data.reportBridge(side, bridge, copper, drawn, found);
                }
            }
            sides.resize(found.size(), side.front ? 1 : 0);
        }
        // A run reports no more than 199 bridges, a limit of the checker's, with nothing said of the rest: those
        // first by side, the back's before the front's as KiCad numbers its layers, then by three UUIDs sorted by
        // their bytes, a pair's third nil, then by X and then Y. What `bridged_mask` ignores was never found;
        // exclusions mark what is kept, and choose nothing.
        constexpr std::size_t cap = 199;
        if (found.size() > cap) {
            // A UUID's bytes, as its hex digits in lower case; one not canonical, by its text.
            const auto bytesOf = [](const Uuid& uuid) {
                if (!uuid.isCanonical()) {
                    return uuid.str();
                }
                std::string out;
                for (const char c : uuid.str()) {
                    if (c != '-') {
                        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
                    }
                }
                return out;
            };
            const auto key = [&](const std::pair<std::size_t, drc::Violation>& entry) {
                std::array<std::string, 3> uuids{std::string(32, '0'), std::string(32, '0'), std::string(32, '0')};
                for (std::size_t k = 0; k < std::min<std::size_t>(entry.second.items.size(), 3); ++k) {
                    uuids[k] = bytesOf(entry.second.items[k].uuid);
                }
                std::ranges::sort(uuids);
                const Point2d& at = entry.second.locations.front().point;
                return std::tuple(entry.first, std::move(uuids), at.x(), at.y());
            };
            std::vector<std::pair<std::size_t, drc::Violation>> keyed;
            keyed.reserve(found.size());
            for (std::size_t k = 0; k < found.size(); ++k) {
                keyed.emplace_back(sides[k], std::move(found[k]));
            }
            std::ranges::stable_sort(keyed, [&](const auto& a, const auto& b) { return key(a) < key(b); });
            keyed.resize(cap);
            found.clear();
            for (auto& entry : keyed) {
                found.push_back(std::move(entry.second));
            }
        }
        report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        return true;
    }

}  // namespace qicad::detail
