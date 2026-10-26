// Format versions of symbol library files (`*.kicad_sym`).
#pragma once

#include <cstdint>

namespace kicad::symbol_library {

    /// Format versions that change how a symbol library is read.
    namespace versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261015;
        /// The initial modern (S-expression) symbol-library format.
        inline constexpr std::int64_t oldest = 20200126;
        inline constexpr std::int64_t generator = 20200827;             ///< `generator` replaced `host`
        inline constexpr std::int64_t overbar_text = 20210606;          ///< `~TEXT~` overbars converted before this
        inline constexpr std::int64_t modern_arcs = 20211014;           ///< start/mid/end arcs
        inline constexpr std::int64_t text_box_at_size = 20220328;      ///< Text box start/end -> at/size
        inline constexpr std::int64_t field_ids_dropped = 20220914;     ///< Fields stopped writing numeric ids
        inline constexpr std::int64_t bar_delimits_atoms = 20240529;    ///< `|` delimits atoms; embedded files
        inline constexpr std::int64_t embedded_checksum = 20240819;     ///< Embedded-file checksum algorithm changed (kept verbatim)
        inline constexpr std::int64_t normalized_hide = 20241004;       ///< Bare `hide` before this
        inline constexpr std::int64_t literal_tilde = 20250318;         ///< `~` meant "empty" pin text before this
        inline constexpr std::int64_t explicit_body_styles = 20250827;  ///< Body styles reliably declared
        inline constexpr std::int64_t stacked_pins = 20250901;          ///< Stacked-pin notation `[ITEM,...]`
        inline constexpr std::int64_t stacked_pin_escapes = 20260622;   ///< Escapes in stacked-pin items
        inline constexpr std::int64_t font_base_thickness = 20260826;   ///< Bold stroke-font thickness is the base width
    }  // namespace versions

}  // namespace kicad::symbol_library
