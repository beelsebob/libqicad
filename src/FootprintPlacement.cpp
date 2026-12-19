/// @file
/// Where the footprints a board update adds go: grouped round the ICs and
/// connectors they are nearest in the schematic, each group laid out from its
/// head, and the groups arranged as their heads are on the schematic.  These
/// are our own conventions (see Detail/FootprintPlacement.hpp).
#include "Detail/FootprintPlacement.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Netlist.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "Detail/SchematicGraph.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    namespace {

        using geo::Box2d;

        constexpr double unreachable = std::numeric_limits<double>::infinity();

        /// What crossing each kind of thing costs a route.
        constexpr double wireCost = 1.0;
        constexpr double componentCost = 2.0;
        constexpr double localLabelCost = 2.0;
        constexpr double hierarchicalLabelCost = 5.0;
        constexpr double globalLabelCost = 10.0;
        constexpr double costPerMillimetre = 0.01;
        /// Routes dearer than this are not followed.
        constexpr double longestRoute = 200.0;

        /// The space kept round a part with no courtyard (one with a courtyard
        /// may touch another's), the padding round each group, and the gap
        /// between groups in rows.
        constexpr double partGap = 0.25;
        constexpr double groupPadding = 0.5;
        constexpr double groupGap = 1.0;
        /// Boxes overlapping by less than this touch.
        constexpr double touching = 1e-9;

        std::string lowered(std::string text) {
            std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        /// The letters `reference` starts with, upper case.
        std::string prefixOf(const std::string& reference) {
            std::string letters;
            for (const char c : reference) {
                if (std::isalpha(static_cast<unsigned char>(c)) == 0) {
                    break;
                }
                letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            return letters;
        }

        /// The last part of a net's name (after its sheet path), lower case,
        /// split into words at anything but letters, digits, `+` and `-`.
        std::vector<std::string> netWords(const std::string& net) {
            const std::size_t slash = net.rfind('/');
            const std::string name = lowered(slash == std::string::npos ? net : net.substr(slash + 1));
            std::vector<std::string> out(1);
            for (const char c : name) {
                if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '+' || c == '-') {
                    out.back() += c;
                } else if (!out.back().empty()) {
                    out.emplace_back();
                }
            }
            if (out.back().empty()) {
                out.pop_back();
            }
            return out;
        }

        /// Whether a net's name says it is a supply: GND, VCC, +3V3, VBUS and the like.
        bool powerNamed(const std::string& net) {
            static const std::vector<std::string> starts = {"gnd", "agnd", "dgnd", "pgnd", "vcc", "vdd", "vss", "vee", "vbat", "vbus", "vin", "vsys", "vref", "avcc", "avdd", "dvdd"};
            for (const auto& word : netWords(net)) {
                if (word.starts_with('+') || (word.starts_with('-') && word.size() > 1 && std::isdigit(static_cast<unsigned char>(word[1])) != 0)) {
                    return true;
                }
                // 3V3, 5V, 12V0.
                if (std::isdigit(static_cast<unsigned char>(word.front())) != 0 && word.find('v') != std::string::npos &&
                    std::ranges::all_of(word, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0 || c == 'v'; })) {
                    return true;
                }
                if (std::ranges::any_of(starts, [&](const std::string& start) { return word.starts_with(start); })) {
                    return true;
                }
            }
            return false;
        }

        /// Whether a net's name says it is a ground: GND, AGND, VSS, 0V and
        /// the like.
        bool groundNamed(const std::string& net) {
            static const std::vector<std::string> starts = {"gnd", "agnd", "dgnd", "pgnd", "sgnd", "cgnd", "vss", "avss", "dvss", "ground", "earth"};
            for (const auto& word : netWords(net)) {
                if (word == "0v" || std::ranges::any_of(starts, [&](const std::string& start) { return word.starts_with(start); })) {
                    return true;
                }
            }
            return false;
        }

        /// Whether the component `reference`, with `pins` pads or pins, is an
        /// IC or a connector.
        bool headsGroup(const std::string& reference, std::size_t pins) {
            const std::string letters = prefixOf(reference);
            static const std::set<std::string> prefixes = {"U", "IC", "J", "P", "CON"};
            // Passives, however many pins: resistor networks and arrays,
            // capacitors and capacitor networks (CN, as the reference
            // designator standard has it, though some take it for a
            // connector), inductors, diodes and LED arrays, test points,
            // transistor arrays.
            static const std::set<std::string> passives = {"R", "RN", "RP", "RA", "RM", "C", "CN", "CP", "L", "FB", "D", "DS", "LED", "TP", "Q"};
            constexpr std::size_t manyPins = 8;
            return prefixes.contains(letters) || (pins >= manyPins && !passives.contains(letters));
        }

        /// Whether reference `a` comes before `b`: by their letters, then
        /// their numbers as numbers.
        bool referenceBefore(const std::string& a, const std::string& b) {
            const auto split = [](const std::string& reference) {
                std::size_t digits = reference.size();
                while (digits > 0 && std::isdigit(static_cast<unsigned char>(reference[digits - 1])) != 0) {
                    --digits;
                }
                const std::string number = reference.substr(digits);
                return std::make_tuple(reference.substr(0, digits), number.size(), number);
            };
            return split(a) < split(b);
        }

        Box2d moved(const Box2d& box, const Point2d& by) {
            return Box2d{Point2d(box.min().x() + by.x(), box.min().y() + by.y()), Point2d(box.max().x() + by.x(), box.max().y() + by.y())};
        }

        Box2d grown(const Box2d& box, double by) {
            return Box2d{Point2d(box.min().x() - by, box.min().y() - by), Point2d(box.max().x() + by, box.max().y() + by)};
        }

        Box2d joined(const Box2d& a, const Box2d& b) {
            return Box2d{Point2d(std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())),
                         Point2d(std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y()))};
        }

        bool overlapping(const Box2d& a, const Box2d& b) {
            return a.min().x() < b.max().x() - touching && b.min().x() < a.max().x() - touching && a.min().y() < b.max().y() - touching &&
                   b.min().y() < a.max().y() - touching;
        }

        Point2d centreOf(const Box2d& box) {
            return Point2d((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
        }

        double distance(const Point2d& a, const Point2d& b) {
            return std::hypot(a.x() - b.x(), a.y() - b.y());
        }

        // --- routes -------------------------------------------------------------

        /// What routes are found through: nodes, the cost of entering each,
        /// and the links between them.  Components are nodes; leaving one that
        /// a route only passes through costs componentCost, and none passes
        /// through an IC or connector.
        struct RouteGraph {
            std::vector<double> entry;
            std::vector<std::vector<std::size_t>> links;
            /// The component (index into the component list) each node is, if any.
            std::vector<std::optional<std::size_t>> componentAt;

            std::size_t add(double cost, std::optional<std::size_t> component = std::nullopt) {
                entry.push_back(cost);
                links.emplace_back();
                componentAt.push_back(component);
                return entry.size() - 1;
            }

            void link(std::size_t a, std::size_t b) {
                links[a].push_back(b);
                links[b].push_back(a);
            }
        };

        /// A component of the netlist, as routes see it.
        struct Component {
            std::string reference;
            bool head = false;
            std::size_t node = 0;
            /// Where it is on the schematic, flattened; none through the netlist alone.
            std::optional<Point2d> centre;
            /// The page it is on (that most of its units are on), and where on
            /// it; none through the netlist alone.
            std::optional<std::size_t> page;
            std::optional<Point2d> onPage;
        };

        /// The cost of the cheapest route from component `from` to each
        /// component, unreachable where there is none.
        std::vector<double> routesFrom(const RouteGraph& graph, const std::vector<Component>& components, std::size_t from) {
            std::vector<double> best(graph.entry.size(), unreachable);
            using Entry = std::pair<double, std::size_t>;
            std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
            const std::size_t start = components[from].node;
            best[start] = 0.0;
            queue.emplace(0.0, start);
            while (!queue.empty()) {
                const auto [cost, node] = queue.top();
                queue.pop();
                if (cost > best[node] || cost > longestRoute) {
                    continue;
                }
                double leaving = 0.0;
                if (const auto component = graph.componentAt[node]; component && node != start) {
                    if (components[*component].head) {
                        continue;
                    }
                    leaving = componentCost;
                }
                for (const std::size_t next : graph.links[node]) {
                    const double through = cost + leaving + graph.entry[next];
                    if (through < best[next]) {
                        best[next] = through;
                        queue.emplace(through, next);
                    }
                }
            }
            std::vector<double> out;
            for (const auto& component : components) {
                out.push_back(best[component.node]);
            }
            return out;
        }

        /// The components of `netlist`, each a node of `graph`, by key.
        std::vector<Component> componentsOf(const netlist::Netlist& netlist, const std::vector<PlacementPart>& parts, RouteGraph& graph,
                                            std::map<std::string, std::size_t>& byKey) {
            std::map<std::string, std::set<std::string>> pins;
            for (const auto& net : netlist.nets) {
                for (const auto& node : net.nodes) {
                    pins[lowered(node.reference)].insert(node.pin);
                }
            }
            std::map<std::string, std::size_t> pads;
            for (const auto& part : parts) {
                pads[lowered(part.reference)] = part.padCount;
            }
            std::vector<Component> out;
            for (const auto& component : netlist.components) {
                const std::string key = lowered(component.reference);
                if (byKey.contains(key)) {
                    continue;
                }
                Component each;
                each.reference = component.reference;
                each.head = headsGroup(component.reference, std::max(pins[key].size(), pads[key]));
                each.node = graph.add(0.0, out.size());
                byKey.emplace(key, out.size());
                out.push_back(std::move(each));
            }
            return out;
        }

        /// Links the components through the netlist's nets, each costing a
        /// wire, or a global label for one named as a supply.
        void linkNetlist(const netlist::Netlist& netlist, const std::map<std::string, std::size_t>& byKey, const std::vector<Component>& components,
                         RouteGraph& graph) {
            for (const auto& net : netlist.nets) {
                const std::size_t node = graph.add(powerNamed(net.name) ? globalLabelCost : wireCost);
                for (const auto& each : net.nodes) {
                    if (const auto found = byKey.find(lowered(each.reference)); found != byKey.end()) {
                        graph.link(node, components[found->second].node);
                    }
                }
            }
        }

        /// Maps each page's coordinates into one space: the pages one above
        /// another, in page order, each by what it connects, left edges level,
        /// `pageGap` apart.
        class Flattening {
        public:
            explicit Flattening(const NetlistDesign& design) {
                constexpr double pageGap = 10.0;
                double top = 0.0;
                for (std::size_t page = 0; page < design.graph.pages.size(); ++page) {
                    std::optional<Box2d> content;
                    for (const auto& port : design.graph.pages[page].ports) {
                        const Box2d point{port.where, port.where};
                        content = content ? joined(*content, point) : point;
                    }
                    if (!content) {
                        _offsets.emplace_back(0.0, top);
                        continue;
                    }
                    _offsets.emplace_back(-content->min().x(), top - content->min().y());
                    top += content->size().y() + pageGap;
                }
            }

            [[nodiscard]] Point2d operator()(std::size_t page, const Point2d& p) const {
                return Point2d(p.x() + _offsets[page].x(), p.y() + _offsets[page].y());
            }

        private:
            std::vector<Point2d> _offsets;
        };

        /// Whether the unit `placed` shows is an auxiliary or power one: its
        /// library name says so (aux, power, pwr, supply and the like), or
        /// every pin it has is a power pin.
        bool auxiliary(const NetlistPlacement& placed) {
            if (placed.resolved == nullptr) {
                return false;
            }
            if (const Symbol* definition = placed.resolved->definition) {
                for (const auto& item : definition->items()) {
                    const auto* body = std::get_if<schematic::SymbolBody>(&item);
                    if (body == nullptr || !body->unitName) {
                        continue;
                    }
                    const auto unitAndStyle = schematic::bodyUnitAndStyle(*definition, *body);
                    if (!unitAndStyle || unitAndStyle->first != placed.unit) {
                        continue;
                    }
                    const std::string name = lowered(*body->unitName);
                    static const std::vector<std::string> words = {"aux", "power", "pwr", "supply", "supplies", "vcc", "vdd", "gnd", "decoupling"};
                    if (std::ranges::any_of(words, [&](const std::string& word) { return name.find(word) != std::string::npos; })) {
                        return true;
                    }
                }
            }
            const auto& pins = placed.resolved->pins;
            return !pins.empty() && std::ranges::all_of(pins, [](const ResolvedPin& pin) {
                return pin.type == schematic::PinElectricalType::PowerIn || pin.type == schematic::PinElectricalType::PowerOut;
            });
        }

        /// Links the components through the schematic's wires and labels, and
        /// finds where each is on it.
        void linkSchematic(const NetlistDesign& design, const std::map<std::string, std::size_t>& byKey, std::vector<Component>& components,
                                            RouteGraph& graph) {
            const SchematicGraph& schematic = design.graph;
            Flattening flat(design);
            // Where each placed unit's pins are, by placement.
            std::map<std::size_t, Box2d> pinsOf;
            // A hub for each net a label joins, by how far it reaches: local
            // labels on a page, hierarchical labels and sheet pins, and global
            // labels and power symbols.  A label joins its own reach and those
            // beyond, so two labels join at the cost of the farther reaching.
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> localHubs;
            std::map<std::size_t, std::size_t> hierarchicalHubs;
            std::map<std::size_t, std::size_t> globalHubs;
            const auto hub = [&](auto& hubs, const auto& key, double cost) {
                const auto [found, added] = hubs.try_emplace(key, 0);
                if (added) {
                    found->second = graph.add(cost);
                }
                return found->second;
            };
            const auto joinLabel = [&](std::size_t node, std::size_t page, std::size_t net, int reach) {
                if (reach <= 0) {
                    graph.link(node, hub(localHubs, std::make_pair(net, page), localLabelCost));
                }
                if (reach <= 1) {
                    graph.link(node, hub(hierarchicalHubs, net, hierarchicalLabelCost));
                }
                graph.link(node, hub(globalHubs, net, globalLabelCost));
            };

            for (std::size_t page = 0; page < schematic.pages.size(); ++page) {
                const GraphPage& drawn = schematic.pages[page];
                const auto& items = design.documentOf(page).items();
                std::vector<std::optional<std::size_t>> nodes(drawn.nodes.size());
                for (std::size_t at = 0; at < drawn.nodes.size(); ++at) {
                    const GraphNode& node = drawn.nodes[at];
                    if (node.kind == NodeKind::Bus || node.kind == NodeKind::Entry) {
                        continue;
                    }
                    const std::size_t made = graph.add(node.kind == NodeKind::Wire ? wireCost : 0.0);
                    nodes[at] = made;
                    const std::size_t net = schematic.netOfIsland[schematic.islandOf(page, at)];
                    if (node.kind == NodeKind::Pin) {
                        const auto placement = design.placementAt.find({page, node.item});
                        if (placement == design.placementAt.end()) {
                            continue;
                        }
                        const NetlistPlacement& placed = design.placements[placement->second];
                        if (placed.isVirtual) {
                            joinLabel(made, page, net, 2);
                        } else if (const auto found = byKey.find(placed.key); found != byKey.end()) {
                            graph.link(made, components[found->second].node);
                        }
                    } else if (node.kind == NodeKind::SheetPin) {
                        joinLabel(made, page, net, 1);
                    } else if (node.kind == NodeKind::Label) {
                        if (const auto* label = qicad::getIf<schematic::TextItem>(&items[node.item])) {
                            if (label->kind == schematic::TextKind::Label) {
                                joinLabel(made, page, net, 0);
                            } else if (label->kind == schematic::TextKind::HierarchicalLabel) {
                                joinLabel(made, page, net, 1);
                            } else if (label->kind == schematic::TextKind::GlobalLabel) {
                                joinLabel(made, page, net, 2);
                            }
                        }
                    }
                }
                // What touches: ports at one point, and ports on a wire.
                std::map<ConnectionPoint, std::size_t> points;
                for (const auto& port : drawn.ports) {
                    if (!nodes[port.node]) {
                        continue;
                    }
                    const auto [found, added] = points.try_emplace(port.at, 0);
                    if (added) {
                        found->second = graph.add(0.0);
                    }
                    graph.link(*nodes[port.node], found->second);
                    // Where each component's pins are.
                    const GraphNode& node = drawn.nodes[port.node];
                    if (node.kind == NodeKind::Pin) {
                        if (const auto placement = design.placementAt.find({page, node.item}); placement != design.placementAt.end()) {
                            const Box2d point{port.where, port.where};
                            const auto [box, fresh] = pinsOf.try_emplace(placement->second, point);
                            if (!fresh) {
                                box->second = joined(box->second, point);
                            }
                        }
                    }
                }
                for (const auto& segment : drawn.segments) {
                    if (segment.bus || !nodes[segment.node]) {
                        continue;
                    }
                    const std::int64_t left = std::min(segment.a.x, segment.b.x);
                    const std::int64_t right = std::max(segment.a.x, segment.b.x);
                    const std::int64_t top = std::min(segment.a.y, segment.b.y);
                    const std::int64_t bottom = std::max(segment.a.y, segment.b.y);
                    for (auto at = points.lower_bound(ConnectionPoint{left - 2, std::numeric_limits<std::int64_t>::min()});
                         at != points.end() && at->first.x <= right + 2; ++at) {
                        if (at->first.y >= top - 2 && at->first.y <= bottom + 2 && onSegment(at->first, segment.a, segment.b)) {
                            graph.link(*nodes[segment.node], at->second);
                        }
                    }
                }
            }
            // Each component where its units are on average, leaving out
            // auxiliary and power units when it has others: across the pages,
            // and on the page most of them are on (the first of those tied).
            struct Unit {
                std::size_t page = 0;
                Point2d centre;
                bool aside = false;
            };
            std::map<std::size_t, std::vector<Unit>> units;
            for (const auto& [placement, box] : pinsOf) {
                const NetlistPlacement& placed = design.placements[placement];
                if (const auto component = byKey.find(placed.key); component != byKey.end()) {
                    units[component->second].push_back({placed.page, centreOf(box), placed.units > 1 && auxiliary(placed)});
                }
            }
            const auto average = [](const std::vector<Point2d>& points) {
                double x = 0.0;
                double y = 0.0;
                for (const Point2d& point : points) {
                    x += point.x();
                    y += point.y();
                }
                return Point2d(x / static_cast<double>(points.size()), y / static_cast<double>(points.size()));
            };
            for (const auto& [component, all] : units) {
                const bool others = std::ranges::any_of(all, [](const Unit& unit) { return !unit.aside; });
                std::vector<Point2d> flattened;
                std::map<std::size_t, std::vector<Point2d>> byPage;
                for (const Unit& unit : all) {
                    if (!unit.aside || !others) {
                        flattened.push_back(flat(unit.page, unit.centre));
                        byPage[unit.page].push_back(unit.centre);
                    }
                }
                components[component].centre = average(flattened);
                const auto most = std::ranges::max_element(byPage, [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
                components[component].page = most->first;
                components[component].onPage = average(most->second);
            }
        }

        // --- groups -----------------------------------------------------------

        /// Where a part of `extent` goes to come nearest any of `targets` (the
        /// positions that put one of its pads on a pad it joins), overlapping
        /// none of `placed`.  The nearest room to a target is the target
        /// itself, or touches placed boxes: it is found among the places
        /// where the part's sides meet theirs (or the target's line), nearest
        /// first.
        Point2d nearestRoom(const Box2d& extent, const std::vector<Point2d>& targets, const std::vector<Box2d>& placed) {
            const auto fits = [&](const Point2d& at) {
                const Box2d box = moved(extent, at);
                return std::ranges::none_of(placed, [&](const Box2d& other) { return overlapping(box, other); });
            };
            std::vector<double> xs;
            std::vector<double> ys;
            for (const Box2d& other : placed) {
                xs.push_back(other.max().x() - extent.min().x());
                xs.push_back(other.min().x() - extent.max().x());
                ys.push_back(other.max().y() - extent.min().y());
                ys.push_back(other.min().y() - extent.max().y());
            }
            std::optional<Point2d> best;
            double bestDistance = unreachable;
            std::vector<std::pair<double, Point2d>> candidates;
            for (const Point2d& target : targets) {
                candidates.clear();
                const auto consider = [&](double x, double y) {
                    const Point2d at(x, y);
                    const double away = distance(at, target);
                    if (away < bestDistance) {
                        candidates.emplace_back(away, at);
                    }
                };
                consider(target.x(), target.y());
                for (const double x : xs) {
                    consider(x, target.y());
                    for (const double y : ys) {
                        consider(x, y);
                    }
                }
                for (const double y : ys) {
                    consider(target.x(), y);
                }
                std::ranges::sort(candidates, {}, &std::pair<double, Point2d>::first);
                for (const auto& [away, at] : candidates) {
                    if (fits(at)) {
                        best = at;
                        bestDistance = away;
                        break;
                    }
                }
            }
            return best.value_or(targets.front());
        }

        /// `part` turned by `degrees` about its position: its extent (the box
        /// round its turned corners) and its pads.
        PlacementPart turnedPart(const PlacementPart& part, double degrees) {
            if (degrees == 0.0) {
                return part;
            }
            const Matrix3x3d by = geo::RigidTransform(Point2d(0.0, 0.0), Angled::degrees(degrees)).matrix();
            PlacementPart out = part;
            if (part.padBox) {
                const Point2d a = transformPoint(by, part.padBox->min());
                const Point2d b = transformPoint(by, part.padBox->max());
                out.padBox = Box2d{Point2d(std::min(a.x(), b.x()), std::min(a.y(), b.y())), Point2d(std::max(a.x(), b.x()), std::max(a.y(), b.y()))};
            }
            std::optional<Box2d> box;
            for (const Point2d& corner : {part.extent.min(), part.extent.max(), Point2d(part.extent.min().x(), part.extent.max().y()),
                                          Point2d(part.extent.max().x(), part.extent.min().y())}) {
                const Point2d turned = transformPoint(by, corner);
                box = box ? joined(*box, Box2d{turned, turned}) : Box2d{turned, turned};
            }
            out.extent = *box;
            for (auto& [net, pad] : out.pads) {
                pad = transformPoint(by, pad);
            }
            return out;
        }

        /// Where a two-pad part of `extent`, its pads at `padA` and `padB`,
        /// goes to bring both nearest the placed pads they join, `pinsA` and
        /// `pinsB`, overlapping none of `placed`: the least sum of the
        /// distances from each pad to the nearest of its pins.  Found, as
        /// nearestRoom() finds its room, among the places where the part's
        /// sides meet placed boxes or the lines through its targets (each
        /// pad on a pin, or the middle of its pads on the middle of a pin of
        /// each).  The place and that sum.
        std::pair<Point2d, double> nearestBothRoom(const Box2d& extent, const Point2d& padA, const Point2d& padB, const std::vector<Point2d>& pinsA,
                                                   const std::vector<Point2d>& pinsB, const std::vector<Box2d>& placed) {
            const auto cost = [&](const Point2d& at) {
                double a = unreachable;
                double b = unreachable;
                for (const Point2d& pin : pinsA) {
                    a = std::min(a, distance(Point2d(at.x() + padA.x(), at.y() + padA.y()), pin));
                }
                for (const Point2d& pin : pinsB) {
                    b = std::min(b, distance(Point2d(at.x() + padB.x(), at.y() + padB.y()), pin));
                }
                return a + b;
            };
            const auto fits = [&](const Point2d& at) {
                const Box2d box = moved(extent, at);
                return std::ranges::none_of(placed, [&](const Box2d& other) { return overlapping(box, other); });
            };
            std::vector<Point2d> targets;
            for (const Point2d& a : pinsA) {
                targets.emplace_back(a.x() - padA.x(), a.y() - padA.y());
                for (const Point2d& b : pinsB) {
                    targets.emplace_back((a.x() + b.x() - padA.x() - padB.x()) / 2.0, (a.y() + b.y() - padA.y() - padB.y()) / 2.0);
                }
            }
            for (const Point2d& b : pinsB) {
                targets.emplace_back(b.x() - padB.x(), b.y() - padB.y());
            }
            std::vector<double> xs;
            std::vector<double> ys;
            for (const Box2d& other : placed) {
                xs.push_back(other.max().x() - extent.min().x());
                xs.push_back(other.min().x() - extent.max().x());
                ys.push_back(other.max().y() - extent.min().y());
                ys.push_back(other.min().y() - extent.max().y());
            }
            std::vector<std::pair<double, Point2d>> candidates;
            const auto consider = [&](double x, double y) {
                const Point2d at(x, y);
                candidates.emplace_back(cost(at), at);
            };
            for (const double x : xs) {
                for (const double y : ys) {
                    consider(x, y);
                }
            }
            for (const Point2d& target : targets) {
                consider(target.x(), target.y());
                for (const double x : xs) {
                    consider(x, target.y());
                }
                for (const double y : ys) {
                    consider(target.x(), y);
                }
            }
            std::ranges::stable_sort(candidates, {}, &std::pair<double, Point2d>::first);
            for (const auto& [sum, at] : candidates) {
                if (fits(at)) {
                    return {at, sum};
                }
            }
            return {targets.front(), cost(targets.front())};
        }

        /// The turn, of 0°, 90°, 180° and 270°, that points `along`, a
        /// direction in a part's own frame (its +x axis when it is none), as
        /// nearly as can be along the cardinal direction `away` is most in
        /// (across when it is as much in both); the least turn of those as
        /// near.
        double turnToward(const Point2d& away, Point2d along) {
            if (std::hypot(along.x(), along.y()) < 1e-9) {
                along = Point2d(1.0, 0.0);
            }
            const bool across = std::abs(away.x()) >= std::abs(away.y()) - 1e-9;
            const Point2d want = across ? Point2d(away.x() < 0.0 ? -1.0 : 1.0, 0.0) : Point2d(0.0, away.y() < 0.0 ? -1.0 : 1.0);
            double best = 0.0;
            double bestDot = -unreachable;
            for (const double degrees : {0.0, 90.0, 180.0, 270.0}) {
                const Point2d turned = transformPoint(geo::RigidTransform(Point2d(0.0, 0.0), Angled::degrees(degrees)).matrix(), along);
                const double dot = turned.x() * want.x() + turned.y() * want.y();
                if (dot > bestDot + 1e-9) {
                    best = degrees;
                    bestDot = dot;
                }
            }
            return best;
        }

        /// Lays out the group `members` (parts, its head first, else none),
        /// round the origin: their positions in `positions` and turns in
        /// `turns`, and the box round them.
        Box2d laidOutGroup(const std::vector<std::size_t>& members, const std::vector<PlacementPart>& parts,
                           const std::vector<double>& routeCost, std::vector<Point2d>& positions, std::vector<double>& turns) {
            std::vector<Box2d> placed;
            // The part each of `placed` is.
            std::vector<std::size_t> placedPart;
            std::map<std::string, std::vector<Point2d>> padsOn;
            // The parts whose pads are in `padsOn`, in order.
            std::vector<std::size_t> settled;
            // For a part placed beside a pin of the head: that pin, its own pad
            // on it (as turned), and the axis along the head's side (0 for x,
            // 1 for y).
            struct BesidePin {
                Point2d pin;
                Point2d pad;
                int axis = 0;
            };
            std::map<std::size_t, BesidePin> besidePin;
            // Each part as it is turned (unturned until it is placed).
            std::map<std::size_t, PlacementPart> turned;
            const auto partAt = [&](std::size_t part) -> const PlacementPart& {
                const auto found = turned.find(part);
                return found != turned.end() ? found->second : parts[part];
            };
            // What each takes up, with the gap kept round one with no courtyard.
            const auto roomOf = [](const PlacementPart& part) { return part.courtyard ? part.extent : grown(part.extent, partGap / 2.0); };
            const auto place = [&](std::size_t part, const Point2d& at) {
                positions[part] = at;
                placed.push_back(moved(roomOf(partAt(part)), at));
                placedPart.push_back(part);
            };
            const auto addPads = [&](std::size_t part) {
                for (const auto& [net, pad] : partAt(part).pads) {
                    padsOn[net].push_back(Point2d(positions[part].x() + pad.x(), positions[part].y() + pad.y()));
                }
            };
            const auto settle = [&](std::size_t part) {
                settled.push_back(part);
                addPads(part);
            };
            // Moves the placed part `part` to `at`, its pads with it.
            const auto shift = [&](std::size_t part, const Point2d& at) {
                positions[part] = at;
                for (std::size_t n = 0; n < placed.size(); ++n) {
                    if (placedPart[n] == part) {
                        placed[n] = moved(roomOf(partAt(part)), at);
                    }
                }
                if (std::ranges::find(settled, part) != settled.end()) {
                    padsOn.clear();
                    for (const std::size_t each : settled) {
                        addPads(each);
                    }
                }
            };
            const Point2d headCentre = centreOf(parts[members.front()].extent);
            place(members.front(), Point2d(-headCentre.x(), -headCentre.y()));
            // Which side of the head a point is on: its offset from the middle
            // of the head's pads as a share of their half width and half
            // height (of its extent where its pads span none).
            const Box2d outline = moved(parts[members.front()].padBox.value_or(parts[members.front()].extent), Point2d(-headCentre.x(), -headCentre.y()));
            const Point2d outlineCentre = centreOf(outline);
            const Box2d whole = moved(parts[members.front()].extent, Point2d(-headCentre.x(), -headCentre.y()));
            const Point2d half(outline.size().x() > touching ? outline.size().x() / 2.0 : whole.size().x() / 2.0,
                               outline.size().y() > touching ? outline.size().y() / 2.0 : whole.size().y() / 2.0);
            const auto sideOf = [&](const Point2d& at) {
                return Point2d((at.x() - outlineCentre.x()) / std::max(half.x(), touching), (at.y() - outlineCentre.y()) / std::max(half.y(), touching));
            };
            settle(members.front());
            std::vector<std::size_t> remaining(members.begin() + 1, members.end());
            std::vector<Point2d> headPins;
            for (const auto& [net, pins] : padsOn) {
                headPins.insert(headPins.end(), pins.begin(), pins.end());
            }
            const auto onHead = [&](const Point2d& at) { return std::ranges::any_of(headPins, [&](const Point2d& pin) { return distance(pin, at) < 1e-9; }); };
            const auto along = [](const Point2d& at, int axis) { return axis == 0 ? at.x() : at.y(); };
            const auto stepped = [](const Point2d& at, int axis, double by) { return axis == 0 ? Point2d(at.x() + by, at.y()) : Point2d(at.x(), at.y() + by); };
            const auto fitsAmong = [&](const Box2d& box, std::size_t except) {
                for (std::size_t n = 0; n < placed.size(); ++n) {
                    if (n != except && overlapping(box, placed[n])) {
                        return false;
                    }
                }
                return true;
            };
            // How far `box` can move along `axis`, toward lower values when
            // `direction` is -1 and higher when 1, before it meets a placed
            // box other than placed[except] (one it overlaps already aside).
            const auto freeTravel = [&](const Box2d& box, int axis, int direction, std::size_t except) {
                const int across = 1 - axis;
                double out = unreachable;
                for (std::size_t n = 0; n < placed.size(); ++n) {
                    const Box2d& other = placed[n];
                    if (n == except || overlapping(box, other) || along(other.min(), across) >= along(box.max(), across) - touching ||
                        along(box.min(), across) >= along(other.max(), across) - touching) {
                        continue;
                    }
                    if (direction < 0 && along(other.max(), axis) <= along(box.min(), axis) + touching) {
                        out = std::min(out, along(box.min(), axis) - along(other.max(), axis));
                    } else if (direction > 0 && along(other.min(), axis) >= along(box.max(), axis) - touching) {
                        out = std::min(out, along(other.min(), axis) - along(box.max(), axis));
                    }
                }
                return std::max(out, 0.0);
            };
            // Where a part, turned as `part`, goes to put its pads on the
            // placed pads `joins` (its pad's index, the placed pad).  The
            // nearest room to one of them, unless the nearest room beside a
            // pin of the head is taken by a part placed there before: then
            // beside that part, on the side of it the pin is on, sliding that
            // part the other way, as far as it is free to, to make room or
            // to leave the two as far from their pins as each other.
            struct Spot {
                Point2d at;
                double away = 0.0;
                std::optional<std::pair<std::size_t, Point2d>> slide;
                std::optional<BesidePin> pin;
            };
            const auto spotFor = [&](const PlacementPart& part, const std::vector<std::pair<std::size_t, Point2d>>& joins) {
                const Box2d room = roomOf(part);
                std::vector<Point2d> targets;
                std::vector<std::pair<Point2d, BesidePin>> headTargets;
                for (const auto& [n, other] : joins) {
                    const Point2d& pad = part.pads[n].second;
                    targets.emplace_back(other.x() - pad.x(), other.y() - pad.y());
                    if (onHead(other)) {
                        const Point2d side = sideOf(other);
                        headTargets.emplace_back(targets.back(), BesidePin{other, pad, std::abs(side.x()) >= std::abs(side.y()) - 1e-9 ? 1 : 0});
                    }
                }
                const auto awayOf = [&](const Point2d& at) {
                    double out = unreachable;
                    for (const Point2d& target : targets) {
                        out = std::min(out, distance(at, target));
                    }
                    return out;
                };
                const auto nearestHead = [&](const Point2d& at) -> const std::pair<Point2d, BesidePin>* {
                    const std::pair<Point2d, BesidePin>* out = nullptr;
                    for (const auto& each : headTargets) {
                        if (out == nullptr || distance(at, each.first) < distance(at, out->first) - 1e-9) {
                            out = &each;
                        }
                    }
                    return out;
                };
                Spot plain{nearestRoom(room, targets, placed), 0.0, std::nullopt, std::nullopt};
                plain.away = awayOf(plain.at);
                if (const auto* head = nearestHead(plain.at); head != nullptr && distance(plain.at, head->first) <= plain.away + 1e-9) {
                    plain.pin = head->second;
                }
                if (headTargets.empty()) {
                    return plain;
                }
                std::vector<Point2d> headOnly;
                for (const auto& each : headTargets) {
                    headOnly.push_back(each.first);
                }
                const Point2d ideal = nearestRoom(room, headOnly, {placed.front()});
                if (fitsAmong(moved(room, ideal), placed.size())) {
                    return plain;
                }
                const BesidePin pin = nearestHead(ideal)->second;
                const int axis = pin.axis;
                // The part in the way: of those the ideal room overlaps, the
                // one whose middle is nearest it along the side.
                std::size_t blocker = 0;
                for (std::size_t n = 1; n < placed.size(); ++n) {
                    if (overlapping(moved(room, ideal), placed[n]) &&
                        (blocker == 0 || std::abs(along(centreOf(placed[n]), axis) - along(centreOf(moved(room, ideal)), axis)) <
                                             std::abs(along(centreOf(placed[blocker]), axis) - along(centreOf(moved(room, ideal)), axis)))) {
                        blocker = n;
                    }
                }
                if (blocker == 0) {
                    return plain;
                }
                const int direction = along(pin.pin, axis) >= along(centreOf(placed[blocker]), axis) ? 1 : -1;
                // Beside placed[blocker], on the pin's side of it, at the
                // ideal room's distance out from the head.
                const auto besideOf = [&](std::size_t n) {
                    const double to = direction > 0 ? along(placed[n].max(), axis) - along(room.min(), axis) : along(placed[n].min(), axis) - along(room.max(), axis);
                    return stepped(ideal, axis, to - along(ideal, axis));
                };
                for (std::size_t tries = 0; tries < placed.size(); ++tries) {
                    Point2d at = besideOf(blocker);
                    // What the part sliding out of the way may do: move against
                    // `direction`, as far as it is free to, if it too stands
                    // beside a pin of the head on this side.
                    const std::size_t slider = placedPart[blocker];
                    const auto found = besidePin.find(slider);
                    const bool slides = found != besidePin.end() && found->second.axis == axis;
                    double free = 0.0;
                    double even = 0.0;
                    if (slides) {
                        free = freeTravel(placed[blocker], axis, -direction, blocker);
                        // Each part's pad past its pin, toward `direction`.
                        const double mine = direction * (along(at, axis) + along(pin.pad, axis) - along(pin.pin, axis));
                        const double theirs = direction * (along(positions[slider], axis) + along(found->second.pad, axis) - along(found->second.pin, axis));
                        even = std::max((mine + theirs) / 2.0, 0.0);
                    }
                    // What it overlaps, set beside the part in the way.
                    std::optional<std::size_t> inWay;
                    for (std::size_t n = 0; n < placed.size(); ++n) {
                        if (n != blocker && overlapping(moved(room, at), placed[n])) {
                            inWay = n;
                            break;
                        }
                    }
                    double by = std::min(even, free);
                    if (inWay) {
                        // Room made by sliding the part in the way, if it can
                        // slide that far.
                        const Box2d box = moved(room, at);
                        const double need = direction > 0 ? along(box.max(), axis) - along(placed[*inWay].min(), axis)
                                                          : along(placed[*inWay].max(), axis) - along(box.min(), axis);
                        by = std::max(by, need);
                        const Point2d slid = stepped(at, axis, -direction * by);
                        bool fits = slides && by <= free + 1e-9;
                        for (std::size_t n = 0; fits && n < placed.size(); ++n) {
                            fits = n == blocker || !overlapping(moved(room, slid), placed[n]);
                        }
                        if (!fits) {
                            if (*inWay == 0) {
                                return plain;
                            }
                            // No room: past that part too.
                            blocker = *inWay;
                            continue;
                        }
                    }
                    Spot out{stepped(at, axis, -direction * by), 0.0, std::nullopt, pin};
                    out.away = awayOf(out.at);
                    if (by > 1e-9) {
                        out.slide = std::pair{slider, stepped(positions[slider], axis, -direction * by)};
                    }
                    return out;
                }
                return plain;
            };
            // Whether a part shares a net with what is placed.
            const auto joinsPlaced = [&](std::size_t part) {
                return std::ranges::any_of(parts[part].pads, [&](const auto& pad) { return padsOn.contains(pad.first); });
            };
            // Which side of the head a pin of it is on (0 top, 1 right, 2
            // bottom, 3 left) and how far round that side it is, clockwise (y
            // grows downward): along the top left to right, down the right,
            // along the bottom right to left, up the left.
            const auto sideRound = [&](const Point2d& pin) -> std::pair<int, double> {
                const Point2d side = sideOf(pin);
                if (std::abs(side.x()) >= std::abs(side.y()) - 1e-9) {
                    return side.x() > 0.0 ? std::pair{1, pin.y()} : std::pair{3, -pin.y()};
                }
                return side.y() < 0.0 ? std::pair{0, pin.x()} : std::pair{2, -pin.x()};
            };
            // The decoupling capacitors given a pin of the head: the pad of
            // each on it, and the pin.
            std::map<std::size_t, std::pair<std::size_t, Point2d>> givenPin;
            while (!remaining.empty()) {
                // The parts joined to what is placed, whatever their nets
                // carry; else all those left.
                std::vector<std::size_t> round;
                for (const std::size_t part : remaining) {
                    if (joinsPlaced(part)) {
                        round.push_back(part);
                    }
                }
                const bool any = !round.empty();
                if (!any) {
                    round = remaining;
                }
                std::ranges::stable_sort(round, [&](std::size_t a, std::size_t b) {
                    return routeCost[a] < routeCost[b] || (routeCost[a] == routeCost[b] && referenceBefore(parts[a].reference, parts[b].reference));
                });
                // How a part is placed: by both its ends, or by the placed pads
                // its pads join, grouped by the turn that points it away from
                // the head on the placed pad's side (its own pad the end
                // nearest the head, the rest of it, its pads' middle, out from
                // there).  A two-pad part joined at both ends goes by the end
                // that is not ground, when one is; else by both.
                struct Plan {
                    bool both = false;
                    std::map<double, std::vector<std::pair<std::size_t, Point2d>>> joinsByTurn;
                };
                const auto planOf = [&](std::size_t part) {
                    Plan out;
                    std::optional<std::size_t> onlyPad;
                    const auto& own = parts[part].pads;
                    if (const auto given = givenPin.find(part); given != givenPin.end()) {
                        const auto& [n, pin] = given->second;
                        const Point2d middle = centreOf(parts[part].padBox.value_or(parts[part].extent));
                        const Point2d& pad = own[n].second;
                        out.joinsByTurn[turnToward(sideOf(pin), Point2d(middle.x() - pad.x(), middle.y() - pad.y()))].emplace_back(n, pin);
                        return out;
                    }
                    if (own.size() == 2 && parts[part].padCount == 2 && own[0].first != own[1].first && padsOn.contains(own[0].first) &&
                        padsOn.contains(own[1].first)) {
                        const bool ground0 = groundNamed(own[0].first);
                        const bool ground1 = groundNamed(own[1].first);
                        if (ground0 != ground1) {
                            onlyPad = ground0 ? 1 : 0;
                        } else if (!ground0) {
                            out.both = true;
                            return out;
                        }
                    }
                    const Point2d middle = centreOf(parts[part].padBox.value_or(parts[part].extent));
                    for (std::size_t n = 0; n < own.size(); ++n) {
                        const auto& [net, pad] = own[n];
                        if (onlyPad ? n != *onlyPad : !any) {
                            continue;
                        }
                        if (const auto found = padsOn.find(net); found != padsOn.end()) {
                            for (const Point2d& other : found->second) {
                                const double turn = turnToward(sideOf(other), Point2d(middle.x() - pad.x(), middle.y() - pad.y()));
                                out.joinsByTurn[turn].emplace_back(n, other);
                            }
                        }
                    }
                    return out;
                };
                // The parts going beside a pin of the head, side by side: the
                // pin each would be placed by were the head alone, the side of
                // the head it is on, and how far round that side, clockwise
                // (y grows downward): along the top left to right, down the
                // right, along the bottom right to left, up the left.  Each
                // side's parts, from the most anticlockwise to the most
                // clockwise, are placed from the middle out (the lower of two
                // middles), alternately anticlockwise and clockwise of it,
                // anticlockwise first; the sides top, right,
                // bottom, left; then the rest as they were.
                {
                    // Decoupling capacitors (C, two pads, one on a ground and
                    // the other on a supply with pins on the head), by their
                    // supply: shared among the sides in proportion to the
                    // supply's pins on each (the capacitors per pin, times
                    // the pins on the side; what rounding leaves over to the
                    // sides with the largest fractions, those with more pins
                    // first, then top, right, bottom, left), in reference
                    // order; on a side, spread evenly over the supply's pins
                    // there, from the most anticlockwise.
                    std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> capacitorsOn;
                    for (const std::size_t part : round) {
                        const auto& own = parts[part].pads;
                        if (prefixOf(parts[part].reference) != "C" || own.size() != 2 || parts[part].padCount != 2) {
                            continue;
                        }
                        const bool ground0 = groundNamed(own[0].first);
                        if (ground0 == groundNamed(own[1].first)) {
                            continue;
                        }
                        const std::size_t n = ground0 ? 1 : 0;
                        if (!powerNamed(own[n].first)) {
                            continue;
                        }
                        if (const auto found = padsOn.find(own[n].first);
                            found != padsOn.end() && std::ranges::any_of(found->second, [&](const Point2d& pin) { return onHead(pin); })) {
                            capacitorsOn[own[n].first].emplace_back(part, n);
                        }
                    }
                    for (auto& [net, capacitors] : capacitorsOn) {
                        std::array<std::vector<std::pair<double, Point2d>>, 4> pinsOn;
                        std::size_t pinCount = 0;
                        for (const Point2d& pin : padsOn.at(net)) {
                            if (onHead(pin)) {
                                const auto [side, howFar] = sideRound(pin);
                                pinsOn[static_cast<std::size_t>(side)].emplace_back(howFar, pin);
                                ++pinCount;
                            }
                        }
                        const double ratio = static_cast<double>(capacitors.size()) / static_cast<double>(pinCount);
                        std::array<std::size_t, 4> counts{};
                        std::size_t given = 0;
                        for (std::size_t side = 0; side < 4; ++side) {
                            counts[side] = static_cast<std::size_t>(std::floor(static_cast<double>(pinsOn[side].size()) * ratio + 1e-9));
                            given += counts[side];
                        }
                        std::array<std::size_t, 4> byFraction = {0, 1, 2, 3};
                        std::ranges::stable_sort(byFraction, [&](std::size_t a, std::size_t b) {
                            const auto fraction = [&](std::size_t side) {
                                const double share = static_cast<double>(pinsOn[side].size()) * ratio;
                                return share - std::floor(share + 1e-9);
                            };
                            return fraction(a) > fraction(b) + 1e-9 ||
                                   (std::abs(fraction(a) - fraction(b)) <= 1e-9 && pinsOn[a].size() > pinsOn[b].size());
                        });
                        for (std::size_t at = 0; given < capacitors.size(); at = (at + 1) % 4) {
                            if (!pinsOn[byFraction[at]].empty()) {
                                ++counts[byFraction[at]];
                                ++given;
                            }
                        }
                        std::ranges::stable_sort(capacitors, [&](const auto& a, const auto& b) { return referenceBefore(parts[a.first].reference, parts[b.first].reference); });
                        std::size_t next = 0;
                        for (std::size_t side = 0; side < 4; ++side) {
                            auto& pins = pinsOn[side];
                            std::ranges::stable_sort(pins, {}, &std::pair<double, Point2d>::first);
                            for (std::size_t k = 0; k < counts[side]; ++k, ++next) {
                                const auto pin = static_cast<std::size_t>((static_cast<double>(k) + 0.5) * static_cast<double>(pins.size()) / static_cast<double>(counts[side]));
                                givenPin.insert_or_assign(capacitors[next].first, std::pair{capacitors[next].second, pins[std::min(pin, pins.size() - 1)].second});
                            }
                        }
                    }
                    std::array<std::vector<std::pair<double, std::size_t>>, 4> sides;
                    std::vector<std::size_t> rest;
                    for (const std::size_t part : round) {
                        const Plan plan = planOf(part);
                        std::optional<Point2d> pin;
                        double nearest = unreachable;
                        for (const auto& [turn, joins] : plan.joinsByTurn) {
                            const PlacementPart turnedOne = turnedPart(parts[part], turn);
                            std::vector<std::pair<Point2d, Point2d>> targets;
                            for (const auto& [n, other] : joins) {
                                if (onHead(other)) {
                                    const Point2d& pad = turnedOne.pads[n].second;
                                    targets.emplace_back(Point2d(other.x() - pad.x(), other.y() - pad.y()), other);
                                }
                            }
                            if (targets.empty()) {
                                continue;
                            }
                            std::vector<Point2d> places;
                            for (const auto& [target, other] : targets) {
                                places.push_back(target);
                            }
                            const Point2d at = nearestRoom(roomOf(turnedOne), places, {placed.front()});
                            for (const auto& [target, other] : targets) {
                                if (distance(at, target) < nearest - 1e-9) {
                                    nearest = distance(at, target);
                                    pin = other;
                                }
                            }
                        }
                        if (!pin) {
                            rest.push_back(part);
                            continue;
                        }
                        const auto [side, howFar] = sideRound(*pin);
                        sides[static_cast<std::size_t>(side)].emplace_back(howFar, part);
                    }
                    std::vector<std::size_t> ordered;
                    for (auto& side : sides) {
                        std::ranges::stable_sort(side, {}, &std::pair<double, std::size_t>::first);
                        const auto count = static_cast<std::ptrdiff_t>(side.size());
                        const std::ptrdiff_t middle = (count - 1) / 2;
                        for (std::ptrdiff_t step = 0; step < 2 * count; ++step) {
                            // The middle, then one anticlockwise of it, one
                            // clockwise, two anticlockwise, and so on.
                            const std::ptrdiff_t at = step % 2 == 1 ? middle - (step + 1) / 2 : middle + step / 2;
                            if (at >= 0 && at < count) {
                                ordered.push_back(side[static_cast<std::size_t>(at)].second);
                            }
                        }
                    }
                    ordered.insert(ordered.end(), rest.begin(), rest.end());
                    round = std::move(ordered);
                }
                for (const std::size_t part : round) {
                    const auto& own = parts[part].pads;
                    Plan plan = planOf(part);
                    if (plan.both) {
                        // Both ends near the pins they join: turned each way,
                        // the room with the least sum of their distances; the
                        // least turn of those as near.
                        std::optional<std::pair<double, Point2d>> best;
                        double bestSum = 0.0;
                        for (const double turn : {0.0, 90.0, 180.0, 270.0}) {
                            const PlacementPart turnedOne = turnedPart(parts[part], turn);
                            const auto [at, sum] = nearestBothRoom(roomOf(turnedOne), turnedOne.pads[0].second, turnedOne.pads[1].second,
                                                                   padsOn.at(own[0].first), padsOn.at(own[1].first), placed);
                            if (!best || sum < bestSum - 1e-9) {
                                best = std::pair{turn, at};
                                bestSum = sum;
                            }
                        }
                        turns[part] = best->first;
                        turned.insert_or_assign(part, turnedPart(parts[part], best->first));
                        place(part, best->second);
                        continue;
                    }
                    auto& joinsByTurn = plan.joinsByTurn;
                    if (joinsByTurn.empty()) {
                        const Point2d centre = centreOf(parts[part].extent);
                        place(part, nearestRoom(roomOf(parts[part]), {Point2d(-centre.x(), -centre.y())}, placed));
                        continue;
                    }
                    // Turned each way, the room for it by a pad it joins on
                    // that side; the nearest of those, the least turn first.
                    std::optional<std::pair<double, Spot>> best;
                    for (const auto& [turn, joins] : joinsByTurn) {
                        const Spot spot = spotFor(turnedPart(parts[part], turn), joins);
                        if (!best || spot.away < best->second.away - 1e-9) {
                            best = std::pair{turn, spot};
                        }
                    }
                    const auto& [turn, spot] = *best;
                    if (spot.slide) {
                        shift(spot.slide->first, spot.slide->second);
                    }
                    turns[part] = turn;
                    turned.insert_or_assign(part, turnedPart(parts[part], turn));
                    place(part, spot.at);
                    if (spot.pin) {
                        besidePin.insert_or_assign(part, *spot.pin);
                    }
                }
                // Placed this round, they join the next.
                for (const std::size_t part : round) {
                    settle(part);
                    std::erase(remaining, part);
                }
            }
            Box2d out = placed.front();
            for (const Box2d& box : placed) {
                out = joined(out, box);
            }
            return out;
        }

        /// The least spread (a multiple of the heads' places) at which boxes
        /// `boxes` round places `at` do not overlap.
        double spreadNeeded(const std::vector<Point2d>& at, const std::vector<Box2d>& boxes) {
            double out = 0.0;
            for (std::size_t i = 0; i < at.size(); ++i) {
                for (std::size_t j = i + 1; j < at.size(); ++j) {
                    const auto along = [](double from, double to, double lowI, double highI, double lowJ, double highJ) {
                        const double gap = to - from;
                        if (gap > 0.0) {
                            return (highI - lowJ) / gap;
                        }
                        if (gap < 0.0) {
                            return (highJ - lowI) / -gap;
                        }
                        return unreachable;
                    };
                    const double x = along(at[i].x(), at[j].x(), boxes[i].min().x(), boxes[i].max().x(), boxes[j].min().x(), boxes[j].max().x());
                    const double y = along(at[i].y(), at[j].y(), boxes[i].min().y(), boxes[i].max().y(), boxes[j].min().y(), boxes[j].max().y());
                    out = std::max(out, std::min(x, y));
                }
            }
            return out;
        }

    }  // namespace

    std::vector<PartPlace> laidOutParts(const std::vector<PlacementPart>& parts, const netlist::Netlist& netlist, const NetlistDesign* design) {
        std::vector<Point2d> positions(parts.size(), Point2d(0.0, 0.0));
        std::vector<double> turns(parts.size(), 0.0);
        if (parts.empty()) {
            return {};
        }

        // Routes through the schematic, else the netlist.
        RouteGraph graph;
        std::map<std::string, std::size_t> byKey;
        std::vector<Component> components = componentsOf(netlist, parts, graph, byKey);
        if (design != nullptr) {
            linkSchematic(*design, byKey, components, graph);
        } else {
            linkNetlist(netlist, byKey, components, graph);
        }

        // The parts that head groups, by reference, and the group each other joins.
        std::vector<std::optional<std::size_t>> componentOf(parts.size());
        std::vector<std::size_t> heads;
        for (std::size_t part = 0; part < parts.size(); ++part) {
            if (const auto found = byKey.find(lowered(parts[part].reference)); found != byKey.end()) {
                componentOf[part] = found->second;
            }
            const bool head = componentOf[part] ? components[*componentOf[part]].head : headsGroup(parts[part].reference, parts[part].padCount);
            if (head) {
                heads.push_back(part);
            }
        }
        std::ranges::stable_sort(heads, [&](std::size_t a, std::size_t b) { return referenceBefore(parts[a].reference, parts[b].reference); });
        std::vector<double> routeCost(parts.size(), unreachable);
        std::vector<std::size_t> netsShared(parts.size(), 0);
        std::vector<std::optional<std::size_t>> groupOf(parts.size());
        const auto netsOf = [&](std::size_t part) {
            std::set<std::string> out;
            for (const auto& pad : parts[part].pads) {
                out.insert(pad.first);
            }
            return out;
        };
        for (std::size_t group = 0; group < heads.size(); ++group) {
            const std::size_t head = heads[group];
            groupOf[head] = group;
            routeCost[head] = 0.0;
            if (!componentOf[head]) {
                continue;
            }
            const std::vector<double> routes = routesFrom(graph, components, *componentOf[head]);
            const auto& headCentre = components[*componentOf[head]].centre;
            const std::set<std::string> headNets = netsOf(head);
            for (std::size_t part = 0; part < parts.size(); ++part) {
                if (!componentOf[part] || components[*componentOf[part]].head) {
                    continue;
                }
                double cost = routes[*componentOf[part]];
                const auto& centre = components[*componentOf[part]].centre;
                if (cost < unreachable && headCentre && centre) {
                    cost += costPerMillimetre * distance(*headCentre, *centre);
                }
                // Equally cheap, the one it shares more nets with.
                const auto shared = static_cast<std::size_t>(std::ranges::count_if(netsOf(part), [&](const std::string& net) { return headNets.contains(net); }));
                if (cost < unreachable && (cost < routeCost[part] - 1e-9 || (std::abs(cost - routeCost[part]) <= 1e-9 && shared > netsShared[part]))) {
                    routeCost[part] = cost;
                    netsShared[part] = shared;
                    groupOf[part] = group;
                }
            }
        }

        // Each group laid out from its head; those in none, page by page,
        // round the first of them.
        const auto pageOf = [&](std::size_t part) -> std::optional<std::size_t> {
            return componentOf[part] ? components[*componentOf[part]].page : std::nullopt;
        };
        std::vector<std::vector<std::size_t>> members(heads.size());
        for (const std::size_t head : heads) {
            members[*groupOf[head]].push_back(head);
        }
        std::map<std::optional<std::size_t>, std::vector<std::size_t>> looseByPage;
        for (std::size_t part = 0; part < parts.size(); ++part) {
            if (!groupOf[part]) {
                looseByPage[pageOf(part)].push_back(part);
            } else if (members[*groupOf[part]].front() != part) {
                members[*groupOf[part]].push_back(part);
            }
        }
        const std::size_t firstLoose = members.size();
        for (auto& [page, loose] : looseByPage) {
            // Headed by the one with the most pads, then the first by reference.
            std::ranges::stable_sort(loose, [&](std::size_t a, std::size_t b) { return referenceBefore(parts[a].reference, parts[b].reference); });
            std::ranges::stable_sort(loose, [&](std::size_t a, std::size_t b) { return parts[a].padCount > parts[b].padCount; });
            members.push_back(loose);
        }
        std::vector<Box2d> boxes;
        for (const auto& group : members) {
            boxes.push_back(grown(laidOutGroup(group, parts, routeCost, positions, turns), groupPadding));
        }

        // Where each group goes on its page: its head's place (the loose
        // parts' middle); none for any, and they go in rows.
        std::vector<std::size_t> pages;
        std::vector<Point2d> places;
        for (std::size_t group = 0; group < members.size(); ++group) {
            const std::size_t head = members[group].front();
            if (group < firstLoose) {
                if (!componentOf[head] || !components[*componentOf[head]].page) {
                    break;
                }
                pages.push_back(*components[*componentOf[head]].page);
                places.push_back(*components[*componentOf[head]].onPage);
                continue;
            }
            const auto page = pageOf(head);
            if (!page) {
                break;
            }
            std::optional<Box2d> around;
            for (const std::size_t part : members[group]) {
                const Point2d& centre = *components[*componentOf[part]].onPage;
                around = around ? joined(*around, Box2d{centre, centre}) : Box2d{centre, centre};
            }
            pages.push_back(*page);
            places.push_back(centreOf(*around));
        }
        std::vector<Point2d> offsets(members.size(), Point2d(0.0, 0.0));
        if (places.size() == members.size()) {
            // Each page's groups spread just enough that none overlap, by a
            // spread of the page's own; the pages one above another, in page
            // order, left edges level.
            std::map<std::size_t, std::vector<std::size_t>> onPage;
            for (std::size_t group = 0; group < members.size(); ++group) {
                onPage[pages[group]].push_back(group);
            }
            double top = 0.0;
            for (const auto& [page, groups] : onPage) {
                std::vector<Point2d> at;
                std::vector<Box2d> sized;
                for (const std::size_t group : groups) {
                    at.push_back(places[group]);
                    sized.push_back(boxes[group]);
                }
                // Two at one place are moved a millimetre apart.
                for (std::size_t i = 0; i < at.size(); ++i) {
                    for (std::size_t j = 0; j < i; ++j) {
                        if (distance(at[i], at[j]) < 1e-6) {
                            at[i] = Point2d(at[i].x() + 1.0, at[i].y());
                            j = static_cast<std::size_t>(-1);
                        }
                    }
                }
                const double spread = spreadNeeded(at, sized);
                std::optional<Box2d> whole;
                for (std::size_t k = 0; k < groups.size(); ++k) {
                    offsets[groups[k]] = Point2d(at[k].x() * spread, at[k].y() * spread);
                    const Box2d box = moved(sized[k], offsets[groups[k]]);
                    whole = whole ? joined(*whole, box) : box;
                }
                for (const std::size_t group : groups) {
                    offsets[group] = Point2d(offsets[group].x() - whole->min().x(), offsets[group].y() + top - whole->min().y());
                }
                top += whole->size().y();
            }
        } else {
            // In rows, as near square as they go.
            const auto columns = static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(boxes.size()))));
            double x = 0.0;
            double y = 0.0;
            double rowHeight = 0.0;
            for (std::size_t at = 0; at < boxes.size(); ++at) {
                if (at > 0 && at % columns == 0) {
                    x = 0.0;
                    y += rowHeight + groupGap;
                    rowHeight = 0.0;
                }
                offsets[at] = Point2d(x - boxes[at].min().x(), y - boxes[at].min().y());
                x += boxes[at].size().x() + groupGap;
                rowHeight = std::max(rowHeight, boxes[at].size().y());
            }
        }
        for (std::size_t group = 0; group < members.size(); ++group) {
            for (const std::size_t part : members[group]) {
                positions[part] = Point2d(positions[part].x() + offsets[group].x(), positions[part].y() + offsets[group].y());
            }
        }
        std::vector<PartPlace> out;
        for (std::size_t part = 0; part < parts.size(); ++part) {
            out.push_back({positions[part], turns[part]});
        }
        return out;
    }

}  // namespace qicad::detail
