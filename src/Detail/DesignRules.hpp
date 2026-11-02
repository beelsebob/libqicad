// Internal: the core of design rule checking, which a request and the DesignRules
// job share.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/BoardText.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/SpatialIndex.hpp"
#include "KiCad/Board/ZoneFills.hpp"
#include "KiCad/Clearances.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Nets.hpp"

namespace kicad {

    class Project;

    namespace detail {

        /// What a report was made from, for Board::isCurrent().
        struct DrcJob {
            std::uint64_t revision = 0;
            /// The fills it measured.  Copies share each zone's fill, so this holds
            /// only a map of them.
            board::ZoneFills fills;
        };

        /// What checking a board reads, all of it safe to read from other threads.
        struct DrcInputs {
            /// A job's copy of the board.
            const Board& board;
            /// Showing text as stored, with no board.
            const Environment& environment;
            const drc::RuleSet& rules;
            const ClearanceResolver& clearances;
            const ShownText& shown;
            const board::SpatialIndex& index;
            const board::ZoneFills& fills;
            drc::MeasuredFills measured = drc::MeasuredFills::Latest;
            /// Null for no way to stop; set once the result is no longer wanted.
            const std::atomic<bool>* stop = nullptr;
            /// Null for no one to tell.
            const drc::ProgressCallback* progress = nullptr;
        };

        /// The checks of `inputs.rules` applied to `inputs.board`; on being told to
        /// stop, an error, which is of no interest.
        [[nodiscard]] Result<drc::Report> checkBoard(const DrcInputs& inputs);

        /// The limits `project` gives, its absence giving none.
        [[nodiscard]] drc::Fallbacks fallbacksOf(const Project* project);

        /// Whether a UUID's text stands for no item.
        [[nodiscard]] inline bool nilUuid(std::string_view text) noexcept {
            return text.empty() || text == "00000000-0000-0000-0000-000000000000";
        }

        /// The pad numbers of each of `footprint`'s net-tie groups.
        [[nodiscard]] std::vector<std::vector<std::string>> netTieGroups(const board::FootprintInstanceItem& footprint);

        /// The net class `net` is in under `settings`: see Project::netclass().
        [[nodiscard]] NetClass netClassOf(const project::NetSettings& settings, const NetName& net);

    }  // namespace detail

}  // namespace kicad
