# Schematic connectivity

This document describes the connectivity of the current KiCad schematic
engine. See [Schematic File Format](Schematic%20File%20Format.md) for the
stored objects, coordinates and transformations, and [Project File Format](Project%20File%20Format.md)
for the project settings. Connectivity is derived separately for each
sheet instance; it is not serialized as a graph. Older releases and the
legacy connectivity engine can differ on malformed or ambiguous drawings.

See [Netlist Export](Netlist%20Export.md) for component selection, pad
number mapping, metadata and the exported netlist formats.

## Geometric connectivity

Round each coordinate independently to the nearest 0.0001 mm (100 nm)
before comparing connection points. Exact half-way values round away
from zero. After rounding, equal coordinate pairs coincide. The electrical connection points of page objects are:

| Item | Points |
| --- | --- |
| Wire, bus | Both stored endpoints |
| Junction | Stored at |
| Wire-to-bus or bus-to-bus entry | Stored at and at + size |
| Placed symbol | Each active resolved library pin's at, transformed by the placed symbol geometry |
| Sheet | Each of its sheet pins' at positions |
| Local, global, hierarchical and directive labels | Stored at |
| No-connect flag | Stored at |

The pin connection point is its outer electrical anchor, not the inner
end of its drawn stroke. Other graphic shapes, text, field anchors,
images, tables, sheet outlines, and rule-area borders have no electrical
ports. Stroke width and hop-over geometry do not determine connectivity.

Collect every explicit electrical port position. At each such position,
also collect all wire and bus segments containing that point, including
their interiors. Coincident port positions themselves compare exactly.
The native segment containment test allows squared distance at most
3 internal coordinate units squared, using the integer segment-distance
calculation. It does not use the displayed line width.
Thus a T intersection joins without an explicit junction, as does a pin
or label on a wire's interior. A junction joins unsplit compatible wires
passing through it. Two interior-crossing segments with no port there
do not join. A label or other compatible port at the crossing can create
the connection even without a junction. ERC can diagnose such drawings.

The following are the compatible port pairs for geometric propagation.
Ordinary anchors are pins (except electrical no-connect pins), labels
and junctions; a junction touching a bus is treated as a bus port.

| Port | Compatible ports |
| --- | --- |
| Ordinary anchor | Ordinary anchor, wire, bus, wire-entry wire side, bus-to-bus entry |
| Wire | Ordinary anchor, wire, wire-entry wire side |
| Bus | Ordinary anchor, bus, bus-to-bus entry |
| Wire-entry wire side | Ordinary anchor, wire |
| Bus-to-bus entry | Ordinary anchor, bus, bus-to-bus entry |
| Wire-entry bus side | None (records a bus association separately) |
| No-connect flag or electrical no-connect pin | None |

A directive label uses the ordinary anchor propagation rules. It can
join compatible wires passing through its anchor, just as a local
label can. It contributes no net name of its own. Attachment to a
rule-area outline is a separate relationship and does not turn that
outline into an electrical conductor.

A wire and bus do not directly propagate to one another. An entry
endpoint touching a bus is its bus side. A wire-to-bus entry does not
short all the bus members together, and a wire at its bus-side endpoint
does not thereby connect to the entry. A bus-to-bus entry propagates bus
connectivity at either endpoint. Both entry kinds detect mid-segment
contacts. The native engine can retain a mixed wire/bus island through
an ordinary anchor and diagnose incompatible kinds rather than silently
interpreting it as a valid scalar net.

The stored `bus_entry` always means a wire-to-bus entry. Its type does
not change according to what it touches. A native bus-to-bus entry
is instead serialized as an ordinary diagonal bus segment. If both
ends of a stored entry touch buses, both ends become bus-side ports;
neither propagates electricity and the two buses remain separate.
If neither end touches a bus, both ends are wire-side ports and
the entry joins compatible wire or ordinary anchor contacts at its two
ends, effectively connecting them as a scalar segment. In both cases
the entry is malformed for normal wire-to-bus use and can be reported
by ERC as incomplete. A valid entry has a bus contact at one end and
a wire contact at the opposite end.

