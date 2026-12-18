# Design rules checking — API (revision 6)

The public surface for `docs/drc-plan.md` steps 1–8, against
`docs/Design Rule Checking.md`. It is implemented, in `KiCad/DesignRules.hpp` and
`KiCad/Board.hpp`, but for the public `ConstraintResolver` (plan step 2). Of the
checks, `clearance`, `shorting_items`, `tracks_crossing`, `hole_clearance`,
`physical_hole_clearance`, `hole_to_hole`, `holes_co_located`, `drill_out_of_range`,
`microvia_drill_out_of_range`, `hole_aspect_ratio`, `annular_width`, `via_diameter`,
`microvia_stack_depth`, `microvia_stack_not_filled`, `malformed_microvia_stack_span`,
`microvia_crosses_core`, `through_hole_pad_without_hole`, `padstack`, `padstack_invalid`,
`copper_edge_clearance`, `copper_outside_board`, `invalid_outline`, `text_on_edge_cuts`,
`physical_clearance`, `track_width`, `track_segment_length`, `track_angle`, `text_height`,
`text_thickness`, `items_not_allowed`, `assertion_failure`, `via_dangling`, `connection_width`,
`unconnected_items`, `track_dangling`, `isolated_copper` and `starved_thermal` run; the others are listed
in `Report::skipped` as `NotImplemented`.

## Changes from revision 5, adding connectivity

- **A dangling track** is one violation of the track, at its first free end (its start, else its end),
  its `ViolationItem::part` a `TrackEnd`, which **`itemName()`** says as `start of track` or
  `end of track`, and a JSON item as `"track_end": "start" | "end"`.
- **`unconnected_items`** has two whole items, the source then the target, and a location at each one's
  anchor (a pad's land centre, a via's position, a track's end, a graphic's anchor or a fill's first
  vertex), on no layer. The
  links are the specification's clean-room fallback, which `markerCompatibility()` already calls
  `Unstable`: the source is the end of lower key, `(UUID, x, y, ordinal)`. Its marker is at the source's
  anchor and persists no layer; `matches()` still sets the layer aside for it. **`starved_thermal`** is the zone then the pad, at the pad, measuring a `Count`, its marker on
  the layer. **`isolated_copper`** names the zone alone, at the first point of the island's outline in
  the fill measured, its location on the island's layer.
- **`describe()`** calls them `Missing connection`, `Dangling track`, `Isolated copper` and
  `Starved thermal relief`.
- **`ClearanceResolver::ruleBounds()`** answers for `min_resolved_spokes`, its count as the `min`.

## Changes from revision 4, adding checks of one item at a time

- **`Detail` is used**: `DisallowedKind` says which kind a rule or keepout does not allow, and
  `FailedAssertion` holds the expression. **`ViolationOrder`** takes in the expression, so that two
  rules' assertions failing on one item stay apart, and **`describe()`** and the tool say both.
- **`measurementText()` gives `°`** for an angle.
- **`groupViolations()`** gives no nets for text sizes, and none for a `disallow` or assertion on an item
  with no net. It leaves a keepout out of a group's nets, as it does the board's edge.
- **`ClearanceResolver`** gains `hasRule()`, `disallowing()`, `ruleSelecting()`, `brokenAssertions()`,
  `assertionsUntestable()` and `ruleMinimums()`. Its `ruleBounds()` takes a footprint as an item alone.
- **`Report::skipped`** says `NeedsGeneratedData` for `assertion_failure` if no assertion can be tested.
- **A `connection_width` violation** has every item found around the neck, and two locations, the span across
  it, as no one point is. **A text thickness violation** for an outline face has no measurement.
- **A keepout's `items_not_allowed`** has the item and the keepout in `items`, for a person to read, and the item
  alone in its marker. So **`markerCompatibility()`** says `StableItems` of the check, as the point is not.

## Changes from revision 3, adding holes

