/// @file
/// Declarations of the geometry types that the headers they depend on refer
/// back to, so those headers can name them before they are defined.
#pragma once

#include <concepts>
#include <cstddef>
#include <type_traits>

namespace qicad::geo {

    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct Line;

    template <std::floating_point T>
    struct Arc;

    template <std::floating_point T>
    struct EllipseArc;

    template <std::floating_point T>
    struct OffsetCurve;

    template <std::floating_point T>
    struct BRep;

    template <std::size_t N, std::floating_point T>
        requires(N >= 1)
    struct Bezier;

    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct RoundBox;

    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct OrientedBox;

}  // namespace qicad::geo
