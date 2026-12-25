/// @file
/// Internal: the Bézier curves of the outlines of zones and of polygon graphics.  A `pts` list holds only points and arcs, so
/// a curve is written as lines through points on it, and the curve itself in the board's
/// metadata (see QiCadMetadata.hpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Shapes.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail {

    /// How far a vertex may be from where a curve puts it, in millimetres: rounding to a file's
    /// internal unit, twice over.
    inline constexpr double curveMatchTolerance = 2e-6;

    /// The curves of a zone's outlines, or of a polygon's, which is as one of a zone's.
    struct ZoneCurves {
        /// The side of the written outlines that is the first of each one's lines, counting from 0
        /// through the sides of each polygon in turn, the one that closes it included whether or
        /// not it is written.
        std::vector<std::size_t> sides;
        std::vector<geo::Bezier2d> curves;  ///< As many as `sides`.
    };

    /// A zone's outlines as a file's `pts` lists hold them, with the curves that are lines there.
    struct WrittenOutlines {
        std::vector<std::vector<PathElement>> paths;  ///< One for each polygon.
        ZoneCurves curves;                            ///< Their Béziers.
    };

    /// Whether any edge of `shape` is one a `pts` list cannot hold.
    [[nodiscard]] inline bool hasCurves(const geo::BRep2d& shape) {
        return std::ranges::any_of(shape.loops, [](const auto& loop) {
            return std::ranges::any_of(loop.edges, [](const auto& edge) { return !std::holds_alternative<geo::Line2d>(edge) &&
                                                          !std::holds_alternative<geo::Arc2d>(edge); });
        });
    }

    /// The points that lines within `maxError` of `edge` go through after its start, evenly along
    /// it: at least two for a Bézier, so that it is never a line that says nothing of it.
    [[nodiscard]] inline std::vector<Point2d> curveVertices(const geo::BRep2d::Edge& edge, double maxError) {
        geo::BRep2d alone;
        alone.loops.emplace_back().edges.push_back(edge);
        std::vector<Point2d> out;
        for (const auto& line : alone.flattened(maxError).loops.front().edges) {
            out.push_back(geo::BRep2d::endPoint(line));
        }
        if (const auto* curve = std::get_if<geo::Bezier2d>(&edge); curve && out.size() == 1) {
            out.insert(out.begin(), curve->pointAt(0.5));
        }
        return out;
    }

    /// `shape` with every curve but circular arcs replaced by lines within `maxError` of it.
    [[nodiscard]] inline geo::BRep2d withoutCurves(geo::BRep2d shape, double maxError) {
        if (!hasCurves(shape)) {
            return shape;
        }
        for (auto& loop : shape.loops) {
            std::vector<geo::BRep2d::Edge> edges;
            for (const auto& edge : loop.edges) {
                if (std::holds_alternative<geo::Line2d>(edge) || std::holds_alternative<geo::Arc2d>(edge)) {
                    edges.push_back(edge);
                    continue;
                }
                Point2d from = geo::BRep2d::startPoint(edge);
                for (const Point2d& to : curveVertices(edge, maxError)) {
                    edges.emplace_back(geo::Line2d{from, to});
                    from = to;
                }
            }
            loop.edges = std::move(edges);
        }
        return shape;
    }

    /// How many vertices, and so sides, the outline with the edges `edges` has, whether or not a
    /// line closes it.
    [[nodiscard]] inline std::size_t vertexCount(const std::vector<geo::BRep2d::Edge>& edges) {
        if (edges.empty()) {
            return 0;
        }
        const bool closed = (geo::BRep2d::endPoint(edges.back()) - geo::BRep2d::startPoint(edges.front())).magnitude() <= curveMatchTolerance;
        return edges.size() + (closed ? 0 : 1);
    }

    /// The `pts` list `shape` is written as: curves as lines within `maxError` of them, their
    /// vertices to the nanometre.  One without curves is as shapePath() gives it.  Its Béziers are
    /// added to `curves`, their sides counted from `before`, which goes on past its own.
    [[nodiscard]] inline std::vector<PathElement> writtenPath(const geo::BRep2d& shape, double maxError, std::size_t& before, ZoneCurves& curves) {
        const auto rounded = [](const Point2d& p) { return Point2d{std::round(p.x() * 1e6) / 1e6, std::round(p.y() * 1e6) / 1e6}; };
        std::vector<PathElement> path;
        if (!hasCurves(shape)) {
            path = shapePath(shape);
            before += vertexCount(pathLoop(path).edges);
            return path;
        }
        std::optional<Point2d> last;
        for (const auto& loop : shape.loops) {
            for (const auto& edge : loop.edges) {
                if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                    const PathArc points = arcPoints(*arc);
                    path.emplace_back(points);
                    last = points.end;
                    continue;
                }
                const Point2d start = rounded(geo::BRep2d::startPoint(edge));
                if (!last || *last != start) {
                    path.emplace_back(start);
                }
                if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                    last = rounded(line->end);
                    path.emplace_back(*last);
                    continue;
                }
                if (const auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                    curves.sides.push_back(before + pathLoop(path).edges.size());
                    curves.curves.push_back(*curve);
                }
                for (const Point2d& point : curveVertices(edge, maxError)) {
                    last = rounded(point);
                    path.emplace_back(*last);
                }
            }
        }
        before += vertexCount(pathLoop(path).edges);
        return path;
    }

    /// The outlines of `zone` as they are written, each as writtenPath() has it.
    [[nodiscard]] inline WrittenOutlines writtenOutlines(const board::ZoneItem& zone, double maxError) {
        WrittenOutlines out;
        std::size_t before = 0;
        for (const auto& polygon : zone.polygons) {
            out.paths.push_back(writtenPath(polygon.shape, maxError, before, out.curves));
        }
        return out;
    }

    /// The outline of a polygon graphic as it is written, likewise.
    [[nodiscard]] inline WrittenOutlines writtenOutlines(const geo::BRep2d& polygon, double maxError) {
        WrittenOutlines out;
        std::size_t before = 0;
        out.paths.push_back(writtenPath(polygon, maxError, before, out.curves));
        return out;
    }

    /// Puts each of `curves` in `outlines`, as read from a file, in place of the lines that stand
    /// for it.  Those lines must go through exactly the points writtenOutlines() would put on the
    /// curve, for some number of them: one whose vertices were moved, added or taken away since is
    /// left as the lines there are, and its curve dropped.
    inline void restoreCurves(const std::vector<geo::BRep2d*>& outlines, const ZoneCurves& curves) {
        std::vector<std::pair<std::size_t, const geo::Bezier2d*>> found;
        for (std::size_t i = 0; i < curves.sides.size(); ++i) {
            found.emplace_back(curves.sides[i], &curves.curves[i]);
        }
        std::ranges::stable_sort(found, {}, &std::pair<std::size_t, const geo::Bezier2d*>::first);
        const auto same = [](const Point2d& a, const Point2d& b) { return (a - b).magnitude() <= curveMatchTolerance; };
        std::size_t before = 0;
        auto next = found.begin();
        for (geo::BRep2d* outline : outlines) {
            if (outline->loops.size() != 1) {
                continue;
            }
            auto& edges = outline->loops.front().edges;
            const std::size_t count = vertexCount(edges);
            const auto own = next;
            next = std::find_if(own, found.end(), [&](const auto& each) { return each.first >= before + count; });
            // Another program may leave out the last vertex, where the outline closes.
            const bool open = count > edges.size();
            const auto vertex = [&](std::size_t i) {
                if (i < edges.size()) {
                    return geo::BRep2d::startPoint(edges[i]);
                }
                return i == edges.size() && open ? geo::BRep2d::endPoint(edges.back()) : geo::BRep2d::startPoint(edges.front());
            };
            // Where each curve's lines start and end; found before any is replaced.
            struct Run {
                std::size_t first, last;
                geo::Bezier2d curve;
            };
            std::vector<Run> runs;
            std::size_t free = 0;
            for (auto each = own; each != next; ++each) {
                const std::size_t first = each->first - before;
                const geo::Bezier2d& curve = *each->second;
                if (first < free || !same(vertex(first), curve.start)) {
                    continue;
                }
                for (std::size_t last = first + 1; last <= count; ++last) {
                    if (last - 1 < edges.size() && !std::holds_alternative<geo::Line2d>(edges[last - 1])) {
                        break;
                    }
                    const std::size_t pieces = last - first;
                    if (pieces < 2 || !same(vertex(last), curve.end)) {
                        continue;
                    }
                    bool matches = true;
                    for (std::size_t i = 1; matches && i < pieces; ++i) {
                        matches = same(vertex(first + i), curve.pointAt(static_cast<double>(i) / static_cast<double>(pieces)));
                    }
                    if (matches) {
                        // Its ends are the outline's own, so that it joins what is beside it.
                        runs.push_back({first, last, geo::Bezier2d{vertex(first), curve.control1, curve.control2, vertex(last)}});
                        free = last;
                        break;
                    }
                }
            }
            for (auto run = runs.rbegin(); run != runs.rend(); ++run) {
                const auto from = edges.begin() + static_cast<std::ptrdiff_t>(run->first);
                const auto to = edges.begin() + static_cast<std::ptrdiff_t>(std::min(run->last, edges.size()));
                *from = run->curve;
                edges.erase(from + 1, to);
            }
            before += count;
        }
    }

}  // namespace qicad::detail
