# KiCad schematic annotation

## Opening and applying the dialog

In the Schematic Editor, **Tools → Annotate Schematic** opens a modeless
**Annotate Schematic** dialog. If it is already open, the command shows
the existing dialog. Opening it does not assign references. The user can
change the current sheet or selection while the dialog is open. Each
**Annotate** or **Clear Annotation** action uses the scope at the time
of that action. The dialog shows the action's messages and stays open.
**Close** dismisses it without undoing an action already applied.

Annotation assigns base reference designators such as `R1` or `U4`.
Units of a multi-unit component can share a base reference. The unit
index is stored separately, so `U4A` and `U4B` are display forms of
`U4` with different unit indices. The designator belongs to the placed
symbol **in a particular sheet instance**. The same symbol UUID in a
sheet file reused twice can have two different references in the same
project. See [Schematic File Format](Schematic%20File%20Format.md) for
instance records and unit suffixes.

## Scope and options

| Scope | Symbol instances considered |
| --- | --- |
| **Entire schematic** | Every sheet instance in the project hierarchy, including all top-level sheets and descendants. |
| **Current sheet only** | The displayed sheet instance. **Recurse into subsheets** adds all its descendants. |
| **Selection** | Selected symbols on the displayed sheet, symbols whose Reference field is selected, and symbol descendants of selected groups. With **Recurse into subsheets**, selected sheet symbols also add the referenced child instances and all their descendants. |

A sheet symbol adds a subtree only when the sheet symbol itself is in
the selection and recursion is enabled. Selecting a group infers
symbol placements from its descendants, but does not infer sheet
selections. Selecting other fields, wires or labels does not select
components for annotation. Repeated uses of the same sheet file are separate instances
for both scoping and numbering. For a partial scope, already assigned
references outside it still count when finding free numbers. The action
leaves those references as assigned.

**Keep existing annotations** assigns references to unnumbered eligible
symbols and retains existing numbers. It can place an unnumbered unit
into an existing package with a free matching unit. Use **Reset existing
annotations** to make already numbered symbols in scope eligible for
fresh numbers. Reset preserves the reference prefix. It normally tries
to keep the units of each previously annotated multi-unit package
together. **Regroup symbol units** is available with Reset and lets
compatible units be packed afresh. It retains the unit index of each
placement.

Numbering includes placed symbols with a resolved library definition
whose base reference does not start with `#`. This skips the usual power
and flag symbols. DNP, variant membership, and exclusions from the board,
BOM or simulation do not limit this scope. A symbol without a resolved
library definition is omitted from the allocation pass, including its
list of currently occupied numbers outside scope. Its reference does
not reserve a live number and can collide with a new allocation. The
used-designator history may still reserve an earlier use if reuse is
disabled. An unresolved symbol is included by the subsequent annotation
check, which can report an unannotated or duplicate reference.

## Order and numbering

Split an existing reference into prefix and trailing decimal number.
For an unannotated reference such as `R?`, remove the final `?` to get
the prefix. A reference ending in a character other than a digit or `?`
is also treated as needing numbering, with its existing text as the
prefix. Preserve the spelling of a retained numeric suffix, including
leading zeros. Newly assigned suffixes for ordinary symbols are decimal
numbers without zero padding. Used numbers for a given prefix compare as
integers. For example `R01` reserves the number `1` for prefix `R`.

The allocation pass removes exactly the final `?`. A bare `?` has an
empty prefix and receives just the number, for example `1`. KiCad does
not supply a default letter during this allocation. `R1?` uses `R1`
as its prefix during allocation. If it receives suffix `1`, the result
is `R11`. Allocation does not check that result against the live slot
`R` + `11`. The following validation splits the resulting text again,
so it reads `R11` as prefix `R` and number `11` and can report a
collision. An all-digit reference such as `1` counts as annotated in
this check. Its split keeps the entire text as the prefix and uses the
unset numeric sentinel. Duplicate checking can therefore compare two
instances of `1`, but `01` and `1` remain distinct whole texts. When
reuse is disabled the separate history check compares the assembled
candidate text.

Visit the candidates by prefix, then by integer sheet number, then by
position on that sheet:

- **Sort symbols by X position** uses increasing X, then increasing Y.
- **Sort symbols by Y position** uses increasing Y, then increasing X.

