/// @file
/// The jobs that derive results from a board in the background (see Board's
/// `jobs` section).  Unrelated to qicad::Jobset, KiCad's own job files.
#pragma once

#include <cstddef>
#include <memory>
#include <type_traits>

#include "QiCad/Common.hpp"
#include "QiCad/JobToken.hpp"

namespace qicad {

    class ClearanceResolver;

    namespace drc {
        struct Report;
    }  // namespace drc

}  // namespace qicad

namespace qicad::board {

    class SpatialIndex;
    class ZoneFills;

    /// A job a board can run, in an order in which each needs only those
    /// before it.
    enum class JobKind : std::size_t {
        Snapshot,          ///< A copy of the board and its standard inputs.
        TextSubstitution,  ///< Its text as it is drawn, its variables expanded.
        SpatialIndex,      ///< Board::spatialIndex(): where the board's items are.
        Clearances,        ///< The clearances between its copper items.
        ZoneFill,          ///< Board::zoneFills(): every zone filled, in rank order.
        DesignRules,       ///< Board::designRuleReport(): the board checked, its fills as ZoneFill made them.
        count,             ///< How many kinds there are.
    };

    /// What a job of kind `Kind` makes, as its `Type`: void for one whose result
    /// only other jobs use.
    template <JobKind Kind>
    struct JobResult;

    /// Used by other jobs alone.
    template <>
    struct JobResult<JobKind::Snapshot> {
        using Type = void;  ///< Nothing to give.
    };

    /// Used by other jobs alone.
    template <>
    struct JobResult<JobKind::TextSubstitution> {
        using Type = void;  ///< Nothing to give.
    };

    /// Where the board's items are.
    template <>
    struct JobResult<JobKind::SpatialIndex> {
        using Type = SpatialIndex;  ///< As Board::spatialIndex().
    };

    /// The clearances between the board's copper items.
    template <>
    struct JobResult<JobKind::Clearances> {
        using Type = ClearanceResolver;  ///< Kept with the copy of the board it resolves them for.
    };

    /// The zones' fills.
    template <>
    struct JobResult<JobKind::ZoneFill> {
        using Type = ZoneFills;  ///< As Board::zoneFills().
    };

    /// What breaks the design rules.
    template <>
    struct JobResult<JobKind::DesignRules> {
        using Type = drc::Report;  ///< As Board::designRuleReport().
    };

    /// What a job of kind `Kind` makes (JobResult).
    template <JobKind Kind>
    using JobResult_t = typename JobResult<Kind>::Type;

    /// What a finished job of kind `Kind` gives: its result, never a null
    /// pointer, or why it failed.  The result stays as it is, however the
    /// board changes, for as long as it is held.
    template <JobKind Kind>
    using JobOutcome = Result<std::conditional_t<std::is_void_v<JobResult_t<Kind>>, void, std::shared_ptr<const JobResult_t<Kind>>>>;

    /// A job of kind `Kind` that a board was asked for.
    template <JobKind Kind>
    using JobToken = qicad::JobToken<Kind>;

}  // namespace qicad::board
