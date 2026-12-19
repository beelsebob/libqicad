/// @file
/// What becomes of a document written for an older release of KiCad.  The
/// conventions of Common.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad {

    /// What a document has that a KiCad release (WriteOptions::release) does not,
    /// each with where it is and why.  Empty if it converts exactly.
    struct Compatibility {
        /// What the release cannot hold, or would take for something else: the
        /// document cannot be written for it.
        std::vector<Error> refused;
        /// What the formats' documentation does not say the release understands:
        /// written for it as it is with Validation::Lenient, and refused without.
        std::vector<Error> unverified;
        /// What is left out without changing the design.
        std::vector<Error> dropped;

        /// Whether it converts with nothing refused, unverified or dropped.
        [[nodiscard]] bool exact() const noexcept { return refused.empty() && unverified.empty() && dropped.empty(); }

        /// Whether the document can be written for the release.
        [[nodiscard]] bool writable(Validation validation) const noexcept {
            return refused.empty() && (unverified.empty() || validation == Validation::Lenient);
        }
    };

    /// What a document's findings mean for a write under `validation`: an
    /// error naming them when they block writing for `release`, none when they
    /// do not.  Serializing does not enforce the findings; this is the check to
    /// compose with it, so a caller may run it first, or not at all.  `force`,
    /// the caller's decision to write whatever the findings are, suppresses the
    /// error.
    std::optional<Error> refusal(const Compatibility& compatibility, KiCadRelease release, Validation validation, bool force = false);

    /// The newest revision of each format `release` reads and writes.
    struct FormatVersions {
        std::int64_t board = 0;                   ///< Boards.
        std::int64_t footprint = 0;               ///< Footprints.
        std::int64_t schematic = 0;               ///< Also that of the symbols it holds.
        std::int64_t symbolLibrary = 0;           ///< Symbol libraries.
        std::int64_t worksheet = 0;               ///< Worksheets.
        std::int64_t customRules = 0;             ///< Custom design rules.
        std::int64_t libraryTable = 0;            ///< Library tables.
        std::int64_t jobset = 0;                  ///< Jobsets.
        std::int64_t databaseLibrary = 0;         ///< Database libraries.
        std::int64_t project = 0;                 ///< Projects.
        std::int64_t netSettings = 0;             ///< The project's `net_settings`.
        std::int64_t designSettings = 0;          ///< The project's `board.design_settings`.
        std::int64_t schematicSettings = 0;       ///< The project's `schematic` group.
        std::int64_t ngspiceSettings = 0;         ///< The project's `schematic.ngspice`.
        std::int64_t erc = 0;                     ///< The project's `erc`.
        std::int64_t tuningProfiles = 0;          ///< The project's `tuning_profiles`.
        std::int64_t componentClassSettings = 0;  ///< The project's `component_class_settings`.
        std::int64_t localState = 0;              ///< A project's local state.
    };

    /// The newest revisions `release` reads and writes.
    [[nodiscard]] const FormatVersions& formatVersions(KiCadRelease release) noexcept;

}  // namespace qicad
