/// @file
/// Format versions of symbol library files (`*.kicad_sym`).
#pragma once

#include <cstdint>

namespace qicad::symbolLibrary {

    /// Format versions that change how a symbol library is read.
    namespace versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261130;
        /// The initial modern (S-expression) symbol-library format.
        inline constexpr std::int64_t oldest = 20200126;
        inline constexpr std::int64_t generator = 20200827;           ///< `generator` replaced `host`
        inline constexpr std::int64_t overbarText = 20210606;         ///< `~TEXT~` overbars converted before this
        inline constexpr std::int64_t modernArcs = 20211014;          ///< start/mid/end arcs
        inline constexpr std::int64_t textBoxAtSize = 20220328;       ///< Text box start/end -> at/size
        inline constexpr std::int64_t fieldIdsDropped = 20220914;     ///< Fields stopped writing numeric ids
        inline constexpr std::int64_t descriptionField = 20230620;    ///< `ki_description` -> `Description`
        inline constexpr std::int64_t barDelimitsAtoms = 20240529;    ///< `|` delimits atoms; embedded files
        inline constexpr std::int64_t embeddedChecksum = 20240819;    ///< Embedded-file checksum algorithm changed (kept verbatim)
        inline constexpr std::int64_t normalizedHide = 20241004;      ///< Bare `hide` before this
        inline constexpr std::int64_t literalTilde = 20250318;        ///< `~` meant "empty" pin text before this
        inline constexpr std::int64_t explicitBodyStyles = 20250827;  ///< Body styles reliably declared
        inline constexpr std::int64_t stackedPins = 20250901;         ///< Stacked-pin notation `[ITEM,...]`
        inline constexpr std::int64_t stackedPinEscapes = 20260622;   ///< Escapes in stacked-pin items
        inline constexpr std::int64_t fontBaseThickness = 20260826;   ///< Bold stroke-font thickness is the base width
        inline constexpr std::int64_t pinMetadata = 20261106;         ///< Advanced with the schematic's pin `custom_property`
        inline constexpr std::int64_t pinStackDisplay = 20261123;     ///< Pin `number_display` and `stack_icon_on_name`
        inline constexpr std::int64_t ellipseArcEndings = 20261130;   ///< Line endings on elliptical arcs
    }  // namespace versions

}  // namespace qicad::symbolLibrary
