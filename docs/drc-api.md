# Design rules checking — API proposal (revision 2)

A draft of the public surface for `docs/drc-plan.md` steps 1–3, against
`docs/Design Rule Checking.md`. Nothing here is implemented yet.

## Shape

Three pieces, in one header `KiCad/DesignRules.hpp`, namespace `kicad::drc`:

1. **`drc::RuleSet`** — a plain value saying what to check and to what
   limits: the checks with their severities, the custom rules, and the
   fallback limits (net classes, project `rules.min_*`, built-in values).
   `Board::designRules(environment, customRules)` builds the one the files
   specify; a tool may build or edit its own.
2. **`Board::checkDesignRules(ruleSet, environment?, completion, progress)`**
   — copies the board, the rule set and the environment (if any), checks on
   another thread, reports progress, and calls the completion with a
   `Result<drc::Report>`. Without an environment, checks that need a
   schematic or libraries are skipped.
3. **`Board::checkDesignRules(environment, customRules, completion, progress)`**
   — the convenience: `designRules(environment, customRules)` passed to the
   first, with the same environment.

A violation carries data only; there is no message. `drc::describe()` turns
one into text, so programs and people read the same information.

## Rule sets

```cpp
namespace kicad::drc {

    /// A DRC check, one per `rule_severities` identifier of the
    /// specification's table.  Deprecated spellings (`hole_near_hole`) parse
    /// to their current check; obsolete ones (`zones_intersect`) to none.
    enum class Check {
        UnconnectedItems,
        ShortingItems,
        // ... every identifier of the table, in its order ...
        ViaStitchOverlap,
    };

    [[nodiscard]] std::string_view to_string(Check check) noexcept;
    [[nodiscard]] std::optional<Check> check(std::string_view identifier) noexcept;
    [[nodiscard]] Severity defaultSeverity(Check check) noexcept;
    /// The constraint types `check` enforces; empty for checks with none.
    [[nodiscard]] std::span<const customRules::ConstraintType> constraintTypes(Check check) noexcept;

    /// The limits that apply where no custom rule does: the fallback column
    /// of the specification's resolution table, taken from the project.
    struct Fallbacks {
        std::vector<project::NetClass> netClasses;     ///< With their patterns and assignments.
        project::DesignRules projectLimits;            ///< `rules.min_*` and friends.
        std::optional<double> zoneClearance;           ///< `defaults.zones.min_clearance`.
        friend bool operator==(const Fallbacks&, const Fallbacks&) = default;
    };

    /// What to check and to what limits.  A copy holds everything it needs,
    /// so it can be handed to another thread.
    struct RuleSet {
        /// The checks to run and the severity each reports at.  A check not
        /// listed is not run (Ignore runs it, keeping its violations marked).
        std::map<Check, Severity> checks;
        /// Custom rules, applied in order as the rules file specifies.
        std::optional<CustomRules> customRules;
        Fallbacks fallbacks;
        /// Decoded `drc_exclusions` entries; matching violations are marked.
        std::vector<Exclusion> exclusions;
        friend bool operator==(const RuleSet&, const RuleSet&) = default;
    };

}
```

On `Board`:

```cpp
/// The rule set the files specify: every check at its `rule_severities`
/// severity (else its default), `rules` as given, the fallbacks and
/// exclusions of `environment.project` (none: built-in values only).
/// Exclusions that cannot be decoded are reported in the result's warnings.
[[nodiscard]] Result<drc::RuleSet> designRules(const Environment& environment, const CustomRules* rules = nullptr) const;
```

A custom rule's explicit `(severity …)` overrides its check's severity for the
violations that rule decides, as the specification says. A rule without one
takes the check's severity from `checks`. `generic_warning` and
`generic_error` always keep their own severities.

### Exclusions

