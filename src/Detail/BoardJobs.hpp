/// @file
/// Internal: the jobs of a Board, and what they make.  Another job is added by
/// an enumerator in board::JobKind, a result struct, and a JobTraits here.
#pragma once

#include "Detail/Shapes.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "Detail/BoardText.hpp"
#include "Detail/Continuations.hpp"
#include "Detail/Jobs.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Jobs.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Board/ZoneFills.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"

namespace qicad::detail {

    /// What Board's internal jobs read of it that Board does not make public.
    struct CheckedRules;
    struct FilledZones;

    /// Reaches what a Board keeps to itself, for its jobs.
    struct BoardAccess {
        /// A copy of `board` to read on other threads: see Board's constructor.
        [[nodiscard]] static std::shared_ptr<const Board> copyForJob(const Board& board);
        /// The board's revision, which each edit raises.
        [[nodiscard]] static std::uint64_t revision(const Board& board) noexcept { return board.revision(); }
        /// The revision at which each item last changed, by position.
        [[nodiscard]] static const std::vector<std::uint64_t>& itemChanges(const Board& board) { return board.changesIn(&board::Content::items); }
        /// Whether `board` is a job's copy, drawing text as given.
        [[nodiscard]] static bool isCopyForJob(const Board& board) noexcept { return board._forJob; }
        /// Whether the board's layer table has changed since `revision`.
        [[nodiscard]] static bool layersChangedSince(const Board& board, std::uint64_t revision) { return board.listChangedAt(&board::Content::layers) > revision; }
        /// Whether anything but the comments has changed since `revision`.
        [[nodiscard]] static bool contentChangedSince(const Board& board, std::uint64_t revision);
        /// Whether anything but the items and the comments has changed since `revision`.
        [[nodiscard]] static bool otherThanItemsChangedSince(const Board& board, std::uint64_t revision);
        /// The zones' latest fills, to keep while reading them on another thread.
        [[nodiscard]] static std::shared_ptr<const board::ZoneFills> latestFills(const Board& board);
        /// The ZoneFill job's last result, if it is the latest fill.
        [[nodiscard]] static std::shared_ptr<const FilledZones> lastFill(const Board& board);
        /// What the DesignRules job last made, if anything.
        [[nodiscard]] static std::shared_ptr<const CheckedRules> lastCheck(const Board& board);
        /// The lands of `item`'s pads and vias on the copper layer `layer` that its
        /// padstack gives it, as Board::copperShapes() finds them but with their own holes
        /// left undrilled and none removed for want of a connection.
        [[nodiscard]] static Result<std::vector<board::CopperShape>> wholeLands(const Board& board, const board::Item& item, const std::string& layer,
                                                                                const Environment& environment);
        /// What `item` draws on `layer`, as Board::layerShapes() finds it but
        /// before any mask or paste margins, and without the openings vias and
        /// exposed copper make in a mask.  `undrawn` is as Board::copperShapes()
        /// has it.
        [[nodiscard]] static Result<std::vector<board::CopperShape>> drawnShapes(const Board& board, const board::Item& item, const std::string& layer,
                                                                                 const Environment& environment,
                                                                                 std::vector<board::UndrawnItem>* undrawn = nullptr);
        /// As drawnShapes(), the lines of the text it draws added to `lines`
        /// (see textLines()), on the board.
        [[nodiscard]] static Result<std::vector<board::CopperShape>> shapesWithText(const Board& board, const board::Item& item, const std::string& layer,
                                                                                    const Environment& environment, std::vector<TextLine>& lines);
        /// What `item` draws on any layer of the board, as drawnShapes() finds it,
        /// its zones' fills being `fills`.
        [[nodiscard]] static Result<std::vector<board::CopperShape>> shapesOn(const Board& board, const board::Item& item, const std::string& layer,
                                                                              const Environment& environment, const board::ZoneFills& fills);
    };

    /// What jobs make their results under, kept alive by what they make.
    struct JobInputs {
        Environment environment;
        std::shared_ptr<const Project> project;
        std::shared_ptr<const CustomRules> rules;
        /// What the DesignRules job's rules reproduce of KiCad's defects.
        std::set<drc::KiCadQuirk> kicadQuirks;
    };

    /// What every job reads: a board as it stood, and the inputs at the time.
    struct BoardSnapshot {
        std::shared_ptr<const Board> board;
        std::shared_ptr<const JobInputs> inputs;
    };

    /// The clearances of a snapshot's board, with what they point into.
    struct BoardClearances {
        std::shared_ptr<const BoardSnapshot> snapshot;
        ClearanceResolver resolver;
    };