- **`layersOf()`** gives a violation's layers, each once, and `describe()` and the tool
  name them all. For `via_diameter` and `annular_width` that is the padstack's record:
  a layer, or `Inner`, or nothing for its one record for all layers. It gives canonical
  names, and **`layerName()`** what to show for each: the board's display name, `F.Silkscreen`
  for `F.SilkS`, if it has one. `describe()` and the tool show those; a JSON location keeps
  the canonical name.
- **`ViolationItem::part` is `Hole`** where a violation concerns a hole rather than
  the copper round it. `itemName()` says `via hole` or `hole of pad 1 of U7`, and a JSON
  item has `"hole": true`.
- **`ViolationItem::text`** is what text, a text box, a field or a table's cell showed as it
  was checked, its variables expanded, and so a report needs no environment to say it.
  `itemName()` quotes it, up to the end of its first line and twenty characters, with `...`
  if that leaves some out: `text "I^{2}C SDA"`, `field Value "10k" of U7`,
  `cell 1 "Rev" of table`. A JSON item has it in full as `"text"`.
- **`measurementText()` gives no unit** for a ratio or a count: `5.33`, not `5.33mm`.
- **`ClearanceResolver`** gains `ruleBounds()`, for one item or a pair, on a layer or
  with none, `largestRuleValue(type)` and `netTied()`, and knows a drilled pad with no
  copper, and if a rule asks, what is on a non-copper physical layer. A stepping stone
  to the `ConstraintResolver` below, which is still to come.
- **`Report::warnings`** counts holes whose depth `hole_aspect_ratio` could not be told,
  and holes whose post-machining was applied at its own face alone, as a stored stackup
  leaves out a thickness. **`Report::skipped`** says
  `NeedsStackup` if no hole's depth could be told.
- **`Detail` also has `PadProblem`**, saying which `PadCondition` a `padstack` or
  `padstack_invalid` violation is, given as text by **`to_string(PadCondition)`** and as
  `condition` in JSON. **`ViolationOrder`** takes it in, so that one pad's conditions
  stay apart though their marker is the same.
- **`board::ViaItem`** has `frontPostMachining` and `backPostMachining`, as a pad does,
  and `Board::holeShape()` is still the primary drill alone: what opens a hole up is for
  checking and filling, which measure it on a layer.

## Changes from revision 2, found using it

- **`Fallbacks::netClasses` became `netSettings`.** A list of net classes has no
  patterns or assignments, so could not say which nets are in them.
- **`designRules()` returns a plain `RuleSet`.** It cannot fail, so a `Result` only
  made callers check for nothing. What cannot be used, such as an exclusion that
  does not decode, is in `RuleSet::warnings`, which each report repeats.
- **`allChecks()`** lists the checks, for a tool building its own `RuleSet`.
- **`Check` also has** `PhysicalClearance` and `PhysicalHoleClearance`, which are
  reported apart but have no `rule_severities` key: `designRules()` gives them the
  severities of `clearance` and `hole_clearance`.
- **`RuleSet::clearanceEpsilon`** exposes how far inside its stated distance a
  positive clearance is tested, as the specification asks of a checker. It is 0.0005 mm
  by default, as KiCad's own is, and no file holds it.
- **`decodeExclusion()` also reads the legacy forms**, and reading a project converts
  those that are valid. `DesignSettings::drcExclusions` is no longer under `_legacy`.
  Those that are not valid stay in the project, and `RuleSet::warnings` names them.
- **`checkDesignRulesAndWait()`** is a blocking form of the request, as anything
  wanting the report at once otherwise needed a promise round the completion.
- **`totals()`** counts a report's violations, and **`encode(report, board)`** gives
  it as JSON, so `qicad check` and any other program report them alike.
- **`ViolationGroup`**, from **`groupViolations()`**, gathers violations of one check
  between the same nets, as two tracks run too close report a violation for each pair
  of their segments. To let it work from a report alone, **`ViolationItem::net`** gives
  each item's net. **`shortenNets()`**, **`describeNets()`**, **`netLeaves()`**,
  **`groupTitle()`**, **`itemName()`** and **`measurementText()`** give the pieces of
  `describe()`'s text, for a program laying a report out for itself, as the tool does.
