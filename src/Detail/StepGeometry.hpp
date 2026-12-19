/// @file
/// Internal: the shapes an ISO 10303-21 (STEP) file holds, read from it
/// (Source) for formats that hold only triangles (glTF): its products'
/// assembly, each product's boundary representations (faces on surfaces,
/// bounded by loops of edges on curves, as ISO 10303-42 has them), and their
/// colours (ISO 10303-46), all in millimetres.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "Detail/Step.hpp"
#include "Detail/StepSource.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail::step {

    /// A right-handed frame: an origin and three unit axes at right angles.
    struct Frame {
        Vector3d origin;
        Vector3d x{1.0, 0.0, 0.0};
        Vector3d y{0.0, 1.0, 0.0};
        Vector3d z{0.0, 0.0, 1.0};
    };

    /// The curves of ISO 10303-42 an edge can lie on, each with its own
    /// parameter t.
    namespace curve {
        /// `origin + t · direction` (direction of unit length).
        struct Line {
            Vector3d origin;
            Vector3d direction{1.0, 0.0, 0.0};
        };
        /// `origin + radius (cos t · x + sin t · y)`.
        struct Circle {
            Frame frame;
            double radius = 1.0;
        };
        /// `origin + major cos t · x + minor sin t · y`.
        struct Ellipse {
            Frame frame;
            double major = 1.0;
            double minor = 1.0;
        };
        /// `origin + major cosh t · x + minor sinh t · y`.
        struct Hyperbola {
            Frame frame;
            double major = 1.0;
            double minor = 1.0;
        };
        /// `origin + focal t² · x + 2 focal t · y`.
        struct Parabola {
            Frame frame;
            double focal = 1.0;
        };
        /// A B-spline of `degree` on `knots` (each repeated as often as its
        /// multiplicity), rational when it has `weights` (one a point).
        struct Spline {
            int degree = 1;
            std::vector<Vector3d> points;
            std::vector<double> weights;
            std::vector<double> knots;
        };
        /// Straight from each point to the next, t counting them from 0.
        struct Polyline {
            std::vector<Vector3d> points;
        };
    }  // namespace curve

    using Curve = std::variant<curve::Line, curve::Circle, curve::Ellipse, curve::Hyperbola, curve::Parabola, curve::Spline, curve::Polyline>;

    /// The surfaces of ISO 10303-42 a face can lie on, each with its own
    /// parameters (u, v) as ISO 10303-42 defines them, its normal the way
    /// ∂/∂u × ∂/∂v points.
    namespace surface {
        /// `origin + u · x + v · y`.
        struct Plane {
            Frame frame;
        };
        /// `origin + radius (cos u · x + sin u · y) + v · z`.
        struct Cylinder {
            Frame frame;
            double radius = 1.0;
        };
        /// `origin + (radius + v tan semiAngle)(cos u · x + sin u · y) + v · z`.
        struct Cone {
            Frame frame;
            double radius = 0.0;
            double semiAngle = 0.0;
        };
        /// `origin + radius (cos v (cos u · x + sin u · y) + sin v · z)`.
        struct Sphere {
            Frame frame;
            double radius = 1.0;
        };
        /// `origin + (major + minor cos v)(cos u · x + sin u · y) + minor sin v · z`.
        struct Torus {
            Frame frame;
            double major = 1.0;
            double minor = 1.0;
        };
        /// A B-spline surface: `points` row by row, `uCount` rows of `vCount`
        /// (the first index u's), rational when it has `weights`; each
        /// `closed` where the file says it closes on itself in that direction.
        struct Spline {
            int uDegree = 1;
            int vDegree = 1;
            std::size_t uCount = 0;
            std::size_t vCount = 0;
            std::vector<Vector3d> points;
            std::vector<double> weights;
            std::vector<double> uKnots;
            std::vector<double> vKnots;
            bool uClosed = false;
            bool vClosed = false;
        };
        /// `curve` (its parameter v) turned by u about the axis through
        /// `origin` along `axis`.
        struct Revolution {
            Curve curve;
            Vector3d origin;
            Vector3d axis{0.0, 0.0, 1.0};
        };
        /// `curve` (its parameter u) moved by `v · direction`.
        struct Extrusion {
            Curve curve;
            Vector3d direction{0.0, 0.0, 1.0};
        };
    }  // namespace surface

    using Surface = std::variant<surface::Plane, surface::Cylinder, surface::Cone, surface::Sphere, surface::Torus, surface::Spline, surface::Revolution,
                                 surface::Extrusion>;

    /// A colour a file gives a face or a body: red, green and blue from 0 to 1
    /// as the file has them (taken for sRGB), and how much light passes.
    struct Colour {
        Rgb rgb;
        /// From 0 (opaque) to 1.
        double transparency = 0.0;

        friend bool operator==(const Colour& a, const Colour& b) {
            return a.rgb.red == b.rgb.red && a.rgb.green == b.rgb.green && a.rgb.blue == b.rgb.blue && a.transparency == b.transparency;
        }
    };

    /// A file's products as shapes: each a set of bodies, each body bounded by
    /// shells of faces, and other shapes placed in it.
    struct Geometry {
        /// An edge from vertex `start` to vertex `end` along `curve` (as t
        /// rises when `sameSense`, else as it falls); none when the file's curve
        /// is one this library cannot follow.
        struct Edge {
            std::size_t start = 0;
            std::size_t end = 0;
            std::optional<std::size_t> curve;
            bool sameSense = true;
        };

        /// An edge as a loop takes it: from its start to its end when
        /// `forward`, else back.
        struct Use {
            std::size_t edge = 0;
            bool forward = true;
        };

        /// A face: the part of `surface` its loops bound.  Each loop runs with
        /// the face on its left seen from the side its normal points to, which
        /// is the surface's normal when `sameSense`, else the opposite.
        struct Face {
            /// The ADVANCED_FACE's instance, for saying which face a problem is in.
            std::size_t id = 0;
            /// None when the file's surface is one this library cannot mesh.
            std::optional<std::size_t> surface;
            std::vector<std::vector<Use>> loops;
            bool sameSense = true;
            std::optional<Colour> colour;
            /// Why it cannot be meshed, when the file says something this
            /// library cannot follow (its surface, a loop of points…).
            std::string problem;
        };

        /// Faces bounding a body, facing out of it, or into it when `reversed`.
        struct Shell {
            std::vector<std::size_t> faces;
            bool reversed = false;
            /// Whether the file says it encloses a volume.
            bool closed = true;
        };

        /// A solid (or a set of surfaces), its outer shell first, then any
        /// voids.
        struct Body {
            std::size_t id = 0;
            std::string name;
            std::vector<Shell> shells;
            std::optional<Colour> colour;
        };

        /// A shape placed in another: its own coordinates taken there by
        /// `placement` (a rotation and a translation, in millimetres).
        struct Child {
            std::size_t shape = 0;
            Matrix4x4d placement = Matrix4x4d::identity();
            std::string name;
        };

        /// A product's shape: its bodies, and its parts placed in it.
        struct Shape {
            std::string name;
            std::vector<std::size_t> bodies;
            std::vector<Child> children;
        };

        std::vector<Vector3d> vertices;
        std::vector<Curve> curves;
        std::vector<Surface> surfaces;
        std::vector<Edge> edges;
        std::vector<Face> faces;
        std::vector<Body> bodies;
        std::vector<Shape> shapes;
        /// The shapes of the products at the top of the file's assembly.
        std::vector<std::size_t> roots;
        /// What the file holds that this library leaves out, each once.
        std::vector<std::string> problems;
    };

    /// The shapes `source` holds, in millimetres.  What this library cannot
    /// follow is left out (a body, a face, a placement), saying so in
    /// `problems`; a body made of nothing it can follow is no body.
    [[nodiscard]] Geometry geometryOf(const Source& source);

}  // namespace qicad::detail::step
