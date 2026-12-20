/// @file
/// QICAD_INLINE, for the small operations geometry is made of.
#pragma once

/// Put before a function of a few instructions that inner loops call, such as
/// adding two vectors, to have GCC inline it wherever it is called.  GCC
/// otherwise stops inlining once a function has grown long, as those combining
/// shapes are, and calls even these; Clang inlines them unasked.  It has no
/// effect without optimisation, so they can still be stepped into.
#if defined(__GNUC__) && !defined(__clang__) && defined(__OPTIMIZE__)
#define QICAD_INLINE [[gnu::always_inline]]
#else
#define QICAD_INLINE
#endif