- **`Project::netColour()`** gives a net's colour, for drawing and reports alike.
- **`markerLayer()`** gives a marker's name for a canonical board layer, from a table
  rather than by any rule of spelling. A marker whose layer is outside the
  specification's `BoardLayer` vocabulary does not decode. Its three sentinels do, as
  a stored marker may hold them, but `markerLayer()` never gives one.
- **`DisallowedKind` holds a `customRules::ItemKind`**, the existing type of a
  `disallow` constraint's items, and `Report::job` points to a const.
- **`Location::region` is the overlap only, so far.** Two nearest points say where
  a clearance violation is well enough to draw; nothing yet needs its gap as a shape.
- **`(severity exclusion)` on a rule** sets `Violation::exclusion`, with no comment,
  and leaves `severity` as the check's, as an exclusion from the project does.

## Shape

Three pieces, in one header `KiCad/DesignRules.hpp`, namespace `qicad::drc`:

1. **`drc::RuleSet`** — a plain value saying what to check and to what
   limits: the checks with their severities, the custom rules, and the
   fallback limits (net classes, project `rules.min_*`, built-in values).
   `Board::designRules(environment, customRules)` builds the one the files
   specify; a tool may build or edit its own, and a check runs under it alone.
2. **`Board::checkDesignRules(ruleSet, environment?, completion, progress)`**
   — copies the board, the rule set and the environment (if any), checks on
   another thread, reports progress, and calls the completion with a
   `Result<drc::Report>`. Without an environment, checks that need a
   schematic or libraries are skipped.
3. **`Board::checkDesignRules(environment, customRules, completion, progress)`**
   — the convenience: `designRules(environment, customRules)` passed to the
   first, with the same environment. `checkDesignRules(context, completion,
   progress)` is the same of a `ProjectContext`, with its rules.

A violation carries data only; there is no message. `drc::describe()` turns
one into text, so programs and people read the same information.

## Rule sets

```cpp
namespace qicad::drc {

    /// A DRC check, one per `rule_severities` identifier of the
    /// specification's table, in its order, and then the checking identifiers
    /// with no key of their own there.  Aliases (`hole_near_hole`,
    /// `solder_mask_sliver`, `tuning_profile_implicit_rules`) parse to the check
    /// they stand for; obsolete identifiers (`zones_intersect`) to none.
    enum class Check {
        UnconnectedItems,
        ShortingItems,
        // ... every identifier of the table, in its order ...
        ViaStitchOverlap,
        // Reported apart, but with no `rule_severities` key: `clearance` and
        // `hole_clearance` set their severities.
        PhysicalClearance,
        PhysicalHoleClearance,
    };

    /// Every check, in the order of Check.
    [[nodiscard]] std::span<const Check> allChecks() noexcept;
    [[nodiscard]] std::string_view to_string(Check check) noexcept;
    [[nodiscard]] std::optional<Check> check(std::string_view identifier) noexcept;
    [[nodiscard]] Severity defaultSeverity(Check check) noexcept;
    /// The constraint types `check` enforces; empty for checks with none.
    [[nodiscard]] std::span<const customRules::ConstraintType> constraintTypes(Check check) noexcept;

    /// The limits that apply where no custom rule does: the fallback column
    /// of the specification's resolution table, taken from the project.
    struct Fallbacks {
        project::NetSettings netSettings;     ///< The net classes, and which nets are in them.
        project::DesignRules projectLimits;   ///< `rules.min_*` and friends.
        std::optional<double> zoneClearance;  ///< `defaults.zones.min_clearance`.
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
        /// What could not be taken from the files, such as an exclusion that
        /// does not decode; every report under these rules repeats them.
        std::vector<Error> warnings;
        /// How far inside its stated distance a positive clearance is tested, in
        /// millimetres: a setting of the checker, which no file holds.
        double clearanceEpsilon = 0.0005;
        friend bool operator==(const RuleSet&, const RuleSet&) = default;
    };

}
```

