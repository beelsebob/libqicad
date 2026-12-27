/// @file
/// Making what is on a board into what the routing goes round.
#include "QiCad/Routing/BoardObstacles.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <ranges>
#include <span>
#include <type_traits>
#include <variant>

#include "Detail/BusPath.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/Parallel.hpp"

namespace qicad::routing {
    using geo::BRep2d;

    namespace {

        /// How far what a zone encloses may be from its outline.
        constexpr double zoneTolerance = 1e-4;

        /// `shape`, an outline, with each loop closed by a line where it doesn't end where it started: one read from a file leaves its last side out.
        BRep2d closedOutline(BRep2d shape) {
            const auto onGrid = [](const Point2d& point) {
                return Point2d(std::round(point.x() * 1e6) / 1e6, std::round(point.y() * 1e6) / 1e6);
            };
            for (auto& loop : shape.loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                const Point2d start = BRep2d::startPoint(loop.edges.front()), end = BRep2d::endPoint(loop.edges.back());
                if (onGrid(start) != onGrid(end)) {
                    loop.edges.emplace_back(geo::Line2d{end, start});
                }
            }
            return shape;
        }

    }  // namespace

    const std::vector<std::optional<geo::Box2d>>& RoutedBoard::boxes() const {
        std::call_once(_boxed, [this] {
            const auto& items = board->items();
            _boxes.resize(items.size());
            geo::forEachIndex(items.size(), [&](std::size_t index) {
                visit(
                    [&](const auto& item) {
                        if constexpr (std::is_base_of_v<Item, std::remove_cvref_t<decltype(item)>>) {
                            if (auto box = item.boundingBox(environment)) {
                                _boxes[index] = *box;
                            }
                        }
                    },
                    items[index]);
            });
        });
        return _boxes;
    }

    TrackObstacle flatObstacle(const BRep2d& shape, double clearance) {
        TrackObstacle obstacle{{}, clearance, false};
        const auto isCurved = std::ranges::any_of(shape.loops, [](const auto& loop) {
            return std::ranges::any_of(loop.edges, [](const auto& edge) { return !std::holds_alternative<geo::Line2d>(edge); });
        });
        // Flat sides are a little inside a curve.
        if (isCurved) {
            obstacle.clearance += flatness;
        }
        for (const auto& loop : shape.flattened(flatness).loops) {
            for (const auto& edge : loop.edges) {
                obstacle.edges.emplace_back(BRep2d::startPoint(edge), BRep2d::endPoint(edge));
            }
        }
        return obstacle;
    }

    BRep2d drillShape(const board::DrilledHole& drilled) {
        double angle = drilled.angle.radians();
        if (drilled.size.y() > drilled.size.x()) {
            angle += std::numbers::pi / 2.0;
        }
        const Vector2d along(std::cos(angle), std::sin(angle));
        const double narrow = std::min(drilled.size.x(), drilled.size.y());
        const double half = std::max(0.0, (std::max(drilled.size.x(), drilled.size.y()) - narrow) / 2.0);
        return BRep2d::stroke(geo::Line2d{drilled.centre - along * half, drilled.centre + along * half}, narrow);
    }

    std::pair<std::int32_t, std::int32_t> drilledLayers(const board::DrilledHole& drilled, const std::vector<board::LayerDefinition>& copperLayers) {
        const auto index = [&](const std::string& name) {
            return static_cast<std::int32_t>(std::ranges::find(copperLayers, name, &board::LayerDefinition::name) - copperLayers.begin());
        };
        const auto count = static_cast<std::int32_t>(copperLayers.size());
        if (const std::int32_t start = index(drilled.startLayer), end = index(drilled.endLayer); start < end && end < count) {
            return {start, end};
        }
        return {0, std::max(count - 1, 0)};
    }

    std::set<std::string> copperLayersOf(const Board& board, const board::ZoneItem& zone) {
        std::set<std::string> names;
        for (const auto& layer : board.layers(zone.layers)) {
            if (layer.content() == board::KnownLayerContent::Copper) {
                names.insert(layer.name);
            }
        }
        return names;
    }

    BRep2d zoneRegion(const board::ZoneItem& zone) {
        if (zone.polygons.empty()) {
            return {};
        }
        const auto region = [](const BRep2d& shape) {
            const BRep2d closed = closedOutline(shape);
            return BRep2d::united(std::span<const BRep2d>(&closed, 1), zoneTolerance);
        };
        BRep2d result = region(zone.polygons.front().shape);
        for (std::size_t i = 1; i < zone.polygons.size(); ++i) {
            result = result.subtracted(region(zone.polygons[i].shape), zoneTolerance);
        }
        return result;
    }

    bool covers(const BRep2d& shape, const Point2d& point, double tolerance, bool solid) {
        bool inside = false;
        for (const auto& loop : shape.loops) {
            const auto box = loop.boundingBox();
            if (point.x() < box.min().x() - tolerance || point.x() > box.max().x() + tolerance || point.y() < box.min().y() - tolerance ||
                point.y() > box.max().y() + tolerance) {
                continue;
            }
            BRep2d single;
            single.loops.push_back(loop);
            const auto flat = single.flattened(0.01);
            if (solid) {
                inside = false;
            }
            for (const auto& flatLoop : flat.loops) {
                for (const auto& edge : flatLoop.edges) {
                    const Point2d a = BRep2d::startPoint(edge), b = BRep2d::endPoint(edge);
                    if (tolerance > 0 && detail::segmentDistance(point, a, b) <= tolerance) {
                        return true;
                    }
                    // Sound shapes' holes lie within their outlines, so crossings count the same by either rule.
                    if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                        inside = !inside;
                    }
                }
            }
            if (solid && inside) {
                return true;
            }
        }
        return inside;
    }

}  // namespace qicad::routing