```cpp
namespace kicad::drc {

    /// A persisted error identifier (`DRCET_CLEARANCE`, ...).  Several
    /// checks share one (clearance and physical_clearance); the compatibility
    /// ones (zones_intersect, tuning_profile_implicit_rules) are included so
    /// they decode.
    enum class MarkerType {
        UnconnectedItems,  ///< DRCET_UNCONNECTED_ITEMS
        Clearance,         ///< DRCET_CLEARANCE
        // ... every row of the specification's persisted-identifier table ...
    };

    [[nodiscard]] std::string_view to_string(MarkerType type) noexcept;
    [[nodiscard]] std::optional<MarkerType> markerType(std::string_view identifier) noexcept;
    /// The marker type `check` persists as; none for via_stitch_overlap.
    [[nodiscard]] std::optional<MarkerType> markerType(Check check) noexcept;

    /// How far a check's markers can match exclusions KiCad made, per the
    /// specification's compatibility table.
    enum class MarkerCompatibility {
        Stable,          ///< Fixed roles; items and point match.
        StableItems,     ///< Items match; the point may not (collisions, courtyards).
        Unstable,        ///< Neither is reproducible; the deterministic fallback is used.
    };

    /// `check`'s compatibility; Unstable for via_stitch_overlap.
    [[nodiscard]] MarkerCompatibility markerCompatibility(Check check) noexcept;

    /// A violation's marker identity, as the check emits it.  For a check
    /// with no stable roles, the specification's fallback: UUIDs ascending
    /// after any fixed roles, the first four kept; an ambiguous point the
    /// least (x, y) candidate, rounded to the nearest nanometre (halves away
    /// from zero).  Exclusions read from a project keep their markers
    /// verbatim and are only ever compared, never rebuilt.
    struct Marker {
        MarkerType type{};
        std::int64_t xNanometres = 0;     ///< `position.x_nm`: the exact report point.
        std::int64_t yNanometres = 0;     ///< `position.y_nm`
        std::vector<Uuid> items;          ///< At most four, in the specification's marker order.
        std::optional<std::string> layer; ///< Not matched for unconnected_items.
        friend auto operator<=>(const Marker&, const Marker&) = default;
    };

    /// One `drc_exclusions` entry.
    struct Exclusion {
        Marker marker;
        std::optional<std::string> comment;  ///< Not part of matching.
        friend bool operator==(const Exclusion&, const Exclusion&) = default;
    };

    /// Whether `exclusion` matches `marker`: equal markers, the layer aside
    /// for DRCET_UNCONNECTED_ITEMS.
    [[nodiscard]] bool matches(const Exclusion& exclusion, const Marker& marker) noexcept;
    /// An exclusion for `violation`; none when it has no marker.
    [[nodiscard]] std::optional<Exclusion> exclusion(const Violation& violation, std::optional<std::string> comment = {});

    /// Decode and encode `drc_exclusions` entries.  Entries that are not
    /// structured markers (the legacy string forms) decode to none and
    /// should be left in the project as they are.
    [[nodiscard]] std::optional<Exclusion> decodeExclusion(const Json& entry);
    [[nodiscard]] Json encode(const Exclusion& exclusion);

}
```

Adding an exclusion is then: `encode(*exclusion(violation, "reviewed"))`,
appended to the project's `drc_exclusions`, and the project written as usual.
The marker is built by the check that found the violation, never
reconstructed afterwards from its items, as the specification requires.

## Running

```cpp
namespace kicad::drc {

    /// How far a check has got.  `checked` and `total` count rule/item
    /// combinations: one check applied to one item, or to one candidate
    /// pair.  `total` is known once candidate pairs have been found and
    /// does not change after; until then it is 0.
    struct Progress {
        std::size_t checked = 0;
        std::size_t total = 0;
        /// The violations and skipped checks found so far.  Valid only
        /// during the call; copy what is needed.
        const Report& report;
    };

    /// Called on the checking thread, now and then, while checking.
    using ProgressCallback = std::function<void(const Progress&)>;
    /// Called once, on the checking thread, with the report or an error.
    using Completion = std::function<void(Result<Report>)>;

}

// Checking copies the board, `rules` and `environment` (with a copy of its
// project), then checks on another thread, so the board may be read,
// edited or destroyed meanwhile; the environment's resolvers and caches
// are used from that thread.  Zones are measured by the board's latest fills
// (Board::zoneFills()), whatever made them, as KiCad's DRC is: to check new
// fills, refill first, or ask for the DesignRules job.  Checks that need what
// is not given (a schematic or libraries, found through the environment; a
// stackup model; generated data) are listed in Report::skipped, never
// guessed.
void checkDesignRules(drc::RuleSet rules, std::optional<Environment> environment, drc::Completion completion,
                      drc::ProgressCallback progress = {}) const;
void checkDesignRules(const Environment& environment, const CustomRules* rules, drc::Completion completion,
                      drc::ProgressCallback progress = {}) const;

/// Whether `report` was made from this board as it now is: false once the
/// board has changed since the check began, detected as refillZones
/// detects it.  Item references in a stale report may name other items.
[[nodiscard]] bool isCurrent(const drc::Report& report) const;
```

Like `refillZones`, there is no cancel: the caller drops a result it no longer
wants. The difference is that a refill's results are applied and so refused
there, while a report is only read, so the check is `isCurrent()` rather than
a refused apply.

These are the flexible requests. The authoritative list of violations is the
`DesignRules` job's (`docs/drc-plan.md`):

