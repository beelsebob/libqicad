# KiCad netlist export

## Scope and inputs

See [Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md) for the
changes that forward and back annotation apply using editor-to-editor data.

A netlist is a derived export of a schematic hierarchy. It carries the
logical components, their pin connections and, for the native board
transfer, the metadata needed to assign footprints, classes, variants
and groups to a board. It is not a schematic file and does not preserve
its drawing geometry. Use [Schematic Connectivity](Schematic%20Connectivity.md)
to construct the electrical connectivity and [Schematic File Format](Schematic%20File%20Format.md)
for instance paths, symbols and variants. The export does not infer nets
from graphical shapes, text rendering, proximity of drawn strokes or
cached PCB copper.

The current export formats are:

| Job format | File extension | Representation |
| --- | --- | --- |
| `kicad` | `.net` | Native version-E S-expression, including board-transfer metadata |
| `xml` | `.xml` | Generic version-E XML intermediate netlist |
| `orcadpcb2` | `.net` | Legacy component-oriented OrCAD PCB II text |
| `cadstar` | `.frp` | CADSTAR full netlist |
| `pads` | `.asc` | PADS-PCB ASCII netlist |
| `allegro` | `.txt` | Allegro/Telesis netlist and separate device files |
| `spice` | `.cir` | Simulator circuit |
| `spicemodel` | `.cir` | Simulator subcircuit model |

The `sch_export_netlist` job selects a format with `format` (default
`kicad`). `variant_names` is a list of strings. The native job uses the
first chosen variant in its collection, except the sentinel `all`,
which leaves the current selection in place. Four SPICE job Boolean
settings are `spice.save_all_voltages`, `spice.save_all_currents`,
`spice.save_all_events`, and `spice.save_all_dissipations`, default false.
The command-line export invokes the ordinary SPICE exporter with the
simulation-command option. The configured output path defaults to the
schematic basename with the format-specific extension.

