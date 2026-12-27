/// @file
/// Internal: `qicad_metadata.json`, the file embedded in a board that holds what the board
/// format has no place for.  KiCad keeps the files embedded in a board when it saves it, though
/// not the board's properties.  Its form is in `docs/PCB File Format.md`.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/ZoneCurves.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ViaArray.hpp"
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

    /// What the file holds of one array of vias.
    struct ViaArrayMetadata {
        std::string uuid;                                    ///< Its group's.
        std::optional<board::ViaArray> array;                ///< What lays its vias out; none if what is held cannot be that.
        std::vector<std::pair<std::string, Point2d>> vias;  ///< The UUID of each, and where it was.
    };

    /// What the file holds of a board.
    struct BoardFileMetadata {
        std::vector<ZoneMetadata> zones;        ///< Of its zones.
        std::vector<PolygonMetadata> polygons;  ///< Of its own polygons.
        std::vector<ViaArrayMetadata> viaArrays;  ///< Of its arrays of vias.
        /// The UUIDs of the tracks of each trace of more than one, in order.
        std::vector<std::vector<std::string>> traces;
        /// How groups of traces are matched, by the UUID of each.
        std::map<std::string, board::LengthMatching> groups;
        /// How long traces are to be, by the UUID of a track of each.
        std::map<std::string, board::LengthMatching> lengths;
        /// Only read, from files written before buses were groups: of each bus, the UUID of a track of each of its traces.
        std::vector<std::vector<std::string>> buses;
        /// The meanders of those that have their own, by the first UUID of each.
        std::map<std::string, board::BusMeanders> busMeanders;
    };

    /// `files` with `metadata` in their metadata file, which is added if there is none, and keeps
    /// whatever else it holds.  As they are when there is none.
    [[nodiscard]] std::vector<EmbeddedFileEntry> withMetadata(std::vector<EmbeddedFileEntry> files, const BoardFileMetadata& metadata);

    /// Takes what is of zones, polygons, arrays of vias, traces and groups out of the metadata file of `files`, and the file too when it holds
    /// nothing else.  A curve or setting that cannot be one is left out.  A file that cannot be read
    /// stays as it is.
    [[nodiscard]] BoardFileMetadata takeMetadata(std::vector<EmbeddedFileEntry>& files);

}  // namespace qicad::detail
