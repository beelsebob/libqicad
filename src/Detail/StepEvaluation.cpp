/// @file
/// The curves and surfaces of ISO 10303-42 evaluated: the analytic ones by their
/// definitions there, B-splines by the Cox–de Boor recurrence for their basis
/// functions (rational ones as the quotient of weighted sums), and the
/// parameters of a point by each surface's own inverse where it has one, else
/// by Gauss–Newton steps from the nearest of a set of samples.
#include "Detail/StepEvaluation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>
#include <utility>

namespace qicad::detail::step {

    namespace {

        constexpr double twoPi = 2.0 * std::numbers::pi;
        /// The highest degree a B-spline may have here.
        constexpr int highestDegree = 32;
        /// How close two points are to be one (millimetres), for closed curves
        /// and surfaces and the points where a surface's parameters fail.
        constexpr double samePoint = 1e-6;

        template <class... Ts>
        struct Overloaded : Ts... {
            using Ts::operator()...;
        };

        double wrapped(double angle) {
            double out = std::fmod(angle, twoPi);
            if (out < 0.0) {
                out += twoPi;
            }
            return out;
        }

        /// `value` moved by whole periods to lie nearest `near`.
        double nearestPeriod(double value, double near, double period) { return value + period * std::round((near - value) / period); }

        /// `t` within `span`, moved by whole periods when it is periodic.
        double inSpan(double t, const Span& span) {
            if (!span.periodic) {
                return t;
            }
            const double period = span.high - span.low;
            double out = std::fmod(t - span.low, period);
            if (out < 0.0) {
                out += period;
            }
            return span.low + out;
        }

        // --- B-splines ------------------------------------------------------------------

        /// The knot span of `t` for `count` control points of `degree`: the k
        /// in [degree, count - 1] with knots[k] ≤ t < knots[k + 1] (the last
        /// span that has length for t at or past the end).
        std::size_t knotSpan(const std::vector<double>& knots, int degree, std::size_t count, double t) {
            const auto p = static_cast<std::size_t>(degree);
            const auto first = knots.begin() + static_cast<std::ptrdiff_t>(p);
            const auto last = knots.begin() + static_cast<std::ptrdiff_t>(count);
            std::size_t k = static_cast<std::size_t>(std::upper_bound(first, last, t) - knots.begin());
            k = std::clamp<std::size_t>(k == 0 ? 0 : k - 1, p, count - 1);
            while (k > p && !(knots[k] < knots[k + 1])) {
                --k;
            }
            return k;
        }

        /// The basis functions of `degree` that are not zero at `t` in knot span
        /// `k` (those of control points k - degree to k), and their
        /// derivatives.
        void basis(const std::vector<double>& knots, int degree, std::size_t k, double t, double* values, double* derivatives) {
            std::array<double, highestDegree + 2> left{};
            std::array<double, highestDegree + 2> right{};
            std::array<double, highestDegree + 2> lower{};  // degree - 1
            values[0] = 1.0;
            for (int j = 1; j <= degree; ++j) {
                left[static_cast<std::size_t>(j)] = t - knots[k + 1 - static_cast<std::size_t>(j)];
                right[static_cast<std::size_t>(j)] = knots[k + static_cast<std::size_t>(j)] - t;
                double saved = 0.0;
                for (int r = 0; r < j; ++r) {
                    const double denominator = right[static_cast<std::size_t>(r + 1)] + left[static_cast<std::size_t>(j - r)];
                    const double temp = denominator != 0.0 ? values[r] / denominator : 0.0;
                    values[r] = saved + right[static_cast<std::size_t>(r + 1)] * temp;
                    saved = left[static_cast<std::size_t>(j - r)] * temp;
                }
                values[j] = saved;
                if (j == degree - 1) {
                    std::copy(values, values + j + 1, lower.begin());
                }
            }
            if (degree == 1) {
                lower[0] = 1.0;
            }
            for (int r = 0; r <= degree; ++r) {
                const std::size_t i = k - static_cast<std::size_t>(degree) + static_cast<std::size_t>(r);
                double d = 0.0;
                if (r >= 1) {
                    const double span = knots[i + static_cast<std::size_t>(degree)] - knots[i];
                    if (span != 0.0) {
                        d += lower[static_cast<std::size_t>(r - 1)] / span;
                    }
                }
                if (r < degree) {
                    const double span = knots[i + static_cast<std::size_t>(degree) + 1] - knots[i + 1];
                    if (span != 0.0) {
                        d -= lower[static_cast<std::size_t>(r)] / span;
                    }
                }
                derivatives[r] = degree * d;
            }
        }

        CurvePoint evaluateSplineAt(const curve::Spline& spline, double t);

        /// A B-spline at `t`, which is taken round again when it lies beyond
        /// the ends of a spline whose ends meet.
        CurvePoint evaluateSpline(const curve::Spline& spline, double t) {
            const double low = spline.knots[static_cast<std::size_t>(spline.degree)];
            const double high = spline.knots[spline.points.size()];
            if ((t < low || t > high) && (evaluateSplineAt(spline, low).point - evaluateSplineAt(spline, high).point).magnitude() <= 1e-6) {
                double into = std::fmod(t - low, high - low);
                if (into < 0.0) {
                    into += high - low;
                }
                t = low + into;
            }
            return evaluateSplineAt(spline, t);
        }

        CurvePoint evaluateSplineAt(const curve::Spline& spline, double t) {
            const std::size_t count = spline.points.size();
            const std::size_t k = knotSpan(spline.knots, spline.degree, count, t);
            std::array<double, highestDegree + 1> n{};
            std::array<double, highestDegree + 1> dn{};
            basis(spline.knots, spline.degree, k, t, n.data(), dn.data());
            Vector3d a;
            Vector3d da;
            double w = 0.0;
            double dw = 0.0;
            for (int r = 0; r <= spline.degree; ++r) {
                const std::size_t i = k - static_cast<std::size_t>(spline.degree) + static_cast<std::size_t>(r);
                const double weight = spline.weights.empty() ? 1.0 : spline.weights[i];
                a += spline.points[i] * (n[static_cast<std::size_t>(r)] * weight);
                da += spline.points[i] * (dn[static_cast<std::size_t>(r)] * weight);
                w += n[static_cast<std::size_t>(r)] * weight;
                dw += dn[static_cast<std::size_t>(r)] * weight;
            }
            if (!(w > 0.0)) {
                return {spline.points[k], Vector3d()};
            }
            const Vector3d point = a / w;
            return {point, (da - point * dw) / w};
        }

