// Board::gerberData, exportGerbers and exportGerber: a board's layers as
// Gerber images, and the Gerber job file that lists them.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/BoardDrawing.hpp"
#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/Fabrication.hpp"
#include "Detail/Files.hpp"
#include "Detail/FootprintVariables.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Clearances.hpp"
#include "KiCad/CustomRules/Constraint.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Gerber.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Json.hpp"
#include "KiCad/Project.hpp"

namespace kicad {

    namespace {

        using customRules::ConstraintType;
        using geo::BRep2d;
        using Edge = BRep2d::Edge;

        /// The width of pad sketches on fabrication layers, as the CLI and jobs plot them.
        constexpr double sketchWidth = 0.1;
        /// The fabrication line width when the project gives none.
        constexpr double defaultFabLineWidth = 0.1;
        /// The board's geometric approximation error when the project gives none.
        constexpr double defaultMaxError = 0.005;

        /// `length` to the nearest nanometre, halves away from zero.
        double toNanometre(double length) {
            return std::round(length * 1e6) / 1e6;
        }

        // --- layers -------------------------------------------------------------------

        bool isCopper(std::string_view layer) {
            return layer.ends_with(".Cu");
        }

        bool isMask(std::string_view layer) {
            return layer.ends_with(".Mask");
        }

        bool isPaste(std::string_view layer) {
            return layer.ends_with(".Paste");
        }

        bool isSilk(std::string_view layer) {
            return layer.ends_with(".SilkS");
        }

        bool isFab(std::string_view layer) {
            return layer.ends_with(".Fab");
        }

        bool isFront(std::string_view layer) {
            return layer.starts_with("F.");
        }

        /// The outer copper of the side of the technical layer `layer`.
        std::string sideCopper(std::string_view layer) {
            return isFront(layer) ? "F.Cu" : "B.Cu";
        }

        /// The mask layer of the side of `layer`.
        std::string sideMask(std::string_view layer) {
            return isFront(layer) ? "F.Mask" : "B.Mask";
        }

        /// The canonical names of the board's layers `names` selects, in the
        /// order given, each group's layers in ascending layer ID; names that
        /// select nothing are left out, and each layer is taken once.
        std::vector<std::string> selectedLayers(const Board& board, const std::vector<std::string>& names) {
            std::vector<const board::LayerDefinition*> byId;
            for (const auto& definition : board.layers()) {
                byId.push_back(&definition);
            }
            std::ranges::stable_sort(byId, {}, &board::LayerDefinition::id);
            const auto group = [&](std::string_view name) -> std::optional<std::function<bool(const std::string&)>> {
                const auto suffix = [](std::string ending) {
                    return std::function<bool(const std::string&)>([ending](const std::string& n) { return n.ends_with(ending); });
                };
                if (name == "*") {
                    return std::function<bool(const std::string&)>([](const std::string&) { return true; });
                }
                if (name == "*.Cu") {
                    return suffix(".Cu");
                }
                if (name == "*In.Cu") {
                    return std::function<bool(const std::string&)>([](const std::string& n) { return n.starts_with("In") && n.ends_with(".Cu"); });
                }
                if (name == "F&B.Cu") {
                    return std::function<bool(const std::string&)>([](const std::string& n) { return n == "F.Cu" || n == "B.Cu"; });
                }
                if (name == "*.Adhes" || name == "*.Adhesive") {
                    return suffix(".Adhes");
                }
                if (name == "*.Paste") {
                    return suffix(".Paste");
                }
                if (name == "*.Mask") {
                    return suffix(".Mask");
                }
                if (name == "*.SilkS" || name == "*.Silkscreen") {
                    return suffix(".SilkS");
                }
                if (name == "*.Fab") {
                    return suffix(".Fab");
                }
                if (name == "*.CrtYd" || name == "*.Courtyard") {
                    return suffix(".CrtYd");
                }
                return std::nullopt;
            };
            // The standard UI names whose canonical names differ.
            const auto uiName = [](std::string name) {
                for (const auto& [ui, canonical] : {std::pair{".Silkscreen", ".SilkS"}, std::pair{".Adhesive", ".Adhes"}, std::pair{".Courtyard", ".CrtYd"}}) {
                    if (name.ends_with(ui)) {
                        return name.substr(0, name.size() - std::string_view(ui).size()) + canonical;
                    }
                }
                for (const auto& [ui, canonical] :
                     {std::pair{"User.Drawings", "Dwgs.User"}, std::pair{"User.Comments", "Cmts.User"}, std::pair{"User.Eco1", "Eco1.User"},
                      std::pair{"User.Eco2", "Eco2.User"}}) {
                    if (name == ui) {
                        return std::string(canonical);
                    }
                }
                return name;
            };
            std::vector<std::string> out;
            const auto take = [&](const std::string& name) {
                if (std::ranges::find(out, name) == out.end()) {
                    out.push_back(name);
                }
            };
            for (const std::string& given : names) {
                const std::string name = [&] {
                    const auto first = given.find_first_not_of(" \t");
                    const auto last = given.find_last_not_of(" \t");
                    return first == std::string::npos ? std::string{} : given.substr(first, last - first + 1);
                }();
                if (const auto matches = group(name)) {
                    for (const auto* definition : byId) {
                        if ((*matches)(definition->name)) {
                            take(definition->name);
                        }
                    }
                    continue;
                }
                const auto& layers = board.layers();
                if (const auto found = std::ranges::find(layers, std::optional(name), &board::LayerDefinition::displayName); found != layers.end()) {
                    take(found->name);
                } else if (const auto canonical = std::ranges::find(layers, name, &board::LayerDefinition::name); canonical != layers.end()) {
                    take(canonical->name);
                } else if (const auto ui = std::ranges::find(layers, uiName(name), &board::LayerDefinition::name); ui != layers.end()) {
                    take(ui->name);
                }
            }
            return out;
        }

        /// The layer's display name, or its canonical name without one.
        std::string shownName(const Board& board, const std::string& layer) {
            for (const auto& definition : board.layers()) {
                if (definition.name == layer) {
                    return definition.displayName.value_or(definition.name);
                }
            }
            return layer;
        }

        /// The extension of the plot of `layer`: `gbr`, or the legacy one.
        std::string extensionOf(const std::string& layer, bool protel) {
            if (!protel) {
                return "gbr";
            }
            static const std::map<std::string, std::string, std::less<>> legacy{
                {"F.Cu", "gtl"},    {"B.Cu", "gbl"},    {"F.Adhes", "gta"}, {"B.Adhes", "gba"}, {"F.Paste", "gtp"},   {"B.Paste", "gbp"},
                {"F.SilkS", "gto"}, {"B.SilkS", "gbo"}, {"F.Mask", "gts"},  {"B.Mask", "gbs"},  {"Edge.Cuts", "gm1"},
            };
            if (const auto found = legacy.find(layer); found != legacy.end()) {
                return found->second;
            }
            if (layer.starts_with("In") && layer.ends_with(".Cu")) {
                return "g" + layer.substr(2, layer.size() - 5);
            }
            return "gbr";
        }

