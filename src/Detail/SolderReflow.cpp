#include "Detail/SolderReflow.hpp"

#include "Detail/Triangulation.hpp"

#include <algorithm>
#include <limits>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <utility>

namespace kicad::detail::reflow {

    namespace {

        using Index = std::uint32_t;
        using Triangle = std::array<Index, 3>;

        /// How a vertex may move: anywhere, not at all, along one of the
        /// problem's curves, up and down the wall where it stands (the
        /// contact line on an upright wall being a height along it), or up
        /// and down where it stands above the pad (the surface a height over
        /// the pad).
        enum class Motion { free, fixed, curve, wall, column };

        /// Bit k of Vertex::members: on curve k.  This bit: on the wall.
        constexpr std::uint32_t onWall = 1u << 31;

        /// The share of edges whose sagitta must be within the allowed error.
        constexpr double sagittaShare = 0.99;

        struct Vertex {
            Motion motion = Motion::free;
            int curve = -1;
            std::uint32_t members = 0;
            /// On the wall, how far along it the vertex may lie: the face
            /// between two corners it is on.
            double low = -std::numeric_limits<double>::infinity();
            double high = std::numeric_limits<double>::infinity();
            /// On the wall or above the pad, where it stands.
            Point2d foot{0.0, 0.0};
        };

        /// Lines the solder's edge is held to: the segments of one or more
        /// polylines.  A point split onto a pinned one stays where it is put.
        struct Curve {
            std::vector<std::array<Vector3d, 2>> segments;
            bool pinned = false;

            /// Adds the polyline through `points`, closed or not.
            void add(const std::vector<Vector3d>& points, bool closed) {
                const std::size_t n = points.size();
                for (std::size_t k = 0; k + 1 < n + (closed && n > 2 ? 1 : 0); ++k) {
                    segments.push_back({points[k], points[(k + 1) % n]});
                }
                if (n == 1) {
                    segments.push_back({points[0], points[0]});
                }
            }

            static Curve through(const std::vector<Vector3d>& points, bool closed, bool pinned) {
                Curve out;
                out.add(points, closed);
                out.pinned = pinned;
                return out;
            }
        };

        Vector3d nearestOn(const Curve& curve, const Vector3d& p, Vector3d* along = nullptr) {
            Vector3d best = curve.segments.front()[0];
            double bestDistance = std::numeric_limits<double>::max();
            for (const auto& [a, b] : curve.segments) {
                const Vector3d d = b - a;
                const double dd = d.dot(d);
                const double t = dd > 0.0 ? std::clamp((p - a).dot(d) / dd, 0.0, 1.0) : 0.0;
                const Vector3d c = a + d * t;
                const double distance = (p - c).magnitude();
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = c;
                    if (along) {
                        *along = dd > 0.0 ? d / std::sqrt(dd) : Vector3d{0.0, 0.0, 0.0};
                    }
                }
            }
            return best;
        }

        /// The nearest point of a wall's profile to `p`, the way into the
        /// solder there, the way along it, and how far along it is.
        struct WallHit {
            Point2d at;
            Vector2d normal;
            Vector2d along;
            double run = 0.0;
        };

        WallHit nearestOn(const Wall& wall, const Point2d& p, double low = -std::numeric_limits<double>::infinity(),
                          double high = std::numeric_limits<double>::infinity()) {
            if (wall.radius > 0.0) {
                const Vector2d out = (p - wall.centre).normalised();
                const Vector2d radial = out.magnitude() > 0.0 ? out : Vector2d{1.0, 0.0};
                double turn = std::atan2(radial.y(), radial.x());
                if (turn < 0.0) {
                    turn += 2.0 * std::numbers::pi;
                }
                return WallHit{wall.centre + radial * wall.radius, radial, Vector2d{-radial.y(), radial.x()}, turn * wall.radius};
            }
            WallHit best{wall.profile.front(), {0.0, 0.0}, {1.0, 0.0}, 0.0};
            double bestDistance = std::numeric_limits<double>::max();
            const std::size_t n = wall.profile.size();
            const std::size_t segments = wall.closed ? n : n - 1;
            double so = 0.0;
            for (std::size_t k = 0; k < segments; ++k) {
                const Point2d& a = wall.profile[k];
                const Point2d& b = wall.profile[(k + 1) % n];
                const Vector2d d = b - a;
                const double dd = d.dot(d);
                if (!(dd > 0.0)) {
                    continue;
                }
                const double piece = std::sqrt(dd);
                if (so + piece < low || so > high) {
                    so += piece;
                    continue;
                }
                const double t = std::clamp(std::clamp((p - a).dot(d) / dd, 0.0, 1.0), (low - so) / piece, (high - so) / piece);
                const Point2d c = a + d * t;
                const double distance = (p - c).magnitude();
                if (distance < bestDistance) {
                    bestDistance = distance;
                    const Vector2d unit = d / piece;
                    best = WallHit{c, Vector2d{unit.y(), -unit.x()}, unit, so + t * piece};
                }
                so += piece;
            }
            return best;
        }

        double length(const std::vector<Point2d>& line, bool closed);
        Point2d along(const std::vector<Point2d>& line, bool closed, double fraction);

        double wallLength(const Wall& wall) { return wall.radius > 0.0 ? 2.0 * std::numbers::pi * wall.radius : length(wall.profile, wall.closed); }

        /// The point `fraction` of the way along a wall's foot.
        Point2d wallPoint(const Wall& wall, double fraction) {
            if (wall.radius > 0.0) {
                const double turn = 2.0 * std::numbers::pi * fraction;
                return wall.centre + Point2d{std::cos(turn), std::sin(turn)} * wall.radius;
            }
            return along(wall.profile, wall.closed, fraction);
        }

        /// How far it is along a wall from one point of it to another, the
        /// shorter way round for a loop.
        double runBetween(const Wall& wall, double perimeter, double from, double to) {
            double d = to - from;
            if (wall.closed) {
                d -= perimeter * std::round(d / perimeter);
            }
            return d;
        }

        Point2d flat(const Vector3d& v) { return Point2d{v.x(), v.y()}; }

        std::vector<double> corners(const std::vector<Point2d>& line, bool closed);

        std::pair<Index, Index> edgeKey(Index a, Index b) { return a < b ? std::pair{a, b} : std::pair{b, a}; }

        /// Stations along a line, as fractions: its corners, then `even`
        /// evenly spaced ones not within `gap` of another (0 and, for an open
        /// line, 1 always).
        std::vector<double> stationsOf(const std::vector<Point2d>& line, bool closed, int even, double gap, const std::vector<double>& also = {}) {
            std::vector<double> kept = corners(line, closed);
            kept.insert(kept.end(), also.begin(), also.end());
            kept.push_back(0.0);
            if (!closed) {
                kept.push_back(1.0);
            }
            for (int k = 1; k < even; ++k) {
                const double s = static_cast<double>(k) / even;
                if (std::ranges::none_of(kept, [&](double t) { return std::abs(t - s) < gap || (closed && std::abs(t - s) > 1.0 - gap); })) {
                    kept.push_back(s);
                }
            }
            std::ranges::sort(kept);
            kept.erase(std::unique(kept.begin(), kept.end()), kept.end());
            return kept;
        }

        double length(const std::vector<Point2d>& line, bool closed) {
            double total = 0.0;
            const std::size_t n = line.size();
            for (std::size_t k = 0; k + 1 < n + (closed ? 1 : 0); ++k) {
                total += (line[(k + 1) % n] - line[k]).magnitude();
            }
            return total;
        }

        /// The point `fraction` of the way along `line`.
        Point2d along(const std::vector<Point2d>& line, bool closed, double fraction) {
            const double total = length(line, closed);
            double left = std::clamp(fraction, 0.0, 1.0) * total;
            const std::size_t n = line.size();
            for (std::size_t k = 0; k + 1 < n + (closed ? 1 : 0); ++k) {
                const Point2d& a = line[k];
                const Point2d& b = line[(k + 1) % n];
                const double piece = (b - a).magnitude();
                if (left <= piece && piece > 0.0) {
                    return a + (b - a) * (left / piece);
                }
                left -= piece;
            }
            return closed ? line.front() : line.back();
        }

        /// Where each corner of `line` lies along it, as a fraction, where it
        /// turns by more than a twelfth of a turn.
        std::vector<double> corners(const std::vector<Point2d>& line, bool closed) {
            std::vector<double> out;
            const double total = length(line, closed);
            const std::size_t n = line.size();
            double so = 0.0;
            for (std::size_t k = 0; k < n; ++k) {
                if (k > 0) {
                    so += (line[k] - line[k - 1]).magnitude();
                }
                if (!closed && (k == 0 || k + 1 == n)) {
                    continue;
                }
                const Vector2d in = (line[k] - line[(k + n - 1) % n]).normalised();
                const Vector2d out2 = (line[(k + 1) % n] - line[k]).normalised();
                if (std::acos(std::clamp(in.dot(out2), -1.0, 1.0)) > std::numbers::pi / 6.0) {
                    out.push_back(so / total);
                }
            }
            return out;
        }

