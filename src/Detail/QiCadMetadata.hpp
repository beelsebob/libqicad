/// @file
/// Internal: `qicad_metadata.json`, the file embedded in a board that holds what the board
/// format has no place for.  KiCad keeps the files embedded in a board when it saves it, though
/// not the board's properties.  Its form is in `docs/PCB File Format.md`.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/ZoneCurves.hpp"
#include "QiCad/EmbeddedFiles.hpp"

namespace qicad::detail {

    /// The name of the file.
    inline constexpr std::string_view metadataFileName = "qicad_metadata.json";

    /// What the file holds of one zone.
    struct ZoneMetadata {
        std::string uuid;                               ///< The zone's.
        ZoneCurves curves;                              ///< Its outlines' curves.
        std::optional<std::int64_t> thermalSpokeCount;  ///< ZoneFill::thermalSpokeCount.
        std::vector<double> furtherHatchGaps;           ///< ZoneFill::furtherHatchGaps.

        /// Whether it holds nothing.
        [[nodiscard]] bool empty() const { return curves.curves.empty() && !thermalSpokeCount && furtherHatchGaps.empty(); }
    };

    /// What the file holds of one polygon graphic.
    struct PolygonMetadata {
        std::string uuid;   ///< The polygon's.
        ZoneCurves curves;  ///< Its outline's curves.
    };

    /// What the file holds of a board.
    struct BoardFileMetadata {
        std::vector<ZoneMetadata> zones;        ///< Of its zones.
        std::vector<PolygonMetadata> polygons;  ///< Of its own polygons.
    };

    /// `files` with `metadata` in their metadata file, which is added if there is none, and keeps
    /// whatever else it holds.  As they are when there is none.
    [[nodiscard]] std::vector<EmbeddedFileEntry> withMetadata(std::vector<EmbeddedFileEntry> files, const BoardFileMetadata& metadata);

    /// Takes what is of zones and polygons out of the metadata file of `files`, and the file too when it holds
    /// nothing else.  A curve or setting that cannot be one is left out.  A file that cannot be read
    /// stays as it is.
    [[nodiscard]] BoardFileMetadata takeMetadata(std::vector<EmbeddedFileEntry>& files);

}  // namespace qicad::detail
