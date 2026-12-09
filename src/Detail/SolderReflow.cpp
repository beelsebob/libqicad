#include "Detail/SolderReflow.hpp"

#include <algorithm>
#include <limits>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

namespace kicad::detail::reflow {

    namespace {

        using Index = std::uint32_t;
        using Triangle = std::array<Index, 3>;

        /// How a vertex may move: anywhere, not at all, along one of the
        /// problem's curves, or up and down the wall where it stands (the
        /// contact line on an upright wall being a height along it).
        enum class Motion { free, fixed, curve, wall };

        /// Bit k of Vertex::members: on curve k.  This bit: on the wall.
        constexpr std::uint32_t onWall = 1u << 31;

        struct Vertex {
            Motion motion = Motion::free;
            int curve = -1;
            std::uint32_t members = 0;
            /// On the wall, how far along it the vertex may lie: the face
            /// between two corners it is on.
            double low = -std::numeric_limits<double>::infinity();
            double high = std::numeric_limits<double>::infinity();
            /// On the wall, where it stands.
            Point2d foot{0.0, 0.0};
        };

        /// A polyline the solder's edge is held to.  A point split onto a
        /// pinned one stays where it is put.
        struct Curve {
            std::vector<Vector3d> points;
            bool closed = false;
            bool pinned = false;
        };

        Vector3d nearestOn(const Curve& curve, const Vector3d& p, Vector3d* along = nullptr) {
            Vector3d best = curve.points.front();
            double bestDistance = std::numeric_limits<double>::max();
            const std::size_t n = curve.points.size();
            const std::size_t segments = curve.closed ? n : n - 1;
            for (std::size_t k = 0; k < segments; ++k) {
                const Vector3d& a = curve.points[k];
                const Vector3d& b = curve.points[(k + 1) % n];
                const Vector3d d = b - a;
                const double dd = d.dot(d);
                const double t = dd > 0.0 ? std::clamp((p - a).dot(d) / dd, 0.0, 1.0) : 0.0;
                const Vector3d c = a + d * t;
                const double distance = (p - c).magnitude();
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = c;
                    if (along) {
                        *along = d.normalised();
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
            /// volume is the target.
            void correctVolume(std::vector<Vector3d>& p) const {
                std::vector<Vector3d> e;
                std::vector<Vector3d> v;
                for (int pass = 0; pass < 4; ++pass) {
                    const double now = measure(p).volume;
                    if (std::abs(now - target) <= 1e-13 * std::max(1.0, std::abs(target))) {
                        return;
                    }
                    gradients(p, e, v);
                    double norm = 0.0;
                    for (Index i = 0; i < p.size(); ++i) {
                        v[i] = tangent(i, v[i], p);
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
                std::vector<Vector3d> direction(at.size(), Vector3d{0.0, 0.0, 0.0});
                std::vector<Vector3d> trial(at.size());
                double step = 0.2;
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
                    double beta = 0.0;
                    if (!previous.empty() && k % 40 != 0) {
                        double top = 0.0;
                        double bottom = 0.0;
                        for (Index i = 0; i < at.size(); ++i) {
                            top += f[i].dot(f[i] - previous[i]);
                            bottom += previous[i].dot(previous[i]);
                        }
                        beta = bottom > 0.0 ? std::max(0.0, top / bottom) : 0.0;
                    }
                    double slope = 0.0;
                    for (Index i = 0; i < at.size(); ++i) {
                        direction[i] = f[i] + direction[i] * beta;
                        slope += direction[i].dot(f[i]);
                    }
                    if (!(slope > 0.0)) {
                        direction = f;
                        slope = 0.0;
                        for (Index i = 0; i < at.size(); ++i) {
                            slope += f[i].dot(f[i]);
                        }
                    }
                    previous = f;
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
            double sagitta() const {
                std::vector<Vector3d> normal(at.size(), Vector3d{0.0, 0.0, 0.0});
                for (const Triangle& t : triangles) {
                    const Vector3d n = (at[t[1]] - at[t[0]]).cross(at[t[2]] - at[t[0]]);
                    for (const Index i : t) {
                        normal[i] += n;
                    }
                }
                double worst = 0.0;
                for (Index i = 0; i < at.size(); ++i) {
                    for (const Index j : _neighbours[i]) {
                        if (j > i) {
                            const double turn = normal[i].angleTo(normal[j]).radians();
                            worst = std::max(worst, (at[j] - at[i]).magnitude() * turn / 8.0);
                        }
                    }
                }
                return worst;
            }

            Report report(double lambda, double residual) const {
                Report r;
                const Measure m = measure(at);
                r.volume = m.volume;
                r.target = target;
                r.pressure = lambda;
                r.wetted = m.wetted;
                r.residual = residual;
                r.sagitta = sagitta();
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
                while (level < settings.maxLevels && sagitta() > settings.maxError) {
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
        Curve outline;
        for (const Point2d& p : pad) {
            outline.points.push_back(Vector3d{p.x(), p.y(), 0.0});
        }
        outline.closed = true;
        outline.pinned = true;
        problem.curves.push_back(outline);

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
        Curve edge;
        for (const Point2d& p : pad) {
            edge.points.push_back(Vector3d{p.x(), p.y(), 0.0});
        }
        edge.closed = closed;
        edge.pinned = true;
        problem.curves.push_back(edge);  // bit 0
        if (!closed) {
            // Bits 1 and 2: from the pad's ends in to the wall's, and up it;
            // bits 3 and 4: up the wall's ends alone.
            for (const bool last : {false, true}) {
                const Point2d p = last ? pad.back() : pad.front();
                const Point2d w = last ? wall.profile.back() : wall.profile.front();
                problem.curves.push_back(Curve{{Vector3d{p.x(), p.y(), 0.0}, Vector3d{w.x(), w.y(), 0.0}, Vector3d{w.x(), w.y(), wall.top}}, false, false});
            }
            for (const bool last : {false, true}) {
                const Point2d w = last ? wall.profile.back() : wall.profile.front();
                problem.curves.push_back(Curve{{Vector3d{w.x(), w.y(), wall.bottom}, Vector3d{w.x(), w.y(), wall.top}}, false, false});
            }
        } else {
            problem.curves.resize(5, Curve{{Vector3d{0.0, 0.0, 0.0}, Vector3d{0.0, 0.0, 0.0}}, false, false});
        }
        // From bit 5: up each of the wall's corners, where the contact line
        // turns from one face to the next and a vertex stays.
        const std::vector<double> wallCorners = wall.radius > 0.0 ? std::vector<double>{} : corners(wall.profile, closed);
        if (wallCorners.size() > 26) {
            return Joint{};
        }
        for (const double s : wallCorners) {
            const Point2d w = wallPoint(wall, s);
            problem.curves.push_back(Curve{{Vector3d{w.x(), w.y(), wall.bottom}, Vector3d{w.x(), w.y(), wall.top}}, false, false});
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