        SurfacePoint evaluateSpline(const surface::Spline& spline, double u, double v) {
            const std::size_t ku = knotSpan(spline.uKnots, spline.uDegree, spline.uCount, u);
            const std::size_t kv = knotSpan(spline.vKnots, spline.vDegree, spline.vCount, v);
            std::array<double, highestDegree + 1> nu{};
            std::array<double, highestDegree + 1> dnu{};
            std::array<double, highestDegree + 1> nv{};
            std::array<double, highestDegree + 1> dnv{};
            basis(spline.uKnots, spline.uDegree, ku, u, nu.data(), dnu.data());
            basis(spline.vKnots, spline.vDegree, kv, v, nv.data(), dnv.data());
            Vector3d a;
            Vector3d au;
            Vector3d av;
            double w = 0.0;
            double wu = 0.0;
            double wv = 0.0;
            for (int r = 0; r <= spline.uDegree; ++r) {
                const std::size_t i = ku - static_cast<std::size_t>(spline.uDegree) + static_cast<std::size_t>(r);
                for (int s = 0; s <= spline.vDegree; ++s) {
                    const std::size_t j = kv - static_cast<std::size_t>(spline.vDegree) + static_cast<std::size_t>(s);
                    const std::size_t at = i * spline.vCount + j;
                    const double weight = spline.weights.empty() ? 1.0 : spline.weights[at];
                    const Vector3d& p = spline.points[at];
                    const double b = nu[static_cast<std::size_t>(r)] * nv[static_cast<std::size_t>(s)] * weight;
                    const double bu = dnu[static_cast<std::size_t>(r)] * nv[static_cast<std::size_t>(s)] * weight;
                    const double bv = nu[static_cast<std::size_t>(r)] * dnv[static_cast<std::size_t>(s)] * weight;
                    a += p * b;
                    au += p * bu;
                    av += p * bv;
                    w += b;
                    wu += bu;
                    wv += bv;
                }
            }
            if (!(w > 0.0)) {
                return {spline.points[ku * spline.vCount + kv], Vector3d(), Vector3d()};
            }
            const Vector3d point = a / w;
            return {point, (au - point * wu) / w, (av - point * wv) / w};
        }

        /// How far `point` lies from the segment from `a` to `b`.
        double offSegment(const Vector3d& point, const Vector3d& a, const Vector3d& b) {
            const Vector3d d = b - a;
            const double length2 = d.dot(d);
            const double s = length2 > 0.0 ? std::clamp((point - a).dot(d) / length2, 0.0, 1.0) : 0.0;
            return (point - (a + d * s)).magnitude();
        }

        /// Samples of a bounded curve over its span, for starting searches:
        /// several in each knot span of a B-spline, evenly round a closed
        /// conic.
        std::vector<double> sampleParameters(const Curve& curve) {
            std::vector<double> out;
            const Span span = spanOf(curve);
            if (const auto* spline = std::get_if<curve::Spline>(&curve)) {
                const auto p = static_cast<std::size_t>(spline->degree);
                const std::size_t count = spline->points.size();
                std::size_t spans = 0;
                for (std::size_t k = p; k < count; ++k) {
                    spans += spline->knots[k] < spline->knots[k + 1] ? 1U : 0U;
                }
                const std::size_t each = std::clamp<std::size_t>(spans ? 2048 / spans : 1, 1, 2 * p + 2);
                for (std::size_t k = p; k < count; ++k) {
                    const double a = spline->knots[k];
                    const double b = spline->knots[k + 1];
                    if (!(a < b)) {
                        continue;
                    }
                    for (std::size_t i = 0; i < each; ++i) {
                        out.push_back(a + (b - a) * static_cast<double>(i) / static_cast<double>(each));
                    }
                }
                out.push_back(span.high);
                return out;
            }
            if (const auto* polyline = std::get_if<curve::Polyline>(&curve)) {
                for (std::size_t i = 0; i < polyline->points.size(); ++i) {
                    out.push_back(static_cast<double>(i));
                }
                return out;
            }
            if (std::isfinite(span.low) && std::isfinite(span.high)) {
                for (int i = 0; i <= 64; ++i) {
                    out.push_back(span.low + (span.high - span.low) * i / 64.0);
                }
            }
            return out;
        }

        /// Gauss–Newton steps toward the parameter of the point of `curve`
        /// nearest `point`, from `t`, kept within `span` unless periodic.
        double refined(const Curve& curve, const Vector3d& point, double t, const Span& span) {
            for (int step = 0; step < 32; ++step) {
                const CurvePoint at = evaluate(curve, inSpan(t, span));
                const double speed2 = at.tangent.dot(at.tangent);
                if (!(speed2 > 0.0)) {
                    break;
                }
                double dt = (point - at.point).dot(at.tangent) / speed2;
                double next = t + dt;
                if (!span.periodic) {
                    next = std::clamp(next, span.low, span.high);
                }
                dt = next - t;
                t = next;
                if (std::abs(dt) <= 1e-14 * std::max(1.0, std::abs(t))) {
                    break;
                }
            }
            return t;
        }

        /// As refined(), but each step shortened (halved) until it brings the
        /// curve nearer `point`, so that it cannot overshoot into another
        /// stretch of a curve that loops back on itself: the nearest point of
        /// the stretch `t` starts in.  With the distance there.
        std::pair<double, double> descended(const Curve& curve, const Vector3d& point, double t, const Span& span) {
            const auto distanceAt = [&](double at) { return (evaluate(curve, inSpan(at, span)).point - point).magnitude(); };
            double distance = distanceAt(t);
            for (int step = 0; step < 64 && distance > 0.0; ++step) {
                const CurvePoint at = evaluate(curve, inSpan(t, span));
                const double speed2 = at.tangent.dot(at.tangent);
                if (!(speed2 > 0.0)) {
                    break;
                }
                double dt = (point - at.point).dot(at.tangent) / speed2;
                double next = t;
                double nextDistance = distance;
                for (int halving = 0; halving < 40; ++halving) {
                    next = t + dt;
                    if (!span.periodic) {
                        next = std::clamp(next, span.low, span.high);
                    }
                    nextDistance = distanceAt(next);
                    if (nextDistance < distance) {
                        break;
                    }
                    dt /= 2.0;
                }
                if (!(nextDistance < distance)) {
                    break;
                }
                const double moved = std::abs(next - t);
                t = next;
                distance = nextDistance;
                if (moved <= 1e-14 * std::max(1.0, std::abs(t))) {
                    break;
                }
            }
            return {t, distance};
        }

