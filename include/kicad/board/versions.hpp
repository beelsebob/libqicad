// Format versions of board files (`*.kicad_pcb`) and footprint files
// (`*.kicad_mod`).
#pragma once

#include <cstdint>

namespace kicad::board {

    /// Format versions that change how a board is read.
    namespace versions {
        /// The format this library writes.
        inline constexpr std::int64_t current = 20260206;
        /// Newest format this library reads.  Forms of the later milestones are
        /// typed or kept verbatim; those it can identify are refused when writing
        /// (see the milestones below).
        inline constexpr std::int64_t newest_readable = 20261018;
        /// The version of a board without a `version` member (a legacy fallback).
        inline constexpr std::int64_t unversioned_board = 20201115;
        /// `paper` replaces `page` from this version.
        inline constexpr std::int64_t paper_spelling = 20200512;
        /// `footprint` replaces `module` from this version.
        inline constexpr std::int64_t footprint_spelling = 20201115;
        /// Up to and including this version, graphic arcs use legacy
        /// centre/start/sweep geometry (converted to start/mid/end on read).
        inline constexpr std::int64_t last_legacy_arcs = 20210925;
        /// Before this version graphic shapes use a direct `(width W)` member,
        /// converted on read to `(stroke (width W) (type solid))`.
        inline constexpr std::int64_t graphic_stroke = 20211229;
        /// Groups begin at this version, with `id` as the former UUID member in
        /// [from, before).
        inline constexpr std::int64_t group_id_from = 20200811;
        inline constexpr std::int64_t group_id_before = 20231215;
        /// From this version `|` may not appear in an unquoted atom.
        inline constexpr std::int64_t bar_delimits_atoms = 20240706;
        /// From this version object net references are name-only; before it,
        /// non-pad objects use `(net CODE)` and pads `(net CODE NAME)`.
        inline constexpr std::int64_t name_net_references = 20251028;
        /// From this version pad `die_delay` is in picoseconds; before it, a length
        /// in millimetres.
        inline constexpr std::int64_t die_delay_time = 20250927;
        /// From this version footprints use `transform` placement; before it, `at`.
        inline constexpr std::int64_t footprint_transform = 20260616;
        // Milestones after the written format.  Their forms cannot be written in it
        // and are refused, except bold stroke-font thickness, which is converted.
        inline constexpr std::int64_t extruded_bodies = 20260410;    ///< `(model (type extruded) ...)`
        inline constexpr std::int64_t ellipses = 20260508;           ///< `*_ellipse`, `*_ellipse_arc`
        inline constexpr std::int64_t dielectric_models = 20260511;  ///< stackup `dielectric_model`, `spec_frequency`
        inline constexpr std::int64_t net_chains = 20260512;         ///< `net_chains`
        inline constexpr std::int64_t copper_thieving = 20260513;    ///< zone fill `(mode thieving)`; read only from here
        inline constexpr std::int64_t pad_simulation = 20260521;     ///< pad `sim_electrical_type`
        inline constexpr std::int64_t cell_knockout = 20260603;      ///< `table_cell` `knockout`
        inline constexpr std::int64_t image_scale = 20260623;        ///< image scale interpretation
        inline constexpr std::int64_t constraints = 20260624;        ///< `constraint`
        inline constexpr std::int64_t grid_items = 20260728;         ///< `grid_item`
        inline constexpr std::int64_t via_stitching = 20260816;      ///< `generated` of type `via_stitch`
        inline constexpr std::int64_t line_endings = 20260818;       ///< graphic `start_shape`, `end_shape`
        /// From this version a bold stroke font's `thickness` is its base width (the
        /// rendered width is 1.6 times it); before it, the rendered width.
        inline constexpr std::int64_t font_base_thickness = 20260826;
        inline constexpr std::int64_t exclude_from_sim = 20260828;   ///< `attr exclude_from_sim`, variant override
        inline constexpr std::int64_t via_stacks = 20260830;         ///< `generated` of type `via_stack`
        inline constexpr std::int64_t custom_properties = 20260831;  ///< `custom_property`
        inline constexpr std::int64_t drill_charts = 20260901;       ///< `drill_chart`, `drill_map`
        inline constexpr std::int64_t footprint_height = 20261017;   ///< footprint `height`
        inline constexpr std::int64_t placement_links = 20261018;    ///< rule-area zone `link`
    }  // namespace versions

    /// Format versions of footprint-library files (`*.kicad_mod`).  Footprints
    /// and boards share one version sequence and its version-gated rules.
    namespace footprint_versions {
        /// The format this library writes.
        inline constexpr std::int64_t current = versions::current;
        /// Newest format this library reads.
        inline constexpr std::int64_t newest_readable = versions::newest_readable;
        /// The effective version of a footprint file without a `version` member:
        /// the unversioned legacy baseline, before every date gate.  (Footprint
        /// files carry their own version from 20201116.)
        inline constexpr std::int64_t unversioned = 0;
    }  // namespace footprint_versions

}  // namespace kicad::board
