/// @file
/// Default item properties of the project file's board design settings
/// (`board.design_settings.defaults`).  The conventions of Project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `board.design_settings.defaults.pads`
    struct PadDefaults {
        std::optional<double> width;   ///< mm
        std::optional<double> height;  ///< mm
        std::optional<double> drill;   ///< mm
        Json extra = Json::object();   ///< Members this library does not type, kept as read.

        friend bool operator==(const PadDefaults&, const PadDefaults&) = default;
    };

    /// `board.design_settings.defaults.zones`
    struct ZoneDefaults {
        std::optional<double> minClearance;               ///< mm
        std::optional<double> minThickness;               ///< mm
        std::optional<std::int64_t> fillMode;             ///< Enumeration value.
        std::optional<double> hatchThickness;             ///< mm
        std::optional<double> hatchGap;                   ///< mm
        std::optional<Angled> hatchOrientation;           ///< Held in degrees when read
        std::optional<std::int64_t> hatchSmoothingLevel;  ///< Enumeration value.
        std::optional<double> hatchSmoothingValue;        ///< Dimensionless
        std::optional<std::int64_t> borderDisplayStyle;   ///< Enumeration value.
        std::optional<double> borderHatchPitch;           ///< mm
        std::optional<std::int64_t> padConnection;        ///< Enumeration value.
        std::optional<double> thermalReliefGap;           ///< mm
        std::optional<double> thermalReliefSpokeWidth;    ///< mm
        std::optional<std::int64_t> cornerSmoothing;      ///< Enumeration value.
        std::optional<double> cornerRadius;               ///< mm
        std::optional<std::int64_t> removeIslands;        ///< Enumeration value.
        std::optional<double> minIslandArea;              ///< Square mm
        Json extra = Json::object();                      ///< Members this library does not type, kept as read.

        friend bool operator==(const ZoneDefaults&, const ZoneDefaults&) = default;
    };

    /// `board.design_settings.defaults.dimensions`
    struct DimensionDefaults {
        std::optional<std::int64_t> unitsFormat;      ///< Enumeration value.
        std::optional<std::int64_t> textPosition;     ///< Enumeration value.
        std::optional<bool> suppressZeroes;           ///< `suppress_zeroes`: whether zeroes that end a value are left out.
        std::optional<bool> keepTextAligned;          ///< `keep_text_aligned`: whether text is turned to lie along the dimension.
        std::optional<std::int64_t> arrowLength;      ///< Internal PCB units (nm)
        std::optional<std::int64_t> extensionOffset;  ///< Internal PCB units (nm)
        Json extra = Json::object();                  ///< Members this library does not type, kept as read.

        friend bool operator==(const DimensionDefaults&, const DimensionDefaults&) = default;
    };

    /// Text defaults for one layer class, stored flat in `defaults` as
    /// `<layer>_text_size_h`, `<layer>_text_size_v`, `<layer>_text_thickness`,
    /// `<layer>_text_italic` and `<layer>_text_upright`.
    struct TextDefaults {
        std::optional<double> horizontalSize;  ///< mm
        std::optional<double> verticalSize;    ///< mm
        std::optional<double> thickness;       ///< mm
        std::optional<bool> italic;            ///< Whether the text is italic.
        std::optional<bool> upright;           ///< Whether the text is turned to be read upright.

        friend bool operator==(const TextDefaults&, const TextDefaults&) = default;
    };

    /// `board.design_settings.defaults`
    struct BoardDefaults {
        std::optional<double> boardOutlineLineWidth;  ///< mm
        std::optional<double> copperLineWidth;        ///< mm
        std::optional<double> courtyardLineWidth;     ///< mm
        std::optional<double> fabricationLineWidth;   ///< mm
        std::optional<double> otherLineWidth;         ///< mm
        std::optional<double> silkscreenLineWidth;    ///< mm
        TextDefaults copperText;                      ///< JSON: copper_text_*
        TextDefaults fabricationText;                 ///< JSON: fab_text_*
        TextDefaults otherText;                       ///< JSON: other_text_*
        TextDefaults silkscreenText;                  ///< JSON: silk_text_*
        /// `apply_defaults_to_fp_fields`: whether a new footprint's fields take these defaults.
        std::optional<bool> applyDefaultsToFootprintFields;
        /// `apply_defaults_to_fp_text`: whether a new footprint's text takes these defaults.
        std::optional<bool> applyDefaultsToFootprintText;
        /// `apply_defaults_to_fp_shapes`: whether a new footprint's shapes take these defaults.
        std::optional<bool> applyDefaultsToFootprintShapes;
        /// `apply_defaults_to_fp_dimensions`: whether a new footprint's dimensions take these defaults.
        std::optional<bool> applyDefaultsToFootprintDimensions;
        /// `apply_defaults_to_fp_barcodes`: whether a new footprint's barcodes take these defaults.
        std::optional<bool> applyDefaultsToFootprintBarcodes;
        std::optional<PadDefaults> pads;                 ///< `pads`: what a new pad is.
        std::optional<ZoneDefaults> zones;               ///< `zones`: what a new zone is.
        std::optional<DimensionDefaults> dimensions;     ///< `dimensions`: what a new dimension is.
        std::optional<std::int64_t> dimensionUnits;      ///< Enumeration value.
        std::optional<std::int64_t> dimensionPrecision;  ///< Enumeration value.
        Json extra = Json::object();                     ///< Members this library does not type, kept as read.

        friend bool operator==(const BoardDefaults&, const BoardDefaults&) = default;
    };

}  // namespace qicad::project
