/// @file
/// Checking a board's drilled holes: how near they come to copper and to each
/// other, how big they are, the lands round them, and stacks of microvias.
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Board/Versions.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// The specification's `hole_clearance` where nothing else gives one.
        constexpr double builtInHoleClearance = 0.25;

        /// The bounds a land or hole is held to.
        struct Limits {
            std::optional<Requirement> min;
            std::optional<Requirement> max;
        };

        /// The primary drill of a via or pad.
        struct DrilledHole {
            board::ItemReference reference;
            Uuid uuid;
            std::string net;
            const board::ViaItem* via = nullptr;
            const board::PadItem* pad = nullptr;
            /// Its shape on the board.
            LayerItem shape;
            Point2d centre;
            /// How narrow and how long it is across, the same for a round one.
            double minor = 0.0;
            double major = 0.0;
            /// The positions in the stack of the first and last copper layers it goes through.
            std::size_t first = 0;
            std::size_t last = 0;
            /// Whether its footprint has net-tie groups.
            bool inNetTie = false;
            /// By position in the stack: its shape where a backdrill or post-machining
            /// makes it more than the primary drill.
            std::map<std::size_t, LayerItem> widened;
            /// The largest hole made here, if that is more than the primary drill.
            std::optional<LayerItem> largest;
            /// How deep it is, if that is known and asked for.
            std::optional<double> depth;
            /// Whether it has post-machining with no stackup to say how far in it reaches.
            bool machiningUnplaced = false;

            [[nodiscard]] bool plated() const { return via != nullptr || pad->type == board::PadType::ThroughHole; }

            [[nodiscard]] bool microvia() const { return via != nullptr && via->type == board::ViaType::Micro; }

            /// Its effective shape on the layer at `layer` of the stack.
            [[nodiscard]] const LayerItem& shapeOn(std::size_t layer) const {
                const auto found = widened.find(layer);
                return found == widened.end() ? shape : found->second;
            }

            [[nodiscard]] const LayerItem& largestShape() const { return largest ? *largest : shape; }
        };

        /// The form `name` holds of those a record kept unread, if any.
        const sexpr::List* keptForm(const Extra& extra, std::string_view name) {
            for (const auto& kept : extra) {
                if (const auto* form = qicad::getIf<Unrecognized>(&kept); form && form->name() == name && nodeOf(*form).isList()) {
                    return &nodeOf(*form).list();
                }
            }
            return nullptr;
        }

        /// The one atom of the form `name`, if it is there.
        std::optional<std::string> keptAtom(const Extra& extra, std::string_view name) {
            const sexpr::List* form = keptForm(extra, name);
            return form && form->args.size() == 1 && form->args[0].isAtom() ? std::optional(form->args[0].atom().value) : std::nullopt;
        }

        /// The number that `node` is, if it is one.
        std::optional<double> keptNumber(const sexpr::Node& node) {
            if (!node.isAtom()) {
                return std::nullopt;
            }
            double out = 0.0;
            const std::string& text = node.atom().value;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), out);
            return parsed.ec == std::errc{} ? std::optional(out) : std::nullopt;
        }

        /// `(origin (xy X Y))`, where a reader may take its absence as the board's origin.
        Point2d keptOrigin(const Extra& extra) {
            const sexpr::List* origin = keptForm(extra, "origin");
            if (!origin || origin->args.size() != 1 || !origin->args[0].isList() || origin->args[0].list().args.size() != 2) {
                return {};
            }
            const auto x = keptNumber(origin->args[0].list().args[0]);
            const auto y = keptNumber(origin->args[0].list().args[1]);
            return x && y ? Point2d{*x, *y} : Point2d{};
        }

    }  // namespace

    LayerItem holeItem(BRep2d shape) {
        LayerItem out;
        out.box = shape.boundingBox();
        for (const auto& loop : shape.loops) {
            out.edges += loop.edges.size();
        }
        out.shape = std::move(shape);
        return out;
    }

    namespace {

        /// The board's holes, in board order, and so by reference.
        std::vector<DrilledHole> holesOf(const Board& board, const std::vector<std::string>& stack) {
            std::vector<DrilledHole> out;
            if (stack.empty()) {
                return out;
            }
            const LayerDepths depths = layerDepths(board, stack);
            const auto& items = board.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto* via = qicad::getIf<board::ViaItem>(&items[i]);
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items[i]);
                if (!via && !footprint) {
                    continue;
                }
                std::size_t first = 0;
                std::size_t last = stack.size() - 1;
                if (via && via->layers) {
                    const auto start = std::ranges::find(stack, via->layers->start);
                    const auto end = std::ranges::find(stack, via->layers->end);
                    if (start == stack.end() || end == stack.end()) {
                        continue;
                    }
                    first = static_cast<std::size_t>(std::min(start, end) - stack.begin());
                    last = static_cast<std::size_t>(std::max(start, end) - stack.begin());
                }
                for (auto& [child, shape] : drilledHoles(items[i], stack[first], stack)) {
                    DrilledHole hole;
                    hole.reference = {i, child};
                    hole.uuid = uuidOf(board, hole.reference);
                    hole.net = netOf(board, hole.reference);
                    hole.via = via;
                    if (via) {
                        hole.minor = hole.major = via->drill.value_or(0.0);
                    } else if (child) {
                        hole.pad = qicad::getIf<board::PadItem>(&footprint->footprint.items[*child]);
                        if (!hole.pad) {
                            continue;
                        }
                        const Vector2d size = drillSize(*hole.pad, *footprint);
                        hole.minor = std::min(size.x(), size.y());
                        hole.major = std::max(size.x(), size.y());
                        hole.inNetTie = !footprint->footprint.netTiePadGroups.empty();
                    } else {
                        continue;
                    }
                    hole.shape = holeItem(std::move(shape));
                    hole.centre = Point2d{(hole.shape.box.start.x() + hole.shape.box.end.x()) / 2.0, (hole.shape.box.start.y() + hole.shape.box.end.y()) / 2.0};
                    hole.first = first;
                    hole.last = last;
                    const HoleOpenings openings = via ? holeOpenings(*via, stack, depths) : holeOpenings(*hole.pad, *footprint, stack, depths);
                    hole.machiningUnplaced = openings.needsStackup;
                    if (openings.largest > hole.minor) {
                        hole.largest = holeItem(openedHole(hole.shape.shape, openings.largest));
                    }
                    for (std::size_t l = first; l <= last && l < openings.onLayer.size(); ++l) {
                        if (openings.onLayer[l] > hole.minor) {
                            hole.widened.emplace(l, holeItem(openedHole(hole.shape.shape, openings.onLayer[l])));
                        }
                    }
                    out.push_back(std::move(hole));
                }
            }
            return out;
        }

        /// How deep `via`'s hole from `first` to `last` of the stack is: from the outer
        /// face of the uppermost foil it reaches, through what lies between, to the near
        /// face of the other, or through that too for a through via.
        std::optional<double> viaDepth(const board::ViaItem& via, const board::Stackup& stackup, const std::vector<std::string>& stack, std::size_t first, std::size_t last) {
            const auto foil = [&](const std::string& name) -> std::optional<double> {
                const auto found = std::ranges::find(stackup.layers, name, &board::StackupLayer::name);
                return found == stackup.layers.end() ? std::nullopt : stackupThickness(*found);
            };
            const auto start = foil(stack[first]);
            if (!start) {
                return std::nullopt;
            }
            double out = *start;
            bool inside = false;
            for (const auto& layer : stackup.layers) {
                if (inside && layer.name == stack[last]) {
                    if (via.type != board::ViaType::Through) {
                        return out;
                    }
                    const auto far = stackupThickness(layer);
                    return far ? std::optional(out + *far) : std::nullopt;
                }
                if (inside && stackupBody(layer)) {
                    const auto thickness = stackupThickness(layer);
                    if (!thickness) {
                        return std::nullopt;
                    }
                    out += *thickness;
                }
                inside = inside || layer.name == stack[first];
            }
            return std::nullopt;
        }

        /// How deep a through-hole pad is: the whole of the copper and dielectric.
        std::optional<double> padDepth(const board::Stackup& stackup) {
            double out = 0.0;
            bool any = false;
            for (const auto& layer : stackup.layers) {
                if (stackupBody(layer)) {
                    const auto thickness = stackupThickness(layer);
                    if (!thickness) {
                        return std::nullopt;
                    }
                    out += *thickness;
                    any = true;
                }
            }
            return any ? std::optional(out) : std::nullopt;
        }

        /// How deep `hole` is by `stackup`.
        std::optional<double> depthOf(const DrilledHole& hole, const board::Stackup& stackup, const std::vector<std::string>& stack) {
            return hole.pad ? padDepth(stackup) : viaDepth(*hole.via, stackup, stack, hole.first, hole.last);
        }

    }  // namespace

    std::optional<Separation> separationOf(const LayerItem& first, const LayerItem& second, double within) {
        const std::optional<Nearest> nearest = nearestBetween(first, second, std::max(within, meeting));
        if (!inContact(first, second, nearest)) {
            return nearest ? std::optional(Separation{nearest->distance, nearest->first, nearest->second, false, std::nullopt}) : std::nullopt;
        }
        std::optional<BRep2d> overlap = sharedArea(first, second);
        if (!overlap && !nearest) {
            return std::nullopt;
        }
        const auto least = overlap ? overlap->leastGridPoint(nanometre) : std::nullopt;
        const Point2d point = least ? *least : overlap ? overlap->boundingBox().start : nearest->first;
        return Separation{0.0, point, point, true, std::move(overlap)};
    }

    namespace {

        /// How wide a ring `land` leaves round `hole` at its narrowest: 0 where the hole
        /// reaches its edge or is not within it.
        double ringWidth(const LayerItem& hole, const BRep2d& land) {
            const LayerItem around = holeItem(land);
            const double across = std::hypot(around.box.end.x() - around.box.start.x(), around.box.end.y() - around.box.start.y());
            const std::optional<Nearest> nearest = nearestBetween(hole, around, across);
            if (!nearest || nearest->distance <= meeting) {
                return 0.0;
            }
            return land.windingAt(BRep2d::startPoint(hole.shape.loops.front().edges.front())) != 0 ? nearest->distance : 0.0;
        }

        /// A hole and what to compare it with, on one layer.
        struct HoleAndCopper {
            std::size_t hole = 0;
            board::ItemReference copper;
        };

        /// What to compare on a layer that is not copper.
        struct OtherLayer {
            std::string name;
            /// The position in the stack of the copper layer nearest it.
            std::size_t nearest = 0;
            std::vector<HoleAndCopper> pairs;
            /// What is compared on it otherwise than as what is drawn there: the bodies of its
            /// tables, or on a courtyard layer, each footprint's enclosed courtyard.
            LayerCopper bodies;
            KeptWork work{};
        };

        /// One record of a padstack, as a land check takes it.
        struct LandRecord {
            /// The layer rules are tried on: empty for a record standing for several,
            /// `ALL_LAYERS` or `Inner`, for which any rule selecting a layer the board has is
            /// eligible.
            std::string ruleLayer;
            /// What a violation calls it: its layer, or `Inner`; nothing for `ALL_LAYERS`.
            std::optional<std::string> name;
            /// The position in the stack of a layer it gives a land to.
            std::size_t layer = 0;
        };

        /// The record of a padstack of `mode` giving the land at `layer` of the stack.
        LandRecord recordAt(const std::optional<board::PadstackMode>& mode, std::size_t layer, const std::vector<std::string>& stack) {
            if (!mode || *mode == board::PadstackMode::Normal) {
                return {{}, std::nullopt, layer};
            }
            if (*mode == board::PadstackMode::FrontInnerBack && layer != 0 && layer + 1 != stack.size()) {
                return {{}, std::string("Inner"), layer};
            }
            return {stack[layer], stack[layer], layer};
        }

        /// The records `hole`, a via's, is checked by: its one with no padstack; each stored
        /// layer of a `custom` one, within its span or not, with the front its `size` gives;
        /// and of `front_inner_back`, the three but for its ghosts: the front only if its
        /// drill starts there, the back only if it ends there, and the inner only on a board
        /// with inner layers.
        std::vector<LandRecord> viaRecords(const DrilledHole& hole, const std::vector<std::string>& stack) {
            std::vector<LandRecord> out;
            const auto& padstack = hole.via->padstack;
            if (!padstack || padstack->mode == board::PadstackMode::Normal) {
                out.push_back(recordAt(std::nullopt, hole.first, stack));
            } else if (padstack->mode == board::PadstackMode::Custom) {
                for (std::size_t l = 0; l < stack.size(); ++l) {
                    if (l == 0 || std::ranges::find(padstack->layers, stack[l], &board::ViaPadstackLayer::name) != padstack->layers.end()) {
                        out.push_back(recordAt(padstack->mode, l, stack));
                    }
                }
            } else {
                const std::size_t last = stack.size() - 1;
                if (hole.first == 0) {
                    out.push_back(recordAt(padstack->mode, 0, stack));
                }
                if (stack.size() > 2) {
                    out.push_back(recordAt(padstack->mode, 1, stack));
                }
                if (hole.last == last && last != 0) {
                    out.push_back(recordAt(padstack->mode, last, stack));
                }
            }
            return out;
        }

    }  // namespace

    /// What the checks hold while they run.
    struct HoleChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        std::vector<DrilledHole> holes;

        bool electrical = false;
        bool physical = false;
        bool holeToHole = false;
        bool coLocated = false;
        bool sizes = false;
        bool aspects = false;
        bool diameters = false;
        bool rings = false;

        /// `hole_clearance` where no rule gives one.
        Requirement holeClearanceFallback;
        /// By position in the stack: what to compare there, and what is there of tables, which
        /// a physical clearance takes apart.
        std::vector<std::vector<HoleAndCopper>> against;
        std::vector<KeptWork> againstWork;
        std::vector<LayerCopper> tables;
        std::vector<Error> warnings;
        /// The same for the layers that are not copper.
        std::vector<OtherLayer> otherLayers;
        /// Positions in `holes` of each pair to compare, the earlier first.
        std::vector<std::pair<std::size_t, std::size_t>> holePairs;
        KeptWork holePairWork;
        /// Each run of `holes` of one top-level item whose lands are to be measured.
        std::vector<std::pair<std::size_t, std::size_t>> landGroups;
        /// Positions in `holes` of each stack's top microvia, and how deep it goes down
        /// its one way.
        std::vector<std::pair<std::size_t, std::size_t>> stackTops;
        /// Positions in `holes` of every microvia in a stack.
        std::vector<std::size_t> stacked;
        /// The stored stackup, or the default for want of one.
        board::Stackup stackup;
        /// How many holes have post-machining with no stackup to say how far in it reaches.
        std::size_t unplacedMachining = 0;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// The hole at `reference`, if there is one.
        [[nodiscard]] std::optional<std::size_t> holeAt(const board::ItemReference& reference) const {
            const auto found = std::ranges::lower_bound(holes, reference, {}, &DrilledHole::reference);
            return found != holes.end() && found->reference == reference ? std::optional(static_cast<std::size_t>(found - holes.begin())) : std::nullopt;
        }

        /// `pairs`, on `layer`, as work to do.
        [[nodiscard]] KeptWork workOf(RuleWork work, const std::string& layer, const std::vector<HoleAndCopper>& pairs) const {
            const auto keyOf = [this, &pairs](std::size_t k) { return WorkKey{holes[pairs[k].hole].reference, pairs[k].copper}; };
            return KeptWork(inputs, work, layer, pairs.size(), keyOf, [&](std::size_t k) -> std::optional<DrcScope::Was> {
                const WorkKey key = keyOf(k);
                auto was = inputs.scope->was(key.a, layer, key.b, layer);
                // A hole opened up reaches beyond where the index has it, so may be near a change
                // it is not seen to be near.
                return was && was->refilled && holes[pairs[k].hole].largest ? std::nullopt : was;
            });
        }

        /// The project's limit `name`, as a minimum, if it gives one.
        [[nodiscard]] std::optional<Requirement> projectMinimum(const char* name) const {
            const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
            const auto found = limits.find(name);
            return found == limits.end() ? std::nullopt : std::optional(Requirement{found->second, {SourceKind::Project, {}}});
        }

        /// The bounds of `bounds`, or if no rule was selected the project's limit `name`,
        /// which a selected rule replaces whichever of its values it states.
        [[nodiscard]] Limits limitsOf(const board::RuleBounds& bounds, const char* name) const {
            Limits out;
            if (!bounds.selected()) {
                out.min = projectMinimum(name);
                return out;
            }
            if (bounds.min) {
                out.min = requirementOf(*bounds.min);
            }
            if (bounds.max) {
                out.max = requirementOf(*bounds.max);
            }
            return out;
        }

        /// Whether `hole_clearance` leaves out `hole` and `copper`: text, which is only there for
        /// a physical clearance; pads of a footprint with one number, being one pad; a pad or a
        /// zone on a net and anything on that net; and a via and routed copper of its net, or
        /// of none like it.
        [[nodiscard]] bool waived(const DrilledHole& hole, const board::ItemReference& copper) const {
            const Board& board = inputs.board;
            const CopperKind kind = copperKind(board, copper);
            if (kind == CopperKind::Text) {
                return true;
            }
            const board::PadItem* pad = nullptr;
            if (kind == CopperKind::Land && copper.child) {
                pad = qicad::getIf<board::PadItem>(&qicad::get<board::FootprintInstanceItem>(board.items()[copper.item]).footprint.items[*copper.child]);
            }
            if (hole.pad != nullptr && pad != nullptr && copper.item == hole.reference.item && !pad->number.empty() && pad->number == hole.pad->number) {
                return true;
            }
            const std::string net = netOf(board, copper);
            if (net != hole.net) {
                return false;
            }
            if (!net.empty() && (hole.pad != nullptr || pad != nullptr || kind == CopperKind::Zone)) {
                return true;
            }
            return hole.via != nullptr && (kind == CopperKind::Track || (kind == CopperKind::Land && pad == nullptr));
        }

        /// Compares `pair`'s hole on the layer `layer`, whose copper or nearest copper is
        /// at `position` of the stack, with what `copper` holds there.
        void compare(const HoleAndCopper& pair, const std::string& layer, std::size_t position, bool onCopper, const LayerCopper& bodies, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const auto body = bodies.find(pair.copper);
            const auto on = copper.find(pair.copper);
            if (body == bodies.end() && on == copper.end()) {
                return;
            }
            const DrilledHole& hole = holes[pair.hole];
            const LayerItem& item = body != bodies.end() ? body->second : on->second;
            const LayerItem& opening = hole.shapeOn(position);
            const Board& board = inputs.board;
            const ClearanceResolver& clearances = inputs.clearances;

            std::optional<Requirement> needed;
            if (onCopper && electrical && !clearances.netTied(hole.reference, pair.copper) && !waived(hole, pair.copper)) {
                const board::RuleBounds bounds = clearances.ruleBounds(ConstraintType::HoleClearance, hole.reference, pair.copper, layer);
                needed = bounds.min ? requirementOf(*bounds.min) : holeClearanceFallback;
            }
            std::optional<Requirement> physically;
            if (physical) {
                if (const board::RuleBounds bounds = clearances.ruleBounds(ConstraintType::PhysicalHoleClearance, hole.reference, pair.copper, layer); bounds.min) {
                    physically = requirementOf(*bounds.min);
                }
            }
            // A bound of nothing or less passes whatever it is measured against.
            const double within = std::max(needed ? needed->value : 0.0, physically ? physically->value : 0.0);
            const double gap = gapBetween(opening.box, item.box);
            if (within <= 0.0 || (gap > 0.0 && gap >= within)) {
                return;
            }

            // The marker's order: UUIDs ascending, or failing that, as on the board.
            const Uuid uuid = uuidOf(board, pair.copper);
            const bool holeFirst = std::tie(hole.uuid, hole.reference) < std::tie(uuid, pair.copper);
            const std::optional<Separation> apart = separationOf(holeFirst ? opening : item, holeFirst ? item : opening, within);
            if (!apart) {
                return;
            }
            const Participant ofHole{hole.reference, hole.uuid, holeFirst ? apart->first : apart->second, drc::Hole{}};
            const Point2d& onItem = holeFirst ? apart->second : apart->first;
            const Participant ofCopper{pair.copper, uuid, onItem, partAt(inputs, layer, pair.copper, onItem)};

            // What a net tie's land permits is no offence, but what is left of it is.
            if (needed && hole.inNetTie) {
                const auto lands = landsAllowing(inputs, copper, hole.reference, pair.copper);
                if (apart->overlap && !lands.empty()) {
                    BRep2d left = *apart->overlap;
                    for (const LayerItem* land : lands) {
                        left = left.subtracted(land->shape);
                    }
                    if (std::abs(left.signedArea()) < leastOverlap) {
                        needed.reset();
                    }
                } else if (std::ranges::any_of(lands, [&](const LayerItem* land) { return landHolds(*land, onItem); })) {
                    needed.reset();
                }
            }

            const auto test = [&](Check check, const std::optional<Requirement>& requirement, double epsilon) {
                if (!requirement || requirement->value <= 0.0 || apart->distance >= quantized(requirement->value) - epsilon - arithmeticNoise) {
                    return;
                }
                const Reporting reporting = reportingOf(inputs, check, requirement->severity);
                drc::Violation violation = pairViolation(board, check, reporting.severity, holeFirst ? ofHole : ofCopper, holeFirst ? ofCopper : ofHole, apart->first, layer);
                if (apart->contact) {
                    violation.locations = {drc::Location{std::nullopt, apart->first, layer, apart->overlap}};
                }
                violation.measurement = drc::Measurement{apart->distance, requirement->value, false, drc::Unit::Millimetres, requirement->source};
                finish(inputs, std::move(violation), reporting.excluded, found);
            };
            test(Check::HoleClearance, needed, inputs.rules.clearanceEpsilon);
            test(Check::PhysicalHoleClearance, physically, 0.0);
        }

        void compareHoles(const std::pair<std::size_t, std::size_t>& pair, std::vector<drc::Violation>& found) const {
            const DrilledHole* first = &holes[pair.first];
            const DrilledHole* second = &holes[pair.second];
            if (std::tie(first->uuid, first->reference) > std::tie(second->uuid, second->reference)) {
                std::swap(first, second);
            }
            const Board& board = inputs.board;
            const double centres = std::hypot(first->centre.x() - second->centre.x(), first->centre.y() - second->centre.y());
            const bool oneCentre = centres < inputs.rules.clearanceEpsilon || (onGrid(first->centre.x()) == onGrid(second->centre.x()) && onGrid(first->centre.y()) == onGrid(second->centre.y()));
            if (coLocated && oneCentre) {
                const Reporting reporting = reportingOf(inputs, Check::HolesCoLocated, std::nullopt);
                finish(inputs,
                       pairViolation(board, Check::HolesCoLocated, reporting.severity, {first->reference, first->uuid, first->centre, drc::Hole{}},
                                     {second->reference, second->uuid, second->centre, drc::Hole{}}, first->centre, std::nullopt),
                       false, found);
                // Only a report that is on stands in for the other.
                if (reporting.severity != Severity::Ignore) {
                    return;
                }
            }
            if (!holeToHole) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::HoleToHole, first->reference, second->reference, std::string());
            const Limits limits = limitsOf(bounds, "min_hole_to_hole");
            if (!limits.min || limits.min->value <= 0.0) {
                return;
            }
            const LayerItem& firstShape = first->largestShape();
            const LayerItem& secondShape = second->largestShape();
            const Requirement& requirement = *limits.min;
            if (gapBetween(firstShape.box, secondShape.box) >= requirement.value) {
                return;
            }
            const std::optional<Separation> apart = separationOf(firstShape, secondShape, requirement.value);
            if (!apart || apart->distance >= requirement.value - inputs.rules.clearanceEpsilon) {
                return;
            }
            const Reporting reporting = reportingOf(inputs, Check::HoleToHole, requirement.severity);
            drc::Violation violation =
                pairViolation(board, Check::HoleToHole, reporting.severity, {first->reference, first->uuid, apart->first, drc::Hole{}},
                              {second->reference, second->uuid, apart->second, drc::Hole{}}, apart->first, std::nullopt);
            if (apart->contact) {
                violation.locations = {drc::Location{std::nullopt, apart->first, std::nullopt, apart->overlap}};
            }
            violation.measurement = drc::Measurement{apart->distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Adds a violation of `check` by `hole` as a whole.
        void foundOfHole(Check check, const DrilledHole& hole, double measured, const Requirement& requirement, bool maximum, drc::Unit unit,
                         std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, check, requirement.severity);
            drc::Violation violation = itemViolation(inputs.board, check, reporting.severity, {hole.reference, hole.uuid, hole.centre, drc::Hole{}});
            violation.measurement = drc::Measurement{measured, requirement.value, maximum, unit, requirement.source};
            // A via's drill is a net-class sizing setting; a pad's is not.
            if (hole.via && (check == Check::DrillOutOfRange || check == Check::MicroviaDrillOutOfRange)) {
                selectNetClassRule(inputs, violation, netOf(inputs.board, hole.reference), hole.microvia() ? "microvia_drill" : "via_drill");
            }
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        void checkSize(const DrilledHole& hole, std::vector<drc::Violation>& found) const {
            const Check check = hole.microvia() ? Check::MicroviaDrillOutOfRange : Check::DrillOutOfRange;
            if (!runs(check)) {
                return;
            }
            const Limits limits = limitsOf(inputs.clearances.ruleBounds(ConstraintType::HoleSize, hole.reference, std::string()),
                                           hole.microvia() ? "min_microvia_drill" : "min_through_hole_diameter");
            if (limits.min && onGrid(hole.minor) < onGrid(limits.min->value)) {
                foundOfHole(check, hole, hole.minor, *limits.min, false, drc::Unit::Millimetres, found);
            } else if (limits.max && onGrid(hole.major) > onGrid(limits.max->value)) {
                foundOfHole(check, hole, hole.major, *limits.max, true, drc::Unit::Millimetres, found);
            }
        }

        void checkAspect(const DrilledHole& hole, std::atomic<std::size_t>& measured, std::atomic<std::size_t>& unmeasured, std::vector<drc::Violation>& found) const {
            if (!aspects || !hole.plated()) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::HoleAspectRatio, hole.reference, std::string());
            if (!bounds.max) {
                return;
            }
            if (!hole.depth) {
                ++unmeasured;
                return;
            }
            ++measured;
            // On the board's grid, so that it is as exact as what it divides.
            const double ratio = static_cast<double>(onGrid(*hole.depth)) / static_cast<double>(onGrid(hole.minor));
            if (ratio > bounds.max->value) {
                foundOfHole(Check::HoleAspectRatio, hole, ratio, requirementOf(*bounds.max), true, drc::Unit::Ratio, found);
            }
        }

        /// Adds a violation of `check` if what is measured of `record` breaks `limits`.
        void testLand(Check check, const DrilledHole& hole, const LandRecord& record, double measured, const Limits& limits, std::vector<drc::Violation>& found) const {
            const bool tooLittle = limits.min && onGrid(measured) < onGrid(limits.min->value);
            if (!tooLittle && !(limits.max && onGrid(measured) > onGrid(limits.max->value))) {
                return;
            }
            const Requirement& requirement = tooLittle ? *limits.min : *limits.max;
            const Reporting reporting = reportingOf(inputs, check, requirement.severity);
            drc::Violation violation = itemViolation(inputs.board, check, reporting.severity, {hole.reference, hole.uuid, hole.centre, drc::WholeItem{}});
            violation.locations.front().layer = record.name;
            violation.measurement = drc::Measurement{measured, requirement.value, !tooLittle, drc::Unit::Millimetres, requirement.source};
            if (check == Check::ViaDiameter) {
                selectNetClassRule(inputs, violation, netOf(inputs.board, hole.reference), hole.microvia() ? "microvia_diameter" : "via_diameter");
            }
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Measures a via's lands, each record once as it is stored: neither connectivity,
        /// nor `start_end_only`, nor anything opening up its hole comes into it.
        void checkViaLands(const DrilledHole& hole, std::vector<drc::Violation>& found) const {
            for (const LandRecord& record : viaRecords(hole, stack)) {
                const std::optional<double> diameter = hole.via->diameter(stack[record.layer]);
                if (!diameter) {
                    continue;
                }
                if (diameters) {
                    testLand(Check::ViaDiameter, hole, record, *diameter,
                             limitsOf(inputs.clearances.ruleBounds(ConstraintType::ViaDiameter, hole.reference, record.ruleLayer), hole.microvia() ? "min_microvia_diameter" : "min_via_diameter"),
                             found);
                }
                if (rings) {
                    testLand(Check::AnnularWidth, hole, record, std::max((*diameter - hole.minor) / 2.0, 0.0),
                             limitsOf(inputs.clearances.ruleBounds(ConstraintType::AnnularWidth, hole.reference, record.ruleLayer), "min_via_annular_width"), found);
                }
            }
        }

        /// Measures the rings of a footprint's plated pads, the holes at `group`, each
        /// record once, on the first layer it gives a land to.
        void checkPadLands(const std::pair<std::size_t, std::size_t>& group, std::vector<Error>& reportWarnings, std::mutex& warningsHeld, std::vector<drc::Violation>& found) const {
            const auto [begin, end] = group;
            std::vector<std::set<std::string>> measured(end - begin);
            const std::size_t item = holes[begin].reference.item;
            for (std::size_t l = 0; l < stack.size(); ++l) {
                auto lands = BoardAccess::wholeLands(inputs.board, inputs.board.items()[item], stack[l], inputs.environment);
                if (!lands) {
                    const std::scoped_lock lock(warningsHeld);
                    reportWarnings.push_back({lands.error().code, "item " + std::to_string(item) + "'s lands on " + drc::layerName(stack[l], inputs.board) + " could not be found, so were not measured: " + lands.error().message});
                    continue;
                }
                for (const auto& land : *lands) {
                    const auto at = holeAt({item, land.child});
                    if (!at || !holes[*at].plated()) {
                        continue;
                    }
                    const DrilledHole& hole = holes[*at];
                    const auto& padstack = hole.pad->padstack;
                    const std::optional<board::PadstackMode> mode = padstack ? padstack->mode : std::nullopt;
                    if (mode == board::PadstackMode::Custom && l != 0 && std::ranges::find(padstack->layers, stack[l], &board::PadstackLayer::name) == padstack->layers.end()) {
                        continue;
                    }
                    const LandRecord record = recordAt(mode, l, stack);
                    if (measured[*at - begin].insert(record.name.value_or(std::string())).second) {
                        testLand(Check::AnnularWidth, hole, record, ringWidth(hole.shape, land.shape),
                                 limitsOf(inputs.clearances.ruleBounds(ConstraintType::AnnularWidth, hole.reference, record.ruleLayer), "min_via_annular_width"), found);
                    }
                }
            }
        }

        /// Adds a violation of `check` with no measure, by `hole`'s item.
        void foundOfItem(Check check, const DrilledHole& hole, std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, check, std::nullopt);
            finish(inputs, itemViolation(inputs.board, check, reporting.severity, {hole.reference, hole.uuid, hole.centre, drc::WholeItem{}}), false, found);
        }

        void checkStacks(std::vector<drc::Violation>& found) const {
            if (runs(Check::MicroviaStackDepth)) {
                for (const auto& [top, depth] : stackTops) {
                    const DrilledHole& hole = holes[top];
                    const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::MicroviaStackDepth, hole.reference, stack[hole.first]);
                    if (bounds.max && static_cast<double>(depth) > bounds.max->value) {
                        const Requirement requirement = requirementOf(*bounds.max);
                        const Reporting reporting = reportingOf(inputs, Check::MicroviaStackDepth, requirement.severity);
                        drc::Violation violation = itemViolation(inputs.board, Check::MicroviaStackDepth, reporting.severity, {hole.reference, hole.uuid, hole.centre, drc::WholeItem{}});
                        violation.measurement = drc::Measurement{static_cast<double>(depth), requirement.value, true, drc::Unit::Count, requirement.source};
                        finish(inputs, std::move(violation), reporting.excluded, found);
                    }
                }
            }
            if (runs(Check::MicroviaStackNotFilled)) {
                for (const std::size_t member : stacked) {
                    if (!inputs.board.protection(*holes[member].via).filled) {
                        foundOfItem(Check::MicroviaStackNotFilled, holes[member], found);
                    }
                }
            }
        }

        /// Whether a microvia from `first` to `last` of the stack crosses a dielectric
        /// classed as a core.
        [[nodiscard]] bool crossesCore(std::size_t first, std::size_t last) const {
            bool inside = false;
            for (const auto& layer : stackup.layers) {
                if (inside && layer.name == stack[last]) {
                    return false;
                }
                if (inside && layer.insulator() == board::InsulatorType::Core) {
                    return true;
                }
                inside = inside || layer.name == stack[first];
            }
            return false;
        }

        /// Checks that each generated `via_stack`'s microvias tile the span it declares
        /// with adjacent hops, each pair of layers once.
        void checkGeneratedStacks(std::vector<drc::Violation>& found) const {
            const auto& items = inputs.board.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto* generated = qicad::getIf<board::GeneratedItem>(&items[i]);
                if (!generated || generated->type != "via_stack") {
                    continue;
                }
                const auto positionOf = [&](const std::optional<std::string>& name) -> std::optional<std::size_t> {
                    const auto at = name ? std::ranges::find(stack, *name) : stack.end();
                    return at == stack.end() ? std::nullopt : std::optional(static_cast<std::size_t>(at - stack.begin()));
                };
                const auto isHop = [&](const DrilledHole& hole) {
                    return hole.microvia() && std::ranges::find(generated->members, hole.uuid) != generated->members.end();
                };
                if (std::ranges::none_of(holes, isHop)) {
                    continue;
                }
                const auto start = positionOf(keptAtom(generated->extra, "start_layer"));
                const auto end = positionOf(keptAtom(generated->extra, "end_layer"));
                bool tiled = start && end && *start != *end;
                if (tiled) {
                    const std::size_t top = std::min(*start, *end);
                    const std::size_t bottom = std::max(*start, *end);
                    std::vector<int> hops(bottom - top, 0);
                    for (const auto& hole : holes) {
                        if (!isHop(hole)) {
                            continue;
                        }
                        if (hole.last != hole.first + 1 || hole.first < top || hole.last > bottom) {
                            tiled = false;
                        } else {
                            ++hops[hole.first - top];
                        }
                    }
                    tiled = tiled && std::ranges::all_of(hops, [](int count) { return count == 1; });
                }
                if (!tiled) {
                    const Reporting reporting = reportingOf(inputs, Check::MalformedMicroviaStackSpan, std::nullopt);
                    finish(inputs,
                           itemViolation(inputs.board, Check::MalformedMicroviaStackSpan, reporting.severity,
                                         {{i, std::nullopt}, generated->uuid.value_or(Uuid{}), keptOrigin(generated->extra), drc::WholeItem{}}),
                           false, found);
                }
            }
        }

        /// Reports each plated or non-plated through-hole pad without a drill with any
        /// size to it each way.
        void checkPadsForHoles(std::vector<drc::Violation>& found) const {
            const auto& items = inputs.board.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items[i]);
                if (!footprint) {
                    continue;
                }
                const auto& children = footprint->footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    const auto* pad = qicad::getIf<board::PadItem>(&children[c]);
                    if (!pad || (pad->type != board::PadType::ThroughHole && pad->type != board::PadType::NonPlatedThroughHole) || holeAt({i, c})) {
                        continue;
                    }
                    const board::ItemReference reference{i, c};
                    const Point2d at = geo::transformPoint(footprintFrame(*footprint), pad->position().position);
                    const Reporting reporting = reportingOf(inputs, Check::ThroughHolePadWithoutHole, std::nullopt);
                    finish(inputs, itemViolation(inputs.board, Check::ThroughHolePadWithoutHole, reporting.severity, {reference, uuidOf(inputs.board, reference), at, drc::WholeItem{}}), false, found);
                }
            }
        }
    };

    bool HoleChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::HoleClearance:
            case Check::PhysicalHoleClearance:
            case Check::HoleToHole:
            case Check::HolesCoLocated:
            case Check::DrillOutOfRange:
            case Check::MicroviaDrillOutOfRange:
            case Check::HoleAspectRatio:
            case Check::AnnularWidth:
            case Check::ViaDiameter:
            case Check::MicroviaStackDepth:
            case Check::MicroviaStackNotFilled:
            case Check::MalformedMicroviaStackSpan:
            case Check::MicroviaCrossesCore:
            case Check::ThroughHolePadWithoutHole:
            case Check::Padstack:
            case Check::PadstackInvalid:
                return true;
            default:
                return false;
        }
    }

    HoleChecks::HoleChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const ClearanceResolver& clearances = inputs.clearances;
        const auto ruled = [&](ConstraintType type) {
            return clearances.largestRuleValue(type).has_value();
        };
        const auto limited = [&](const char* name) {
            return data.projectMinimum(name).has_value();
        };
        data.electrical = data.runs(Check::HoleClearance);
        data.physical = data.runs(Check::PhysicalHoleClearance) && ruled(ConstraintType::PhysicalHoleClearance);
        data.holeToHole = data.runs(Check::HoleToHole) && (ruled(ConstraintType::HoleToHole) || limited("min_hole_to_hole"));
        data.coLocated = data.runs(Check::HolesCoLocated);
        data.sizes = data.runs(Check::DrillOutOfRange) || data.runs(Check::MicroviaDrillOutOfRange);
        data.aspects = data.runs(Check::HoleAspectRatio) && ruled(ConstraintType::HoleAspectRatio);
        data.diameters = data.runs(Check::ViaDiameter) && (ruled(ConstraintType::ViaDiameter) || limited("min_via_diameter") || limited("min_microvia_diameter"));
        data.rings = data.runs(Check::AnnularWidth) && (ruled(ConstraintType::AnnularWidth) || limited("min_via_annular_width"));
        const bool deep = data.runs(Check::MicroviaStackDepth) && ruled(ConstraintType::MicroviaStackDepth);
        const bool stacks = deep || data.runs(Check::MicroviaStackNotFilled);
        data.against.resize(stack.size());
        data.againstWork.resize(stack.size());
        data.tables.resize(stack.size());
        if (std::ranges::none_of(inputs.rules.checks, [](const auto& entry) { return covers(entry.first); })) {
            return;
        }
        data.holes = holesOf(inputs.board, stack);
        data.unplacedMachining = static_cast<std::size_t>(std::ranges::count_if(data.holes, &DrilledHole::machiningUnplaced));

        // Holes against copper, a layer at a time, and what is on other layers.
        data.holeClearanceFallback = data.projectMinimum("min_hole_clearance").value_or(Requirement{builtInHoleClearance, {SourceKind::BuiltIn, {}}});
        double reach = 0.0;
        if (data.electrical) {
            reach = std::max(data.holeClearanceFallback.value, clearances.largestRuleValue(ConstraintType::HoleClearance).value_or(0.0));
        }
        if (data.physical) {
            reach = std::max(reach, clearances.largestRuleValue(ConstraintType::PhysicalHoleClearance).value_or(0.0));
        }
        // How much further than the index's box round its primary drill a hole can reach.
        double widest = 0.0;
        for (const auto& hole : data.holes) {
            if (hole.largest) {
                widest = std::max(widest, hole.largest->box.end.x() - hole.shape.box.end.x());
                widest = std::max(widest, hole.largest->box.end.y() - hole.shape.box.end.y());
            }
        }
        const board::SpatialIndex& index = inputs.index;
        if (data.physical) {
            for (std::size_t l = 0; l < stack.size(); ++l) {
                data.tables[l] = tableBodiesOn(inputs, stack[l], data.warnings);
            }
        }
        // A table is compared by its parts, among the bodies apart.
        const auto textOutsideTables = [&](const board::ItemReference& reference) {
            return copperKind(inputs.board, reference) == CopperKind::Text && data.physical && !tableAt(inputs.board, reference);
        };
        if (reach > 0.0) {
            const Vector2d margin{reach, reach};
            const Vector2d further{reach + widest, reach + widest};
            threadPool().forEach(stack.size(), [&](std::size_t l) {
                auto& pairs = data.against[l];
                for (std::size_t i = 0; i < data.holes.size(); ++i) {
                    const DrilledHole& hole = data.holes[i];
                    if (l < hole.first || l > hole.last) {
                        continue;
                    }
                    const LayerItem& opening = hole.shapeOn(l);
                    for (const auto& entry : index.overlapping(stack[l], geo::Box2d{opening.box.start - margin, opening.box.end + margin})) {
                        if (entry.reference == hole.reference || (!data.physical && data.waived(hole, entry.reference))) {
                            continue;
                        }
                        const CopperKind kind = copperKind(inputs.board, entry.reference);
                        if (kind == CopperKind::Track || kind == CopperKind::Land || kind == CopperKind::Graphic || textOutsideTables(entry.reference)) {
                            pairs.push_back({i, entry.reference});
                        }
                    }
                    for (const auto& [reference, body] : data.tables[l]) {
                        if (gapBetween(opening.box, body.box) <= reach) {
                            pairs.push_back({i, reference});
                        }
                    }
                }
                for (const auto& zone : filledZonesOn(inputs, stack[l])) {
                    for (const auto& entry : index.overlappingHoles(geo::Box2d{zone.box.start - further, zone.box.end + further})) {
                        const auto at = data.holeAt(entry.reference);
                        if (at && l >= data.holes[*at].first && l <= data.holes[*at].last && (data.physical || !data.waived(data.holes[*at], zone.reference))) {
                            pairs.push_back({*at, zone.reference});
                        }
                    }
                }
                data.againstWork[l] = data.workOf(RuleWork::HoleAndCopper, stack[l], pairs);
            });
        }
        if (data.physical && !stack.empty()) {
            const Vector2d margin{reach, reach};
            for (const auto& layer : inputs.board.layers()) {
                const bool courtyard = layer.name == "F.CrtYd" || layer.name == "B.CrtYd";
                if (!physicalLayer(layer.name) && !courtyard) {
                    continue;
                }
                const bool back = layer.name.starts_with("B.");
                OtherLayer other{layer.name, back ? stack.size() - 1 : 0, {}, courtyard ? LayerCopper{} : tableBodiesOn(inputs, layer.name, data.warnings)};
                // A courtyard is all its footprint's encloses.
                if (courtyard) {
                    const auto& items = inputs.board.items();
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items[i])) {
                            if (BRep2d area = courtyardRegion(*footprint, layer.name); !area.loops.empty()) {
                                LayerItem& body = other.bodies[board::ItemReference{i, std::nullopt}];
                                body = holeItem(std::move(area));
                                if (body.edges >= manyEdges) {
                                    body.measure.emplace(body.shape);
                                }
                            }
                        }
                    }
                }
                for (std::size_t i = 0; i < data.holes.size(); ++i) {
                    const DrilledHole& hole = data.holes[i];
                    if (back ? hole.last + 1 != stack.size() : hole.first != 0) {
                        continue;
                    }
                    const LayerItem& opening = hole.shapeOn(other.nearest);
                    if (!courtyard) {
                        for (const auto& entry : index.overlapping(layer.name, geo::Box2d{opening.box.start - margin, opening.box.end + margin})) {
                            const CopperKind kind = copperKind(inputs.board, entry.reference);
                            if (entry.reference != hole.reference && (kind == CopperKind::Graphic || textOutsideTables(entry.reference))) {
                                other.pairs.push_back({i, entry.reference});
                            }
                        }
                    }
                    for (const auto& [reference, body] : other.bodies) {
                        // A pad is never compared with its own footprint's courtyard.
                        if (gapBetween(opening.box, body.box) <= reach && !(courtyard && reference.item == hole.reference.item)) {
                            other.pairs.push_back({i, reference});
                        }
                    }
                }
                data.otherLayers.push_back(std::move(other));
            }
            for (auto& other : data.otherLayers) {
                other.work = data.workOf(RuleWork::HoleAndOther, other.name, other.pairs);
            }
        }

        // Holes against holes, with a copper layer in common, other than two microvias.
        if (data.holeToHole || data.coLocated) {
            const double holesApart = data.holeToHole ? std::max({clearances.largestRuleValue(ConstraintType::HoleToHole).value_or(0.0),
                                                                   data.projectMinimum("min_hole_to_hole").value_or(Requirement{}).value, 0.0}) : 0.0;
            const Vector2d margin{holesApart + widest, holesApart + widest};
            std::vector<std::vector<std::size_t>> near(data.holes.size());
            threadPool().forEach(data.holes.size(), [&](std::size_t i) {
                const DrilledHole& hole = data.holes[i];
                const LayerItem& shape = hole.largestShape();
                for (const auto& entry : index.overlappingHoles(geo::Box2d{shape.box.start - margin, shape.box.end + margin})) {
                    const auto at = data.holeAt(entry.reference);
                    if (at && *at > i && !(hole.microvia() && data.holes[*at].microvia()) && std::min(hole.last, data.holes[*at].last) >= std::max(hole.first, data.holes[*at].first)) {
                        near[i].push_back(*at);
                    }
                }
            });
            for (std::size_t i = 0; i < near.size(); ++i) {
                for (const std::size_t j : near[i]) {
                    data.holePairs.emplace_back(i, j);
                }
            }
            data.holePairWork = KeptWork(inputs, RuleWork::HolePair, {}, data.holePairs.size(), [&data](std::size_t k) {
                return WorkKey{data.holes[data.holePairs[k].first].reference, data.holes[data.holePairs[k].second].reference};
            });
        }

        // What is measured of the lands, by item, as a footprint's are found together.
        if (data.diameters || data.rings) {
            for (std::size_t begin = 0; begin < data.holes.size();) {
                std::size_t end = begin + 1;
                while (end < data.holes.size() && data.holes[end].reference.item == data.holes[begin].reference.item) {
                    ++end;
                }
                if (data.holes[begin].via || (data.rings && std::any_of(data.holes.begin() + static_cast<std::ptrdiff_t>(begin), data.holes.begin() + static_cast<std::ptrdiff_t>(end),
                                                                         [](const DrilledHole& hole) { return hole.plated(); }))) {
                    data.landGroups.emplace_back(begin, end);
                }
                begin = end;
            }
        }

        data.stackup = effectiveStackup(inputs.board, stack);
        if (data.aspects) {
            for (auto& hole : data.holes) {
                hole.depth = depthOf(hole, data.stackup, stack);
            }
        }

        // Stacks: microvias whose holes touch or overlap where one lands on the layer the
        // next starts from.  A microvia alone is no stack.
        if (stacks) {
            std::map<std::size_t, std::vector<std::size_t>> below;
            std::vector<char> hasAbove(data.holes.size(), 0);
            for (std::size_t i = 0; i < data.holes.size(); ++i) {
                const DrilledHole& hole = data.holes[i];
                if (!hole.microvia() || hole.first >= hole.last) {
                    continue;
                }
                for (const auto& entry : index.overlappingHoles(hole.shape.box)) {
                    const auto at = data.holeAt(entry.reference);
                    if (!at || *at == i || !data.holes[*at].microvia() || data.holes[*at].first != hole.last || data.holes[*at].first >= data.holes[*at].last) {
                        continue;
                    }
                    if (inContact(hole.shape, data.holes[*at].shape, nearestBetween(hole.shape, data.holes[*at].shape, meeting))) {
                        below[i].push_back(*at);
                        hasAbove[*at] = 1;
                    }
                }
            }
            // At a fork, the first found by going over a grid from the board's origin, as wide
            // as the widest of their drills: by column, then row, then as on the board, which
            // the holes are in.  Touching holes are never further apart than one square.
            std::int64_t square = 1;
            for (const DrilledHole& hole : data.holes) {
                if (hole.microvia() && hole.first < hole.last) {
                    square = std::max(square, onGrid(hole.major));
                }
            }
            const auto squareOf = [&](double along) {
                const std::int64_t position = onGrid(along);
                return position / square - (position % square < 0 ? 1 : 0);
            };
            const auto nextDown = [&](std::size_t hole) -> std::optional<std::size_t> {
                const auto under = below.find(hole);
                if (under == below.end()) {
                    return std::nullopt;
                }
                return *std::ranges::min_element(under->second, {}, [&](std::size_t next) {
                    return std::tuple{squareOf(data.holes[next].centre.x()), squareOf(data.holes[next].centre.y()), next};
                });
            };
            for (const auto& [hole, under] : below) {
                if (!hasAbove[hole]) {
                    std::size_t depth = 1;
                    for (auto next = nextDown(hole); next; next = nextDown(*next)) {
                        ++depth;
                    }
                    data.stackTops.emplace_back(hole, depth);
                }
            }
            for (std::size_t i = 0; i < data.holes.size(); ++i) {
                if (hasAbove[i] || below.contains(i)) {
                    data.stacked.push_back(i);
                }
            }
        }
    }

    HoleChecks::~HoleChecks() = default;

    std::size_t HoleChecks::total() const noexcept {
        const Data& data = *_data;
        std::size_t out = data.holePairs.size() + data.landGroups.size() + padConstructionWork(data.inputs);
        if (data.sizes || data.aspects) {
            out += data.holes.size();
        }
        for (const auto& pairs : data.against) {
            out += pairs.size();
        }
        for (const auto& other : data.otherLayers) {
            out += other.pairs.size();
        }
        return out;
    }

    std::vector<std::size_t> HoleChecks::itemsOn(std::size_t layer) const {
        std::vector<std::size_t> out;
        for (std::size_t k = 0; k < _data->against[layer].size(); ++k) {
            if (_data->againstWork[layer].stands(k)) {
                continue;
            }
            const auto& pair = _data->against[layer][k];
            out.push_back(pair.copper.item);
            // The lands of its net tie say where others may reach it.
            if (_data->holes[pair.hole].inNetTie) {
                out.push_back(_data->holes[pair.hole].reference.item);
            }
        }
        return out;
    }

    bool HoleChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        const auto& pairs = data.against[layer];
        return inBatches(
            data.inputs, report, data.againstWork[layer],
            [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(pairs[k], data.stack[layer], layer, true, data.tables[layer], copper, found); }, advanced);
    }

    bool HoleChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        const DrcInputs& inputs = data.inputs;
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        for (auto& other : data.otherLayers) {
            if (other.pairs.empty()) {
                continue;
            }
            if (stopped(inputs)) {
                return false;
            }
            std::vector<std::size_t> items;
            items.reserve(other.pairs.size());
            for (std::size_t k = 0; k < other.pairs.size(); ++k) {
                if (!other.work.stands(k) && !other.bodies.contains(other.pairs[k].copper)) {
                    items.push_back(other.pairs[k].copper.item);
                }
            }
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            const LayerCopper shapes = copperOn(inputs, other.name, items, report.warnings);
            if (!inBatches(
                    inputs, report, other.work,
                    [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(other.pairs[k], other.name, other.nearest, false, other.bodies, shapes, found); }, advanced)) {
                return false;
            }
        }
        if (!inBatches(
                inputs, report, data.holePairWork,
                [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareHoles(data.holePairs[k], found); }, advanced)) {
            return false;
        }

        std::atomic<std::size_t> measured{0};
        std::atomic<std::size_t> unmeasured{0};
        if ((data.sizes || data.aspects) && !inBatches(
                                                inputs, report, data.holes.size(),
                                                [&](std::size_t k, std::vector<drc::Violation>& found) {
                                                    data.checkSize(data.holes[k], found);
                                                    data.checkAspect(data.holes[k], measured, unmeasured, found);
                                                },
                                                advanced)) {
            return false;
        }
        // A board with no depth to go on cannot have this check at all, and one with
        // some can have it only for the holes it knows.
        if (unmeasured > 0 && measured == 0) {
            report.skipped.insert({Check::HoleAspectRatio, drc::Unavailability::NeedsStackup});
        } else if (unmeasured > 0) {
            report.warnings.push_back({ErrorCode::InvalidValue, std::to_string(unmeasured.load()) +
                                                                     " hole(s) not checked for hole_aspect_ratio, as the stackup does not give how deep they are"});
        }

        std::mutex warningsHeld;
        if (!inBatches(
                inputs, report, data.landGroups.size(),
                [&](std::size_t k, std::vector<drc::Violation>& found) {
                    if (data.holes[data.landGroups[k].first].via) {
                        data.checkViaLands(data.holes[data.landGroups[k].first], found);
                    } else if (data.rings) {
                        data.checkPadLands(data.landGroups[k], report.warnings, warningsHeld, found);
                    }
                },
                advanced)) {
            return false;
        }

        if (data.unplacedMachining > 0 && (data.electrical || data.physical)) {
            report.warnings.push_back({ErrorCode::InvalidValue, std::to_string(data.unplacedMachining) +
                                                                     " hole(s) have post-machining, and the stackup leaves out a thickness needed to say what it reaches, so it was applied only at its own face"});
        }
        std::vector<drc::Violation> found;
        data.checkStacks(found);
        if (data.runs(Check::MicroviaCrossesCore)) {
            for (const auto& hole : data.holes) {
                if (hole.microvia() && data.crossesCore(hole.first, hole.last)) {
                    data.foundOfItem(Check::MicroviaCrossesCore, hole, found);
                }
            }
        }
        if (data.runs(Check::MalformedMicroviaStackSpan)) {
            data.checkGeneratedStacks(found);
        }
        if (data.runs(Check::ThroughHolePadWithoutHole)) {
            data.checkPadsForHoles(found);
        }
        report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        return checkPadConstruction(inputs, data.stack, report, advanced);
    }

}  // namespace qicad::detail