On `Board`:

```cpp
/// The rule set the files specify: every check at its `rule_severities`
/// severity (else its default), `rules` as given, the fallbacks and
/// exclusions of `environment.project` (none: built-in values only).
/// Exclusions that cannot be decoded are reported in its warnings.
[[nodiscard]] drc::RuleSet designRules(const Environment& environment, const CustomRules* rules) const;
/// The same, of a project opened as one.
[[nodiscard]] drc::RuleSet designRules(const ProjectContext& context) const;
```

A custom rule's explicit `(severity …)` overrides its check's severity for the
violations that rule decides, as the specification says, `exclusion` marking them
excluded rather than changing their severity. A rule without one takes the check's
severity from `checks`. `generic_warning` and `generic_error` always keep their own
severities.

### Exclusions

```cpp
namespace qicad::drc {

    /// A persisted error identifier (`DRCET_CLEARANCE`, ...).  Several
    /// checks share one (clearance and physical_clearance); the compatibility
    /// one (zones_intersect) is included so that it decodes.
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

    /// The name a marker's `layer` has for the canonical board layer `layer`
    /// (`F.Cu` is `BL_F_Cu`); none for any other name, as this is an enumeration
    /// and not a rule for spelling them.
    [[nodiscard]] std::optional<std::string_view> markerLayer(std::string_view layer);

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
        /// At most four, in the specification's marker order.  An item with no
        /// UUID is left out.
        std::vector<Uuid> items;
        /// The API's name for the layer (`BL_F_Cu`, not `F.Cu`), for the few types
        /// that persist one, so one marker can stand for the same two items on
        /// several layers.  Not matched for unconnected_items.
        std::optional<std::string> layer;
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

    /// Decode and encode `drc_exclusions` entries: objects, and the legacy forms,
    /// a `CHECKING-ID|X-NM|Y-NM|ITEM-UUID|AUXILIARY-UUID[|LAYER]` string, its layer
    /// a canonical board layer's name, or an array of that string and an optional
    /// comment.  An entry that is neither, or an object whose layer is no name of
    /// the specification's `BoardLayer` vocabulary, decodes to none, and should be
    /// left in the project as it is.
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
namespace qicad::drc {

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

// As those, but on this thread, the library's other threads helping, returning the
// report once it is made.
[[nodiscard]] Result<drc::Report> checkDesignRulesAndWait(drc::RuleSet rules, std::optional<Environment> environment,
                                                          drc::ProgressCallback progress = {}) const;
[[nodiscard]] Result<drc::Report> checkDesignRulesAndWait(const Environment& environment, const CustomRules* rules,
                                                          drc::ProgressCallback progress = {}) const;

/// Whether `report` describes this board as it now is: false once an edit, or
/// a change to the fills it measured, has come since the check began.  Item
/// references in a stale report may name other items.
[[nodiscard]] bool isCurrent(const drc::Report& report) const;
```

Like `refillZones`, there is no cancel: the caller drops a result it no longer
wants. The difference is that a refill's results are applied and so refused
there, while a report is only read, so the check is `isCurrent()` rather than
a refused apply.

These are the flexible requests. The authoritative list of violations is the
`DesignRules` job's (`docs/drc-plan.md`):

```cpp
board.setStandardInputs(context);   // or (environment, rules)
board.ensureJob(board::JobKind::DesignRules);   // needs ZoneFill, so fills first
board.waitForJobs();                            // or commitJobs() from a ready handler
std::shared_ptr<const drc::Report> report = board.designRuleReport();  // current, or null
```

## Reports

