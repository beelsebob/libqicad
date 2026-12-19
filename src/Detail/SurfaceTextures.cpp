/// @file
/// Generating surfaces' fine detail: see SurfaceTextures.hpp.
#include "Detail/SurfaceTextures.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace qicad::detail {

    namespace {

        /// Grid points to each of a pattern's cells: enough for the finest
        /// octave of noise to span two, and for a yarn's rounded profile.
        constexpr std::uint32_t noisePoints = 8;
        constexpr std::uint32_t weavePoints = 16;

        /// A well-mixed 32-bit number for a lattice point and a seed.
        std::uint32_t hashOf(std::uint32_t x, std::uint32_t y, std::uint32_t seed) {
            std::uint32_t h = x * 0x9E3779B1u + y * 0x85EBCA77u + seed * 0xC2B2AE3Du + 0x27D4EB2Fu;
            h ^= h >> 16;
            h *= 0x7FEB352Du;
            h ^= h >> 15;
            h *= 0x846CA68Bu;
            h ^= h >> 16;
            return h;
        }

        /// Gradient noise at (x, y), in units of its lattice, repeating every
        /// `period` lattice cells each way: at each lattice point a slope of
        /// one in a random direction, blended smoothly between them.
        double gradientNoise(double x, double y, std::uint32_t period, std::uint32_t seed) {
            const double x0 = std::floor(x);
            const double y0 = std::floor(y);
            const double dx = x - x0;
            const double dy = y - y0;
            const auto wrap = [&](double v) {
                const auto p = static_cast<std::int64_t>(period);
                return static_cast<std::uint32_t>(((static_cast<std::int64_t>(v) % p) + p) % p);
            };
            const auto corner = [&](int i, int j) {
                const double angle = hashOf(wrap(x0 + i), wrap(y0 + j), seed) * (2.0 * std::numbers::pi / 4294967296.0);
                return std::cos(angle) * (dx - i) + std::sin(angle) * (dy - j);
            };
            const auto fade = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
            const double u = fade(dx);
            const double v = fade(dy);
            const double top = corner(0, 0) + (corner(1, 0) - corner(0, 0)) * u;
            const double bottom = corner(0, 1) + (corner(1, 1) - corner(0, 1)) * u;
            return top + (bottom - top) * v;
        }

        /// Three octaves of gradient noise at (x, y), in units of the coarsest
        /// lattice, which repeats every `cells`: each finer octave half the
        /// size and half as strong.
        double octaves(double x, double y, std::uint32_t cells, std::uint32_t seed) {
            double out = 0.0;
            double scale = 1.0;
            double strength = 1.0;
            for (std::uint32_t k = 0; k < 3; ++k) {
                out += strength * gradientNoise(x * scale, y * scale, cells * static_cast<std::uint32_t>(scale), seed + k * 101u);
                scale *= 2.0;
                strength *= 0.5;
            }
            return out;
        }

        /// `field`'s values moved and scaled to mean 0 and standard deviation
        /// `deviation` (all 0 where they do not vary).
        void normalise(Field& field, double deviation) {
            if (field.values.empty()) {
                return;
            }
            double mean = 0.0;
            for (const double v : field.values) {
                mean += v;
            }
            mean /= static_cast<double>(field.values.size());
            double square = 0.0;
            for (const double v : field.values) {
                square += (v - mean) * (v - mean);
            }
            const double spread = std::sqrt(square / static_cast<double>(field.values.size()));
            for (double& v : field.values) {
                v = spread > 0.0 ? (v - mean) * (deviation / spread) : 0.0;
            }
        }

        /// A field of `cells` cells each way, `points` grid points to a cell,
        /// each point `value(x, y)` at its centre in cell units.
        template <typename Value>
        Field fieldOf(std::uint32_t cells, std::uint32_t points, const Value& value) {
            Field out;
            out.width = out.height = cells * points;
            out.values.resize(static_cast<std::size_t>(out.width) * out.height);
            for (std::uint32_t y = 0; y < out.height; ++y) {
                for (std::uint32_t x = 0; x < out.width; ++x) {
                    out.values[static_cast<std::size_t>(y) * out.width + x] = value((x + 0.5) / points, (y + 0.5) / points);
                }
            }
            return out;
        }

        /// A plain weave's height at (u, v), in units of the yarns' spacing:
        /// yarns along u centred at each v + 0.5, and along v at each u + 0.5,
        /// each rounded across and rising where it passes over the other.
        double weaveAt(double u, double v) {
            constexpr double halfWidth = 0.45;
            const auto across = [&](double d) { return std::max(0.0, std::cos(std::numbers::pi / 2.0 * d / halfWidth)); };
            const double j = std::floor(v);
            const double i = std::floor(u);
            // Yarn j passes over yarn i where i + j is even.
            const double alongU = across(v - j - 0.5) * (0.35 + 0.65 * (0.5 + 0.5 * std::cos(std::numbers::pi * (u - 0.5 + j))));
            const double alongV = across(u - i - 0.5) * (0.35 + 0.65 * (0.5 - 0.5 * std::cos(std::numbers::pi * (v - 0.5 + i))));
            return std::max(alongU, alongV);
        }

    }  // namespace

    double Field::at(std::int64_t x, std::int64_t y) const {
        const auto w = static_cast<std::int64_t>(width);
        const auto h = static_cast<std::int64_t>(height);
        x = ((x % w) + w) % w;
        y = ((y % h) + h) % h;
        return values[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }

    double Field::sample(double fx, double fy) const {
        const double px = fx * width - 0.5;
        const double py = fy * height - 0.5;
        const double x0 = std::floor(px);
        const double y0 = std::floor(py);
        const double tx = px - x0;
        const double ty = py - y0;
        const auto x = static_cast<std::int64_t>(x0);
        const auto y = static_cast<std::int64_t>(y0);
        const double top = at(x, y) * (1.0 - tx) + at(x + 1, y) * tx;
        const double bottom = at(x, y + 1) * (1.0 - tx) + at(x + 1, y + 1) * tx;
        return top * (1.0 - ty) + bottom * ty;
    }

    std::uint32_t surfaceCells(const Surface& surface, double size) {
        const double most = surface.pattern == Surface::Pattern::Weave ? 5.0 : 6.0;
        const double power = surface.featureSize > 0.0 && size > 0.0 ? std::round(std::log2(size / surface.featureSize)) : 1.0;
        return std::uint32_t{1} << static_cast<std::uint32_t>(std::clamp(power, 1.0, most));
    }

    Field surfaceHeights(const Surface& surface, double size) {
        const std::uint32_t cells = surfaceCells(surface, size);
        Field out;
        if (surface.pattern == Surface::Pattern::Weave) {
            // The yarns, with their fibres' fine roughness on them.
            out = fieldOf(cells, weavePoints, [&](double u, double v) { return weaveAt(u, v) + 0.06 * octaves(u * 4.0, v * 4.0, cells * 4, 7u); });
        } else {
            out = fieldOf(cells, noisePoints, [&](double u, double v) { return octaves(u, v, cells, 1u); });
        }
        normalise(out, surface.bumpHeight);
        return out;
    }

    Field surfaceRoughness(const Surface& surface, double size) {
        const std::uint32_t cells = surfaceCells(surface, size);
        Field out = fieldOf(cells, noisePoints, [&](double u, double v) { return octaves(u, v, cells, 1013u); });
        normalise(out, surface.roughnessVariation);
        return out;
    }

}  // namespace qicad::detail
