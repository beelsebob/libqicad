/// @file
/// Format versions of schematic files (`*.kicad_sch`).
#pragma once

#include <cstdint>

namespace qicad::schematic {

    /// Format versions that change how a schematic is read.
    namespace versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261130;
        /// The first S-expression schematic format.
        inline constexpr std::int64_t oldest = 20200310;
        inline constexpr std::int64_t paperSpelling = 20200506;           ///< `page` -> `paper`
        inline constexpr std::int64_t pinNoConnect = 20210123;            ///< `unconnected` -> `no_connect`
        inline constexpr std::int64_t itemUuids = 20210125;               ///< Item and pin UUIDs introduced
        inline constexpr std::int64_t untrustedPinUuids = 20210126;       ///< Placed-pin UUIDs reallocated
        inline constexpr std::int64_t rootUuid = 20210406;                ///< Root UUID introduced
        inline constexpr std::int64_t overbarText = 20210606;             ///< `~TEXT~` overbars in text before this
        inline constexpr std::int64_t overbarBusAlias = 20210621;         ///< ...and in bus aliases before this
        inline constexpr std::int64_t junctionUuid = 20211123;            ///< Junction UUIDs introduced
        inline constexpr std::int64_t textBoxAtSize = 20220328;           ///< Text box start/end -> at/size
        inline constexpr std::int64_t defaultInstance = 20220404;         ///< Placed-symbol `default_instance`
        inline constexpr std::int64_t fieldIdLegacy = 20220929;           ///< Property `id` became inert
        inline constexpr std::int64_t imageFixedPpi = 20230121;           ///< Image scale assumed 300 PPI up to this
        inline constexpr std::int64_t perSymbolInstances = 20221002;      ///< Symbol instances under each symbol
        inline constexpr std::int64_t perSheetInstances = 20221110;       ///< Sheet instances under each sheet
        inline constexpr std::int64_t instanceValueFootprint = 20221126;  ///< Instance value/footprint removed
        inline constexpr std::int64_t descriptionField = 20230620;        ///< `ki_description` -> `Description`
        inline constexpr std::int64_t simulationFlag = 20230808;          ///< `Sim.Enable` 0 -> `exclude_from_sim`
        inline constexpr std::int64_t barDelimitsAtoms = 20240620;        ///< `|` delimits atoms
        inline constexpr std::int64_t normalizedHide = 20241004;          ///< Bare `hide` before this
        inline constexpr std::int64_t literalTilde = 20250318;            ///< `~` meant "empty" before this
        inline constexpr std::int64_t tableCellUuids = 20250425;          ///< Table-cell UUIDs introduced
        inline constexpr std::int64_t bodyStyle = 20250827;               ///< `convert` -> `body_style`
        inline constexpr std::int64_t variantBomSemantics = 20260306;     ///< Variant `in_bom` inverted before this
        inline constexpr std::int64_t imageScale = 20260623;              ///< Image-scale correction
        inline constexpr std::int64_t closedFill = 20260803;              ///< Normalized polygon closing edge
        inline constexpr std::int64_t fontBaseThickness = 20260826;       ///< Bold stroke-font thickness is the base width
        inline constexpr std::int64_t requiredMembers = 20261015;         ///< A placed symbol's unit, style and flags required from this
        inline constexpr std::int64_t imageRotation = 20261025;           ///< Image `rotate` and `opacity`
        inline constexpr std::int64_t pinMetadata = 20261106;             ///< `custom_property` on placed pins and sheet pins
        inline constexpr std::int64_t ruleAreaVariants = 20261113;        ///< Rule area `instances`
        inline constexpr std::int64_t pinStackDisplay = 20261123;         ///< Library pin `number_display` and `stack_icon_on_name`
        inline constexpr std::int64_t ellipseArcEndings = 20261130;       ///< Line endings on elliptical arcs
    }  // namespace versions

}  // namespace qicad::schematic