```cpp
board.setStandardInputs(environment, rules);
board.ensureJob(board::JobKind::DesignRules);   // needs ZoneFill, so fills first
board.waitForJobs();                            // or commitJobs() from a ready handler
std::shared_ptr<const drc::Report> report = board.designRuleReport();  // current, or null
```

## Reports

```cpp
namespace kicad::drc {

    /// The part of an item a violation concerns, where that is finer than
    /// the item.
    struct WholeItem { friend auto operator<=>(const WholeItem&, const WholeItem&) = default; };
    /// One part of a zone's fill, as the report measured it (see
    /// Report::measured): an index into its `filled_polygon`s (an island, a
    /// sliver, a starved thermal's land).
    struct FillPart { std::size_t filledPolygon = 0; friend auto operator<=>(const FillPart&, const FillPart&) = default; };
    /// One end of a track or arc (a dangling end).
    struct TrackEnd { bool end = false; friend auto operator<=>(const TrackEnd&, const TrackEnd&) = default; };
    /// One primitive of a custom pad, an index into its `primitives`.
    struct PadPrimitive { std::size_t primitive = 0; friend auto operator<=>(const PadPrimitive&, const PadPrimitive&) = default; };
    /// A pad's or via's hole, rather than its copper.
    struct Hole { friend auto operator<=>(const Hole&, const Hole&) = default; };
    /// One vertex or segment of an outline (Edge.Cuts, courtyard, zone).
    struct OutlineSegment { std::size_t index = 0; friend auto operator<=>(const OutlineSegment&, const OutlineSegment&) = default; };

    using ItemPart = std::variant<WholeItem, FillPart, TrackEnd, PadPrimitive, Hole, OutlineSegment>;

    struct ViolationItem {
        board::ItemReference reference;  ///< On the board the report was made from.
        Uuid uuid;                       ///< Identity across edits; what exclusions match.
        ItemPart part;
        friend auto operator<=>(const ViolationItem&, const ViolationItem&) = default;
    };

    /// Where a violation is.  A pair violation usually has one per item (the
    /// nearest points of two holes, each on its hole); an item-less one
    /// (a gap in an outline) has one with no item.
    struct Location {
        /// Index into the violation's `items` this location is on, if any.
        std::optional<std::size_t> item;
        Point2d point;
        std::optional<std::string> layer;
        /// The offending area, for highlighting: the overlap, the gap
        /// narrower than required, the uncovered courtyard.
        std::optional<geo::BRep2d> region;
        friend bool operator==(const Location&, const Location&) = default;
    };

    /// What set a requirement.  Generalises board::ClearanceSource.
    struct RequirementSource {
        enum class Kind { Rule, NetClass, Pad, Footprint, Zone, Project, BuiltIn, NetTie };
        Kind kind = Kind::BuiltIn;
        std::string name;  ///< The rule's or net class's name; empty otherwise.
        friend auto operator<=>(const RequirementSource&, const RequirementSource&) = default;
    };

    /// The specification's result-value units.
    enum class Unit { Millimetres, Picoseconds, Degrees, Count, Ratio };

    /// A measured value and the bound it broke.  Checks with no scalar
    /// measurement have none, rather than a made-up zero.
    struct Measurement {
        double measured = 0.0;
        double required = 0.0;   ///< The bound that failed, not the optimum.
        bool maximum = false;    ///< Whether `required` is a max rather than a min.
        Unit unit = Unit::Millimetres;
        RequirementSource source;
        friend auto operator<=>(const Measurement&, const Measurement&) = default;
    };

    /// Facts a few checks need beyond items, locations and a measurement.
    struct NoDetail {};
    struct DisallowedKind { customRules::DisallowKind kind{}; };          ///< items_not_allowed
    struct FailedAssertion { std::string expression; };                   ///< assertion_failure
    struct UnresolvedVariable { std::string name; };                      ///< unresolved_variable
    struct NetMismatch { std::string expected, actual; };                 ///< shorting_items, net_conflict
    using Detail = std::variant<NoDetail, DisallowedKind, FailedAssertion, UnresolvedVariable, NetMismatch>;

    struct Violation {
        Check check{};
        Severity severity = Severity::Error;
        /// Every item implicated, in the order most useful to read (route
        /// order for a length violation, source then target for unconnected
        /// items).  Not the exclusion identity: that is `marker`, whose items
        /// may be fewer and differently ordered.
        std::vector<ViolationItem> items;
        /// At least one.
        std::vector<Location> locations;
        /// Its persisted identity; none for via_stitch_overlap, which cannot
        /// be excluded.
        std::optional<Marker> marker;
        /// The `drc_exclusions` entry that matched it, comment and all.
        std::optional<Exclusion> exclusion;
        std::optional<Measurement> measurement;
        Detail detail;
        friend bool operator==(const Violation&, const Violation&) = default;
    };

    /// Orders violations by identity: check, marker, items, then locations'
    /// points and layers.  Regions and measurements do not take part, so two
    /// reports of one root cause are one entry.
    struct ViolationOrder {
        bool operator()(const Violation& a, const Violation& b) const noexcept;
    };

    enum class Unavailability { NeedsSchematic, NeedsLibraries, NeedsStackup, NeedsGeneratedData, NotImplemented };

    struct SkippedCheck {
        Check check{};
        Unavailability reason{};
        friend auto operator<=>(const SkippedCheck&, const SkippedCheck&) = default;
    };

    /// Which fills a report measured.  The specification requires a run
    /// that refills first to be labelled as different from one measuring
    /// the fills stored in the board, which is what KiCad's own check does.
    enum class MeasuredFills {
        Latest,         ///< A request: the board's latest fills, stale or not.
        Authoritative,  ///< The DesignRules job: the ZoneFill job's, made for this board.
    };

    struct Report {
        MeasuredFills measured = MeasuredFills::Latest;
        std::flat_set<Violation, ViolationOrder> violations;
        std::flat_set<SkippedCheck> skipped;
        /// Rules that could not be taken into account, and the like.
        std::vector<Error> warnings;
        std::shared_ptr<kicad::detail::DrcJob> job;  ///< For Board::isCurrent().
    };

    /// English text for a violation, naming items as `board` names them
    /// (references, net names, layers).  For people; not stable.
    [[nodiscard]] std::string describe(const Violation& violation, const Board& board);

}
```

