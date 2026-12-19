/// @file
/// Writing a board's 3D model as glTF: see Gltf.hpp.
#include "Detail/Gltf.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

#include "Detail/Files.hpp"
#include "Detail/ImageMean.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/ModelMaterials.hpp"
#include "Detail/StepCuts.hpp"
#include "Detail/StepFusion.hpp"
#include "Detail/StepGeometry.hpp"
#include "Detail/StepMeshing.hpp"
#include "Detail/SurfaceTextures.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/Triangulation.hpp"
#include "Detail/Unicode.hpp"

namespace qicad::detail::gltf {

    namespace {

        using geo::BRep2d;
        using Edge = BRep2d::Edge;

        /// One part's triangles: three floats a point for positions and normals,
        /// and two for where an image is mapped at it, in millimetres (NaN for
        /// a point to have the place boxMapped() gives it).  A flat face is
        /// mapped as seen from above, x across and y up the image; a side
        /// along its length, as seen from outside, and up its height.
        struct Mesh {
            std::vector<float> positions;
            std::vector<float> normals;
            std::vector<float> uvs;
            std::vector<std::uint32_t> indices;

            [[nodiscard]] std::uint32_t vertices() const { return static_cast<std::uint32_t>(positions.size() / 3); }

            void add(const Point2d& at, double z, double nx, double ny, double nz) {
                add(at, z, nx, ny, nz, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN());
            }

            void add(const Point2d& at, double z, double nx, double ny, double nz, double u, double v) {
                positions.push_back(static_cast<float>(at.x()));
                positions.push_back(static_cast<float>(at.y()));
                positions.push_back(static_cast<float>(z));
                normals.push_back(static_cast<float>(nx));
                normals.push_back(static_cast<float>(ny));
                normals.push_back(static_cast<float>(nz));
                uvs.push_back(static_cast<float>(u));
                uvs.push_back(static_cast<float>(v));
            }
        };

        /// Which way a surface facing along (nx, ny, nz) is seen, to map an
        /// image onto it: along whichever axis it faces nearest, from above or
        /// below (0), from +x (1), −x (2), +y (3) or −y (4).
        int viewOf(double nx, double ny, double nz) {
            if (std::abs(nz) >= std::abs(nx) && std::abs(nz) >= std::abs(ny)) {
                return 0;
            }
            if (std::abs(nx) >= std::abs(ny)) {
                return nx >= 0.0 ? 1 : 2;
            }
            return ny >= 0.0 ? 3 : 4;
        }

        /// Where an image is mapped at (x, y, z) seen `view` (viewOf()):
        /// upright, as seen from outside.
        std::array<double, 2> viewedAt(int view, double x, double y, double z) {
            switch (view) {
                case 0: return {x, -y};
                case 1: return {y, -z};
                case 2: return {-y, -z};
                case 3: return {-x, -z};
                default: return {x, -z};
            }
        }