Use each symbol's placement anchor in schematic coordinates. Increasing
X is rightwards and increasing Y is downwards. The symbol UUID breaks
remaining ties. Prefix order uses natural case-sensitive comparison
with exact text as the final comparison, so `r` and `R` are separate
prefixes. The sheet number is the instance's page string if it parses
as a base-ten integer. For a non-integer page string KiCad uses the
instance's one-based virtual page number in its global page-number
order. That order puts integer page strings first, sorted numerically,
then other page strings in case-sensitive natural order. Exact page
text breaks ties between different spellings of the same value, so
`01` sorts before `1`. For identical page strings the prior virtual
page number and then the native UUID-path hash break ties. The prior
number is assigned by a depth-first preorder walk starting at 1 for
each top-level tree. Visit the parent before its children, and child
sheet symbols in increasing X, then Y, then UUID order. Sort the trees
as one combined list and assign new consecutive virtual page numbers
across it. The tree-local positions can tie across trees. See
[load-time page number repair](Schematic%20File%20Format.md#load-time-page-number-repair)
for when that tie can affect the resulting pages. The hierarchy's virtual
page numbering is independent of the chosen annotation scope.

| Numbering option | First number considered |
| --- | --- |
| **Use first free number after N** | `N + 1` for each prefix. With `N = 0`, numbering begins at 1. |
| **First free after sheet number × 100** | `sheet number × 100 + 1` for each prefix on that sheet. |
| **First free after sheet number × 1000** | `sheet number × 1000 + 1` for each prefix on that sheet. |

Starting at that lower bound, search upward until the candidate is
available. A single-unit symbol requires a wholly free number for its
prefix. In either sheet-number mode, the next sheet's nominal range is
not an upper bound. For example, the ×100 mode for sheet 3 starts at
301 and can go past 399 if the earlier numbers are occupied. Existing
assignments in and outside scope and references assigned earlier in the
run all affect the search. Reset releases the live reservations of all
eligible in-scope symbols before the first allocation. Out-of-scope
references and the project history still apply.

KiCad does not clamp the lower bound to 1. In sheet-number mode page
`0` starts at 1, while page `-1` starts at −99 in ×100 mode or −999 in
×1000 mode. A negative first-free N is also used directly. A selected
candidate of zero can be written as an ordinary suffix. A negative
candidate leaves the symbol unannotated (`PREFIX?`) when assignments
are applied. During allocation that candidate is marked occupied just
like a nonnegative number. A later single-unit symbol with the same
prefix skips it, while compatible multi-unit placements can still
share it. A fresh negative allocation enters the in-memory history,
but negative numbers produce no persisted `used_designators` entry.

**Allow reference reuse**, in the annotation preferences, defaults to
true. With reuse disabled, a candidate with no current owner is also
skipped if it is in the project's used-designator history. A compatible
unoccupied unit of a currently assigned multi-unit package can still use
that package's number. Newly assigned numbers are added to the history.
Clearing or resetting references does not erase this history. The
allocator records a number when it assigns a currently unused base
reference, even with reuse enabled. Adding a unit to a currently used
package adds no history entry.

### Multi-unit packages

For a new independent unit, test each candidate number with the unit
index the placement already has. Sharing the number requires that all
current occupants have the same library identifier and equal resolved
Value text, and that the requested index is free. The comparison uses
the placed symbol's Value resolved in its own instance context (empty
values compare as `~`). An identical footprint assignment is not part
of this availability test. This is why two placements of unit A need
separate packages, while compatible units A and B can share one. Unit
availability works across sheet instances, subject to the numbering
lower bound. The process does not create missing units.

Without regrouping, remember the in-scope multi-unit instances by their
existing base-reference text before assigning numbers. References ending
in `?` are not remembered as groups. When resetting, discard a remembered
group that has two placements with the same unit index, even when the
duplicate indices belong to different library IDs or Values. This check
uses the whole old reference group, before testing compatibility. For a
remembered group with distinct unit indices, each compatible set is
handled separately. Its first member in processing order searches for a
number with room for the set's required units, or retains its number in
Keep mode. Apply that
base number to compatible members encountered later if their full
reference plus unit is available. Compatibility includes library ID and
resolved Value. An occupied full reference can prevent propagation.
In particular, partial reset does not force an out-of-scope unit to
move when another unit of its original package is renumbered. With
regrouping, process the units by the ordinary free-unit search without
retaining the previous groupings.

## Changes, diagnostics and settings