        /// `suffix` as a file name may hold it: trimmed, and the characters
        /// Windows forbids, `%` and `.` made `_`.
        std::string fileSafe(std::string suffix) {
            const auto first = suffix.find_first_not_of(" \t");
            const auto last = suffix.find_last_not_of(" \t");
            suffix = first == std::string::npos ? std::string{} : suffix.substr(first, last - first + 1);
            for (char& c : suffix) {
                if (std::string_view("\\/:*?\"<>|%.").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 32) {
                    c = '_';
                }
            }
            return suffix;
        }

        /// The `.FileFunction` values of `layer`'s plot.
        std::vector<std::string> fileFunction(const std::string& layer, const std::vector<std::string>& stack) {
            if (isCopper(layer)) {
                const auto at = std::ranges::find(stack, layer);
                const std::size_t position = static_cast<std::size_t>(at - stack.begin()) + 1;
                const std::string where = layer == "F.Cu" ? "Top" : layer == "B.Cu" ? "Bot" : "Inr";
                return {"Copper", "L" + std::to_string(position), where};
            }
            const std::string side = isFront(layer) ? "Top" : "Bot";
            if (isMask(layer)) {
                return {"Soldermask", side};
            }
            if (isPaste(layer)) {
                return {"Paste", side};
            }
            if (isSilk(layer)) {
                return {"Legend", side};
            }
            if (layer.ends_with(".Adhes")) {
                return {"Glue", side};
            }
            if (isFab(layer)) {
                return {"AssemblyDrawing", side};
            }
            if (layer == "Edge.Cuts") {
                return {"Profile", "NP"};
            }
            return {"Other", "User"};
        }

        std::string isoTime(std::chrono::system_clock::time_point when) {
            const std::time_t t = std::chrono::system_clock::to_time_t(when);
            std::tm utc{};
#if defined(_WIN32)
            gmtime_s(&utc, &t);
#else
            gmtime_r(&t, &utc);
#endif
            char buffer[32];
            std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S+00:00", &utc);
            return buffer;
        }

        // --- the parts of an image ------------------------------------------------------

        /// One object of a layer's image, in board coordinates.
        struct Part {
            enum class Kind {
                Flash,
                Region,
                Stroke
            };
            Kind kind = Kind::Region;
            BRep2d shape{};
            gerber::Aperture aperture{};
            Point2d at{};
            std::vector<Edge> path{};
            /// The `.AperFunction` values; none for none.
            std::vector<std::string> function{};
            gerber::Attributes objectAttributes{};
            /// Whether it is a zone's fill, which mask healing grows with chamfered joins.
            bool zone = false;
        };

        bool near(double a, double b) {
            return std::abs(a - b) <= 1e-7;
        }