        /// The places an image is mapped at a mesh's points, in millimetres,
        /// `uvs` two to each point (NaN where it has none of its own: the
        /// cones of countersinks, molten solder, models' faces), `scale` the
        /// millimetres of one unit of `positions`.  Each triangle with a
        /// point of no place of its own is seen along the axis its own face
        /// lies nearest (viewOf(), viewedAt()), all its corners alike, so that
        /// no triangle has an image stretched across it.  A point whose
        /// triangles are seen differently, or that has a place of its own
        /// and lies in such a triangle, is copied for each other way it is
        /// seen: `positions`, `normals` and `uvs` grow, and the corners of
        /// `triangles` (each a list of them, three to a triangle) move to the
        /// copies.
        void boxMapped(std::vector<float>& positions, std::vector<float>& normals, std::vector<float>& uvs,
                       std::span<std::vector<std::uint32_t>* const> triangles, double scale) {
            const std::size_t count = positions.size() / 3;
            uvs.resize(count * 2, std::numeric_limits<float>::quiet_NaN());
            // The way each point is seen: −1 for its own place, −2 not yet.
            constexpr int own = -1;
            constexpr int none = -2;
            std::vector<int> seen(count, none);
            for (std::size_t i = 0; i < count; ++i) {
                if (!std::isnan(uvs[i * 2]) && !std::isnan(uvs[i * 2 + 1])) {
                    seen[i] = own;
                }
            }
            const auto place = [&](std::size_t i, int view) {
                const auto at = viewedAt(view, positions[i * 3] * scale, positions[i * 3 + 1] * scale, positions[i * 3 + 2] * scale);
                uvs[i * 2] = static_cast<float>(at[0]);
                uvs[i * 2 + 1] = static_cast<float>(at[1]);
            };
            std::map<std::pair<std::uint32_t, int>, std::uint32_t> copies;
            for (std::vector<std::uint32_t>* list : triangles) {
                for (std::size_t t = 0; t + 2 < list->size(); t += 3) {
                    const std::array<std::uint32_t, 3> corner{(*list)[t], (*list)[t + 1], (*list)[t + 2]};
                    if (seen[corner[0]] == own && seen[corner[1]] == own && seen[corner[2]] == own) {
                        continue;
                    }
                    // The face's own normal, turned the way its points'
                    // normals face; theirs where it has none.
                    const auto point = [&](std::uint32_t i) { return Vector3d{positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]}; };
                    const auto normal = [&](std::uint32_t i) { return Vector3d{normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]}; };
                    const Vector3d shaded = normal(corner[0]) + normal(corner[1]) + normal(corner[2]);
                    Vector3d face = (point(corner[1]) - point(corner[0])).cross(point(corner[2]) - point(corner[0]));
                    if (!(face.magnitude() > 0.0)) {
                        face = shaded;
                    } else if (face.dot(shaded) < 0.0) {
                        face = face * -1.0;
                    }
                    const int view = viewOf(face.x(), face.y(), face.z());
                    for (std::size_t k = 0; k < 3; ++k) {
                        const std::uint32_t i = corner[k];
                        if (seen[i] == none) {
                            seen[i] = view;
                            place(i, view);
                        } else if (seen[i] != view) {
                            const auto [found, added] = copies.try_emplace(std::pair{i, view}, static_cast<std::uint32_t>(positions.size() / 3));
                            if (added) {
                                for (std::size_t c = 0; c < 3; ++c) {
                                    positions.push_back(positions[i * 3 + c]);
                                    normals.push_back(normals[i * 3 + c]);
                                }
                                uvs.push_back(0.0f);
                                uvs.push_back(0.0f);
                                place(found->second, view);
                            }
                            (*list)[t + k] = found->second;
                        }
                    }
                }
            }
            // Points in no triangle, as their own normals face.
            for (std::size_t i = 0; i < count; ++i) {
                if (seen[i] == none) {
                    place(i, viewOf(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]));
                }
            }
        }

        /// Points along an edge, from its start to its end, and the way out of
        /// the solid there, at right angles to the right of the way it runs
        /// (the solid lying on its left).
        struct Samples {
            std::vector<Point2d> points;
            std::vector<Vector2d> outward;
        };

        /// `edge` divided as BRep::flattened() divides it for `maxError`, evenly
        /// along it.
        Samples sampled(const Edge& edge, double maxError) {
            std::size_t pieces = 1;
            if (!std::holds_alternative<geo::Line<2, double>>(edge)) {
                BRep2d one;
                one.loops.push_back(BRep2d::Loop{{edge}});
                pieces = std::max<std::size_t>(1, one.flattened(maxError).loops.front().edges.size());
            }
            const Point2d start = BRep2d::startPoint(edge);
            const Point2d end = BRep2d::endPoint(edge);
            const Vector2d chord = end - start;
            Samples out;
            out.points.reserve(pieces + 1);
            out.outward.reserve(pieces + 1);
            for (std::size_t k = 0; k <= pieces; ++k) {
                const double s = static_cast<double>(k) / static_cast<double>(pieces);
                out.points.push_back(k == 0 ? start : k == pieces ? end : BRep2d::pointAlong(edge, s));
                Vector2d way = BRep2d::runningAt(edge, s);
                if (!(way.magnitude() > 1e-12)) {
                    way = chord;
                }
                const double length = way.magnitude();
                out.outward.push_back(length > 0.0 ? Vector2d{way.y() / length, -way.x() / length} : Vector2d{0.0, 0.0});
            }
            return out;
        }

        /// The surface `samples` sweep from `bottom` up to `top`, facing out,
        /// mapped from `along` millimetres along it (left past its end).
        void addSide(const Samples& samples, double bottom, double top, Mesh& mesh, double& along) {
            if (samples.points.size() < 2 || !(top > bottom)) {
                return;
            }
            for (std::size_t k = 0; k + 1 < samples.points.size(); ++k) {
                if (samples.points[k] == samples.points[k + 1]) {
                    continue;
                }
                const std::uint32_t base = mesh.vertices();
                const double step = (samples.points[k + 1] - samples.points[k]).magnitude();
                for (const std::size_t i : {k, k + 1}) {
                    const Vector2d& n = samples.outward[i];
                    const double u = i == k ? along : along + step;
                    mesh.add(samples.points[i], bottom, n.x(), n.y(), 0.0, u, -bottom);
                    mesh.add(samples.points[i], top, n.x(), n.y(), 0.0, u, -top);
                }
                along += step;
                // Bottom then top at k, then at k + 1.
                mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 3, base, base + 3, base + 1});
            }
        }

        double signedArea(const std::vector<Point2d>& loop) {
            double twice = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2d& a = loop[i];
                const Point2d& b = loop[(i + 1) % loop.size()];
                twice += a.x() * b.y() - b.x() * a.y();
            }
            return twice / 2.0;
        }

        /// The flat face `loops` bound at height `z`, facing up or down: the
        /// largest loop its outline, the rest its holes, whichever way each
        /// turns.
        void addFlat(std::vector<std::vector<Point2d>> loops, double z, bool up, Mesh& mesh) {
            std::erase_if(loops, [](const std::vector<Point2d>& loop) { return loop.size() < 3; });
            if (loops.empty()) {
                return;
            }
            std::size_t outer = 0;
            std::vector<double> areas;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                areas.push_back(signedArea(loops[i]));
                if (std::abs(areas[i]) > std::abs(areas[outer])) {
                    outer = i;
                }
            }
            for (std::size_t i = 0; i < loops.size(); ++i) {
                if ((i == outer) != (areas[i] > 0.0)) {
                    std::ranges::reverse(loops[i]);
                }
            }
            const auto triangles = triangulated(loops);
            const std::uint32_t base = mesh.vertices();
            for (const auto& loop : loops) {
                for (const Point2d& point : loop) {
                    mesh.add(point, z, 0.0, 0.0, up ? 1.0 : -1.0, point.x(), -point.y());
                }
            }
            for (const auto& [a, b, c] : triangles) {
                if (up) {
                    mesh.indices.insert(mesh.indices.end(), {base + a, base + b, base + c});
                } else {
                    mesh.indices.insert(mesh.indices.end(), {base + a, base + c, base + b});
                }
            }
        }

        /// `prism`: its region at the bottom and top, each loop's edges swept between.
        void addPrism(const step::Prism& prism, double maxError, Mesh& mesh) {
            std::vector<std::vector<Point2d>> loops;
            for (const auto& loop : prism.region.loops) {
                std::vector<Samples> sides;
                sides.reserve(loop.edges.size());
                for (const Edge& edge : loop.edges) {
                    sides.push_back(sampled(edge, maxError));
                }
                // Each edge ends exactly where the next starts, as an arc's end,
                // worked out from its angle, may miss a line's start by rounding:
                // the sides and the faces then share their corners, closed.
                for (std::size_t i = 0; i < sides.size(); ++i) {
                    sides[i].points.back() = sides[(i + 1) % sides.size()].points.front();
                }
                std::vector<Point2d>& points = loops.emplace_back();
                double along = 0.0;
                for (const Samples& samples : sides) {
                    points.insert(points.end(), samples.points.begin(), samples.points.end() - 1);
                    addSide(samples, prism.bottom, prism.top, mesh, along);
                }
            }
            addFlat(loops, prism.top, true, mesh);
            addFlat(std::move(loops), prism.bottom, false, mesh);
        }

        /// A point of a shell in space.
        struct Point3 {
            Point2d at;
            double z = 0.0;
        };

        /// How far `p` lies from the segment from `a` to `b`.
        double offChord(const Point3& p, const Point3& a, const Point3& b) {
            const std::array<double, 3> d{b.at.x() - a.at.x(), b.at.y() - a.at.y(), b.z - a.z};
            const std::array<double, 3> q{p.at.x() - a.at.x(), p.at.y() - a.at.y(), p.z - a.z};
            const double length2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            const double t = length2 > 0.0 ? std::clamp((q[0] * d[0] + q[1] * d[1] + q[2] * d[2]) / length2, 0.0, 1.0) : 0.0;
            return std::hypot(q[0] - t * d[0], q[1] - t * d[1], q[2] - t * d[2]);
        }

        /// Points along a shell's edge from its start to its end: a flat curve
        /// as sampled() divides it, at its start's height; a curve on a cone
        /// (where a countersink meets a side) divided further until each chord
        /// is within `maxError` of the curve over it; a straight edge its ends.
        std::vector<Point3> edgePoints(const step::Shell& shell, const step::Shell::Edge& edge, double maxError) {
            const step::Shell::Vertex& start = shell.vertices[edge.start];
            const step::Shell::Vertex& end = shell.vertices[edge.end];
            if (!edge.curve) {
                return {{start.at, start.z}, {end.at, end.z}};
            }
            const Samples flat = sampled(*edge.curve, maxError);
            std::vector<Point3> out;
            out.reserve(flat.points.size());
            if (!edge.cone) {
                for (const Point2d& p : flat.points) {
                    out.push_back({p, start.z});
                }
                // Its ends its vertices exactly, as the curve's may miss them by rounding.
                out.front().at = start.at;
                out.back().at = end.at;
                return out;
            }
            const step::Cone& cone = *edge.cone;
            const auto at = [&](double s) {
                const Point2d p = BRep2d::pointAlong(*edge.curve, s);
                return Point3{p, cone.apex + cone.gradient * (p - cone.centre).magnitude()};
            };
            // Each piece halved while its chord strays from the curve.
            const auto divide = [&](this const auto& self, double s0, const Point3& p0, double s1, const Point3& p1, int depth) -> void {
                const double sm = (s0 + s1) / 2.0;
                const Point3 pm = at(sm);
                if (depth < 30 && (offChord(pm, p0, p1) > maxError || offChord(at((s0 + sm) / 2.0), p0, p1) > maxError ||
                                   offChord(at((sm + s1) / 2.0), p0, p1) > maxError)) {
                    self(s0, p0, sm, pm, depth + 1);
                    self(sm, pm, s1, p1, depth + 1);
                    return;
                }
                out.push_back(p1);
            };
            const std::size_t pieces = flat.points.size() - 1;
            out.push_back(at(0.0));
            for (std::size_t k = 0; k < pieces; ++k) {
                const double s0 = static_cast<double>(k) / static_cast<double>(pieces);
                const double s1 = static_cast<double>(k + 1) / static_cast<double>(pieces);
                const Point3 p0 = out.back();
                divide(s0, p0, s1, at(s1), 0);
            }
            // Its ends its vertices exactly, as the faces at them have them.
            out.front() = {start.at, start.z};
            out.back() = {end.at, end.z};
            return out;
        }

        /// A point of a face in a plane it is mapped from: `u` across, `v` up.
        struct Param {
            double u = 0.0;
            double v = 0.0;
        };

        /// Where a point of that plane lies on the face, and the way out of the solid there.
        struct Placed {
            Point2d at;
            double z = 0.0;
            std::array<double, 3> normal{};
        };

        /// u this close are the same.
        constexpr double sameU = 1e-11;

        /// The region `loops` bound in a face's own plane, as triangles placed on
        /// the face by `place`, facing the way its normals do.  Each loop is a
        /// closed polyline, its last point its first again (or with `period`, u
        /// wrapping round it, the first a period on).  The plane is cut across u
        /// at every corner and at `cuts`, so that between two cuts the region is
        /// bounded by straight edges: between each pair of them, from the bottom,
        /// a trapezoid, and no triangle spans more than the cuts allow.
        void addStrips(const std::vector<std::vector<Param>>& loops, std::vector<double> cuts, std::optional<double> period,
                       const std::function<Placed(double, double)>& place, Mesh& mesh) {
            struct Segment {
                Param a;
                Param b;
                [[nodiscard]] double vAt(double u) const { return a.v + (b.v - a.v) * (u - a.u) / (b.u - a.u); }
            };
            std::vector<Segment> segments;
            const auto addSegment = [&](Param a, Param b) {
                if (b.u < a.u) {
                    std::swap(a, b);
                }
                if (b.u - a.u <= sameU) {
                    return;
                }
                if (period) {
                    const double shift = std::floor(a.u / *period) * *period;
                    a.u -= shift;
                    b.u -= shift;
                    if (b.u > *period + sameU) {
                        const Segment whole{a, b};
                        const double v = whole.vAt(*period);
                        if (*period - a.u > sameU) {
                            segments.push_back({a, {*period, v}});
                        }
                        segments.push_back({{0.0, v}, {b.u - *period, b.v}});
                        return;
                    }
                }
                segments.push_back({a, b});
            };
            for (const auto& loop : loops) {
                for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
                    addSegment(loop[i], loop[i + 1]);
                }
            }
            if (segments.empty()) {
                return;
            }
            for (const Segment& segment : segments) {
                cuts.push_back(segment.a.u);
                cuts.push_back(segment.b.u);
            }
            std::ranges::sort(cuts);
            cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double x, double y) { return y - x <= sameU; }), cuts.end());
            std::ranges::sort(segments, {}, [](const Segment& segment) { return segment.a.u; });
            const auto triangle = [&](const Placed& p, const Placed& q, const Placed& r) {
                const std::array<double, 3> pq{q.at.x() - p.at.x(), q.at.y() - p.at.y(), q.z - p.z};
                const std::array<double, 3> pr{r.at.x() - p.at.x(), r.at.y() - p.at.y(), r.z - p.z};
                const std::array<double, 3> g{pq[1] * pr[2] - pq[2] * pr[1], pq[2] * pr[0] - pq[0] * pr[2], pq[0] * pr[1] - pq[1] * pr[0]};
                if (!(std::hypot(g[0], g[1], g[2]) > 1e-16)) {
                    return;
                }
                double facing = 0.0;
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    facing += g[axis] * (p.normal[axis] + q.normal[axis] + r.normal[axis]);
                }
                const std::uint32_t base = mesh.vertices();
                for (const Placed* corner : {&p, facing >= 0.0 ? &q : &r, facing >= 0.0 ? &r : &q}) {
                    mesh.add(corner->at, corner->z, corner->normal[0], corner->normal[1], corner->normal[2]);
                }
                mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
            };
            std::vector<std::size_t> active;
            std::size_t next = 0;
            for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
                const double ua = cuts[k];
                const double ub = cuts[k + 1];
                const double um = (ua + ub) / 2.0;
                while (next < segments.size() && segments[next].a.u < um) {
                    active.push_back(next++);
                }
                std::erase_if(active, [&](std::size_t i) { return segments[i].b.u <= um; });
                std::vector<std::size_t> crossing = active;
                std::ranges::sort(crossing, {}, [&](std::size_t i) { return segments[i].vAt(um); });
                for (std::size_t j = 0; j + 1 < crossing.size(); j += 2) {
                    const Segment& low = segments[crossing[j]];
                    const Segment& high = segments[crossing[j + 1]];
                    const Placed p = place(ua, low.vAt(ua));
                    const Placed q = place(ub, low.vAt(ub));
                    const Placed r = place(ub, high.vAt(ub));
                    const Placed t = place(ua, high.vAt(ua));
                    triangle(p, q, r);
                    triangle(p, r, t);
                }
            }
        }

        /// A point of a face's loop: where it lies in the face's plane, and where
        /// the edge it is on puts it, which the face beside shares.
        struct Node {
            Param p;
            Point3 at;
        };

        /// For a face straight along v (bending along u only): how far a point
        /// lies from it, and how far its triangles may.
        struct Straight {
            std::function<double(const Point3&)> off;
            double maxError = 0.0;
        };

        /// The region `loops` bound in a face's own plane (each loop closed, its
        /// first point not repeated; with `period`, u wrapping round it), as
        /// triangles placed on the face by `place`, facing the way its normals
        /// do.  Its loops' points are its triangles' corners on its boundary,
        /// where they are, and nothing else is: so it meets the faces beside
        /// it edge for edge.  Inside, points `spacing` apart in u (`scale` the
        /// length of a unit of u) and as far apart in v keep each triangle
        /// within one such step of u.  A closed side's two loops round it are
        /// joined by a seam between corners of theirs.  With `straight`, first
        /// by a sweep up u of its loops' points alone, each triangle checked
        /// against the face (its middle, and the middle of each side across
        /// it); where any strays, as above.  False, with nothing added, where
        /// the region does not come out whole.
        bool addMapped(std::vector<std::vector<Node>> loops, std::optional<double> period, double scale, double spacing,
                       const std::function<Placed(double, double)>& place, Mesh& mesh, const Straight* straight = nullptr) {
            for (auto& loop : loops) {
                std::vector<Node> kept;
                for (const Node& n : loop) {
                    if (kept.empty() || std::abs(n.p.u - kept.back().p.u) > sameU || std::abs(n.p.v - kept.back().p.v) > 1e-12) {
                        kept.push_back(n);
                    }
                }
                while (kept.size() > 1 && std::abs(kept.front().p.u - kept.back().p.u) <= sameU && std::abs(kept.front().p.v - kept.back().p.v) <= 1e-12) {
                    kept.pop_back();
                }
                loop = std::move(kept);
            }
            std::erase_if(loops, [](const std::vector<Node>& loop) { return loop.size() < 3 && loop.size() != 2; });
            if (loops.empty()) {
                return false;
            }
            if (period) {
                const double P = *period;
                std::vector<std::size_t> round;
                std::vector<int> winds;
                for (std::size_t i = 0; i < loops.size(); ++i) {
                    const int wind = static_cast<int>(std::lround((loops[i].back().p.u - loops[i].front().p.u) / P));
                    winds.push_back(wind);
                    if (wind != 0) {
                        round.push_back(i);
                    }
                }
                if (!round.empty()) {
                    if (round.size() != 2 || winds[round[0]] + winds[round[1]] != 0 || std::abs(winds[round[0]]) != 1) {
                        return false;
                    }
                    const std::vector<Node>& a = loops[round[0]];
                    const std::vector<Node>& b = loops[round[1]];
                    const double wa = winds[round[0]] * P;
                    const double u0 = a.front().p.u;
                    const auto wrapped = [&](double u) { return u - std::floor((u - u0) / P) * P; };
                    std::size_t j = 0;
                    double best = std::numeric_limits<double>::infinity();
                    for (std::size_t k = 0; k < b.size(); ++k) {
                        const double d = wrapped(b[k].p.u) - u0;
                        const double gap = std::min(d, P - d);
                        if (gap < best) {
                            best = gap;
                            j = k;
                        }
                    }
                    std::vector<Node> joined(a.begin(), a.end());
                    Node seam = a.front();
                    seam.p.u += wa;
                    joined.push_back(seam);
                    // Round b from its corner j, unrolled, starting by the seam's far end.
                    const double shift = std::round((u0 + wa - b[j].p.u) / P) * P;
                    double previous = b[j].p.u;
                    for (std::size_t m = 0; m <= b.size(); ++m) {
                        Node n = b[(j + m) % b.size()];
                        if (m > 0) {
                            n.p.u += std::round((previous - n.p.u) / P) * P;
                            // Across b's own end, carry on round.
                            const double step = n.p.u - previous;
                            if (std::abs(step) > P / 2.0) {
                                n.p.u -= std::round(step / P) * P;
                            }
                        }
                        previous = n.p.u;
                        Node placed = n;
                        placed.p.u += shift;
                        joined.push_back(placed);
                    }
                    // b's unrolled run must come back by its winding: then the
                    // last is b's corner j again, by the seam's near end.
                    if (std::abs(joined.back().p.u - (b[j].p.u + shift) - winds[round[1]] * P) > 1e-6) {
                        return false;
                    }
                    std::vector<std::vector<Node>> rest;
                    for (std::size_t i = 0; i < loops.size(); ++i) {
                        if (i != round[0] && i != round[1]) {
                            // Shifted to lie between the seam's two ends.
                            double mid = 0.0;
                            for (const Node& n : loops[i]) {
                                mid += n.p.u;
                            }
                            mid /= static_cast<double>(loops[i].size());
                            const double by = std::floor((mid - std::min(u0, u0 + wa)) / P) * P;
                            for (Node& n : loops[i]) {
                                n.p.u -= by;
                            }
                            rest.push_back(std::move(loops[i]));
                        }
                    }
                    loops = {std::move(joined)};
                    std::ranges::move(rest, std::back_inserter(loops));
                }
            }
            // Laid out at a scale where u and v measure alike, the outer loop
            // turning anticlockwise and the rest clockwise.
            std::vector<std::vector<Point2d>> plane;
            std::vector<double> areas;
            std::size_t outer = 0;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                if (loops[i].size() < 3) {
                    return false;
                }
                std::vector<Point2d>& points = plane.emplace_back();
                for (const Node& n : loops[i]) {
                    points.emplace_back(n.p.u * scale, n.p.v);
                }
                areas.push_back(signedArea(points));
                if (std::abs(areas[i]) > std::abs(areas[outer])) {
                    outer = i;
                }
            }
            double region = 0.0;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                if ((i == outer) != (areas[i] > 0.0)) {
                    std::ranges::reverse(plane[i]);
                    std::ranges::reverse(loops[i]);
                }
                region += i == outer ? std::abs(areas[i]) : -std::abs(areas[i]);
            }
            if (!(region > 0.0)) {
                return false;
            }
            std::vector<Node> nodes;
            for (const auto& loop : loops) {
                nodes.insert(nodes.end(), loop.begin(), loop.end());
            }
            std::vector<Point2d> points;
            std::vector<std::array<std::uint32_t, 3>> triangles;
            if (straight) {
                // Turned (not mirrored) to sweep up u.
                std::vector<std::vector<Point2d>> turned;
                std::vector<std::pair<std::uint32_t, std::uint32_t>> sides;
                for (const auto& loop : plane) {
                    auto& out = turned.emplace_back();
                    const auto first = static_cast<std::uint32_t>(points.size());
                    for (std::size_t i = 0; i < loop.size(); ++i) {
                        out.emplace_back(-loop[i].y(), loop[i].x());
                        points.push_back(loop[i]);
                        const auto k = static_cast<std::uint32_t>(first + i);
                        const std::uint32_t next = i + 1 < loop.size() ? k + 1 : first;
                        sides.emplace_back(std::min(k, next), std::max(k, next));
                    }
                }
                std::ranges::sort(sides);
                triangles = triangulated(turned);
                // Covering the region once, none of them flat (three corners in
                // a line), and each side of the loops kept.
                double covered = 0.0;
                double sizes = 0.0;
                bool flat = false;
                for (const auto& [a, b, c] : triangles) {
                    const double twice = (points[b].x() - points[a].x()) * (points[c].y() - points[a].y()) - (points[c].x() - points[a].x()) * (points[b].y() - points[a].y());
                    flat = flat || !(std::abs(twice) > 1e-15 * region);
                    covered += twice / 2.0;
                    sizes += std::abs(twice) / 2.0;
                }
                bool holds = !flat && std::abs(covered - region) <= 1e-9 * region && std::abs(sizes - region) <= 1e-9 * region && keepsSides(sides, triangles);
                const double limit = straight->maxError * (1.0 + 1e-6) + 1e-12;
                std::vector<double> cornerOff(nodes.size(), -1.0);
                const auto offAt = [&](std::uint32_t k) {
                    if (cornerOff[k] < 0.0) {
                        cornerOff[k] = straight->off(nodes[k].at);
                    }
                    return cornerOff[k];
                };
                // Whether the middle of `corners` lies within the allowed
                // distance (more only as they lie off the face).
                const auto near = [&](std::initializer_list<std::uint32_t> corners) {
                    Point2d at(0.0, 0.0);
                    double z = 0.0;
                    double most = 0.0;
                    for (const std::uint32_t k : corners) {
                        at += nodes[k].at.at;
                        z += nodes[k].at.z;
                        most = std::max(most, offAt(k));
                    }
                    const double n = static_cast<double>(corners.size());
                    return straight->off(Point3{at / n, z / n}) <= limit + most;
                };
                for (std::size_t t = 0; holds && t < triangles.size(); ++t) {
                    const auto [a, b, c] = triangles[t];
                    holds = near({a, b, c});
                    for (const auto& [i, j] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
                        if (holds && i < j && !std::ranges::binary_search(sides, std::pair{i, j})) {
                            holds = near({i, j});
                        }
                    }
                }
                if (!holds) {
                    points.clear();
                    triangles.clear();
                }
            }
            if (triangles.empty()) {
                ConstrainedTriangulation cdt(plane);
                // Points inside, on a grid.
                double h = spacing * scale;
                double low = std::numeric_limits<double>::infinity();
                double high = -low;
                double left = low;
                double right = -low;
                for (const auto& loop : plane) {
                    for (const Point2d& q : loop) {
                        low = std::min(low, q.y());
                        high = std::max(high, q.y());
                        left = std::min(left, q.x());
                        right = std::max(right, q.x());
                    }
                }
                if (h > 0.0 && std::isfinite(h)) {
                    constexpr double most = 40000.0;
                    while (((right - left) / h + 1.0) * ((high - low) / h + 1.0) > most) {
                        h *= 2.0;
                    }
                    // Each row of the grid where it lies inside the loops, kept
                    // 0.3 of a step off them, along it and across it.
                    const double margin = 0.3 * h;
                    const double near = 1e-9 * std::max({1.0, right - left, high - low});
                    for (double y = low + h / 2.0; y < high; y += h) {
                        std::vector<double> crossings;
                        std::vector<std::pair<Point2d, Point2d>> close;
                        for (const auto& loop : plane) {
                            for (std::size_t i = 0; i < loop.size(); ++i) {
                                const Point2d& a = loop[i];
                                const Point2d& b = loop[(i + 1) % loop.size()];
                                if ((a.y() > y) != (b.y() > y)) {
                                    crossings.push_back(a.x() + (b.x() - a.x()) * (y - a.y()) / (b.y() - a.y()));
                                }
                                if (std::min(a.y(), b.y()) < y + margin && std::max(a.y(), b.y()) > y - margin) {
                                    close.emplace_back(a, b);
                                }
                            }
                        }
                        std::ranges::sort(crossings);
                        for (std::size_t k = 0; k + 1 < crossings.size(); k += 2) {
                            for (double x = left + h / 2.0; x < crossings[k + 1] - margin; x += h) {
                                if (x <= crossings[k] + margin) {
                                    continue;
                                }
                                const Point2d q(x, y);
                                const bool clear = std::ranges::none_of(close, [&](const std::pair<Point2d, Point2d>& segment) {
                                    const double dx = segment.second.x() - segment.first.x();
                                    const double dy = segment.second.y() - segment.first.y();
                                    const double length2 = dx * dx + dy * dy;
                                    const double t = length2 > 0.0 ? std::clamp(((x - segment.first.x()) * dx + (y - segment.first.y()) * dy) / length2, 0.0, 1.0) : 0.0;
                                    return std::hypot(x - segment.first.x() - dx * t, y - segment.first.y() - dy * t) < margin;
                                });
                                if (clear) {
                                    (void)cdt.insert(q, near);
                                }
                            }
                        }
                    }
                }
                points = cdt.points();
                for (const auto& triangle : cdt.triangles()) {
                    triangles.push_back(triangle.corners);
                }
            }
            double covered = 0.0;
            for (const auto& [a, b, c] : triangles) {
                covered += ((points[b].x() - points[a].x()) * (points[c].y() - points[a].y()) - (points[c].x() - points[a].x()) * (points[b].y() - points[a].y())) / 2.0;
            }
            if (std::abs(covered - region) > 1e-9 * region + 1e-15) {
                return false;
            }
            const auto placed = [&](std::uint32_t k) {
                const Point2d& q = points[k];
                Placed out = place(q.x() / scale, q.y());
                if (k < nodes.size()) {
                    out = place(nodes[k].p.u, nodes[k].p.v);
                    out.at = nodes[k].at.at;
                    out.z = nodes[k].at.z;
                }
                return out;
            };
            // The triangles turn in the plane as the loops do, and so all one
            // way on the face, the way out of the solid as its normals have it
            // over the whole face (one that lies all but flat, as where
            // points inside line up on the cone toward its point, takes the
            // same turn as the rest).
            std::vector<std::array<Placed, 3>> corners;
            double facing = 0.0;
            for (const auto& [ta, tb, tc] : triangles) {
                const std::array<Placed, 3> t{placed(ta), placed(tb), placed(tc)};
                const std::array<double, 3> pq{t[1].at.x() - t[0].at.x(), t[1].at.y() - t[0].at.y(), t[1].z - t[0].z};
                const std::array<double, 3> pr{t[2].at.x() - t[0].at.x(), t[2].at.y() - t[0].at.y(), t[2].z - t[0].z};
                const std::array<double, 3> g{pq[1] * pr[2] - pq[2] * pr[1], pq[2] * pr[0] - pq[0] * pr[2], pq[0] * pr[1] - pq[1] * pr[0]};
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    facing += g[axis] * (t[0].normal[axis] + t[1].normal[axis] + t[2].normal[axis]);
                }
                corners.push_back(t);
            }
            for (const auto& t : corners) {
                const std::uint32_t base = mesh.vertices();
                for (const std::size_t k : {std::size_t{0}, facing >= 0.0 ? std::size_t{1} : std::size_t{2}, facing >= 0.0 ? std::size_t{2} : std::size_t{1}}) {
                    mesh.add(t[k].at, t[k].z, t[k].normal[0], t[k].normal[1], t[k].normal[2]);
                }
                mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
            }
            return true;
        }

        /// A side a countersink has cut: the region its loops bound in the plane
        /// of the distance along its curve and the height, in strips no wider
        /// than its curve's pieces.
        void addTrimmedSide(const step::Shell::Face& face, const std::vector<std::vector<std::vector<Point3>>>& loops, double maxError, Mesh& mesh) {
            const Edge& side = *face.side;
            const bool closed = (BRep2d::startPoint(side) - BRep2d::endPoint(side)).magnitude() <= 1e-9;
            std::vector<std::vector<Param>> plane;
            std::vector<std::vector<Node>> nodes;
            for (const auto& loop : loops) {
                std::vector<Param>& out = plane.emplace_back();
                nodes.emplace_back();
                for (const auto& points : loop) {
                    for (const Point3& p : points) {
                        double u = BRep2d::placeNearest(side, p.at);
                        if (closed && !out.empty()) {
                            u += std::round(out.back().u - u);
                        }
                        out.push_back({u, p.z});
                        nodes.back().push_back({{u, p.z}, p});
                    }
                }
                if (out.empty()) {
                    plane.pop_back();
                    nodes.pop_back();
                    continue;
                }
                Param first = out.front();
                if (closed) {
                    first.u += std::round(out.back().u - first.u);
                }
                out.push_back(first);
            }
            const Samples samples = sampled(side, maxError);
            const std::size_t pieces = samples.points.size() - 1;
            const auto placeOn = [&](double u, double v) {
                const double s = closed ? u - std::floor(u) : std::clamp(u, 0.0, 1.0);
                Vector2d way = BRep2d::runningAt(side, s);
                const double length = way.magnitude();
                way = length > 0.0 ? way * (1.0 / length) : Vector2d(0.0, 0.0);
                return Placed{BRep2d::pointAlong(side, s), v, {way.y(), -way.x(), 0.0}};
            };
            double length = 0.0;
            for (std::size_t k = 0; k < pieces; ++k) {
                length += (samples.points[k + 1] - samples.points[k]).magnitude();
            }
            // Straight up: how far a point lies from the side is how far it
            // lies from its curve, across.
            const Straight straight{[&](const Point3& p) { return (BRep2d::pointAlong(side, BRep2d::placeNearest(side, p.at)) - p.at).magnitude(); },
                                    maxError};
            if (length > 0.0 && addMapped(std::move(nodes), closed ? std::optional(1.0) : std::nullopt, length, 1.0 / static_cast<double>(pieces), placeOn,
                                          mesh, &straight)) {
                return;
            }
            std::vector<double> cuts;
            for (std::size_t k = 0; k <= pieces; ++k) {
                cuts.push_back(static_cast<double>(k) / static_cast<double>(pieces));
            }
            addStrips(plane, std::move(cuts), closed ? std::optional(1.0) : std::nullopt, placeOn, mesh);
        }

        /// A countersink's cone face: the region its loops bound in the plane of
        /// the angle round the axis and the height, in strips of so small an
        /// angle that no chord strays `maxError` from the cone.  The face lies
        /// on one side of the line through the axis parallel to x (StepCuts.hpp),
        /// so its angles run over half a turn; where it comes to a point, each
        /// edge there takes its angle from the rest of it.
        void addConeFace(const step::Shell::Face& face, const std::vector<std::vector<std::vector<Point3>>>& loops, double maxError, Mesh& mesh) {
            const step::Cone& cone = *face.cone;
            double far = 0.0;
            bool upper = true;
            for (const auto& loop : loops) {
                for (const auto& points : loop) {
                    for (const Point3& p : points) {
                        const double dy = p.at.y() - cone.centre.y();
                        if (std::abs(dy) > far) {
                            far = std::abs(dy);
                            upper = dy > 0.0;
                        }
                    }
                }
            }
            // Off the face's side of the line, on it; and on it, at a positive
            // zero, so that the angle there is the end of the face's half turn.
            const auto angle = [&](const Point2d& p) {
                const double dx = p.x() - cone.centre.x();
                const double dy = p.y() - cone.centre.y();
                return upper ? std::atan2(dy > 0.0 ? dy : 0.0, dx) : -std::atan2(dy < 0.0 ? -dy : 0.0, dx);
            };
            constexpr double onAxis = 1e-9;
            double widest = 0.0;
            std::vector<std::vector<Param>> plane;
            std::vector<std::vector<Node>> nodes;
            for (const auto& loop : loops) {
                std::vector<Param>& out = plane.emplace_back();
                nodes.emplace_back();
                for (const auto& points : loop) {
                    std::vector<std::optional<double>> angles;
                    for (const Point3& p : points) {
                        const double r = (p.at - cone.centre).magnitude();
                        widest = std::max(widest, r);
                        angles.push_back(r > onAxis ? std::optional(angle(p.at)) : std::nullopt);
                    }
                    // At the point, the angle of the edge's nearest point off it.
                    for (std::size_t i = 1; i < angles.size(); ++i) {
                        if (!angles[i]) {
                            angles[i] = angles[i - 1];
                        }
                    }
                    for (std::size_t i = angles.size(); i-- > 1;) {
                        if (!angles[i - 1]) {
                            angles[i - 1] = angles[i];
                        }
                    }
                    for (std::size_t i = 0; i < points.size(); ++i) {
                        if (angles[i]) {
                            out.push_back({*angles[i], points[i].z});
                            nodes.back().push_back({{*angles[i], points[i].z}, points[i]});
                        }
                    }
                }
                if (out.empty()) {
                    plane.pop_back();
                    nodes.pop_back();
                    continue;
                }
                out.push_back(out.front());
            }
            const double step = widest > maxError ? 2.0 * std::acos(1.0 - maxError / widest) : std::numbers::pi / 2.0;
            const auto count = static_cast<std::size_t>(std::max(1.0, std::ceil(std::numbers::pi / step)));
            std::vector<double> cuts;
            for (std::size_t k = 0; k <= count; ++k) {
                cuts.push_back((upper ? 0.0 : -std::numbers::pi) + std::numbers::pi * static_cast<double>(k) / static_cast<double>(count));
            }
            const double g = cone.gradient;
            const double norm = std::sqrt(1.0 + g * g);
            const double way = g > 0.0 ? 1.0 : -1.0;
            const auto placeOn = [&](double theta, double z) {
                const double r = std::max(0.0, (z - cone.apex) / g);
                const double c = std::cos(theta);
                const double s = std::sin(theta);
                return Placed{cone.centre + Vector2d(r * c, r * s), z, {-way * g * c / norm, -way * g * s / norm, way / norm}};
            };
            // Straight toward its point: how far a point lies from the cone is
            // how far it lies from the cone's line through the axis and it.
            const Straight straight{[&](const Point3& p) { return std::abs(p.z - cone.apex - g * (p.at - cone.centre).magnitude()) / norm; }, maxError};
            if (widest > 0.0 && addMapped(std::move(nodes), std::nullopt, widest, std::numbers::pi / static_cast<double>(count), placeOn, mesh, &straight)) {
                return;
            }
            addStrips(plane, std::move(cuts), std::nullopt, placeOn, mesh);
        }

        /// The points of a shell's edges, each edge's found once, as
        /// edgePoints() gives them.
        class EdgePoints {
        public:
            EdgePoints(const step::Shell& shell, double maxError) : _shell(shell), _maxError(maxError), _points(shell.edges.size()) {}

            /// Each of `face`'s loops, as its edges' points, the way the loop runs them.
            std::vector<std::vector<std::vector<Point3>>> loopsOf(const step::Shell::Face& face) {
                std::vector<std::vector<std::vector<Point3>>> out;
                for (const auto& loop : face.loops) {
                    auto& points = out.emplace_back();
                    for (const step::Shell::Use& use : loop) {
                        if (!_points[use.edge]) {
                            _points[use.edge] = edgePoints(_shell, _shell.edges[use.edge], _maxError);
                        }
                        std::vector<Point3> run = *_points[use.edge];
                        if (!use.forward) {
                            std::ranges::reverse(run);
                        }
                        points.push_back(std::move(run));
                    }
                }
                return out;
            }

        private:
            const step::Shell& _shell;
            double _maxError = 0.0;
            std::vector<std::optional<std::vector<Point3>>> _points;
        };

        /// Whether a countersink has cut `face`, a side: then it has an edge on
        /// a cone, or flat between its bottom and top.
        bool trimmed(const step::Shell& shell, const step::Shell::Face& face) {
            for (const auto& loop : face.loops) {
                for (const step::Shell::Use& use : loop) {
                    const step::Shell::Edge& edge = shell.edges[use.edge];
                    const double z = shell.vertices[edge.start].z;
                    if (edge.cone || (edge.curve && std::abs(z - face.bottom) > 1e-6 && std::abs(z - face.top) > 1e-6)) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// How long `side` is, measured along 64 chords: for mapping images
        /// along a wall, where a side's every measure must agree.
        double sideLength(const Edge& side) {
            constexpr int steps = 64;
            double out = 0.0;
            for (int k = 0; k < steps; ++k) {
                out += (BRep2d::pointAlong(side, static_cast<double>(k + 1) / steps) - BRep2d::pointAlong(side, static_cast<double>(k) / steps)).magnitude();
            }
            return out;
        }

        /// How far along its wall each of `shell`'s sides starts, for mapping
        /// images along it: 0 for a side no other ends where it starts (or one
        /// of a closed wall's), else as far on as the sides before it reach.
        std::vector<double> wallStarts(const step::Shell& shell) {
            std::vector<double> out(shell.faces.size(), 0.0);
            std::vector<double> lengths(shell.faces.size(), 0.0);
            // The sides starting at each place, a micrometre apart.
            using Cell = std::pair<std::int64_t, std::int64_t>;
            const auto cellOf = [](const Point2d& p) { return Cell{std::llround(p.x() * 1e3), std::llround(p.y() * 1e3)}; };
            std::map<Cell, std::vector<std::size_t>> startingAt;
            std::vector<std::size_t> sides;
            for (std::size_t f = 0; f < shell.faces.size(); ++f) {
                const step::Shell::Face& face = shell.faces[f];
                if (face.side && !face.cone) {
                    sides.push_back(f);
                    lengths[f] = sideLength(*face.side);
                    startingAt[cellOf(BRep2d::startPoint(*face.side))].push_back(f);
                }
            }
            std::vector<std::optional<std::size_t>> next(shell.faces.size());
            std::vector<bool> followed(shell.faces.size(), false);
            for (const std::size_t a : sides) {
                const step::Shell::Face& face = shell.faces[a];
                const Point2d end = BRep2d::endPoint(*face.side);
                const Cell cell = cellOf(end);
                for (std::int64_t dx = -1; dx <= 1 && !next[a]; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1 && !next[a]; ++dy) {
                        const auto found = startingAt.find(Cell{cell.first + dx, cell.second + dy});
                        if (found == startingAt.end()) {
                            continue;
                        }
                        for (const std::size_t b : found->second) {
                            const step::Shell::Face& other = shell.faces[b];
                            if (b != a && !followed[b] && (BRep2d::startPoint(*other.side) - end).magnitude() <= 1e-6 && other.bottom < face.top &&
                                face.bottom < other.top) {
                                next[a] = b;
                                followed[b] = true;
                                break;
                            }
                        }
                    }
                }
            }
            std::vector<bool> placed(shell.faces.size(), false);
            const auto walk = [&](std::size_t f) {
                double along = 0.0;
                while (!placed[f]) {
                    placed[f] = true;
                    out[f] = along;
                    along += lengths[f];
                    if (!next[f]) {
                        break;
                    }
                    f = *next[f];
                }
            };
            for (const std::size_t f : sides) {
                if (!followed[f]) {
                    walk(f);
                }
            }
            for (const std::size_t f : sides) {
                walk(f);
            }
            return out;
        }

        /// A side `face` of `shell` as the band between the points its loop's
        /// edges along its bottom and its top have (`edgeSamples` gives them, as
        /// the flat faces beside it have them), zipped together in the order
        /// they lie along its curve with no point added, mapped from `along`
        /// millimetres along its wall.  Where an edge along
        /// one is split where others meet it, as where a barrel meets a land,
        /// the side then has each point the face beside it has, closed.  False,
        /// with nothing added, for a side that is not one such band: closed
        /// round, or with more than one loop.
        template <typename EdgeSamples>
        bool addBand(const step::Shell& shell, const step::Shell::Face& face, EdgeSamples& edgeSamples, Mesh& mesh, double along) {
            const Edge& side = *face.side;
            if (face.loops.size() != 1 || (BRep2d::startPoint(side) - BRep2d::endPoint(side)).magnitude() <= 1e-9) {
                return false;
            }
            struct Along {
                double u = 0.0;
                Point2d at;
            };
            std::vector<Along> bottom;
            std::vector<Along> top;
            for (const step::Shell::Use& use : face.loops.front()) {
                const auto* samples = edgeSamples(use.edge);
                if (!samples) {
                    continue;  // straight up
                }
                const double z = shell.vertices[shell.edges[use.edge].start].z;
                const bool atBottom = std::abs(z - face.bottom) <= 1e-9;
                if (!atBottom && std::abs(z - face.top) > 1e-9) {
                    return false;
                }
                for (const Point2d& p : samples->points) {
                    (atBottom ? bottom : top).push_back({BRep2d::placeNearest(side, p), p});
                }
            }
            for (auto* chain : {&bottom, &top}) {
                std::ranges::sort(*chain, {}, &Along::u);
                chain->erase(std::unique(chain->begin(), chain->end(), [](const Along& a, const Along& b) { return a.at == b.at; }), chain->end());
            }
            if (bottom.size() < 2 || top.size() < 2) {
                return false;
            }
            // Where an edge straight up at either end is split, as where a raised
            // pad steps up from its land, the heights it is split at.
            std::vector<double> left;
            std::vector<double> right;
            for (const step::Shell::Use& use : face.loops.front()) {
                const step::Shell::Edge& edge = shell.edges[use.edge];
                if (edge.curve) {
                    continue;
                }
                for (const std::size_t v : {edge.start, edge.end}) {
                    const step::Shell::Vertex& vertex = shell.vertices[v];
                    if (vertex.z > face.bottom + 1e-9 && vertex.z < face.top - 1e-9) {
                        ((vertex.at - bottom.front().at).magnitude() <= (vertex.at - bottom.back().at).magnitude() ? left : right).push_back(vertex.z);
                    }
                }
            }
            for (auto* heights : {&left, &right}) {
                std::ranges::sort(*heights);
                heights->erase(std::unique(heights->begin(), heights->end()), heights->end());
            }
            struct Corner {
                Along along;
                double z = 0.0;
            };
            std::vector<std::array<Corner, 3>> triangles;
            // As addSide() turns its quads: bottom then top, the way the curve runs.
            std::size_t i = 0;
            std::size_t j = 0;
            while (i + 1 < bottom.size() || j + 1 < top.size()) {
                const bool advanceBottom = j + 1 >= top.size() || (i + 1 < bottom.size() && bottom[i + 1].u <= top[j + 1].u);
                if (advanceBottom) {
                    triangles.push_back({Corner{bottom[i], face.bottom}, Corner{bottom[i + 1], face.bottom}, Corner{top[j], face.top}});
                    ++i;
                } else {
                    triangles.push_back({Corner{bottom[i], face.bottom}, Corner{top[j + 1], face.top}, Corner{top[j], face.top}});
                    ++j;
                }
            }
            // The first triangle runs (bottom, x, top) at the start, the last
            // (x, bottom, top) at the end: each fanned from x up its end's heights.
            const auto fanned = [&](const std::array<Corner, 3>& t, std::size_t low, std::size_t high, const std::vector<double>& heights, bool atStart) {
                std::vector<std::array<Corner, 3>> out;
                std::vector<Corner> up{t[low]};
                for (const double z : heights) {
                    up.push_back({t[low].along, z});
                }
                up.push_back(t[high]);
                const Corner& x = t[3 - low - high];
                for (std::size_t k = 0; k + 1 < up.size(); ++k) {
                    out.push_back(atStart ? std::array<Corner, 3>{up[k], x, up[k + 1]} : std::array<Corner, 3>{x, up[k], up[k + 1]});
                }
                return out;
            };
            if (!right.empty()) {
                const std::array<Corner, 3> last = triangles.back();
                triangles.pop_back();
                // (x, bottom, top) turned round from whichever way the zip ended.
                const std::size_t low = last[0].along.at == bottom.back().at && last[0].z == face.bottom ? 0 : 1;
                std::ranges::copy(fanned(last, low, low + 1, right, false), std::back_inserter(triangles));
            }
            if (!left.empty()) {
                const std::array<Corner, 3> first = triangles.front();
                triangles.erase(triangles.begin());
                const auto fan = fanned(first, 0, 2, left, true);
                triangles.insert(triangles.begin(), fan.begin(), fan.end());
            }
            const double sideLong = sideLength(side);
            for (const auto& t : triangles) {
                const std::uint32_t base = mesh.vertices();
                for (const Corner& c : t) {
                    Vector2d way = BRep2d::runningAt(side, std::clamp(c.along.u, 0.0, 1.0));
                    const double length = way.magnitude();
                    way = length > 1e-12 ? way * (1.0 / length) : Vector2d(0.0, 0.0);
                    mesh.add(c.along.at, c.z, way.y(), -way.x(), 0.0, along + std::clamp(c.along.u, 0.0, 1.0) * sideLong, -c.z);
                }
                mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
            }
            return true;
        }

        /// `shell`'s faces: each flat one from its edges, each side the curve it
        /// sweeps (or what a countersink has left of it), and each of a
        /// countersink's cone faces on its cone.
        void addShell(const step::Shell& shell, double maxError, Mesh& mesh) {
            std::vector<std::optional<Samples>> edges(shell.edges.size());
            const auto edgeSamples = [&](std::size_t e) -> const Samples* {
                if (!shell.edges[e].curve) {
                    return nullptr;
                }
                if (!edges[e]) {
                    // From its start vertex to its end exactly, as the curve's
                    // own ends may miss them by rounding, and the faces either
                    // side then share its points.
                    edges[e] = sampled(*shell.edges[e].curve, maxError);
                    edges[e]->points.front() = shell.vertices[shell.edges[e].start].at;
                    edges[e]->points.back() = shell.vertices[shell.edges[e].end].at;
                }
                return &*edges[e];
            };
            EdgePoints cutEdges(shell, maxError);
            const std::vector<double> starts = wallStarts(shell);
            for (std::size_t f = 0; f < shell.faces.size(); ++f) {
                const step::Shell::Face& face = shell.faces[f];
                if (face.cone) {
                    addConeFace(face, cutEdges.loopsOf(face), maxError, mesh);
                    continue;
                }
                if (face.side && trimmed(shell, face)) {
                    addTrimmedSide(face, cutEdges.loopsOf(face), maxError, mesh);
                    continue;
                }
                if (face.side) {
                    if (!addBand(shell, face, edgeSamples, mesh, starts[f])) {
                        double along = starts[f];
                        addSide(sampled(*face.side, maxError), face.bottom, face.top, mesh, along);
                    }
                    continue;
                }
                std::vector<std::vector<Point2d>> loops;
                for (const auto& loop : face.loops) {
                    std::vector<Point2d>& points = loops.emplace_back();
                    for (const step::Shell::Use& use : loop) {
                        const Samples* samples = edgeSamples(use.edge);
                        if (!samples) {
                            continue;
                        }
                        if (use.forward) {
                            points.insert(points.end(), samples->points.begin(), samples->points.end() - 1);
                        } else {
                            points.insert(points.end(), samples->points.rbegin(), samples->points.rend() - 1);
                        }
                    }
                }
                addFlat(std::move(loops), face.bottom, face.up, mesh);
            }
        }

        /// `part`'s solids, with `sinks` cut from them, as the STEP file has them:
        /// each solid meshed apart, side by side, and the meshes then joined in
        /// order (a solid's mesh adds to the others, never looking at them).
        Mesh meshOf(const step::Part& part, const std::vector<step::Countersink>& sinks, double maxError, std::vector<std::size_t>* uncut) {
            const std::vector<step::Solid> solids = step::solidsOf(part, sinks, uncut);
            std::vector<Mesh> meshes(solids.size());
            threadPool().forEach(solids.size(), [&](std::size_t i) {
                if (const auto* shell = std::get_if<step::Shell>(&solids[i])) {
                    addShell(*shell, maxError, meshes[i]);
                } else {
                    addPrism(std::get<step::Prism>(solids[i]), maxError, meshes[i]);
                }
            });
            if (meshes.size() == 1) {
                return std::move(meshes.front());
            }
            Mesh mesh;
            std::size_t positions = 0;
            std::size_t indices = 0;
            for (const Mesh& each : meshes) {
                positions += each.positions.size();
                indices += each.indices.size();
            }
            mesh.positions.reserve(positions);
            mesh.normals.reserve(positions);
            mesh.uvs.reserve(positions / 3 * 2);
            mesh.indices.reserve(indices);
            for (const Mesh& each : meshes) {
                const std::uint32_t first = mesh.vertices();
                mesh.positions.insert(mesh.positions.end(), each.positions.begin(), each.positions.end());
                mesh.normals.insert(mesh.normals.end(), each.normals.begin(), each.normals.end());
                mesh.uvs.insert(mesh.uvs.end(), each.uvs.begin(), each.uvs.end());
                for (const std::uint32_t index : each.indices) {
                    mesh.indices.push_back(first + index);
                }
            }
            return mesh;
        }

        // --- textures ---------------------------------------------------------------

        /// An image to put in the file, and its MIME type.
        struct EmbeddedImage {
            std::string bytes;
            std::string mime;
        };

        /// A colour image (albedo, diffuse, specular) as glTF takes one, in
        /// sRGB: a JPEG as it is, a PNG decoded to sRGB and encoded again.
        Result<EmbeddedImage> colourImage(const std::filesystem::path& file) {
            auto data = imageFile(file);
            if (!data) {
                return std::unexpected(data.error());
            }
            if (data->jpeg) {
                return EmbeddedImage{std::move(data->bytes), "image/jpeg"};
            }
            auto decoded = decodedImage(file);
            if (!decoded) {
                return std::unexpected(decoded.error());
            }
            auto png = pngOf(*decoded);
            if (!png) {
                return std::unexpected(png.error());
            }
            return EmbeddedImage{std::move(*png), "image/png"};
        }

        /// Channel `c` of `image`, from 0 to 1, at `fx` across and `fy` down one
        /// copy of it (each from 0 to 1, wrapping round), between its pixels.
        double channelAt(const Rgba8& image, std::size_t c, double fx, double fy) {
            const double px = fx * image.width - 0.5;
            const double py = fy * image.height - 0.5;
            const double x0 = std::floor(px);
            const double y0 = std::floor(py);
            const double tx = px - x0;
            const double ty = py - y0;
            const auto x = static_cast<std::int64_t>(x0);
            const auto y = static_cast<std::int64_t>(y0);
            const double top = image.at(x, y, c) * (1.0 - tx) + image.at(x + 1, y, c) * tx;
            const double bottom = image.at(x, y + 1, c) * (1.0 - tx) + image.at(x + 1, y + 1, c) * tx;
            return (top * (1.0 - ty) + bottom * ty) / 255.0;
        }

        /// The size of an image made from images or fields of these sizes:
        /// the largest of each way.
        std::pair<std::uint32_t, std::uint32_t> sizeOf(std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> sizes) {
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            for (const auto& [w, h] : sizes) {
                width = std::max(width, w);
                height = std::max(height, h);
            }
            return {width, height};
        }

        std::pair<std::uint32_t, std::uint32_t> sizeOf(const Field* field) { return field ? std::pair{field->width, field->height} : std::pair{0u, 0u}; }

        std::uint8_t byteOf(double value) { return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0)); }

        /// An image's first channel, from 0 to 1.
        Result<Field> firstChannel(const std::filesystem::path& file) {
            auto image = decodedImage(file);
            if (!image) {
                return std::unexpected(image.error());
            }
            Field out;
            out.width = image->width;
            out.height = image->height;
            out.values.resize(static_cast<std::size_t>(out.width) * out.height);
            for (std::size_t i = 0; i < out.values.size(); ++i) {
                out.values[i] = image->pixels[i * 4] / 255.0;
            }
            return out;
        }

        /// glTF's image of roughness (green) and metallic (blue); 1 where
        /// either is not given.
        Result<EmbeddedImage> metallicRoughnessImage(const Field* roughness, const Field* metallic) {
            Rgba8 out;
            std::tie(out.width, out.height) = sizeOf({sizeOf(roughness), sizeOf(metallic)});
            out.pixels.resize(static_cast<std::size_t>(out.width) * out.height * 4);
            for (std::uint32_t y = 0; y < out.height; ++y) {
                for (std::uint32_t x = 0; x < out.width; ++x) {
                    const double fx = (x + 0.5) / out.width;
                    const double fy = (y + 0.5) / out.height;
                    std::uint8_t* pixel = &out.pixels[(static_cast<std::size_t>(y) * out.width + x) * 4];
                    pixel[0] = 255;
                    pixel[1] = roughness ? byteOf(roughness->sample(fx, fy)) : 255;
                    pixel[2] = metallic ? byteOf(metallic->sample(fx, fy)) : 255;
                    pixel[3] = 255;
                }
            }
            auto png = pngOf(out);
            if (!png) {
                return std::unexpected(png.error());
            }
            return EmbeddedImage{std::move(*png), "image/png"};
        }

        /// glTF's normal image: `normal`'s as it is, or with the slopes of
        /// `heights` (in millimetres, one copy reaching `size` millimetres
        /// each way) worked into it, or those slopes alone.
        Result<EmbeddedImage> normalImage(const std::optional<std::filesystem::path>& normal, const Field* heights, double size) {
            if (normal && !heights) {
                auto data = imageFile(*normal);
                if (!data) {
                    return std::unexpected(data.error());
                }
                return EmbeddedImage{std::move(data->bytes), data->jpeg ? "image/jpeg" : "image/png"};
            }
            std::optional<Rgba8> given;
            if (normal) {
                auto decoded = decodedImage(*normal);
                if (!decoded) {
                    return std::unexpected(decoded.error());
                }
                given = std::move(*decoded);
            }
            Rgba8 out;
            std::tie(out.width, out.height) = sizeOf({sizeOf(heights), given ? std::pair{given->width, given->height} : std::pair{0u, 0u}});
            out.pixels.resize(static_cast<std::size_t>(out.width) * out.height * 4);
            // The heights' points apart, across and down, as parts of a copy.
            const double dx = 1.0 / heights->width;
            const double dy = 1.0 / heights->height;
            for (std::uint32_t y = 0; y < out.height; ++y) {
                for (std::uint32_t x = 0; x < out.width; ++x) {
                    const double fx = (x + 0.5) / out.width;
                    const double fy = (y + 0.5) / out.height;
                    // Slopes across (x) and down the image (−y), height over distance.
                    const double across = (heights->sample(fx + dx, fy) - heights->sample(fx - dx, fy)) / (2.0 * dx * size);
                    const double down = (heights->sample(fx, fy + dy) - heights->sample(fx, fy - dy)) / (2.0 * dy * size);
                    Vector3d n{-across, down, 1.0};
                    n = n * (1.0 / n.magnitude());
                    if (given) {
                        const double gx = channelAt(*given, 0, fx, fy) * 2.0 - 1.0;
                        const double gy = channelAt(*given, 1, fx, fy) * 2.0 - 1.0;
                        const double gz = channelAt(*given, 2, fx, fy) * 2.0 - 1.0;
                        n = Vector3d{gx + n.x(), gy + n.y(), gz};
                        const double length = n.magnitude();
                        n = length > 0.0 ? n * (1.0 / length) : Vector3d{0.0, 0.0, 1.0};
                    }
                    std::uint8_t* pixel = &out.pixels[(static_cast<std::size_t>(y) * out.width + x) * 4];
                    pixel[0] = byteOf(n.x() * 0.5 + 0.5);
                    pixel[1] = byteOf(n.y() * 0.5 + 0.5);
                    pixel[2] = byteOf(n.z() * 0.5 + 0.5);
                    pixel[3] = 255;
                }
            }
            auto png = pngOf(out);
            if (!png) {
                return std::unexpected(png.error());
            }
            return EmbeddedImage{std::move(*png), "image/png"};
        }

        /// What the generated images kept in a cache directory are made by:
        /// change it whenever how they are made changes, so that those kept
        /// by an earlier version are made again rather than read.
        constexpr std::string_view generatedImagesVersion = "1";

        /// 64-bit FNV-1a of `text`: names a kept image.
        std::uint64_t fnv1a(std::string_view text) {
            std::uint64_t hash = 14695981039346656037ull;
            for (const char c : text) {
                hash ^= static_cast<unsigned char>(c);
                hash *= 1099511628211ull;
            }
            return hash;
        }

        /// Where `key`'s image is kept in `cache`, less the extension: named
        /// for it and the version that made it, which its key file holds.
        std::pair<std::filesystem::path, std::string> keptAt(const std::filesystem::path& cache, const std::string& key) {
            std::string versioned = std::format("{}\n{}", generatedImagesVersion, key);
            return {cache / std::format("{:016x}", fnv1a(versioned)), std::move(versioned)};
        }

        /// An image made from a surface's numbers alone, by `make`: the same
        /// every time, so made once for each `key` and kept for later exports,
        /// in this process and, given a `cache` directory (created if missing),
        /// there, for later ones.  Failing to keep one there is no error.
        Result<EmbeddedImage> generatedImage(const std::string& key, const std::function<Result<EmbeddedImage>()>& make,
                                             const std::filesystem::path* cache) {
            static std::mutex lock;
            static std::map<std::string, EmbeddedImage> made;
            {
                const std::lock_guard guard(lock);
                if (const auto found = made.find(key); found != made.end()) {
                    return found->second;
                }
            }
            std::optional<std::string> kept = cache ? cachedImage(*cache, key) : std::nullopt;
            Result<EmbeddedImage> image = kept ? Result<EmbeddedImage>(EmbeddedImage{std::move(*kept), "image/png"}) : make();
            if (image && cache && !kept && image->mime == "image/png") {
                (void)keepImage(*cache, key, image->bytes);
            }
            if (image) {
                const std::lock_guard guard(lock);
                made.emplace(key, *image);
            }
            return image;
        }

        /// What tells `surface`'s images apart, one copy `size` across.
        std::string surfaceKey(const Surface& surface, double size) {
            return std::format("surface={} {} {} {} {}\n", surface.pattern == Surface::Pattern::Weave ? "weave" : "noise", surface.featureSize, surface.bumpHeight,
                               surface.roughnessVariation, size);
        }

        /// Whether `textures` makes its roughness from its surface: where it
        /// gives no roughness image, and its surface's roughness strays.
        bool madeRoughness(const step::Textures& textures) {
            return textures.surface && !textures.roughness && textures.surface->roughnessVariation > 0.0;
        }

        /// Whether `textures` makes bumps from its surface: where it gives no
        /// normal or height image, and its surface's bumps stand up.
        bool madeBumps(const step::Textures& textures) {
            return textures.surface && !textures.normal && !textures.height && textures.surface->bumpHeight > 0.0;
        }

        /// What tells textures apart, for sharing materials.
        std::string textureKey(const step::Part& part) {
            if (!part.textures) {
                return {};
            }
            const step::Textures& t = *part.textures;
            std::string out;
            for (const auto& [tag, file] : {std::pair{"a", &t.albedo}, std::pair{"r", &t.roughness}, std::pair{"m", &t.metallic}, std::pair{"n", &t.normal},
                                            std::pair{"h", &t.height}, std::pair{"s", &t.specular}}) {
                if (*file) {
                    out += std::format("{}={}\n", tag, (*file)->generic_string());
                }
            }
            // A height image's slopes depend on its size, as a surface's
            // images do.
            if (t.height) {
                out += std::format("size={}\n", t.size);
            }
            if (t.surface) {
                out += surfaceKey(*t.surface, t.size);
            }
            return out;
        }

        // --- JSON -------------------------------------------------------------------

        /// `text` as a JSON string, made valid UTF-8 (validUtf8()), as glTF
        /// requires, whatever the names it is made from hold.
        std::string jsonString(std::string_view text) {
            std::string out = "\"";
            for (const char c : validUtf8(text)) {
                switch (c) {
                case '"':
                    out += "\\\"";
                    break;
                case '\\':
                    out += "\\\\";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    } else {
                        out += c;
                    }
                }
            }
            return out + "\"";
        }

        std::string number(double value) {
            if (!std::isfinite(value)) {
                return "0";
            }
            return std::format("{}", value);
        }

        void appendLittle(std::vector<std::uint8_t>& out, std::uint32_t value) {
            for (int shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<std::uint8_t>(value >> shift));
            }
        }

        template <typename T>
        void appendValues(std::vector<std::uint8_t>& out, std::span<const T> values) {
            static_assert(sizeof(T) == 4);
            // Grown as a vector grows (not reserved to just this much, which
            // would copy the whole buffer on every call), then written in place.
            std::size_t at = out.size();
            out.resize(at + values.size() * 4);
            for (const T value : values) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, &value, 4);
                for (int shift = 0; shift < 32; shift += 8) {
                    out[at++] = static_cast<std::uint8_t>(bits >> shift);
                }
            }
        }

        /// A material's look, as materials are told apart: its name, colour,
        /// alpha, roughness, metallic and images.
        using Look = std::tuple<std::string, double, double, double, double, double, double, std::string>;

        step::Pbr pbrOf(const step::Part& part) {
            if (part.pbr) {
                return *part.pbr;
            }
            step::Pbr out;
            out.albedo = part.appearance.colour;
            out.alpha = 1.0 - part.appearance.transparency;
            return out;
        }

        // --- components ---------------------------------------------------------

        /// How a component's triangles look: the colour the file gives them
        /// (none when it gives none), and whether they are seen from both sides.
        struct ComponentLook {
            std::optional<step::Colour> colour;
            bool doubleSided = false;
            /// Whether it is sheet metal by the shape of a body of its file in
            /// its colour (sheetMetal()).
            bool sheet = false;

            friend bool operator==(const ComponentLook&, const ComponentLook&) = default;
        };

        /// A body of a component's file as triangles: three floats a point for
        /// positions and normals, in the file's millimetres, and the triangles
        /// of each look.
        struct BodyMesh {
            std::string name;
            std::vector<float> positions;
            std::vector<float> normals;
            std::vector<std::pair<ComponentLook, std::vector<std::uint32_t>>> parts;
        };

        /// A component's file meshed: its shapes, as Geometry has them, its
        /// bodies' triangles, and what was left out.
        struct ComponentMeshes {
            std::vector<step::Geometry::Shape> shapes;
            std::vector<std::size_t> roots;
            std::vector<BodyMesh> bodies;
            std::vector<std::string> problems;
        };

        /// The colour of a body's faces that are sheet metal by its shape
        /// (sheetMetal()): its commonest colour, if the body is closed and
        /// its triangles (`triangles`, of the file's faces, at `scale`) make
        /// it so; none otherwise.
        std::optional<step::Colour> sheetColour(const step::Geometry& geometry, const step::Geometry::Body& body, const step::Triangles& triangles,
                                                double scale) {
            if (triangles.triangles.empty() ||
                !std::ranges::all_of(body.shells, [](const step::Geometry::Shell& shell) { return shell.closed; })) {
                return std::nullopt;
            }
            std::vector<std::pair<std::optional<step::Colour>, double>> areas;
            double area = 0.0;
            double volume = 0.0;
            Vector3d low = triangles.positions[triangles.triangles.front()[0]];
            Vector3d high = low;
            for (std::size_t t = 0; t < triangles.triangles.size(); ++t) {
                const auto& corner = triangles.triangles[t];
                const Vector3d& a = triangles.positions[corner[0]];
                const Vector3d& b = triangles.positions[corner[1]];
                const Vector3d& c = triangles.positions[corner[2]];
                const double piece = (b - a).cross(c - a).magnitude() / 2.0;
                area += piece;
                volume += a.dot(b.cross(c)) / 6.0;
                for (const Vector3d* p : {&a, &b, &c}) {
                    low = Vector3d{std::min(low.x(), p->x()), std::min(low.y(), p->y()), std::min(low.z(), p->z())};
                    high = Vector3d{std::max(high.x(), p->x()), std::max(high.y(), p->y()), std::max(high.z(), p->z())};
                }
                const step::Geometry::Face& face = geometry.faces[triangles.faces[t]];
                const std::optional<step::Colour> colour = face.colour ? face.colour : body.colour;
                auto at = std::ranges::find_if(areas, [&](const auto& e) { return e.first == colour; });
                if (at == areas.end()) {
                    areas.emplace_back(colour, 0.0);
                    at = areas.end() - 1;
                }
                at->second += piece;
            }
            const auto commonest = std::ranges::max_element(areas, {}, [](const auto& e) { return e.second; });
            if (!commonest->first || !(area > 0.0) || !(volume > 0.0)) {
                return std::nullopt;
            }
            const Vector3d extent = high - low;
            const BodyShape shape{commonest->second / area, 2.0 * volume / area * scale, std::min({extent.x(), extent.y(), extent.z()}) * scale};
            if (!sheetMetal(commonest->first->rgb, commonest->first->transparency, shape)) {
                return std::nullopt;
            }
            return commonest->first;
        }

        ComponentMeshes meshedComponent(const step::Component& component, double maxError) {
            ComponentMeshes out;
            const step::Geometry geometry = step::geometryOf(*component.source);
            out.shapes = geometry.shapes;
            out.roots = geometry.roots;
            out.problems = geometry.problems;
            // The component is scaled up afterwards, so meshed more finely.
            step::Mesher mesher(geometry, maxError / component.scale);
            out.bodies.resize(geometry.bodies.size());
            std::vector<step::Triangles> meshes;
            meshes.reserve(geometry.bodies.size());
            // The colours some body shows to be sheet metal: all the file's
            // faces of them are, as a file draws one material in one colour.
            std::vector<step::Colour> sheets;
            for (std::size_t b = 0; b < geometry.bodies.size(); ++b) {
                meshes.push_back(mesher.body(b));
                const std::optional<step::Colour> sheet = sheetColour(geometry, geometry.bodies[b], meshes.back(), component.scale);
                if (sheet && std::ranges::find(sheets, *sheet) == sheets.end()) {
                    sheets.push_back(*sheet);
                }
            }
            for (std::size_t b = 0; b < geometry.bodies.size(); ++b) {
                const step::Geometry::Body& body = geometry.bodies[b];
                const step::Triangles& triangles = meshes[b];
                BodyMesh& mesh = out.bodies[b];
                mesh.name = body.name;
                const bool doubleSided = std::ranges::any_of(body.shells, [](const step::Geometry::Shell& shell) { return !shell.closed; });
                mesh.positions.reserve(triangles.positions.size() * 3);
                mesh.normals.reserve(triangles.normals.size() * 3);
                for (std::size_t i = 0; i < triangles.positions.size(); ++i) {
                    const Vector3d& p = triangles.positions[i];
                    const Vector3d& n = triangles.normals[i];
                    mesh.positions.insert(mesh.positions.end(), {static_cast<float>(p.x()), static_cast<float>(p.y()), static_cast<float>(p.z())});
                    mesh.normals.insert(mesh.normals.end(), {static_cast<float>(n.x()), static_cast<float>(n.y()), static_cast<float>(n.z())});
                }
                for (std::size_t t = 0; t < triangles.triangles.size(); ++t) {
                    const step::Geometry::Face& face = geometry.faces[triangles.faces[t]];
                    const std::optional<step::Colour> colour = face.colour ? face.colour : body.colour;
                    const ComponentLook look{colour, doubleSided, colour && std::ranges::find(sheets, *colour) != sheets.end()};
                    auto part = std::ranges::find_if(mesh.parts, [&](const auto& p) { return p.first == look; });
                    if (part == mesh.parts.end()) {
                        mesh.parts.emplace_back(look, std::vector<std::uint32_t>{});
                        part = mesh.parts.end() - 1;
                    }
                    part->second.insert(part->second.end(), triangles.triangles[t].begin(), triangles.triangles[t].end());
                }
            }
            for (const std::string& problem : mesher.problems()) {
                if (std::ranges::find(out.problems, problem) == out.problems.end()) {
                    out.problems.push_back(problem);
                }
            }
            return out;
        }

        /// A placement as a glTF node's matrix (by columns); empty for none.
        std::string matrixOf(const Matrix4x4d& m) {
            if (m == Matrix4x4d::identity()) {
                return "";
            }
            std::string out = ",\"matrix\":[";
            for (std::size_t x = 0; x < 4; ++x) {
                for (std::size_t y = 0; y < 4; ++y) {
                    out += std::format("{}{}", x + y ? "," : "", number(m[x, y]));
                }
            }
            return out + "]";
        }

        /// Whether a component's faces of `look` are of a colour that
        /// suggests a metal.
        bool metallic(const ComponentLook& look) {
            return look.colour && estimatedMaterial(look.colour->rgb, look.colour->transparency).metallic >= 0.5;
        }

        /// For each deposit, the components' wettable metal near it
        /// (reflow::Neighbourhoods), in the model's frame: each instance's
        /// bodies placed as the glTF nodes place them, its facets joined into
        /// pieces (`pieces`) where their corners meet.  A piece's owner is
        /// its instance's footprint: its designator, or with none the
        /// instance alone.
        std::vector<reflow::Metal> metalNear(const step::Model& model, const std::vector<ComponentMeshes>& meshed,
                                             const std::vector<reflow::Deposit>& deposits, std::vector<reflow::Piece>& pieces) {
            const reflow::Neighbourhoods neighbourhoods(deposits);
            struct Near {
                std::size_t deposit = 0;
                reflow::Facet facet;
                std::size_t piece = 0;
            };
            struct Found {
                std::vector<Near> near;
                std::vector<reflow::Piece> pieces;
                // The instance each piece is of.
                std::vector<std::size_t> instances;
            };
            std::vector<Found> found(model.components.size());
            threadPool().forEach(model.components.size(), [&](std::size_t i) {
                const step::Component& component = model.components[i];
                const ComponentMeshes& file = meshed[i];
                Found& out = found[i];
                // The faces of metal colours and sheet metal; all of a file's
                // faces when no colour looks metallic.
                bool anyMetal = false;
                for (const BodyMesh& body : file.bodies) {
                    for (const auto& [look, indices] : body.parts) {
                        anyMetal = anyMetal || metallic(look);
                    }
                }
                std::vector<reflow::Facet> facets;
                const auto addBody = [&](const BodyMesh& body, const Matrix4x4d& placement) {
                    for (const auto& [look, indices] : body.parts) {
                        if (anyMetal && !metallic(look) && !look.sheet) {
                            continue;
                        }
                        for (std::size_t k = 0; k + 2 < indices.size(); k += 3) {
                            reflow::Facet facet;
                            for (std::size_t c = 0; c < 3; ++c) {
                                const std::size_t v = 3 * static_cast<std::size_t>(indices[k + c]);
                                facet[c] = geo::transformPoint(placement, Vector3d{body.positions[v], body.positions[v + 1], body.positions[v + 2]});
                            }
                            facets.push_back(facet);
                        }
                    }
                };
                const auto visit = [&](this const auto& self, std::size_t shape, const Matrix4x4d& placement, int depth) -> void {
                    if (shape >= file.shapes.size() || depth > 64) {
                        return;
                    }
                    for (const std::size_t b : file.shapes[shape].bodies) {
                        if (b < file.bodies.size()) {
                            addBody(file.bodies[b], placement);
                        }
                    }
                    for (const step::Geometry::Child& child : file.shapes[shape].children) {
                        self(child.shape, placement * child.placement, depth + 1);
                    }
                };
                std::vector<std::size_t> near;
                for (std::size_t j = 0; j < component.instances.size(); ++j) {
                    const step::Instance& instance = component.instances[j];
                    Matrix4x4d placement = instance.placement;
                    for (std::size_t x = 0; x < 3; ++x) {
                        placement[x] *= component.scale;
                    }
                    facets.clear();
                    for (const std::size_t root : file.roots) {
                        visit(root, placement, 0);
                    }
                    // Joined where their corners meet: each edge is divided
                    // alike in both faces it bounds (step::Mesher), so the
                    // faces of a solid meet at the same points.
                    std::map<std::array<std::int64_t, 3>, std::uint32_t> corners;
                    std::vector<std::uint32_t> parent;
                    const auto find = [&](std::uint32_t a) {
                        while (parent[a] != a) {
                            parent[a] = parent[parent[a]];
                            a = parent[a];
                        }
                        return a;
                    };
                    std::vector<std::uint32_t> first(facets.size());
                    for (std::size_t f = 0; f < facets.size(); ++f) {
                        std::array<std::uint32_t, 3> ids{};
                        for (std::size_t c = 0; c < 3; ++c) {
                            const Vector3d& p = facets[f][c];
                            const std::array<std::int64_t, 3> key{std::llround(p.x() * 1e6), std::llround(p.y() * 1e6), std::llround(p.z() * 1e6)};
                            const auto [at, added] = corners.try_emplace(key, static_cast<std::uint32_t>(parent.size()));
                            if (added) {
                                parent.push_back(at->second);
                            }
                            ids[c] = at->second;
                        }
                        parent[find(ids[1])] = find(ids[0]);
                        parent[find(ids[2])] = find(ids[0]);
                        first[f] = ids[0];
                    }
                    // Each piece numbered, and how low and high it reaches.
                    std::map<std::uint32_t, std::size_t> pieceOf;
                    std::vector<std::size_t> pieceOfFacet(facets.size());
                    const std::size_t base = out.pieces.size();
                    for (std::size_t f = 0; f < facets.size(); ++f) {
                        const auto [at, added] = pieceOf.try_emplace(find(first[f]), base + pieceOf.size());
                        if (added) {
                            reflow::Piece piece;
                            piece.low = std::numeric_limits<double>::max();
                            piece.high = std::numeric_limits<double>::lowest();
                            piece.assumed = !anyMetal;
                            out.pieces.push_back(piece);
                            out.instances.push_back(j);
                        }
                        pieceOfFacet[f] = at->second;
                        reflow::Piece& piece = out.pieces[at->second];
                        for (const Vector3d& p : facets[f]) {
                            piece.low = std::min(piece.low, p.z());
                            piece.high = std::max(piece.high, p.z());
                        }
                    }
                    // Its area facing down near its lowest, and up near its
                    // highest.
                    for (std::size_t f = 0; f < facets.size(); ++f) {
                        const reflow::Facet& t = facets[f];
                        reflow::Piece& piece = out.pieces[pieceOfFacet[f]];
                        const double z = ((t[1] - t[0]).cross(t[2] - t[0])).z() / 2.0;
                        const double z0 = std::min({t[0].z(), t[1].z(), t[2].z()});
                        const double z1 = std::max({t[0].z(), t[1].z(), t[2].z()});
                        if (z < 0.0 && z1 <= piece.low + reflow::leadStanding) {
                            piece.below -= z;
                        } else if (z > 0.0 && z0 >= piece.high - reflow::leadStanding) {
                            piece.above += z;
                        }
                    }
                    for (std::size_t f = 0; f < facets.size(); ++f) {
                        near.clear();
                        neighbourhoods.near(facets[f], near);
                        for (const std::size_t d : near) {
                            out.near.push_back(Near{d, facets[f], pieceOfFacet[f]});
                        }
                    }
                }
            });
            // Each component's pieces after the last's, each owned by its
            // instance's footprint.
            std::vector<reflow::Metal> out(deposits.size());
            std::map<std::string, std::size_t> footprints;
            std::size_t owners = 0;
            for (std::size_t i = 0; i < found.size(); ++i) {
                const std::size_t base = pieces.size();
                std::map<std::size_t, std::size_t> ownerOf;
                for (std::size_t k = 0; k < found[i].pieces.size(); ++k) {
                    reflow::Piece piece = found[i].pieces[k];
                    const std::size_t j = found[i].instances[k];
                    const std::string& designator = model.components[i].instances[j].designator;
                    piece.footprint = designator;
                    if (designator.empty()) {
                        const auto [at, added] = ownerOf.try_emplace(j, owners);
                        owners += added ? 1 : 0;
                        piece.owner = at->second;
                    } else {
                        const auto [at, added] = footprints.try_emplace(designator, owners);
                        owners += added ? 1 : 0;
                        piece.owner = at->second;
                    }
                    pieces.push_back(piece);
                }
                for (const Near& n : found[i].near) {
                    out[n.deposit].facets.push_back(n.facet);
                    out[n.deposit].pieces.push_back(base + n.piece);
                }
            }
            return out;
        }

    }  // namespace

    std::optional<std::string> cachedImage(const std::filesystem::path& cache, const std::string& key) {
        const auto [stem, versioned] = keptAt(cache, key);
        const auto keyText = readFile(stem.string() + ".key");
        if (!keyText || *keyText != versioned) {
            return std::nullopt;
        }
        auto png = readFile(stem.string() + ".png");
        if (!png || png->empty()) {
            return std::nullopt;
        }
        return std::move(*png);
    }

    bool keepImage(const std::filesystem::path& cache, const std::string& key, const std::string& png) {
        std::error_code ignored;
        std::filesystem::create_directories(cache, ignored);
        const auto [stem, versioned] = keptAt(cache, key);
        // The image before its key, so that a key is never found beside a
        // partly written image, and the key emptied first, so that none is
        // found beside the image of another version being replaced.
        return writeFileAtomically(stem.string() + ".key", "") && writeFileAtomically(stem.string() + ".png", png) &&
               writeFileAtomically(stem.string() + ".key", versioned);
    }

    Scene build(const step::Model& model, double maxError, bool estimateMaterials, std::vector<std::size_t>* uncut, std::vector<ComponentProblem>* problems,
                const Melting* melting, std::vector<Unmelted>* unmelted, std::vector<std::string>* textureProblems, const std::filesystem::path* imageCache) {
        // Components: each one's file meshed once, the files side by side.
        std::vector<ComponentMeshes> meshed(model.components.size());
        threadPool().forEach(model.components.size(), [&](std::size_t i) { meshed[i] = meshedComponent(model.components[i], maxError); });

        // The paste melted, against the components' metal: for each part,
        // the solids its melted deposits replace, and what replaces them.
        struct Replacement {
            std::vector<std::size_t> solids;
            std::vector<step::Prism> prisms;
            std::vector<reflow::Surface> surfaces;
        };
        // The parts of many solids holding no paste (the board's copper, mask
        // and laminate, slow to fuse), meshed apart from the rest: while the
        // paste melts, their work queued behind the melting's, so as to take
        // the cores its last joints leave idle; and rather than each holding
        // up a batch of the rest on its own.
        constexpr std::size_t manySolids = 32;
        std::vector<bool> pasted(model.parts.size(), false);
        if (melting) {
            for (const reflow::Deposit& deposit : melting->deposits) {
                for (const auto& [part, solid] : deposit.paste) {
                    pasted[part] = true;
                }
            }
        }
        std::vector<std::size_t> heavy;
        std::vector<std::optional<std::size_t>> heavySlot(model.parts.size());
        for (std::size_t p = 0; p < model.parts.size(); ++p) {
            if (model.parts[p].solids.size() >= manySolids && !pasted[p]) {
                heavySlot[p] = heavy.size();
                heavy.push_back(p);
            }
        }
        std::vector<Mesh> heavyMeshes(heavy.size());
        std::vector<std::vector<std::size_t>> heavyUncut(heavy.size());
        const auto meshHeavy = [&]() {
            threadPool().forEach(heavy.size(), [&](std::size_t i) {
                heavyMeshes[i] = meshOf(model.parts[heavy[i]], model.countersinks, maxError, uncut ? &heavyUncut[i] : nullptr);
            });
        };
        bool heavyMeshed = false;

        std::map<std::size_t, Replacement> replaced;
        if (melting && !melting->deposits.empty()) {
            std::vector<reflow::Piece> pieces;
            const std::vector<reflow::Metal> metal = metalNear(model, meshed, melting->deposits, pieces);
            std::vector<reflow::Melted> melted;
            threadPool().forEach(2, [&](std::size_t i) {
                if (i == 0) {
                    melted = reflow::melt(melting->deposits, metal, pieces, melting->physics);
                } else {
                    meshHeavy();
                }
            });
            heavyMeshed = true;
            for (std::size_t d = 0; d < melted.size(); ++d) {
                const reflow::Deposit& deposit = melting->deposits[d];
                if (melted[d].problem) {
                    if (unmelted) {
                        unmelted->push_back(Unmelted{d, *melted[d].problem});
                    }
                    continue;
                }
                if (melted[d].notice && unmelted) {
                    unmelted->push_back(Unmelted{d, *melted[d].notice, true});
                }
                if (deposit.paste.empty()) {
                    continue;
                }
                for (const auto& [part, solid] : deposit.paste) {
                    replaced[part].solids.push_back(solid);
                }
                Replacement& r = replaced[deposit.paste.front().first];
                r.prisms.insert(r.prisms.end(), melted[d].prisms.begin(), melted[d].prisms.end());
                r.surfaces.insert(r.surfaces.end(), melted[d].surfaces.begin(), melted[d].surfaces.end());
            }
        }

        Scene out;
        out.scene.name = model.name;
        board::Scene3d& scene = out.scene;
        std::vector<SceneNode>& nodes = out.nodes;
        std::map<Look, std::uint32_t> materialOf;
        // Each image made, by what it was made from; none for one that failed.
        std::map<std::string, std::optional<std::uint32_t>> textureOf;
        std::map<std::vector<std::string>, std::size_t> folders;

        nodes.push_back(SceneNode{model.name});
        const auto newNode = [&](SceneNode node, std::size_t parent) {
            nodes.push_back(std::move(node));
            nodes[parent].children.push_back(nodes.size() - 1);
            return nodes.size() - 1;
        };
        // The node of folder `path`, made with those it lies in as needed.
        const auto folderNode = [&](this const auto& self, const std::vector<std::string>& path) -> std::size_t {
            if (path.empty()) {
                return 0;
            }
            if (const auto found = folders.find(path); found != folders.end()) {
                return found->second;
            }
            const std::size_t parent = self(std::vector<std::string>(path.begin(), path.end() - 1));
            const std::size_t made = newNode(SceneNode{path.back()}, parent);
            folders.emplace(path, made);
            return made;
        };
        // The texture of the image `make` makes, made once for each `key`.
        const auto texture = [&](const std::string& key, const auto& make) -> std::optional<std::uint32_t> {
            if (const auto found = textureOf.find(key); found != textureOf.end()) {
                return found->second;
            }
            const Result<EmbeddedImage> image = make();
            if (!image) {
                if (textureProblems) {
                    textureProblems->push_back(image.error().message);
                }
                textureOf.emplace(key, std::nullopt);
                return std::nullopt;
            }
            scene.textures.push_back(board::SceneTexture{image->mime, std::vector<std::uint8_t>(image->bytes.begin(), image->bytes.end())});
            const auto made = static_cast<std::uint32_t>(scene.textures.size() - 1);
            textureOf.emplace(key, made);
            return made;
        };
        // The images of a material taking its look from `t`, `roughness` its
        // roughness where it gives no image of it; each where it can be made.
        struct Images {
            std::optional<std::uint32_t> albedo;
            std::optional<std::uint32_t> metallicRoughness;
            std::optional<std::uint32_t> normal;
            std::optional<std::uint32_t> specular;
            // Whether the metallic-roughness image holds each.
            bool roughness = false;
            bool metallic = false;

            [[nodiscard]] bool any() const { return albedo || metallicRoughness || normal || specular; }
        };
        const auto imagesOf = [&](const step::Textures& t, double roughness) {
            Images images;
            const auto path = [](const std::optional<std::filesystem::path>& file) { return file ? file->generic_string() : std::string(); };
            if (t.albedo) {
                images.albedo = texture("colour\n" + t.albedo->generic_string(), [&] { return colourImage(*t.albedo); });
            }
            const bool rough = madeRoughness(t);
            if (t.roughness || t.metallic || rough) {
                const std::string key = std::format("mr\n{}\n{}\n{}", path(t.roughness), path(t.metallic),
                                                    rough ? std::format("{}base={}\n", surfaceKey(*t.surface, t.size), roughness) : "");
                const auto make = [&]() -> Result<EmbeddedImage> {
                    std::optional<Field> roughnesses;
                    std::optional<Field> metallics;
                    if (t.roughness) {
                        auto read = firstChannel(*t.roughness);
                        if (!read) {
                            return std::unexpected(read.error());
                        }
                        roughnesses = std::move(*read);
                    } else if (rough) {
                        // The surface's roughness, strayed either side of the material's.
                        roughnesses = surfaceRoughness(*t.surface, t.size);
                        for (double& value : roughnesses->values) {
                            value += std::clamp(roughness, 0.0, 1.0);
                        }
                    }
                    if (t.metallic) {
                        auto read = firstChannel(*t.metallic);
                        if (!read) {
                            return std::unexpected(read.error());
                        }
                        metallics = std::move(*read);
                    }
                    return metallicRoughnessImage(roughnesses ? &*roughnesses : nullptr, metallics ? &*metallics : nullptr);
                };
                images.metallicRoughness = texture(key, [&] { return t.roughness || t.metallic ? make() : generatedImage(key, make, imageCache); });
                images.roughness = images.metallicRoughness && (t.roughness || rough);
                images.metallic = images.metallicRoughness && t.metallic;
            }
            const bool bumps = madeBumps(t);
            if (t.normal || t.height || bumps) {
                const std::string key = std::format("normal\n{}\n{}\n{}\n{}", path(t.normal), path(t.height), t.size, bumps ? surfaceKey(*t.surface, t.size) : "");
                const auto make = [&]() -> Result<EmbeddedImage> {
                    std::optional<Field> heights;
                    if (t.height) {
                        auto read = firstChannel(*t.height);
                        if (!read) {
                            return std::unexpected(read.error());
                        }
                        heights = std::move(*read);
                    } else if (bumps) {
                        heights = surfaceHeights(*t.surface, t.size);
                    }
                    return normalImage(t.normal, heights ? &*heights : nullptr, t.size);
                };
                images.normal = texture(key, [&] { return t.normal || t.height ? make() : generatedImage(key, make, imageCache); });
            }
            if (t.specular) {
                images.specular = texture("colour\n" + t.specular->generic_string(), [&] { return colourImage(*t.specular); });
            }
            return images;
        };
        // A material of colour `colour` (sRGB) and alpha, roughness and
        // metallic, each image in `images` taking the place of its value.
        const auto materialOfLook = [&](std::string name, const Images& images, const step::Rgb& colour, double alpha, double roughness,
                                         double metallic) {
            board::SceneMaterial material;
            material.name = std::move(name);
            const auto byte = [](double value) { return static_cast<float>(std::clamp(value, 0.0, 1.0) * 255.0); };
            material.baseColour = Color4f{byte(colour.red), byte(colour.green), byte(colour.blue), static_cast<float>(std::clamp(alpha, 0.0, 1.0))};
            out.colours.push_back({std::clamp(colour.red, 0.0, 1.0), std::clamp(colour.green, 0.0, 1.0), std::clamp(colour.blue, 0.0, 1.0),
                                   std::clamp(alpha, 0.0, 1.0)});
            material.roughness = std::clamp(roughness, 0.0, 1.0);
            material.metallic = std::clamp(metallic, 0.0, 1.0);
            material.baseColourTexture = images.albedo;
            material.metallicRoughnessTexture = images.metallicRoughness;
            material.normalTexture = images.normal;
            material.specularTexture = images.specular;
            material.roughnessInTexture = images.roughness;
            material.metallicInTexture = images.metallic;
            return material;
        };
        const auto addMesh = [&](board::SceneMesh mesh) {
            scene.meshes.push_back(std::move(mesh));
            return static_cast<std::uint32_t>(scene.meshes.size() - 1);
        };
        // Three floats a point as points.
        const auto points3 = [](const std::vector<float>& values) {
            std::vector<Point3f> points(values.size() / 3);
            for (std::size_t i = 0; i < points.size(); ++i) {
                points[i] = Point3f{values[3 * i], values[3 * i + 1], values[3 * i + 2]};
            }
            return points;
        };
        const auto points2 = [](const std::vector<float>& values) {
            std::vector<Point2f> points(values.size() / 2);
            for (std::size_t i = 0; i < points.size(); ++i) {
                points[i] = Point2f{values[2 * i], values[2 * i + 1]};
            }
            return points;
        };

        // Each part's mesh, made apart from the rest (the parts meshed side by
        // side, a batch at a time, and then taken in order).
        const auto partMesh = [&](std::size_t p, std::vector<std::size_t>* uncutHere) {
            const step::Part& part = model.parts[p];
            Mesh mesh;
            if (const auto r = replaced.find(p); r != replaced.end()) {
                // Its melted paste's solids left out, the films beneath
                // terminations put in, and the molten surfaces added.
                step::Part kept = part;
                kept.solids.clear();
                for (std::size_t k = 0; k < part.solids.size(); ++k) {
                    if (std::ranges::find(r->second.solids, k) == r->second.solids.end()) {
                        kept.solids.push_back(part.solids[k]);
                    }
                }
                kept.solids.insert(kept.solids.end(), r->second.prisms.begin(), r->second.prisms.end());
                if (!kept.solids.empty()) {
                    mesh = meshOf(kept, model.countersinks, maxError, uncutHere);
                }
                for (const reflow::Surface& surface : r->second.surfaces) {
                    const std::uint32_t first = mesh.vertices();
                    for (std::size_t k = 0; k < surface.points.size(); ++k) {
                        const Vector3d& at = surface.points[k];
                        const Vector3d n = k < surface.normals.size() ? surface.normals[k] : Vector3d{0.0, 0.0, 1.0};
                        mesh.add(Point2d{at.x(), at.y()}, at.z(), n.x(), n.y(), n.z());
                    }
                    // Two points closer than a float tells apart (a point of
                    // the edge a rounding error above the pad, and the pad's
                    // beneath it) become one: a triangle between them is left
                    // out, its other two sides then one side run both ways.
                    const auto stored = [&](std::uint32_t k) {
                        const Vector3d& at = surface.points[k];
                        return std::array<float, 3>{static_cast<float>(at.x()), static_cast<float>(at.y()), static_cast<float>(at.z())};
                    };
                    for (const auto& t : surface.triangles) {
                        const std::array<std::array<float, 3>, 3> corner{stored(t[0]), stored(t[1]), stored(t[2])};
                        if (corner[0] == corner[1] || corner[1] == corner[2] || corner[2] == corner[0]) {
                            continue;
                        }
                        mesh.indices.insert(mesh.indices.end(), {first + t[0], first + t[1], first + t[2]});
                    }
                }
            } else if (!part.solids.empty()) {
                mesh = meshOf(part, model.countersinks, maxError, uncutHere);
            }
            return mesh;
        };
        if (!heavyMeshed) {
            meshHeavy();
        }
        const std::size_t batch = std::max<std::size_t>(threadPool().workers() * 4, 16);
        std::vector<Mesh> batchMeshes;
        std::vector<std::vector<std::size_t>> batchUncut;
        for (std::size_t p = 0; p < model.parts.size(); ++p) {
            if (p % batch == 0) {
                const std::size_t count = std::min(batch, model.parts.size() - p);
                batchMeshes.assign(count, Mesh{});
                batchUncut.assign(count, {});
                threadPool().forEach(count, [&](std::size_t i) {
                    if (!heavySlot[p + i]) {
                        batchMeshes[i] = partMesh(p + i, uncut ? &batchUncut[i] : nullptr);
                    }
                });
            }
            const step::Part& part = model.parts[p];
            const std::optional<std::size_t> slot = heavySlot[p];
            Mesh mesh = std::move(slot ? heavyMeshes[*slot] : batchMeshes[p % batch]);
            if (uncut) {
                const std::vector<std::size_t>& uncutHere = slot ? heavyUncut[*slot] : batchUncut[p % batch];
                uncut->insert(uncut->end(), uncutHere.begin(), uncutHere.end());
            }
            if (mesh.indices.empty()) {
                continue;
            }
            // Its material.
            const step::Pbr pbr = pbrOf(part);
            const std::string materialName = part.material.value_or(part.name);
            const Look look{materialName, pbr.albedo.red, pbr.albedo.green, pbr.albedo.blue, pbr.alpha, pbr.roughness, pbr.metallic, textureKey(part)};
            auto [found, added] = materialOf.try_emplace(look, static_cast<std::uint32_t>(scene.materials.size()));
            if (added) {
                const Images maps = part.textures ? imagesOf(*part.textures, pbr.roughness) : Images{};
                board::SceneMaterial material = materialOfLook(materialName, maps, pbr.albedo, pbr.alpha, pbr.roughness, pbr.metallic);
                material.physicalMaterial = part.material;
                material.density = part.density;
                scene.materials.push_back(std::move(material));
            }
            const board::SceneMaterial& material = scene.materials[found->second];
            const bool textured = material.baseColourTexture || material.metallicRoughnessTexture || material.normalTexture || material.specularTexture;
            // Its points, normals, triangles and, where its material maps
            // images, their places (points copied where the triangles meeting
            // there are mapped differently).
            board::SceneMesh built;
            built.name = part.name;
            if (textured) {
                std::vector<std::uint32_t>* const lists[] = {&mesh.indices};
                boxMapped(mesh.positions, mesh.normals, mesh.uvs, lists, 1.0);
                const double size = part.textures->size;
                for (float& at : mesh.uvs) {
                    at = static_cast<float>(at / size);
                }
                built.texcoords = points2(mesh.uvs);
            }
            built.positions = points3(mesh.positions);
            built.normals = points3(mesh.normals);
            built.indices = std::move(mesh.indices);
            built.primitives.push_back({0, static_cast<std::uint32_t>(built.indices.size() / 3), found->second});
            // Prisms and molten solder's surfaces are both closed.
            built.closed = true;
            const std::uint32_t meshIndex = addMesh(std::move(built));
            // Its node.
            SceneNode node{part.name};
            node.mesh = meshIndex;
            node.material = part.material;
            node.density = part.density;
            newNode(std::move(node), folderNode(part.folder));
            board::BoardPart boardPart;
            boardPart.name = part.name;
            for (std::size_t k = 0; k < part.folder.size(); ++k) {
                boardPart.folder += (k ? "/" : "") + part.folder[k];
            }
            if (part.folder.size() == 3 && part.folder[0] == "PCB" && part.folder[1] == "Nets") {
                boardPart.net = NetName{part.folder[2]};
            }
            boardPart.physicalMaterial = part.material;
            boardPart.density = part.density;
            boardPart.meshes.push_back(board::MeshInstance{meshIndex, Matrix4x4d::identity(), part.name});
            scene.boardParts.push_back(std::move(boardPart));
        }

        // Components.
        std::map<std::tuple<std::optional<std::tuple<double, double, double, double>>, bool, bool>, std::uint32_t> componentMaterialOf;
        const auto componentMaterial = [&](const ComponentLook& look) {
            std::optional<std::tuple<double, double, double, double>> key;
            if (look.colour) {
                key.emplace(look.colour->rgb.red, look.colour->rgb.green, look.colour->rgb.blue, look.colour->transparency);
            }
            // Sheet metal is a material of its own only when estimated.
            const bool sheet = estimateMaterials && look.colour && look.sheet;
            auto [found, added] = componentMaterialOf.try_emplace(std::tuple{key, look.doubleSided, sheet}, static_cast<std::uint32_t>(scene.materials.size()));
            if (!added) {
                return found->second;
            }
            // An unstyled face a neutral grey (this library's choice).
            step::Rgb colour = look.colour ? look.colour->rgb : step::Rgb{0.5, 0.5, 0.5};
            const double alpha = 1.0 - std::clamp(look.colour ? look.colour->transparency : 0.0, 0.0, 1.0);
            const auto byte = [](double value) { return static_cast<int>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0)); };
            std::string name = look.colour ? std::format("#{:02X}{:02X}{:02X}", byte(colour.red), byte(colour.green), byte(colour.blue)) : std::string("unstyled");
            if (alpha < 1.0) {
                name += std::format(" ({}% transparent)", std::lround((1.0 - alpha) * 100.0));
            }
            // Not metallic and half rough, unless estimated from the colour
            // (an unstyled face is not), with that material's surface.
            EstimatedMaterial surface{"", 0.0, 0.5, std::nullopt, std::nullopt};
            Images maps;
            std::optional<std::string> physical;
            if (estimateMaterials && look.colour) {
                surface = sheet ? sheetMetalMaterial() : estimatedMaterial(colour, 1.0 - alpha);
                name = std::format("{} ({})", surface.name, name);
                physical = std::string(surface.name);
                colour = surface.colour.value_or(colour);
                if (surface.surface) {
                    step::Textures textures;
                    textures.size = estimatedTextureSize;
                    textures.surface = surface.surface;
                    maps = imagesOf(textures, surface.roughness);
                }
            }
            board::SceneMaterial material = materialOfLook(std::move(name), maps, colour, alpha, surface.roughness, surface.metallic);
            material.doubleSided = look.doubleSided;
            material.physicalMaterial = std::move(physical);
            scene.materials.push_back(std::move(material));
            return found->second;
        };
        const auto texturedMaterial = [&](std::uint32_t m) {
            const board::SceneMaterial& material = scene.materials[m];
            return material.baseColourTexture || material.metallicRoughnessTexture || material.normalTexture || material.specularTexture;
        };
        for (std::size_t i = 0; i < model.components.size(); ++i) {
            const step::Component& component = model.components[i];
            ComponentMeshes& file = meshed[i];
            if (problems) {
                for (const std::string& problem : file.problems) {
                    problems->push_back(ComponentProblem{i, problem});
                }
            }
            if (component.instances.empty()) {
                continue;
            }
            // Each body's mesh, once.
            std::vector<std::optional<std::uint32_t>> meshOf(file.bodies.size());
            for (std::size_t b = 0; b < file.bodies.size(); ++b) {
                BodyMesh& body = file.bodies[b];
                if (body.parts.empty() || body.positions.empty()) {
                    continue;
                }
                // Its looks' materials, and where any maps images, the places
                // of them on its points, from the model's own millimetres
                // (points copied where its triangles are mapped differently).
                std::vector<std::uint32_t> looks;
                bool textured = false;
                for (const auto& part : body.parts) {
                    looks.push_back(componentMaterial(part.first));
                    textured = textured || texturedMaterial(looks.back());
                }
                std::vector<std::vector<std::uint32_t>> triangles;
                for (const auto& part : body.parts) {
                    triangles.push_back(part.second);
                }
                board::SceneMesh built;
                built.name = body.name;
                if (textured) {
                    std::vector<float> positions = body.positions;
                    std::vector<float> normals = body.normals;
                    std::vector<float> uvs;
                    std::vector<std::vector<std::uint32_t>*> lists;
                    for (auto& list : triangles) {
                        lists.push_back(&list);
                    }
                    boxMapped(positions, normals, uvs, lists, component.scale);
                    for (float& at : uvs) {
                        at = static_cast<float>(at / estimatedTextureSize);
                    }
                    built.positions = points3(positions);
                    built.normals = points3(normals);
                    built.texcoords = points2(uvs);
                } else {
                    built.positions = points3(body.positions);
                    built.normals = points3(body.normals);
                }
                for (std::size_t k = 0; k < triangles.size(); ++k) {
                    const auto first = static_cast<std::uint32_t>(built.indices.size() / 3);
                    built.indices.insert(built.indices.end(), triangles[k].begin(), triangles[k].end());
                    built.primitives.push_back({first, static_cast<std::uint32_t>(triangles[k].size() / 3), looks[k]});
                }
                // Closed where every shell of the body is (as its looks say).
                built.closed = !body.parts.front().first.doubleSided;
                meshOf[b] = addMesh(std::move(built));
            }
            // Node `node` given shape `shape`'s bodies and, beneath it, the
            // shapes placed in it.
            const auto fill = [&](this const auto& self, std::size_t node, std::size_t shape, int depth) -> void {
                if (shape >= file.shapes.size() || depth > 64) {
                    return;
                }
                const step::Geometry::Shape& placed = file.shapes[shape];
                std::vector<std::size_t> bodies;
                for (const std::size_t b : placed.bodies) {
                    if (b < meshOf.size() && meshOf[b]) {
                        bodies.push_back(b);
                    }
                }
                if (bodies.size() == 1) {
                    nodes[node].mesh = *meshOf[bodies.front()];
                } else {
                    for (const std::size_t b : bodies) {
                        SceneNode body{file.bodies[b].name.empty() ? placed.name : file.bodies[b].name};
                        body.mesh = *meshOf[b];
                        newNode(std::move(body), node);
                    }
                }
                for (const step::Geometry::Child& child : placed.children) {
                    const std::string& name = child.name.empty() && child.shape < file.shapes.size() ? file.shapes[child.shape].name : child.name;
                    SceneNode made{name};
                    if (child.placement != Matrix4x4d::identity()) {
                        made.matrix = child.placement;
                    }
                    self(newNode(std::move(made), node), child.shape, depth + 1);
                }
            };
            // The meshes beneath node `node`, placed by `placement` and the
            // nodes' own.
            const auto flatten = [&](this const auto& self, std::size_t node, const Matrix4x4d& above, std::vector<board::MeshInstance>& parts) -> void {
                const Matrix4x4d here = nodes[node].matrix ? above * *nodes[node].matrix : above;
                if (nodes[node].mesh) {
                    parts.push_back(board::MeshInstance{*nodes[node].mesh, here, nodes[node].name});
                }
                for (const std::size_t child : nodes[node].children) {
                    self(child, here, parts);
                }
            };
            for (const step::Instance& instance : component.instances) {
                Matrix4x4d placement = instance.placement;
                for (std::size_t x = 0; x < 3; ++x) {
                    placement[x] *= component.scale;
                }
                SceneNode made{instance.name};
                if (placement != Matrix4x4d::identity()) {
                    made.matrix = placement;
                }
                const std::size_t node = newNode(std::move(made), folderNode(instance.folder));
                if (file.roots.size() == 1) {
                    fill(node, file.roots.front(), 0);
                } else {
                    for (const std::size_t root : file.roots) {
                        if (root < file.shapes.size()) {
                            fill(newNode(SceneNode{file.shapes[root].name}, node), root, 0);
                        }
                    }
                }
                board::ComponentModel placed;
                placed.footprint = instance.footprint;
                placed.reference = instance.designator;
                placed.modelPath = instance.model;
                placed.resolvedPath = instance.resolved;
                placed.side = instance.back ? BoardSide::Back : BoardSide::Front;
                placed.placement = placement;
                flatten(node, Matrix4x4d::identity(), placed.parts);
                scene.components.push_back(std::move(placed));
            }
        }
        return out;
    }

    bool closes(const board::SceneMesh& mesh) {
        // Each point numbered by where it is.
        std::vector<std::uint32_t> order(mesh.positions.size());
        std::iota(order.begin(), order.end(), std::uint32_t{0});
        const auto at = [&](std::uint32_t i) {
            const Point3f& p = mesh.positions[i];
            return std::tuple{p.x(), p.y(), p.z()};
        };
        std::ranges::sort(order, {}, at);
        std::vector<std::uint32_t> place(order.size());
        for (std::size_t k = 1; k < order.size(); ++k) {
            place[order[k]] = place[order[k - 1]] + (at(order[k]) == at(order[k - 1]) ? 0 : 1);
        }
        // Each side of each triangle, and which way it runs.
        std::vector<std::tuple<std::uint32_t, std::uint32_t, int>> sides;
        sides.reserve(mesh.indices.size());
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = place[mesh.indices[t + k]];
                const std::uint32_t b = place[mesh.indices[t + (k + 1) % 3]];
                if (a != b) {
                    sides.emplace_back(std::min(a, b), std::max(a, b), a < b ? 1 : -1);
                }
            }
        }
        std::ranges::sort(sides);
        for (std::size_t i = 0; i < sides.size();) {
            const auto [a, b, way] = sides[i];
            int net = 0;
            for (; i < sides.size() && std::get<0>(sides[i]) == a && std::get<1>(sides[i]) == b; ++i) {
                net += std::get<2>(sides[i]);
            }
            if (net != 0) {
                return false;
            }
        }
        return !sides.empty();
    }

    std::vector<std::uint8_t> serialise(Scene&& scene, bool binary) {
        board::Scene3d& model = scene.scene;
        std::vector<std::uint8_t> buffer;
        std::vector<std::string> accessors;
        std::vector<std::string> views;
        const auto view = [&](std::size_t offset, std::size_t length, int target) {
            views.push_back(std::format("{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{},\"target\":{}}}", offset, length, target));
            return views.size() - 1;
        };
        // An accessor of `count` vectors of `size` floats, from `data`.
        const auto floats = [&](const float* data, std::size_t count, std::size_t size, std::string extra) {
            const std::size_t offset = buffer.size();
            appendValues(buffer, std::span<const float>(data, count * size));
            const std::size_t made = view(offset, buffer.size() - offset, 34962);
            accessors.push_back(std::format("{{\"bufferView\":{},\"componentType\":5126,\"count\":{},\"type\":\"VEC{}\"{}}}", made, count, size, extra));
            return accessors.size() - 1;
        };
        // An accessor for triangles' corners.
        const auto corners = [&](std::span<const std::uint32_t> indices) {
            const std::size_t offset = buffer.size();
            appendValues(buffer, indices);
            const std::size_t indexView = view(offset, buffer.size() - offset, 34963);
            accessors.push_back(std::format("{{\"bufferView\":{},\"componentType\":5125,\"count\":{},\"type\":\"SCALAR\"}}", indexView, indices.size()));
            return accessors.size() - 1;
        };

        static_assert(sizeof(Point3f) == 3 * sizeof(float) && sizeof(Point2f) == 2 * sizeof(float));
        std::vector<std::string> meshes;
        for (board::SceneMesh& mesh : model.meshes) {
            // Positions, with their bounds; normals; places in the images.
            std::array<float, 3> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
            std::array<float, 3> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
            for (const Point3f& p : mesh.positions) {
                for (std::size_t k = 0; k < 3; ++k) {
                    low[k] = std::min(low[k], p[k]);
                    high[k] = std::max(high[k], p[k]);
                }
            }
            const std::size_t count = mesh.positions.size();
            const std::size_t positions = floats(reinterpret_cast<const float*>(mesh.positions.data()), count, 3,
                                                 std::format(",\"min\":[{},{},{}],\"max\":[{},{},{}]", number(low[0]), number(low[1]), number(low[2]),
                                                             number(high[0]), number(high[1]), number(high[2])));
            const std::size_t normals = floats(reinterpret_cast<const float*>(mesh.normals.data()), mesh.normals.size(), 3, "");
            const std::string uv = mesh.texcoords.empty()
                                       ? std::string()
                                       : std::format(",\"TEXCOORD_0\":{}", floats(reinterpret_cast<const float*>(mesh.texcoords.data()), mesh.texcoords.size(), 2, ""));
            std::string primitives;
            for (const board::SceneMesh::Primitive& primitive : mesh.primitives) {
                const std::span<const std::uint32_t> indices(mesh.indices.data() + 3 * static_cast<std::size_t>(primitive.firstTriangle),
                                                             3 * static_cast<std::size_t>(primitive.triangleCount));
                primitives += std::format("{}{{\"attributes\":{{\"POSITION\":{},\"NORMAL\":{}{}}},\"indices\":{},\"material\":{},\"mode\":4}}",
                                          primitives.empty() ? "" : ",", positions, normals, uv, corners(indices), primitive.material);
            }
            meshes.push_back(std::format("{{\"name\":{},\"primitives\":[{}]}}", jsonString(mesh.name), primitives));
            mesh = board::SceneMesh{};
        }

        // Images, each a texture.
        std::vector<std::string> images;
        std::vector<std::string> textures;
        for (const board::SceneTexture& texture : model.textures) {
            while (buffer.size() % 4 != 0) {
                buffer.push_back(0);
            }
            const std::size_t offset = buffer.size();
            buffer.insert(buffer.end(), texture.bytes.begin(), texture.bytes.end());
            views.push_back(std::format("{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{}}}", offset, texture.bytes.size()));
            while (buffer.size() % 4 != 0) {
                buffer.push_back(0);
            }
            images.push_back(std::format("{{\"bufferView\":{},\"mimeType\":{}}}", views.size() - 1, jsonString(texture.mimeType)));
            textures.push_back(std::format("{{\"sampler\":0,\"source\":{}}}", images.size() - 1));
        }

        // Materials: the colour linear, as glTF has it, each image in place
        // of its value.
        bool specularUsed = false;
        std::vector<std::string> materials;
        for (std::size_t m = 0; m < model.materials.size(); ++m) {
            const board::SceneMaterial& material = model.materials[m];
            // The colour as given where build() kept it, else the material's.
            const bool exact = scene.colours.size() == model.materials.size();
            std::string out = std::format("{{\"name\":{},\"pbrMetallicRoughness\":{{", jsonString(material.name));
            const double alpha = exact ? scene.colours[m][3] : std::clamp(static_cast<double>(material.baseColour[3]), 0.0, 1.0);
            if (material.baseColourTexture) {
                out += std::format("\"baseColorFactor\":[1,1,1,1],\"baseColorTexture\":{{\"index\":{}}},", *material.baseColourTexture);
            } else {
                const auto linear = [&](std::size_t k) {
                    return number(srgbToLinear(exact ? scene.colours[m][k] : std::clamp(material.baseColour[k] / 255.0, 0.0, 1.0)));
                };
                out += std::format("\"baseColorFactor\":[{},{},{},{}],", linear(0), linear(1), linear(2), number(alpha));
            }
            out += std::format("\"metallicFactor\":{},\"roughnessFactor\":{}", material.metallicInTexture ? "1" : number(material.metallic),
                               material.roughnessInTexture ? "1" : number(material.roughness));
            if (material.metallicRoughnessTexture) {
                out += std::format(",\"metallicRoughnessTexture\":{{\"index\":{}}}", *material.metallicRoughnessTexture);
            }
            out += "}";
            if (material.normalTexture) {
                out += std::format(",\"normalTexture\":{{\"index\":{}}}", *material.normalTexture);
            }
            if (material.specularTexture) {
                out += std::format(",\"extensions\":{{\"KHR_materials_specular\":{{\"specularColorTexture\":{{\"index\":{}}}}}}}", *material.specularTexture);
                specularUsed = true;
            }
            if (alpha < 1.0) {
                out += ",\"alphaMode\":\"BLEND\"";
            }
            if (material.doubleSided) {
                out += ",\"doubleSided\":true";
            }
            materials.push_back(out + "}");
        }

        // Nodes, the model's turning millimetres to metres and z up to y up.
        std::vector<std::string> nodes;
        for (std::size_t i = 0; i < scene.nodes.size(); ++i) {
            const SceneNode& node = scene.nodes[i];
            std::string out = std::format("{{\"name\":{}", jsonString(node.name));
            if (i == 0) {
                out += ",\"matrix\":[0.001,0,0,0,0,0,-0.001,0,0,0.001,0,0,0,0,0,1]";
            } else if (node.matrix) {
                out += matrixOf(*node.matrix);
            }
            if (node.mesh) {
                out += std::format(",\"mesh\":{}", *node.mesh);
            }
            std::vector<std::string> extras;
            if (node.material) {
                extras.push_back(std::format("\"material\":{}", jsonString(*node.material)));
            }
            if (node.density) {
                extras.push_back(std::format("\"density\":{}", number(*node.density)));
            }
            if (!extras.empty()) {
                out += ",\"extras\":{";
                for (std::size_t k = 0; k < extras.size(); ++k) {
                    out += (k ? "," : "") + extras[k];
                }
                out += "}";
            }
            if (!node.children.empty()) {
                out += ",\"children\":[";
                for (std::size_t k = 0; k < node.children.size(); ++k) {
                    out += std::format("{}{}", k ? "," : "", node.children[k]);
                }
                out += "]";
            }
            nodes.push_back(out + "}");
        }

        // The JSON.
        const auto list = [](const std::vector<std::string>& items) {
            std::string out = "[";
            for (std::size_t i = 0; i < items.size(); ++i) {
                out += (i ? "," : "") + items[i];
            }
            return out + "]";
        };
        std::string json = std::format("{{\"asset\":{{\"version\":\"2.0\",\"generator\":\"libqicad\"}},\"scene\":0,\"scenes\":[{{\"name\":{},\"nodes\":[0]}}],\"nodes\":{}",
                                       jsonString(model.name), list(nodes));
        if (!meshes.empty()) {
            json += std::format(",\"meshes\":{},\"materials\":{},\"accessors\":{},\"bufferViews\":{}", list(meshes), list(materials), list(accessors), list(views));
            if (!images.empty()) {
                // Images tiled each way, smoothed between pixels and mipmapped.
                json += std::format(",\"images\":{},\"textures\":{},\"samplers\":[{{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":10497,\"wrapT\":10497}}]",
                                    list(images), list(textures));
            }
            if (specularUsed) {
                json += ",\"extensionsUsed\":[\"KHR_materials_specular\"]";
            }
            if (binary) {
                json += std::format(",\"buffers\":[{{\"byteLength\":{}}}]", buffer.size());
            } else {
                json += std::format(",\"buffers\":[{{\"byteLength\":{},\"uri\":\"data:application/octet-stream;base64,{}\"}}]", buffer.size(),
                                    encodeBase64(std::span<const unsigned char>(buffer.data(), buffer.size())));
            }
        }
        json += "}";

        if (!binary) {
            return std::vector<std::uint8_t>(json.begin(), json.end());
        }
        // A binary file: its header, then the JSON chunk padded with spaces and
        // the buffer's padded with zeros, each to four bytes.
        while (json.size() % 4 != 0) {
            json += ' ';
        }
        while (buffer.size() % 4 != 0) {
            buffer.push_back(0);
        }
        const std::size_t total = 12 + 8 + json.size() + (buffer.empty() ? 0 : 8 + buffer.size());
        std::vector<std::uint8_t> out;
        out.reserve(total);
        appendLittle(out, 0x46546C67u);  // "glTF"
        appendLittle(out, 2);
        appendLittle(out, static_cast<std::uint32_t>(total));
        appendLittle(out, static_cast<std::uint32_t>(json.size()));
        appendLittle(out, 0x4E4F534Au);  // "JSON"
        out.insert(out.end(), json.begin(), json.end());
        if (!buffer.empty()) {
            appendLittle(out, static_cast<std::uint32_t>(buffer.size()));
            appendLittle(out, 0x004E4942u);  // "BIN"
            out.insert(out.end(), buffer.begin(), buffer.end());
        }
        return out;
    }

    std::vector<std::uint8_t> write(const step::Model& model, double maxError, bool binary, bool estimateMaterials, std::vector<std::size_t>* uncut,
                                    std::vector<ComponentProblem>* problems, const Melting* melting, std::vector<Unmelted>* unmelted,
                                    std::vector<std::string>* textureProblems, const std::filesystem::path* imageCache) {
        return serialise(build(model, maxError, estimateMaterials, uncut, problems, melting, unmelted, textureProblems, imageCache), binary);
    }

}  // namespace qicad::detail::gltf
