/// @file
/// Internal: fine detail generated for surfaces where an export maps images
/// onto them (glTF): the bumps and roughness of a stylesheet material's
/// SurfaceTexture, or of a material estimated for a model's faces.  Each is a
/// field of values over one copy of a texture, tiling each way.  The patterns
/// are this library's own.
#pragma once

#include <cstdint>
#include <vector>

namespace qicad::detail {

    /// A surface's detail, as qicad::SurfaceTexture describes it.
    struct Surface {
        /// What the detail looks like: random bumps, or glass cloth.
        enum class Pattern { Noise, Weave };
        Pattern pattern = Pattern::Noise;
        /// In millimetres.
        double featureSize = 0.05;
        /// In millimetres: the heights' standard deviation.
        double bumpHeight = 0.001;
        /// The roughness's standard deviation.
        double roughnessVariation = 0.05;

        friend bool operator==(const Surface&, const Surface&) = default;
    };

    /// Values on a grid of `width` by `height` points, row by row from the
    /// top, wrapping round each way.
    struct Field {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<double> values;

        /// The value at column `x`, row `y`, each wrapping round.
        [[nodiscard]] double at(std::int64_t x, std::int64_t y) const;
        /// The value `fx` across and `fy` down one copy (each from 0 to 1,
        /// wrapping round), between the points as an image's pixels are
        /// sampled: each point at the centre of its cell.
        [[nodiscard]] double sample(double fx, double fy) const;
    };

    /// How many of `surface`'s features span a copy `size` millimetres
    /// across: the power of two nearest `size` over the feature size, 2 to
    /// 64 (to 32 for a weave).
    [[nodiscard]] std::uint32_t surfaceCells(const Surface& surface, double size);

    /// `surface`'s bumps over one copy `size` millimetres each way: heights
    /// in millimetres, their mean 0 and standard deviation its bumpHeight.
    /// The same every time for the same surface and size.
    [[nodiscard]] Field surfaceHeights(const Surface& surface, double size);

    /// How far `surface`'s roughness strays over one copy `size` millimetres
    /// each way: mean 0 and standard deviation its roughnessVariation, in
    /// random patches of its feature size (another pattern than its bumps).
    [[nodiscard]] Field surfaceRoughness(const Surface& surface, double size);

}  // namespace qicad::detail