        /// `shape` as a standard aperture flashed at its centre, if it is
        /// one: a circle, or a rectangle or obround square to the axes.
        std::optional<std::pair<gerber::Aperture, Point2d>> standardAperture(const BRep2d& shape) {
            if (shape.loops.size() != 1) {
                return std::nullopt;
            }
            const auto& edges = shape.loops.front().edges;
            std::vector<const geo::Line2d*> lines;
            std::vector<const geo::Arc2d*> arcs;
            for (const Edge& edge : edges) {
                if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                    if ((line->end - line->start).magnitude() > 1e-9) {
                        lines.push_back(line);
                    }
                } else if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                    arcs.push_back(arc);
                } else {
                    return std::nullopt;
                }
            }
            const geo::Box2d box = shape.boundingBox();
            const Vector2d size = box.end - box.start;
            const Point2d centre = (box.start + box.end) / 2.0;
            const auto axial = [](const geo::Line2d* line) {
                return near(line->start.x(), line->end.x()) || near(line->start.y(), line->end.y());
            };
            if (lines.empty() && !arcs.empty()) {
                double sweep = 0.0;
                for (const auto* arc : arcs) {
                    if (!near(arc->radius, arcs.front()->radius) || (arc->center - arcs.front()->center).magnitude() > 1e-7) {
                        return std::nullopt;
                    }
                    sweep += std::abs(arc->sweep.radians());
                }
                if (near(sweep, 2.0 * std::numbers::pi)) {
                    return std::pair{
                        gerber::Aperture{gerber::Aperture::Shape::Circle, {2.0 * arcs.front()->radius, 2.0 * arcs.front()->radius}}, arcs.front()->center};
                }
                return std::nullopt;
            }
            if (arcs.empty() && lines.size() == 4 && std::ranges::all_of(lines, axial)) {
                return std::pair{gerber::Aperture{gerber::Aperture::Shape::Rectangle, size}, centre};
            }
            // An obround: two sides along its length, and its ends' arcs, in as many pieces as they come.
            if (lines.size() == 2 && !arcs.empty() && std::ranges::all_of(lines, axial) && !near(size.x(), size.y())) {
                const double radius = std::min(size.x(), size.y()) / 2.0;
                double sweep = 0.0;
                for (const auto* arc : arcs) {
                    if (!near(arc->radius, radius)) {
                        return std::nullopt;
                    }
                    sweep += std::abs(arc->sweep.radians());
                }
                const double straight = std::max(size.x(), size.y()) - 2.0 * radius;
                if (near(sweep, 2.0 * std::numbers::pi) && near((lines[0]->end - lines[0]->start).magnitude(), straight) &&
                    near((lines[1]->end - lines[1]->start).magnitude(), straight)) {
                    return std::pair{gerber::Aperture{gerber::Aperture::Shape::Obround, size}, centre};
                }
            }
            return std::nullopt;
        }

        /// A part of `shape`: a flash if it is a standard aperture, else a region.
        Part shapePart(BRep2d shape, std::vector<std::string> function = {}, gerber::Attributes objectAttributes = {}, bool flashable = true) {
            Part part;
            part.function = std::move(function);
            part.objectAttributes = std::move(objectAttributes);
            if (const auto standard = flashable ? standardAperture(shape) : std::nullopt) {
                part.kind = Part::Kind::Flash;
                part.aperture = standard->first;
                part.at = standard->second;
            } else {
                part.kind = Part::Kind::Region;
            }
            part.shape = std::move(shape);
            return part;
        }

        /// A stroke of `path` by a round aperture of `width`.
        Part strokePart(std::vector<Edge> path, double width, std::vector<std::string> function = {}, gerber::Attributes objectAttributes = {}) {
            Part part;
            part.kind = Part::Kind::Stroke;
            part.path = std::move(path);
            part.aperture = gerber::Aperture{gerber::Aperture::Shape::Circle, {width, width}};
            part.function = std::move(function);
            part.objectAttributes = std::move(objectAttributes);
            return part;
        }

        /// The ends of `edge`, start then end; none for an edge other than a line, circular arc
        /// or Bézier.
        std::optional<std::pair<Point2d, Point2d>> endsOf(const Edge& edge) {
            if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                return std::pair{line->start, line->end};
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                return std::pair{arc->startPoint(), arc->pointAt(arc->end())};
            }
            if (const auto* bezier = std::get_if<geo::Bezier2d>(&edge)) {
                return std::pair{bezier->start, bezier->end};
            }
            return std::nullopt;
        }

        /// `parts` with strokes of one aperture and attributes joined end to end into paths
        /// wherever their ends meet within detail::outlineJoinGap, as a board outline's are: a
        /// stroke reversed where that joins it, and a short line drawn across any gap, so a
        /// closed outline is drawn as one closed path that viewers and CAM can trace.
        /// Strokes keep their first appearance's place; other parts are left as they are.
        std::vector<Part> chainedStrokes(std::vector<Part> parts) {
            const double gap = detail::outlineJoinGap;
            const auto chainable = [](const Part& part) {
                if (part.kind != Part::Kind::Stroke || part.path.empty()) {
                    return false;
                }
                return std::ranges::all_of(part.path, [](const Edge& edge) { return endsOf(edge).has_value(); });
            };
            const auto pathStart = [](const Part& part) { return endsOf(part.path.front())->first; };
            const auto pathEnd = [](const Part& part) { return endsOf(part.path.back())->second; };
            const auto reverse = [](Part& part) {
                std::ranges::reverse(part.path);
                for (Edge& edge : part.path) {
                    edge = BRep2d::reversed(edge);
                }
            };
            const auto append = [&](Part& to, Part&& from) {
                const Point2d at = pathEnd(to);
                const Point2d next = pathStart(from);
                if ((next - at).magnitude() > 1e-9) {
                    to.path.push_back(geo::Line2d{at, next});
                }
                to.path.insert(to.path.end(), std::make_move_iterator(from.path.begin()), std::make_move_iterator(from.path.end()));
            };
            std::vector<Part> out;
            std::vector<bool> used(parts.size(), false);
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (used[i]) {
                    continue;
                }
                used[i] = true;
                Part chain = std::move(parts[i]);
                if (chainable(chain)) {
                    const auto same = [&](const Part& other) {
                        return chainable(other) && other.aperture == chain.aperture && other.function == chain.function &&
                               other.objectAttributes == chain.objectAttributes;
                    };
                    // Grow the end, then the start, by whichever stroke meets it nearest.
                    for (const bool atEnd : {true, false}) {
                        while ((pathStart(chain) - pathEnd(chain)).magnitude() > gap) {
                            const Point2d tip = atEnd ? pathEnd(chain) : pathStart(chain);
                            std::optional<std::size_t> best;
                            bool flip = false;
                            double nearest = gap;
                            for (std::size_t j = i + 1; j < parts.size(); ++j) {
                                if (used[j] || !same(parts[j])) {
                                    continue;
                                }
                                const double toStart = (pathStart(parts[j]) - tip).magnitude();
                                const double toEnd = (pathEnd(parts[j]) - tip).magnitude();
                                if (toStart <= nearest) {
                                    nearest = toStart;
                                    best = j;
                                    flip = !atEnd;
                                }
                                if (toEnd <= nearest && toEnd < toStart) {
                                    nearest = toEnd;
                                    best = j;
                                    flip = atEnd;
                                }
                            }
                            if (!best) {
                                break;
                            }
                            used[*best] = true;
                            Part next = std::move(parts[*best]);
                            if (flip) {
                                reverse(next);
                            }
                            if (atEnd) {
                                append(chain, std::move(next));
                            } else {
                                append(next, std::move(chain));
                                chain = std::move(next);
                            }
                        }
                    }
                    // Close a loop whose ends meet within the gap exactly.
                    const Point2d first = pathStart(chain);
                    const Point2d last = pathEnd(chain);
                    if (const double d = (first - last).magnitude(); d > 1e-9 && d <= gap && chain.path.size() > 1) {
                        chain.path.push_back(geo::Line2d{last, first});
                    }
                }
                out.push_back(std::move(chain));
            }
            return out;
        }

        /// The value of the footprint field `name`, as stored.
        std::optional<std::string> fieldOf(const board::FootprintInstanceItem& footprint, std::string_view name) {
            for (const auto& child : footprint.footprint.items) {
                if (const auto* field = kicad::getIf<board::FootprintProperty>(&child); field && field->name == name) {
                    return field->attributes.text.text;
                }
            }
            return std::nullopt;
        }

        /// Whether the footprint child `child` is its reference (`role` Reference) or value.
        bool showsField(const board::FootprintItem& child, board::TextRole role) {
            const std::string_view field = role == board::TextRole::Reference ? "Reference" : "Value";
            const std::string_view token = role == board::TextRole::Reference ? "${REFERENCE}" : "${VALUE}";
            if (const auto* property = kicad::getIf<board::FootprintProperty>(&child)) {
                return property->name == field || property->attributes.text.text.find(token) != std::string::npos;
            }
            if (const auto* text = kicad::getIf<board::FootprintText>(&child)) {
                return text->role == role || text->attributes.text.text.find(token) != std::string::npos;
            }
            return false;
        }

        /// The `.AperFunction` of a pad.
        std::vector<std::string> padFunction(const board::PadItem& pad) {
            if (pad.type == board::PadType::NonPlatedThroughHole) {
                return {"WasherPad"};
            }
            if (pad.property) {
                switch (*pad.property) {
                    case board::PadProperty::Heatsink:
                        return {"HeatsinkPad"};
                    case board::PadProperty::Castellated:
                        return {"CastellatedPad"};
                    case board::PadProperty::FiducialGlobal:
                        return {"FiducialPad", "Global"};
                    case board::PadProperty::FiducialLocal:
                        return {"FiducialPad", "Local"};
                    case board::PadProperty::Testpoint:
                        return {"TestPad"};
                    case board::PadProperty::Bga:
                        if (pad.type == board::PadType::Smd) {
                            return {"BGAPad", "CuDef"};
                        }
                        break;
                    default:
                        break;
                }
            }
            switch (pad.type) {
                case board::PadType::Smd:
                    return {"SMDPad", "CuDef"};
                case board::PadType::Connect:
                    return {"ConnectorPad"};
                default:
                    return {"ComponentPad"};
            }
        }

        /// The outline of `shape` as a path to stroke.
        std::vector<Edge> outlineOf(const BRep2d& shape) {
            std::vector<Edge> out;
            for (const auto& loop : shape.loops) {
                out.insert(out.end(), loop.edges.begin(), loop.edges.end());
            }
            return out;
        }

        /// Plots a board's layers under one set of options.
        class Plotter {
        public:
            Plotter(const Board& board, const Environment& environment, const board::GerberOptions& options)
                : _board(board), _environment(environment), _options(options), _stack(detail::copperStack(board)), _resolver(board, environment) {}

            /// The image of `layer`.
            Result<std::vector<Part>> image(const std::string& layer) {
                if (isMask(layer)) {
                    return maskImage(layer);
                }
                if (isCopper(layer)) {
                    return copperImage(layer);
                }
                return technicalImage(layer);
            }

        private:
            /// `margin`, or what the custom rules give `constraint` for the item at
            /// `reference`, when they give the constraint at all.
            double ruled(ConstraintType constraint, const board::ItemReference& reference, const std::string& layer, double margin) const {
                if (!_resolver.hasRule(constraint)) {
                    return margin;
                }
                const board::RuleBounds bounds = _resolver.ruleBounds(constraint, reference, layer);
                return bounds.opt ? bounds.opt->value : 0.0;
            }

            double boardMaskMargin() const { return _board.setup() ? _board.setup()->padToMaskClearance.value_or(0.0) : 0.0; }

            /// Object attributes of a part of the top-level item `item`, the
            /// footprint child `child` if any.
            gerber::Attributes objectAttributes(const board::Item& item, std::optional<std::size_t> child, const std::optional<NetName>& net) const {
                gerber::Attributes out;
                if (!_options.netlistAttributes) {
                    return out;
                }
                if (net && !net->name.empty()) {
                    out.push_back({".N", {net->name}});
                }
                if (const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item); footprint && child) {
                    const std::string reference = fieldOf(*footprint, "Reference").value_or("");
                    if (const auto* pad = kicad::getIf<board::PadItem>(&footprint->footprint.items[*child])) {
                        out.push_back({".P", {reference, pad->number}});
                    }
                    if (!reference.empty()) {
                        out.push_back({".C", {reference}});
                    }
                }
                return out;
            }

            std::vector<std::string> function(std::vector<std::string> values) const {
                return _options.netlistAttributes ? std::move(values) : std::vector<std::string>{};
            }

            /// The parts of copper layer `layer`.
            Result<std::vector<Part>> copperImage(const std::string& layer) {
                std::vector<Part> out;
                const auto& items = _board.items();
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const board::Item& item = items[i];
                    auto shapes = detail::BoardAccess::undrilledShapes(_board, item, layer, _environment);
                    if (!shapes) {
                        return std::unexpected(shapes.error());
                    }
                    for (auto& part : *shapes) {
                        const auto attributes = objectAttributes(item, part.child, part.net);
                        bool done = false;
                        const auto visitPart = [&](const auto& value) {
                            using T = std::decay_t<decltype(value)>;
                            if constexpr (std::is_same_v<T, board::PadItem>) {
                                out.push_back(shapePart(std::move(part.shape), function(padFunction(value)), attributes));
                                done = true;
                            } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                                out.push_back(shapePart(std::move(part.shape), function({"ViaPad"}), attributes));
                                done = true;
                            } else if constexpr (std::is_same_v<T, board::SegmentItem>) {
                                const double width = value.width.value_or(0.0);
                                if (width > 0.0) {
                                    const auto matrix = value.position().matrix();
                                    out.push_back(
                                        strokePart({geo::Line2d{geo::transformPoint(matrix, Point2d{}), geo::transformPoint(matrix, Point2d{value.end})}},
                                                   width, function({"Conductor"}), attributes));
                                    done = true;
                                }
                            } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                                const double width = value.width.value_or(0.0);
                                if (width > 0.0) {
                                    const auto matrix = value.position().matrix();
                                    geo::Arc2d arc = value.arc;
                                    arc.center = geo::transformPoint(matrix, arc.center);
                                    arc.start = arc.start + value.position().angle;
                                    out.push_back(strokePart({arc}, width, function({"Conductor"}), attributes));
                                    done = true;
                                }
                            } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                                out.push_back(shapePart(std::move(part.shape), function({"Conductor"}), attributes, false));
                                done = true;
                            } else if constexpr (std::is_same_v<T, board::FootprintProperty> || std::is_same_v<T, board::FootprintText>) {
                                if (skippedText(value)) {
                                    done = true;
                                }
                            }
                        };
                        visitAt(item, part.child, visitPart);
                        if (!done) {
                            out.push_back(shapePart(std::move(part.shape), function({part.net && !part.net->name.empty() ? "Conductor" : "NonConductor"}),
                                                    attributes, false));
                        }
                    }
                }
                return out;
            }

            /// Whether footprint text `value` is a reference or value left out.
            template <class T>
            bool skippedText(const T& value) const {
                const board::FootprintItem child{value};
                return (!_options.plotReferences && showsField(child, board::TextRole::Reference)) ||
                       (!_options.plotValues && showsField(child, board::TextRole::Value));
            }

            /// Calls `visit` with the top-level `item`, or its footprint child `child`.
            template <class F>
            void visitAt(const board::Item& item, std::optional<std::size_t> child, F&& visit) const {
                if (const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                    footprint && child && *child < footprint->footprint.items.size()) {
                    kicad::visit(visit, footprint->footprint.items[*child]);
                } else if (!child) {
                    kicad::visit(visit, item);
                }
            }

            /// Whether the footprint is not populated, under the environment's variant.
            bool notPopulated(const board::FootprintInstanceItem& footprint) const {
                const auto values = detail::footprintValues(footprint, _board, _environment);
                const auto dnp = detail::footprintValue(values, "DNP");
                return dnp && !dnp->empty();
            }

            /// An unfilled, solid-stroked graphic as a draw along its centreline with
            /// a round aperture, placed by `frame`; none for any other.  Drawn this way
            /// a profile's outline can be traced by viewers and CAM, which a region
            /// of the stroke's outline cannot.
            std::optional<Part> centreline(const board::ShapeItem& value, const Matrix3x3d& frame) const {
                const double width = value.stroke && value.stroke->width ? *value.stroke->width : 0.0;
                const auto type = value.stroke && value.stroke->type ? *value.stroke->type : StrokeType::Solid;
                const bool filled = value.fill && value.fill->type && *value.fill->type != board::FillType::None;
                if (width <= 0.0 || filled || (type != StrokeType::Solid && type != StrokeType::Default)) {
                    return std::nullopt;
                }
                std::vector<Edge> path;
                std::visit(
                    [&](const auto& shape) {
                        using S = std::decay_t<decltype(shape)>;
                        if constexpr (std::is_same_v<S, BRep2d>) {
                            // A `poly`'s loop runs through its points in order; its side from the
                            // last point back to the first is left implied, so draw it.
                            for (const auto& loop : shape.loops) {
                                path.insert(path.end(), loop.edges.begin(), loop.edges.end());
                                if (const auto first = loop.edges.empty() ? std::nullopt : endsOf(loop.edges.front()),
                                    last = loop.edges.empty() ? std::nullopt : endsOf(loop.edges.back());
                                    first && last && (first->first - last->second).magnitude() > 1e-9) {
                                    path.push_back(geo::Line2d{last->second, first->first});
                                }
                            }
                        } else if constexpr (requires { shape.brep(); }) {
                            for (const auto& loop : shape.brep().loops) {
                                path.insert(path.end(), loop.edges.begin(), loop.edges.end());
                            }
                        } else if constexpr (std::is_constructible_v<Edge, S>) {
                            path.push_back(Edge{shape});
                        }
                    },
                    value.shape);
                if (path.empty()) {
                    return std::nullopt;
                }
                BRep2d carrier;
                carrier.loops.push_back({std::move(path)});
                carrier = detail::placedShape(std::move(carrier), frame);
                return strokePart(std::move(carrier.loops.front().edges), width);
            }

            /// The parts of a layer that is neither copper nor mask.
            Result<std::vector<Part>> technicalImage(const std::string& layer) {
                std::vector<Part> out;
                std::optional<BRep2d> mask;
                if (_options.subtractMaskFromSilk && isSilk(layer)) {
                    auto openings = maskOpenings(sideMask(layer));
                    if (!openings) {
                        return std::unexpected(openings.error());
                    }
                    std::vector<BRep2d> shapes;
                    for (auto& part : *openings) {
                        shapes.push_back(std::move(part.shape));
                    }
                    mask = BRep2d::united(shapes);
                }
                const auto& items = _board.items();
                const bool fab = isFab(layer);
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const board::Item& item = items[i];
                    const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                    const bool sameSide = footprint && isFront(footprint->layer()) == isFront(layer);
                    const bool dnp = fab && footprint && sameSide && notPopulated(*footprint);
                    if (dnp && _options.hideDnpOnFab) {
                        continue;
                    }
                    auto shapes = _board.layerShapes(item, layer, _environment);
                    if (!shapes) {
                        return std::unexpected(shapes.error());
                    }
                    for (auto& part : *shapes) {
                        bool skip = false;
                        BRep2d shape = std::move(part.shape);
                        visitAt(item, part.child, [&](const auto& value) {
                            using T = std::decay_t<decltype(value)>;
                            if constexpr (std::is_same_v<T, board::FootprintProperty> || std::is_same_v<T, board::FootprintText>) {
                                skip = skippedText(value);
                            } else if constexpr (std::is_same_v<T, board::PadItem>) {
                                if (isPaste(layer) && footprint) {
                                    shape = pasteShape(value, *footprint, {i, part.child}, layer, std::move(shape));
                                }
                            } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                                if (!mask) {
                                    const Matrix3x3d frame = footprint && part.child ? detail::footprintFrame(*footprint) * value.position().matrix()
                                                                                     : value.position().matrix();
                                    if (auto stroke = centreline(value, frame)) {
                                        out.push_back(std::move(*stroke));
                                        skip = true;
                                    }
                                }
                            }
                        });
                        if (skip) {
                            continue;
                        }
                        if (mask) {
                            shape = shape.subtracted(*mask);
                        }
                        if (!shape.loops.empty()) {
                            out.push_back(shapePart(std::move(shape), {}, {}, !mask));
                        }
                    }
                    if (!fab || !footprint || !sameSide) {
                        continue;
                    }
                    if (_options.sketchPadsOnFab) {
                        auto lands = detail::BoardAccess::wholeLands(_board, item, sideCopper(layer), _environment);
                        if (!lands) {
                            return std::unexpected(lands.error());
                        }
                        for (const auto& land : *lands) {
                            out.push_back(strokePart(outlineOf(land.shape), sketchWidth));
                        }
                    }
                    if (dnp && _options.crossoutDnpOnFab) {
                        if (auto corners = footprintCorners(item, *footprint, layer); corners) {
                            const auto& c = *corners;
                            out.push_back(strokePart({geo::Line2d{c[0], c[2]}}, fabLineWidth()));
                            out.push_back(strokePart({geo::Line2d{c[1], c[3]}}, fabLineWidth()));
                        }
                    }
                }
                // The public specification marks the board outline's draws, in any file, as the
                // profile; viewers and CAM clip a negative image such as solder mask to it.
                if (layer == "Edge.Cuts") {
                    for (Part& part : out) {
                        part.function = {"Profile"};
                    }
                }
                return chainedStrokes(std::move(out));
            }

            /// The project's fabrication line width.
            double fabLineWidth() const {
                const Project* project = _environment.project;
                if (project && project->boardSettings() && project->boardSettings()->designSettings && project->boardSettings()->designSettings->defaults) {
                    return project->boardSettings()->designSettings->defaults->fabricationLineWidth.value_or(defaultFabLineWidth);
                }
                return defaultFabLineWidth;
            }

            /// The board's geometric approximation error.
            double maxError() const {
                const Project* project = _environment.project;
                if (project && project->boardSettings() && project->boardSettings()->designSettings && project->boardSettings()->designSettings->rules) {
                    return project->boardSettings()->designSettings->rules->maxError.value_or(defaultMaxError);
                }
                return defaultMaxError;
            }

            /// The corners, in order round it, of the rectangle square to
            /// `footprint` round its courtyard on the side of `layer`, or with
            /// none round its body: its pads' lands and its shapes on that fab
            /// layer.
            std::optional<std::array<Point2d, 4>> footprintCorners(const board::Item& item, const board::FootprintInstanceItem& footprint,
                                                                   const std::string& layer) const {
                const geo::RigidTransform placement = footprint.position();
                const Matrix3x3d toFootprint = placement.inverseMatrix();
                std::optional<geo::Box2d> box;
                const auto add = [&](const BRep2d& shape) {
                    if (shape.loops.empty()) {
                        return;
                    }
                    const geo::Box2d b = shape.transformed(toFootprint).boundingBox();
                    box = box ? geo::Box2d{Point2d{std::min(box->start.x(), b.start.x()), std::min(box->start.y(), b.start.y())},
                                           Point2d{std::max(box->end.x(), b.end.x()), std::max(box->end.y(), b.end.y())}}
                              : b;
                };
                add(detail::courtyardRegion(footprint, isFront(layer) ? "F.CrtYd" : "B.CrtYd"));
                if (!box) {
                    for (const std::string& on : {sideCopper(layer), layer}) {
                        if (auto shapes = _board.layerShapes(item, on, _environment)) {
                            for (const auto& part : *shapes) {
                                add(part.shape);
                            }
                        }
                    }
                }
                if (!box) {
                    return std::nullopt;
                }
                const Matrix3x3d toBoard = placement.matrix();
                return std::array<Point2d, 4>{
                    geo::transformPoint(toBoard, box->start), geo::transformPoint(toBoard, Point2d{box->end.x(), box->start.y()}),
                    geo::transformPoint(toBoard, box->end), geo::transformPoint(toBoard, Point2d{box->start.x(), box->end.y()})};
            }

            /// A pad's paste aperture, `land` its shape on the paste layer
            /// `layer`: grown by the margins `mx` and `my` along the pad's own
            /// axes, from the absolute margin and the ratio of the pad's size.
            BRep2d pasteShape(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const board::ItemReference& reference,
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

            /// The openings of the mask layer `mask`, before healing.
            Result<std::vector<Part>> maskOpenings(const std::string& mask) {
                if (const auto found = _openings.find(mask); found != _openings.end()) {
                    return found->second;
                }
                std::vector<Part> out;
                const std::string copper = sideCopper(mask);
                const bool front = isFront(mask);
                const bool hasCopper = std::ranges::find(_stack, copper) != _stack.end();
                const auto& items = _board.items();
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const board::Item& item = items[i];
                    const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                    auto shapes = _board.layerShapes(item, mask, _environment);
                    if (!shapes) {
                        return std::unexpected(shapes.error());
                    }
                    for (auto& part : *shapes) {
                        double margin = 0.0;
                        visitAt(item, part.child, [&](const auto& value) {
                            if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::PadItem>) {
                                if (std::ranges::any_of(value.layers, [](const std::string& name) { return name.ends_with(".Cu"); })) {
                                    margin = ruled(ConstraintType::SolderMaskExpansion, {i, part.child}, mask,
                                                   value.solderMaskMargin.value_or(footprint && footprint->footprint.solderMaskMargin
                                                                                       ? *footprint->footprint.solderMaskMargin
                                                                                       : boardMaskMargin()));
                                }
                            }
                        });
                        bool zone = false;
                        visitAt(item, part.child, [&](const auto& value) { zone = std::is_same_v<std::decay_t<decltype(value)>, board::ZoneItem>; });
                        BRep2d shape = margin == 0.0 ? std::move(part.shape) : part.shape.expanded(margin);
                        if (!shape.loops.empty()) {
                            out.push_back(shapePart(std::move(shape)));
                            out.back().zone = zone;
                        }
                    }
                    if (!hasCopper) {
                        continue;
                    }
                    // Vias not tented on this side.
                    if (const auto* via = kicad::getIf<board::ViaItem>(&item)) {
                        const board::ViaLayers span = via->layers.value_or(board::ViaLayers{"F.Cu", "B.Cu"});
                        const double diameter = via->diameter(copper).value_or(0.0);
                        if (!detail::tented(*via, _board.setup(), front) && (span.start == copper || span.end == copper) && diameter > 0.0) {
                            if (const double radius = diameter / 2.0 + boardMaskMargin(); radius > 0.0) {
                                out.push_back(shapePart(geo::Circle2d{via->position().position, radius}.brep()));
                            }
                        }
                        continue;
                    }
                    // Copper showing through the mask.
                    const auto exposes = [&](const auto& value) -> std::optional<double> {
                        if constexpr (requires {
                                          value.maskLayer;
                                          value.solderMaskMargin;
                                      }) {
                            if (value.maskLayer == std::optional<std::string>(mask)) {
                                return value.solderMaskMargin.value_or(boardMaskMargin());
                            }
                        }
                        return std::nullopt;
                    };
                    bool any = false;
                    kicad::visit([&](const auto& value) { any = any || exposes(value).has_value(); }, item);
                    if (footprint) {
                        for (const auto& child : footprint->footprint.items) {
                            kicad::visit([&](const auto& value) { any = any || exposes(value).has_value(); }, child);
                        }
                    }
                    if (!any) {
                        continue;
                    }
                    auto shown = _board.copperShapes(item, copper, _environment);
                    if (!shown) {
                        return std::unexpected(shown.error());
                    }
                    for (auto& part : *shown) {
                        std::optional<double> margin;
                        visitAt(item, part.child, [&](const auto& value) { margin = exposes(value); });
                        if (margin) {
                            const double grown = ruled(ConstraintType::SolderMaskExpansion, {i, part.child}, mask, *margin);
                            BRep2d shape = grown == 0.0 ? std::move(part.shape) : part.shape.expanded(grown);
                            if (!shape.loops.empty()) {
                                out.push_back(shapePart(std::move(shape)));
                            }
                        }
                    }
                }
                // The least web of mask: openings nearer than it are joined.
                const double web = _board.setup() ? _board.setup()->solderMaskMinWidth.value_or(0.0) : 0.0;
                if (web > 0.0 && !out.empty()) {
                    // Each opening grown as a polygon (a zone's fill with chamfered
                    // joins), the growths united and shrunk with chamfered joins,
                    // and the openings themselves added back.
                    const double reach = web / 2.0 - 1e-6;
                    const double tolerance = maxError();
                    std::vector<BRep2d> shapes;
                    std::vector<BRep2d> grown;
                    for (auto& part : out) {
                        if (reach > 0.0) {
                            grown.push_back(
                                (part.zone ? part.shape.expanded(reach, BRep2d::Join::square, tolerance) : part.shape.expanded(reach)).flattened(tolerance));
                        }
                        shapes.push_back(std::move(part.shape));
                    }
                    const BRep2d all = BRep2d::united(shapes);
                    BRep2d healed = reach > 0.0 ? BRep2d::united(grown).expanded(-reach, BRep2d::Join::square, tolerance).united(all) : all;
                    out.clear();
                    out.push_back(shapePart(std::move(healed), {}, {}, false));
                }
                _openings.emplace(mask, out);
                return out;
            }

            Result<std::vector<Part>> maskImage(const std::string& mask) { return maskOpenings(mask); }

            const Board& _board;
            const Environment& _environment;
            const board::GerberOptions& _options;
            std::vector<std::string> _stack;
            ClearanceResolver _resolver;
            std::map<std::string, std::vector<Part>> _openings;
        };

        /// Writes `parts` to `writer`, moved from board coordinates by `origin`
        /// and turned y upward.
        void writeParts(gerber::Writer& writer, const std::vector<Part>& parts, const Point2d& origin) {
            const auto point = [&](const Point2d& p) {
                return Point2d{p.x() - origin.x(), -(p.y() - origin.y())};
            };
            const auto edge = [&](const Edge& given) -> std::vector<Edge> {
                if (const auto* line = std::get_if<geo::Line2d>(&given)) {
                    return {geo::Line2d{point(line->start), point(line->end)}};
                }
                if (const auto* arc = std::get_if<geo::Arc2d>(&given)) {
                    return {
                        geo::Arc2d{point(arc->center), arc->radius, geo::Angled::radians(-arc->start.radians()), geo::Angled::radians(-arc->sweep.radians())}};
                }
                // Other curves: flattened finely, then moved.
                BRep2d one;
                one.loops.push_back(BRep2d::Loop{{given}});
                std::vector<Edge> out;
                for (const Edge& flat : one.flattened(1e-4).loops.front().edges) {
                    const auto& line = std::get<geo::Line2d>(flat);
                    out.emplace_back(geo::Line2d{point(line.start), point(line.end)});
                }
                return out;
            };
            const auto moved = [&](const BRep2d& shape) {
                BRep2d out;
                for (const auto& loop : shape.loops) {
                    BRep2d::Loop& into = out.loops.emplace_back();
                    for (const Edge& e : loop.edges) {
                        for (Edge& m : edge(e)) {
                            into.edges.push_back(std::move(m));
                        }
                    }
                }
                return out;
            };
            for (const Part& part : parts) {
                gerber::Attributes apertureAttributes;
                if (!part.function.empty()) {
                    apertureAttributes.push_back({".AperFunction", part.function});
                }
                writer.setObjectAttributes(part.objectAttributes);
                switch (part.kind) {
                    case Part::Kind::Flash: {
                        gerber::Aperture aperture = part.aperture;
                        aperture.attributes = apertureAttributes;
                        const int dcode = writer.aperture(aperture);
                        writer.flash(dcode, point(part.at));
                        break;
                    }
                    case Part::Kind::Region:
                        writer.region(moved(part.shape), apertureAttributes);
                        break;
                    case Part::Kind::Stroke: {
                        gerber::Aperture aperture = part.aperture;
                        aperture.attributes = apertureAttributes;
                        const int dcode = writer.aperture(aperture);
                        std::vector<Edge> path;
                        for (const Edge& e : part.path) {
                            for (Edge& m : edge(e)) {
                                path.push_back(std::move(m));
                            }
                        }
                        writer.stroke(dcode, path);
                        break;
                    }
                }
            }
            writer.setObjectAttributes({});
        }

        /// The file of `layers` together, the first the primary layer.
        Result<std::string> plotFile(const Board& board, const Environment& environment, const board::GerberOptions& options,
                                     const std::vector<std::string>& layers) {
            if (options.precision != 5 && options.precision != 6) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "Gerber precision must be 5 or 6"});
            }
            if (layers.empty()) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "no layers to plot"});
            }
            Plotter plotter(board, environment, options);
            const std::vector<std::string> stack = detail::copperStack(board);
            const std::string& primary = layers.front();
            gerber::Writer writer({.integerDigits = 4, .decimals = options.precision, .x2 = options.x2});
            const Generator& generator = Generator::currentLibKiCadRw;
            writer.fileAttribute({".GenerationSoftware", {generator.name, generator.name, generator.version.value_or("")}});
            writer.fileAttribute({".CreationDate", {isoTime(options.creationDate.value_or(std::chrono::system_clock::now()))}});
            writer.fileAttribute({".SameCoordinates", {"Original"}});
            writer.fileAttribute({".FileFunction", fileFunction(primary, stack)});
            writer.fileAttribute({".FilePolarity", {isMask(primary) ? "Negative" : "Positive"}});
            const Point2d origin = options.useAuxOrigin && board.setup() ? board.setup()->auxiliaryAxisOrigin.value_or(Point2d{}) : Point2d{};
            for (const std::string& layer : layers) {
                auto parts = plotter.image(layer);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                writeParts(writer, *parts, origin);
            }
            return writer.finish();
        }

        /// Where `layer` comes in the fixed order plots are written in: front
        /// copper, inner copper by number, back copper, the paired technical
        /// layers, the user and mechanical layers, then `User.N` by number.
        std::pair<int, long> plotRank(const std::string& layer) {
            static const std::vector<std::string> fixed{"F.Adhes",   "B.Adhes", "F.Paste",   "B.Paste",   "F.SilkS",   "B.SilkS",
                                                        "F.Mask",    "B.Mask",  "Dwgs.User", "Cmts.User", "Eco1.User", "Eco2.User",
                                                        "Edge.Cuts", "Margin",  "F.CrtYd",   "B.CrtYd",   "F.Fab",     "B.Fab"};
            const auto number = [](std::string_view digits) {
                return digits.empty() ? -1L : std::strtol(std::string(digits).c_str(), nullptr, 10);
            };
            if (layer == "F.Cu") {
                return {0, 0};
            }
            if (layer.starts_with("In") && layer.ends_with(".Cu")) {
                return {1, number(std::string_view(layer).substr(2, layer.size() - 5))};
            }
            if (layer == "B.Cu") {
                return {2, 0};
            }
            if (const auto found = std::ranges::find(fixed, layer); found != fixed.end()) {
                return {3, static_cast<long>(found - fixed.begin())};
            }
            if (layer.starts_with("User.")) {
                return {4, number(std::string_view(layer).substr(5))};
            }
            return {5, 0};
        }

        /// `selected` in the fixed plot order.
        std::vector<std::string> inPlotOrder(std::vector<std::string> selected) {
            std::ranges::stable_sort(selected, {}, plotRank);
            return selected;
        }

        /// The Gerber job file for the plots `files` (file name, base layer).
        std::string jobFile(const Board& board, const board::GerberOptions& options, const std::vector<std::pair<std::string, std::string>>& files) {
            const std::vector<std::string> stack = detail::copperStack(board);
            const Generator& generator = Generator::currentLibKiCadRw;
            nlohmann::ordered_json job;
            job["Header"]["GenerationSoftware"] = {{"Vendor", generator.name}, {"Application", generator.name}, {"Version", generator.version.value_or("")}};
            job["Header"]["CreationDate"] = isoTime(options.creationDate.value_or(std::chrono::system_clock::now()));
            job["GeneralSpecs"]["ProjectId"] = {
                {"Name", options.baseName},
                {"GUID", ""},
                {"Revision", board.titleBlock() && board.titleBlock()->revision ? *board.titleBlock()->revision : std::string()}};
            const BRep2d region = detail::boardRegion(board);
            if (!region.loops.empty()) {
                const geo::Box2d box = region.boundingBox();
                job["GeneralSpecs"]["Size"] = {{"X", box.end.x() - box.start.x()}, {"Y", box.end.y() - box.start.y()}};
            }
            job["GeneralSpecs"]["LayerNumber"] = stack.size();
            const board::Stackup stackup = detail::effectiveStackup(board, stack);
            double thickness = 0.0;
            for (const auto& layer : stackup.layers) {
                if (detail::stackupBody(layer)) {
                    thickness += detail::stackupThickness(layer).value_or(0.0);
                }
            }
            job["GeneralSpecs"]["BoardThickness"] = thickness;
            nlohmann::ordered_json attributes = nlohmann::ordered_json::array();
            for (const auto& [file, layer] : files) {
                std::string function;
                for (const auto& value : fileFunction(layer, stack)) {
                    function += (function.empty() ? "" : ",") + value;
                }
                attributes.push_back({{"Path", file}, {"FileFunction", function}, {"FilePolarity", isMask(layer) ? "Negative" : "Positive"}});
            }
            job["FilesAttributes"] = attributes;
            nlohmann::ordered_json materials = nlohmann::ordered_json::array();
            for (const auto& layer : stackup.layers) {
                nlohmann::ordered_json entry;
                const std::string type = layer.type.value_or("");
                if (layer.name.ends_with(".Cu")) {
                    entry["Type"] = "Copper";
                } else if (detail::stackupBody(layer)) {
                    entry["Type"] = "Dielectric";
                } else if (layer.name.ends_with(".Mask")) {
                    entry["Type"] = "SolderMask";
                } else if (layer.name.ends_with(".SilkS")) {
                    entry["Type"] = "Legend";
                } else if (layer.name.ends_with(".Paste")) {
                    entry["Type"] = "SolderPaste";
                } else {
                    continue;
                }
                if (const auto t = detail::stackupThickness(layer)) {
                    entry["Thickness"] = *t;
                }
                if (layer.properties.material) {
                    entry["Material"] = *layer.properties.material;
                }
                entry["Name"] = layer.name;
                materials.push_back(entry);
            }
            job["MaterialStackup"] = materials;
            return job.dump(2) + "\n";
        }

    }  // namespace

    Result<void> detail::prepareFabrication(const Board& self, const Environment& base, bool refill, const std::optional<std::string>& variant, Prepared& out) {
        out.environment = base;
        if (variant) {
            out.environment.variant = variant;
        }
        if (refill) {
            out.refilled.emplace(self);
            out.environment.board = &*out.refilled;
            if (auto filled = refillAllZones(*out.refilled, out.environment); !filled) {
                return std::unexpected(filled.error());
            }
        } else {
            out.environment.board = &self;
        }
        return {};
    }

    Result<geo::BRep2d> detail::plotImage(const Board& board, const Environment& environment, const std::string& layer) {
        const board::GerberOptions options;
        Plotter plotter(board, environment, options);
        auto parts = plotter.image(layer);
        if (!parts) {
            return std::unexpected(parts.error());
        }
        std::vector<BRep2d> shapes;
        for (auto& part : *parts) {
            if (part.kind != Part::Kind::Stroke) {
                shapes.push_back(std::move(part.shape));
                continue;
            }
            // A round aperture drawn along each edge.
            for (const Edge& edge : part.path) {
                if (auto stroke = BRep2d::stroke(edge, part.aperture.size.x()); !stroke.loops.empty()) {
                    shapes.push_back(std::move(stroke));
                }
            }
        }
        return BRep2d::united(shapes);
    }

    Result<std::string> Board::gerberData(const std::string& layer, const Environment& environment, const board::GerberOptions& options) const {
        detail::Prepared prepared;
        if (auto ready = detail::prepareFabrication(*this, environment, options.checkZones, options.variant, prepared); !ready) {
            return std::unexpected(ready.error());
        }
        const Board& board = prepared.refilled ? *prepared.refilled : *this;
        const auto selected = selectedLayers(board, {layer});
        if (selected.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is no layer of the board"});
        }
        std::vector<std::string> layers = selected;
        for (const std::string& common : selectedLayers(board, options.commonLayers)) {
            if (std::ranges::find(layers, common) == layers.end()) {
                layers.push_back(common);
            }
        }
        return plotFile(board, prepared.environment, options, layers);
    }

    Result<std::vector<std::filesystem::path>> Board::exportGerbers(const std::filesystem::path& directory, const Environment& environment,
                                                                    const board::GerberOptions& options) const {
        if (options.baseName.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Gerber export needs the board's base name"});
        }
        if (options.precision != 5 && options.precision != 6) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Gerber precision must be 5 or 6"});
        }
        detail::Prepared prepared;
        if (auto ready = detail::prepareFabrication(*this, environment, options.checkZones, options.variant, prepared); !ready) {
            return std::unexpected(ready.error());
        }
        const Board& board = prepared.refilled ? *prepared.refilled : *this;
        std::vector<std::string> all;
        for (const auto& definition : board.layers()) {
            all.push_back(definition.name);
        }
        const std::vector<std::string> base = inPlotOrder(options.layers.empty() ? all : selectedLayers(board, options.layers));
        const std::vector<std::string> common = selectedLayers(board, options.commonLayers);
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) {
            return std::unexpected(Error{ErrorCode::IoError, "cannot create " + directory.string() + ": " + error.message()});
        }
        std::vector<std::filesystem::path> written;
        std::vector<std::pair<std::string, std::string>> files;
        for (const std::string& layer : base) {
            std::vector<std::string> layers{layer};
            for (const std::string& extra : common) {
                if (extra != layer) {
                    layers.push_back(extra);
                }
            }
            auto data = plotFile(board, prepared.environment, options, layers);
            if (!data) {
                return std::unexpected(data.error());
            }
            const std::string suffix = fileSafe(shownName(board, layer));
            const std::string name = options.baseName + (suffix.empty() ? "" : "-" + suffix) + "." + extensionOf(layer, options.protelExtensions);
            const std::filesystem::path path = directory / name;
            if (auto wrote = detail::writeFileAtomically(path, *data); !wrote) {
                return std::unexpected(wrote.error());
            }
            written.push_back(path);
            files.emplace_back(name, layer);
        }
        if (options.createJobFile) {
            const std::filesystem::path path = directory / (options.baseName + "-job.gbrjob");
            if (auto wrote = detail::writeFileAtomically(path, jobFile(board, options, files)); !wrote) {
                return std::unexpected(wrote.error());
            }
            written.push_back(path);
        }
        return written;
    }

    Result<void> Board::exportGerber(const std::filesystem::path& path, const Environment& environment, const board::GerberOptions& options) const {
        detail::Prepared prepared;
        if (auto ready = detail::prepareFabrication(*this, environment, options.checkZones, options.variant, prepared); !ready) {
            return std::unexpected(ready.error());
        }
        const Board& board = prepared.refilled ? *prepared.refilled : *this;
        auto data = plotFile(board, prepared.environment, options, selectedLayers(board, options.layers));
        if (!data) {
            return std::unexpected(data.error());
        }
        if (path.has_parent_path()) {
            std::error_code error;
            std::filesystem::create_directories(path.parent_path(), error);
            if (error) {
                return std::unexpected(Error{ErrorCode::IoError, "cannot create " + path.parent_path().string() + ": " + error.message()});
            }
        }
        return detail::writeFileAtomically(path, *data);
    }

}  // namespace kicad