        /// The parameter of the point of a B-spline nearest `point`: from
        /// each sample nearer than both its neighbours (a stretch of the curve
        /// passing near), the nearest of where those lead, the one from
        /// `seed` kept unless another is nearer by more than `samePoint`.
        double nearestOnSpline(const Curve& curve, const Vector3d& point, std::optional<double> seed, const Span& span) {
            std::optional<std::pair<double, double>> best;
            if (seed) {
                best = descended(curve, point, *seed, span);
                if (best->second <= samePoint) {
                    return best->first;
                }
            }
            const std::vector<double> samples = sampleParameters(curve);
            std::vector<double> distances;
            distances.reserve(samples.size());
            for (const double t : samples) {
                distances.push_back((evaluate(curve, t).point - point).magnitude());
            }
            std::vector<std::size_t> starts;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                const bool belowBefore = i == 0 || distances[i] <= distances[i - 1];
                const bool belowAfter = i + 1 == samples.size() || distances[i] <= distances[i + 1];
                if (belowBefore && belowAfter) {
                    starts.push_back(i);
                }
            }
            // The nearest first: most points are found from it.
            std::ranges::sort(starts, {}, [&](std::size_t i) { return distances[i]; });
            for (std::size_t k = 0; k < starts.size() && k < 16; ++k) {
                const auto found = descended(curve, point, samples[starts[k]], span);
                if (!best || found.second < best->second - (seed ? samePoint : 0.0)) {
                    best = found;
                }
                if (k == 0 && best->second <= samePoint && !seed) {
                    break;
                }
            }
            return best ? best->first : (seed ? *seed : span.low);
        }

    }  // namespace

    double angleStep(double radius, double maxError) {
        constexpr double quarter = std::numbers::pi / 4.0;
        if (!(radius > maxError)) {
            return quarter;
        }
        return std::min(quarter, 2.0 * std::acos(1.0 - maxError / radius));
    }

    CurvePoint evaluate(const Curve& curve, double t) {
        return std::visit(Overloaded{
                              [&](const curve::Line& line) { return CurvePoint{line.origin + line.direction * t, line.direction}; },
                              [&](const curve::Circle& circle) {
                                  const double c = std::cos(t);
                                  const double s = std::sin(t);
                                  const Frame& f = circle.frame;
                                  return CurvePoint{f.origin + (f.x * c + f.y * s) * circle.radius, (f.y * c - f.x * s) * circle.radius};
                              },
                              [&](const curve::Ellipse& ellipse) {
                                  const double c = std::cos(t);
                                  const double s = std::sin(t);
                                  const Frame& f = ellipse.frame;
                                  return CurvePoint{f.origin + f.x * (ellipse.major * c) + f.y * (ellipse.minor * s),
                                                    f.y * (ellipse.minor * c) - f.x * (ellipse.major * s)};
                              },
                              [&](const curve::Hyperbola& hyperbola) {
                                  const double c = std::cosh(t);
                                  const double s = std::sinh(t);
                                  const Frame& f = hyperbola.frame;
                                  return CurvePoint{f.origin + f.x * (hyperbola.major * c) + f.y * (hyperbola.minor * s),
                                                    f.x * (hyperbola.major * s) + f.y * (hyperbola.minor * c)};
                              },
                              [&](const curve::Parabola& parabola) {
                                  const Frame& f = parabola.frame;
                                  return CurvePoint{f.origin + f.x * (parabola.focal * t * t) + f.y * (2.0 * parabola.focal * t),
                                                    f.x * (2.0 * parabola.focal * t) + f.y * (2.0 * parabola.focal)};
                              },
                              [&](const curve::Spline& spline) { return evaluateSpline(spline, t); },
                              [&](const curve::Polyline& polyline) {
                                  const double last = static_cast<double>(polyline.points.size() - 1);
                                  const double s = std::clamp(t, 0.0, last);
                                  const auto i = static_cast<std::size_t>(std::min(std::floor(s), last - 1.0));
                                  const Vector3d d = polyline.points[i + 1] - polyline.points[i];
                                  return CurvePoint{polyline.points[i] + d * (s - static_cast<double>(i)), d};
                              },
                          },
                          curve);
    }

    Span spanOf(const Curve& curve) {
        constexpr double infinity = std::numeric_limits<double>::infinity();
        return std::visit(Overloaded{
                              [&](const curve::Circle&) { return Span{0.0, twoPi, true}; },
                              [&](const curve::Ellipse&) { return Span{0.0, twoPi, true}; },
                              [&](const curve::Spline& spline) {
                                  Span out{spline.knots[static_cast<std::size_t>(spline.degree)], spline.knots[spline.points.size()], false};
                                  const Vector3d a = evaluateSpline(spline, out.low).point;
                                  const Vector3d b = evaluateSpline(spline, out.high).point;
                                  out.periodic = (a - b).magnitude() <= samePoint;
                                  return out;
                              },
                              [&](const curve::Polyline& polyline) {
                                  return Span{0.0, static_cast<double>(polyline.points.size() - 1),
                                              (polyline.points.front() - polyline.points.back()).magnitude() <= samePoint};
                              },
                              [&](const auto&) { return Span{-infinity, infinity, false}; },
                          },
                          curve);
    }

    double parameterOf(const Curve& curve, const Vector3d& point, std::optional<double> seed) {
        return std::visit(Overloaded{
                              [&](const curve::Line& line) { return (point - line.origin).dot(line.direction); },
                              [&](const curve::Circle& circle) {
                                  const Vector3d q = point - circle.frame.origin;
                                  return wrapped(std::atan2(q.dot(circle.frame.y), q.dot(circle.frame.x)));
                              },
                              [&](const curve::Ellipse& ellipse) {
                                  const Vector3d q = point - ellipse.frame.origin;
                                  const double t = wrapped(std::atan2(q.dot(ellipse.frame.y) / ellipse.minor, q.dot(ellipse.frame.x) / ellipse.major));
                                  return wrapped(refined(curve, point, t, spanOf(curve)));
                              },
                              [&](const curve::Hyperbola& hyperbola) {
                                  const Vector3d q = point - hyperbola.frame.origin;
                                  return refined(curve, point, std::asinh(q.dot(hyperbola.frame.y) / hyperbola.minor), spanOf(curve));
                              },
                              [&](const curve::Parabola& parabola) {
                                  const Vector3d q = point - parabola.frame.origin;
                                  return refined(curve, point, q.dot(parabola.frame.y) / (2.0 * parabola.focal), spanOf(curve));
                              },
                              [&](const curve::Polyline& polyline) {
                                  double best = 0.0;
                                  double bestDistance = std::numeric_limits<double>::infinity();
                                  for (std::size_t i = 0; i + 1 < polyline.points.size(); ++i) {
                                      const Vector3d d = polyline.points[i + 1] - polyline.points[i];
                                      const double length2 = d.dot(d);
                                      const double s = length2 > 0.0 ? std::clamp((point - polyline.points[i]).dot(d) / length2, 0.0, 1.0) : 0.0;
                                      const double distance = (polyline.points[i] + d * s - point).magnitude();
                                      if (distance < bestDistance) {
                                          bestDistance = distance;
                                          best = static_cast<double>(i) + s;
                                      }
                                  }
                                  return best;
                              },
                              [&](const curve::Spline&) {
                                  const Span span = spanOf(curve);
                                  double t = nearestOnSpline(curve, point, seed, span);
                                  if (span.periodic) {
                                      t = span.low + std::fmod(t - span.low + 4.0 * (span.high - span.low), span.high - span.low);
                                  }
                                  return t;
                              },
                          },
                          curve);
    }

    std::vector<double> divided(const Curve& curve, double from, double to, double maxError) {
        if (std::holds_alternative<curve::Line>(curve) || from == to) {
            return {from, to};
        }
        // Even pieces of a circle; otherwise breaks (knots, corners, an even
        // start), each piece halved while its chord strays.
        std::vector<double> breaks{from};
        const double length = std::abs(to - from);
        const double way = to > from ? 1.0 : -1.0;
        if (const auto* circle = std::get_if<curve::Circle>(&curve)) {
            const auto pieces = static_cast<std::size_t>(std::max(1.0, std::ceil(length / angleStep(circle->radius, maxError) - 1e-9)));
            std::vector<double> out;
            out.reserve(pieces + 1);
            for (std::size_t i = 0; i <= pieces; ++i) {
                out.push_back(i == pieces ? to : from + (to - from) * static_cast<double>(i) / static_cast<double>(pieces));
            }
            return out;
        }
        if (const auto* ellipse = std::get_if<curve::Ellipse>(&curve)) {
            const auto pieces = static_cast<std::size_t>(std::max(1.0, std::ceil(length / angleStep(std::max(ellipse->major, ellipse->minor), maxError))));
            for (std::size_t i = 1; i < pieces; ++i) {
                breaks.push_back(from + (to - from) * static_cast<double>(i) / static_cast<double>(pieces));
            }
        } else if (const auto* spline = std::get_if<curve::Spline>(&curve)) {
            const double low = std::min(from, to);
            const double high = std::max(from, to);
            const int each = std::max(1, spline->degree);
            std::vector<double> inside;
            double previous = low;
            // A knot a rounding error from an end, or from the knot before, is
            // that end or knot: no piece between them.
            const double slack = 1e-9 * std::max({1.0, std::abs(low), std::abs(high), spline->knots.back() - spline->knots.front()});
            for (std::size_t k = static_cast<std::size_t>(spline->degree); k <= spline->points.size(); ++k) {
                const double knot = spline->knots[k];
                if (knot > low + slack && knot < high - slack && knot > previous + slack) {
                    for (int i = 1; i < each; ++i) {
                        inside.push_back(previous + (knot - previous) * i / each);
                    }
                    inside.push_back(knot);
                    previous = knot;
                }
            }
            for (int i = 1; i < each; ++i) {
                inside.push_back(previous + (high - previous) * i / each);
            }
            if (way < 0.0) {
                std::ranges::reverse(inside);
            }
            breaks.insert(breaks.end(), inside.begin(), inside.end());
        } else if (std::holds_alternative<curve::Polyline>(curve)) {
            for (double t = std::floor(std::min(from, to)) + 1.0; t < std::max(from, to); t += 1.0) {
                breaks.push_back(t);
            }
            if (way < 0.0) {
                std::reverse(breaks.begin() + 1, breaks.end());
            }
            breaks.push_back(to);
            return breaks;
        } else {
            for (int i = 1; i < 8; ++i) {
                breaks.push_back(from + (to - from) * i / 8.0);
            }
        }
        breaks.push_back(to);

        std::vector<double> out{from};
        constexpr std::size_t most = 1 << 16;
        const auto divide = [&](this const auto& self, double a, const Vector3d& pa, double b, const Vector3d& pb, int depth) -> void {
            const double m = (a + b) / 2.0;
            const Vector3d pm = evaluate(curve, m).point;
            if (depth < 24 && out.size() < most &&
                (offSegment(pm, pa, pb) > maxError || offSegment(evaluate(curve, (a + m) / 2.0).point, pa, pb) > maxError ||
                 offSegment(evaluate(curve, (m + b) / 2.0).point, pa, pb) > maxError)) {
                self(a, pa, m, pm, depth + 1);
                self(m, pm, b, pb, depth + 1);
                return;
            }
            out.push_back(b);
        };
        Vector3d previous = evaluate(curve, from).point;
        for (std::size_t i = 1; i < breaks.size(); ++i) {
            const Vector3d next = evaluate(curve, breaks[i]).point;
            divide(breaks[i - 1], previous, breaks[i], next, 0);
            previous = next;
        }
        return out;
    }

    // --- surfaces -------------------------------------------------------------------

    Parametric::Parametric(const Surface& surface) : _surface(surface) {
        std::visit(Overloaded{
                       [&](const surface::Plane&) {},
                       [&](const surface::Cylinder&) { _uPeriod = twoPi; },
                       [&](const surface::Cone& cone) {
                           _uPeriod = twoPi;
                           const double apex = -cone.radius / std::tan(cone.semiAngle);
                           _poles.push_back(Pole{false, apex, cone.frame.origin + cone.frame.z * apex});
                       },
                       [&](const surface::Sphere& sphere) {
                           _uPeriod = twoPi;
                           _poles.push_back(Pole{false, std::numbers::pi / 2.0, sphere.frame.origin + sphere.frame.z * sphere.radius});
                           _poles.push_back(Pole{false, -std::numbers::pi / 2.0, sphere.frame.origin - sphere.frame.z * sphere.radius});
                       },
                       [&](const surface::Torus& torus) {
                           _uPeriod = twoPi;
                           _vPeriod = twoPi;
                           // A tube reaching the axis meets it where the ring's
                           // radius R + r cos v is nothing (once, at v = π, when
                           // the radii are equal).
                           if (torus.major <= torus.minor) {
                               const double at = std::acos(std::clamp(-torus.major / torus.minor, -1.0, 1.0));
                               const double height = torus.minor * std::sin(at);
                               _poles.push_back(Pole{false, at, torus.frame.origin + torus.frame.z * height});
                               if (at < std::numbers::pi - 1e-12) {
                                   _poles.push_back(Pole{false, -at, torus.frame.origin - torus.frame.z * height});
                               }
                           }
                       },
                       [&](const surface::Spline& spline) {
                           _uLow = spline.uKnots[static_cast<std::size_t>(spline.uDegree)];
                           _uHigh = spline.uKnots[spline.uCount];
                           _vLow = spline.vKnots[static_cast<std::size_t>(spline.vDegree)];
                           _vHigh = spline.vKnots[spline.vCount];
                           // Closed where opposite sides meet; a side that is
                           // one point is a pole.
                           constexpr int samples = 9;
                           bool uClosed = true;
                           bool vClosed = true;
                           std::array<std::vector<Vector3d>, 4> sides;
                           for (int i = 0; i < samples; ++i) {
                               const double s = static_cast<double>(i) / (samples - 1);
                               const double u = _uLow + (_uHigh - _uLow) * s;
                               const double v = _vLow + (_vHigh - _vLow) * s;
                               sides[0].push_back(evaluateSpline(spline, _uLow, v).point);
                               sides[1].push_back(evaluateSpline(spline, _uHigh, v).point);
                               sides[2].push_back(evaluateSpline(spline, u, _vLow).point);
                               sides[3].push_back(evaluateSpline(spline, u, _vHigh).point);
                               uClosed = uClosed && (sides[0].back() - sides[1].back()).magnitude() <= samePoint;
                               vClosed = vClosed && (sides[2].back() - sides[3].back()).magnitude() <= samePoint;
                           }
                           if (uClosed) {
                               _uPeriod = _uHigh - _uLow;
                           }
                           if (vClosed) {
                               _vPeriod = _vHigh - _vLow;
                           }
                           for (std::size_t side = 0; side < 4; ++side) {
                               const bool single =
                                   std::ranges::all_of(sides[side], [&](const Vector3d& p) { return (p - sides[side].front()).magnitude() <= samePoint; });
                               if (single) {
                                   const double at = side == 0 ? _uLow : side == 1 ? _uHigh : side == 2 ? _vLow : _vHigh;
                                   _poles.push_back(Pole{side < 2, at, sides[side].front()});
                               }
                           }
                           // Seeds: a grid of samples, several in each knot span.
                           const auto lines = [](const std::vector<double>& knots, int degree, std::size_t count) {
                               std::vector<double> out;
                               std::size_t spans = 0;
                               for (std::size_t k = static_cast<std::size_t>(degree); k < count; ++k) {
                                   spans += knots[k] < knots[k + 1] ? 1U : 0U;
                               }
                               const std::size_t each = std::clamp<std::size_t>(spans ? 40 / spans : 1, 1, static_cast<std::size_t>(degree) + 2);
                               for (std::size_t k = static_cast<std::size_t>(degree); k < count; ++k) {
                                   if (knots[k] < knots[k + 1]) {
                                       for (std::size_t i = 0; i < each; ++i) {
                                           out.push_back(knots[k] + (knots[k + 1] - knots[k]) * static_cast<double>(i) / static_cast<double>(each));
                                       }
                                   }
                               }
                               out.push_back(knots[count]);
                               return out;
                           };
                           const std::vector<double> us = lines(spline.uKnots, spline.uDegree, spline.uCount);
                           const std::vector<double> vs = lines(spline.vKnots, spline.vDegree, spline.vCount);
                           for (const double u : us) {
                               for (const double v : vs) {
                                   _seedParameters.emplace_back(u, v);
                                   _seedPoints.push_back(evaluateSpline(spline, u, v).point);
                               }
                           }
                       },
                       [&](const surface::Revolution& revolution) {
                           _uPeriod = twoPi;
                           const Span span = spanOf(revolution.curve);
                           _curveSpan = span;
                           _vLow = span.low;
                           _vHigh = span.high;
                           if (span.periodic) {
                               _vPeriod = span.high - span.low;
                           }
                           // x toward the curve's furthest sample from the axis.
                           const Vector3d& d = revolution.axis;
                           std::vector<double> samples = sampleParameters(revolution.curve);
                           if (samples.empty()) {
                               samples = {-1.0, 0.0, 1.0};
                           }
                           double furthest = -1.0;
                           for (const double t : samples) {
                               const Vector3d q = evaluate(revolution.curve, t).point - revolution.origin;
                               const Vector3d radial = q - d * q.dot(d);
                               if (radial.magnitude() > furthest) {
                                   furthest = radial.magnitude();
                                   _x = radial;
                               }
                               _seedParameters.emplace_back(t, 0.0);
                               _seedPoints.push_back(evaluate(revolution.curve, t).point);
                           }
                           if (!(_x.magnitude() > 0.0)) {
                               _x = std::abs(d.x()) < 0.9 ? Vector3d(1.0, 0.0, 0.0) : Vector3d(0.0, 1.0, 0.0);
                           }
                           _x = (_x - d * _x.dot(d)).normalised();
                           _y = d.cross(_x);
                           if (!span.periodic) {
                               for (const double t : {span.low, span.high}) {
                                   if (!std::isfinite(t)) {
                                       continue;
                                   }
                                   const Vector3d q = evaluate(revolution.curve, t).point - revolution.origin;
                                   if ((q - d * q.dot(d)).magnitude() <= samePoint) {
                                       _poles.push_back(Pole{false, t, revolution.origin + d * q.dot(d)});
                                   }
                               }
                           }
                       },
                       [&](const surface::Extrusion& extrusion) {
                           const Span span = spanOf(extrusion.curve);
                           _curveSpan = span;
                           _uLow = span.low;
                           _uHigh = span.high;
                           if (span.periodic) {
                               _uPeriod = span.high - span.low;
                           }
                           for (const double t : sampleParameters(extrusion.curve)) {
                               _seedParameters.emplace_back(t, 0.0);
                               _seedPoints.push_back(evaluate(extrusion.curve, t).point);
                           }
                       },
                   },
                   _surface);
    }

    SurfacePoint Parametric::at(double u, double v) const {
        // (u and v are copied: a B-spline's are taken round into its span.)
        return std::visit(Overloaded{
                              [&](const surface::Plane& plane) {
                                  const Frame& f = plane.frame;
                                  return SurfacePoint{f.origin + f.x * u + f.y * v, f.x, f.y};
                              },
                              [&](const surface::Cylinder& cylinder) {
                                  const Frame& f = cylinder.frame;
                                  const double c = std::cos(u);
                                  const double s = std::sin(u);
                                  return SurfacePoint{f.origin + (f.x * c + f.y * s) * cylinder.radius + f.z * v, (f.y * c - f.x * s) * cylinder.radius, f.z};
                              },
                              [&](const surface::Cone& cone) {
                                  const Frame& f = cone.frame;
                                  const double c = std::cos(u);
                                  const double s = std::sin(u);
                                  const double slope = std::tan(cone.semiAngle);
                                  const double radius = cone.radius + v * slope;
                                  const Vector3d radial = f.x * c + f.y * s;
                                  return SurfacePoint{f.origin + radial * radius + f.z * v, (f.y * c - f.x * s) * radius, radial * slope + f.z};
                              },
                              [&](const surface::Sphere& sphere) {
                                  const Frame& f = sphere.frame;
                                  const double cu = std::cos(u);
                                  const double su = std::sin(u);
                                  const double cv = std::cos(v);
                                  const double sv = std::sin(v);
                                  const Vector3d radial = f.x * cu + f.y * su;
                                  const double r = sphere.radius;
                                  return SurfacePoint{f.origin + (radial * cv + f.z * sv) * r, (f.y * cu - f.x * su) * (r * cv), (f.z * cv - radial * sv) * r};
                              },
                              [&](const surface::Torus& torus) {
                                  const Frame& f = torus.frame;
                                  const double cu = std::cos(u);
                                  const double su = std::sin(u);
                                  const double cv = std::cos(v);
                                  const double sv = std::sin(v);
                                  const Vector3d radial = f.x * cu + f.y * su;
                                  const double ring = torus.major + torus.minor * cv;
                                  return SurfacePoint{f.origin + radial * ring + f.z * (torus.minor * sv), (f.y * cu - f.x * su) * ring,
                                                      (f.z * cv - radial * sv) * torus.minor};
                              },
                              [&](const surface::Spline& spline) {
                                  if (_uPeriod) {
                                      u = _uLow + std::fmod(std::fmod(u - _uLow, *_uPeriod) + *_uPeriod, *_uPeriod);
                                  }
                                  if (_vPeriod) {
                                      v = _vLow + std::fmod(std::fmod(v - _vLow, *_vPeriod) + *_vPeriod, *_vPeriod);
                                  }
                                  return evaluateSpline(spline, u, v);
                              },
                              [&](const surface::Revolution& revolution) {
                                  const Vector3d& d = revolution.axis;
                                  const CurvePoint c = evaluate(revolution.curve, inSpan(v, _curveSpan));
                                  const Vector3d q = c.point - revolution.origin;
                                  const Vector3d axial = d * q.dot(d);
                                  const Vector3d radial = q - axial;
                                  const Vector3d across = d.cross(radial);
                                  const double cu = std::cos(u);
                                  const double su = std::sin(u);
                                  const Vector3d axialRate = d * c.tangent.dot(d);
                                  const Vector3d radialRate = c.tangent - axialRate;
                                  return SurfacePoint{revolution.origin + axial + radial * cu + across * su, across * cu - radial * su,
                                                      axialRate + radialRate * cu + d.cross(radialRate) * su};
                              },
                              [&](const surface::Extrusion& extrusion) {
                                  const CurvePoint c = evaluate(extrusion.curve, inSpan(u, _curveSpan));
                                  return SurfacePoint{c.point + extrusion.direction * v, c.tangent, extrusion.direction};
                              },
                          },
                          _surface);
    }

    Point2d Parametric::parametersOf(const Vector3d& point, std::optional<Point2d> seed) const {
        Point2d out = std::visit(Overloaded{
                                     [&](const surface::Plane& plane) {
                                         const Vector3d q = point - plane.frame.origin;
                                         return Point2d(q.dot(plane.frame.x), q.dot(plane.frame.y));
                                     },
                                     [&](const surface::Cylinder& cylinder) {
                                         const Vector3d q = point - cylinder.frame.origin;
                                         return Point2d(wrapped(std::atan2(q.dot(cylinder.frame.y), q.dot(cylinder.frame.x))), q.dot(cylinder.frame.z));
                                     },
                                     [&](const surface::Cone& cone) {
                                         const Frame& f = cone.frame;
                                         const Vector3d q = point - f.origin;
                                         const double slope = std::tan(cone.semiAngle);
                                         const double x = q.dot(f.x);
                                         const double y = q.dot(f.y);
                                         const double z = q.dot(f.z);
                                         // The nearest point on the cone's line in this point's
                                         // half-plane through the axis.
                                         // (On the far side of the apex the point's half-plane
                                         // holds the cone's other half.)
                                         const double rho = std::hypot(x, y);
                                         const double norm2 = 1.0 + slope * slope;
                                         const double near = (z + slope * (rho - cone.radius)) / norm2;
                                         const double far = (z + slope * (-rho - cone.radius)) / norm2;
                                         const double nearOff = std::hypot(cone.radius + near * slope - rho, near - z);
                                         const double farOff = std::hypot(cone.radius + far * slope + rho, far - z);
                                         double u = std::atan2(y, x);
                                         double v = near;
                                         if (farOff < nearOff) {
                                             u += std::numbers::pi;
                                             v = far;
                                         }
                                         return Point2d(wrapped(u), v);
                                     },
                                     [&](const surface::Sphere& sphere) {
                                         const Vector3d q = point - sphere.frame.origin;
                                         const double x = q.dot(sphere.frame.x);
                                         const double y = q.dot(sphere.frame.y);
                                         return Point2d(wrapped(std::atan2(y, x)), std::atan2(q.dot(sphere.frame.z), std::hypot(x, y)));
                                     },
                                     [&](const surface::Torus& torus) {
                                         const Vector3d q = point - torus.frame.origin;
                                         const double x = q.dot(torus.frame.x);
                                         const double y = q.dot(torus.frame.y);
                                         return Point2d(wrapped(std::atan2(y, x)), wrapped(std::atan2(q.dot(torus.frame.z), std::hypot(x, y) - torus.major)));
                                     },
                                     [&](const surface::Spline&) { return splineParameters(point, seed); },
                                     [&](const surface::Revolution&) { return sweptParameters(point, seed); },
                                     [&](const surface::Extrusion&) { return sweptParameters(point, seed); },
                                 },
                                 _surface);
        if (seed) {
            if (_uPeriod) {
                out.x() = nearestPeriod(out.x(), seed->x(), *_uPeriod);
            }
            if (_vPeriod) {
                out.y() = nearestPeriod(out.y(), seed->y(), *_vPeriod);
            }
        }
        return out;
    }

    Point2d Parametric::splineParameters(const Vector3d& point, std::optional<Point2d> seed) const {
        const auto& spline = std::get<surface::Spline>(_surface);
        const auto solve = [&](Point2d uv) {
            double distance = std::numeric_limits<double>::infinity();
            for (int step = 0; step < 32; ++step) {
                const SurfacePoint s = evaluateSpline(spline, uv.x(), uv.y());
                const Vector3d r = point - s.point;
                distance = r.magnitude();
                const double a = s.du.dot(s.du);
                const double b = s.du.dot(s.dv);
                const double c = s.dv.dot(s.dv);
                const double ru = s.du.dot(r);
                const double rv = s.dv.dot(r);
                const double det = a * c - b * b;
                double du = 0.0;
                double dv = 0.0;
                if (det > 1e-12 * (a + c) * (a + c)) {
                    du = (c * ru - b * rv) / det;
                    dv = (a * rv - b * ru) / det;
                } else if (a >= c && a > 0.0) {
                    du = ru / a;
                } else if (c > 0.0) {
                    dv = rv / c;
                }
                Point2d next(uv.x() + du, uv.y() + dv);
                if (!_uPeriod) {
                    next.x() = std::clamp(next.x(), _uLow, _uHigh);
                }
                if (!_vPeriod) {
                    next.y() = std::clamp(next.y(), _vLow, _vHigh);
                }
                if (_uPeriod) {
                    next.x() = _uLow + std::fmod(next.x() - _uLow + 8.0 * *_uPeriod, *_uPeriod);
                }
                if (_vPeriod) {
                    next.y() = _vLow + std::fmod(next.y() - _vLow + 8.0 * *_vPeriod, *_vPeriod);
                }
                const double moved = std::abs(next.x() - uv.x()) / std::max(1e-300, _uHigh - _uLow) + std::abs(next.y() - uv.y()) / std::max(1e-300, _vHigh - _vLow);
                uv = next;
                if (moved < 1e-13) {
                    distance = (point - evaluateSpline(spline, uv.x(), uv.y()).point).magnitude();
                    break;
                }
            }
            return std::pair{uv, distance};
        };
        std::optional<std::pair<Point2d, double>> best;
        if (seed) {
            Point2d start = *seed;
            if (_uPeriod) {
                start.x() = _uLow + std::fmod(start.x() - _uLow + 8.0 * *_uPeriod, *_uPeriod);
            }
            if (_vPeriod) {
                start.y() = _vLow + std::fmod(start.y() - _vLow + 8.0 * *_vPeriod, *_vPeriod);
            }
            best = solve(start);
            if (best->second <= 1e-5) {
                return best->first;
            }
        }
        std::size_t nearest = 0;
        double nearestDistance = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < _seedPoints.size(); ++i) {
            const double d = (_seedPoints[i] - point).magnitude();
            if (d < nearestDistance) {
                nearestDistance = d;
                nearest = i;
            }
        }
        const auto found = solve(_seedParameters[nearest]);
        if (!best || found.second < best->second) {
            best = found;
        }
        return best->first;
    }

    Point2d Parametric::sweptParameters(const Vector3d& point, std::optional<Point2d> seed) const {
        if (const auto* revolution = std::get_if<surface::Revolution>(&_surface)) {
            const Vector3d& d = revolution->axis;
            const Vector3d q = point - revolution->origin;
            const double h = q.dot(d);
            const Vector3d radialVector = q - d * h;
            const double rho = radialVector.magnitude();
            const Span& span = _curveSpan;
            // The curve's parameter: where the circle it turns round on passes
            // nearest the point, by Newton's method from several starts (a
            // curve crossing the axis makes the surface fold over itself, with
            // nearest points that are not nearest): the seed, the nearest
            // sample, and the curve's nearest points to the point turned into
            // its half-plane and the one opposite.
            const auto refined = [&](double v) {
                for (int step = 0; step < 32; ++step) {
                    const CurvePoint c = evaluate(revolution->curve, inSpan(v, span));
                    const Vector3d cq = c.point - revolution->origin;
                    const double ch = cq.dot(d);
                    const Vector3d cr = cq - d * ch;
                    const double crho = cr.magnitude();
                    const double dh = c.tangent.dot(d);
                    const double drho = crho > 0.0 ? cr.dot(c.tangent - d * dh) / crho : (c.tangent - d * dh).magnitude();
                    const double speed2 = dh * dh + drho * drho;
                    if (!(speed2 > 0.0)) {
                        break;
                    }
                    double dv = ((rho - crho) * drho + (h - ch) * dh) / speed2;
                    double next = v + dv;
                    if (!span.periodic && std::isfinite(span.low)) {
                        next = std::clamp(next, span.low, span.high);
                    }
                    dv = next - v;
                    v = next;
                    if (std::abs(dv) <= 1e-14 * std::max(1.0, std::abs(v))) {
                        break;
                    }
                }
                const Vector3d cq = evaluate(revolution->curve, inSpan(v, span)).point - revolution->origin;
                const double ch = cq.dot(d);
                return std::pair{v, std::hypot((cq - d * ch).magnitude() - rho, ch - h)};
            };
            std::vector<double> starts;
            if (seed) {
                starts.push_back(seed->y());
            }
            if (!_seedPoints.empty() && !std::holds_alternative<curve::Line>(revolution->curve)) {
                double nearest = std::numeric_limits<double>::infinity();
                double best = 0.0;
                for (std::size_t i = 0; i < _seedPoints.size(); ++i) {
                    const Vector3d s = _seedPoints[i] - revolution->origin;
                    const double sh = s.dot(d);
                    const double sr = (s - d * sh).magnitude();
                    const double distance = std::hypot(sr - rho, sh - h);
                    if (distance < nearest) {
                        nearest = distance;
                        best = _seedParameters[i].x();
                    }
                }
                starts.push_back(best);
            }
            starts.push_back(parameterOf(revolution->curve, revolution->origin + d * h + _x * rho));
            starts.push_back(parameterOf(revolution->curve, revolution->origin + d * h - _x * rho));
            double v = 0.0;
            double off = std::numeric_limits<double>::infinity();
            for (const double start : starts) {
                const auto [candidate, distance] = refined(start);
                // The seed's answer unless another is nearer by more than rounding.
                if (distance < off - 1e-9 * std::max(1.0, rho)) {
                    v = candidate;
                    off = distance;
                }
            }
            if (span.periodic && !seed) {
                v = span.low + std::fmod(v - span.low + 8.0 * (span.high - span.low), span.high - span.low);
            }
            const Vector3d cq = evaluate(revolution->curve, inSpan(v, span)).point - revolution->origin;
            const Vector3d cr = cq - d * cq.dot(d);
            const double curveAngle = std::atan2(cr.dot(_y), cr.dot(_x));
            const double pointAngle = std::atan2(radialVector.dot(_y), radialVector.dot(_x));
            return Point2d(wrapped(pointAngle - curveAngle), v);
        }
        const auto& extrusion = std::get<surface::Extrusion>(_surface);
        const Vector3d& direction = extrusion.direction;
        const double length2 = direction.dot(direction);
        const Vector3d unit = direction / std::sqrt(length2);
        const Span& span = _curveSpan;
        const auto across = [&](const Vector3d& p) { return p - unit * p.dot(unit); };
        const Vector3d target = across(point);
        double u = 0.0;
        if (seed) {
            u = seed->x();
        } else if (!_seedPoints.empty() && !std::holds_alternative<curve::Line>(extrusion.curve)) {
            double nearest = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < _seedPoints.size(); ++i) {
                const double distance = (across(_seedPoints[i]) - target).magnitude();
                if (distance < nearest) {
                    nearest = distance;
                    u = _seedParameters[i].x();
                }
            }
        } else {
            u = parameterOf(extrusion.curve, point);
        }
        for (int step = 0; step < 32; ++step) {
            const CurvePoint c = evaluate(extrusion.curve, inSpan(u, span));
            const Vector3d rate = across(c.tangent);
            const double speed2 = rate.dot(rate);
            if (!(speed2 > 0.0)) {
                break;
            }
            double du = (target - across(c.point)).dot(rate) / speed2;
            double next = u + du;
            if (!span.periodic && std::isfinite(span.low)) {
                next = std::clamp(next, span.low, span.high);
            }
            du = next - u;
            u = next;
            if (std::abs(du) <= 1e-14 * std::max(1.0, std::abs(u))) {
                break;
            }
        }
        if (span.periodic && !seed) {
            u = span.low + std::fmod(u - span.low + 8.0 * (span.high - span.low), span.high - span.low);
        }
        const Vector3d base = evaluate(extrusion.curve, inSpan(u, span)).point;
        return Point2d(u, (point - base).dot(direction) / length2);
    }

    std::vector<double> Parametric::gridLines(bool alongV, double low, double high, double maxError) const {
        std::vector<double> out;
        if (!(high > low)) {
            return out;
        }
        const auto even = [&](double step) {
            const auto pieces = static_cast<std::size_t>(std::min(4096.0, std::ceil((high - low) / step - 1e-9)));
            for (std::size_t i = 1; i < pieces; ++i) {
                out.push_back(low + (high - low) * static_cast<double>(i) / static_cast<double>(pieces));
            }
        };
        std::visit(Overloaded{
                       [&](const surface::Sphere& sphere) { even(angleStep(sphere.radius, maxError)); },
                       [&](const surface::Torus& torus) { even(angleStep(alongV ? torus.minor : torus.major + torus.minor, maxError)); },
                       [&](const surface::Revolution& revolution) {
                           if (std::holds_alternative<curve::Line>(revolution.curve)) {
                               return;
                           }
                           if (!alongV) {
                               double furthest = 0.0;
                               for (const Vector3d& p : _seedPoints) {
                                   const Vector3d q = p - revolution.origin;
                                   furthest = std::max(furthest, (q - revolution.axis * q.dot(revolution.axis)).magnitude());
                               }
                               even(angleStep(furthest, maxError));
                               return;
                           }
                           const std::vector<double> along = divided(revolution.curve, low, high, maxError);
                           out.assign(along.begin() + 1, along.end() - 1);
                       },
                       [&](const surface::Spline& spline) {
                           const std::vector<double>& knots = alongV ? spline.vKnots : spline.uKnots;
                           const int degree = alongV ? spline.vDegree : spline.uDegree;
                           const int other = alongV ? spline.uDegree : spline.vDegree;
                           if (degree == 1 && other == 1) {
                               return;
                           }
                           const int each = std::max(1, degree);
                           double previous = low;
                           const auto add = [&](double to) {
                               for (int i = 1; i < each; ++i) {
                                   out.push_back(previous + (to - previous) * i / each);
                               }
                           };
                           for (const double knot : knots) {
                               if (knot > previous && knot < high) {
                                   add(knot);
                                   out.push_back(knot);
                                   previous = knot;
                               }
                           }
                           add(high);
                           if (out.size() > 512) {
                               std::vector<double> fewer;
                               for (std::size_t i = 0; i < out.size(); i += (out.size() + 511) / 512) {
                                   fewer.push_back(out[i]);
                               }
                               out = std::move(fewer);
                           }
                       },
                       [&](const auto&) {},
                   },
                   _surface);
        return out;
    }

}  // namespace qicad::detail::step