Your example comes out as one `unconnected_items` violation with two items,
each a `FillPart` of a GND zone, and two locations: In1.Cu at (59, 100) on
item 0, and In3.Cu at (65, 165) on item 1.

## Constraint resolution (plan step 2)

Unchanged in intent: a public `ConstraintResolver`, built from a board and a
`RuleSet`, resolving the min/opt/max and `RequirementSource` of any
constraint for an item or pair on a layer, with `ClearanceResolver` rebuilt on
it. Its constructor now takes a `RuleSet` rather than an environment and rules
file, so a tool's own rules resolve the same way.

## Choices worth your eye

1. **`std::flat_set`, with an identity order.** `BRep2d` has `==` but no
   ordering, and two reports of one cause should merge anyway, so the set
   orders by identity (`ViolationOrder`) rather than by a defaulted `<=>`.
   Two violations differing only in region keep the first found. While
   checking, new violations collect in a vector and are sorted and merged
   into the report's set in bulk before each progress call, so a flat set's
   costly one-at-a-time insertion is never used.
2. **`ItemPart` as a variant**, with only the parts the spec's checks point
   at. More can be added without changing anything else.
3. **`Detail` as a variant** for the few checks with facts that don't fit
   items, locations and a measurement. Every other check uses `NoDetail`.
4. **`RuleSet::checks` both selects checks and sets their severities.** A
   check at Ignore still runs, so tools can list ignored problems. Leaving it
   out of the map skips it.
5. **`Fallbacks` copies project data** instead of pointing at the `Project`,
   so the rule set is self-contained across threads, the same way
   `refillZones` copies its project.
6. **Progress hands over a reference, not a copy.** Copying a growing
   report on every callback would cost more than the checking does. The
   callback runs on the checking thread and copies what it wants to keep.
7. **`std::optional<Environment>` by value.** The check copies the
   environment for its thread anyway, so taking it by value lets a caller
   move one in and saves a copy. The rule set is taken by value for the same
   reason.
8. **The marker belongs to the violation**, not built from it on demand.
   Several checks share one `DRCET_…` type, and the item order is per check
   (UUID order for collisions, fixed roles such as pad then footprint, or
   the fallback), so only the check that found a violation knows its marker.
9. **`markerCompatibility()` is per check, not per violation.** The spec's
   status depends only on the check family, so a field on every violation
   would repeat a constant. The CLI can add it to JSON output when
   exclusions are exported.

## Settled limits

KiCad's own exclusions match ours for the Stable and StableItems checks
(StableItems only when the point also agrees). For the Unstable checks (unconnected
items, shorts, connection width, route-length and net-chain checks, uncoupled
diff-pair length, duplicate footprints, malformed outline pairs, track angle,
creepage) they cannot match, as the specification itself says. Ours are
deterministic, so exclusions this library makes always match its own results.
