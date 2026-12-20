# Electrical rule checking (ERC)

## Scope and execution

ERC validates a schematic hierarchy, including the connectivity of its
active symbol pins, labels, buses and sheet ports. It does not validate
physical PCB clearances. Build the electrical graph according to
[Schematic Connectivity](Schematic%20Connectivity.md), using the active
variant, resolved instance annotation, pin alternates, project text
variables, net classes and committed net chains. The following describes
the current KiCad connectivity engine. Its legacy engine can differ on
malformed drawings, repeated sheets and representative marker selection.

An ERC run removes previous ERC markers while retaining exclusions,
refreshes connectivity and any required text or simulation dependencies,
then executes the enabled tests
in the following order:

1. Duplicate sheet names and pin-map checks.
2. Connectivity conflicts, dangling endpoints, no-connect flags, pins,
   hierarchy, labels and floating wires.
3. Multi-unit footprint consistency, missing units and shared-pin nets.
4. Duplicate pin numbers, pin compatibility and driver sufficiency.
5. Ground-pin heuristic, stacked pin syntax, similar names, and
   local/global name collisions.
6. Unresolved text variables and text assertions, field names, empty
   power values and labels, simulation models, electrical no-connect pins.
7. Symbol library checks, footprint link and filter checks, off-grid
   endpoints, four-way connections, crossing-wire labels, undefined net
   classes, and variant symbol compatibility.
8. Reapply exclusions and publish the report.

