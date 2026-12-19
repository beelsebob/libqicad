/// @file
/// Internal: the curves and surfaces of a STEP file's shapes (StepGeometry.hpp)
/// evaluated: where each is at a parameter and how it moves there, the
/// parameters of a point on it, its periods and the points where its
/// parameters fail (a sphere's poles, a cone's apex), and how finely to divide
/// it so that straight pieces stay within a distance of it.
#pragma once

#include <optional>
#include <vector>

#include "Detail/StepGeometry.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail::step {

    /// The parameters a curve runs over, from `low` to `high` (infinite for a
    /// line), repeating with a period of `high - low` when `periodic`.
    struct Span {
        double low = 0.0;
        double high = 0.0;
        bool periodic = false;
    };

    /// A point of a curve and its derivative by the parameter.
    struct CurvePoint {
        Vector3d point;
        Vector3d tangent;
    };

    [[nodiscard]] CurvePoint evaluate(const Curve& curve, double t);
    [[nodiscard]] Span spanOf(const Curve& curve);
    /// The parameter of the point of `curve` nearest `point` (for a periodic
    /// curve, within its span), searching from `seed` when given.
    [[nodiscard]] double parameterOf(const Curve& curve, const Vector3d& point, std::optional<double> seed = std::nullopt);
    /// Parameters along `curve` from `from` to `to` (either way, both
    /// included) such that each chord between neighbours stays within
    /// `maxError` of the curve between them.
    [[nodiscard]] std::vector<double> divided(const Curve& curve, double from, double to, double maxError);

    /// How far a step of `angle` along a circle of `radius` strays from it,
    /// turned round: the largest angle whose chord stays within `maxError`,
    /// at most a quarter turn.
    [[nodiscard]] double angleStep(double radius, double maxError);

    /// A point of a surface and its derivatives by u and v.
    struct SurfacePoint {
        Vector3d point;
        Vector3d du;
        Vector3d dv;

        /// ∂/∂u × ∂/∂v: the way the surface's normal points (zero where its
        /// parameters fail).
        [[nodiscard]] Vector3d normal() const { return du.cross(dv); }
    };

    /// A surface ready to evaluate.
    class Parametric {
    public:
        /// Where one parameter fails: along u = `at` (when `vFails`, v means
        /// nothing there) or v = `at` (u means nothing), the surface is the
        /// single point `point`.
        struct Pole {
            bool vFails = false;
            double at = 0.0;
            Vector3d point;
        };

        /// `surface`, ready to be evaluated.
        explicit Parametric(const Surface& surface);

        /// The point of the surface at (`u`, `v`).
        [[nodiscard]] SurfacePoint at(double u, double v) const;
        /// The parameters of the point of the surface nearest `point`, from
        /// `seed` when given.  Periodic parameters are taken nearest the
        /// seed's, else within their first period.
        [[nodiscard]] Point2d parametersOf(const Vector3d& point, std::optional<Point2d> seed = std::nullopt) const;

        /// After how far in u the surface repeats, if it does.
        [[nodiscard]] std::optional<double> uPeriod() const { return _uPeriod; }
        /// After how far in v the surface repeats, if it does.
        [[nodiscard]] std::optional<double> vPeriod() const { return _vPeriod; }
        /// The places where the surface comes to a point.
        [[nodiscard]] const std::vector<Pole>& poles() const { return _poles; }
        /// Whether the surface is a plane.
        [[nodiscard]] bool plane() const { return std::holds_alternative<surface::Plane>(_surface); }

        /// Where a grid across the parameters needs lines, from `low` to `high`
        /// in u (or with `alongV` in v), so that a mesh on it strays no more
        /// than about `maxError` from the surface: none where the surface is
        /// straight that way, or flat.
        [[nodiscard]] std::vector<double> gridLines(bool alongV, double low, double high, double maxError) const;

    private:
        /// The parameters of `point` on a spline surface, sought from `seed`.
        Point2d splineParameters(const Vector3d& point, std::optional<Point2d> seed) const;
        /// The parameters of `point` on a surface swept by a curve, sought from `seed`.
        Point2d sweptParameters(const Vector3d& point, std::optional<Point2d> seed) const;

        Surface _surface;
        std::optional<double> _uPeriod;
        std::optional<double> _vPeriod;
        std::vector<Pole> _poles;
        /// For a B-spline surface (or the curve of a swept one), samples to
        /// start a search for a point's parameters from.
        std::vector<Point2d> _seedParameters;
        std::vector<Vector3d> _seedPoints;
        /// For a surface of revolution: x, the way from the axis toward the
        /// curve, and y, the axis crossed with it.
        Vector3d _x;
        Vector3d _y;
        /// The span of a swept surface's curve.
        Span _curveSpan;
        double _uLow = 0.0;
        double _uHigh = 0.0;
        double _vLow = 0.0;
        double _vHigh = 0.0;
    };

}  // namespace qicad::detail::step
