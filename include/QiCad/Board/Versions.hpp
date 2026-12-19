/// @file
/// Format versions of board files (`*.kicad_pcb`) and footprint files
/// (`*.kicad_mod`).
#pragma once

#include <cstdint>

namespace qicad::board {

    /// Format versions that change how a board is read.
    namespace versions {
        /// The format this library writes.
        inline constexpr std::int64_t current = 20260206;
        /// Newest format this library reads.  Forms of the later milestones are
        /// typed or kept verbatim; those it can identify are refused when writing
        /// (see the milestones below).
        inline constexpr std::int64_t newestReadable = 20261217;
        /// The version of a board without a `version` member (a legacy fallback).
        inline constexpr std::int64_t unversionedBoard = 20201115;
        /// `paper` replaces `page` from this version.
        inline constexpr std::int64_t paperSpelling = 20200512;
        /// `footprint` replaces `module` from this version.
        inline constexpr std::int64_t footprintSpelling = 20201115;
        /// Up to and including this version, graphic arcs use legacy
        /// centre/start/sweep geometry (converted to start/mid/end on read).
        inline constexpr std::int64_t lastLegacyArcs = 20210925;
        /// Before this version graphic shapes use a direct `(width W)` member,
        /// converted on read to `(stroke (width W) (type solid))`.
        inline constexpr std::int64_t graphicStroke = 20211229;
        /// Groups begin at this version, with `id` as the former UUID member in
        /// [from, before).
        inline constexpr std::int64_t groupIdFrom = 20200811;
        inline constexpr std::int64_t groupIdBefore = 20231215;  ///< The format in which groups' `id` became `uuid`.
        /// From this version `|` may not appear in an unquoted atom.
        inline constexpr std::int64_t barDelimitsAtoms = 20240706;
        /// From this version object net references are name-only; before it,
        /// non-pad objects use `(net CODE)` and pads `(net CODE NAME)`.
        inline constexpr std::int64_t nameNetReferences = 20251028;
        /// From this version pad `die_delay` is in picoseconds; before it, a length
        /// in millimetres.
        inline constexpr std::int64_t dieDelayTime = 20250927;
        /// From this version a custom pad's `primitives` may hold
        /// `gr_vector` thermal-spoke templates.
        inline constexpr std::int64_t padThermalVectors = 20230913;
        /// From this version a via's absent covering, plugging, filling and
        /// capping inherit the board's defaults; before it, they are off.
        inline constexpr std::int64_t viaProtectionDefaults = 20250228;
        /// From this version footprints use `transform` placement; before it, `at`.
        inline constexpr std::int64_t footprintTransform = 20260616;
        // Milestones after the written format.  Their forms cannot be written in it
        // and are refused, except bold stroke-font thickness, which is converted.
        inline constexpr std::int64_t extrudedBodies = 20260410;    ///< `(model (type extruded) ...)`
        inline constexpr std::int64_t ellipses = 20260508;          ///< `*_ellipse`, `*_ellipse_arc`
        inline constexpr std::int64_t dielectricModels = 20260511;  ///< stackup `dielectric_model`, `spec_frequency`
        inline constexpr std::int64_t netChains = 20260512;         ///< `net_chains`
        inline constexpr std::int64_t copperThieving = 20260513;    ///< zone fill `(mode thieving)`; read only from here
        inline constexpr std::int64_t padSimulation = 20260521;     ///< pad `sim_electrical_type`
        inline constexpr std::int64_t cellKnockout = 20260603;      ///< `table_cell` `knockout`
        inline constexpr std::int64_t imageScale = 20260623;        ///< image scale interpretation
        inline constexpr std::int64_t constraints = 20260624;       ///< `constraint`
        inline constexpr std::int64_t gridItems = 20260728;         ///< `grid_item`
        inline constexpr std::int64_t viaStitching = 20260816;      ///< `generated` of type `via_stitch`
        inline constexpr std::int64_t lineEndings = 20260818;       ///< graphic `start_shape`, `end_shape`
        /// From this version a bold stroke font's `thickness` is its base width (the
        /// rendered width is 1.6 times it); before it, the rendered width.
        inline constexpr std::int64_t fontBaseThickness = 20260826;
        inline constexpr std::int64_t excludeFromSimulation = 20260828;  ///< `attr exclude_from_sim`, variant override
        inline constexpr std::int64_t viaStacks = 20260830;              ///< `generated` of type `via_stack`
        inline constexpr std::int64_t customProperties = 20260831;       ///< `custom_property`
        inline constexpr std::int64_t drillCharts = 20260901;            ///< `drill_chart`, `drill_map`
        inline constexpr std::int64_t footprintHeight = 20261017;        ///< footprint `height`
        inline constexpr std::int64_t placementLinks = 20261018;         ///< rule-area zone `link`
        inline constexpr std::int64_t imageRotation = 20261025;          ///< image `rotate`, `opacity`
        /// Footprint files alone: the `kicad_footprint_lib` record round a footprint.
        inline constexpr std::int64_t footprintLibraryHeader = 20261028;
        inline constexpr std::int64_t stackupTables = 20261030;     ///< `stackup_table`; boards alone
        inline constexpr std::int64_t nonComponentPads = 20261031;  ///< pad type `non_component`
        inline constexpr std::int64_t drillTolerances = 20261217;   ///< `drill_symbol_profile` `tolerance`; boards alone
    }  // namespace versions

    /// Format versions of footprint-library files (`*.kicad_mod`).  Footprints
    /// and boards share the version-gated rules of one sequence, though some of its
    /// versions are of one alone.
    namespace footprintVersions {
        /// The format this library writes.
        inline constexpr std::int64_t current = versions::current;
        /// Newest format this library reads.
        inline constexpr std::int64_t newestReadable = versions::newestReadable;
        /// The effective version of a footprint file without a `version` member:
        /// the unversioned legacy baseline, before every date gate.  (Footprint
        /// files carry their own version from 20201116.)
        inline constexpr std::int64_t unversioned = 0;
    }  // namespace footprintVersions

}  // namespace qicad::board