The graphical ERC dialog also runs annotation checking before these
tests. The headless ERC job invokes the ordinary test sequence directly,
so annotation diagnostics are not necessarily present in its report.
It uses the page numbers assigned by the
[shared schematic loader](Schematic%20File%20Format.md#load-time-page-number-repair).
The editor can clean up the schematic before connectivity calculation;
an independent read-only checker may operate directly on the stored
geometry. A checker should distinguish a missing library, worksheet or
simulation context from a successful check. Pin-map pad validation and
footprint link checking require an available footprint library resolver.
Do not fabricate library or model data when those dependencies are absent.

## Severity settings and test inventory

The project's `erc.rule_severities` uses the keys below. Missing entries
use the listed defaults. E = error, W = warning, I = ignore. Ignore
disables ordinary tests; errors and warnings both execute. A severity
setting changes reporting, not electrical connectivity. Some internal
diagnostics have fixed severity and are not independently configurable.

The persisted marker type is the name in the second column prefixed
with `ERCET_`. The schematic's current format version does not choose
which tests run; the application version and ERC settings do.

| Settings/report key | Marker type suffix | Default | Test |
| --- | --- | --- | --- |
| duplicate_sheet_names | DUPLICATE_SHEET_NAME | E | Two sibling sheets have equal display names ignoring case |
| endpoint_off_grid | ENDPOINT_OFF_GRID | W | Wire/bus endpoint, entry endpoint or active pin off the connection grid |
| pin_not_connected | PIN_NOT_CONNECTED | E | Pin without sufficient connectivity, dangling sheet pin or root hierarchical label |
| pin_not_driven | PIN_NOT_DRIVEN | E | Signal input net lacks a suitable driver |
| power_pin_not_driven | POWERPIN_NOT_DRIVEN | E | Net with power input lacks a power output |
| duplicate_pins | DUPLICATE_PIN_ERROR | E | Duplicate number of one placed symbol on different nets (internal) |
| wired_implicit_power | WIRED_IMPLICIT_POWER | W | Wired legacy invisible implicit power input |
| pin_to_pin | PIN_TO_PIN_WARNING / PIN_TO_PIN_ERROR | W/E | Incompatible connected pin types, according to pin matrix |
| hier_label_mismatch | HIERARCHICAL_LABEL | E | Missing counterpart sheet pin or hierarchical label |
| four_way_junction | FOUR_WAY_JUNCTION | I | Four or more line endpoints/distinct symbol contacts coincide |
| label_multiple_wires | LABEL_MULTIPLE_WIRES | W | Label anchors on interiors of multiple line segments |
| no_connect_connected | NOCONNECT_CONNECTED | W | No-connect flag or electrical no-connect pin improperly connected |
| no_connect_dangling | NOCONNECT_NOT_CONNECTED | W | No-connect flag with no intended connection |
| label_dangling | LABEL_NOT_CONNECTED | E | Label without sufficient connectivity, detached directive |
| isolated_pin_label | LABEL_SINGLE_PIN | W | Label whose net only reaches one effective connection |
| similar_labels | SIMILAR_LABELS | W | Similar but distinct label spellings |
| similar_power | SIMILAR_POWER | W | Similar but distinct power names |
| similar_label_and_power | SIMILAR_LABEL_AND_POWER | W | Similar label and power names |
| single_global_label | SINGLE_GLOBAL_LABEL | I | Global label name used exactly once |
| same_local_global_label | SAME_LOCAL_GLOBAL_LABEL | W | Local and global naming claims with exactly equal names |
| same_local_global_power | SAME_LOCAL_GLOBAL_POWER | W | Local and global power names exactly equal |
| different_unit_footprint | DIFFERENT_UNIT_FP | E | Nonempty footprint assignments disagree across units |
| different_unit_net | DIFFERENT_UNIT_NET | E | Same shared pin number on different nets across units |
| bus_definition_conflict | BUS_ALIAS_CONFLICT | E | Registered legacy alias conflict type; no ordinary current-engine test |
| multiple_net_names | DRIVER_CONFLICT | W | Distinct strong names on one geometric island |
| net_not_bus_member | BUS_ENTRY_CONFLICT | W | Entry's scalar net is outside its associated bus |
| bus_to_bus_conflict | BUS_TO_BUS_CONFLICT | E | Bus group/vector mismatch or no common expanded member |
| bus_to_net_conflict | BUS_TO_NET_CONFLICT | E | Mixed scalar and bundle items on a geometric island |
| ground_pin_not_ground | GROUND_PIN_NOT_GROUND | W | Ground-named power pin goes to a non-ground net |
| stacked_pin_name | STACKED_PIN_SYNTAX | W | Invalid stacked-pin number syntax |
| field_name_whitespace | FIELD_NAME_WHITESPACE | W | Leading/trailing whitespace in a field name |
| empty_label_name | EMPTY_LABEL_NAME | E | Empty or whitespace-only stored label |
| empty_power_value | EMPTY_POWER_VALUE | E | Power symbol has empty resolved Value |
| pin_map_bad_pad | PIN_MAP_BAD_PAD | E | Bound map names a nonexistent footprint pad |
| pin_map_unmapped_pin | PIN_MAP_UNMAPPED_PIN | W | Connected pin has no effective pad mapping |
| pin_map_duplicate_pad | PIN_MAP_DUPLICATE_PAD | E | Distinct symbol pins map to the same pad |
| pin_map_stale_pin | PIN_MAP_STALE_PIN | W | Map references an absent symbol pin |
| unresolved_variable | UNRESOLVED_VARIABLE | E | Unexpanded text variable after resolution |
| generic-warning | GENERIC_WARNING | W | Explicit text assertion warning (internal) |
| generic-error | GENERIC_ERROR | E | Explicit text assertion error (internal) |
| undefined_netclass | UNDEFINED_NETCLASS | E | Field names a net class missing from the project |
| simulation_model_issue | SIMULATION_MODEL | I | Simulation model construction reports a problem |
| wire_dangling | WIRE_DANGLING | E | Wire island without a name driver or pin |
| lib_symbol_issues | LIB_SYMBOL_ISSUES | W | Symbol library or item cannot be located |
| lib_symbol_mismatch | LIB_SYMBOL_MISMATCH | W | Cached symbol differs from current library definition |
| duplicate_sheet_suffix | DUPLICATE_SHEET_SUFFIX | E | KiCad 11 reused-sheet suffix collision |
| ref_suffix_mismatch | REF_SUFFIX_MISMATCH | W | KiCad 11 reference does not match its reused sheet |
| lib_part_not_released | LIB_PART_NOT_RELEASED | W | KiCad 11 team library release state |
| footprint_link_issues | FOOTPRINT_LINK_ISSUES | W | Invalid or unresolved footprint identifier |
| footprint_filter | FOOTPRINT_FILTERS | I | Assigned footprint matches none of the symbol's filters |
| unannotated | UNANNOTATED | E | Reference is not annotated |
| extra_units | EXTRA_UNITS | E | Selected unit exceeds the definition's count |
| missing_unit | MISSING_UNIT | W | Some defined units not placed |
| missing_input_pin | MISSING_INPUT_PIN | W | Missing units contain input pin(s) |
| missing_bidi_pin | MISSING_BIDI_PIN | W | Missing units contain bidirectional pin(s) |
| missing_power_pin | MISSING_POWER_INPUT_PIN | E | Missing units contain power-input pin(s) |
| unit_value_mismatch | DIFFERENT_UNIT_VALUE | E | Different units of one reference have different values |
| duplicate_reference | DUPLICATE_REFERENCE | E | Duplicate reference/unit or inconsistent unit counts |
| bus_entry_needed | BUS_ENTRY_NEEDED | E | Importer diagnostic for required bus entry; not an ordinary ERC pass |
| unconnected_wire_endpoint | UNCONNECTED_WIRE_ENDPOINT | W | A wire or wire-entry end dangles |
| variant_symbol_invalid | VARIANT_SYMBOL_INVALID | E | Alternate symbol cannot be loaded |
| variant_symbol_incompatible | VARIANT_SYMBOL_INCOMPATIBLE | W | Alternate fails pin compatibility checks |

The two pin-to-pin types share the report key pin_to_pin but their marker
types, and reported severities, are distinct. The pin matrix supplies their
pair classification: the stored severity can disable each classification,
but cannot change a matrix warning to an error or vice versa. The persisted project key is read into the warning classification; the
error classification has its own default error severity and is not
independently persisted under a separate key.
Generic text-assertion results have fixed severity
according to their warning/error type. Duplicate-pin results are an
internal test. Annotation-action is another reserved internal marker
type, not an ordinary electrical check.

## Connectivity and hierarchy tests

Evaluate geometric islands and final named components separately. Most
geometric-island tests with a name driver report only on the first
instance in page order for a given shared screen and driver UUID,
whereas islands without a driver are tested in every instance. Where a
check or report uses page order, it uses the
[global page-number hierarchy](Schematic%20File%20Format.md#plotting-and-page-semantics).
Equal-page siblings follow sheet-symbol X, Y and UUID order.
Use published connectivity, not bounding boxes of drawn glyphs or
hop-over shapes. Markers below identify the original schematic UUIDs.

### Names and buses

- **multiple_net_names:** on each tested island with two or more
  distinct strong names, report the highest-ranked claim and the
  first lower-ranked strong claim with a different name, at the
  second claim's anchor. Strong means hierarchical label or higher;
  ordinary automatic pin names and sheet-pin names are weak.
  One result per island, not one per pair of names.
- **bus_to_net_conflict:** a wire/scalar label and bus/bundle label
  participate in one conflicting island. Report one representative
  scalar item and one representative bus item (first by item identity),
  at the scalar item's first port.
- **bus_to_bus_conflict:** a vector and group label in one island
  are incompatible. Otherwise compare the first ranked bus
  declaration's expanded leaf names with each other declaration:
  disjoint member-name sets fail. A mere difference in width is
  insufficient if they share a name. Report the first conflict on
  that island at the canonical bus declaration anchor.
- **net_not_bus_member:** for each wire-to-bus entry physically
  associated with a bus, require its scalar component to be one of
  the bundle's resolved member slots. A signal that has no driver,
  or is driven by a global label or global power pin, is waived.
  Alternate and hierarchy-renamed member claims count. Report the
  entry and bus item at the entry's stored first endpoint.
- **single_global_label:** group global labels by resolved encoded
  name across every instance, including repeated sheet uses. Report
  only a group with exactly one label. Power pins are not labels.
- **wired_implicit_power:** an invisible power-input pin of an
  ordinary (non-power-symbol) symbol names its global net implicitly,
  yet the island contains an explicit wire. Mark the pin.

### Open connections and no-connects

- **unconnected_wire_endpoint:** test each wire or wire-to-bus
  entry's endpoint using the dangling-state rules of the connection
  graph. A compatible electrical contact closes a wire end; an
  entry is complete when one end touches a bus and the other end
  touches a wire. Emit once per open endpoint (coincident ends
  share one result). Bus-line ends are not tested by this check.
- **wire_dangling:** a geometric island whose final component has
  no name driver and contains a wire or wire-to-bus entry. Emit
  one result per island, naming up to four such items in UUID order
  and marking the first item's first port. A wire stub on an
  otherwise named net may instead report an open endpoint.
- **pin_not_connected:** a normal pin requires more than a wire
  stub. A local/global label, sheet pin, hierarchical label, other
  independent ordinary pin on its island, or a distinct strong
  driver of the final component can establish sufficient connectivity.
  A single-pin island with no such connection reports once, preferring
  a visible pin and a power-input pin where appropriate. Equivalent
  stacked pins of one owner (same position/name and same type, or
  one passive/not-internally-connected) are not independent witnesses.
  Electrical no_connect and not-internally-connected pins need no
  connection. Respect intentional no-connect annotations on the pin
  or corresponding bus member. Power-symbol pins require both a
  physical contact and a real electrical counterpart in the component
  (label or non-power-symbol pin). A power-output flag alone does not
  satisfy another pin's connection. The power-symbol case can report
  each unsatisfied power pin individually.
- **no_connect_connected / no_connect_dangling:** test a no-connect
  flag's associated intended contact. A flag on an electrical
  no-connect pin or a hierarchy-only intentional termination is
  accepted. A flag associated with more than one independent ordinary
  pin is a connected-flag conflict. A flag on an island without pins
  or labels is dangling. A bus no-connect applies to its member
  terminations and is handled separately. The marker names the flag
  and, for a connected-flag conflict, a representative pin when
  available. A flag does not cut a wire or merge unrelated islands.
- **no_connect_connected** also checks electrical no_connect-type
  pins: contact with ordinary electrical items rather than only
  other no-connect pins or flags fails. Power flags are exempt.
  Group contacts at one location and sheet, listing the offending
  pin(s) and other contact(s), up to the marker item limit.

### Hierarchy and labels

- **hier_label_mismatch:** match the resolved escaped label text
  exactly between a parent sheet pin and the hierarchical labels of
  its particular child instance. Report a missing matching label
  or a missing matching pin. Repeated identical missing names on a
  side use one representative. A hierarchical label on the root
  cannot have a parent, and reports pin_not_connected instead.
  A sheet pin whose parent-side anchor dangles also reports
  pin_not_connected independently of whether its name matches.
- **label_dangling / isolated_pin_label:** ordinary named scalar
  labels are tested against their final component. Count ordinary
  independent pin groups, sheet pins, distinct non-root hierarchical
  ports and bus-member bindings on other instances (not the local
  bus slot). An open anchor, zero effective connections, or an
  orphan local label fails label_dangling. The orphan case is a
  local label with no pins on its own sheet even though the net
  has multiple pins elsewhere, unless its hierarchy routing or a
  no-connect termination explains that. A count of one reports
  isolated_pin_label unless waived by a no-connect termination.
  Either or both findings can occur at one label. Bus labels are
  excluded from this scalar test.
- **label_dangling** also reports directive labels whose anchor has
  no electrical contact and is not attached to a rule-area edge.
- **label_multiple_wires:** a label has two or more line segments
  contacting its anchor in their strict interiors, so that it
  joins otherwise crossing lines. Endpoints do not count. One
  result per sheet instance and position; choose the lowest label
  UUID and report the contacting lines in UUID order.
- **four_way_junction:** at a coordinate count active symbol-pin
  contacts (one per symbol, preferring visible then lower UUID)
  and wire/bus endpoints. Four or more is a finding even without
  an explicitly stored junction. The marker is at that coordinate.
  Labels, line interiors and the drawn junction dot do not add
  to the count.

## Pin compatibility and drive

The project pin matrix (`erc.pin_map`) has twelve rows and twelve
columns, using the electrical-type order shown below. The numbers are
0 permitted, 1 warning, 2 error, and 3 reserved unconnected
classification (native reading accepts it and treats a nonzero
non-warning pair as an error). Default matrix:

| | I | O | Bi | 3S | Pas | NIC | UnS | PI | PO | OC | OE | NC |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| I | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 2 |
| O | 0 | 2 | 0 | 1 | 0 | 0 | 1 | 0 | 2 | 2 | 2 | 2 |
| Bi | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 1 | 0 | 1 | 2 |
| 3S | 0 | 1 | 0 | 0 | 0 | 0 | 1 | 1 | 2 | 1 | 1 | 2 |
| Pas | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 2 |
| NIC | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 |
| UnS | 1 | 1 | 1 | 1 | 1 | 0 | 1 | 1 | 1 | 1 | 1 | 2 |
| PI | 0 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 2 |
| PO | 0 | 2 | 1 | 2 | 0 | 0 | 1 | 0 | 2 | 2 | 2 | 2 |
| OC | 0 | 2 | 0 | 1 | 0 | 0 | 1 | 0 | 2 | 0 | 0 | 2 |
| OE | 0 | 2 | 1 | 1 | 0 | 0 | 1 | 0 | 2 | 0 | 0 | 2 |
| NC | 2 | 2 | 2 | 2 | 2 | 2 | 2 | 2 | 2 | 2 | 2 | 2 |

I=input, O=output, Bi=bidirectional, 3S=tri_state, Pas=passive,
NIC=not internally connected (free), UnS=unspecified, PI=power_in,
PO=power_out, OC=open_collector, OE=open_emitter, NC=no_connect.

### Compatibility pairs

For a final net, use effective pin types including alternates. Compare
every unordered pair, excluding equivalent stacked pins on the same
placed symbol and instance: same position and name, with same type
or at least one passive/free pin. Sort pins by natural reference
then natural pin number, sheet UUID path, pin UUID. Discard permitted
pairs and disabled severity classifications. Native ERC limits
duplicate pair diagnostics: order offending pins by decreasing
priority weight, ties by the initial pin order. Default weights from
highest to lowest are free, unspecified, passive, open collector,
open emitter, input, tri-state, bidirectional, output, power input,
power output, no-connect. An alternative violation-count metric uses
the number of incompatible pairs involving each pin.

For each such pin, select the nearest remaining incompatible pin
on the same sheet (Euclidean distance between pin anchors, first
encountered for equal distance). If none is on that sheet, the last
encountered cross-sheet partner is used. Remove every remaining
incompatibility involving the selected source pin, and emit one
result for the selected pair if any remained. Mark the source pin
position; store both pin identities and their sheet paths. Severity
is the selected pair's matrix classification. Consequently this is
not exhaustive pair reporting, even when Show all errors is enabled.

Committed net chains also test every pair of incompatible pins
on distinct member nets, using the same matrix; these additional
results explicitly identify the chain, without the per-net
pair suppression.

### Driver sufficiency

A net with at least one power_in pin is a power net: only power_out
is a suitable ordinary driver. On other nets, drivers are output,
power_out, passive, tri_state and bidirectional. Open collector,
open emitter, free and unspecified are not sufficient drivers by
themselves under this test. Only input and power_in pins require
a driver. Labels and net-class names do not drive a signal.

A power net is additionally considered driven when another net
of its committed net chain has a power driver. A net with an
intentional no-connect state is waived. Otherwise report
power_pin_not_driven or pin_not_driven. The normal mode emits
one result per deficient net, at the first sorted power-input
pin for power nets, or a preferred input pin (prefer visible)
for ordinary nets. Show all errors emits a result for every
power input on a deficient power net, or every needing-driver
pin that is not an implicit power pin on other deficient nets,
falling back to every needing-driver pin if none meet this criterion.

The legacy pin-minimum-drive table is not the same thing as the
editable pin compatibility matrix. Changing a pair warning/error
does not make a pin type a driver.

## Symbol, pin and annotation checks

- **duplicate_pins:** within each placed symbol instance, group
  active pins by exact pin-number string. If the duplicate numbers
  are jumpers flag is set, skip this test. Otherwise compare the
  resolved full net names, including an empty net. Report the first
  pair in a group whose names differ, at the first pin's anchor.
- **different_unit_net:** for multi-unit symbols, group by base
  reference and shown pin number across sheet instances; ignore
  pins without a net name. If different full net names occur,
  report the first two distinct nets in lexical order, then pin
  UUID and sheet path, at the first pin. One finding per group.
- **different_unit_footprint:** group units of a component; ignore
  empty footprint assignments; compare each nonempty resolved
  assignment against the first nonempty reference unit. Report
  each differing unit at its symbol position.
- **missing_unit, missing_input_pin, missing_bidi_pin,
  missing_power_pin:** compare placed unit numbers with 1 through
  the library's unit count. Classify each missing unit according
  to whether it contains the respective pin type. Report at most
  one finding of each enabled type per component, at its first
  representative placed unit. Include up to three missing unit
  display names and an ellipsis when more exist. A unit containing
  several relevant types can contribute to several findings.
- **ground_pin_not_ground:** consider only power inputs and power
  outputs of one placed symbol. A ground name is one whose uppercase
  spelling contains GND, equals EARTH, begins EARTH_, or equals VSS
  or VSSA. Remove the winning net's hierarchy prefix before testing
  its name. If at least one of the symbol's power pins is connected
  to a ground-named net, report each ground-named power pin whose
  connected net is not ground-named (an empty net also fails).
  Without any ground-named net on the symbol, do not apply the
  heuristic.
- **stacked_pin_name:** apply the bracket-list expansion validation
  of the symbol specification to the effective pin number. Report
  an invalid active pin at its anchor. The input string is retained.
- **endpoint_off_grid:** use the project's schematic connection
  grid, normally 50 mil, in schematic internal units. A coordinate
  fails if X or Y is not an integer multiple of the grid. Inspect
  each distinct screen only on its first instance in page order.
  For each connectable line report its first off-grid end (start
  before end); for a wire entry report each off-grid endpoint;
  for each placed symbol report a representative off-grid active
  pin (lowest UUID), excluding electrical no_connect pins.
  Merely being off grid does not remove the pin from the graph.

See [Schematic Annotation](Schematic%20Annotation.md) for the editor command
that assigns the references being checked.

The separate annotation validation sorts component references by
reference and value and splits the numeric portion of the annotation.
It reports the first unannotated reference or unit beyond its
definition's count, then compares adjacent same-base-reference
entries. Equal unit numbers or different library unit counts yield
duplicate_reference. Distinct valid units with unequal values yield
unit_value_mismatch. These markers name the affected symbol(s), at
the first symbol's position.

## Name, field and text consistency

- **duplicate_sheet_names:** within each parent instance, compare
  all child sheet names after text resolution, ignoring case.
  Reuse of a child filename is allowed. One result per matching pair.
- **same_local_global_label / same_local_global_power:** compare
  exact names of local/global labels and local/global power claims
  (excluding hierarchical labels). Choose one representative local
  and global item per spelling, lowest UUID and then shortest
  instance path. Use the power-specific result if both are pins,
  otherwise the label result.
- **similar_labels / similar_power / similar_label_and_power:**
  collect labels and eligible power names, trim leading/trailing
  whitespace, split into prefix, numeric-value and units components,
  remove a leading plus prefix, and normalize both Greek mu and
  micro sign to u in the units part; lowercase the result. Report
  every unordered pair with the same normalized key but different
  original names, except two local labels on different instances.
  Classify by whether both, one or neither is a power pin.
  Pair order is lexical sheet UUID path text then item UUID.
- **empty_label_name:** test the stored text of local/global/
  hierarchical labels after trimming whitespace, before variable
  expansion. Directive labels have no primary text and are exempt.
- **empty_power_value:** for actual local/global power symbols with
  an active power-input pin, test the resolved driving Value after
  trimming whitespace. Hidden legacy implicit power pins on
  ordinary symbols use pin names and are excluded.
- **field_name_whitespace:** symbol and sheet field names with leading or trailing
  whitespace are reported without silently changing their values.
- **undefined_netclass:** check nonempty resolved Netclass fields
  against exact names of project classes, accepting the Default
  class. An implicit class created for resolving connectivity still
  counts as undefined unless declared in the project.
- **unresolved_variable:** resolve text and fields in each sheet
  instance, including available worksheet text, in ERC text
  context. Report a remaining unescaped `${...}` expression (a
  backslash preceding the dollar keeps it inert). At most one
  unresolved-variable result per text item. Evaluate explicit
  `${ERC_WARNING ...}` and `${ERC_ERROR ...}` text assertions as
  generic-warning/error results with the supplied message; text
  with such an assertion is not additionally checked for unresolved
  variables. Worksheet findings have no schematic item UUID and are attached
  to the worksheet text position. Their marker contains only the
  check type, position and specific sheet path. It has no item UUIDs,
  child text reference or explicit item sheet paths. Worksheet
  assertions append ` (in drawing sheet)` to the message; unresolved
  worksheet variables use `Unresolved text variable in drawing sheet`.
  Multiple findings of the same type at the same position and sheet
  therefore have the same exclusion identity. Assertion
  processing is gated by the unresolved-variable check.

## Library-dependent tests

- **pin_map_stale_pin:** for each named pin map of a symbol, every
  source pin number must exist in the library's effective pin set.
  Check all maps, including unused maps, independently of the
  current instance. One result per stale entry, at the symbol.
- **pin_map_duplicate_pad:** expand the destination stacked-pad
  notation. Within a map, two distinct source pins may not name
  the same destination unless they share a declared jumper group.
  One source pin may legitimately map to multiple pads. Report
  each conflicting mapping. These first two checks need no footprint
  lookup and visit a reused screen once.
- **pin_map_bad_pad:** for every associated footprint with a bound
  map, expand each destination and check membership in the footprint's
  pad-number set. Skip an unavailable or empty pad list. Report
  each missing pad at the symbol, naming the map and footprint.
- **pin_map_unmapped_pin:** for an instance with an associated
  footprint system, assigned footprint and active connected pin,
  determine its effective mapping given the instance/variant mapping
  override and the chosen footprint. A pin which cannot map to any
  pad, including by identity-number fallback, fails. Skip unresolved
  footprint or empty pad sets. Report at the pin anchor.
- **lib_symbol_issues:** for symbols with cached definitions,
  resolve their library nickname and item using the configured
  symbol library table. Missing/disabled library, unavailable
  library or missing item reports a warning, one reason at a time.
- **lib_symbol_mismatch:** flatten the current library definition
  and compare it with the cached definition, using the configured
  symbol-parity comparison flags. UUID and library identity are ignored, as is exclude_from_sim.
  See the detailed parity rules below for unit/body-style matching. Missing/extra
  fields, field text, visibility, style/size/position, pin visibility
  and alternate functions, assembly flags and other parity options
  control the corresponding comparison. If a cached symbol has
  duplicate pins and does not declare them jumpers, defer mismatch
  reporting to the duplicate pin check. A missing library prevents
  this comparison. Library results are reused for repeated screens
  but markers use the individual instance context. In KiCad 11 a change to a library pin's
  `number_display` or `stack_icon_on_name` is compared even if the pin's current
  number does not form a stack. A change confined to the line endings of a graphic
  shape does not trigger this check. This covers the ending style, dimensions and stroke.
- **footprint_link_issues:** for each nonempty resolved assigned
  footprint, require a syntactically valid library ID, then an
  existing enabled library and an item in it. The footprint
  library resolver must be available.
- **footprint_filter:** if symbol filters exist, compare the
  lowercase assigned footprint item name against every filter's
  lowercase wildcard pattern. A filter containing a colon uses
  the entire library ID instead. One matching filter is sufficient;
  otherwise mark the symbol.
- **simulation_model_issue:** construct each applicable symbol's
  resolved simulation model with project/variant context and
  simulator-library resolution. If it reports any diagnostic,
  produce one finding for the symbol containing the collected
  messages. This requires a simulation model implementation. For a
  checker without one, leave the check unrun (its default severity is
  ignore) and report that enabling it requires simulation context. The
  native pass skips virtual references beginning with `#` and symbols
  excluded from simulation, including inherited sheet exclusion. It
  captures the active instance reference, Value and resolved `Sim.*`
  fields, active pin numbers for device inference, and all library pin
  numbers for model construction. It infers applicable RLC and VI models
  when unspecified and permits raw-model fallback. It reports model
  construction and external-library resolution diagnostics, not a
  simulation run. For example, missing `Sim.Name` and missing named
  library models can be errors. See [SPICE Netlist Export](SPICE%20Netlist%20Export.md) for the
  model field grammar, inference and library resolution. The complete
  simulator validation catalogue remains model-specific.
- **variant_symbol_invalid / variant_symbol_incompatible:** test
  every declared symbol override of every instance, including
  inactive variants. Ignore a self-reference to the base library
  ID. Resolve and flatten the alternate; an unavailable definition
  reports invalid. Compare with the cached base where available.
  The candidate must have at least the base's unit count and, when
  applicable, at least its body-style count. Match pins by the exact
  number, unit and body-style triple, preferring unmatched candidates
  with equal position and type, then equal position, then any matching
  triple. Treat inherited electrical type as unspecified. Report
  missing, extra, displaced or type-mismatched pins
  at the placed symbol position, with count findings as described below.
  Do not check alternate graphical artwork for equality.

### Variant override compatibility

The base is the placed symbol's cached library definition, not the
current external copy of its base library symbol. Resolve the alternate
from the library table and flatten it. Iterate all overrides held by
each sheet instance, including inactive variants. Skip a self-reference
to the base library ID. If the alternate fails to load (including a
library I/O error), emit one `variant_symbol_invalid` finding for that
override, with the English message:

`Variant 'VARIANT': symbol 'LIBRARY-ID' not found in libraries`

The reason is deliberately the same for missing library, missing item
and load failure. No further comparison is made for that override. A
missing cached base does not prevent the alternate lookup, but skips
compatibility testing after a successful lookup.

Compare the full library pin collections, including hidden pins and all
units and body styles. Unit and style numbers in the matching triple
are literal; zero is **not** a wildcard. Pin numbers are exact strings,
including stacked notation. The position is the library-local electrical
anchor, compared exactly after conversion to schematic coordinate
precision (100 nm). Pin orientation, pin length, graphical pin shape,
name, visibility and other presentation do not participate. An inherited
(unset internal pin type) on a library pin resolves to unspecified;
there is no separate `inherit` electrical-type keyword in an ordinary
library pin record.

The unit count is at least one. The body-style count is two if the
symbol declares (or historically infers) De Morgan styles; otherwise
it is the larger of one and the length of the declared body-style name
list. Named styles are not added to the De Morgan count, and the normal
style is already included in a named list. Compare style counts only
when the base has more than one style. An alternate may have more
units or styles, but its additional pins are still subject to the
extra-pin check.

Process base pins in the definition's pin collection order. For each,
choose the first unused alternate pin with the exact triple, equal
position and equal effective type; failing that, the first unused
matching triple and position; failing that, the first unused matching
triple. A matched alternate cannot satisfy another base pin.
Report every individual incompatibility, in the following order:
unit-count failure, body-style-count failure, the base-pin findings
(position before type if both differ), and finally unmatched alternate
pins. These are the complete compatibility categories. Their English
message details are:

| Finding | Message detail |
| --- | --- |
| Too few units | `Candidate has C unit(s), base requires B` |
| Too few styles | `Candidate has C body style(s), base requires B` |
| Missing pin | `Unit U, body style S: pin 'N' not found in candidate` |
| Displaced pin | `Unit U, body style S: pin 'N' position mismatch (BX,BY) vs (CX,CY)` |
| Type mismatch | `Unit U, body style S: pin 'N' type mismatch ('BASE-TYPE' vs 'CANDIDATE-TYPE')` |
| Extra pin | `Unit U, body style S: candidate has extra pin 'N'` |

Positions in the message are signed integers in 100 nm units, with
Y increasing down in the native model (negate library file Y).
Types in this message are canonical lowercase keywords: `input`,
`output`, `bidirectional`, `tri_state`, `passive`, `free`, `unspecified`,
`power_in`, `power_out`, `open_collector`, `open_emitter`, `no_connect`.
Each compatibility detail is prefixed with
`Variant 'VARIANT', alternate 'LIBRARY-ID': ` and produces its own
`variant_symbol_incompatible` finding. Thus a single pin can give two
findings, and an override can give many. Both check types mark the
placed symbol's anchor and name its UUID alone, with both the specific
and main-item sheet paths set to its instance. Their default severities
are error and warning respectively. Results of the same check for that
symbol on that instance share an exclusion identity, as neither the
variant name nor individual pin details is part of the marker key.

### Footprint lookups and pin mapping

The `footprint_link_issues` test first skips an empty resolved Footprint
field. The identifier parser splits at the first colon into nickname
and item. A bare item name, such as `R_0603`, parses with an empty
nickname and subsequently fails the library lookup; it is not rejected
solely for the absent colon. The native preliminary parse repairs the
following illegal characters in the item part to underscores: `<`, `>`,
`"`, backslash, colon, tab, LF and CR. The subsequent footprint backend
lookup parses the original identifier without repair, so malformed
identifiers need not produce the syntax-error message. Slash, percent,
dollar, spaces and brace tokens are legal in an item identity even if
not all are suitable for a native library filename. The nickname is
checked for a colon; splitting at the first colon already removes it
from the nickname. An empty item part is accepted by the parser and
fails lookup if no corresponding footprint exists. As a result, the
preliminary parse with repair enabled accepts any ordinary nonempty
field string; its syntax-error branch is effectively unreachable. The
message is retained here for completeness, not as an additional
strict identifier-validation rule.

The English messages in the preliminary parse and subsequent lookup are:

| Failure | Message |
| --- | --- |
| Preliminary ID parse fails | `'ID' is not a valid footprint identifier` |
| Library unavailable | `The current configuration does not include the footprint library 'NICKNAME'` |
| Library disabled | `The footprint library 'NICKNAME' is not enabled in the current configuration` |
| Missing footprint | `Footprint 'ITEM' not found in library 'NICKNAME'` |

Use the original field text for ID and the preliminarily parsed nickname
and item strings for the other messages. The check reports one reason
per placement/instance, at the placed symbol, with main and specific
sheet paths. The library lookup distinguishes an available disabled
library from an unavailable library. It has no separate missing-file
message. If the library cannot be loaded or enumerated, for example
because its native directory is absent, its URI has unresolved
variables, or no supported backend can load it, use the unavailable
library message. A non-KiCad backend can work if the application
implements it. The native KiCad footprint-existence check on an available
library only tests the existence of `ITEM.kicad_mod` on the filesystem,
including the filesystem's case rules. It does not open or validate
the requested file at that stage. An unreadable or malformed file can
therefore cause the entire library enumeration to fail, or pass the
existence test if the library is otherwise available. It is not
automatically a missing-footprint finding.

The footprint messages use the parsed nickname and item strings without
shared brace-escape decoding. This differs from the symbol-library
messages.

The pad-number set of a resolved footprint is the distinct nonempty
stored pad-number strings of all pads, regardless of plating, pad
shape, layers or repeated pad numbers. Unnumbered pads are omitted.
The `pin_map_bad_pad` diagnostic is emitted for each expanded destination
pad absent from this set, with the message:

`Pin map 'MAP' references pad 'PAD' not present on footprint 'LIBRARY-ID'`

It names the placed symbol, at its anchor, with no instance paths.
An unavailable footprint or empty pad set skips the check. A map is
checked for each associated footprint that binds it, not just the one
currently assigned to the instance.

`pin_map_unmapped_pin` applies only when the symbol's effective
associated-footprint list is nonempty (the associated footprint system),
and its instance has a nonempty, parseable resolved footprint. This
need not be one of the associated IDs. Select the map for that footprint
using the override semantics in [Schematic File Format](Schematic%20File%20Format.md#pin-map-overrides).
An explicit map entry or sparse edit is sufficient for this check,
even if it references a nonexistent pad. Bad library-map destinations
are checked separately by `pin_map_bad_pad`.

For each active pin in the selected unit/body style which lacks an
explicit mapping, require a published connectivity island. Skip a
pin whose dangling flag is set, except electrical `no_connect` and
`free` pins, which bypass that skip. This checks geometric dangling
state rather than whether the final net has a driver or another named
pin. An ordinary pin starts dangling. Clear that state if its electrical
anchor contacts an active pin of another symbol (visible or hidden),
a local/global/hierarchical
or directive label, a sheet pin, a no-connect flag, a junction, or
a wire (including the interior of a segment under the normal
connectivity containment rule). Hidden implicit power pins participate
when active. Pins from an unselected unit or body style do not supply
contacts; shared unit/style-zero pins participate in every applicable
selection. A power pin's implicit remote net connection alone is not
a geometric contact at the tested anchor. A pin of its own symbol, a bus line,
a bus entry or ordinary artwork does not close it. This is a contact
test, independent of whether that contact propagates a net name.
Electrical `no_connect` and `free` pins have no dangling state from
the outset. If the footprint pad set is nonempty, identity mapping succeeds
when it contains the exact stored pin number, or at least one of the
logical numbers obtained by valid stacked-pin expansion. A full match
of every stacked pin number is not required. An invalid stacked pin
notation may still succeed by exact string identity. Otherwise report:

`Pin 'PIN' is connected but maps to no pad on footprint 'LIBRARY-ID'`

The result names the placed pin at its anchor and has specific and
main-item sheet paths. The active variant's mapping is used; inactive
variant overrides are not independently checked by this pass.

### Symbol library parity

`lib_symbol_mismatch` compares the schematic's embedded library definition
with the current definition found through the placed symbol's library
identifier. It is not a comparison of the instance's edited fields,
position, rotation, selected body style or selected unit with the library.
The external definition is flattened before comparison. Normal schematic
caches already contain the effective definition. See [Symbol File Format](Symbol%20File%20Format.md)
for inheritance and [Library Table File Format](Library%20Table%20File%20Format.md)
for library URI resolution, including the stock library directory.

Compare the in-memory values obtained after normal syntax migration and
defaulting for each input's format version. Do not compare file version,
producer, raw S-expressions, or whether an equal value was explicitly
written. An unknown preserved member does not itself constitute a
parity difference. There is no general geometry tolerance or rounding
based on the board's manufacturing settings. Use schematic coordinate
precision (100 nm, nearest, halves away from zero).

The following are the content comparisons of the current engine.

- Symbol attributes: power-symbol kind, number of units, footprint
  filter list, pin maps, associated footprints, keywords, pin-name
  offset, unit-lock state, unit display names and body-style names.
  Lists of footprint filters and associated footprints and pin-map
  collections compare by their stored model order. A difference in
  the duplicate-pin jumper flag alone is not a parity difference.
- The `ki_locked` property records the compared unit lock; the
  legacy `ki_description` property contributes to the mandatory
  Description field. Other unrecognized `ki_` properties are user
  fields. The reserved keyword and filter properties contribute to
  the corresponding symbol attributes.
- Pin-name and pin-number visibility at symbol level are compared
  only when `pin_name_number_visibilities` is enabled. The four
  assembly switches in `schematic.compare_symbols` enable comparison
  of the respective exclusion/DNP flags. The simulation-exclusion
  flag is always ignored. Native library S-expressions have no DNP
  member; `dnp_flags` therefore has no effect on ordinary file-based
  library comparisons.
- Graphics: collect symbol shape objects (line/polyline, polygon,
  rectangle, circle, arc, curve and supported ellipse shapes). Compare
  sorted unique shapes, disregarding record order. Text and text boxes
  inside a library body, images, embedded resources and other drawing
  kinds are not members of this shape comparison. Sort by unit and
  body style, privacy, shape position and shape content, without UUID.
  Compare the corresponding ordered shapes with unit/body-style
  identifiers ignored; the number of distinct shapes must match.
- Pins: match by exact pin-number string and compatible unit and body
  style. Unit 0 and style 0 are wildcards on either side, otherwise
  their numbers must match. Take the first matching pin in the
  definition's pin collection, and require a match in both directions.
  Compare privacy, number, position, length, orientation, shape,
  electrical type, number text size and name text size. The current
  library-pin content comparison does not compare the primary pin
  name itself. Compare pin hidden state only when the visibility
  switch is enabled. When alternate-function comparison is enabled,
  compare the alternate definitions by name and their electrical
  types and shapes (the name-keyed collection, not its file order).
- Fields: match mandatory fields by their semantic field identifier
  (Reference, Value, etc.), and other fields by exact case-sensitive
  name. Ignore field order. The mandatory fields are present even when
  absent from the file, with their normal defaults as documented in
  [Symbol File Format](Symbol%20File%20Format.md#fields-and-ordinary-properties).
  Always compare privacy. Compare stored
  text when `field_texts` is enabled, except for Reference text.
  `field_visibilities` enables both visibility and name-shown flags.
  `field_positions` enables exact position comparison. The
  `field_styles` switch compares font identity, size, pen width, angle,
  line spacing, horizontal and vertical justification, italic, bold,
  underline, colour, mirrored/multiline and upright flags. These are
  parsed text attributes, including defaults. No tolerance is used
  for their coordinates or numeric attributes. Field angle is part
  of `field_styles`, not `field_positions`. Underline, keep-upright
  and multiline are underlying attributes with no symbol-file
  syntax, so native file-loaded fields use their fixed defaults.

There is a directional detail in the current parity call: the external
flattened definition is the first operand and the embedded definition
is the second. Consequently `extra_fields` controls a field present
in the external definition alone, and `missing_fields` controls a
field present in the embedded definition alone. This follows the
current native call's direction even though the option names suggest
the opposite interpretation. Both switches affect missing counterparts
only, not the comparison of fields found in both definitions.

The graphic position (start point, centre for arcs/ellipses, first
vertex for polygons) and its privacy flag are compared exactly. The
shape-content comparison allows a difference of at most two schematic
coordinate units (0.0002 mm) per coordinate component of start/end,
arc midpoint, Bézier control points and stored approximating points,
polygon vertices, ellipse centre and radii, and stroke width. It
allows two tenths of a degree for ellipse rotation and ellipse-arc
endpoint angles, after conversion to tenths of a degree. Rectangle
corner radius, shape kind, stroke style, fill kind and relevant
point/vertex counts compare exactly. A present stroke without
width defaults to 0.1524 mm, an omitted stroke or explicit width
zero has stored width zero. Compare the stored widths. Stroke and fill colours are not
compared by this graphic-content test. Polygon vertices compare in
sequence, so cyclic shifts or reversed contours are not generally
interchangeable. Curves are compared by their model data rather than
by filled area or visual coincidence. The same content comparator
also defines the ordering and equivalence used to collect distinct
shapes. Do not use a separate floating-point global epsilon.

The ignored unit identifiers are the nested body unit and body-style
numbers on individual graphics and pins during the final content
comparison, not the overall count of units or their display names.
They still participate in graphic sorting and pin matching as above.

Emit at most one `lib_symbol_mismatch` finding per placed symbol per
sheet instance if any tested content differs. Multiple placements of
the same cached definition each receive a marker. Reused sheet files
can share the lookup result, but each sheet instance receives its
own finding. Its position is the placed symbol's anchor, the sole
item UUID is that placed symbol's, and both sheet-specific and main
item paths identify the instance. No auxiliary item is included.
The English message is `Symbol 'ITEM' doesn't match copy in library
'NICKNAME'` using the decoded library item and nickname. The configured
severity of `lib_symbol_mismatch` applies (warning by default).

For `lib_symbol_issues`, the English messages, in the order of the
lookup stages, are:

| Failure | Message |
| --- | --- |
| Nickname absent from the effective table, or disabled row | `The current configuration does not include the symbol library 'NICKNAME'` |
| Row exists but its library is unavailable | `The symbol library 'NICKNAME' was not found at 'URI'` |
| Loaded library lacks the requested symbol | `Symbol 'ITEM' not found in symbol library 'NICKNAME'` |

The URI in the second message has its variables expanded, but is not
necessarily made absolute. The nickname and item are decoded for display using the shared brace
escapes (`{slash}`, `{dblquote}`, `{quote}`, `{lt}`, `{gt}`,
`{backslash}`, `{bar}`, `{comma}`, `{colon}`, `{space}`, `{dollar}`,
`{tab}`, `{return}`, and `{brace}`). Unknown brace tokens remain
literal; the braces of `${...}`, `~{...}`, `^{...}` and `_{...}`
markup are preserved, with their contents decoded recursively.
An unqualified identifier such as `R` has an empty nickname and normally
fails the first lookup stage, producing the same message with `''`.
Each failing stage prevents subsequent lookup stages. These findings
name the placed symbol at its anchor and carry both its specific and
main-item sheet paths, like mismatch findings.

If the embedded definition is unavailable, neither library-issue nor
parity checking runs for that placement. If the external symbol cannot
be loaded, report the appropriate `lib_symbol_issues` reason when
that check is enabled, and skip parity. If the cached symbol has
clashing logical pin numbers and does not declare duplicate numbers
as jumpers, suppress the mismatch result. Expand stacked pin notation
for this test, falling back to the stored number if invalid; a pair
clashes when it has the same logical number in the same body style
(or either style is 0), even across different units.

## Exclusions and reports

ERC markers are derived, not persisted schematic drawing items.
The project stores exclusions as a set of marker identities
and optional comments. A marker can identify a sheet instance
separately from the schematic item's UUID, since the same UUID
occurs on multiple instances of a file. Preserve the marker's
ordered main and auxiliary item identities, position, and sheet
paths; do not canonicalize a pair by sorting its UUIDs when the
check identifies distinct roles. If a finding was originally
sheet-independent, do not manufacture a sheet-specific path.
Field and library-text assertions can identify the owning symbol
and the text used to locate its child instead of a persistent
field UUID.

In current project schema the exclusion is an object containing
`marker` and optional `comment`. The marker holds an
`error_type` enum spelling from the table, a position vector in
nanometres (schematic coordinate resolution is 100 nm), an ordered
array of item UUID records, and optional sheet_specific_path, main_item_sheet_path,
aux_item_sheet_path and child references. See
[Project File Format](Project%20File%20Format.md#erc).
The corresponding JSON shape is illustrated below. Integer 64-bit
coordinates use decimal strings in the native JSON writer.

```json
{
  "marker": {
    "error_type": "ERCET_PIN_NOT_CONNECTED",
    "position": {"x_nm": "25400000", "y_nm": "12700000"},
    "items": [
      {"value": "11111111-1111-4111-8111-111111111111"}
    ],
    "sheet_specific_path": {
      "path": [{"value": "22222222-2222-4222-8222-222222222222"}]
    },
    "main_item_sheet_path": {
      "path": [{"value": "22222222-2222-4222-8222-222222222222"}]
    }
  },
  "comment": "Intentional"
}
```

Each path is an ordered array of UUID records, including the root
UUID. An optional path_human_readable is ignored for exclusion
identity. A child reference has the form
`"child": {"text_value": "TEXT"}`. The comment is not part of the
marker's identity. Markers with different error types, coordinates,
ordered item identities or sheet paths may be distinct exclusions.

Legacy marker strings have five pipe-separated components
(rule identifier, X, Y, main UUID, auxiliary UUID) or eight
components adding the specific, main and auxiliary sheet paths.
Legacy X and Y are schematic internal units, not nanometres.
For generic/assertion/unresolved-text child exclusions the auxiliary
component can instead be the child's text. Preserve unknown or
unavailable exclusions. Restore exclusions after a new run so that
current matching markers are marked excluded.

A report selects errors, warnings and optionally exclusions.
Ignored tests are normally not executed, and report filtering does
not alter graph construction. The text report contains a dated
header, included severities, then a section per sheet in
page-number order, findings, total/error/warning counts and a
list of ignored checks. The JSON report contains source, date,
version, coordinate_units, included_severities and per-sheet
path, uuid_path and violations. Use the ERC v1 schema identifier
`https://schemas.kicad.org/erc.v1.json`. Each report finding
contains the rule identifier, descriptive message, severity and
its involved item descriptions, UUIDs where available and
positions in the requested mm, inch or mil units.

The native report groups by a finding's main-item sheet path,
then its specific sheet path if present, otherwise the first
sheet in the hierarchy. The marker provider stable-sorts by
descending severity (errors before warnings); within a severity
and sheet it retains its marker traversal order. Do not promise a stable global
ordering by rule name, UUID or distance. An independent checker
may publish deterministic ordering of otherwise unspecified
findings. Native UI and CLI can differ in annotation preflight,
library context, cleanup, and severity filters.

## Detailed marker and instance semantics

The connection grid is `schematic.connection_grid_size` in the project
`.kicad_pro`, expressed as a real number of mils (default 50). Convert
to schematic units by rounding to the nearest 100 nm, then validate
the rounded value against 25 to 10000 mil inclusive. Missing, nonnumeric
and out-of-range values use 50 mil. Apply the modulo test relative to
coordinate zero. A portable checker may additionally warn about an
invalid setting. The fallback describes effective ERC settings,
including the native application's permissive loading. A strict project
reader may reject a nonnumeric JSON type, as for other typed settings.
A lenient reader that treats such a value as absent uses the same 50 mil
default. Numeric values outside the range are valid file data, but use
the default when evaluated.
Connectivity comparisons use the coordinate rounding specified in
[Schematic Connectivity](Schematic%20Connectivity.md#geometric-connectivity).

Legacy exclusion identifiers are the settings keys (for example
`pin_not_connected`), not protobuf enum names. A legacy path is a
slash-prefixed sequence of UUIDs including the root, without a trailing
slash. The parser ignores empty path components. An exclusion's child
`text_value` is the actual stored text, including for a field (its value,
not its name). The parent UUID precedes the child UUID in the serialized
item array when this special encoding applies. The child UUID is a
runtime identity for the particular field or text, and may change on
reload. Field assertions use that identity; ordinary unresolved-variable
findings on fields instead name the owning item, at the field position,
without a child reference. On exclusion restore, look up the child by
its stored text among the parent's children (last matching child wins).
For a symbol with no matching placed child, also search its library
text children excluding library fields. The transient UUID is not a
substitute for the text lookup. In the current ERC pass, assertions and
unresolved-variable findings from library graphics name the placed
symbol itself, so those markers do not require a child reference.
Pin markers identify the
placed schematic pin UUID, not the library pin UUID or symbol UUID.

Ordinary ERC marker creation limits its witnesses to four. Floating wires
list the first four eligible wire/entry UUIDs in ascending UUID order,
which is also the published island item order. A label
crossing wires lists the representative label first, then up to three
line UUIDs ascending. Four-way junctions list representative pin UUIDs
ascending, then line UUIDs ascending, truncated to four. Electrical
no-connect pin groups list up to three offending pin UUIDs ascending,
then other contact UUIDs ascending to fill the four slots, reserving at
least one slot for the other contact. A flag conflict lists the selected
pin followed by the flag, or the flag alone if no pin was selected.
The text and JSON reports expose only the first two resolvable slots.

For the current engine, the first-instance-per-screen-and-driver rule
applies to `multiple_net_names`, `unconnected_wire_endpoint`,
`bus_to_net_conflict`, `bus_to_bus_conflict`, `net_not_bus_member`,
flag-based `no_connect_connected` and `no_connect_dangling`,
`pin_not_connected` (ordinary pin analysis), and scalar `label_dangling`
and `isolated_pin_label`. The separate hierarchical-label/sheet-pin,
directive-label, electrical no-connect pin and floating-wire tests do
not use this filter. Neither do `wired_implicit_power`,
`stacked_pin_name`, `field_name_whitespace`, `empty_label_name` or
`four_way_junction`, which run by instance. Only off-grid geometry of
these document checks is reduced to the first instance of each screen.

Sheet specificity and explicit item paths are separate properties. The
three map-definition checks `pin_map_stale_pin`, `pin_map_duplicate_pad`
and `pin_map_bad_pad` create screen markers without instance paths.
The root hierarchical-label `pin_not_connected` marker likewise has
neither a specific path nor item paths. The graphical annotation
preflight also creates markers without these paths. Most other current-engine
checks identify the instance, including off-grid markers on their first
instance. An auxiliary path is supplied only where the check explicitly
sets both item paths: duplicate sheet names, field-name whitespace,
multiple net names, similar-name and local/global conflicts, multi-unit
footprint/net conflicts, duplicate pin nets, and pin-compatibility
pairs. The paths may be equal. For geometric bus conflicts, crossing
labels, four-way junctions, floating wires and grouped electrical
no-connect contacts, there are no explicit item paths. A flag conflict,
ordinary unconnected pin, non-root hierarchy result and single global
label specify the main item's path only. The following additional
single-source checks explicitly set the main path: `pin_map_unmapped_pin`, `missing_unit`, `missing_input_pin`,
`missing_bidi_pin`, `missing_power_pin`, `pin_not_driven`,
`power_pin_not_driven`, `wired_implicit_power`, `ground_pin_not_ground`,
`stacked_pin_name`, `empty_label_name`, `empty_power_value`,
`endpoint_off_grid`, `undefined_netclass`, `unresolved_variable`,
`generic-warning`, `generic-error`, `lib_symbol_issues`,
`lib_symbol_mismatch`, `footprint_link_issues`, `footprint_filter`,
`simulation_model_issue`, `variant_symbol_invalid`, and
`variant_symbol_incompatible`. Worksheet text findings with no item
set only the specific path. Scalar and directive `label_dangling`,
`isolated_pin_label` and `unconnected_wire_endpoint` set only the
specific path. The main path is not automatically added simply because
a marker names an item.

Duplicate sheet name markers sit at the first sheet in the pair.
Similar-name markers are at the first (path text, UUID) witness.
Local/global name conflicts are at the global witness, which is first
in the item list.

## Further connectivity and pin-check details

For no-connect flags, the pin count is the sum of independent pin counts
of the final component, not just the flag's geometric island. A direct
flag contact with a hierarchical label or sheet pin at the flag position,
or with an electrical no-connect pin, is accepted. An island containing
a hierarchical label or sheet pin is also accepted if it contains no
ordinary pin witness, local/global label or directive label. Power flags
in these checks specifically mean power-output pins of local or global
power symbols. Other power symbols are not exempt merely by being power
symbols. No-connect flags may close an ordinary wire endpoint.

An otherwise isolated ordinary pin can be excused by a driver candidate
of hierarchical-label priority or higher on the final component, provided
it is not a power flag and is not the same pin or equivalent pin group
in the same instance. Membership in a different island is not a separate
requirement. For floating wires the literal criterion is that the final
component has no winning claim; there is no separate pin-count test.
A sheet pin can supply such a claim.

For scalar label checks, count independent ordinary pin groups, each
sheet pin, distinct non-root hierarchical port names per instance and
external sheet-scoped bus-slot names. Other labels do not by themselves
increment the count. Power-symbol pins count in the separate pin totals
used to identify orphan local labels, even when they do not contribute
to the independent ordinary pin count. The count is over the final
component. A local label without local pins is excused as hierarchy
routing when its instance has more than one hierarchical port witness,
or at least one if the net is a bus member.

`multiple_net_names` applies to bus islands as well as scalar islands.
Compare the encoded claim names (as used by the naming engine), not the
final component's qualified name or a manually stripped display name.
A bus having no resolved member slots does not waive an entry conflict:
a qualifying driven scalar signal is still not a member. Four-way
junctions count line ends and symbol contacts only, not bus-entry ends.
Directive attachment uses the connection graph's rule-area edge test;
use 5 schematic internal units (0.0005 mm), as in connectivity.

The pin matrix is indexed directionally by the first and second pins in
the sorted pair, with no maximum of the two directional entries. Values
0, 1, 2 and 3 mean OK, warning, pin-pair error and unconnected,
respectively; a non-OK value other than warning is classified as an
error by the pair checker. A committed net chain is one explicitly
stored by the user as a schematic net-chain record and resolved to its
member nets, rather than an inferred possible chain. Missing-unit
classification includes pins from all body styles (including shared
pins) of every absent unit. The unit names are the definition's display
names without a reference prefix. The annotation preflight stops at the
first unannotated or out-of-range unit in its initial scan, but still
checks all adjacent same-reference entries for duplicate references and
unit-value mismatches. The ordinary ERC sequence subsequently runs,
including the separate unit-footprint comparison.

For similar-name comparison, the splitter finds the last digit and
considers everything after it the units suffix. Scanning backwards
through the numeric portion accepts digits and decimal point or comma,
and at most one valid SI infix if its combination with the units is valid.
The infix becomes a decimal point and is also prepended to the suffix.
The remaining leading text is the prefix. The normalized comparison
concatenates the three parts after the plus/micro/case transformations
specified above. It does not numerically evaluate the value or convert
units. For `3V3` the split is prefix `3V`, number `3`, suffix empty,
so the key is `3v3`. For `+3.3V` the split is `+`, `3.3`, `V`,
so the key is `3.3v`. They do not compare equal. Valid infix
characters are `p n µ μ u m L R F k K M G T`, case sensitive;
the trailing units following the infix must be empty or one of
`F Hz W V A H` ignoring case after trimming. Include hierarchical labels and implicit hidden power pins
whose effective name is available. Include each instance/item even if
another item has the same spelling; identical spellings are skipped only
when deciding whether to report a pair.

`undefined_netclass` evaluates stored `Netclass` fields on any captured
owner that has one, including symbols, not just labels. A net-chain
class member is not such a field and is not checked by this pass. With
no project class definitions available, use Default as the built-in
class and treat other names as undefined if running that check.

Only an unescaped `${...}` remaining in shown text is an unresolved
variable; a rendered `<Unresolved: …>` marker alone does not qualify.
An assertion immediately preceded by a backslash is inert.
Assertions in schematic text are extracted from raw stored text, with
the message extending to the first closing brace. The message is not
expanded. All warning assertions precede all error assertions within a
text item. Ignoring `unresolved_variable` disables the assertion pass
entirely.

## ERC report file layout

The text report is UTF-8, with the following structure (the rule
description of an ERC finding is normally empty, leaving a leading
semicolon on its severity line):

```text
ERC report (DATE, Encoding UTF8)
Report includes: Errors, Warnings

***** Sheet /
[pin_not_connected]: Pin not connected
    ; error
    @(25.40 mm, 12.70 mm): ITEM DESCRIPTION

 ** ERC messages: 1  Errors 1  Warnings 0

 ** Ignored checks:
    - None
```

`DATE` is the current ISO date/time. The severity line has four leading
spaces and the optional rule description, semicolon, space, and severity.
Each of the main and auxiliary resolvable items gets its own line, using
its position (not the marker position), in the requested units, and its
schematic item description. In the current schematic report formatter,
mm uses three fractional digits, dropping one trailing zero (e.g.
`25.40 mm` or `0.123 mm`); inches use three fractional digits (` in`),
and mils use zero fractional digits (` mils`). If a nonzero value
would format as zero, scientific notation with three fractional digits
is used instead. The report uses a decimal point. Exclusions append ` (excluded)` to the
severity and add a comment line with four leading spaces when the
comment is nonempty.
The counts cover the included results, counting exclusions at their
original severity. The precision stated here is that of the current
schematic formatter; reports produced by other versions may have
different decimal presentation. The ignored checks list displays the registered
check descriptions in settings order, or `None`.

The JSON report is an object with `$schema` (`https://schemas.kicad.org/erc.v1.json`),
`source` (schematic basename), `date`, `kicad_version` (major.minor.patch),
`coordinate_units` (`mm`, `in` or `mils`), `included_severities` (array of `error`, `warning`,
`exclusion` in that order when selected), `sheets` and `ignored_checks`.
A native report identifies its actual KiCad version. An independent
writer can use its own version as a documented compatibility convention.
Each sheet object has `uuid_path` (slash-prefixed UUID path including
the root, without trailing slash), `path` (human-readable path), and
`violations` (array). Each violation has `type` (settings key),
`description` (message), `severity`, and `items` (array of objects holding
`uuid`, `description`, and `pos` with numeric `x` and `y` in report units).
JSON positions are converted to the chosen unit without applying the
text report's decimal rounding. Write sufficient precision to preserve
the converted value.
Only excluded violations have `excluded: true` and `comment` (possibly
empty). There is no marker position or rule-description field in this
schema. `ignored_checks` is an array of objects with `key` and
`description`. Empty arrays are retained. Text uses page-number order;
JSON uses the hierarchy's traversal order. The native writer pretty
prints JSON with four spaces and ends it with a newline.

The global symbol library table is `sym-lib-table` in KiCad's versioned
user configuration directory (`10.0` for KiCad 10.0). The usual paths
are `~/Library/Preferences/kicad/10.0` on macOS,
`~/.config/kicad/10.0` on Linux (subject to XDG configuration), and
`%APPDATA%\kicad\10.0` on Windows. `KICAD_CONFIG_HOME`, when set,
replaces the configuration base, with the major.minor directory still
appended. The project-local `sym-lib-table` is in the project directory.

### Item descriptions in reports

Descriptions are human-readable display strings, translated by the
application. They are not stable identifiers. For native English output,
common forms are listed below. Use the instance associated with each
item to resolve its reference and displayed text.

| Item | English description |
| --- | --- |
| Placed symbol | `Symbol REF [LIBRARY-ITEM]` (without the library nickname) |
| Placed pin | `Symbol REF Pin NUMBER [NAME, TYPE, SHAPE]`; `Hidden pin` for a hidden pin; omit `NAME, ` when empty |
| Wire or bus | `Wire, length LENGTH` or `Bus, length LENGTH`; prefix `Vertical ` or `Horizontal ` for axis-aligned lines (vertical tested first) |
| Local label | `Label 'TEXT'` |
| Global label | `Global Label 'TEXT'` |
| Hierarchical label | `Hierarchical Label 'TEXT'` |
| Sheet | `Hierarchical Sheet 'NAME'` |
| Sheet pin | `Hierarchical Sheet Pin 'TEXT'` |
| Wire-to-bus entry | `Bus to wire entry` |
| Bus-to-bus entry | `Bus to bus entry` |
| No-connect flag | `No Connect` |
| Junction | `Junction` |
| Field | `Field NAME 'TEXT'` or `Field NAME (empty)` |
| Directive label | `Directive Label`, or `Directive Label [NAME TEXT]` for its first field (`NAME (empty)` if empty) |
| Text | `Graphic Text 'TEXT'` |
| Text box | `Text box 'TEXT'` |
| Arc | `Arc, radius LENGTH` |
| Circle | `Circle, radius LENGTH` |
| Rectangle | `Rectangle, width LENGTH height LENGTH` (absolute extent) |
| Line graphic | `Line, length LENGTH` |
| Polyline | `Polyline, N points` (first outline point count, zero for empty) |
| Bézier | `Bezier Curve, N points` (the generated approximation point count, including its endpoints) |
| Ellipse | `Ellipse, LENGTH x LENGTH` (major and minor radii) |
| Elliptical arc | `Elliptical Arc, LENGTH x LENGTH` (major and minor radii) |
| Image | `Image` |
| Table | `N Column Table` |
| Table cell | `Table Cell ADDR` (column A–Z modulo 26 and zero-based decimal row) |
| Rule area | `Schematic rule area` |
| Sheet field | Same `Field NAME 'TEXT'` form as any field |
| Worksheet text | No item description line (no schematic item UUID) |

The English pin-type names in matrix order are `Input`, `Output`,
`Bidirectional`, `Tri-state`, `Passive`, `Free`, `Unspecified`,
`Power input`, `Power output`, `Open collector`, `Open emitter`, and
`Unconnected`. The shape names are `Line`, `Inverted`, `Clock`,
`Inverted clock`, `Input low`, `Clock low`, `Output low`,
`Falling edge clock`, and `NonLogic`. Active pin alternates supply
the name, type and shape when applicable. `Hidden pin` replaces just
`Pin` in the placed-pin description, retaining `Symbol REF`. `REF`
is the instance reference without a unit suffix, even for multi-unit
symbols; power symbols use the same format. Pin names and references
are decoded for display. Text, label and field descriptions use the
full resolved display text, without menu ellipsis. Symbol descriptions
are the exception: the reference and library item name use the
application’s menu-text shortening routine. First decode the shared
brace escapes, then replace each LF, CR and tab with a space. If the
result is longer than 36 Unicode characters, retain its first 34
characters and append three ASCII periods. Apply this separately to
the reference and library item name. Native character counting follows
the application's Unicode string representation. On typical macOS
and Linux builds this counts Unicode code points, whereas a Windows
UTF-16 build may count surrogate code units. Combining marks count
separately from the base letter and grapheme-cluster boundaries are
not considered. For portable reports, count Unicode code points;
a native Windows report can differ for non-BMP characters.

For a Bézier, the reported N is the number of vertices in the native
polyline approximation of the cubic curve, including the start and
end vertices. Control points themselves are not the reported point
count. The normal schematic approximation error is 0.02 mm; output
vertices are rounded to 100 nm. Subdivision is adaptive, so N varies
with the geometry and the approximation algorithm. An independent
checker retaining exact curves may use its own equivalent descriptive
wording; the point count is not a marker identity.

Library graphic text uses the `Graphic Text 'TEXT'` description if
individually described, and a library text box uses `Text box 'TEXT'`.
The ordinary ERC text checks on library artwork identify the placed
symbol itself, however, so reports of those checks contain its symbol
description rather than an artwork text line.

Wire and shape `LENGTH`
values use the same report units and short-form number formatting as
item coordinates. Wire length is the Euclidean distance between its
endpoints.

An independent report may use its own clear item descriptions. Matching
exclusions and structured reports must use the machine-readable
identities rather than this wording. See
[Project File Format](Project%20File%20Format.md#schematic-common-data)
for `schematic.compare_symbols` and its defaults.

## Sheet suffix and team library checks

The following checks apply to the reviewed KiCad 11 revision. ERC JSON uses the severity key as the report type. The listed marker type is the `error_type` in project exclusions.

| Report type | Exclusion marker type | Report title | Marker items and position |
|---|---|---|---|
| `duplicate_sheet_suffix` | `ERCET_DUPLICATE_SHEET_SUFFIX` | Reused sheets have the same reference suffix | Main item is the colliding sheet symbol, auxiliary is the first use with that suffix. Place at the main sheet symbol's anchor on its parent page. Store both items' respective parent paths and make the marker specific to the main parent path. No separate message replaces the title. |
| `ref_suffix_mismatch` | `ERCET_REF_SUFFIX_MISMATCH` | Reference does not match its reused sheet | One symbol at its anchor. The marker and main item use that symbol's sheet-instance path. The detailed message is given below. |
| `lib_part_not_released` | `ERCET_LIB_PART_NOT_RELEASED` | Team library part is not released | One symbol at its anchor on the instance path being reported. The marker and main item are specific to that instance. |

`duplicate_sheet_suffix` runs when reused-sheet suffix annotation is enabled. Compare only instances of the same loaded schematic file. Use the entire resolved suffix, including ancestors. Two empty suffixes collide. Report each later use against the first use with that suffix, rather than against the immediately preceding use. Different files can share a suffix. Duplicate complete reference designators are checked separately.

`ref_suffix_mismatch` also runs only in suffix mode. For a stored instance reference flagged during load, report `Reference REF was saved without the suffix SUFFIX`. Here `REF` is the unmatched saved base. This diagnostic is about the missing tail, so it does not require a numeric base and it can apply to `#` references. A successful strip, a recognised package suffix, or an unannotated reference ending in `?` does not produce that diagnostic. Otherwise, for a later use of a reused file, report `Reference REF does not share the base of FIRST` when that symbol and its first use are annotated and their bases differ. This second case uses the effective references in the message. It excludes `#` references and copies selecting different units. It can apply with an empty suffix. Each item gets at most one of the two messages per instance.

For the shared-base comparison, the first use is the first instance of that loaded sheet file in KiCad's global page order. [Shared-base annotation](Schematic%20Annotation.md#sheet-reference-suffixes) uses the same hierarchy order. Numeric page numbers come first in numeric order. Other page numbers use natural order. Exact text breaks ties between different page strings with the same numeric or natural order.

Normal editor and command-line loading [repairs duplicate page strings](Schematic%20File%20Format.md#load-time-page-number-repair) across the entire hierarchy before this check. If two equal page claims also have the same depth-first position in different trees, the native UUID-path hash can decide which claim keeps its page during repair. For duplicates still present in memory, ERC's global sort uses the same page, position and hash keys. The writer's fallback reference has its own lexicographic UUID-path tie-break. An unannotated or missing reference on the first use prevents the shared-base comparison for that symbol.

`lib_part_not_released` needs team-library membership and a release listing with the published revisions, lifecycle and enough information to compare the placed symbol with released content. Design files and the `MDW_Part` identity alone cannot answer that question. An ordinary local library produces no finding. For an identified team library with no listing, emit one warning for the first affected symbol in that library with the message `Release state of symbols from library 'LIBRARY' was not checked, since no listing of it is available`. A checker with no team-library information should report the check unavailable without inferring state from a cached symbol.

When a listing is available, a part that is not checked in, has no release, differs from all releases, or matches a blocked or unpublished revision can produce `Symbol 'NAME' is not released as placed: STATUS`, with the release-state reason in `STATUS`. A revision flagged against new designs can separately produce `Symbol 'NAME' is placed from revision REVISION, which is not for new designs`. A usable published revision that merely has a newer release does not produce a finding. Suppress repeated warnings for annotated units sharing the same full reference and library ID. Unannotated symbols are reported individually.
