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

    /// `files` with `zones` in their metadata file, which is added if there is none, and keeps
    /// whatever else it holds.  As they are when no zone has any.
    [[nodiscard]] std::vector<EmbeddedFileEntry> withZoneMetadata(std::vector<EmbeddedFileEntry> files, const std::vector<ZoneMetadata>& zones);

    /// Takes what is of zones out of the metadata file of `files`, and the file too when it holds
    /// nothing else.  A curve or setting that cannot be one is left out.  A file that cannot be read
    /// stays as it is.
    [[nodiscard]] std::vector<ZoneMetadata> takeZoneMetadata(std::vector<EmbeddedFileEntry>& files);

}  // namespace qicad::detail