Hidden active pins connect. An electrical power-in pin on a global power
symbol is a global driver; on a local power symbol it is local. For
legacy compatibility, an invisible power-in pin on an ordinary symbol
also acts as a global power driver, using its library pin name.
Pin names alone do not connect arbitrary other hidden or visible pins.

Use the effective library definition, selected body style and instance
unit, including common pins. Inactive alternative-style/unit pins are
excluded. A pin alternate changes the effective electrical type. Pins
at the same anchor can connect even on one symbol. Duplicate numbers
on the same placed symbol at different positions join only when
`duplicate_pin_numbers_are_jumpers` is enabled or a jumper group connects
them. Explicit jumper groups can name a contact in a stacked-number pin.
Separate placed units with the same component reference/number do not
automatically short geometrically separate islands merely because those
identifiers coincide; ERC can diagnose contradictory nets on shared pins.
The DNP and simulation flags do not remove electrical geometry.
Exclusion from the board and virtual references beginning with # disable
ordinary pin naming claims, but do not disconnect their ports. Power
drivers have their own naming rules.

If a cached definition is missing, a placed `pin` record contains no
recoverable electrical position, unit, body style or type. On loading
such a file the current native engine nevertheless retains the raw
placed pins. They have default local position (0,0), common unit and
style 0 and unspecified electrical type. They consequently contribute
placeholder contacts at the placed symbol anchor, but cannot drive
any net name. A symbol with no placed pin records contributes no
contacts. This is a consequence of native unresolved-symbol handling,
not meaningful library geometry. An independent reader may omit
unresolved pin contacts and report that the connectivity is incomplete
until a definition is supplied. Preserve their records and UUIDs.

## Names and name scopes

Resolve the displayed name in its sheet-instance context, then encode
it with the shared net-name escapes. A sheet pin's text variables are
resolved in the child instance. Names are case-sensitive. Markup is
part of the net name, so a marked-up name and its unmarked counterpart
are distinct.

The label string itself is stored as schematic text (with the ordinary
S-expression string escaping). Existing shared brace escapes in that
text are decoded when obtaining the shown text. After variable
expansion, the net-name encoding replaces each literal slash with
`{slash}` and removes carriage returns and line feeds. Colons,
double quotes, backslashes and other characters are left unchanged
by this encoding. The normal string-serialization escapes still
apply if the resolved name is subsequently written to a file.