    struct FillState;

    /// The zones' fills, as the ZoneFill job or anything else last left them.
    struct FilledZones {
        board::ZoneFills fills;
        /// What the job needs to refill only part of the board next time; null
        /// for fills no run of the job made.
        std::shared_ptr<const FillState> state;
        /// The zones and layers the run actually filled, by top-level item, child
        /// and layer: the rest stand from an earlier run.
        std::set<std::tuple<ItemId, std::optional<std::size_t>, std::string>> filled;
    };

    /// The copy of the board that the other jobs read.
    template <>
    struct JobTraits<board::JobKind::Snapshot> {
        using Output = BoardSnapshot;
        static constexpr std::array<board::JobKind, 0> needs{};
        /// Reading the board, it is made on the board's own thread.
        static constexpr bool fromOwner = true;
    };

    /// The board's text as it is drawn.
    template <>
    struct JobTraits<board::JobKind::TextSubstitution> {
        using Output = ShownText;
        static constexpr std::array needs{board::JobKind::Snapshot};
        /// The text, its variables expanded.
        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot);
    };

    /// Where the board's items are.
    template <>
    struct JobTraits<board::JobKind::SpatialIndex> {
        using Output = board::SpatialIndex;
        static constexpr std::array needs{board::JobKind::Snapshot, board::JobKind::TextSubstitution};
        /// The index of the board's items.
        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot, const ShownText& shown);
    };

    /// The clearances between the board's copper items.
    template <>
    struct JobTraits<board::JobKind::Clearances> {
        using Output = BoardClearances;
        static constexpr std::array needs{board::JobKind::Snapshot};
        /// The clearances, worked out from the copy.
        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot);
    };

    /// The board's zones filled.
    template <>
    struct JobTraits<board::JobKind::ZoneFill> {
        using Output = FilledZones;
        static constexpr std::array needs{board::JobKind::Snapshot, board::JobKind::TextSubstitution, board::JobKind::SpatialIndex, board::JobKind::Clearances};
        /// The fill of every zone, in rank order.
        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot, const ShownText& shown, const board::SpatialIndex& index,
                                  const BoardClearances& clearances);
    };

    struct DrcState;

    /// What the checks found, and what they keep for the next to build on.
    struct CheckedRules {
        /// Shared apart from the rest, as it may be held long after what the next check builds on.
        std::shared_ptr<const drc::Report> report;
        /// Null for nothing to build on.
        std::shared_ptr<const DrcState> state;
        /// Whether the check was built on the last rather than made afresh.
        bool partial = false;
    };

    /// The board checked against its design rules.
    template <>
    struct JobTraits<board::JobKind::DesignRules> {
        using Output = CheckedRules;
        static constexpr std::array needs{board::JobKind::Snapshot, board::JobKind::TextSubstitution, board::JobKind::SpatialIndex, board::JobKind::Clearances,
                                          board::JobKind::ZoneFill};
        /// What the checks found.
        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot, const ShownText& shown, const board::SpatialIndex& index,
                                  const BoardClearances& clearances, const FilledZones& filled);
    };

    /// A Board's jobs, their results, and what they are made under.
    class BoardJobs {
    public:
        BoardJobs();

        /// Takes `other`'s results and inputs, but none of its running jobs or continuations.
        void copyFrom(const BoardJobs& other);

        /// Moves finished results into their slots, makes a snapshot if one is
        /// needed, and starts what is asked for and can start.
        void pump(const Board& board);

        /// What results for `board` as it now stands are tagged with.
        [[nodiscard]] JobTag tagOf(const Board& board) const noexcept { return {BoardAccess::revision(board), _generation}; }

        /// See Board::setStandardInputs().
        void setInputs(const Environment& environment, const CustomRules* rules, const std::set<drc::KiCadQuirk>& kicadQuirks = {});

        /// The zones' latest fills; empty when there are none.
        [[nodiscard]] std::shared_ptr<const board::ZoneFills> latestFills() const;

        /// Replaces the latest fills, which are not then authoritative.
        void setFills(board::ZoneFills fills);

        JobEngine<board::JobKind> engine;
        /// The continuations given to Board::startJob() that are yet to be called.
        std::vector<Waiting<Board>> waiting;
        /// The fills last read or saved.
        std::shared_ptr<const board::ZoneFills> savedFills;

    private:
        std::shared_ptr<const JobInputs> _inputs;
        /// Advanced whenever the inputs change.
        std::uint64_t _generation = 0;
    };

}  // namespace qicad::detail
