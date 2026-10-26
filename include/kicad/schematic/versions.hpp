// Format versions of schematic files (`*.kicad_sch`).
#pragma once

#include <cstdint>

namespace kicad::schematic {

    /// Format versions that change how a schematic is read.
    namespace versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261015;
        /// The first S-expression schematic format.
        inline constexpr std::int64_t oldest = 20200310;
        inline constexpr std::int64_t paper_spelling = 20200506;            ///< `page` -> `paper`
        inline constexpr std::int64_t pin_no_connect = 20210123;            ///< `unconnected` -> `no_connect`
        inline constexpr std::int64_t item_uuids = 20210125;                ///< Item and pin UUIDs introduced
        inline constexpr std::int64_t untrusted_pin_uuids = 20210126;       ///< Placed-pin UUIDs reallocated
        inline constexpr std::int64_t root_uuid = 20210406;                 ///< Root UUID introduced
        inline constexpr std::int64_t overbar_text = 20210606;              ///< `~TEXT~` overbars in text before this
        inline constexpr std::int64_t overbar_bus_alias = 20210621;         ///< ...and in bus aliases before this
        inline constexpr std::int64_t junction_uuid = 20211123;             ///< Junction UUIDs introduced
        inline constexpr std::int64_t text_box_at_size = 20220328;          ///< Text box start/end -> at/size
        inline constexpr std::int64_t default_instance = 20220404;          ///< Placed-symbol `default_instance`
        inline constexpr std::int64_t field_id_legacy = 20220929;           ///< Property `id` became inert
        inline constexpr std::int64_t image_fixed_ppi = 20230121;           ///< Image scale assumed 300 PPI up to this
        inline constexpr std::int64_t per_symbol_instances = 20221002;      ///< Symbol instances under each symbol
        inline constexpr std::int64_t per_sheet_instances = 20221110;       ///< Sheet instances under each sheet
        inline constexpr std::int64_t instance_value_footprint = 20221126;  ///< Instance value/footprint removed
        inline constexpr std::int64_t bar_delimits_atoms = 20240620;        ///< `|` delimits atoms
        inline constexpr std::int64_t normalized_hide = 20241004;           ///< Bare `hide` before this
        inline constexpr std::int64_t literal_tilde = 20250318;             ///< `~` meant "empty" before this
        inline constexpr std::int64_t table_cell_uuids = 20250425;          ///< Table-cell UUIDs introduced
        inline constexpr std::int64_t variant_bom_semantics = 20260306;     ///< Variant `in_bom` inverted before this
        inline constexpr std::int64_t image_scale = 20260623;               ///< Image-scale correction
    }  // namespace versions

}  // namespace kicad::schematic
