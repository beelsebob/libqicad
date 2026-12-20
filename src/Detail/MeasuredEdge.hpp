/// @file
/// Internal: edges measured along their length, for lines that stop short of
/// their ends and for dashes.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/OffsetCurve.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    /// The Bézier `curve` follows from `t0` to `t1`.
    inline geo::Bezier2d bezierPiece(const geo::Bezier2d& curve, double t0, double t1) {
        // Splits at `t`, keeping the part before it.
        const auto before = [](const geo::Bezier2d& c, double t) {
            const Point2d a = c.start + (c.control1 - c.start) * t;
            const Point2d b = c.control1 + (c.control2 - c.control1) * t;
            const Point2d d = c.control2 + (c.end - c.control2) * t;
            const Point2d ab = a + (b - a) * t;
            const Point2d bd = b + (d - b) * t;
            return geo::Bezier2d{c.start, a, ab, ab + (bd - ab) * t};
        };
        const geo::Bezier2d head = before(curve, t1);
        const geo::Bezier2d reversed{head.end, head.control2, head.control1, head.start};
        const geo::Bezier2d tail = before(reversed, t1 > 0.0 ? 1.0 - t0 / t1 : 1.0);
        return {tail.end, tail.control2, tail.control1, tail.start};
    }

    /// An edge measured along its length, so that the part of it between
    /// two distances along it can be taken.  A curve is measured by how
    /// fast it goes along it, nothing of it taken as straight, in
    /// stretches of its parameter halved until they say the same as their
    /// halves, within what could show on the board's grid.
    class MeasuredEdge {
    public:
        explicit MeasuredEdge(const geo::BRep2d::Edge& edge) : _edge(edge) {
            if (qicad::holdsAlternative<geo::Bezier2d>(edge) || qicad::holdsAlternative<geo::EllipseArc2d>(edge) ||
                qicad::holdsAlternative<geo::OffsetCurve2d>(edge)) {
                constexpr std::size_t stretches = 16;
                _parameters.push_back(0.0);
                _lengths.push_back(0.0);
                for (std::size_t i = 0; i < stretches; ++i) {
                    add(static_cast<double>(i) / stretches, static_cast<double>(i + 1) / stretches, 0);
                }
            }
        }

        [[nodiscard]] double length() const {
            if (!_lengths.empty()) {
                return _lengths.back();
            }
            if (const auto* line = qicad::getIf<geo::Line2d>(&_edge)) {
                return line->length();
            }
            return qicad::get<geo::Arc2d>(_edge).length();
        }

        /// The part of the edge from `from` to `to` along it.
        [[nodiscard]] geo::BRep2d::Edge between(double from, double to) const {
            const double s0 = parameterAt(from);
            const double s1 = parameterAt(to);
            return qicad::visit(
                [&](const auto& e) -> geo::BRep2d::Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        return geo::Line2d{e.start + e.direction() * s0, e.start + e.direction() * s1};
                    } else if constexpr (std::is_same_v<E, geo::Bezier2d>) {
                        return bezierPiece(e, s0, s1);
                    } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                        return e.piece(s0, s1);
                    } else {
                        E piece = e;
                        piece.start = e.start + e.sweep * s0;
                        piece.sweep = e.sweep * (s1 - s0);
                        return piece;
                    }
                },
                _edge);
        }

    private:
        /// Lengths this close are the same, far below the board's grid.
        static constexpr double sameLength = 1e-12;

        /// How far along the edge it goes from the parameter `s0` to `s1`, by five-point
        /// Gauss-Legendre quadrature.
        [[nodiscard]] double lengthBetween(double s0, double s1) const {
            static constexpr std::array<std::pair<double, double>, 5> points{
                {{0.0, 0.5688888888888889},
                 {-0.5384693101056831, 0.4786286704993665},
                 {0.5384693101056831, 0.4786286704993665},
                 {-0.9061798459386640, 0.2369268850561891},
                 {0.9061798459386640, 0.2369268850561891}}};
            const double half = (s1 - s0) / 2.0;
            double out = 0.0;
            for (const auto& [place, weight] : points) {
                out += weight * geo::BRep2d::runningAt(_edge, s0 + half * (place + 1.0)).magnitude();
            }
            return out * half;
        }

        /// Adds the stretch of the curve from `s0` to `s1`, halving it until that says no
        /// more or `depth` runs out.
        void add(double s0, double s1, int depth) {
            const double middle = (s0 + s1) / 2.0;
            const double halves = lengthBetween(s0, middle) + lengthBetween(middle, s1);
            if (depth >= 24 || std::abs(lengthBetween(s0, s1) - halves) <= sameLength) {
                _parameters.push_back(s1);
                _lengths.push_back(_lengths.back() + halves);
                return;
            }
            add(s0, middle, depth + 1);
            add(middle, s1, depth + 1);
        }

        /// The parameter `distance` along the edge.
        [[nodiscard]] double parameterAt(double distance) const {
            const double total = length();
            if (!(total > 0.0)) {
                return 0.0;
            }
            if (_lengths.empty()) {
                return std::clamp(distance / total, 0.0, 1.0);
            }
            const auto upper = std::ranges::upper_bound(_lengths, distance);
            if (upper == _lengths.begin()) {
                return 0.0;
            }
            if (upper == _lengths.end()) {
                return 1.0;
            }
            const auto i = static_cast<std::size_t>(upper - _lengths.begin());
            const double wanted = distance - _lengths[i - 1];
            const double span = _lengths[i] - _lengths[i - 1];
            // By Newton's method, kept within the stretch.
            double low = _parameters[i - 1];
            double high = _parameters[i];
            double s = span > 0.0 ? low + (high - low) * (wanted / span) : low;
            for (int n = 0; n < 64; ++n) {
                const double over = lengthBetween(_parameters[i - 1], s) - wanted;
                if (std::abs(over) <= sameLength) {
                    break;
                }
                (over > 0.0 ? high : low) = s;
                const double speed = geo::BRep2d::runningAt(_edge, s).magnitude();
                const double next = speed > 0.0 ? s - over / speed : low;
                s = next > low && next < high ? next : (low + high) / 2.0;
            }
            return s;
        }

        geo::BRep2d::Edge _edge;
        /// Parameters along a curve, and the distance along it to each.
        std::vector<double> _parameters;
        std::vector<double> _lengths;
    };

}  // namespace qicad::detail