**Annotate** first checks duplicate UUIDs among the top-level objects
registered on the loaded screens, including placed symbols, sheet
symbols, wires, junctions, groups and whole tables. It does not descend
into fields, symbol pins, sheet pins, table cells or cached library
symbols. It visits each screen once, in a parent-first depth-first walk
using the screen's native item traversal to visit child sheet symbols.
Items within each screen are also visited in native spatial-index order.
Neither traversal guarantees file order. The first object encountered
with an ID keeps it and later objects receive fresh UUIDs. This repair
can run outside the annotation scope and reports a warning with the
count of replacements.

Loaded groups hold object memberships. A group already bound to an
object whose UUID is replaced follows that object and writes its new
UUID on save. The repair does not rebind an ambiguous group membership.
It also does not rewrite dependent instance paths when a sheet UUID
changes.

Write the allocated base reference and unit selection to the placed
symbol's instance entry. Refresh the displayed references and
connectivity-dependent names. The in-memory Reference field of a shared
screen follows the currently displayed use when the screen is refreshed.
On normal save, the writer emits the Reference field and top-level
`unit` from the first use of that screen in the project's page-number
ordered hierarchy. Each use's own reference and unit are recorded in
its instance entry.

Annotation does not rewrite stored text cross-references. A reference
stored by UUID path continues to resolve to that symbol instance and
can display its new reference. Literal reference-based expressions
keep their text and can become stale or resolve to another symbol.
Committed net chains whose terminal pins still resolve by pin UUID and
sheet-instance path refresh their terminal reference strings during
connectivity rebuilding and on schematic save. Their saved `from` and
`to` records then use the new references.

The native editor commits the annotation
edits as one undo action. It logs newly assigned and changed references,
then runs annotation validation within the selected scope. The checks
include missing annotation, units beyond the library definition, and
same-reference conflicts such as a repeated unit or inconsistent unit
counts or Values. Diagnostics appear in the dialog. Successful
assignments are kept even if validation reports remaining problems. This
is the annotation validation used by the editor, independent of running
the full [Electrical Rule Check](Electrical%20Rule%20Checking.md).

**Clear Annotation** is a separate undoable action. It uses the same
scope and recursion choices and clears annotated instances in that
scope, including `#` references. It strips a reference's trailing
number and replaces it with `?`, preserving the prefix and unit index.
For example, an annotated unit of `U17` becomes a unit of `U?`.
Clearing an annotated `#PWR` reference leaves `#PWR?`. A subsequent
**Annotate** leaves it as `#PWR?`, and the annotation validation skips
it. The separate symbol-placement workflow automatically annotates
new power and `#` symbols, even when ordinary automatic annotation
on placement is off. Clear does not allocate replacement numbers. **Annotate** and **Clear
Annotation** edit the open schematic. The changed instance records
are written to disk on the normal schematic save.

Scope, recursion, Keep/Reset, and Regroup are Schematic Editor application
preferences. The defaults are Entire schematic, recursion on, Keep,
and Regroup off. The application keys are `annotation.scope` (`0` entire,
`1` current, `2` selection), `annotation.recursive`, `annotation.options`
(`0` keep, `1` reset), and `annotation.regroup_units`. The dialog records
these choices when closed, even if the user has not annotated anything.

Under the project's `schematic` group, `annotation.sort_order` is `0`
for X then Y or `1` for Y then X. `annotation.method` is `0` for first
free after N, `1` for sheet ×100, or `2` for sheet ×1000.
`annotate_start_num` is the integer N. All three default to `0` and are
recorded when the dialog closes. `reuse_designators` is the project
Boolean for allowing reuse. `used_designators` is the project string
containing the existing history. It uses comma-separated single
references and inclusive ranges with a shared prefix, such as
`C1-3,R2,R5-7`. The writer sorts prefixes lexicographically by their
UTF-8 bytes and writes each prefix's ranges in ascending number order.
Any run of at least two consecutive positive numbers is a range, so
`R1` and `R2` serialize as `R1-2`. The writer emits number zero as a
bare prefix after any positive ranges for that prefix. Thus assigning
`R0` records `R0` in memory but writes `R`. On reload the bare `R`
records the text `R` and the zero marker. The exact history lookup for
`R0` no longer matches that entry. An explicit numeric `R0` token is
invalid in the history string. The native decoder clears the history
when decoding that token fails. A zero marker reserves no positive
suffix. Escape literal commas, hyphens
and backslashes in a prefix with a backslash within the decoded string. See [Project File Format](Project%20File%20Format.md).

