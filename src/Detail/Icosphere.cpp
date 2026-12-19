/// @file
/// Geodesic spheres: see Icosphere.hpp.
#include "Detail/Icosphere.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <tuple>
#include <utility>

namespace qicad::detail {

    namespace {

        /// The icosahedron's corners, on the unit sphere: (0, ±1, ±φ) and its
        /// cyclic turns.
        std::array<Vector3d, 12> corners() {
            const double phi = std::numbers::phi;
            const std::array<Vector3d, 12> raw{Vector3d(-1.0, phi, 0.0), Vector3d(1.0, phi, 0.0),  Vector3d(-1.0, -phi, 0.0), Vector3d(1.0, -phi, 0.0),
                                               Vector3d(0.0, -1.0, phi), Vector3d(0.0, 1.0, phi),  Vector3d(0.0, -1.0, -phi), Vector3d(0.0, 1.0, -phi),
                                               Vector3d(phi, 0.0, -1.0), Vector3d(phi, 0.0, 1.0),  Vector3d(-phi, 0.0, -1.0), Vector3d(-phi, 0.0, 1.0)};
            std::array<Vector3d, 12> out;
            for (std::size_t i = 0; i < raw.size(); ++i) {
                out[i] = raw[i].normalised();
            }
            return out;
        }

        /// Its faces, each counter-clockwise seen from outside.
        constexpr std::array<std::array<std::uint32_t, 3>, 20> faces{{{0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11},
                                                                      {1, 5, 9},  {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                                                      {3, 9, 4},  {3, 4, 2},  {3, 2, 6},   {3, 6, 8},  {3, 8, 9},
                                                                      {4, 9, 5},  {2, 4, 11}, {6, 2, 10},  {8, 6, 7},  {9, 8, 1}}};

        /// The point `i` of `n` along from a to b and `j` of `n` from a to c,
        /// pushed out onto the sphere.
        Vector3d lattice(const Vector3d& a, const Vector3d& b, const Vector3d& c, int n, int i, int j) {
            const double k = static_cast<double>(n - i - j);
            return ((a * k + b * static_cast<double>(i) + c * static_cast<double>(j)) / static_cast<double>(n)).normalised();
        }

        /// How far inside the sphere triangle (a, b, c) comes at most: one
        /// less the distance of its plane from the centre.
        double inside(const Vector3d& a, const Vector3d& b, const Vector3d& c) {
            const Vector3d normal = (b - a).cross(c - a);
            const double length = normal.magnitude();
            return length > 0.0 ? 1.0 - std::abs(normal.dot(a)) / length : 0.0;
        }

        /// The deviation and longest side of frequency `n`'s triangles, from
        /// one face of the icosahedron (each face is cut as each other is).
        std::pair<double, double> measured(int n) {
            const auto points = corners();
            const Vector3d& a = points[faces[0][0]];
            const Vector3d& b = points[faces[0][1]];
            const Vector3d& c = points[faces[0][2]];
            double deviation = 0.0;
            double longest = 0.0;
            for (int i = 0; i < n; ++i) {
                for (int j = 0; i + j < n; ++j) {
                    const Vector3d p = lattice(a, b, c, n, i, j);
                    const Vector3d q = lattice(a, b, c, n, i + 1, j);
                    const Vector3d r = lattice(a, b, c, n, i, j + 1);
                    deviation = std::max(deviation, inside(p, q, r));
                    longest = std::max({longest, (q - p).magnitude(), (r - q).magnitude(), (p - r).magnitude()});
                    if (i + j + 1 < n) {
                        const Vector3d s = lattice(a, b, c, n, i + 1, j + 1);
                        deviation = std::max(deviation, inside(q, s, r));
                        longest = std::max({longest, (s - q).magnitude(), (r - s).magnitude()});
                    }
                }
            }
            return {deviation, longest};
        }

        std::unique_ptr<Icosphere> made(int n) {
            auto out = std::make_unique<Icosphere>();
            out->frequency = n;
            const auto points = corners();
            // Each point named by the icosahedron's corners it lies between and
            // how far toward each, so that faces sharing a side or a corner
            // share its points.
            using Key = std::array<std::uint32_t, 6>;
            std::map<Key, std::uint32_t> numbered;
            const auto pointAt = [&](const std::array<std::uint32_t, 3>& face, int i, int j) {
                std::array<std::pair<std::uint32_t, std::uint32_t>, 3> weights{
                    {{face[0], static_cast<std::uint32_t>(n - i - j)}, {face[1], static_cast<std::uint32_t>(i)}, {face[2], static_cast<std::uint32_t>(j)}}};
                for (auto& [corner, weight] : weights) {
                    if (weight == 0) {
                        corner = 0;
                    }
                }
                std::ranges::sort(weights);
                const Key key{weights[0].first, weights[0].second, weights[1].first, weights[1].second, weights[2].first, weights[2].second};
                const auto [at, added] = numbered.try_emplace(key, static_cast<std::uint32_t>(out->points.size()));
                if (added) {
                    out->points.push_back(lattice(points[face[0]], points[face[1]], points[face[2]], n, i, j));
                }
                return at->second;
            };
            for (const auto& face : faces) {
                for (int i = 0; i < n; ++i) {
                    for (int j = 0; i + j < n; ++j) {
                        const std::uint32_t p = pointAt(face, i, j);
                        const std::uint32_t q = pointAt(face, i + 1, j);
                        const std::uint32_t r = pointAt(face, i, j + 1);
                        out->triangles.push_back({p, q, r});
                        if (i + j + 1 < n) {
                            out->triangles.push_back({q, pointAt(face, i + 1, j + 1), r});
                        }
                    }
                }
            }
            std::tie(out->deviation, out->longestSide) = measured(n);
            return out;
        }

        std::mutex& lock() {
            static std::mutex mutex;
            return mutex;
        }

    }  // namespace

    const Icosphere& icosphere(int frequency) {
        frequency = std::clamp(frequency, 1, mostFrequency);
        static std::map<int, std::unique_ptr<Icosphere>> kept;
        const std::scoped_lock guard(lock());
        auto& slot = kept[frequency];
        if (!slot) {
            slot = made(frequency);
        }
        return *slot;
    }

    const Icosphere& icosphereWithin(double radius, double maxError) {
        if (!(radius > 0.0) || !(maxError > 0.0)) {
            return icosphere(!(radius > 0.0) ? 1 : mostFrequency);
        }
        const double allowed = maxError / radius;
        const auto within = [&](int n) { return measured(n).first <= allowed; };
        // The deviation falls about as the square of the frequency.
        static const double scale = measured(16).first * 256.0;
        int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(scale / allowed))), 1, mostFrequency);
        while (n > 1 && within(n - 1)) {
            --n;
        }
        while (n < mostFrequency && !within(n)) {
            ++n;
        }
        return icosphere(n);
    }

}  // namespace qicad::detail