        /// The problem: a mesh of the free surface and what holds it.
        class Problem {
        public:
            std::vector<Vector3d> at;
            std::vector<Vertex> vertices;
            std::vector<Triangle> triangles;
            std::vector<Curve> curves;
            std::optional<Wall> wall;
            double perimeter = 0.0;
            double cosAngle = 1.0;
            /// ±1/ℓ², or 0.
            double gravity = 0.0;
            double target = 0.0;
            double angle = 0.0;
            /// Whether points split from free ones move only up and down.
            bool upright = false;

            Index add(const Vector3d& p, Motion motion, std::uint32_t members, int curve = -1) {
                at.push_back(p);
                vertices.push_back(Vertex{motion, curve, members});
                return static_cast<Index>(at.size() - 1);
            }

            /// Recomputes what follows from the triangles.
            void topology() {
                std::map<std::pair<Index, Index>, int> seen;
                for (const Triangle& t : triangles) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        ++seen[edgeKey(t[k], t[(k + 1) % 3])];
                    }
                }
                _next.assign(at.size(), -1);
                _previous.assign(at.size(), -1);
                _contact.clear();
                _boundary.clear();
                _neighbours.assign(at.size(), {});
                _faces.clear();
                for (const Triangle& t : triangles) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        auto& pair = _faces.try_emplace(edgeKey(t[k], t[(k + 1) % 3]), std::array<int, 2>{-1, -1}).first->second;
                        pair[pair[0] < 0 ? 0 : 1] = static_cast<int>(&t - triangles.data());
                    }
                }
                for (const Triangle& t : triangles) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        const Index a = t[k];
                        const Index b = t[(k + 1) % 3];
                        _neighbours[a].push_back(b);
                        _neighbours[b].push_back(a);
                        if (seen[edgeKey(a, b)] == 1) {
                            _next[a] = static_cast<int>(b);
                            _previous[b] = static_cast<int>(a);
                            _boundary.emplace_back(a, b, static_cast<Index>(&t - triangles.data()));
                            if ((vertices[a].members & onWall) && (vertices[b].members & onWall)) {
                                _contact.emplace_back(a, b, static_cast<Index>(&t - triangles.data()));
                            }
                        }
                    }
                }
                for (auto& list : _neighbours) {
                    std::ranges::sort(list);
                    list.erase(std::unique(list.begin(), list.end()), list.end());
                }
            }

            /// `p` moved onto what vertex `i` is held to.
            Vector3d project(Index i, const Vector3d& p) const {
                const Vertex& v = vertices[i];
                switch (v.motion) {
                    case Motion::free:
                        // Not into the pad or board: where the fillet's
                        // pressure is low the pad's corners stop it.
                        return Vector3d{p.x(), p.y(), std::max(p.z(), 0.0)};
                    case Motion::fixed:
                        return at[i];
                    case Motion::curve:
                        return nearestOn(curves[static_cast<std::size_t>(v.curve)], p);
                    case Motion::wall:
                        return Vector3d{v.foot.x(), v.foot.y(), std::clamp(p.z(), wall->bottom, wall->top)};
                    case Motion::column:
                        return Vector3d{v.foot.x(), v.foot.y(), std::max(p.z(), 0.0)};
                }
                return p;
            }

            /// `g` at vertex `i` with what its hold forbids taken away.
            Vector3d tangent(Index i, const Vector3d& g, const std::vector<Vector3d>& where) const {
                const Vertex& v = vertices[i];
                switch (v.motion) {
                    case Motion::free:
                        return g;
                    case Motion::fixed:
                        return Vector3d{0.0, 0.0, 0.0};
                    case Motion::curve: {
                        Vector3d way;
                        nearestOn(curves[static_cast<std::size_t>(v.curve)], where[i], &way);
                        return way * g.dot(way);
                    }
                    case Motion::wall:
                    case Motion::column:
                        return Vector3d{0.0, 0.0, g.z()};
                }
                return g;
            }

            struct Measure {
                double energy = 0.0;
                double volume = 0.0;
                double free = 0.0;
                double wetted = 0.0;
            };

            Measure measure(const std::vector<Vector3d>& p) const {
                Measure m;
                double moment = 0.0;
                for (const Triangle& t : triangles) {
                    const Vector3d& a = p[t[0]];
                    const Vector3d& b = p[t[1]];
                    const Vector3d& c = p[t[2]];
                    const Vector3d n = (b - a).cross(c - a);
                    m.free += n.magnitude() / 2.0;
                    m.volume += a.dot(b.cross(c)) / 6.0;
                    const double q = a.z() * a.z() + b.z() * b.z() + c.z() * c.z() + a.z() * b.z() + a.z() * c.z() + b.z() * c.z();
                    moment += n.z() * q / 24.0;
                }
                // The wetted area is the area under the contact line on the
                // wall unrolled flat: the run along the wall from b back to a
                // (the solder on the wall's right, the line running against
                // it) times the mean height over the wall's foot.
                for (const auto& [i, j, t] : _contact) {
                    const Vector3d& a = p[i];
                    const Vector3d& b = p[j];
                    m.volume += (a.z() + b.z()) * (a.x() * b.y() - a.y() * b.x()) / 6.0;
                    const double run = runBetween(*wall, perimeter, nearestOn(*wall, flat(b)).run, nearestOn(*wall, flat(a)).run);
                    m.wetted += run * (a.z() + b.z() - 2.0 * wall->bottom) / 2.0;
                }
                m.energy = m.free - cosAngle * m.wetted + gravity * moment;
                return m;
            }

            /// The gradients of the energy and the volume.
            void gradients(const std::vector<Vector3d>& p, std::vector<Vector3d>& energy, std::vector<Vector3d>& volume) const {
                energy.assign(p.size(), Vector3d{0.0, 0.0, 0.0});
                volume.assign(p.size(), Vector3d{0.0, 0.0, 0.0});
                for (const Triangle& t : triangles) {
                    const Vector3d& a = p[t[0]];
                    const Vector3d& b = p[t[1]];
                    const Vector3d& c = p[t[2]];
                    const Vector3d n = (b - a).cross(c - a);
                    const double twice = n.magnitude();
                    if (twice > 0.0) {
                        const Vector3d unit = n / twice;
                        energy[t[0]] += unit.cross(c - b) / 2.0;
                        energy[t[1]] += unit.cross(a - c) / 2.0;
                        energy[t[2]] += unit.cross(b - a) / 2.0;
                    }
                    volume[t[0]] += b.cross(c) / 6.0;
                    volume[t[1]] += c.cross(a) / 6.0;
                    volume[t[2]] += a.cross(b) / 6.0;
                    if (gravity != 0.0) {
                        const double q = a.z() * a.z() + b.z() * b.z() + c.z() * c.z() + a.z() * b.z() + a.z() * c.z() + b.z() * c.z();
                        const double k = gravity / 24.0;
                        energy[t[0]] += Vector3d{(b.y() - c.y()) * q, (c.x() - b.x()) * q, n.z() * (2.0 * a.z() + b.z() + c.z())} * k;
                        energy[t[1]] += Vector3d{(c.y() - a.y()) * q, (a.x() - c.x()) * q, n.z() * (2.0 * b.z() + a.z() + c.z())} * k;
                        energy[t[2]] += Vector3d{(a.y() - b.y()) * q, (b.x() - a.x()) * q, n.z() * (2.0 * c.z() + a.z() + b.z())} * k;
                    }
                }
                for (const auto& [i, j, t] : _contact) {
                    const Vector3d& a = p[i];
                    const Vector3d& b = p[j];
                    const double heights = a.z() + b.z();
                    const double cross = a.x() * b.y() - a.y() * b.x();
                    volume[i] += Vector3d{heights * b.y(), -heights * b.x(), cross} / 6.0;
                    volume[j] += Vector3d{-heights * a.y(), heights * a.x(), cross} / 6.0;
                    const WallHit atA = nearestOn(*wall, flat(a));
                    const WallHit atB = nearestOn(*wall, flat(b));
                    const double run = runBetween(*wall, perimeter, atB.run, atA.run);
                    const double rise = (heights - 2.0 * wall->bottom) / 2.0;
                    energy[i] -= Vector3d{atA.along.x() * rise, atA.along.y() * rise, run / 2.0} * cosAngle;
                    energy[j] -= Vector3d{-atB.along.x() * rise, -atB.along.y() * rise, run / 2.0} * cosAngle;
                }
            }

            /// Moves the vertices along the volume's gradient until the
            /// volume is the target: those whose hold lets them move that way
            /// (not those pressed onto the pad, or against a wall's top or
            /// bottom).
            void correctVolume(std::vector<Vector3d>& p) const {
                std::vector<Vector3d> e;
                std::vector<Vector3d> v;
                for (int pass = 0; pass < 8; ++pass) {
                    const double now = measure(p).volume;
                    if (std::abs(now - target) <= 1e-13 * std::max(1.0, std::abs(target))) {
                        return;
                    }
                    gradients(p, e, v);
                    const double sign = target > now ? 1.0 : -1.0;
                    double norm = 0.0;
                    for (Index i = 0; i < p.size(); ++i) {
                        v[i] = tangent(i, v[i], p);
                        const double size = v[i].magnitude();
                        if (vertices[i].motion != Motion::fixed && vertices[i].motion != Motion::free && size > 0.0) {
                            const double probe = 1e-9;
                            v[i] = (project(i, p[i] + v[i] * (sign * probe / size)) - p[i]) * (sign * size / probe);
                        }
                        norm += v[i].dot(v[i]);
                    }
                    if (!(norm > 0.0)) {
                        return;
                    }
                    const double step = (target - now) / norm;
                    for (Index i = 0; i < p.size(); ++i) {
                        p[i] = project(i, p[i] + v[i] * step);
                    }
                }
            }

            /// The force at each vertex at `p`, with the volume held: the
            /// energy's gradient less the multiplier times the volume's,
            /// both as each vertex's hold allows, reversed.  Returns the
            /// multiplier.
            double forces(const std::vector<Vector3d>& p, std::vector<Vector3d>& out) const {
                std::vector<Vector3d> e;
                std::vector<Vector3d> v;
                gradients(p, e, v);
                double ev = 0.0;
                double vv = 0.0;
                for (Index i = 0; i < p.size(); ++i) {
                    e[i] = tangent(i, e[i], p);
                    v[i] = tangent(i, v[i], p);
                    ev += e[i].dot(v[i]);
                    vv += v[i].dot(v[i]);
                }
                const double lambda = vv > 0.0 ? ev / vv : 0.0;
                out.resize(p.size());
                for (Index i = 0; i < p.size(); ++i) {
                    out[i] = (e[i] - v[i] * lambda) * -1.0;
                    // What of it the hold lets the vertex follow, as a short
                    // move shows: none past a curve's end or a wall's top.
                    const double size = out[i].magnitude();
                    if (vertices[i].motion != Motion::fixed && (vertices[i].motion != Motion::free || p[i].z() <= 0.0) && size > 0.0) {
                        const double probe = 1e-9;
                        out[i] = (project(i, p[i] + out[i] * (probe / size)) - p[i]) * (size / probe);
                    }
                }
                return lambda;
            }

            /// Each vertex's share of the surface's area.
            std::vector<double> shares(const std::vector<Vector3d>& p) const {
                std::vector<double> out(p.size(), 0.0);
                for (const Triangle& t : triangles) {
                    const double area = (p[t[1]] - p[t[0]]).cross(p[t[2]] - p[t[0]]).magnitude() / 2.0;
                    for (const Index i : t) {
                        out[i] += area / 3.0;
                    }
                }
                return out;
            }

            /// Conjugate gradients on the energy with the volume held; the
            /// multiplier and the residual (the largest force over a vertex's
            /// share of area, against the multiplier) at the end.
            std::pair<double, double> relax(int steps, int& taken) {
                correctVolume(at);
                double energy = measure(at).energy;
                std::vector<Vector3d> f;
                std::vector<Vector3d> previous;
                std::vector<Vector3d> previousZ;
                std::vector<Vector3d> z(at.size());
                std::vector<Vector3d> direction(at.size(), Vector3d{0.0, 0.0, 0.0});
                std::vector<Vector3d> trial(at.size());
                double step = 0.2;
                std::vector<double> history;
                double lambda = 0.0;
                double residual = std::numeric_limits<double>::infinity();
                int still = 0;
                for (int k = 0; k < steps; ++k) {
                    lambda = forces(at, f);
                    const std::vector<double> share = shares(at);
                    double forced = 0.0;
                    double shared = 0.0;
                    for (Index i = 0; i < at.size(); ++i) {
                        if (share[i] > 0.0 && vertices[i].motion != Motion::fixed) {
                            forced += f[i].dot(f[i]);
                            shared += share[i] * share[i];
                        }
                    }
                    residual = shared > 0.0 ? std::sqrt(forced / shared) / std::max(std::abs(lambda), 1.0) : 0.0;
                    if (residual < 1e-4) {
                        break;
                    }
                    // Preconditioned by each vertex's share of the area, so
                    // that small triangles beside large ones do not slow it.
                    double mean = 0.0;
                    for (Index i = 0; i < at.size(); ++i) {
                        mean += share[i];
                    }
                    mean /= static_cast<double>(std::max<std::size_t>(at.size(), 1));
                    for (Index i = 0; i < at.size(); ++i) {
                        z[i] = share[i] > 0.0 ? f[i] * (mean / share[i]) : f[i];
                    }
                    double beta = 0.0;
                    if (!previous.empty() && k % 40 != 0) {
                        double top = 0.0;
                        double bottom = 0.0;
                        for (Index i = 0; i < at.size(); ++i) {
                            top += z[i].dot(f[i] - previous[i]);
                            bottom += previousZ[i].dot(previous[i]);
                        }
                        beta = bottom > 0.0 ? std::max(0.0, top / bottom) : 0.0;
                    }
                    double slope = 0.0;
                    for (Index i = 0; i < at.size(); ++i) {
                        direction[i] = z[i] + direction[i] * beta;
                        slope += direction[i].dot(f[i]);
                    }
                    if (!(slope > 0.0)) {
                        direction = z;
                        slope = 0.0;
                        for (Index i = 0; i < at.size(); ++i) {
                            slope += z[i].dot(f[i]);
                        }
                    }
                    previous = f;
                    previousZ = z;
                    const bool steepest = beta == 0.0;
                    bool moved = false;
                    for (int tries = 0; tries < 30; ++tries) {
                        for (Index i = 0; i < at.size(); ++i) {
                            trial[i] = project(i, at[i] + direction[i] * step);
                        }
                        correctVolume(trial);
                        const double now = measure(trial).energy;
                        if (now <= energy - 1e-4 * step * slope) {
                            still = energy - now < 1e-15 * std::max(1.0, std::abs(energy)) ? still + 1 : 0;
                            energy = now;
                            history.push_back(energy);
                            at.swap(trial);
                            moved = true;
                            step *= 1.6;
                            break;
                        }
                        step /= 2.0;
                    }
                    ++taken;
                    if (!moved && !steepest) {
                        // Start again downhill.
                        previous.clear();
                        std::ranges::fill(direction, Vector3d{0.0, 0.0, 0.0});
                        step = 0.2;
                        continue;
                    }
                    if (!moved || still > 20) {
                        break;
                    }
                    // Settled: the energy no longer falls, as where a corner
                    // of the wall leaves forces that steps cannot take away.
                    if (history.size() > 50 && history[history.size() - 51] - energy < 1e-9 * std::max(std::abs(energy), 1e-12)) {
                        break;
                    }
                }
                return {lambda, residual};
            }

            /// Vertex averaging: each vertex moved toward the middle of its
            /// neighbours across the surface (along its curve, or along the
            /// wall), which keeps the shape but evens the triangles.
            void smooth() {
                std::vector<Vector3d> normal(at.size(), Vector3d{0.0, 0.0, 0.0});
                for (const Triangle& t : triangles) {
                    const Vector3d n = (at[t[1]] - at[t[0]]).cross(at[t[2]] - at[t[0]]);
                    for (const Index i : t) {
                        normal[i] += n;
                    }
                }
                std::vector<Vector3d> moved = at;
                for (Index i = 0; i < at.size(); ++i) {
                    const Vertex& v = vertices[i];
                    if (v.motion == Motion::free) {
                        Vector3d middle{0.0, 0.0, 0.0};
                        for (const Index j : _neighbours[i]) {
                            middle += at[j];
                        }
                        middle /= static_cast<double>(_neighbours[i].size());
                        const Vector3d n = normal[i].normalised();
                        Vector3d d = middle - at[i];
                        d -= n * d.dot(n);
                        moved[i] = project(i, at[i] + d * 0.5);
                    } else if (v.motion == Motion::curve && !(v.members & onWall)) {
                        if (_next[i] < 0 || _previous[i] < 0) {
                            continue;
                        }
                        const Vector3d middle = (at[static_cast<Index>(_next[i])] + at[static_cast<Index>(_previous[i])]) / 2.0;
                        const Vector3d d = middle - at[i];
                        moved[i] = project(i, at[i] + d * 0.5);
                    }
                }
                at.swap(moved);
            }

            /// Each triangle split in four at its edges' midpoints, each new
            /// point held as the edge's ends both are.
            void subdivide() {
                std::map<std::pair<Index, Index>, int> uses;
                for (const Triangle& t : triangles) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        ++uses[edgeKey(t[k], t[(k + 1) % 3])];
                    }
                }
                std::map<std::pair<Index, Index>, Index> middles;
                const auto middle = [&](Index a, Index b) {
                    const auto key = edgeKey(a, b);
                    if (const auto found = middles.find(key); found != middles.end()) {
                        return found->second;
                    }
                    const Vector3d p = (at[a] + at[b]) / 2.0;
                    Index made = 0;
                    const std::uint32_t both = vertices[a].members & vertices[b].members;
                    if (uses[key] == 1 && (both & onWall)) {
                        made = add(p, Motion::wall, onWall);
                        const Vertex& face = vertices[a].motion == Motion::wall ? vertices[a] : vertices[b];
                        vertices[made].low = face.low;
                        vertices[made].high = face.high;
                        vertices[made].foot = nearestOn(*wall, flat(p), face.low, face.high).at;
                        at[made] = project(made, p);
                    } else if (uses[key] == 1 && (both & ~onWall)) {
                        int curve = 0;
                        while (!(both & (1u << curve))) {
                            ++curve;
                        }
                        made = add(p, Motion::curve, 1u << curve, curve);
                        at[made] = project(made, p);
                        if (curves[static_cast<std::size_t>(curve)].pinned) {
                            vertices[made].motion = Motion::fixed;
                        }
                    } else if (upright) {
                        made = add(p, Motion::column, 0);
                        vertices[made].foot = flat(p);
                    } else {
                        made = add(p, Motion::free, 0);
                    }
                    middles.emplace(key, made);
                    return made;
                };
                std::vector<Triangle> split;
                split.reserve(triangles.size() * 4);
                for (const Triangle t : triangles) {
                    const Index ab = middle(t[0], t[1]);
                    const Index bc = middle(t[1], t[2]);
                    const Index ca = middle(t[2], t[0]);
                    split.push_back({t[0], ab, ca});
                    split.push_back({ab, t[1], bc});
                    split.push_back({ca, bc, t[2]});
                    split.push_back({ab, bc, ca});
                }
                triangles = std::move(split);
                topology();
            }

            /// The greatest sagitta of an edge: its length times the angle
            /// between its ends' normals, over eight.
            /// With `share` below 1, the sagitta that share of the edges'
            /// are within.
            double sagitta(double share = 1.0) const {
                std::vector<Vector3d> normal(at.size(), Vector3d{0.0, 0.0, 0.0});
                for (const Triangle& t : triangles) {
                    const Vector3d n = (at[t[1]] - at[t[0]]).cross(at[t[2]] - at[t[0]]);
                    for (const Index i : t) {
                        normal[i] += n;
                    }
                }
                std::vector<double> all;
                for (Index i = 0; i < at.size(); ++i) {
                    for (const Index j : _neighbours[i]) {
                        if (j > i) {
                            const double turn = normal[i].angleTo(normal[j]).radians();
                            all.push_back((at[j] - at[i]).magnitude() * turn / 8.0);
                        }
                    }
                }
                if (all.empty()) {
                    return 0.0;
                }
                const auto k = static_cast<std::ptrdiff_t>(std::clamp(share, 0.0, 1.0) * static_cast<double>(all.size() - 1));
                std::ranges::nth_element(all, all.begin() + k);
                return all[static_cast<std::size_t>(k)];
            }

            Report report(double lambda, double residual) const {
                Report r;
                const Measure m = measure(at);
                r.volume = m.volume;
                r.target = target;
                r.pressure = lambda;
                r.wetted = m.wetted;
                r.residual = residual;
                r.sagitta = sagitta(sagittaShare);
                r.sagittaMax = sagitta();
                for (const Vector3d& p : at) {
                    r.height = std::max(r.height, p.z());
                }
                double sum = 0.0;
                int count = 0;
                r.padAngleLow = std::numbers::pi;
                for (const auto& [i, j, t] : _boundary) {
                    if (at[i].z() == 0.0 && at[j].z() == 0.0 && (vertices[i].members & 1u) && (vertices[j].members & 1u)) {
                        const double a = edgeAngle(i, j, t, Vector3d{0.0, 0.0, 1.0});
                        r.padAngleLow = std::min(r.padAngleLow, a);
                        r.padAngleHigh = std::max(r.padAngleHigh, a);
                        sum += a;
                        ++count;
                    }
                }
                r.padAngleMean = count ? sum / count : 0.0;
                if (wall) {
                    sum = 0.0;
                    count = 0;
                    r.wallLow = wall->top;
                    for (const auto& [i, j, t] : _contact) {
                        r.wallLow = std::min({r.wallLow, at[i].z(), at[j].z()});
                        r.wallHigh = std::max({r.wallHigh, at[i].z(), at[j].z()});
                        const double margin = 1e-9;
                        if ((vertices[i].motion != Motion::wall || vertices[j].motion != Motion::wall) || at[i].z() >= wall->top - margin ||
                            at[j].z() >= wall->top - margin || at[i].z() <= wall->bottom + margin || at[j].z() <= wall->bottom + margin) {
                            continue;
                        }
                        const WallHit hit = nearestOn(*wall, (flat(at[i]) + flat(at[j])) / 2.0);
                        const Vector3d into{hit.normal.x(), hit.normal.y(), 0.0};
                        const double a = edgeAngle(i, j, t, into);
                        sum += a;
                        ++count;
                        r.wallAngleError = std::max(r.wallAngleError, std::abs(a - angle));
                    }
                    r.wallAngleMean = count ? sum / count : 0.0;
                }
                return r;
            }

            Joint solve(const Settings& settings) {
                topology();
                Joint out;
                int taken = 0;
                auto [lambda, residual] = relax(settings.iterations, taken);
                int level = 0;
                while (level < settings.maxLevels && sagitta(sagittaShare) > settings.maxError && triangles.size() * 4 <= settings.maxTriangles) {
                    subdivide();
                    for (std::size_t k = 0; k < 3; ++k) {
                        smooth();
                    }
                    std::tie(lambda, residual) = relax(settings.iterations, taken);
                    for (int k = 0; k < 2; ++k) {
                        smooth();
                    }
                    std::tie(lambda, residual) = relax(settings.iterations, taken);
                    ++level;
                }
                out.report = report(lambda, residual);
                out.report.levels = level;
                out.report.steps = taken;
                out.surface.points = at;
                out.surface.triangles = triangles;
                return out;
            }

            /// The solder as a closed surface: the free surface, its normals
            /// the mean of its triangles' about each point; beneath it the
            /// pad, flat, facing down; and up the wall from the pad's plane
            /// to the solder's edge, flat strips facing the wall.  None when
            /// the pad's face cannot be divided into triangles.
            std::optional<Surface> closedSurface() const {
                Surface out;
                std::vector<Vector3d> normal(at.size(), Vector3d{0.0, 0.0, 0.0});
                for (const Triangle& t : triangles) {
                    const Vector3d n = (at[t[1]] - at[t[0]]).cross(at[t[2]] - at[t[0]]);
                    for (const Index i : t) {
                        normal[i] += n;
                    }
                }
                for (Index i = 0; i < at.size(); ++i) {
                    out.points.push_back(at[i]);
                    out.normals.push_back(normal[i].magnitude() > 0.0 ? normal[i].normalised() : Vector3d{0.0, 0.0, 1.0});
                }
                out.triangles = triangles;
                const auto point = [&](const Vector3d& p, const Vector3d& n) {
                    out.points.push_back(p);
                    out.normals.push_back(n);
                    return static_cast<Index>(out.points.size() - 1);
                };
                // The pad: the free surface's edge seen from above, its loops
                // turning as the surface's (outer ones anticlockwise), a point
                // where the edge rises straight up taken once.
                std::vector<bool> done(at.size(), false);
                std::vector<std::vector<Point2d>> loops;
                for (const auto& [first, second, t] : _boundary) {
                    if (done[first]) {
                        continue;
                    }
                    std::vector<Point2d> loop;
                    Index i = first;
                    while (!done[i]) {
                        done[i] = true;
                        const Point2d p = flat(at[i]);
                        if (loop.empty() || (p - loop.back()).magnitude() > 1e-12) {
                            loop.push_back(p);
                        }
                        if (_next[i] < 0) {
                            return std::nullopt;
                        }
                        i = static_cast<Index>(_next[i]);
                    }
                    if (i != first) {
                        return std::nullopt;
                    }
                    while (loop.size() > 1 && (loop.front() - loop.back()).magnitude() <= 1e-12) {
                        loop.pop_back();
                    }
                    if (loop.size() >= 3) {
                        loops.push_back(std::move(loop));
                    }
                }
                std::vector<Index> flatPoint;
                for (const auto& loop : loops) {
                    for (const Point2d& p : loop) {
                        flatPoint.push_back(point(Vector3d{p.x(), p.y(), 0.0}, Vector3d{0.0, 0.0, -1.0}));
                    }
                }
                std::vector<std::array<std::uint32_t, 3>> pad = triangulated(loops);
                // Points along one line of the edge (a side divided as the
                // mesh was refined), the middle one a rounding error inside
                // it, can give a sliver of no area outside the edge, which then
                // runs the wrong way and the bottom does not close; the
                // constrained Delaunay triangulation leaves it out.
                std::set<std::pair<std::uint32_t, std::uint32_t>> sides;
                std::uint32_t count = 0;
                for (const auto& loop : loops) {
                    const auto n = static_cast<std::uint32_t>(loop.size());
                    for (std::uint32_t k = 0; k < n; ++k) {
                        sides.emplace(count + k, count + (k + 1) % n);
                    }
                    count += n;
                }
                const auto backward = [&](const std::array<std::uint32_t, 3>& t) {
                    return sides.contains({t[1], t[0]}) || sides.contains({t[2], t[1]}) || sides.contains({t[0], t[2]});
                };
                if (std::ranges::any_of(pad, backward)) {
                    const ConstrainedTriangulation delaunay(loops);
                    if (delaunay.points().size() == count && !delaunay.triangles().empty()) {
                        pad.clear();
                        for (const auto& t : delaunay.triangles()) {
                            pad.push_back(t.corners);
                        }
                    }
                }
                if (pad.empty()) {
                    return std::nullopt;
                }
                for (const auto& t : pad) {
                    out.triangles.push_back({flatPoint[t[0]], flatPoint[t[2]], flatPoint[t[1]]});
                }
                // The wall beneath each edge along it: the strip from the
                // pad's plane up to the edge, and where the edge comes down
                // straight from it at a crossing of the pad's edge, the points
                // along that too.
                const auto above = [&](const Vector3d& p) { return Vector3d{p.x(), p.y(), 0.0}; };
                const auto sameColumn = [&](Index i, Index j) { return (flat(at[i]) - flat(at[j])).magnitude() <= 1e-12; };
                for (const auto& [i, j, t] : _contact) {
                    // Down from i, then up to j.
                    std::vector<Vector3d> down{at[i]};
                    for (Index k = i; _previous[k] >= 0 && sameColumn(static_cast<Index>(_previous[k]), i) && down.size() < at.size();) {
                        k = static_cast<Index>(_previous[k]);
                        down.push_back(at[k]);
                    }
                    if (down.back().z() > 0.0) {
                        down.push_back(above(at[i]));
                    }
                    std::vector<Vector3d> up{at[j]};
                    for (Index k = j; _next[k] >= 0 && sameColumn(static_cast<Index>(_next[k]), j) && up.size() < at.size();) {
                        k = static_cast<Index>(_next[k]);
                        up.push_back(at[k]);
                    }
                    if (up.back().z() > 0.0) {
                        up.push_back(above(at[j]));
                    }
                    std::ranges::reverse(up);
                    // Newell's normal of the strip.
                    const std::array<Vector3d, 4> corner{at[j], at[i], above(at[i]), above(at[j])};
                    Vector3d n{0.0, 0.0, 0.0};
                    for (std::size_t k = 0; k < 4; ++k) {
                        n += corner[k].cross(corner[(k + 1) % 4]);
                    }
                    if (!(n.magnitude() > 0.0)) {
                        continue;
                    }
                    n = n.normalised();
                    const auto fan = [&](const Vector3d& apex, const std::vector<Vector3d>& chain) {
                        const Index from = point(apex, n);
                        Index last = point(chain.front(), n);
                        for (std::size_t k = 1; k < chain.size(); ++k) {
                            const Index next = point(chain[k], n);
                            if ((chain[k] - chain[k - 1]).cross(apex - chain[k - 1]).magnitude() > 0.0) {
                                out.triangles.push_back({from, last, next});
                            }
                            last = next;
                        }
                    };
                    fan(up.back(), down);
                    fan(down.back(), up);
                }
                return out;
            }

        private:
            std::vector<int> _next;
            std::vector<int> _previous;
            /// Edges on the boundary, from a to b as their triangle runs.
            std::vector<std::tuple<Index, Index, Index>> _boundary;
            /// Of those, the ones along the wall.
            std::vector<std::tuple<Index, Index, Index>> _contact;
            std::vector<std::vector<Index>> _neighbours;
            /// For each edge, the triangles either side of it.
            std::map<std::pair<Index, Index>, std::array<int, 2>> _faces;

        public:
            /// The angle the surface meets a solid at along boundary edge
            /// (a, b) of triangle t, the solid's normal into the solder being
            /// `into`: the angle t's normal makes with it, carried out to the
            /// edge from the next triangle in (a triangle's normal belongs a
            /// third of the way across it, so this is good to second order).
            double edgeAngle(Index a, Index b, Index t, const Vector3d& into) const {
                const auto angleOf = [&](Index k) {
                    const Triangle& f = triangles[k];
                    const Vector3d n = (at[f[1]] - at[f[0]]).cross(at[f[2]] - at[f[0]]).normalised();
                    return std::acos(std::clamp(n.dot(into), -1.0, 1.0));
                };
                const Vector3d line = (at[b] - at[a]).normalised();
                const auto distance = [&](Index k) {
                    const Triangle& f = triangles[k];
                    const Vector3d centre = (at[f[0]] + at[f[1]] + at[f[2]]) / 3.0 - at[a];
                    return (centre - line * centre.dot(line)).magnitude();
                };
                const double first = angleOf(t);
                const double near = distance(t);
                const Triangle& f = triangles[t];
                Index c = f[0];
                for (const Index k : f) {
                    if (k != a && k != b) {
                        c = k;
                    }
                }
                int best = -1;
                double far = near;
                for (const auto& edge : {edgeKey(b, c), edgeKey(c, a)}) {
                    const auto found = _faces.find(edge);
                    if (found == _faces.end()) {
                        continue;
                    }
                    for (const int k : found->second) {
                        if (k >= 0 && static_cast<Index>(k) != t && distance(static_cast<Index>(k)) > far) {
                            far = distance(static_cast<Index>(k));
                            best = k;
                        }
                    }
                }
                if (best < 0 || far < near * 1.2) {
                    return first;
                }
                const double second = angleOf(static_cast<Index>(best));
                return first - (second - first) * near / (far - near);
            }
        };

        void configure(Problem& problem, const Settings& settings, double volume) {
            problem.target = volume;
            problem.angle = settings.contactAngle;
            problem.cosAngle = std::cos(settings.contactAngle);
            if (settings.capillaryLength > 0.0) {
                const double b = 1.0 / (settings.capillaryLength * settings.capillaryLength);
                problem.gravity = settings.hanging ? -b : b;
            }
        }

        double polygonArea(const std::vector<Point2d>& loop) {
            double twice = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2d& a = loop[i];
                const Point2d& b = loop[(i + 1) % loop.size()];
                twice += a.x() * b.y() - b.x() * a.y();
            }
            return twice / 2.0;
        }

    }  // namespace

    Joint dome(const std::vector<Point2d>& pad, double volume, const Settings& settings) {
        Problem problem;
        configure(problem, settings, volume);
        std::vector<Vector3d> outline;
        for (const Point2d& p : pad) {
            outline.push_back(Vector3d{p.x(), p.y(), 0.0});
        }
        problem.curves.push_back(Curve::through(outline, true, true));

        // A fan from the centroid to the corners and points between them.
        Point2d centre{0.0, 0.0};
        double area = 0.0;
        for (std::size_t i = 0; i < pad.size(); ++i) {
            const Point2d& a = pad[i];
            const Point2d& b = pad[(i + 1) % pad.size()];
            const double cross = a.x() * b.y() - b.x() * a.y();
            area += cross;
            centre += (a + b) * cross;
        }
        centre /= 3.0 * area;
        const std::vector<double> kept = stationsOf(pad, true, 8, 0.04);
        const double rise = 3.0 * volume / polygonArea(pad);
        const Index apex = problem.add(Vector3d{centre.x(), centre.y(), rise}, Motion::free, 0);
        std::vector<Index> rim;
        for (const double s : kept) {
            const Point2d p = along(pad, true, s);
            rim.push_back(problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::fixed, 1u));
        }
        for (std::size_t k = 0; k < rim.size(); ++k) {
            problem.triangles.push_back({apex, rim[k], rim[(k + 1) % rim.size()]});
        }
        return problem.solve(settings);
    }

    Joint fillet(const std::vector<Point2d>& pad, const Wall& wall, double volume, const Settings& settings) {
        Problem problem;
        configure(problem, settings, volume);
        problem.wall = wall;
        problem.wall->closed = wall.closed || wall.radius > 0.0;
        problem.perimeter = wallLength(wall);
        const bool closed = wall.closed || wall.radius > 0.0;
        std::vector<Vector3d> edge;
        for (const Point2d& p : pad) {
            edge.push_back(Vector3d{p.x(), p.y(), 0.0});
        }
        problem.curves.push_back(Curve::through(edge, closed, true));  // bit 0
        if (!closed) {
            // Bits 1 and 2: from the pad's ends in to the wall's, and up it;
            // bits 3 and 4: up the wall's ends alone.
            for (const bool last : {false, true}) {
                const Point2d p = last ? pad.back() : pad.front();
                const Point2d w = last ? wall.profile.back() : wall.profile.front();
                problem.curves.push_back(Curve::through({Vector3d{p.x(), p.y(), 0.0}, Vector3d{w.x(), w.y(), 0.0}, Vector3d{w.x(), w.y(), wall.top}}, false, false));
            }
            for (const bool last : {false, true}) {
                const Point2d w = last ? wall.profile.back() : wall.profile.front();
                problem.curves.push_back(Curve::through({Vector3d{w.x(), w.y(), wall.bottom}, Vector3d{w.x(), w.y(), wall.top}}, false, false));
            }
        } else {
            problem.curves.resize(5, Curve::through({Vector3d{0.0, 0.0, 0.0}}, false, false));
        }
        // From bit 5: up each of the wall's corners, where the contact line
        // turns from one face to the next and a vertex stays.
        const std::vector<double> wallCorners = wall.radius > 0.0 ? std::vector<double>{} : corners(wall.profile, closed);
        if (wallCorners.size() > 26) {
            return Joint{};
        }
        for (const double s : wallCorners) {
            const Point2d w = wallPoint(wall, s);
            problem.curves.push_back(Curve::through({Vector3d{w.x(), w.y(), wall.bottom}, Vector3d{w.x(), w.y(), wall.top}}, false, false));
        }

        // Stations along the pad's edge: its corners, the wall's corners and
        // points between.
        const std::vector<double> kept = stationsOf(pad, closed, 12, 0.02, wallCorners);

        // A first guess: a ramp from the pad's edge up to the wall, as high
        // as holds about the volume.
        double footprint = 0.0;
        for (std::size_t k = 0; k + 1 < kept.size() + (closed ? 1 : 0); ++k) {
            const double s0 = kept[k];
            const double s1 = k + 1 < kept.size() ? kept[k + 1] : kept.front() + 1.0;
            const double wide = (along(pad, closed, s1 >= 1.0 && closed ? s1 - 1.0 : s1) - along(pad, closed, s0)).magnitude();
            const double deep = (along(pad, closed, s0) - wallPoint(wall, s0)).magnitude();
            footprint += wide * deep;
        }
        const double climb = std::clamp(wall.bottom + 2.0 * volume / std::max(footprint, 1e-12), wall.bottom + 0.1 * (wall.top - wall.bottom),
                                        wall.top - 0.1 * (wall.top - wall.bottom));

        // Three rows: the pad's edge, a free row, the wall; at the open ends,
        // the pad's end, the corner at the wall's foot and the wall's end.
        std::vector<std::array<Index, 3>> columns;
        for (std::size_t k = 0; k < kept.size(); ++k) {
            const double s = kept[k];
            const Point2d p = along(pad, closed, s);
            const Point2d w = wallPoint(wall, s);
            const bool first = !closed && k == 0;
            const bool last = !closed && k + 1 == kept.size();
            std::array<Index, 3> column{};
            if (first || last) {
                const std::uint32_t end = first ? 1u << 1 : 1u << 2;
                column[0] = problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::fixed, 1u | end);
                column[1] = problem.add(Vector3d{w.x(), w.y(), 0.0}, Motion::fixed, end);
                column[2] = problem.add(Vector3d{w.x(), w.y(), climb}, Motion::curve, end | onWall, first ? 3 : 4);
            } else {
                column[0] = problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::fixed, 1u);
                const Point2d m = (p + w) / 2.0;
                column[1] = problem.add(Vector3d{m.x(), m.y(), climb * 0.6}, Motion::free, 0);
                const auto corner = std::ranges::find(wallCorners, s);
                if (corner != wallCorners.end()) {
                    const int curve = 5 + static_cast<int>(corner - wallCorners.begin());
                    column[2] = problem.add(Vector3d{w.x(), w.y(), climb}, Motion::curve, (1u << curve) | onWall, curve);
                } else {
                    column[2] = problem.add(Vector3d{w.x(), w.y(), climb}, Motion::wall, onWall);
                    // Its face: between the corners either side of it.
                    Vertex& v = problem.vertices[column[2]];
                    v.foot = w;
                    if (!wallCorners.empty()) {
                        const auto next = std::ranges::upper_bound(wallCorners, s);
                        v.low = (next == wallCorners.begin() ? (closed ? wallCorners.back() - 1.0 : 0.0) : *(next - 1)) * problem.perimeter;
                        v.high = (next == wallCorners.end() ? (closed ? wallCorners.front() + 1.0 : 1.0) : *next) * problem.perimeter;
                    }
                }
            }
            columns.push_back(column);
        }
        for (std::size_t k = 0; k + 1 < columns.size() + (closed ? 1 : 0); ++k) {
            const auto& a = columns[k];
            const auto& b = columns[(k + 1) % columns.size()];
            // Each quad's diagonal leaning toward the middle of the run, so
            // that the mesh is as symmetric as the pad and wall are.
            const bool mirrored = !closed && kept[k] + kept[(k + 1) % kept.size()] > 1.0;
            for (std::size_t j = 0; j < 2; ++j) {
                if (mirrored) {
                    problem.triangles.push_back({a[j], b[j], b[j + 1]});
                    problem.triangles.push_back({a[j], b[j + 1], a[j + 1]});
                } else {
                    problem.triangles.push_back({a[j], b[j], a[j + 1]});
                    problem.triangles.push_back({b[j], b[j + 1], a[j + 1]});
                }
            }
        }
        return problem.solve(settings);
    }

    namespace {

        /// How far `p` is from a wall's foot.
        double wallDistance(const Wall& wall, const Point2d& p) {
            if (wall.radius > 0.0) {
                return std::abs((p - wall.centre).magnitude() - wall.radius);
            }
            double best = std::numeric_limits<double>::max();
            const std::size_t n = wall.profile.size();
            for (std::size_t k = 0; k + 1 < n + (wall.closed ? 1 : 0); ++k) {
                const Point2d& a = wall.profile[k];
                const Point2d& b = wall.profile[(k + 1) % n];
                const Vector2d d = b - a;
                const double dd = d.dot(d);
                const double t = dd > 0.0 ? std::clamp((p - a).dot(d) / dd, 0.0, 1.0) : 0.0;
                best = std::min(best, (p - (a + d * t)).magnitude());
            }
            return best;
        }

        /// What a point of a region's edge is: on the pad's edge, on the
        /// wall, or where the edge goes from the one to the other.
        enum class Kind { pad, wall, intoWall, outOfWall };

    }  // namespace

    std::optional<Joint> joint(const std::vector<std::vector<Point2d>>& loops, const std::optional<Wall>& given, double volume, const Settings& settings) {
        if (loops.empty() || !(volume > 0.0)) {
            return std::nullopt;
        }
        double area = 0.0;
        Point2d low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Point2d high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
        for (const auto& loop : loops) {
            if (loop.size() < 3) {
                return std::nullopt;
            }
            area += polygonArea(loop);
            for (const Point2d& p : loop) {
                low = Point2d{std::min(low.x(), p.x()), std::min(low.y(), p.y())};
                high = Point2d{std::max(high.x(), p.x()), std::max(high.y(), p.y())};
            }
        }
        if (!(area > 0.0)) {
            return std::nullopt;
        }
        const double extent = std::max(high.x() - low.x(), high.y() - low.y());
        const double tolerance = 1e-6 * std::max(1.0, extent);
        // About 150 triangles' worth of points to start from.
        const double spacing = std::clamp(std::sqrt(area / 150.0), 0.01, 0.5);

        // The loops with points no further apart than that.
        std::vector<std::vector<Point2d>> dense;
        for (const auto& loop : loops) {
            std::vector<Point2d> out;
            const std::size_t n = loop.size();
            for (std::size_t k = 0; k < n; ++k) {
                const Point2d& a = loop[k];
                const Point2d& b = loop[(k + 1) % n];
                if (out.empty() || (a - out.back()).magnitude() > tolerance) {
                    out.push_back(a);
                }
                const int steps = static_cast<int>(std::ceil((b - a).magnitude() / spacing));
                for (int step = 1; step < steps; ++step) {
                    out.push_back(a + (b - a) * (static_cast<double>(step) / steps));
                }
            }
            while (out.size() > 1 && (out.front() - out.back()).magnitude() <= tolerance) {
                out.pop_back();
            }
            if (out.size() < 3) {
                return std::nullopt;
            }
            dense.push_back(std::move(out));
        }

        // Which sides lie along the wall, and so what each point is.
        std::vector<std::vector<bool>> walled(dense.size());
        std::vector<std::vector<Kind>> kinds(dense.size());
        std::vector<std::pair<std::size_t, std::size_t>> into;
        std::vector<std::pair<std::size_t, std::size_t>> outOf;
        std::vector<std::size_t> wallLoops;
        std::size_t touched = 0;
        for (std::size_t l = 0; l < dense.size(); ++l) {
            const auto& loop = dense[l];
            const std::size_t n = loop.size();
            walled[l].resize(n, false);
            std::size_t count = 0;
            for (std::size_t k = 0; k < n && given; ++k) {
                const Point2d& a = loop[k];
                const Point2d& b = loop[(k + 1) % n];
                // (A round pin's side is a chord, off it but at its ends.)
                walled[l][k] = wallDistance(*given, a) <= tolerance && wallDistance(*given, b) <= tolerance &&
                               (given->radius > 0.0 || wallDistance(*given, (a + b) / 2.0) <= tolerance);
                count += walled[l][k] ? 1 : 0;
            }
            kinds[l].resize(n, Kind::pad);
            for (std::size_t k = 0; k < n; ++k) {
                const bool before = walled[l][(k + n - 1) % n];
                const bool after = walled[l][k];
                kinds[l][k] = before ? (after ? Kind::wall : Kind::outOfWall) : (after ? Kind::intoWall : Kind::pad);
                if (kinds[l][k] == Kind::intoWall) {
                    into.emplace_back(l, k);
                } else if (kinds[l][k] == Kind::outOfWall) {
                    outOf.emplace_back(l, k);
                }
            }
            if (count == n) {
                wallLoops.push_back(l);
            }
            touched += count > 0 ? 1 : 0;
        }

        // The wall where the solder meets it: a ring round a hole, or a run
        // from one crossing of the pad's edge to the other, the solder on its
        // right.
        std::optional<Wall> wall;
        std::array<std::optional<std::pair<std::size_t, std::size_t>>, 2> ends;
        if (touched > 0) {
            if (touched != 1) {
                return std::nullopt;
            }
            if (into.empty() && outOf.empty()) {
                if (wallLoops.size() != 1) {
                    return std::nullopt;
                }
                Wall ring = *given;
                ring.closed = true;
                if (ring.radius <= 0.0) {
                    ring.profile.assign(dense[wallLoops.front()].rbegin(), dense[wallLoops.front()].rend());
                    ring.closed = true;
                    // Started at a corner, so that no face runs across its start.
                    const std::vector<double> turns = corners(ring.profile, true);
                    if (!turns.empty()) {
                        const double perimeter = length(ring.profile, true);
                        std::size_t first = 0;
                        double best = std::numeric_limits<double>::max();
                        for (std::size_t k = 0; k < ring.profile.size(); ++k) {
                            const double d = (ring.profile[k] - along(ring.profile, true, turns.front())).magnitude();
                            if (d < best) {
                                best = d;
                                first = k;
                            }
                        }
                        std::ranges::rotate(ring.profile, ring.profile.begin() + static_cast<std::ptrdiff_t>(first));
                        (void)perimeter;
                    }
                }
                wall = ring;
            } else {
                if (into.size() != 1 || outOf.size() != 1 || into.front().first != outOf.front().first) {
                    return std::nullopt;
                }
                const auto& loop = dense[into.front().first];
                const std::size_t n = loop.size();
                std::vector<Point2d> run;
                for (std::size_t k = into.front().second;; k = (k + 1) % n) {
                    run.push_back(loop[k]);
                    if (k == outOf.front().second) {
                        break;
                    }
                }
                std::ranges::reverse(run);
                Wall piece = *given;
                piece.profile = std::move(run);
                piece.closed = false;
                piece.radius = 0.0;
                wall = piece;
                ends = {into.front(), outOf.front()};
            }
            if (!(wall->top > wall->bottom) || wall->bottom < 0.0) {
                return std::nullopt;
            }
        }

        Problem problem;
        configure(problem, settings, volume);
        problem.upright = true;
        // Curve 0: the pad's edge, every side not along the wall, pinned.
        Curve pad;
        pad.pinned = true;
        for (std::size_t l = 0; l < dense.size(); ++l) {
            const std::size_t n = dense[l].size();
            for (std::size_t k = 0; k < n; ++k) {
                if (!walled[l][k]) {
                    const Point2d& a = dense[l][k];
                    const Point2d& b = dense[l][(k + 1) % n];
                    pad.segments.push_back({Vector3d{a.x(), a.y(), 0.0}, Vector3d{b.x(), b.y(), 0.0}});
                }
            }
        }
        if (pad.segments.empty()) {
            return std::nullopt;
        }
        problem.curves.push_back(pad);
        // Curves 1 and 2: straight up from the crossings, from the pad; 3
        // and 4: the same from the wall's bottom; from 5, up the wall's
        // corners.
        problem.curves.resize(5, Curve::through({Vector3d{0.0, 0.0, 0.0}}, false, false));
        const double bottom = wall ? wall->bottom : 0.0;
        const double top = wall ? wall->top : 0.0;
        std::vector<double> cornerRuns;
        if (wall) {
            problem.wall = wall;
            problem.perimeter = wallLength(*wall);
            for (std::size_t e = 0; e < 2; ++e) {
                if (ends[e]) {
                    const Point2d& p = dense[ends[e]->first][ends[e]->second];
                    problem.curves[1 + e] = Curve::through({Vector3d{p.x(), p.y(), 0.0}, Vector3d{p.x(), p.y(), top}}, false, false);
                    problem.curves[3 + e] = Curve::through({Vector3d{p.x(), p.y(), bottom}, Vector3d{p.x(), p.y(), top}}, false, false);
                }
            }
            if (wall->radius <= 0.0) {
                for (const double s : corners(wall->profile, wall->closed)) {
                    cornerRuns.push_back(s * problem.perimeter);
                }
            }
            if (cornerRuns.size() > 26) {
                return std::nullopt;
            }
            for (const double run : cornerRuns) {
                const Point2d w = wallPoint(*wall, run / problem.perimeter);
                problem.curves.push_back(Curve::through({Vector3d{w.x(), w.y(), bottom}, Vector3d{w.x(), w.y(), top}}, false, false));
            }
        }
        const double climb = wall ? std::clamp(bottom + 2.0 * volume / area, bottom + 0.1 * (top - bottom), top - 0.1 * (top - bottom)) : 0.0;

        // The region triangulated, with points inside it on a triangular
        // lattice.
        ConstrainedTriangulation cdt(dense);
        if (cdt.triangles().empty()) {
            return std::nullopt;
        }
        std::vector<std::pair<std::size_t, std::size_t>> place;
        for (std::size_t l = 0; l < dense.size(); ++l) {
            for (std::size_t k = 0; k < dense[l].size(); ++k) {
                place.emplace_back(l, k);
            }
        }
        const std::size_t onEdge = place.size();
        std::vector<std::size_t> firstOf(dense.size(), 0);
        for (std::size_t l = 1; l < dense.size(); ++l) {
            firstOf[l] = firstOf[l - 1] + dense[l - 1].size();
        }
        const auto indexOf = [&](std::size_t l, std::size_t k) { return static_cast<std::uint32_t>(firstOf[l] + k % dense[l].size()); };
        {
            const double rowStep = spacing * std::sqrt(3.0) / 2.0;
            std::optional<std::uint32_t> hint;
            for (int j = 0; low.y() + (j + 0.5) * rowStep < high.y(); ++j) {
                const double y = low.y() + (j + 0.5) * rowStep;
                for (int i = 0;; ++i) {
                    const double x = low.x() + (i + 0.25 + 0.5 * (j % 2)) * spacing;
                    if (x >= high.x()) {
                        break;
                    }
                    // Kept clear of the edge, so that no triangle there is a
                    // sliver.
                    const Point2d p{x, y};
                    bool clear = true;
                    for (std::size_t l = 0; l < dense.size() && clear; ++l) {
                        const std::size_t n = dense[l].size();
                        for (std::size_t k = 0; k < n && clear; ++k) {
                            const Point2d& a = dense[l][k];
                            const Vector2d d = dense[l][(k + 1) % n] - a;
                            const double dd = d.dot(d);
                            const double t = dd > 0.0 ? std::clamp((p - a).dot(d) / dd, 0.0, 1.0) : 0.0;
                            clear = (p - (a + d * t)).magnitude() > 0.45 * spacing;
                        }
                    }
                    if (!clear) {
                        continue;
                    }
                    if (const auto made = cdt.insert(p, 1e-9 * spacing, hint)) {
                        hint = made;
                    }
                }
            }
        }

        // Its points as the problem's vertices, each crossing two: on the pad
        // and up the wall.
        const auto& points = cdt.points();
        std::vector<Index> lower(points.size());
        std::vector<Index> upper(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Point2d& p = points[i];
            if (i >= onEdge) {
                lower[i] = upper[i] = problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::column, 0);
                problem.vertices[lower[i]].foot = p;
                continue;
            }
            const auto [l, k] = place[i];
            switch (kinds[l][k]) {
                case Kind::pad:
                    lower[i] = upper[i] = problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::fixed, 1u);
                    break;
                case Kind::wall: {
                    const double run = nearestOn(*wall, p).run;
                    std::optional<std::size_t> corner;
                    for (std::size_t c = 0; c < cornerRuns.size(); ++c) {
                        double d = std::abs(cornerRuns[c] - run);
                        if (wall->closed) {
                            d = std::min(d, problem.perimeter - d);
                        }
                        if (d <= tolerance) {
                            corner = c;
                        }
                    }
                    if (corner) {
                        const int curve = 5 + static_cast<int>(*corner);
                        lower[i] = upper[i] = problem.add(Vector3d{p.x(), p.y(), climb}, Motion::curve, onWall | (1u << curve), curve);
                    } else {
                        lower[i] = upper[i] = problem.add(Vector3d{p.x(), p.y(), climb}, Motion::wall, onWall);
                        Vertex& v = problem.vertices[lower[i]];
                        v.foot = p;
                        if (!cornerRuns.empty()) {
                            const auto next = std::ranges::upper_bound(cornerRuns, run);
                            v.low = next == cornerRuns.begin() ? (wall->closed ? cornerRuns.back() - problem.perimeter : 0.0) : *(next - 1);
                            v.high = next == cornerRuns.end() ? (wall->closed ? cornerRuns.front() + problem.perimeter : problem.perimeter) : *next;
                        }
                    }
                    break;
                }
                case Kind::intoWall:
                case Kind::outOfWall: {
                    const std::size_t e = kinds[l][k] == Kind::intoWall ? 0 : 1;
                    const std::uint32_t end = 1u << (1 + e);
                    lower[i] = problem.add(Vector3d{p.x(), p.y(), 0.0}, Motion::fixed, 1u | end);
                    upper[i] = problem.add(Vector3d{p.x(), p.y(), climb}, Motion::curve, end | onWall, static_cast<int>(3 + e));
                    break;
                }
            }
        }
        std::vector<Triangle> corners3;
        for (const auto& t : cdt.triangles()) {
            corners3.push_back({t.corners[0], t.corners[1], t.corners[2]});
        }
        std::vector<Triangle> lifted;
        for (const Triangle& t : corners3) {
            lifted.push_back({lower[t[0]], lower[t[1]], lower[t[2]]});
        }
        // At each crossing the triangle along the wall takes the point up the
        // wall, and a triangle standing straight up joins the two.
        for (std::size_t e = 0; e < 2; ++e) {
            if (!ends[e]) {
                continue;
            }
            const auto [l, k] = *ends[e];
            const std::uint32_t c = indexOf(l, k);
            const std::uint32_t from = e == 0 ? c : indexOf(l, k + dense[l].size() - 1);
            const std::uint32_t to = e == 0 ? indexOf(l, k + 1) : c;
            std::optional<std::size_t> found;
            std::size_t at = 0;
            for (std::size_t m = 0; m < corners3.size() && !found; ++m) {
                for (std::size_t q = 0; q < 3; ++q) {
                    if (corners3[m][q] == from && corners3[m][(q + 1) % 3] == to) {
                        found = m;
                    }
                }
                if (found) {
                    for (std::size_t q = 0; q < 3; ++q) {
                        if (corners3[m][q] == c) {
                            at = q;
                        }
                    }
                }
            }
            if (!found) {
                return std::nullopt;
            }
            lifted[*found][at] = upper[c];
            if (e == 0) {
                problem.triangles.push_back({lower[c], upper[c], lifted[*found][(at + 2) % 3]});
            } else {
                problem.triangles.push_back({upper[c], lower[c], lifted[*found][(at + 1) % 3]});
            }
        }
        problem.triangles.insert(problem.triangles.end(), lifted.begin(), lifted.end());

        // A first guess: a harmonic surface from the pad's edge up to the
        // wall, plus as much of a bump as holds the volume.
        {
            const std::size_t n = problem.at.size();
            std::vector<std::vector<Index>> around(n);
            for (const Triangle& t : problem.triangles) {
                for (std::size_t q = 0; q < 3; ++q) {
                    around[t[q]].push_back(t[(q + 1) % 3]);
                    around[t[(q + 1) % 3]].push_back(t[q]);
                }
            }
            std::vector<double> u(n);
            std::vector<double> bump(n, 0.0);
            for (std::size_t i = 0; i < n; ++i) {
                u[i] = problem.at[i].z();
            }
            const double source = spacing * spacing;
            for (int pass = 0; pass < 400; ++pass) {
                for (std::size_t i = 0; i < n; ++i) {
                    if (problem.vertices[i].motion != Motion::column || around[i].empty()) {
                        continue;
                    }
                    double su = 0.0;
                    double sb = 0.0;
                    for (const Index j : around[i]) {
                        su += u[j];
                        sb += bump[j];
                    }
                    u[i] = su / static_cast<double>(around[i].size());
                    bump[i] = sb / static_cast<double>(around[i].size()) + source;
                }
            }
            const auto under = [&](const std::vector<double>& z) {
                double total = 0.0;
                for (const Triangle& t : problem.triangles) {
                    const Point2d a = flat(problem.at[t[0]]);
                    const Point2d b = flat(problem.at[t[1]]);
                    const Point2d c = flat(problem.at[t[2]]);
                    const double twice = (b - a).x() * (c - a).y() - (b - a).y() * (c - a).x();
                    total += twice / 2.0 * (z[t[0]] + z[t[1]] + z[t[2]]) / 3.0;
                }
                return total;
            };
            const double base = under(u);
            const double lift = under(bump);
            const double scale = lift > 0.0 ? std::max(0.0, (volume - base) / lift) : 0.0;
            for (std::size_t i = 0; i < n; ++i) {
                if (problem.vertices[i].motion == Motion::column) {
                    problem.at[i] = Vector3d{problem.at[i].x(), problem.at[i].y(), u[i] + scale * bump[i]};
                }
            }
        }

        Joint out = problem.solve(settings);
        if (!std::isfinite(out.report.volume) || std::abs(out.report.volume - volume) > 1e-6 * volume) {
            return std::nullopt;
        }
        for (const Vector3d& p : problem.at) {
            if (!std::isfinite(p.x()) || !std::isfinite(p.y()) || !std::isfinite(p.z())) {
                return std::nullopt;
            }
        }
        // Folded over: more than a sliver of the surface facing down (a
        // triangle or two may, in a re-entrant corner of the pad).
        double folded = 0.0;
        double whole = 0.0;
        for (const Triangle& t : problem.triangles) {
            const Vector3d n = (problem.at[t[1]] - problem.at[t[0]]).cross(problem.at[t[2]] - problem.at[t[0]]);
            whole += n.magnitude();
            if (n.z() < -0.3 * n.magnitude()) {
                folded += n.magnitude();
            }
        }
        if (folded > 1e-4 * whole) {
            return std::nullopt;
        }
        auto closed = problem.closedSurface();
        if (!closed) {
            return std::nullopt;
        }
        out.surface = std::move(*closed);
        return out;
    }

    double capVolume(double radius, double height) { return std::numbers::pi * height * (3.0 * radius * radius + height * height) / 6.0; }

    double capHeight(double radius, double volume) {
        double low = 0.0;
        double high = std::max(radius, std::cbrt(volume)) * 4.0;
        for (int k = 0; k < 200; ++k) {
            const double mid = (low + high) / 2.0;
            (capVolume(radius, mid) < volume ? low : high) = mid;
        }
        return (low + high) / 2.0;
    }

    std::optional<Meridian> axisymmetricFillet(double pin, double ring, double volume, double contactAngle) {
        // The meridian (r, z) from the pin outward by arc length s, its way
        // φ from the r axis: dr/ds = cos φ, dz/ds = sin φ, and with the
        // pressure p = 2H (the normal out of the solder), dφ/ds = −p − sin φ / r.
        struct State {
            double r;
            double z;
            double phi;
            double moment;  // ∫ 2π r z dr
        };
        const auto shoot = [&](double p, std::vector<Point2d>* points) -> std::optional<std::pair<State, double>> {
            const auto rate = [&](const State& s) {
                return State{std::cos(s.phi), std::sin(s.phi), -p - std::sin(s.phi) / s.r, 2.0 * std::numbers::pi * s.r * s.z * std::cos(s.phi)};
            };
            State s{pin, 0.0, contactAngle - std::numbers::pi / 2.0, 0.0};
            const double ds = (ring - pin) / 4000.0;
            for (int k = 0; k < 400000; ++k) {
                if (points) {
                    points->push_back(Point2d{s.r, s.z});
                }
                if (!(std::cos(s.phi) > 1e-6)) {
                    return std::nullopt;
                }
                const auto step = [&](const State& a, const State& d, double h) { return State{a.r + d.r * h, a.z + d.z * h, a.phi + d.phi * h, a.moment + d.moment * h}; };
                const State k1 = rate(s);
                const State k2 = rate(step(s, k1, ds / 2.0));
                const State k3 = rate(step(s, k2, ds / 2.0));
                const State k4 = rate(step(s, k3, ds));
                State next{s.r + ds / 6.0 * (k1.r + 2.0 * k2.r + 2.0 * k3.r + k4.r), s.z + ds / 6.0 * (k1.z + 2.0 * k2.z + 2.0 * k3.z + k4.z),
                           s.phi + ds / 6.0 * (k1.phi + 2.0 * k2.phi + 2.0 * k3.phi + k4.phi),
                           s.moment + ds / 6.0 * (k1.moment + 2.0 * k2.moment + 2.0 * k3.moment + k4.moment)};
                if (next.r >= ring) {
                    const double t = (ring - s.r) / (next.r - s.r);
                    State end{ring, s.z + t * (next.z - s.z), s.phi + t * (next.phi - s.phi), s.moment + t * (next.moment - s.moment)};
                    if (points) {
                        points->push_back(Point2d{end.r, end.z});
                    }
                    // Lifted so that the meridian ends on the ring's plane.
                    const double held = end.moment - end.z * std::numbers::pi * (ring * ring - pin * pin);
                    return std::pair{end, held};
                }
                s = next;
            }
            return std::nullopt;
        };
        // The volume grows with the pressure; bracket it, then halve.
        double low = std::numeric_limits<double>::quiet_NaN();
        double high = std::numeric_limits<double>::quiet_NaN();
        double previous = std::numeric_limits<double>::quiet_NaN();
        for (double p = -200.0; p <= 200.0; p += 0.25) {
            const auto shot = shoot(p, nullptr);
            if (!shot) {
                continue;
            }
            if (shot->second >= volume) {
                high = p;
                low = previous;
                break;
            }
            previous = p;
        }
        if (std::isnan(low) || std::isnan(high)) {
            return std::nullopt;
        }
        for (int k = 0; k < 80; ++k) {
            const double mid = (low + high) / 2.0;
            const auto shot = shoot(mid, nullptr);
            if (shot && shot->second < volume) {
                low = mid;
            } else {
                high = mid;
            }
        }
        Meridian out;
        out.pressure = (low + high) / 2.0;
        const auto shot = shoot(out.pressure, &out.points);
        if (!shot) {
            return std::nullopt;
        }
        for (Point2d& p : out.points) {
            p.y() -= shot->first.z;
        }
        out.climb = -shot->first.z;
        out.ringAngle = -shot->first.phi;
        return out;
    }

}  // namespace kicad::detail::reflow