```cpp
namespace qicad::drc {

    /// The part of an item a violation concerns, where that is finer than
    /// the item.
    struct WholeItem { friend auto operator<=>(const WholeItem&, const WholeItem&) = default; };
    /// One part of a zone's fill, as the report measured it (see
    /// Report::measured): an index into its `filled_polygon`s (the part a
    /// clearance or short was measured on).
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
        Uuid uuid;                       ///< Identity across edits; empty for an item with none.
        ItemPart part;
        std::string net;                 ///< Its net's name, as the board holds it; empty for an item with none.
        std::string text{};              ///< What text showed as it was checked, variables expanded; empty for other items.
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
        /// The offending area, for highlighting: the overlap, the uncovered
        /// courtyard.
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
    struct DisallowedKind { customRules::ItemKind kind{}; };              ///< items_not_allowed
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
        std::shared_ptr<const qicad::detail::DrcJob> job;  ///< For Board::isCurrent().
    };

    /// Violations of one check between the same nets, whatever their severities,
    /// which one change may well clear together.
    struct ViolationGroup {
        Check check{};
        /// The nets of the violations' items, by name as the board holds them, each
        /// once, in order; "" among them for an item with none, other than the board's
        /// edge beside an item with one.  None for what is wrong with the edge itself.
        std::vector<std::string> nets;
        /// In the report's order.
        std::vector<Violation> violations;
    };

    /// `report`'s violations, each in one group, by check and then nets.
    [[nodiscard]] std::vector<ViolationGroup> groupViolations(const Report& report);

    /// How many violations of a report are of each kind, each counted once.
    struct Totals {
        std::size_t errors = 0;    ///< At error severity and not excluded: what should fail a board.
        std::size_t warnings = 0;  ///< At warning severity and not excluded.
        std::size_t ignored = 0;   ///< At ignore severity and not excluded.
        std::size_t excluded = 0;  ///< Excluded, whatever their severity.
    };

    [[nodiscard]] Totals totals(const Report& report) noexcept;

    /// English text for a violation, naming items as `board` names them
    /// (references, net names, layers).  For people; not stable.
    [[nodiscard]] std::string describe(const Violation& violation, const Board& board);

    /// English text for a group, such as `Clearance violations in /USB/{D+, D-}`.  For
    /// people; not stable.
    [[nodiscard]] std::string describe(const ViolationGroup& group);

    /// The pieces of it, and of describe(violation, board).  See DesignRules.hpp.
    [[nodiscard]] std::string groupTitle(const ViolationGroup& group);
    struct ShortenedNets {
        std::string shared;              ///< Empty if they share nothing to take out.
        std::vector<std::string> names;  ///< What is left of each, in order; empty for "".
    };
    [[nodiscard]] ShortenedNets shortenNets(std::span<const std::string> nets);
    [[nodiscard]] std::string describeNets(std::span<const std::string> nets,
                                           const std::function<std::string(const std::string& net, const std::string& name)>& decorate = {});
    [[nodiscard]] std::vector<std::string> netLeaves(std::span<const std::string> nets);
    [[nodiscard]] std::string itemName(const ViolationItem& item, const Board& board);
    [[nodiscard]] std::vector<std::string> layersOf(const Violation& violation);
    [[nodiscard]] std::string layerName(const std::string& layer, const Board& board);
    struct MeasurementText { std::string measured; std::string required; std::string source; };
    [[nodiscard]] MeasurementText measurementText(const Measurement& measurement);

    /// `report`, made from `board`, as JSON for programs; see DesignRules.hpp for
    /// its layout.  A violation's `marker` is what to add to a project to exclude it.
    [[nodiscard]] Json encode(const Report& report, const Board& board);

}
```

Your example, two GND pours apart on In1.Cu and In3.Cu, comes out as one
`unconnected_items` violation with two items, each the zone whole, between
the first vertices of their fills, the one of lower key first, and no layer. If nothing reaches either pour, each part of each is
`isolated_copper` too.

## Constraint resolution (plan step 2)

Still to come: a public `ConstraintResolver`, built from a board and a `RuleSet`,
resolving the min/opt/max and `RequirementSource` of any constraint for an item or
pair on a layer, with `ClearanceResolver` rebuilt on it. Its constructor will take a
`RuleSet` rather than an environment and rules file, so a tool's own rules resolve
the same way. For now `ClearanceResolver` takes the `Fallbacks` and custom rules of
a `RuleSet`, which is all clearance needs.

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
