/// @file
/// Checking footprints: see FootprintChecker.hpp.
#include "QiCad/FootprintChecker.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <set>
#include <type_traits>
#include <utility>
#include <variant>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/Layers.hpp"
#include "Detail/Pads.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::footprintChecker {

    namespace {

        using detail::LayerItem;
        using detail::onGrid;
        using detail::takesLayer;
        using geo::BRep2d;

        /// A corner radius or chamfer ratio past this is too much.  It is of the ratio itself,
        /// not a percentage: the specification says so on purpose.
        constexpr double mostRatio = 50.0;
        /// A drill no wider than this, in nanometres, cannot be made.
        constexpr std::int64_t narrowestDrill = 4;

        const std::string frontCopper = "F.Cu";
        const std::string backCopper = "B.Cu";
        const std::string firstInner = "In1.Cu";

        /// N of the inner copper layer `InN.Cu`; none for any other layer.
        std::optional<int> innerNumber(std::string_view layer) {
            if (!layer.starts_with("In") || !layer.ends_with(".Cu")) {
                return std::nullopt;
            }
            const std::string_view digits = layer.substr(2, layer.size() - 5);
            int out = 0;
            const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), out);
            return error == std::errc{} && end == digits.data() + digits.size() && out > 0 ? std::optional(out) : std::nullopt;
        }

        /// The pad as one of its padstack's records makes it.
        struct Definition {
            detail::PadOutline outline;
            std::optional<double> clearance;
            /// A copper layer it is on, and how it is named to people: none for a pad with
            /// one definition for every layer.
            std::string layer;
            std::optional<std::string> shown;
        };

        std::vector<Definition> definitionsOf(const board::PadItem& pad) {
            const detail::PadOutline own = detail::padOutline(pad);
            std::vector<Definition> out{{own, pad.clearance, frontCopper, std::nullopt}};
            if (!pad.padstack || !pad.padstack->mode || *pad.padstack->mode == board::PadstackMode::Normal) {
                return out;
            }
            out.front().shown = frontCopper;
            for (const auto& record : pad.padstack->layers) {
                Definition made{detail::layerOutline(record, own), record.clearance, record.name == "Inner" ? firstInner : record.name, record.name};
                if (record.name == frontCopper) {
                    out.front() = std::move(made);
                } else {
                    out.push_back(std::move(made));
                }
            }
            return out;
        }

        /// Which of a pad's `definitions` it has on the copper layer `layer`.
        std::size_t definitionOn(const board::PadItem& pad, const std::vector<Definition>& definitions, const std::string& layer) {
            const bool byKind = pad.padstack && pad.padstack->mode == board::PadstackMode::FrontInnerBack;
            const std::string& name = byKind && innerNumber(layer) ? firstInner : layer;
            const auto found = std::ranges::find(definitions, name, &Definition::layer);
            return found == definitions.end() ? 0 : static_cast<std::size_t>(found - definitions.begin());
        }

        /// Whether the pad is of a type that has no hole.
        bool surface(const board::PadItem& pad) {
            return pad.type == board::PadType::Smd || pad.type == board::PadType::Connect || pad.type == board::PadType::NonComponent;
        }

        /// How wide and high the pad's drill is, nothing for none.
        Vector2d drillOf(const board::PadItem& pad) {
            if (!pad.drill) {
                return {};
            }
            return pad.drill->oval ? Vector2d{pad.drill->width.value_or(0.0), pad.drill->height.value_or(0.0)}
                                   : Vector2d{pad.drill->diameter.value_or(0.0), pad.drill->diameter.value_or(0.0)};
        }

        Point2d middleOf(const Point2d& a, const Point2d& b) { return {(a.x() + b.x()) / 2.0, (a.y() + b.y()) / 2.0}; }

        bool straightSided(const BRep2d& shape) {
            return std::ranges::all_of(shape.loops, [](const auto& loop) {
                return std::ranges::all_of(loop.edges, [](const auto& edge) { return std::holds_alternative<geo::Line2d>(edge); });
            });
        }

        /// Whether some of the boundary of `shape` runs inside `other`, by more than rounding.
        bool reachesInto(const BRep2d& shape, const BRep2d& other) {
            return std::ranges::any_of(shape.loops, [&](const auto& loop) {
                return std::ranges::any_of(loop.edges, [&](const auto& edge) {
                    return std::ranges::any_of(other.stretchesInside(edge), [&](const auto& stretch) {
                        return other.distanceTo(BRep2d::pointAlong(edge, (stretch.first + stretch.second) / 2.0)) > detail::nanometre / 2.0;
                    });
                });
            });
        }

        /// Whether a straight edge of `a` and one of `b` have a point in common, or nearly.
        bool straightEdgesMeet(const BRep2d& a, const BRep2d& b) {
            const auto endOn = [](const BRep2d::Edge& from, const BRep2d::Edge& to) {
                return std::ranges::any_of(std::array{BRep2d::startPoint(from), BRep2d::endPoint(from)}, [&](const Point2d& end) {
                    return (BRep2d::pointAlong(to, BRep2d::placeNearest(to, end)) - end).magnitude() <= detail::meeting;
                });
            };
            for (const auto& mine : a.loops) {
                for (const auto& edge : mine.edges) {
                    if (!std::holds_alternative<geo::Line2d>(edge)) {
                        continue;
                    }
                    for (const auto& theirs : b.loops) {
                        for (const auto& other : theirs.edges) {
                            if (std::holds_alternative<geo::Line2d>(other) && (endOn(edge, other) || endOn(other, edge))) {
                                return true;
                            }
                        }
                    }
                }
            }
            return false;
        }

        bool covers(const BRep2d& shape, const Point2d& point) {
            return !shape.loops.empty() && (shape.windingAt(point) != 0 || shape.distanceTo(point) <= detail::meeting);
        }

        /// The point of `shape`'s boundary nearest `point`.
        Point2d nearestOn(const BRep2d& shape, const Point2d& point) {
            Point2d best = point;
            double least = std::numeric_limits<double>::max();
            for (const auto& loop : shape.loops) {
                for (const auto& edge : loop.edges) {
                    const Point2d place = BRep2d::pointAlong(edge, BRep2d::placeNearest(edge, point));
                    if (const double distance = (place - point).magnitude(); distance < least) {
                        least = distance;
                        best = place;
                    }
                }
            }
            return best;
        }

        /// The layers a footprint's item is drawn on, as it lists them.
        StringList layersOf(const board::FootprintItem& item) {
            return qicad::visit(
                [](const auto& value) -> StringList {
                    if constexpr (requires { StringList{value.layers}; }) {
                        return value.layers;
                    } else if constexpr (requires { std::string{value.layer()}; }) {
                        return {value.layer()};
                    } else if constexpr (requires { std::optional<std::string>{value.attributes.layer}; }) {
                        return value.attributes.layer ? StringList{*value.attributes.layer} : StringList{};
                    } else if constexpr (requires { std::optional<std::string>{value.layer}; }) {
                        const std::optional<std::string> layer = value.layer;
                        return layer ? StringList{*layer} : StringList{};
                    } else {
                        return {};
                    }
                },
                item);
        }

        /// Whether `item` is one of a footprint's fields.
        bool field(const board::FootprintItem& item) {
            if (const auto* text = qicad::getIf<board::FootprintText>(&item)) {
                return text->role != board::TextRole::User;
            }
            return qicad::holdsAlternative<board::FootprintProperty>(item);
        }

        /// Checks a footprint.
        class Checker {
        public:
            Checker(const board::FootprintContent& footprint, const Environment& environment, const Options& options)
                : _footprint(footprint), _environment(environment), _options(options) {
                findLayers();
                const auto& items = _footprint.items;
                for (std::size_t i = 0; i < items.size(); ++i) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&items[i])) {
                        _pads.push_back({i, pad, definitionsOf(*pad)});
                    }
                }
                // As it is drawn, with no fills, which are looked at apart.
                _drawn = boardOf([](board::FootprintContent&) {});
                // What each table encloses: its border alone, as thin as makes no difference.
                if (std::ranges::any_of(items, [](const auto& item) { return qicad::holdsAlternative<board::TableItem>(item); })) {
                    _tables = boardOf([](board::FootprintContent& content) {
                        for (auto& item : content.items) {
                            if (auto* table = qicad::getIf<board::TableItem>(&item)) {
                                Stroke stroke;
                                stroke.width = 1e-4;
                                stroke.type = StrokeType::Solid;
                                table->border = TableBorder{true, false, stroke, {}};
                                table->separators = TableSeparators{false, false, stroke, {}};
                                for (auto& cell : table->cells) {
                                    cell.text.text.clear();
                                    cell.knockout = false;
                                }
                            }
                        }
                    });
                }
                // And each pad's shape on every copper layer, whether or not it is on it, and
                // with no hole, which may leave one with no plating none.
                _lands = boardOf([](board::FootprintContent& content) {
                    for (auto& item : content.items) {
                        if (auto* pad = qicad::getIf<board::PadItem>(&item)) {
                            pad->layers = {"*.Cu"};
                            pad->type = board::PadType::ThroughHole;
                        }
                    }
                });
                for (auto& [child, hole] : detail::drilledHoles(_lands.items().front(), frontCopper, {frontCopper, backCopper})) {
                    if (child) {
                        _holes.emplace(*child, std::move(hole));
                    }
                }
            }

            Report run() {
                checkCourtyards();
                checkType();
                for (const Pad& pad : _pads) {
                    checkShape(pad);
                    checkHole(pad);
                    checkLayers(pad);
                    checkProperty(pad);
                    checkMargins(pad);
                }
                findNetTies();
                checkPairs();
                if (_netTie) {
                    checkNetTies();
                }
                checkSilkscreen();
                return std::move(_report);
            }

        private:
            /// A pad, and what it is on each copper layer.
            struct Pad {
                std::size_t item = 0;
                const board::PadItem* pad = nullptr;
                std::vector<Definition> definitions;

                [[nodiscard]] const Point2d& position() const { return pad->position().position; }
                [[nodiscard]] bool on(std::string_view layer) const { return takesLayer(pad->layers, layer); }
            };

            /// The copper layers, front to back.
            void findLayers() {
                std::set<int> inner;
                const auto add = [&](const std::string& layer) {
                    if (const auto number = innerNumber(layer)) {
                        inner.insert(*number);
                    }
                };
                std::ranges::for_each(_footprint.stackup, add);
                for (const auto& item : _footprint.items) {
                    std::ranges::for_each(layersOf(item), add);
                    if (const auto* pad = qicad::getIf<board::PadItem>(&item); pad && pad->padstack) {
                        for (const auto& record : pad->padstack->layers) {
                            add(record.name);
                        }
                    }
                }
                if (_footprint.stackup.empty()) {
                    inner.insert(1);
                }
                _copper.push_back(frontCopper);
                for (const int number : inner) {
                    _copper.push_back(std::format("In{}.Cu", number));
                }
                _copper.push_back(backCopper);
            }

            /// A board holding only the footprint, at its origin, as `change` leaves it.
            [[nodiscard]] Board boardOf(const std::function<void(board::FootprintContent&)>& change) const {
                board::Content content;
                std::int64_t id = 0;
                for (const auto& layer : _copper) {
                    content.layers.push_back({id++, layer, board::LayerType::Signal, false, std::nullopt});
                }
                // A padstack may have a record for the inner layers where there are none.
                if (std::ranges::find(_copper, firstInner) == _copper.end()) {
                    content.layers.insert(content.layers.begin() + 1, {id++, firstInner, board::LayerType::Signal, false, std::nullopt});
                }
                for (const char* layer : {"F.Mask", "B.Mask", "F.SilkS", "B.SilkS"}) {
                    content.layers.push_back({id++, layer, board::LayerType::User, false, std::nullopt});
                }
                board::FootprintInstanceItem instance({}, frontCopper);
                instance.footprint = _footprint;
                instance.footprint.zoneFills.clear();
                change(instance.footprint);
                content.items.emplace_back(std::move(instance));
                content.setup.emplace().padToMaskClearance = _options.maskExpansion;
                return Board(std::move(content));
            }

            // --- shapes -------------------------------------------------------------------

            void warn(const std::string& what, const Error& error) { _report.warnings.push_back({error.code, what + " could not be drawn, so was not checked: " + error.message}); }

            /// The pad's whole land on the copper layer `layer`, if it were on it; null for none.
            const LayerItem* land(const Pad& pad, const std::string& layer) {
                auto found = _landsOn.find(layer);
                if (found == _landsOn.end()) {
                    found = _landsOn.emplace(layer, std::map<std::size_t, LayerItem>{}).first;
                    auto lands = detail::BoardAccess::wholeLands(_lands, _lands.items().front(), layer, _environment);
                    if (!lands) {
                        warn("the pads", lands.error());
                    } else {
                        for (auto& one : *lands) {
                            if (one.child && !one.shape.loops.empty()) {
                                found->second.emplace(*one.child, detail::holeItem(std::move(one.shape)));
                            }
                        }
                    }
                }
                const auto own = found->second.find(pad.item);
                return own == found->second.end() ? nullptr : &own->second;
            }

            /// What is drawn on `layer`, by item, but for pads and zones.
            std::map<std::size_t, LayerItem> drawnOn(const std::string& layer) {
                std::map<std::size_t, LayerItem> out;
                std::vector<board::UndrawnItem> undrawn;
                auto shapes = detail::BoardAccess::drawnShapes(_drawn, _drawn.items().front(), layer, _environment, &undrawn);
                if (!shapes) {
                    warn("what is on " + layer, shapes.error());
                    return out;
                }
                for (const auto& one : undrawn) {
                    warn(std::format("item {} on {}", one.item.child.value_or(0), layer), one.error);
                }
                for (auto& one : *shapes) {
                    const auto& item = _footprint.items[*one.child];
                    if (!qicad::holdsAlternative<board::PadItem>(item) && !qicad::holdsAlternative<board::ZoneItem>(item)) {
                        out.emplace(*one.child, detail::holeItem(std::move(one.shape)));
                    }
                }
                return out;
            }

            /// The copper of the footprint's zones on `layer`: what is filled, and nothing for one that is not.
            void addZones(const std::string& layer, std::map<std::size_t, LayerItem>& out) const {
                for (std::size_t i = 0; i < _footprint.items.size(); ++i) {
                    const auto* zone = qicad::getIf<board::ZoneItem>(&_footprint.items[i]);
                    if (!zone || detail::ruleArea(*zone) || !takesLayer(zone->layers, layer)) {
                        continue;
                    }
                    std::vector<BRep2d> parts;
                    const auto fill = std::ranges::find(_footprint.zoneFills, i, &board::StoredZoneFill::item);
                    if (fill == _footprint.zoneFills.end()) {
                        continue;
                    }
                    for (const auto& polygon : fill->polygons) {
                        if (detail::fillOnLayer(polygon, *zone, layer)) {
                            parts.push_back(detail::filledPart(polygon));
                        }
                    }
                    BRep2d shape = detail::placedShape(detail::joinedShapes(std::move(parts)), zone->position().matrix());
                    if (!shape.loops.empty()) {
                        out.emplace(i, detail::holeItem(std::move(shape)));
                    }
                }
            }

            // --- reporting ----------------------------------------------------------------

            void found(Problem problem, const Point2d& position, std::vector<std::size_t> items = {}, std::optional<std::string> layer = std::nullopt, std::string number = {}) {
                const drc::Check check = checkOf(problem);
                const auto asked = _options.severities.find(check);
                const Severity severity = asked != _options.severities.end() ? asked->second : defaultSeverity(check, _options.onBoard);
                _report.findings.push_back({problem, severity, position, std::move(items), std::move(layer), std::move(number)});
            }

            void found(Problem problem, const Pad& pad, std::optional<std::string> layer = std::nullopt) { found(problem, pad.position(), {pad.item}, std::move(layer)); }

            [[nodiscard]] bool attribute(std::string_view name) const { return std::ranges::find(_footprint.attributes, name) != _footprint.attributes.end(); }

            [[nodiscard]] bool newer() const { return _options.release == CheckerRelease::KiCad11; }

            // --- the footprint as a whole ---------------------------------------------------

            void checkCourtyards() {
                const auto& instance = qicad::get<board::FootprintInstanceItem>(_drawn.items().front());
                bool any = false;
                for (const std::string layer : {"F.CrtYd", "B.CrtYd"}) {
                    const auto cuts = detail::courtyardCuts(instance, 0, layer);
                    if (cuts.empty()) {
                        continue;
                    }
                    const detail::BoardOutline outline = detail::boardOutline(cuts, detail::courtyardJoinGap);
                    any = any || !outline.region.loops.empty();
                    for (const auto& fault : outline.faults) {
                        const bool open = fault.condition == drc::OutlineCondition::Open;
                        std::vector<std::size_t> items;
                        for (const std::size_t cut : fault.cuts) {
                            items.push_back(*cuts[cut].child);
                        }
                        const Point2d at = open && fault.points.size() == 2 ? middleOf(fault.points[0], fault.points[1]) : fault.marker;
                        found(open ? Problem::OpenCourtyard : Problem::CrossingCourtyard, at, std::move(items), layer);
                    }
                }
                if (!any && !attribute("allow_missing_courtyard")) {
                    found(Problem::MissingCourtyard, Point2d{});
                }
            }

            void checkType() {
                const bool through = attribute("through_hole");
                if (attribute("smd") == through) {
                    return;  // Not said.
                }
                const detail::ImpliedType implied = detail::impliedTypeOf(_footprint);
                if (implied != detail::ImpliedType::None && (implied == detail::ImpliedType::Through) != through) {
                    found(Problem::WrongMountingType, Point2d{});
                }
            }

            // --- each pad -------------------------------------------------------------------

            void checkShape(const Pad& pad) {
                for (const Definition& definition : pad.definitions) {
                    const detail::PadOutline& outline = definition.outline;
                    const bool custom = outline.shape == board::PadShape::Custom;
                    if (!custom && (onGrid(outline.size.x()) <= 0 || (outline.shape != board::PadShape::Circle && onGrid(outline.size.y()) <= 0))) {
                        found(Problem::NoSize, pad, definition.shown);
                    }
                    if (const LayerItem* whole = custom ? land(pad, definition.layer) : nullptr;
                        whole && std::ranges::count_if(whole->shape.loops, [](const auto& loop) { return loop.signedArea() > 0.0; }) > 1) {
                        found(Problem::SeparateCustomShapes, pad, definition.shown);
                    }
                    // Half of each delta narrows the far side the other way.
                    if (outline.shape == board::PadShape::Trapezoid && (onGrid(std::abs(outline.rectangleDelta.x())) > onGrid(outline.size.y()) ||
                                                                        onGrid(std::abs(outline.rectangleDelta.y())) > onGrid(outline.size.x()))) {
                        found(Problem::ExcessiveTrapezoidDelta, pad, definition.shown);
                    }
                    if (outline.roundrectRratio < 0.0 || outline.chamferRatio < 0.0) {
                        found(Problem::NegativeRatio, pad, definition.shown);
                    }
                    if (outline.roundrectRratio > mostRatio) {
                        found(Problem::ExcessiveRadius, pad, definition.shown);
                    }
                    if (outline.chamferRatio > mostRatio) {
                        found(Problem::ExcessiveChamfer, pad, definition.shown);
                    }
                }
            }

            [[nodiscard]] bool onCopper(const Pad& pad) const {
                return std::ranges::any_of(_copper, [&](const std::string& layer) { return pad.on(layer); });
            }

            void checkHole(const Pad& pad) {
                const Vector2d size = drillOf(*pad.pad);
                const std::int64_t width = onGrid(size.x());
                const std::int64_t height = onGrid(size.y());
                if (!surface(*pad.pad) && (width <= 0 || height <= 0)) {
                    found(Problem::NoHole, pad);
                }
                if (surface(*pad.pad) && (width > 0 || height > 0)) {
                    found(Problem::DrillOnSurfacePad, pad);
                }
                if (pad.pad->type != board::PadType::NonPlatedThroughHole && (width != 0 || height != 0) && !pad.on(frontCopper) && !pad.on(backCopper)) {
                    found(Problem::HoleWithoutOuterCopper, pad);
                }
                if (width <= 0 || !onCopper(pad)) {
                    return;
                }
                if (width <= narrowestDrill || height <= narrowestDrill) {
                    found(Problem::DrillTooSmall, pad);
                }
                const bool plated = pad.pad->type == board::PadType::ThroughHole;
                const auto hole = _holes.find(pad.item);
                for (const Definition& definition : pad.definitions) {
                    const LayerItem* whole = land(pad, definition.layer);
                    if (!plated) {
                        if (!whole || !covers(whole->shape, pad.position())) {
                            found(Problem::HoleOutsidePad, pad, definition.shown);
                        }
                    } else if (whole && hole != _holes.end() && std::abs(whole->shape.subtracted(hole->second).signedArea()) < detail::leastOverlap) {
                        found(Problem::HoleLeavesNoCopper, pad, definition.shown);
                    }
                }
            }

            void checkLayers(const Pad& pad) {
                if (!surface(*pad.pad)) {
                    return;
                }
                const bool component = pad.pad->type != board::PadType::NonComponent;
                if (pad.pad->type == board::PadType::Connect && (pad.on("F.Paste") || pad.on("B.Paste"))) {
                    found(Problem::ConnectorWithPaste, pad);
                }
                const auto count = std::ranges::count_if(_copper, [&](const std::string& layer) { return pad.on(layer); });
                const bool front = pad.on(frontCopper);
                const bool back = pad.on(backCopper);
                const bool mask = (front && pad.on("B.Mask")) || (back && pad.on("F.Mask"));
                const bool paste = (front && pad.on("B.Paste")) || (back && pad.on("F.Paste"));
                if (!component) {
                    if (count == 0) {
                        found(Problem::NonComponentPadWithoutCopper, pad);
                        return;
                    }
                    if (!front && !back && std::ranges::any_of(std::array{"F.Mask", "B.Mask", "F.Paste", "B.Paste"}, [&](const char* layer) { return pad.on(layer); })) {
                        found(Problem::InnerPadWithMaskOrPaste, pad);
                    }
                    if (_footprint.stackup.empty() && std::ranges::any_of(_copper, [&](const std::string& layer) { return innerNumber(layer) && pad.on(layer); })) {
                        found(Problem::InnerPadWithoutStackup, pad);
                    }
                } else if (count > 0 && !front && !back) {
                    found(Problem::OnlyInnerCopper, pad);
                }
                // KiCad 10 has no non-component pads, whose rules are always KiCad 11's.
                if (newer() || !component) {
                    if (count > 1) {
                        found(Problem::SeveralCopperLayers, pad);
                    }
                    if (mask) {
                        found(Problem::WrongSideMask, pad);
                    }
                    if (paste) {
                        found(Problem::WrongSidePaste, pad);
                    }
                } else if (front && back) {
                    found(Problem::BothOuterCopperLayers, pad);
                } else if (mask || paste) {
                    found(mask ? Problem::WrongSideMask : Problem::WrongSidePaste, pad);
                }
            }

            void checkProperty(const Pad& pad) {
                if (!pad.pad->property) {
                    return;
                }
                const board::PadType type = pad.pad->type;
                bool fits = true;
                switch (*pad.pad->property) {
                    case board::PadProperty::FiducialGlobal:
                    case board::PadProperty::FiducialLocal:
                    case board::PadProperty::Testpoint:
                    case board::PadProperty::Heatsink:
                        fits = type != board::PadType::NonPlatedThroughHole;
                        break;
                    case board::PadProperty::Castellated:
                    case board::PadProperty::Mechanical:
                        fits = type == board::PadType::ThroughHole;
                        break;
                    case board::PadProperty::Bga:
                        fits = type == board::PadType::Smd;
                        break;
                    case board::PadProperty::Pressfit:
                        fits = type == board::PadType::ThroughHole && roundDrill(pad) > 0;
                        break;
                }
                if (!fits) {
                    found(Problem::PropertyDoesNotFit, pad);
                }
            }

            /// By the pad's own clearance and margins, not its footprint's.
            void checkMargins(const Pad& pad) {
                const double maskMargin = pad.pad->solderMaskMargin.value_or(0.0);
                const std::int64_t shrunk = onGrid(-maskMargin);
                const std::int64_t pasteMargin = onGrid(pad.pad->solderPasteMargin.value_or(0.0));
                const double pasteRatio = pad.pad->solderPasteMarginRatio.value_or(0.0);
                for (const Definition& definition : pad.definitions) {
                    const detail::PadOutline& outline = definition.outline;
                    const bool custom = outline.shape == board::PadShape::Custom;
                    if (definition.clearance.value_or(0.0) < 0.0) {
                        found(Problem::NegativeClearance, pad, definition.shown);
                    }
                    Vector2d size{outline.size.x(), outline.shape == board::PadShape::Circle ? outline.size.x() : outline.size.y()};
                    const auto tooNarrow = [&](const Vector2d& across) { return shrunk > onGrid(across.x()) || shrunk > onGrid(across.y()); };
                    if (shrunk > 0 && (custom ? std::ranges::any_of(*outline.primitives,
                                                                    [&](const board::PadPrimitive& primitive) {
                                                                        const auto* shape = std::get_if<board::ShapeItem>(&primitive);
                                                                        const auto box = shape ? shape->boundingBox(_environment) : Result<geo::Box2d>{};
                                                                        return shape && box && tooNarrow(box->size());
                                                                    })
                                              : tooNarrow(size))) {
                        found(Problem::MaskMarginTooNegative, pad, definition.shown);
                    }
                    if (custom) {
                        // Across it in the pad's own axes.
                        const LayerItem* whole = land(pad, definition.layer);
                        const geo::RigidTransform turnedBack({}, geo::Angled::degrees(-pad.pad->position().angle.degrees()));
                        size = whole ? detail::placedShape(whole->shape, turnedBack.matrix()).boundingBox().size() : Vector2d{};
                    }
                    const auto gone = [&](double dimension) {
                        return onGrid(dimension) + pasteMargin + std::llround(static_cast<double>(onGrid(dimension)) * pasteRatio) <= 0;
                    };
                    if (gone(size.x()) || gone(size.y())) {
                        found(Problem::NoPasteLeft, pad, definition.shown);
                    }
                }
            }

            // --- pairs of pads --------------------------------------------------------------

            /// The diameter of the pad's drill in nanometres, if it is as wide as it is high.
            static std::int64_t roundDrill(const Pad& pad) {
                const Vector2d size = drillOf(*pad.pad);
                const std::int64_t width = onGrid(size.x());
                return width > 0 && width == onGrid(size.y()) ? width : 0;
            }

            /// The net-tie group whose pads the pad may touch: the last to name it.
            [[nodiscard]] std::optional<std::size_t> groupOf(const Pad& pad) const {
                const auto found = _groupOf.find(pad.pad->number);
                return found == _groupOf.end() ? std::nullopt : std::optional(found->second);
            }

            [[nodiscard]] bool tied(const Pad& a, const Pad& b) const {
                const auto group = groupOf(a);
                return group && group == groupOf(b);
            }

            void checkPairs() {
                for (std::size_t i = 0; i < _pads.size(); ++i) {
                    for (std::size_t j = i + 1; j < _pads.size(); ++j) {
                        compareHoles(_pads[i], _pads[j]);
                        compareCopper(_pads[i], _pads[j]);
                    }
                }
            }

            void compareHoles(const Pad& first, const Pad& second) {
                const std::int64_t diameter = roundDrill(first);
                if (diameter == 0 || roundDrill(second) == 0) {
                    return;
                }
                const std::int64_t x = std::abs(onGrid(first.position().x()) - onGrid(second.position().x()));
                const std::int64_t y = std::abs(onGrid(first.position().y()) - onGrid(second.position().y()));
                const std::int64_t radius = diameter / 2 + diameter % 2;
                if (x == 0 && y == 0) {
                    found(Problem::HolesCoLocated, first.position(), {first.item, second.item});
                } else if (x < radius && y < radius && static_cast<double>(x) * static_cast<double>(x) + static_cast<double>(y) * static_cast<double>(y) <
                                                           static_cast<double>(radius) * static_cast<double>(radius)) {
                    found(Problem::HoleCentreInHole, first.position(), {first.item, second.item});
                }
            }

            void compareCopper(const Pad& first, const Pad& second) {
                if ((!first.pad->number.empty() && first.pad->number == second.pad->number) || tied(first, second)) {
                    return;
                }
                // Once for each two definitions that meet on a layer.
                std::set<std::pair<std::size_t, std::size_t>> compared;
                for (const std::string& layer : _copper) {
                    if (!first.on(layer) || !second.on(layer) ||
                        !compared.emplace(definitionOn(*first.pad, first.definitions, layer), definitionOn(*second.pad, second.definitions, layer)).second) {
                        continue;
                    }
                    const LayerItem* a = land(first, layer);
                    const LayerItem* b = land(second, layer);
                    if (const auto at = a && b ? contact(*a, *b) : std::nullopt) {
                        found(Problem::PadsTouch, *at, {first.item, second.item}, layer);
                    }
                }
            }

            /// Where two shapes overlap, if they do.  Those that only touch are in contact where both
            /// are straight, and have no round part: a round shape is measured from its middle, and
            /// touching is not nearer than its radius.  `outline` says that `b` is an outline of
            /// copper, whose straight edges count whatever the rest of it is.
            static std::optional<Point2d> contact(const LayerItem& a, const LayerItem& b, bool outline = false) {
                if (detail::gapBetween(a.box, b.box) > detail::meeting) {
                    return std::nullopt;
                }
                const auto apart = detail::separationOf(a, b, 0.0);
                if (!apart || !apart->contact) {
                    return std::nullopt;
                }
                const bool together = apart->overlap || reachesInto(a.shape, b.shape) || reachesInto(b.shape, a.shape) ||
                                      (straightSided(a.shape) && (outline || straightSided(b.shape)) && straightEdgesMeet(a.shape, b.shape));
                return together ? std::optional(apart->first) : std::nullopt;
            }

            // --- net ties -------------------------------------------------------------------

            void findNetTies() {
                for (std::size_t g = 0; g < _footprint.netTiePadGroups.size(); ++g) {
                    const std::string& group = _footprint.netTiePadGroups[g];
                    _netTie = _netTie || !group.empty();
                    for (auto& number : netTiePads(group)) {
                        _groupsOf[number].insert(g);
                        _groupOf.insert_or_assign(std::move(number), g);
                    }
                }
            }

            void checkNetTies() {
                for (const auto& [number, groups] : _groupsOf) {
                    if (std::ranges::none_of(_pads, [&](const Pad& pad) { return pad.pad->number == number; })) {
                        found(Problem::UnknownNetTiePad, Point2d{}, {}, std::nullopt, number);
                    }
                    if (newer() && groups.size() > 1) {
                        found(Problem::PadInSeveralNetTies, Point2d{}, {}, std::nullopt, number);
                    }
                }
                for (const std::string& layer : _copper) {
                    // KiCad 10 looks at no other inner layer.
                    if (newer() || layer == frontCopper || layer == firstInner || layer == backCopper) {
                        checkBridges(layer);
                    }
                }
            }

            void checkBridges(const std::string& layer) {
                std::map<std::size_t, LayerItem> copper = drawnOn(layer);
                addZones(layer, copper);
                std::vector<BRep2d> shapes;
                for (const auto& [item, shape] : copper) {
                    shapes.push_back(shape.shape);
                }
                for (BRep2d& part : detail::joinedShapes(std::move(shapes)).components()) {
                    const LayerItem outline = detail::holeItem(std::move(part));
                    const Pad* reference = nullptr;
                    for (const Pad& pad : _pads) {
                        const LayerItem* own = pad.on(layer) ? land(pad, layer) : nullptr;
                        if (!own || !contact(*own, outline, true)) {
                            continue;
                        }
                        if (!reference) {
                            reference = &pad;
                        } else if (!tied(*reference, pad)) {
                            std::vector<std::size_t> items{reference->item, pad.item};
                            for (const auto& [item, shape] : copper) {
                                if (detail::touching(shape, outline)) {
                                    items.push_back(item);
                                }
                            }
                            found(Problem::CopperBridgesPads, nearestOn(outline.shape, middleOf(reference->position(), pad.position())), std::move(items), layer);
                        }
                    }
                }
            }

            // --- silkscreen -----------------------------------------------------------------

            void checkSilkscreen() {
                checkSilkscreen("F.SilkS", "F.Mask", frontCopper);
                checkSilkscreen("B.SilkS", "B.Mask", backCopper);
            }

            /// Makes each table on `layer` all that it encloses.
            void addTables(const std::string& layer, std::map<std::size_t, LayerItem>& out) {
                if (_tables.items().empty()) {
                    return;
                }
                auto shapes = detail::BoardAccess::drawnShapes(_tables, _tables.items().front(), layer, _environment);
                if (!shapes) {
                    warn("the tables on " + layer, shapes.error());
                    return;
                }
                for (auto& one : *shapes) {
                    if (!qicad::holdsAlternative<board::TableItem>(_footprint.items[*one.child]) || one.shape.loops.empty()) {
                        continue;
                    }
                    BRep2d whole = detail::solidLand(one.shape);
                    if (const auto drawn = out.find(*one.child); drawn != out.end()) {
                        whole = whole.united(drawn->second.shape);
                    }
                    out.insert_or_assign(*one.child, detail::holeItem(std::move(whole)));
                }
            }

            /// Grows an opening by `margin`, to nothing if that is all of it.
            static void grow(LayerItem& opening, double margin) {
                if (margin != 0.0) {
                    opening = detail::holeItem(opening.shape.expanded(margin));
                }
            }

            /// How far the mask's opening reaches past the pad: KiCad 10 leaves it out.
            [[nodiscard]] double padMargin(const Pad& pad, const std::string& mask, const std::string& copper) const {
                if (!newer()) {
                    return 0.0;
                }
                const double margin = detail::maskMargin(_drawn, nullptr, _drawn.items().front(), {0, pad.item}, mask);
                // Inwards, half the smaller way across at the most.
                const detail::PadOutline& outline = pad.definitions[definitionOn(*pad.pad, pad.definitions, copper)].outline;
                const double across = outline.shape == board::PadShape::Circle ? outline.size.x() : std::min(outline.size.x(), outline.size.y());
                return std::max(margin, -across / 2.0);
            }

            /// The same of a copper shape the mask is open over.
            [[nodiscard]] double exposedMargin(std::size_t item, const std::string& mask) const {
                if (!newer()) {
                    return 0.0;
                }
                const double margin = detail::maskMargin(_drawn, nullptr, _drawn.items().front(), {0, item}, mask);
                // One not filled is drawn no thinner than nothing: here, than a nanometre.
                const auto& shape = qicad::get<board::ShapeItem>(_footprint.items[item]);
                const bool filled = shape.fill && shape.fill->type.value_or(board::FillType::None) != board::FillType::None;
                const double width = shape.stroke ? shape.stroke->width.value_or(0.0) : 0.0;
                return filled ? margin : std::max(margin, std::min(0.0, (detail::nanometre - width) / 2.0));
            }

            void checkSilkscreen(const std::string& silkscreen, const std::string& mask, const std::string& copper) {
                const auto& items = _footprint.items;
                const auto graphicsOn = [&](const std::string& layer) {
                    std::map<std::size_t, LayerItem> out = drawnOn(layer);
                    std::erase_if(out, [&](const auto& entry) { return field(items[entry.first]); });
                    addTables(layer, out);
                    return out;
                };
                const std::map<std::size_t, LayerItem> lines = graphicsOn(silkscreen);
                if (lines.empty()) {
                    return;
                }
                std::map<std::size_t, LayerItem> openings = graphicsOn(mask);
                // Copper graphics that are on the mask too.
                const auto exposed = [&](const board::FootprintItem& item) {
                    const auto* shape = qicad::getIf<board::ShapeItem>(&item);
                    return shape && shape->maskLayer == mask;
                };
                if (std::ranges::any_of(items, exposed)) {
                    for (auto& [item, shape] : graphicsOn(copper)) {
                        if (exposed(items[item])) {
                            grow(shape, exposedMargin(item, mask));
                            openings.emplace(item, std::move(shape));
                        }
                    }
                }
                for (const Pad& pad : _pads) {
                    if (const LayerItem* own = pad.on(mask) ? land(pad, copper) : nullptr) {
                        LayerItem opening = *own;
                        grow(opening, padMargin(pad, mask, copper));
                        openings.emplace(pad.item, std::move(opening));
                    }
                }
                for (const auto& [line, shape] : lines) {
                    for (const auto& [opening, open] : openings) {
                        if (const auto at = contact(shape, open)) {
                            found(Problem::SilkscreenOverMaskOpening, *at, {line, opening}, silkscreen);
                        }
                    }
                }
            }

            const board::FootprintContent& _footprint;
            const Environment& _environment;
            const Options& _options;
            std::vector<std::string> _copper;
            std::vector<Pad> _pads;
            Board _drawn;
            Board _lands;
            Board _tables;
            std::map<std::string, std::map<std::size_t, LayerItem>> _landsOn;
            std::map<std::size_t, BRep2d> _holes;
            /// Whether any net-tie group says anything; the groups each number is in; and the last.
            bool _netTie = false;
            std::map<std::string, std::set<std::size_t>> _groupsOf;
            std::map<std::string, std::size_t> _groupOf;
            Report _report;
        };

        /// `pad 3`, `unnumbered pad`, `line`, `field Reference` and so on.
        std::string itemText(const board::FootprintItem& item) {
            return qicad::visit(
                [](const auto& value) -> std::string {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, board::PadItem>) {
                        return value.number.empty() ? "unnumbered pad" : "pad " + value.number;
                    } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                        static constexpr std::array<std::string_view, 9> names = {"line",    "rectangle", "rectangle", "circle",        "arc",
                                                                                  "polygon", "curve",     "ellipse",   "elliptical arc"};
                        static_assert(std::variant_size_v<board::GraphicShape> == names.size());
                        return std::string(names[value.shape.index()]);
                    } else if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                        return "field " + value.name;
                    } else if constexpr (std::is_same_v<T, board::FootprintText>) {
                        return "text \"" + value.attributes.text.text + "\"";
                    } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                        return "text box";
                    } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                        return "zone";
                    } else if constexpr (std::is_same_v<T, board::TableItem>) {
                        return "table";
                    } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                        return "dimension";
                    } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                        return "barcode";
                    } else if constexpr (std::is_same_v<T, board::ImageItem>) {
                        return "image";
                    } else {
                        return "item";
                    }
                },
                item);
        }

    }  // namespace

    drc::Check checkOf(Problem problem) noexcept {
        switch (problem) {
            case Problem::OpenCourtyard:
            case Problem::CrossingCourtyard:
                return drc::Check::MalformedCourtyard;
            case Problem::MissingCourtyard:
                return drc::Check::MissingCourtyard;
            case Problem::WrongMountingType:
                return drc::Check::FootprintTypeMismatch;
            case Problem::NoSize:
            case Problem::SeparateCustomShapes:
            case Problem::ExcessiveTrapezoidDelta:
            case Problem::NegativeRatio:
            case Problem::ExcessiveChamfer:
            case Problem::DrillOnSurfacePad:
            case Problem::DrillTooSmall:
            case Problem::NonComponentPadWithoutCopper:
            case Problem::InnerPadWithMaskOrPaste:
                return drc::Check::PadstackInvalid;
            case Problem::NoHole:
                return drc::Check::ThroughHolePadWithoutHole;
            case Problem::ExcessiveRadius:
            case Problem::HoleLeavesNoCopper:
            case Problem::HoleOutsidePad:
            case Problem::HoleWithoutOuterCopper:
            case Problem::ConnectorWithPaste:
            case Problem::BothOuterCopperLayers:
            case Problem::SeveralCopperLayers:
            case Problem::OnlyInnerCopper:
            case Problem::WrongSideMask:
            case Problem::WrongSidePaste:
            case Problem::PropertyDoesNotFit:
            case Problem::NegativeClearance:
            case Problem::MaskMarginTooNegative:
            case Problem::NoPasteLeft:
            case Problem::InnerPadWithoutStackup:
                return drc::Check::Padstack;
            case Problem::HolesCoLocated:
                return drc::Check::HolesCoLocated;
            case Problem::HoleCentreInHole:
                return drc::Check::HoleToHole;
            case Problem::PadsTouch:
            case Problem::CopperBridgesPads:
                return drc::Check::ShortingItems;
            case Problem::UnknownNetTiePad:
            case Problem::PadInSeveralNetTies:
                return drc::Check::Footprint;
            case Problem::SilkscreenOverMaskOpening:
                return drc::Check::SilkscreenOverCopper;
        }
        return drc::Check::GenericError;
    }

    std::string_view to_string(Problem problem) noexcept {
        switch (problem) {
            case Problem::OpenCourtyard:
                return "the courtyard is not a closed shape";
            case Problem::CrossingCourtyard:
                return "the courtyard crosses itself";
            case Problem::MissingCourtyard:
                return "there is no courtyard";
            case Problem::WrongMountingType:
                return "the pads are not of the type the footprint says it is";
            case Problem::NoSize:
                return "the pad has no size";
            case Problem::SeparateCustomShapes:
                return "the custom pad's shapes do not join into one";
            case Problem::ExcessiveTrapezoidDelta:
                return "the trapezoid's delta is larger than the pad";
            case Problem::NegativeRatio:
                return "a corner ratio is negative";
            case Problem::ExcessiveChamfer:
                return "the chamfer ratio is too large";
            case Problem::DrillOnSurfacePad:
                return "a surface pad has a hole";
            case Problem::DrillTooSmall:
                return "the hole is too small to drill";
            case Problem::NoHole:
                return "a through-hole pad has no hole";
            case Problem::ExcessiveRadius:
                return "the corner radius ratio is too large";
            case Problem::HoleLeavesNoCopper:
                return "the hole leaves no copper";
            case Problem::HoleOutsidePad:
                return "the hole's centre is outside the pad";
            case Problem::HoleWithoutOuterCopper:
                return "the pad has a hole, but no copper on either side";
            case Problem::ConnectorWithPaste:
                return "a connector pad has paste";
            case Problem::BothOuterCopperLayers:
                return "a surface pad is on both sides";
            case Problem::SeveralCopperLayers:
                return "a surface pad is on several copper layers";
            case Problem::OnlyInnerCopper:
                return "a surface pad has copper only on inner layers";
            case Problem::WrongSideMask:
                return "the mask is open on the side the pad is not on";
            case Problem::WrongSidePaste:
                return "there is paste on the side the pad is not on";
            case Problem::PropertyDoesNotFit:
                return "the pad's fabrication property does not suit its type or hole";
            case Problem::NegativeClearance:
                return "the pad's clearance is negative";
            case Problem::MaskMarginTooNegative:
                return "the pad's mask margin is larger than the pad";
            case Problem::NoPasteLeft:
                return "the pad's paste margins leave no paste";
            case Problem::NonComponentPadWithoutCopper:
                return "a non-component pad is on no copper layer";
            case Problem::InnerPadWithMaskOrPaste:
                return "a non-component pad on inner copper alone has mask or paste";
            case Problem::InnerPadWithoutStackup:
                return "a non-component pad is on inner copper, but the footprint has no stackup of its own";
            case Problem::HolesCoLocated:
                return "two holes are in one place";
            case Problem::HoleCentreInHole:
                return "one hole's centre is inside another";
            case Problem::PadsTouch:
                return "two pads touch";
            case Problem::CopperBridgesPads:
                return "copper joins pads no net tie does";
            case Problem::UnknownNetTiePad:
                return "a net tie names a pad there is not";
            case Problem::PadInSeveralNetTies:
                return "a pad is in several net ties";
            case Problem::SilkscreenOverMaskOpening:
                return "silkscreen is over an opening in the mask";
        }
        return {};
    }

    Severity defaultSeverity(drc::Check check, bool onBoard) noexcept {
        switch (check) {
            case drc::Check::MissingCourtyard:
                return onBoard ? Severity::Warning : Severity::Error;
            case drc::Check::FootprintTypeMismatch:
            case drc::Check::Padstack:
            case drc::Check::HolesCoLocated:
            case drc::Check::HoleToHole:
                return Severity::Warning;
            default:
                return Severity::Error;
        }
    }

    Report check(const board::FootprintContent& footprint, const Environment& environment, const Options& options) {
        return Checker(footprint, environment, options).run();
    }

    std::vector<std::string> netTiePads(std::string_view group) {
        std::vector<std::string> out;
        std::string number;
        // How much of `number` is there whatever the space after it: up to what was last
        // quoted or is no space.
        std::size_t kept = 0;
        const auto finish = [&] {
            number.resize(kept);
            if (!number.empty()) {
                out.push_back(std::move(number));
            }
            number.clear();
            kept = 0;
        };
        for (std::size_t i = 0; i < group.size(); ++i) {
            const char c = group[i];
            const bool quoted = c == '\\' && i + 1 < group.size();
            if (quoted) {
                number += group[++i];
                kept = number.size();
            } else if (c == ',') {
                finish();
            } else if (std::string_view(" \t\r\n\v\f").contains(c)) {
                if (!number.empty()) {
                    number += c;
                }
            } else {
                number += c;
                kept = number.size();
            }
        }
        finish();
        return out;
    }

    std::string describe(const Finding& finding, const board::FootprintContent& footprint) {
        const auto item = [&](std::size_t i) {
            return i < finding.items.size() && finding.items[i] < footprint.items.size() ? itemText(footprint.items[finding.items[i]]) : std::string("item");
        };
        const std::string on = finding.layer ? " on " + *finding.layer : std::string();
        switch (finding.problem) {
            case Problem::MissingCourtyard:
                return std::string(to_string(finding.problem));
            case Problem::OpenCourtyard:
            case Problem::CrossingCourtyard:
                return std::string(to_string(finding.problem)) + on;
            case Problem::WrongMountingType: {
                const bool through = std::ranges::find(footprint.attributes, "through_hole") != footprint.attributes.end();
                return through ? "the footprint says it is through-hole, but its pads are surface-mount" : "the footprint says it is surface-mount, but has through-hole pads";
            }
            case Problem::HolesCoLocated:
                return std::format("the holes of {} and {} are in one place", item(0), item(1));
            case Problem::HoleCentreInHole:
                return std::format("the centre of one hole is inside another, of {} and {}", item(0), item(1));
            case Problem::PadsTouch:
                return std::format("{} and {} touch{}", item(0), item(1), on);
            case Problem::CopperBridgesPads: {
                std::string copper;
                for (std::size_t i = 2; i < finding.items.size(); ++i) {
                    copper += (i == 2 ? "" : i + 1 == finding.items.size() ? " and " : ", ") + item(i);
                }
                return std::format("{} and {} are joined{} by copper ({}), and no net tie joins them", item(0), item(1), on, copper);
            }
            case Problem::UnknownNetTiePad:
                return std::format("a net tie names pad {}, which there is not", finding.number);
            case Problem::PadInSeveralNetTies:
                return std::format("pad {} is in several net ties", finding.number);
            case Problem::SilkscreenOverMaskOpening:
                return std::format("{}{} is over an opening in the mask, of {}", item(0), on, item(1));
            default:
                // Of one pad.
                return std::format("{}{}: {}", item(0), on, to_string(finding.problem));
        }
    }

    Json encode(const Report& report, const board::FootprintContent& footprint) {
        Json findings = Json::array();
        for (const Finding& finding : report.findings) {
            Json items = Json::array();
            for (const std::size_t i : finding.items) {
                Json item{{"index", i}};
                if (i < footprint.items.size()) {
                    item["description"] = itemText(footprint.items[i]);
                    qicad::visit(
                        [&](const auto& value) {
                            std::optional<Uuid> uuid;
                            if constexpr (requires { value.uuid(); }) {
                                uuid = value.uuid();
                            } else if constexpr (requires { value.attributes.uuid; }) {
                                uuid = value.attributes.uuid;
                            }
                            if (uuid) {
                                item["uuid"] = uuid->str();
                            }
                        },
                        footprint.items[i]);
                }
                items.push_back(std::move(item));
            }
            Json one{{"check", drc::to_string(finding.check())}, {"severity", qicad::to_string(finding.severity)}, {"message", describe(finding, footprint)},
                     {"x", finding.position.x()},                {"y", finding.position.y()},                      {"items", std::move(items)}};
            if (finding.layer) {
                one["layer"] = *finding.layer;
            }
            findings.push_back(std::move(one));
        }
        Json warnings = Json::array();
        for (const Error& warning : report.warnings) {
            warnings.push_back(warning.message);
        }
        return Json{{"findings", std::move(findings)}, {"warnings", std::move(warnings)}};
    }

}  // namespace qicad::footprintChecker