Load the hierarchy and project, including
[load-time page number repair](Schematic%20File%20Format.md#load-time-page-number-repair),
apply job text-variable overrides and the selected variant, and rebuild
connectivity before export. A missing
input or failed output is an error. The native CLI checks annotation
and duplicate sheet names and emits warnings if they are invalid, but
continues to export. A full ERC run is not a prerequisite. The editor
may prompt to correct annotation or duplicate sheet names before
export, so the GUI and CLI are not identical in their preflight.

## Shared component and connection selection

Use every sheet instance, including multiple uses of the same physical
child schematic. Resolve reference and unit separately for each
instance. References are base component references without the unit
suffix. A symbol whose reference begins with `#` is a virtual or power
symbol and does not become a component or terminal of the PCB-oriented
netlist, but its naming and connectivity effects still apply to the
net before filtering. A placement with no resolvable cached library
entry also does not become a component.

For the native and XML formats, process sheet instances in the
[global page-number hierarchy](Schematic%20File%20Format.md#plotting-and-page-semantics).
Equal-page siblings follow sheet-symbol X, Y and UUID order. Within each sheet, natural case-insensitive reference order
selects components (numeric parts compare numerically). Equal numeric runs do not use
a leading-zero count or textual tie-breaker. Thus `R01`, `R001`
and `R1` compare equal, as do their case variants. If references
compare equal, the lowest placement UUID represents the component and
other placements on the same sheet are retained as extra units. A
multi-unit reference already selected on another sheet is skipped.
The skip set uses exact, case-sensitive reference strings. It does not
suppress a single-unit reference repeated on different sheets, so both
components are emitted (and annotation preflight may warn). The
same-sheet selection uses the natural case-insensitive comparator for
both single- and multi-unit symbols. Global field and unit gathering
uses case-insensitive reference equality; node sorting and deduplication
use exact reference and pin-number strings. These are separate
comparisons, not one universal reference equivalence. The
first representative is therefore the first sheet in export hierarchy
order containing that reference, then the lowest UUID among same-sheet
units. A library part is recorded when a placement is accepted by this
selection, before the subsequent BOM or board exclusion filter, so the
libparts section can include a definition whose component was excluded.

Native board transfer exports base field values, base effective
pin mapping and variant deltas. The component selection test uses the
current variant's board-exclusion status (including enclosing sheets).
The node selection test uses the base export variant's board-exclusion
status. This distinction is observable for variant-specific board
exclusion. DNP and BOM/simulation exclusion do not alone remove a
component from board transfer. Generic XML uses the selected active
variant's resolved fields, and does not filter components or nodes
merely for board/BOM/simulation exclusions. A BOM-oriented XML export
instead removes components/nodes excluded from BOM, including enclosing
sheets, in the active variant.

Library symbols and active pin positions come from the schematic cache.
A library table is used for library metadata and alternate symbol
resolution but does not replace the embedded base definition during
ordinary export. Repeated instances of a unit share logical reference
names only as dictated by instance annotation and connectivity.

### Pin-to-pad mapping

The electrical net belongs to the schematic pin before mapping. For
PCB-oriented export, choose the effective pad mapping from the placed
symbol or active variant (base for native board transfer), see
[Pin map overrides](Schematic%20File%20Format.md#pin-map-overrides).
A named map, sparse edit and identity fallback follow those rules.
When the assigned footprint can be loaded and has a nonempty pad-number
set, an unmapped pin contributes no nodes. A mapping entry wins even
if its destination does not exist in the footprint. Without a usable
pad list, an absent mapping assumes identity with the schematic pin
number. Expand stacked notation on the mapped number, giving one
terminal for each resulting pad number. Identity fallback tests the
exact pin-number string first, then accepts identity if any valid
expanded number exists in the pad set. Once identity is accepted,
expand the whole pin-number string for export, including expanded
numbers absent from the footprint. The pad set is not used to filter
individual expansion results. This is distinct from the
library's own pin records and per-unit pin metadata, which describe
logical symbol pins.

For native and generic XML, sort each final net's pins by case-sensitive
reference text, then case-sensitive shown pin-number text. Remove
repetitions of the same reference and shown pin number within that net
before pad mapping. Thus nodes with different logical pins mapped to
the same pad are not silently merged. Likewise a pad appearing on
multiple nets is not arbitrarily reassigned to only one by the exporter.
The ordinary OrcadPCB2 component pin-list and Allegro net-list paths
also support pin-to-pad mappings. CADSTAR and PADS use the shown
schematic pin number directly, without this expansion.

## Version-E native and XML netlists

Both formats serialize a tree with the same logical element structure.
In XML an element has ordered attributes and children. In the native
format, an element becomes a list headed by its name, attributes
become child lists before ordinary children, and textual children
become quoted strings directly in the enclosing list. Empty textual
content produces an empty list or empty XML element. All attributes
shown below are strings, including integers such as net codes and
sheet numbers. Quote them in native output. Use UTF-8 and the normal
S-expression string escaping in native output, and standard XML
escaping in XML. Neither format has a schematic-file `generator`
or UUID header.

For example, `(node (ref "R1") (pin "1") (pintype "passive"))`
corresponds to `<node ref="R1" pin="1" pintype="passive"/>`.
The native writer formats lists with indentation and a final newline.
The XML writer emits a normal XML document with the export root.
Preserve the following element order. Square brackets in subsequent
layouts denote optional content, not file syntax.

```text
(export (version "E")
  (design ...)
  (components ...)
  (groups ...)
  (variants ...)
  (libparts ...)
  (libraries ...)
  (nets ...)
  (net_chains ...))
```

`groups`, root `variants` and `net_chains` are native board-transfer
extensions. Omit them from generic XML. The native writer emits empty
groups and variants lists if there are none, but emits `net_chains`
only when committed chains exist. All other top-level sections are
present in an ordinary complete export, even when empty.

### XML attribute mapping

The S-expression form uses a list for both an attribute and a child
node, so the element context determines which it represents. For the
generic XML tree the complete attribute mapping is:

| Element | Attributes in output order |
| --- | --- |
| `export` | `version` |
| `textvar` | `name` |
| `sheet` | `number`, `name`, `tstamps` |
| `comment` | `number`, `value` |
| `comp` | `ref` |
| `field` | `name` |
| `libsource` | `lib`, `part`, `description` |
| `property` | `name`, optional `value` |
| `sheetpath` | `names`, `tstamps` |
| `unit` | `name` |
| Unit pin | `num` |
| Library pin | `num`, `name`, `type` |
| `libpart` | `lib`, `part` |
| `library` | `logical` |
| `net` | `code`, `name`, `class` |
| `node` | `ref`, `pin`, optional `pinfunction`, `pintype` |

All remaining list heads in the generic layout are child elements.
For example component `value`, `footprint`, `datasheet`, `description`,
`source`, `date`, `tool`, `fp`, `docs`, `uri`, component-class `class`,
and the value of `field` or `textvar` are element text, as are `tstamps`
inside a component and `duplicate_pin_numbers_are_jumpers`. A jumper
`group` and `pin` are elements, with the pin number as its text.
Native-only group, variant and chain sections use the attribute lists
explicitly shown in their S-expression layouts and are not part of
ordinary generic XML. For XML output, escape content and attributes as
XML strings rather than applying S-expression backslash escapes.

### Design metadata

```text
(design
  (source SOURCE)
  (date EXPORT-DATE)
  (tool TOOL)
  (textvar (name NAME) VALUE)...
  (sheet (number INDEX) (name HUMAN-PATH) (tstamps UUID-PREFIX)
    (title_block
      (title TITLE) (company COMPANY) (rev REVISION) (date DATE)
      (source BASENAME)
      (comment (number "1") (value COMMENT)) ...)))
```

`source` is the source schematic filename, normally absolute when
loaded from disk. `date` is the current ISO date-time at export.
`tool` is `Eeschema ` followed by the producer's full build version;
an independent exporter may identify itself instead. Emit project text
variables in ascending name order with raw stored values (including
job overrides). Emit one sheet per exported instance in hierarchy
order, numbered consecutively starting from 1 independently of the
stored page number. The title block belongs to that sheet file, with
its title, company, revision, date and nine numbered comments expanded
using only the project text-variable resolver. Project names, date/time,
VCS variables and project-defined variables are available; the sheet
context is not supplied, so `${SHEETNAME}` and `${#}` do not gain their
sheet-specific meanings in this export, unless the project defines
those tokens itself. Always emit these records, even if
empty. The nested source is the basename of that sheet's schematic.

The netlist UUID prefix is a **different** path representation from
an instance path stored in a schematic or ERC JSON report. It begins
with `/`, skips the first UUID of the instance path (the actual
top-level sheet), and appends each subsequent sheet UUID followed by
`/`. This applies independently to each top-level tree. For example,
top-level sheets `Power` and `Logic` both have UUID prefix `/`, and
`Power`'s child with UUID `CHILD-UUID` has prefix `/CHILD-UUID/`. This
spelling applies to both design-sheet and component-sheetpath
`tstamps` in the native and XML netlists. A full placement identity
appends the item's UUID to this prefix without another separator.

The human path uses a leading and trailing slash and root `/` for
a conventional single-root hierarchy. For multiple top-level sheets,
include the actual top-level sheet name as
the first path component, for example `/Power/Drivers/` and `/Logic/`,
with no synthetic virtual-root name. Resolve every sheet name in its
parent context. The ordinary human path leaves a literal slash in a
sheet name unchanged; the connectivity net-name path escapes such a
slash separately. Use the same path spelling in design, components,
groups and external legacy component-oriented exports where applicable.

### Components

A component's children occur in this order:

```text
(comp (ref REF)
  (value VALUE)
  [(footprint FOOTPRINT-ID)]
  [(datasheet DATASHEET)]
  [(description DESCRIPTION)]
  (fields (field (name NAME) [TEXT])...)
  (libsource (lib NICKNAME) (part ITEM) (description DESCRIPTION))
  (property (name NAME) [(value VALUE)])...
  [(variants (variant ...)...)]
  (property ...)...
  [(duplicate_pin_numbers_are_jumpers "1")]
  [(jumper_pin_groups (group (pin NUMBER)... )...)]
  (sheetpath (names HUMAN-PATH) (tstamps UUID-PREFIX))
  [(component_classes (class CLASS)...)]
  (tstamps UUID...)
  (units (unit (name DISPLAY-NAME) (pins (pin (num NUMBER))...))...))
```

`value` is always emitted, using `~` for an empty value. Footprint,
datasheet and description children are emitted only for nonempty
values. The `fields` list always contains user fields followed by the
mandatory `Footprint`, `Datasheet` and `Description` fields, each
including an empty value when absent. Reference and Value are not
repeated in this list. User fields marked private are omitted; hidden
but nonprivate fields remain. Any `ki_keywords`, `ki_fp_filters`,
`ki_description` or `ki_locked` names stored as ordinary placed-symbol
fields also remain unless private or mandatory. The library parser
consumes its reserved property spellings separately, but there is no
prefix-based filter on placed fields. Resolve text variables before writing,
then decode shared brace escapes in these value/field names and texts.

For a multi-unit component, independently choose each of Value,
Footprint, Datasheet and Description from the lowest-numbered unit with
a nonempty resolved value in the whole exported hierarchy (case-insensitive
reference match), breaking equal-unit ties by lowest UUID. For each
nonmandatory, nonprivate field name, prefer nonempty over empty, then
lowest unit and UUID. Keep fields in first-encounter insertion order
while replacing the chosen values. Native visitation is hierarchy order,
then the screen symbol traversal order, then that symbol's field order,
not sorted by unit. On a screen, traversal can depend on storage/index
order. A portable exporter may specify a deterministic traversal, such
as hierarchy order followed by placement UUID, for this presentation
order. The winning field value still uses unit/UUID rank. User-field names compare exactly.

`libsource` identifies the representative's library nickname and
item name; if the placed symbol uses a separate cached library name
rather than library-ID lookup, leave `lib` empty and use that cache
name as `part`. Its `description` attribute is the representative's
cached library definition's shown Description, with the library
root's description as fallback for an empty derived definition. It
does not use the placed Description field. Normal shown-text decoding
and variable resolution apply, without the extra unescape call used
for gathered component fields. A literal `~` in a current Datasheet
field is nonempty and is emitted. Older library/schematic versions
that interpret `~` as empty apply that conversion on read, before
netlist export. This also holds for libpart `docs`.

Emit a `property` for each nonmandatory, nonprivate field of the
representative, then every field of its immediate containing sheet,
including `Sheetname`, `Sheetfile` and private fields, using
untranslated field name and resolved text. Unlike the `fields`
list, this property list does not collect fields from other units or
apply the explicit shared brace unescape step. Duplicate property
names can occur. Append presence-only properties in the following
order when true: `exclude_from_bom`, `exclude_from_sim`,
`exclude_from_board`, `exclude_from_pos_files`, `dnp`. The first,
second, third and fifth include the applicable inherited sheet state.
The position-file flag comes from the symbol. These do not carry a
`value` attribute in the base record.

Native component variant deltas, if any, follow those properties.
After them, append `ki_keywords` and `ki_fp_filters` properties when
the cached definition supplies them, in that order. Their `value`
attributes contain the keyword string and the filters joined by
spaces, respectively. Emit the jumper flag and groups when present.

`sheetpath` identifies the representative's sheet. In `tstamps`, list
all other same-sheet placements selected as extra units, followed by
the representative placement UUID. In XML these are a single
space-separated text value; native output writes separate quoted
UUIDs. Units in another sheet do not add UUIDs to this representative's
same-sheet list, even though they contribute fields and connections.
The `units` list contains each logical unit slot, including unplaced
ones. The unit display name is the library unit name without the
component reference. Without a stored unit name, use uppercase letters
A–Z, then AA, AB and so on, independently of the configured reference
suffix notation. A single-unit symbol has unit name A. For each slot use its placed unit's resolved
library definition if present on this sheet, otherwise use the
representative definition. Select pins of that unit including shared
unit-zero pins and all body styles, sort by library anchor X then Y
in native model coordinates (Y-down, so descending stored library Y),
expand valid stacked numbers and remove duplicate numbers keeping
first occurrence. These are logical pin numbers, not mapped pads.

#### Component classes, groups and variants

`component_classes` contains the sorted unique effective class names
for the component, collecting classes from all placed units of the
same reference with different unit numbers. Include class assignments
from fields named `Component Class` on each symbol itself and
on directive labels attached to a rule area that overlaps its symbol.
Also take the same directive fields from areas overlapping an enclosing
sheet symbol, applying those classes to its descendant instances.
Each nonempty resolved field denotes one complete class name, with
no list splitting. The rule area tests intersection/contact between
its polygon and the symbol's axis-aligned bounding box (body, pins
and visible fields), or the sheet symbol's bounding box (body, pins
and visible fields). Full containment is unnecessary. The directive
anchor must attach to the rule area outline as described in schematic
connectivity. Resolve class-name fields in context and decode brace
escapes when writing. PCB-side project assignment rules are separate
from these exported schematic class names. Omit the list when empty.

Native component `variants` contains only alternatives that differ
from base. The record layout is `(variant (name NAME) (property
(name NAME) (value VALUE))... [(fields (field (name NAME) [TEXT])...)])`.
The variant name and property names/values are attributes in XML-style
tree notation; field text is textual content. Although this component
variant extension is native-only, it uses the same attribute encoding. Iterate all declared variant names in ascending order,
including sheet-defined variations. For each, append changed Boolean
properties named `dnp`, `exclude_from_bom`, `exclude_from_sim`,
`exclude_from_pos_files` in that order, with `value` equal to `"1"`
or `"0"`. Append `symbol_override` as a property with the full
alternate library ID when present. Follow with `fields` containing
explicit field changes and differences arising from the alternate
library definition. Compare explicit field values with the base value
before expanding; emit only differences. Include nonempty alternate
library fields not present on the base and not explicitly overridden.
Resolve text and unescape the emitted field names and values. Omit
empty variant records and the whole component `variants` list if
none differ. No per-variant `exclude_from_board` or pin-map payload
is emitted by this native component metadata step.

The native root `variants` list records all variant names and optional
nonempty descriptions, irrespective of whether any component differs.
Names are the union of all sheet and symbol instance variant names and
those declared in `schematic.variants` in the project file. That setting
is an array of objects with required string `name` and optional string
`description`; omitted or empty descriptions have no description
attribute. Project-declared variants with no instance overrides remain
in the root list. The layout is:

```text
(variants (variant (name NAME) [(description DESCRIPTION)])...)
```

The native root `groups` list preserves grouping and design-block
source identity:

```text
(groups
  (group (name NAME) (uuid FULL-PATH) (lib_id LIBRARY-ID)
    (members (member (uuid FULL-PATH))...))...)
```

Groups are exported for each sheet instance. If the screen is reused,
suffix each group name with a space and the human sheet path in
parentheses. A member is a placed symbol, nested group, or a sheet
symbol. Expand a member sheet to all symbols on that sheet instance
and its descendants; use each symbol's full placement identity.
Virtual symbols and symbols whose definitions are missing are still
listed as group members, even if absent from components. There is no
component-selection filter on group membership. Other member types do
not contribute. Group traversal order follows
native sheet/group/member traversal, which is not a stable sorted
order promised by the format. Keep explicit nested-group membership.

### Library parts and libraries

```text
(libparts
  (libpart (lib NICKNAME) (part ITEM)
    [(description DESCRIPTION)] [(docs DATASHEET)]
    [(footprints (fp FILTER)...)]
    (fields (field (name NAME) [TEXT])...)
    [(pins (pin (num NUMBER) (name NAME) (type TYPE))...)] )...)
(libraries (library (logical NICKNAME) (uri URI))...)
```

A libpart represents a used cached library definition. Deduplicate by
library identifier and order by that identifier (nickname, item).
Description and docs are nonempty library description and datasheet;
footprint filters preserve their list order, ignoring empty entries.
Fields are all library fields in their library field order, including
mandatory and private fields, using stored text and untranslated
names. The library-part section does not use instance field edits.

Collect all library pins across units and body styles. Sort by
natural case-insensitive pin number, then remove repeated exact
stored numbers. For each surviving pin, expand valid stacked numbers
in expansion order; otherwise emit the shown pin number. Include
shown pin name (empty if absent) and canonical electrical type. There
is no second deduplication after expansion. Pin types are `input`,
`output`, `bidirectional`, `tri_state`, `passive`, `free`, `unspecified`,
`power_in`, `power_out`, `open_collector`, `open_emitter`, `no_connect`.
Omit `pins` when the library definition contains no pins.

Collect nonempty library nicknames from the libparts and output each
once in ascending nickname order. Use the library table URI as stored
for the matching row (without expansion), including a relative or
variable-based URI. If the row does not exist, omit that library entry;
the cached libpart itself can still be exported.

### Nets and terminals

```text
(nets
  (net (code CODE) (name NAME) (class CLASS)
    (node (ref REF) (pin PAD) [(pinfunction FUNCTION)] (pintype TYPE))... )...)
```

Take named scalar connectivity groups from the rebuilt hierarchy,
collecting pins and no-connect flags from their constituent scalar
nets. A bus is not itself a net; its scalar members may be nets.
Use encoded full net names in native output (hierarchy separators
remain real `/`, literal name separators use their net-name escapes).
Generic XML decodes shared brace escapes from the net name. Look up
net class using the original encoded full name and export its resolved
composite class name after brace-escape decoding. With no project
class information, use the available default or empty class string.

Sort net records by natural case-sensitive name. Numeric runs with
equal values compare equal regardless of leading zeros, with no
textual tie-breaker. Distinct net names such as `/A01` and `/A1`
remain distinct records because this comparator only orders them.
Their relative order is unspecified in native output; a portable
writer may use exact text as a deterministic ordering tie-breaker.
Assign codes as the
one-based indices in this sorted list before omitting empty nets.
Consequently a skipped net can leave a gap in the emitted codes.
These codes are export-local identifiers, not persistent schematic
net IDs. Emit single-pin/isolated nets as well as multi-pin nets, but
omit a net if every terminal was removed or unmapped. A net solely
containing wires, graphics or virtual symbol pins produces no nodes.

For each sorted, deduplicated net pin, omit a virtual reference and
resolve its pad numbers as above. Emit one `node` for each number in
expansion order. `pin` is the effective pad number; reference is the
unsuffixed component reference. `pinfunction` is the shown pin name
followed by underscore and the pad number (for example `VCC_14`).
For an unnamed pin it is just the pad number, and is emitted only if
one logical pin expands to multiple pads. `pintype` is its canonical
resolved electrical type (including any selected pin alternate).
These node attributes do not receive an additional shared brace
unescape step.

If the original scalar group has an explicit no-connect flag, append
`+no_connect` to every surviving node's type if the filtered,
deduplicated pre-mapping pin list has exactly one pin or every pin in
it is stacked: same placed-symbol parent, same anchor and same name.
Evaluate this before skipping virtual references and expanding mapped
pads. An electrical pin of type `no_connect` alone does not supply the
explicit marker suffix. An ordinary pin with no flag can have an
`unconnected-...` name without the suffix. The netlist reflects the
connectivity naming rules, not the existence of a DRC/ERC result.

### Net chains

Native board transfer additionally emits committed net chains, but
not inferred potential chains. Generic XML omits this extension.

```text
(net_chains
  (net_chain (name NAME) [(net_class CLASS)] [(net_chain_class CLASS)]
    [(color "#RRGGBBAA")]
    (members (member (net NET-NAME))...)
    [(terminal_pins (terminal_pin (ref REF) (pin NUMBER))...)] )...)
```

Emit nonempty class assignments (the chain's own `net_class` and the
project's `net_settings.net_chain_classes` entry as `net_chain_class`).
The latter describes the chain grouping class, not its member-net
netclass. The separate project `net_settings.net_chain_netclasses`
map is board-side persistence of the chain-to-member-net assignment;
the exporter takes the schematic chain's own assignment, without
falling back to that project map. A schematic chain is stored at the
root level of the root schematic file, not in child sheet documents;
only root-file declarations restore the committed chain collection.
Emit optional specified colour as uppercase hexadecimal
RGBA bytes rounded to nearest and clamped, and the persistable member
net names in native chain order. Preserve encoded net names. Omit
synthetic run-specific `__SG_` names and empty names from the member
list. Terminal pins, when present, are in source then destination
order, omitting absent references. Chain terminal numbers are the
stored schematic terminal numbers. The members list is always present.

## Legacy PCB text exports

These formats are distinct from the version-E tree and carry less
metadata. Where a date is emitted in OrCAD, CADSTAR or Allegro, it is
the same current ISO 8601 date/time used for the design header. Their components use resolved fields for the selected
variant except where noted, and the ordinary cached-library component
selection. All suppress virtual references. OrCAD, CADSTAR and PADS
component order is hierarchy order then placement UUID, keeping the
first eligible representative of a multi-unit reference. They omit
components individually excluded from board; the legacy checks do not
apply the native board-transfer sheet exclusion policy uniformly.

### OrCAD PCB II

```text
( { EESchema Netlist Version 1.1 created  DATE }
 ( /PATH/UUID FOOTPRINT  REF VALUE
  (    1 NET )
  (    2 NET )
 )
)
*
```

Use the UUID prefix plus the representative UUID for component
identity. Replace spaces in footprint, value and net strings with
underscores. Empty footprint becomes `$noname`. Empty Value remains
empty, leaving the separator before the line break, rather than `~`.
Pin rows contain
resolved pad numbers in natural case-insensitive order, right-aligned
in a field of minimum width four, followed by the full net name.
Use all active units of a multi-unit reference without testing the
other units' individual board-exclusion flag. Exclusion is tested
on the selected representative before generating its pin list.
Duplicate pad numbers
from the same source pin collapse, preferring explicitly named nets
over automatic `Net-` or `unconnected-` names. Two distinct source
pins mapped to the same pad on different nets both survive. There is
no separate net section, quotation/escaping of fields or extra
footprint-filter section in current output.

### CADSTAR

```text
.HEA
.TIM DATE
.APP "Eeschema BUILD"
.TYP FULL

.ADD_COM     REF     "VALUE"     "FOOTPRINT"

.ADD_TER   REF   PIN     "NET"
.TER       REF   PIN
            REF   PIN

.END
```

Empty footprint is `$noname`; replace spaces in value with underscores.
Footprint remains the complete ID. Sort net names lexically and net
members by textual reference then shown pin number, removing repeated
(ref, pin) pairs and virtual references. Board-excluded components
are skipped in the component section, but their pins are not filtered
from these CADSTAR net rows. Column gaps are fixed spaces exactly as
shown, not minimum-width fields. Suppress nets with fewer than
two remaining members. First member uses `.ADD_TER`, second `.TER`,
further members the continuation form. Names are encoded full net
names. Do not apply stacked-pad expansion to the terminal rows.

### PADS-PCB

```text
*PADS-PCB*
*PART*
REF              FOOTPRINT

*NET*
*SIGNAL* NET
REF.PIN REF.PIN ...
*END*
```

Reference is left-aligned to minimum width 16. Trim the footprint and
replace spaces by underscores, falling back to Value if empty. Sort and
deduplicate net members as for CADSTAR, omit virtual references and
nets with fewer than two terminals. As with CADSTAR, pins of
board-excluded components can still appear in the net section. Each terminal is `REF.PIN` using
the shown schematic pin number. The native line-break counter emits
space after each token except after zero-based token indices 6, 12,
18 and so on, where it emits a newline; it also emits a final newline
for each signal. This is a first line of seven tokens, then six per
full continuation line (not the apparent six-token target). Preserve
the trailing space after the final token unless its index was one of
the newline indices. In that case the final newline makes an extra
blank line. Nets are lexical, case-sensitive by original name.

### Allegro/Telesis

Write a main netlist and one `devices/DEVICE.txt` file per component
package group in a `devices` directory beside the main file.
Main structure:

```text
(NETLIST)
(Source: SOURCE)
(Date: DATE)
$PACKAGES
! 'DEVICE' ! 'VALUE' ! TOL ; REF,
	REF
$A_PROPERTIES
'ROOM' 'ROOMNAME' ; REF,
	REF
$NETS
NET; REF.PAD,
	REF.PAD
$END
```

Group components by equal raw Value, raw Footprint and reference
prefix with trailing decimal digits removed. Exclude virtual and
board-excluded symbols and those with no library pins. Device name
is `VALUE_FOOTPRINT` with trailing underscores removed, lowercased,
and characters outside `[a-z0-9_-]` replaced with underscore.
Package rows are ordered by device name; reference lists use numeric
trailing-reference order when the prefixes match, otherwise lexical.
Omit the value or tolerance clause if unavailable (when tolerance is
present, retain the value clause even if empty). The value field
search prefers `Spice_Model`, then `VALUE`; tolerance searches
`TOLERANCE`, then `TOL`, case-insensitively, among group placements,
then library fields. Search placement by placement, and within each
placement test the field names in listed order. First inspect all
placed fields, then all cached-library fields in the same fashion.
Use the first nonempty displayed value. If the raw footprint is
empty, the device name comes from the raw value alone, before
normalization. If device names collide after sanitization, the first
group wins the package row in the main file, but every later device
file is opened for writing under that same filename, so the last
successful device-file write replaces the earlier contents. All
selected components, including those in losing package groups, still
appear in their `$A_PROPERTIES` room lists and remain eligible for
net terminal output.

ROOM is derived from the human sheet path (root uses its schematic
basename without extension). Strip leading/trailing slashes, replace
interior slashes by hyphens, preserve ASCII letters, digits,
underscore and hyphen, replacing other characters with underscore.
Write room property groups in lexical room order. For nets, use the
full net name converted to uppercase; replace micro sign and Greek
mu by `u`, apostrophe/exclamation mark and characters outside
printable ASCII by `?`, and single-quote the result if it contains
characters outside letters, digits, underscore and slash. Net rows
are ordered lexically by original name. Members use resolved pad
numbers and comma-newline-tab separators. Single-terminal nets are
allowed. Filter individually board-excluded and virtual pins, and
remove duplicate logical reference/pin pairs before mapping.

A device file declares `PACKAGE 'PACKAGE'`, `CLASS IC`, `PINCOUNT N`,
then `PINORDER MAIN` and `FUNCTION MAIN MAIN` rows with comma-newline-tab
separated names/numbers. Use all library pins, natural pin-number
order and remove equal stored pin numbers. Function pin names are
`NAME__NUMBER` with characters outside ASCII letters/digits and
`_+?/-` replaced by `?`. When assigned footprint is empty, use the
first footprint filter containing no `*` or `?` as package name,
otherwise the device name. Strip nickname from the footprint or filter
before device-name sanitation. Optional package properties, in order, are `PACKAGEPROP VALUE TEXT`,
`PACKAGEPROP TOL TEXT`, `PACKAGEPROP ALT_SYMBOLS '(A,B,...)'`,
`PACKAGEPROP PART_NUMBER TEXT` (search `PART_NUMBER`, `mpn`, `mfr_pn`)
and `PACKAGEPROP HEIGHT TEXT`. The ALT_SYMBOLS list is the remaining
concrete footprint filter names without library prefixes, separated
by commas without spaces, inside literal single quotes and parentheses.
TEXT uses the same ASCII sanitation and quoting as field text.
Preserve its case; only the net-name output applies uppercase conversion.
Quote with single quotes only if it contains a character outside ASCII
letters, digits, underscore and slash after sanitation. Do not add
quotes unconditionally. Finish with `END`.

## Simulation exports

SPICE exports require a simulation model resolver, which is a separate
feature from the electrical connectivity and PCB-oriented netlist
writer. A checker or exporter without simulation-model support should
make `spice` and `spicemodel` unavailable rather than substituting an
ordinary electrical netlist. See the simulation diagnostic discussion
in [Electrical Rule Checking](Electrical%20Rule%20Checking.md).

The simulator export uses the active variant, skips sheets excluded
from simulation, virtual symbols and symbols excluded from simulation.
A current-sheet-as-root option can limit it to the corresponding
subtree. Build a simulation model from resolved Value and `Sim.*`
fields and the active and library pin lists, including model libraries,
model pin mappings, inferred passive/source devices, and multi-unit
model wrappers as applicable. The model determines its item prefix,
terminal order, `.model` or `.subckt` declarations, includes and
parameter syntax. See [SPICE Netlist Export](SPICE%20Netlist%20Export.md) for the
model grammar and device-specific serializations.

A regular circuit starts with `.title KiCad schematic`, then library
`.include "PATH"` records, model definitions, enabled directives,
enabled model instance lines, and `.end`. An empty net name becomes a
fresh `NC-N` starting at 1 after SPICE-specific markup conversion.
Model-backed simulation directives are separate from the ordinary
wire netlist. With the appropriate options use `.save all`,
`.probe alli` and per-device `.probe p(NAME)` for eligible power
measurements. Simulation commands such as `.AC`, `.DC`, `.TRAN`,
`.OP`, `.DISTO`, `.NOISE`, `.PZ`, `.SENS` and `.TF` are included only
when simulation-command output is enabled; other directives are
preserved. A file may contain external SPICE models and includes.

The SPICE model export uses the same circuit body and instead starts
with a comment and `.subckt PROJECT` followed by continuation lines
`+       PORT ; DIRECTION`. PORT names come from hierarchical labels
on the exported sheet list, keyed by their resolved net names and
ordered by those names. The directions are `input`, `output`, `inout`,
`tristate` and `passive`. Internal pins on those nets use the port
names. The file ends with `.ends` instead of `.end`.
