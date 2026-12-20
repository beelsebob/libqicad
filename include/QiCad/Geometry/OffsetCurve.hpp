/// @file
/// The offset of an elliptical arc or a cubic Bézier: every point of the curve
/// moved a fixed distance along its normal, templated on the type its points'
/// elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The curve `base` moved `distance` to its left, a quarter turn from
    /// the way it runs toward the y axis (to its right when `distance` is
    /// negative), from the parameter `from` along it to `to`, its points'
    /// elements stored as `T`.
    ///
    /// The base is followed by a parameter u from 0 to 1: Bézier t, or the
    /// fraction of an elliptical arc's sweep.  The offset's own parameter s
    /// runs from 0 at u = `from` to 1 at u = `to`, evenly in u, so `to` may
    /// be less than `from`, the stretch then running backward along the
    /// base, though still offset to the base's own left.  So reversing an
    /// offset curve is swapping `from` and `to`, and a piece of it is a
    /// narrower stretch of the same base.
    ///
    /// The offset of an ellipse (an algebraic curve of degree eight) or of
    /// a Bézier (which needs the length of its derivative) is no rational
    /// curve, so no NURBS is it exactly; this is it exactly, by its base
    /// and distance, as STEP's OFFSET_CURVE_3D is.  Where the base bends
    /// tighter than `distance` toward the offset's side (the distance times
    /// its curvature passing one) the offset runs backward between two
    /// cusps, folding over itself; cusps() finds them.  Where a Bézier
    /// stops and turns back within its stretch, the offset jumps from one
    /// side to the other; keep such points at the ends of stretches.
    template <std::floating_point T>
    struct OffsetCurve {
        using value_type = T;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        /// The kinds of curve an offset can be taken of.
        using Base = std::variant<EllipseArc<T>, Bezier<2, T>>;

        Base base;     ///< The curve it is offset from.
        T distance{};  ///< How far it is to the base's left; negative for the right.
        T from{};      ///< The parameter of the base it starts at.
        T to{1};       ///< The parameter of the base it ends at.

        /// The base's point and its first three derivatives in u.
        struct Jet {
            Vector<2, T> point;   ///< The point.
            Vector<2, T> first;   ///< The first derivative.
            Vector<2, T> second;  ///< The second derivative.
            Vector<2, T> third;   ///< The third derivative.
        };

        /// The base's jet at `u`.
        [[nodiscard]] Jet baseJet(T u) const noexcept {
            if (const auto* curve = std::get_if<Bezier<2, T>>(&base)) {
                const T v = 1 - u;
                const Vector<2, T> a = curve->control1 - curve->start;
                const Vector<2, T> b = curve->control2 - curve->control1;
                const Vector<2, T> c = curve->end - curve->control2;
                return {curve->pointAt(u), (a * (v * v) + b * (2 * v * u) + c * (u * u)) * T{3}, ((b - a) * v + (c - b) * u) * T{6},
                        (c - b * T{2} + a) * T{6}};
            }
            const auto& arc = std::get<EllipseArc<T>>(base);
            const T w = arc.sweep.radians();
            const T angle = arc.start.radians() + w * u;
            const auto [axisU, axisV] = axesOf(arc);
            const T c = std::cos(angle);
            const T n = std::sin(angle);
            const Vector<2, T> radial = axisU * c + axisV * n;
            const Vector<2, T> first = (axisV * c - axisU * n) * w;
            return {arc.center + radial, first, radial * (-w * w), first * (-w * w)};
        }

        /// The base's point at `u`.
        [[nodiscard]] Vector<2, T> basePoint(T u) const noexcept { return baseJet(u).point; }

        /// The unit normal the base is offset along at `u`: a quarter turn
        /// toward the y axis from the way it runs, or where it stops, from
        /// the way it sets off (or, at its end, arrives).
        [[nodiscard]] Vector<2, T> normalAt(T u) const noexcept { return normalOf(baseJet(u), u); }

        /// The offset's point at `u` along the base.
        [[nodiscard]] Vector<2, T> pointAtBase(T u) const noexcept {
            const Jet j = baseJet(u);
            return j.point + normalOf(j, u) * distance;
        }

        /// How fast the offset moves for a unit of u: the base's derivative
        /// scaled by 1 - dκ, κ its curvature, so zero at a cusp.
        [[nodiscard]] Vector<2, T> derivativeAtBase(T u) const noexcept {
            const Jet j = baseJet(u);
            if (stoppedAt(j)) {
                return {};
            }
            const T speed = magnitudeOf(j.first);
            return j.first * (1 - distance * cross(j.first, j.second) / (speed * speed * speed));
        }

        /// The offset's second derivative in u.
        [[nodiscard]] Vector<2, T> secondAtBase(T u) const noexcept {
            const Jet j = baseJet(u);
            if (stoppedAt(j)) {
                return j.second;
            }
            const T speed = magnitudeOf(j.first);
            const T speed3 = speed * speed * speed;
            const T bend = cross(j.first, j.second);
            const T kappa = bend / speed3;
            const T change = cross(j.first, j.third) / speed3 - 3 * bend * j.first.dot(j.second) / (speed3 * speed * speed);
            return j.second * (1 - distance * kappa) - j.first * (distance * change);
        }

    private:
        /// The unit normal at `u` from the base's jet there, `j` (see normalAt()).
        [[nodiscard]] static Vector<2, T> normalOf(const Jet& j, T u) noexcept {
            Vector<2, T> d = j.first;
            if (stoppedAt(j)) {
                d = j.second != Vector<2, T>{} ? (u >= T{1} ? j.second * T{-1} : j.second) : j.third;
                // Arriving at a stop, the way it came is opposite the way
                // its second derivative points only at the far end.
                if (u >= T{1} && j.second == Vector<2, T>{}) {
                    d = j.third;
                }
            }
            const T length = magnitudeOf(d);
            if (!(length > T{})) {
                return {};
            }
            return Vector<2, T>{-d.y() / length, d.x() / length};
        }

    public:

        /// The base parameter at the place `s` along the offset.
        [[nodiscard]] T baseParameter(T s) const noexcept { return from + (to - from) * s; }

        /// The point at the place `s` along the offset, from 0 at its start to 1 at its end.
        [[nodiscard]] Vector<2, T> pointAt(T s) const noexcept { return pointAtBase(baseParameter(s)); }

        /// The offset's derivative in s.
        [[nodiscard]] Vector<2, T> derivativeAt(T s) const noexcept { return derivativeAtBase(baseParameter(s)) * (to - from); }

        /// The offset's second derivative in s.
        [[nodiscard]] Vector<2, T> secondAt(T s) const noexcept { return secondAtBase(baseParameter(s)) * ((to - from) * (to - from)); }

        /// The offset's point and its first two derivatives in s at `s`, as
        /// pointAt(), derivativeAt() and secondAt() give them, from one look
        /// at the base, with no third derivative.
        [[nodiscard]] Jet jetAt(T s) const noexcept {
            const T u = baseParameter(s);
            const T scale = to - from;
            const Jet j = baseJet(u);
            const Vector<2, T> point = j.point + normalOf(j, u) * distance;
            if (stoppedAt(j)) {
                return {point, {}, j.second * (scale * scale), {}};
            }
            const T speed = magnitudeOf(j.first);
            const T speed3 = speed * speed * speed;
            const T bend = cross(j.first, j.second);
            const T kappa = bend / speed3;
            const T change = cross(j.first, j.third) / speed3 - 3 * bend * j.first.dot(j.second) / (speed3 * speed * speed);
            return {point, j.first * ((1 - distance * kappa) * scale), (j.second * (1 - distance * kappa) - j.first * (distance * change)) * (scale * scale), {}};
        }

        /// The point it starts at.
        [[nodiscard]] Vector<2, T> startPoint() const noexcept { return pointAtBase(from); }

        /// The point it ends at.
        [[nodiscard]] Vector<2, T> endPoint() const noexcept { return pointAtBase(to); }

        /// This offset run the other way, from its end to its start.
        [[nodiscard]] OffsetCurve reversed() const noexcept { return {base, distance, to, from}; }

        /// The stretch of this offset from `s0` to `s1` along it.
        [[nodiscard]] OffsetCurve piece(T s0, T s1) const noexcept { return {base, distance, baseParameter(s0), baseParameter(s1)}; }

        /// How many even steps in u the base's stretch is sampled in to look
        /// for where things change: enough that the base turns by no more
        /// than a few degrees in each.
        [[nodiscard]] std::size_t steps() const noexcept {
            const T span = std::abs(to - from);
            if (const auto* arc = std::get_if<EllipseArc<T>>(&base)) {
                return std::max<std::size_t>(8, static_cast<std::size_t>(std::ceil(std::abs(arc->sweep.radians()) * span * 64 / std::numbers::pi_v<T>)));
            }
            return std::max<std::size_t>(8, static_cast<std::size_t>(std::ceil(128 * span)));
        }

        /// Where the offset, between its ends, has cusps: the places s at
        /// which the distance times the base's curvature passes one, in
        /// order.  An elliptical arc's are found exactly; a Bézier's among
        /// steps() samples, narrowed by bisection to full precision, where
        /// bounds from its control points cannot rule them out.
        [[nodiscard]] std::vector<T> cusps() const {
            if (distance == T{} || from == to) {
                return {};
            }
            if (const auto* arc = std::get_if<EllipseArc<T>>(&base)) {
                return ellipseCusps(*arc);
            }
            std::vector<T> out;
            foldsIn(0, steps(), out);
            return out;
        }

        /// Where the offset, between its ends, turns in the coordinate `axis`
        /// (0 for x, 1 for y): where the base does, found exactly, and at its
        /// cusps, in order.
        [[nodiscard]] std::vector<T> turns(std::size_t axis) const { return turnsWith(axis, cusps()); }

        /// Where the offset turns in the coordinate `axis`, as turns(), its
        /// cusps already found as `out`.
        [[nodiscard]] std::vector<T> turnsWith(std::size_t axis, std::vector<T> out) const {
            const T lo = std::min(from, to);
            const T hi = std::max(from, to);
            const auto add = [&](T u) {
                if (u > lo && u < hi && to != from) {
                    out.push_back((u - from) / (to - from));
                }
            };
            if (const auto* curve = std::get_if<Bezier<2, T>>(&base)) {
                const T a = -curve->start[axis] + 3 * curve->control1[axis] - 3 * curve->control2[axis] + curve->end[axis];
                const T b = 2 * (curve->start[axis] - 2 * curve->control1[axis] + curve->control2[axis]);
                const T c = curve->control1[axis] - curve->start[axis];
                if (a == T{}) {
                    if (b != T{}) {
                        add(-c / b);
                    }
                } else if (const T discriminant = b * b - 4 * a * c; discriminant >= T{}) {
                    if (const T q = -(b + std::copysign(std::sqrt(discriminant), b)) / 2; q != T{}) {
                        add(q / a);
                        add(c / q);
                    }
                }
            } else {
                const auto& arc = std::get<EllipseArc<T>>(base);
                const T w = arc.sweep.radians();
                if (w != T{}) {
                    const auto [axisU, axisV] = axesOf(arc);
                    // The coordinate turns where -u sin θ + v cos θ is zero.
                    const T first = std::atan2(axisV[axis], axisU[axis]);
                    const T pi = std::numbers::pi_v<T>;
                    const T a0 = arc.start.radians() + w * lo;
                    const T a1 = arc.start.radians() + w * hi;
                    const T low = std::min(a0, a1);
                    const T high = std::max(a0, a1);
                    for (T angle = first + std::ceil((low - first) / pi) * pi; angle <= high; angle += pi) {
                        add((angle - arc.start.radians()) / w);
                    }
                }
            }
            std::ranges::sort(out);
            return out;
        }

        /// The smallest box containing the offset, with start the smaller
        /// corner and end the larger: its ends, and where it turns in x or y.
        [[nodiscard]] Box<2, T> boundingBox() const {
            const Vector<2, T> first = startPoint();
            Box<2, T> out{first, first};
            const auto include = [&](const Vector<2, T>& point) {
                for (std::size_t i = 0; i < 2; ++i) {
                    out.start[i] = std::min(out.start[i], point[i]);
                    out.end[i] = std::max(out.end[i], point[i]);
                }
            };
            include(endPoint());
            const std::vector<T> folds = cusps();
            for (const T s : folds) {
                include(pointAt(s));
            }
            for (std::size_t axis = 0; axis < 2; ++axis) {
                for (const T s : turnsWith(axis, {})) {
                    include(pointAt(s));
                }
            }
            return out;
        }

        /// The most x moves for a unit of s along the offset, or a little
        /// more: the largest found among many samples, doubled.
        [[nodiscard]] T xSpeed() const noexcept {
            const std::size_t count = 4 * steps();
            T out{};
            for (std::size_t i = 0; i <= count; ++i) {
                out = std::max(out, std::abs(derivativeAt(static_cast<T>(i) / static_cast<T>(count)).x()));
            }
            return 2 * out + std::abs(distance) * std::numeric_limits<T>::epsilon();
        }

        /// Twice the area swept from the origin along the offset: the
        /// integral of x dy - y dx, by five-point Gauss-Legendre quadrature,
        /// split at the cusps, between which the integrand is smooth, over a
        /// few pieces each halved until halving changes its share by less
        /// than a part in 10^14 of the square of the offset's size, so far
        /// closer than any tolerance.  Measured from the offset's start, so
        /// no less exact far from the origin.
        [[nodiscard]] T twiceSweptArea() const noexcept {
            const Vector<2, T> origin = startPoint();
            T size = std::abs(distance);
            if (const auto* curve = std::get_if<Bezier<2, T>>(&base)) {
                for (const Vector<2, T>& point : {curve->control1, curve->control2, curve->end}) {
                    size = std::max({size, std::abs(point.x() - curve->start.x()), std::abs(point.y() - curve->start.y())});
                }
            } else {
                const auto& arc = std::get<EllipseArc<T>>(base);
                size = std::max({size, std::abs(arc.radii.x()), std::abs(arc.radii.y())});
            }
            const T tolerance = size * size * T(1e-14);
            std::vector<T> cuts{T{}};
            for (const T s : cusps()) {
                cuts.push_back(s);
            }
            cuts.push_back(T{1});
            const T perStep = static_cast<T>(std::max<std::size_t>(1, steps() / 32));
            T out{};
            for (std::size_t c = 0; c + 1 < cuts.size(); ++c) {
                const T a = cuts[c];
                const T b = cuts[c + 1];
                const auto pieces = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil((b - a) * perStep)));
                const T step = (b - a) / static_cast<T>(pieces);
                for (std::size_t k = 0; k < pieces; ++k) {
                    const T low = a + step * static_cast<T>(k);
                    const T high = k + 1 == pieces ? b : low + step;
                    out += sweptBetween(origin, low, high, sweptOver(origin, low, high), tolerance, 0);
                }
            }
            return out + cross(origin, endPoint());
        }

        /// Béziers end to end following this offset to within `maxError`, for
        /// whatever can hold Béziers but not offsets: split at its cusps, and
        /// then into even steps, each the Bézier matching the offset's points
        /// and derivatives at its ends, halved until it passes within
        /// `maxError` of the offset at seven points along it, or is a
        /// millionth of the whole.  Each starts exactly where the one before
        /// it ends.  A `maxError` of zero or less takes a 16384th of the
        /// distance (or, for an offset by nothing, of the size of its box),
        /// as close as the sides of strokes kept to the true offset when they
        /// were made of Béziers.  So each piece is a Bézier like any other,
        /// the offset's place in it not exact; a curve whose offsets matter
        /// keeps the offset as it is.  An offset by nothing of a Bézier is the
        /// stretch of it, exactly, in one piece.
        [[nodiscard]] std::vector<Bezier<2, T>> toBezier(T maxError = T{}) const {
            if (const auto* curve = std::get_if<Bezier<2, T>>(&base); curve && distance == T{}) {
                return {curve->piece(from, to)};
            }
            if (!(maxError > T{})) {
                T size = std::abs(distance);
                if (!(size > T{})) {
                    const Box<2, T> box = boundingBox();
                    size = magnitudeOf(box.max() - box.min());
                }
                maxError = size / 16384;
            }
            std::vector<T> cuts{T{}};
            for (const T s : cusps()) {
                cuts.push_back(s);
            }
            cuts.push_back(T{1});
            const T perStep = static_cast<T>(std::max<std::size_t>(1, steps() / 16));
            const T shortest = T{1} / 1048576;
            std::vector<Bezier<2, T>> out;
            for (std::size_t c = 0; c + 1 < cuts.size(); ++c) {
                const T low = cuts[c];
                const T high = cuts[c + 1];
                const auto count = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil((high - low) * perStep)));
                const T step = (high - low) / static_cast<T>(count);
                // The stretches still to follow, the next one last.
                std::vector<std::pair<T, T>> parts;
                for (std::size_t k = count; k-- > 0;) {
                    parts.emplace_back(low + step * static_cast<T>(k), k + 1 == count ? high : low + step * static_cast<T>(k + 1));
                }
                while (!parts.empty()) {
                    const auto [s0, s1] = parts.back();
                    parts.pop_back();
                    const T length = s1 - s0;
                    const Vector<2, T> p0 = out.empty() ? pointAt(s0) : out.back().end;
                    const Vector<2, T> p1 = pointAt(s1);
                    const Bezier<2, T> piece{p0, p0 + derivativeAt(s0) * (length / 3), p1 - derivativeAt(s1) * (length / 3), p1};
                    bool isNear = true;
                    for (int k = 1; isNear && length > shortest && k < 8; ++k) {
                        const T u = static_cast<T>(k) / 8;
                        isNear = magnitudeOf(piece.pointAt(u) - pointAt(s0 + length * u)) <= maxError;
                    }
                    if (!isNear) {
                        parts.emplace_back((s0 + s1) / 2, s1);
                        parts.emplace_back(s0, (s0 + s1) / 2);
                        continue;
                    }
                    out.push_back(piece);
                }
            }
            return out;
        }

        /// Whether `matrix` (see Transform.hpp) moves the plane without
        /// changing its shape: turning, mirroring, scaling equally every
        /// way and moving it, which take an offset to an offset.
        [[nodiscard]] static bool similarity(const Matrix<3, 3, T>& matrix) noexcept {
            const Vector<2, T> x = transformVector(matrix, Vector<2, T>{T{1}, T{}});
            const Vector<2, T> y = transformVector(matrix, Vector<2, T>{T{}, T{1}});
            const T xx = x.dot(x);
            const T yy = y.dot(y);
            const T slack = 64 * std::numeric_limits<T>::epsilon() * std::max(xx, yy);
            return std::abs(xx - yy) <= slack && std::abs(x.dot(y)) <= slack;
        }

        /// This offset moved by `matrix`, which should be a similarity():
        /// the base moved, the distance scaled with it, and its side swapped
        /// by a matrix that mirrors (the base then turning the other way).
        [[nodiscard]] OffsetCurve transformed(const Matrix<3, 3, T>& matrix) const noexcept {
            const Vector<2, T> x = transformVector(matrix, Vector<2, T>{T{1}, T{}});
            const Vector<2, T> y = transformVector(matrix, Vector<2, T>{T{}, T{1}});
            const T determinant = cross(x, y);
            const T scale = std::sqrt(std::abs(determinant));
            OffsetCurve out = *this;
            out.distance = determinant < T{} ? -distance * scale : distance * scale;
            if (const auto* curve = std::get_if<Bezier<2, T>>(&base)) {
                out.base = curve->transformed(matrix);
            } else {
                const auto& arc = std::get<EllipseArc<T>>(base);
                EllipseArc<T> moved = arc.transformed(matrix);
                // EllipseArc::transformed() may move the parameters by a
                // constant; the fraction of the sweep stays the same, as its
                // start goes where the old start goes.
                out.base = moved;
            }
            return out;
        }

        friend constexpr bool operator==(const OffsetCurve&, const OffsetCurve&) noexcept = default;

        /// The z of the cross product of `a` and `b`: positive where `b` is to the left of `a`.
        [[nodiscard]] static T cross(const Vector<2, T>& a, const Vector<2, T>& b) noexcept { return a.x() * b.y() - b.x() * a.y(); }

    private:
        [[nodiscard]] static T magnitudeOf(const Vector<2, T>& v) noexcept { return std::sqrt(v.x() * v.x() + v.y() * v.y()); }

        /// An elliptical arc's axes: from its centre to its points at
        /// parameters zero and a quarter turn.
        [[nodiscard]] static std::pair<Vector<2, T>, Vector<2, T>> axesOf(const EllipseArc<T>& arc) noexcept {
            const T c = arc.rotation.cos();
            const T s = arc.rotation.sin();
            return {Vector<2, T>{c, s} * arc.radii.x(), Vector<2, T>{-s, c} * arc.radii.y()};
        }

        /// The cusps of the offset of the elliptical arc `arc`, found
        /// exactly.  With the base at angle θ the point u cos θ + v sin θ of
        /// axes u and v (at right angles), the fold measure is |w|³ times
        /// g^(3/2) - D, w the sweep, g = |v|² + (|u|² - |v|²) sin² θ and
        /// D = d sgn(w) |u| |v|, so it changes sign only where sin² θ passes
        /// k = (D^(2/3) - |v|²) / (|u|² - |v|²), strictly between 0 and 1:
        /// at θ = ±asin √k plus any multiple of a half turn.
        [[nodiscard]] std::vector<T> ellipseCusps(const EllipseArc<T>& arc) const {
            std::vector<T> out;
            const T w = arc.sweep.radians();
            const T rx = std::abs(arc.radii.x());
            const T ry = std::abs(arc.radii.y());
            const T reach = (w > T{} ? distance : -distance) * rx * ry;
            if (w == T{} || !(reach > T{}) || rx == ry) {
                return out;
            }
            const T k = (std::cbrt(reach * reach) - ry * ry) / (rx * rx - ry * ry);
            if (!(k > T{} && k < T{1})) {
                return out;
            }
            const T alpha = std::asin(std::sqrt(k));
            const T pi = std::numbers::pi_v<T>;
            const T a0 = arc.start.radians() + w * from;
            const T a1 = arc.start.radians() + w * to;
            const T low = std::min(a0, a1);
            const T high = std::max(a0, a1);
            for (const T root : {alpha, -alpha}) {
                for (T angle = root + std::ceil((low - root) / pi) * pi; angle < high; angle += pi) {
                    const T s = ((angle - arc.start.radians()) / w - from) / (to - from);
                    if (s > T{} && s < T{1}) {
                        out.push_back(s);
                    }
                }
            }
            std::ranges::sort(out);
            return out;
        }

        /// Whether the offset of the Bézier base between the parameters `lo`
        /// and `hi` (lo < hi) surely runs forward all the way, with no cusp:
        /// there the most the distance times c' × c'' reaches, from the
        /// control points of that stretch's c' × c'' as a cubic in Bernstein
        /// form, is below the least |c'|³, from the distance of the
        /// stretch's hodograph's control polygon from the origin (or is no
        /// more than nothing).  Both scale alike with the stretch's
        /// parameter, so the stretch is taken with its own.
        [[nodiscard]] bool runsForward(T lo, T hi) const noexcept {
            const Bezier<2, T> q = std::get<Bezier<2, T>>(base).piece(lo, hi);
            const Vector<2, T> h0 = (q.control1 - q.start) * T{3};
            const Vector<2, T> h1 = (q.control2 - q.control1) * T{3};
            const Vector<2, T> h2 = (q.end - q.control2) * T{3};
            const Vector<2, T> e0 = h1 - h0;
            const Vector<2, T> e1 = h2 - h1;
            const T bends[] = {cross(h0, e0), (2 * cross(h1, e0) + cross(h0, e1)) / 3, (cross(h2, e0) + 2 * cross(h1, e1)) / 3, cross(h2, e1)};
            T most = 2 * distance * bends[0];
            for (const T bend : bends) {
                most = std::max(most, 2 * distance * bend);
            }
            if (most <= T{}) {
                return true;
            }
            // The least distance from the origin to the triangle h0 h1 h2:
            // nothing if it is inside (or the triangle is flat through it).
            const T turns[] = {cross(h1 - h0, h0 * T{-1}), cross(h2 - h1, h1 * T{-1}), cross(h0 - h2, h2 * T{-1})};
            const bool inside = (turns[0] >= T{} && turns[1] >= T{} && turns[2] >= T{}) || (turns[0] <= T{} && turns[1] <= T{} && turns[2] <= T{});
            if (inside) {
                return false;
            }
            const auto fromOrigin = [](const Vector<2, T>& a, const Vector<2, T>& b) {
                const Vector<2, T> along = b - a;
                const T length = along.dot(along);
                const T t = length > T{} ? std::clamp(-a.dot(along) / length, T{}, T{1}) : T{};
                return magnitudeOf(a + along * t);
            };
            const T least = std::min({fromOrigin(h0, h1), fromOrigin(h1, h2), fromOrigin(h2, h0)});
            return most < least * least * least;
        }

        /// The cusps of the offset of the Bézier base between the samples
        /// `first` and `last` of steps(), added to `out` in order: none in
        /// the stretch if it surely runs forward, else those of each half,
        /// until a few samples are left, which are looked through for where
        /// the fold measure changes sign.
        void foldsIn(std::size_t first, std::size_t last, std::vector<T>& out) const {
            const std::size_t count = steps();
            const auto at = [&](std::size_t i) { return baseParameter(static_cast<T>(i) / static_cast<T>(count)); };
            if (runsForward(std::min(at(first), at(last)), std::max(at(first), at(last)))) {
                return;
            }
            if (last - first > 8) {
                const std::size_t middle = (first + last) / 2;
                foldsIn(first, middle, out);
                foldsIn(middle, last, out);
                return;
            }
            const auto f = [&](T u) { return foldMeasure(u); };
            T before = f(at(first));
            for (std::size_t i = first + 1; i <= last; ++i) {
                const T here = f(at(i));
                if ((before > T{}) != (here > T{}) && before != T{} && here != T{}) {
                    T lo = static_cast<T>(i - 1) / static_cast<T>(count);
                    T hi = static_cast<T>(i) / static_cast<T>(count);
                    const bool low = before > T{};
                    for (T mid = (lo + hi) / 2; mid > lo && mid < hi; mid = (lo + hi) / 2) {
                        ((f(baseParameter(mid)) > T{}) == low ? lo : hi) = mid;
                    }
                    const T s = (lo + hi) / 2;
                    if (s > T{} && s < T{1}) {
                        out.push_back(s);
                    }
                }
                if (here != T{}) {
                    before = here;
                }
            }
        }

        /// How small a derivative is taken as the base stopping, against the
        /// size of its other derivatives.
        [[nodiscard]] static constexpr T stopped() noexcept { return T{64} * std::numeric_limits<T>::epsilon(); }

        /// Whether the base stops where its jet is `j`: its derivative no
        /// more than stopped() of its other derivatives (or of itself, which
        /// only nothing is).
        [[nodiscard]] static bool stoppedAt(const Jet& j) noexcept {
            const T scale = stopped() * std::max({std::abs(j.second.x()), std::abs(j.second.y()), std::abs(j.third.x()), std::abs(j.third.y())});
            return !(j.first.dot(j.first) > scale * scale);
        }

        [[nodiscard]] static Vector<2, T> transformVector(const Matrix<3, 3, T>& matrix, const Vector<2, T>& v) noexcept {
            return transformPoint(matrix, v) - transformPoint(matrix, Vector<2, T>{});
        }

        /// |c'|³ - d (c' × c''): positive where the offset runs forward,
        /// negative where it runs backward through a fold.
        [[nodiscard]] T foldMeasure(T u) const noexcept {
            const Jet j = baseJet(u);
            const T speed = magnitudeOf(j.first);
            return speed * speed * speed - distance * cross(j.first, j.second);
        }

        /// Twice the area swept from `origin` along the offset from `a` to
        /// `b`, by five-point Gauss-Legendre quadrature, and the size its terms
        /// are held to, by which rounding in it is measured.
        struct Swept {
            T value{};
            T scale{};
        };

        [[nodiscard]] Swept sweptOver(const Vector<2, T>& origin, T a, T b) const noexcept {
            static constexpr T nodes[] = {T{0}, T(0.5384693101056831), T(-0.5384693101056831), T(0.9061798459386640), T(-0.9061798459386640)};
            static constexpr T weights[] = {T(0.5688888888888889), T(0.4786286704993665), T(0.4786286704993665), T(0.2369268850561891),
                                            T(0.2369268850561891)};
            const T middle = (a + b) / 2;
            const T half = (b - a) / 2;
            Swept out;
            for (std::size_t i = 0; i < 5; ++i) {
                const T s = middle + nodes[i] * half;
                const Vector<2, T> point = pointAt(s);
                const Vector<2, T> along = derivativeAt(s);
                out.value += weights[i] * half * cross(point - origin, along);
                // Rounding in the point, which is held as far from zero as it
                // lies, not as near the origin as the difference is.
                out.scale += weights[i] * std::abs(half) * (magnitudeOf(point) + magnitudeOf(origin)) * magnitudeOf(along);
            }
            return out;
        }

        /// sweptOver() from `a` to `b`, `whole` its result, halved until
        /// halving changes it by no more than `tolerance` for each unit of s,
        /// or by no more than rounding in its terms (which a tolerance that
        /// shrinks with the piece would otherwise chase down every halving to
        /// the limit), or for twenty halvings.
        [[nodiscard]] T sweptBetween(const Vector<2, T>& origin, T a, T b, Swept whole, T tolerance, int depth) const noexcept {
            const T middle = (a + b) / 2;
            const Swept left = sweptOver(origin, a, middle);
            const Swept right = sweptOver(origin, middle, b);
            const T change = std::abs(left.value + right.value - whole.value);
            const T rounding = 64 * std::numeric_limits<T>::epsilon() * (left.scale + right.scale + whole.scale);
            if (depth >= 20 || change <= tolerance * (b - a) || change <= rounding) {
                return left.value + right.value;
            }
            return sweptBetween(origin, a, middle, left, tolerance, depth + 1) + sweptBetween(origin, middle, b, right, tolerance, depth + 1);
        }
    };

    /// A OffsetCurve of floats, in 2 dimensions.
    using OffsetCurve2f = OffsetCurve<float>;
    /// A OffsetCurve of doubles, in 2 dimensions.
    using OffsetCurve2d = OffsetCurve<double>;

}  // namespace qicad::geo