## Sheet reference suffixes

These rules apply to the reviewed KiCad 11 annotation. Resolve the contributing sheet suffixes from the outer sheet inward and concatenate them as written. They apply to the displayed and saved annotated instance reference even when `schematic.annotation.reused_sheet_suffixes` is off. References ending in `?` stay uncomposed.

With the option off, allocate independent base references per sheet instance, reserving numbers by prefix in the usual shared numbering space. With the option on, the first hierarchy use of each reused sheet supplies the base for corresponding copies of each symbol. This is the first use in the same global page order used by [the ERC shared-base comparison](Electrical%20Rule%20Checking.md#sheet-suffix-and-team-library-checks). Annotation shares that base across compatible uses, even when annotation was invoked on a later copy. For example, the copies of one resistor can share base `R1` and show `R1_A` and `R1_B`. The setting does not provide a new numbering space for every suffix. Bases are still allocated among the distinct symbols and packages, and composed references must also avoid occupied references. Copies selecting different units of a multi-unit symbol are handled independently and can be grouped into packages. An explicitly shared base can also replace a different number on a later copy when keeping existing annotation. A reused file with colliding full suffixes, including two empty suffixes, blocks full annotation in suffix mode when that file is in scope.

Power and other `#` references are numbered independently of the shared ordinary-symbol bases. An annotated `#` reference **does** get the suffix when composed or saved. Unannotated power references retain the `?` form just like other references.

A saved reference with the applicable suffix at its end yields a base by stripping that exact suffix. During hierarchy load the current reader keeps a nonmatching saved value as the base and records that the suffix was missing. The effective reference still appends the current suffix. For an ordinary single-unit symbol on `_A`, a saved `R7` therefore displays as `R7_A`, and a saved `R7_B` displays as `R7_B_A` on load. Keep-existing annotation treats a base ending in a number as numbered, subject to normal conflicts and sharing. A base ending in a non-number such as `R7_B` is eligible for fresh numbering. The annotator does not replace an arbitrary trailing string with the current suffix or promise to recover the number before that string. A package spanning sheets can have a recognised package suffix shared by its units.

A directly edited nonempty `Reference Suffix` must not begin with a digit. The field also rejects spaces, question marks, commas and the ordinary forbidden control whitespace. A file can still contain such a suffix. The hierarchy reader strips an exact matching tail from a non-question-mark reference when a nonempty prefix remains. It does not require that the remaining character be a digit. Preserve this distinction between editing validation and tolerant file reading. The [ERC checks](Electrical%20Rule%20Checking.md#sheet-suffix-and-team-library-checks) describe the related diagnostics.

### Packages with units on different sheets

For an already annotated package, consider each placed instance of a multi-unit symbol with a nonempty base reference that does not end in `?`. Group by the exact base reference after suffix recovery and the full library ID, including the library nickname. Distinct selected unit numbers can share that package. If any selected unit number occurs more than once in a group, KiCad does not choose a pairing across the sheets. The whole group keeps its own sheet suffixes. This lets reused sheets each have their own complete package even if the underlying bases match. Field values are outside this grouping key. A conflicting value can still cause a unit-value ERC finding.

The package reference uses the lexically smallest of its members' fully composed sheet suffixes. The empty suffix sorts first, so a unit on an unsuffixed sheet can make the whole package unsuffixed. Page order and unit number do not decide which suffix wins. For example, unit A with base `U7` on `_B` and unit B with base `U7` on `_A`, both with the same library ID, have the package reference `U7_A`. Their unit-qualified labels use their own sheet suffixes, so with the default unit letters they are `U7A_B` and `U7B_A`. The KiCad 11 schematic writer also uses each unit's own sheet suffix in its saved instance `reference`, yielding `U7_B` and `U7_A`. Component-level exports use the package reference. This naming rule applies independently of `reused_sheet_suffixes`. Connectivity uses both reference forms in [automatic pin names](Schematic%20Connectivity.md#automatic-pin-names).

Older output can store the same package suffix on every member. When loading a unit whose own sheet has a higher suffix, KiCad can recognise an exact lower suffix, including an empty suffix, if the resulting base and full library ID match a package on that lower-suffix sheet that has not used this unit number. Among eligible lower suffixes it takes the first in lexical order. Otherwise it uses the ordinary local suffix recovery. This rule also covers a shared package suffix that itself ends with the unit's local suffix.