The [shared brace escape table](KiCad%20File-Format%20Conventions.md#shared-brace-escapes-in-names-and-displayed-text)
applies to the original text of local, hierarchical and global labels
and sheet pins alike. Their displayed text and PDF bookmark titles
use that decoded text with variable substitutions. For example,
a stored local label `A{slash}B` reads A/B when plotted and names
`/A{slash}B` on the root sheet. In child X the full name is
`/X/A{slash}B`; the directory separators in the full name are real
slashes. A variable substitution is inserted after the original
text has been decoded, so an escape introduced by a variable is not
automatically decoded again.

For a hierarchy with several real top-level sheets, omit the synthetic
virtual root from a path and include each real top-level sheet name as
its first component. For example, the root of a conventional single
sheet design has path `/`, but a top-level sheet called Logic in a
multi-root design has `/Logic/`; its child Timing has `/Logic/Timing/`.
Evaluate each sheet name in the parent instance context. The
connectivity-qualified name escapes literal slashes inside sheet names.
The human-readable path for netlist metadata normally leaves them literal.

Native KiCad-format board-transfer netlists retain the full encoded
connectivity name, including `{slash}` tokens and real hierarchy
separators. Generic XML netlist export without the KiCad board-transfer
option decodes the shared brace tokens in the final net name.
Other export formats apply their own conventions (for example SPICE
decodes and sanitizes names for its simulator). Do not use a displayed
or generic XML name as the internal key for net-class matching.

In decreasing driver priority:

1. Global label.
2. Global power-in pin (including legacy hidden power pins).
3. Synthetic bus-member name.
4. Local power-in pin.
5. Local label.
6. Hierarchical label.
7. Sheet pin.
8. Ordinary symbol pin (automatic name).

Directive labels supply net-class metadata but no driver name. A power
symbol driver uses the resolved symbol Value, while a legacy hidden
power-in pin uses its library pin name.

Select the strongest candidate on a geometric island. Strong name
claims also form name-based connections. Global labels and global power
pins join every matching global name across the hierarchy and also
join matching local labels on their own sheet. Local labels, local
power pins and hierarchical labels join matching names within their
own sheet instance. A hierarchical label additionally joins matching
sheet pins through its parent-child port identity. These edges use
the child instance plus the resolved, escaped name and scalar/bus kind.
An unmatched sheet pin or hierarchical label remains on its own side,
with normal local connectivity and naming, and may produce ERC findings.
The final connected component receives one winning name, so secondary
strong names also participate in joining components transitively.

Within a driver priority, prefer the shallower sheet path. Next prefer
an actual global power symbol over a legacy power pin, a local power
symbol over an ordinary pin, and an output sheet pin over other sheet
pin shapes, where applicable. Prefer names without the substring
`-Pad`, then the alphabetically smallest full name (case-sensitive).
Break an otherwise exact tie by ascending item UUID, then the UUID
path of its instance.
A stronger child name can override a weaker parent name; equal strong
local names favour the shallower sheet. The legacy engine also has a
bus-superset preference within one priority.

A local driver uses the human-readable path of its sheet instance,
including leading and trailing slash, followed by the escaped name.
For example, SDA on ordinary root is /SDA and on child A is /A/SDA.
Escape literal slashes within sheet names as {slash}. Global names
and automatic pin names have no extra sheet-path prefix. Repeated
sheet instances have separate local scopes and references. Global
names remain shared. Automatic names use the instance or package
reference according to the [pin naming rules](#automatic-pin-names).
Ambiguous collisions are disambiguated separately.

### Local names and text variables

The current connectivity engine publishes both a component-wide full
name and an item-local name. NET_NAME returns the former; SHORT_NET_NAME
returns the latter before any collision suffix. A local name has no
hierarchical prefix, but need not be the final portion of the full name.
Each geometric island initially uses the name of its highest-ranked
local claim. For example, a child hierarchical label PORT can connect
through a sheet pin to a root label SDA. If SDA wins the full name
/SDA, the child label's local name remains PORT. The label itself
does not acquire SDA just because the parent provides the winning name.

For scalar islands merged through shared names on the same sheet,
use the strongest participating island's local name on their items,
except that each losing island's own driver retains its original
local name on that driver item. Secondary labels on the same
geometric island use that island's selected local claim, not
necessarily their own authored text. For global and power claims
the local name is the claimed global/power name when that claim
is the island driver; other connected islands can retain their own
local claims. For weak ordinary-pin-only naming, use the component's
unsuffixed automatic name, including Net-(...) or unconnected-(...).
A component without any name has an empty local name.

Build those same-sheet groups using only shared sheet-scoped name
claims, including transitive matches. The group is not simply all
islands of a final net on that sheet. For example, two different
sheet pins wired together in their child sheet can belong to one
final net while retaining separate local names on the parent sheet.
Their connection through child-sheet port identities does not merge
their parent-side local-name groups.

For a bus, the local name is its island's bus expression, such as
D[0..7] or G{A B}, even when a different canonical bus name wins.
It is a single string for the bundle; member names require resolving
the member's scalar connection separately. In all cases the returned
strings retain their net-name escapes. The current local-name behavior
is per item and differs from stripping the path off a canonical name.

A wire-to-bus entry alone cannot select a scalar member. An unlabeled
wire island attached only to an entry therefore receives no member
name by virtue of that attachment. If it has an ordinary pin driver,
it receives the usual automatic pin net name; if it has no driver,
both its full and local names are empty. Where a scalar component
does have a member slot as its naming source, a record with no
local claim would inherit that slot's local leaf name (D3, for
example, or the relative nested group/member name), not the full
bus expression. An island with its own naming claim instead
uses the local-name rules above.

### Automatic pin names

Choose the ordinary pin driver using the priority and tie rules above.
For an annotated symbol, let R be the effective reference without a unit
designator, U the unit-qualified reference, N the shown library pin name
and P the logical pad number. On a [multi-unit package spanning sheets](Schematic%20Annotation.md#packages-with-units-on-different-sheets),
R uses the package suffix. U includes the unit designator and that
unit's own composed sheet suffix.

| Condition | Name |
| --- | --- |
| Pin name nonempty and different from its shown number | Net-(U-N) |
| Same, but name is duplicated among active pins with different numbers | Net-(U-N-PadP) |
| Otherwise | Net-(R-PadP) |

Escape N and P for net names before inserting them. P is the
first expanded logical contact number of a stacked pin, or its shown number
otherwise. See [Symbol File Format](Symbol%20File%20Format.md#pins)
for the versioned bracket-list syntax. A current stacked number such as
`[3,1,A1-A3]` expands to 3, 1, A1, A2, A3. Each ascending inclusive range
uses matching prefixes and decimal suffixes, and range expansion does
not preserve zero padding. The outer list's order is preserved.
Although KiCad describes the selected contact as the smallest number,
the actual selection takes the first expanded member, without sorting.
Thus `[3,1]` supplies 3, and `[B2,A1]` supplies B2.
An unbracketed number such as `1,2,3` is one literal number.
Malformed bracket notation falls back to the entire stored number.
Use the library base name for ordinary automatic naming, even when a
placed alternate supplies a different displayed name.
From 20250318 a literal pin name `~` is an actual nonempty name,
including for automatic names and the comparison with the number.
For earlier versions the single tilde is converted to an empty name.

In the default connectivity engine, rank competing pins using their
complete candidate names from the table, including the reference form
shown there. At equal priority prefer a candidate without `-Pad`, then
the case-sensitive lexical minimum. Forcing an ordinary pin's
unconnected form happens after driver selection. An electrical
no-connect pin already offers an unconnected name as its candidate.

When an ordinary pin wins, the component uses the `unconnected-(` form
if there are fewer than two ordinary pin witnesses or a no-connect
marker applies. Witnesses are distinct pin objects, including stacked
pins, excluding pins on power symbols. Keep the reference form and
always include `-PadP` for an unconnected name. Power drivers are
unaffected. A named label can still win over a pin's automatic name.

For unit A of `U7` on `_B` with package reference `U7_A`, pin 1
with no distinct pin name produces `Net-(U7_A-Pad1)` or
`unconnected-(U7_A-Pad1)`. With a unique name `IN` and default
unit lettering it produces `Net-(U7A_B-IN)` or
`unconnected-(U7A_B-IN-Pad1)`.

When the reference is empty, substitute the symbol UUID and -PadP.
When it ends in ?, append a hyphen and the eight lower-case hexadecimal
digits of the low 32 bits of the native UUID hash before -PadP.
This branch always uses the base reference R, omits the unit suffix
and pin name, and uses the stored pin number or first expanded contact.
For example, Net-(U?-12345678-Pad3). The unconnected form makes the
same substitutions with its own prefix.
The hash is the Boost UUID hash used by the native build (its algorithm
can vary with Boost version and architecture). The suffix is an
implementation-specific disambiguator; do not infer
the hash from the displayed reference. A component with no name claim
(for example only unlabeled wires without pins) has no resolved net name.
An independent reader may use a specified stable 32-bit UUID-derived
value, formatted as eight lower-case hex digits, provided it also
disambiguates collisions. Such names need not match KiCad's unannotated
names byte-for-byte. Exact native reproduction requires matching the
Boost hash algorithm of the target build.
One colliding component retains the unsuffixed name; others receive
_1, _2, etc. For a fresh build, order weakly named components by their
minimum record identity: sheet UUID path first, then the lowest item
UUID in the geometric island (or the minimum island record of a
component spanning several islands). The first retains the base name.
Allocate the lowest available positive suffix to subsequent components,
skipping names already occupied. Strong names take precedence over
weak names. Native suffix allocation preserves existing identities
where possible during incremental editing.

## Buses

A vector has a prefix followed by [M..N], with unsigned decimal endpoint
integers. Endpoints must differ; either order is accepted and expansion
is ascending, inclusive. D[3..1] gives D1, D2, D3. A leading zero in
either bound requests zero padding to the greater digit width of the
bounds. Optional suffix characters are +, -, P and N, and balanced
markup can wrap the range or prefix. Formatting around only the range
is removed from the generated indices, while formatting encompassing
the signal name is retained. A prefix cannot contain a bare space or
unbalanced brace. Double quotes and backslash-escaped spaces allow
spaces in a name.

| Vector expression | Expanded leaves |
| --- | --- |
| `~{D[0..3]}` | `~{D0}`, `~{D1}`, `~{D2}`, `~{D3}` |
| `D~{[0..3]}` | D0, D1, D2, D3 |
| `D[0..3]_{x}` | Invalid vector syntax (suffix markup is unsupported); an ordinary scalar name |

A group is NAME{MEMBER MEMBER ...}, with optional NAME. Spaces and
commas separate members, empty runs are ignored. Quoted or escaped
spaces remain in a member. Formatting braces following ^, _ or ~
belong to the member name. Ordinary nested group braces in a literal
member list are rejected by the native group parser; nested structures
can be supplied through aliases. Vector members expand recursively,
and alias definitions can contain other aliases, vectors and groups.
If a member references an unknown alias, it is interpreted as an
ordinary literal member or parsed as a vector/group if its syntax
matches one. There is no separate unresolved-alias token. If a known
alias recurs in its own current expansion chain, the entire schema
parse fails. The original complete label becomes a scalar name with
no expanded members, rather than a partial bus or a literal cyclic leaf.
There is no fixed alias-expansion depth limit for non-cyclic chains.
The same alias may be expanded on multiple independent branches.
An alias name by itself, such as ADDR, is a scalar label. To instantiate
the alias as a bus, write `{ADDR}` (unprefixed members) or
`G{ADDR}` (members prefixed G.). The alias name does not itself add
a dot prefix.

For a named group G{A D[1..2]}, its leaves are G.A, G.D1, G.D2.
An unnamed group contributes no prefix. Nested named groups add each
group name and a dot. Local bus leaf names acquire the same sheet
prefix as their bus unless their final driver provides a global name.
A bus label names a bundle, not a scalar short across its members.
A scalar wire connects to a member through matching resolved member
names. A wire-to-bus entry associates the wire with the bus for
connectivity validation, but its spatial position or order does not
choose a member. The wire's name must identify the member, usually via
a local label; unmatched entries can be diagnosed. Member names may
join by scope even when no physical entry is present.

Bus-to-bus connections produce a common bundle component. Select its
canonical bus claim using the name ranking. When both schemas are groups,
align leaves by their relative nested group path and local member name,
ignoring the outer group prefix. For vectors or mixed schemas, alignment
uses expanded leaf ordinal. Unmatched leaves of another named claim
can retain independent member slots, so different widths cannot be
assumed to erase every excess member. Incompatible schemas may cause
ERC findings. The underlying wire nets remain separate slots.

Matched leaves share the canonical slot and its canonical leaf name,
subject to higher-priority scalar drivers (global label or global power).
The alternate member names in their respective scopes are aliases for
that slot: a scalar label using either equivalent member name joins
the same net. For example, if A[0..2] wins over B[4..7], B4, B5 and B6
identify the same respective nets as A0, A1 and A2. B7 retains its
own independent slot/name. A non-driving sheet pin with no matching
child declaration does not create otherwise unused extra slots.

Member-name matching is scoped to the contributing bus claims, not to
the entire bundle's geographical extent. For every bus label (including
global and hierarchical labels), publish that label's own expanded member
names in its own sheet instance. Aligned members from alternate bus
labels publish their respective alternate names in those labels' instances.
For example, a root bus A[0..2] connected through hierarchy to a child
bus B[0..2] permits A0 on the root and B0 in the child to name the same
slot. A0 in the child does not match merely because the bundle reaches
the child. If the child also has a contributing claim named A[0..2],
its A0 can match there.

A sheet pin publishes names on its parent sheet only when it is the
winning driver of its own local bus island. Even then, each parent-side
member name is attached only if a scalar signal on that parent sheet
claims it. This prevents two buses from joining through an otherwise
unused parent-side name. Matching hierarchical labels provide the
child-side member names.

A global bus name joins matching global bundle declarations throughout
the hierarchy and provides an unqualified canonical member name, but its
member name bindings are still sheet-scoped. A global declaration of
D[0..3] on one sheet does not by itself make a local D0 label on an
unrelated sheet a member of that bundle. If a scalar global D0 label
on a participating sheet binds to its member, its own global scalar
scope can then connect D0 elsewhere. This distinguishes the canonical
net name from the names and scopes that actually establish connections.

For an island containing both wires and buses, the strongest name
claim decides whether it is a scalar or bundle: a parsed bus expression
selects bundle and any scalar name selects scalar. Without a claim,
presence of a bus segment or bus-to-bus entry selects bundle. The
individual stored wire/bus item still chooses its own width field
(wire_width or bus_width) and fallback drawing layer. The mixed
geometry is an ERC conflict.

Aliases are global schematic/project metadata. The current
`schematic.bus_aliases` project map takes precedence over legacy
schematic-file `bus_alias` records when present, even if empty.
Otherwise collect legacy aliases from loaded screens into the same
global environment. Repeated definitions of a name are resolved by
the last loaded definition; identical repeated definitions are harmless.
The current engine trims surrounding whitespace from alias names and
member strings. A group member matching an alias is expanded in place,
without inserting the alias name as another group prefix.

## Net-class assignments and junctions

Resolve the exact, untranslated field name `Netclass` on local, global
and hierarchical labels and directive labels. Each nonempty
resolved value is one class name; there is no class-list delimiter.
Ordinary symbol and sheet instance properties are not net-class claims.
The native in-memory connectivity extractor can also consume sheet-pin
fields, but no supported schematic-file version serializes them.
The sheet-pin grammar accepts only at, effects and uuid after the
positional text and shape. A reader must not invent a sheet-pin property
record or inherit the enclosing sheet's properties as pin fields.
Collect every contributing class across the connected component and
deduplicate by name. Use project assignments and patterns in addition
to these schematic assignments, resolving their composite class by
the project net-class priority rules.

A rule area obtains class names from directive labels whose anchors
touch its outline (the current edge-contact tolerance is five internal
units). A directive floating strictly inside an area is not thereby
attached. Nets receive those classes where the area overlaps their
items: for wires and buses test the stroked segment against the area,
including containment; for pins and other electrical ports test the
point against the area, including its boundary. The area also tracks
overlapping symbol/sheet owner bounds for other rule-area purposes.
The segment's width for this operation is the stored stroke width,
including zero (centreline). Do not substitute the subsequently
resolved net-class width. There is therefore no class-resolution
feedback loop. A schematic rule-area polyline accepts only xy
vertices and closes them with straight edges; arc and Bézier records
are not part of its file grammar and require an explicit polygon
approximation by the author if desired.
Combine contributions from multiple areas. A directive with its own
direct electrical contact can also supply its class without an area.
The bundle's classes propagate to every member, unioned with member
class claims before composite resolution.

For a junction with no explicit colour, use the effective schematic
colour of its resolved connection's class, then the renderer's layer
colour when unspecified. A junction touching a bus has bus-junction
connectivity, so uses the bundle class rather than choosing a random
member wire. A component without a resolved connection name uses
Default for style lookup.

## No-connect flags

A no-connect flag is a contact annotation on the exact port/segment
position. It does not bridge other electrical items or break an
existing wire. It affects dangling/intentional-no-connect ERC.
In the current engine its contact with an island is recorded separately
from the electrical union, so the flag alone does not rename a
multi-pin net. A single-pin anonymous net already receives the
unconnected prefix. The legacy engine also uses the flag on a
weakly driven subgraph to force that prefix.
Engine selection is an application setting, not a schematic version
gate. A current-format file checked with the legacy engine can exhibit
the legacy behaviour.
A pin of electrical type no_connect similarly does not propagate
connectivity to others. A no-connect flag on a named or otherwise
connected net can be an ERC error rather than disconnecting it.
