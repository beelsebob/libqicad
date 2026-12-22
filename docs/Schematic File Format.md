# KiCad schematic file format

This document specifies the current KiCad schematic interchange format in `.kicad_sch` files. It is written for an independent clean-room reader and writer. It covers the S-expression schematic format, not legacy `.sch` files, project settings, or standalone symbol-library files.

A reader that edits a file must retain every unknown list at its original parent. Identity, hierarchy, cached symbols, and instance data cannot safely be recreated from rendered drawing geometry.

Shared terminology for strict reading, lossless preservation, versions, UUIDs,
and text markup is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope and conventions

The reviewed KiCad 11 writer uses `20261130`. A file is a UTF-8 S-expression. In the layouts below, upper-case words are values, square brackets are optional, and an ellipsis means repetition. These layouts are grammar, not program source.

Coordinates, sizes, line widths, and text sizes are decimal millimetres.
Angles are decimal degrees. X grows right and Y grows down. Ordinary positive
angles are counter-clockwise on screen: rotating stored point `(x,y)` by
positive `a` uses `x cos(a) + y sin(a), -x sin(a) + y cos(a)`. Thus positive
90° maps `(x,y)` to `(y,-x)`. This applies to placed-symbol rotation, labels,
text, fields, sheet pins, and other schematic `at` angles. Cached library
symbols use their symbol-library coordinate frame as specified by the symbol
format.

The root is `(kicad_sch (version INTEGER) (generator STRING) (generator_version STRING) MEMBER...)`. `generator` and `generator_version` identify the producer only. Root members may occur in any order, but a writer should put document metadata and `lib_symbols` before placed symbols.

## Lexical grammar

| Term | Accepted form |
| --- | --- |
| list | left parenthesis, head atom, zero or more atoms or lists, right parenthesis |
| quoted string | double quote, UTF-8 text and escapes, double quote |
| atom | nonempty bytes except ASCII space, tab, CR, LF, parentheses, and, from version `20240620`, vertical bar |
| number | optional sign; digits with optional decimal point; optional `e` or `E` exponent and sign |

Double quote is the only string delimiter. A quoted string cannot contain a raw line break. Readers must support escaped quote, backslash, `a`, `b`, `f`, `n`, `r`, `t`, `v`, one to three octal digits, and `x` plus one or two hexadecimal digits. There are no Unicode escapes; non-ASCII text is UTF-8.

Where a layout says `STRING`, accept a quoted string or an atom. Writers should quote all user data: names, labels, property names and values, library IDs, paths, UUID text, and references. Bare atoms are appropriate for keywords and enumerations only. An integer is valid wherever a decimal is accepted. Writers must emit finite numbers with sufficient precision to preserve their stored value; no fixed decimal count is required.

Whitespace and indentation are insignificant. A line whose first non-white character is `#` is a comment. Comments are non-semantic and need not be preserved; do not emit trailing comments after tokens.

Current booleans are `(NAME yes)` or `(NAME no)`. Do not treat omission as a third boolean value unless the particular member says so. The historical bare form `hide`, and the historical empty/presence form for selected display members, are covered in the compatibility section.

## Shared forms

| Meaning | Layout |
| --- | --- |
| ordinary point | `(at X Y [ANGLE])` |
| geometric point | `(xy X Y)` |
| named geometric point | `(start X Y)`, `(mid X Y)`, `(end X Y)`, or `(center X Y)` |
| list of points | `(pts (xy X Y) ...)` |
| UUID | `(uuid UUID-TEXT)` |
| colour | `(color RED GREEN BLUE ALPHA)` |
| stroke | `(stroke (width WIDTH) (type STYLE) [(color RED GREEN BLUE ALPHA)])` |
| fill | `(fill [(type TYPE)] [(color RED GREEN BLUE ALPHA)])` |
| custom property | `(custom_property STRING STRING)` |
| lock | `(locked yes)` |
| field autoplacement | `(fields_autoplaced yes)` |

`STYLE` is `solid`, `dash`, `dot`, `dash_dot`, `dash_dot_dot`, or `default`. `TYPE` is `none`, `outline`, `background`, `color`, `hatch`, `reverse_hatch`, or `cross_hatch`. A missing fill type means `none`; a colour may be present without a type, notably on sheets. RGB values are integer channels. A reader should retain, not reject, out-of-range sizes, widths, angles, colour channels, or alpha; KiCad normalizes some values for display rather than making them a file-validity condition. A zero width, zero junction diameter, or all-zero colour has no universally defined “default” meaning and must be retained.

`custom_property` is intentionally a small metadata pair, not the `property` form used for visible fields. It is allowed on the item types stated below. Unless a member is explicitly marked required, the layouts describe the current writer's canonical members, not a reason to reject an older record that omits a rendering or metadata member. The required structural members are `at`, `shape` where applicable, and `uuid`, plus the placed-symbol members explicitly identified as required below.

## Root members and metadata

These records belong to the schematic sheet. For project-wide drawing
settings, ERC, and per-user state, see [Where board and schematic settings
are stored](Project%20File%20Format.md#where-board-and-schematic-settings-are-stored).

| Record | Purpose |
| --- | --- |
| `uuid` | Root sheet UUID. |
| `paper` | Drawing-sheet size. `page` is legacy. |
| `title_block` | Title, date, revision, company, indexed comments. |
| `lib_symbols` | Cached library definitions. |
| `symbol`, `wire`, `bus`, `polyline`, `junction`, `no_connect`, `bus_entry` | Sheet objects. |
| `label`, `global_label`, `hierarchical_label`, `directive_label`, `text` | Text and naming objects. |
| `sheet` | Hierarchical-sheet symbol. |
| `arc`, `circle`, `rectangle`, `bezier`, `ellipse`, `ellipse_arc` | Graphic shapes. |
| `text_box`, `table`, `image`, `rule_area`, `group`, `bus_alias`, `net_chain` | Other sheet objects or schematic-wide state. |
| `sheet_instances`, `symbol_instances`, `embedded_fonts`, `embedded_files` | Hierarchy and embedded-resource state. |

Paper is `(paper STRING [WIDTH HEIGHT] [portrait])`; custom paper uses the name `User` and width/height. A title block is `(title_block [(title STRING)] [(date STRING)] [(rev STRING)] [(company STRING)] [(comment INTEGER STRING)]...)`.

## Text, fields, labels, and effects

An effects record is `(effects (font (size HEIGHT WIDTH) [(face STRING)] [(line_spacing NUMBER)] [(thickness WIDTH)] [(bold yes)] [(italic yes)] [(color R G B A)]) [(justify [left|right] [top|bottom] [mirror])] [(hide yes|no)] [(href STRING)])`. The `href` child is a URL string. `left`/`right` and `top`/`bottom` are independent alternatives; their absence means centred. See [label and sheet-pin visibility](#label-and-sheet-pin-visibility) for the handling of `hide` on schematic text objects. Fields use their own sibling `hide` member.

A visible field is `(property [private] NAME VALUE (at X Y ANGLE) [(hide yes|no)] [(show_name yes|no)] [(do_not_autoplace yes|no)] [(effects ...)] [(custom_property NAME VALUE)]...)`. The `at` triple is required for a current field. `private` is a positional bare atom before the name. `hide yes` means invisible. Standard field names are opaque strings to an interchange implementation, except that sheets use the exact keys `Sheetname` and `Sheetfile` to identify their display name and child file respectively.

Text and label records have positional text first:

`(text STRING (exclude_from_sim yes|no) (at X Y ANGLE) (effects ...) (uuid U) ...)`

`(label STRING (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

`(global_label|hierarchical_label STRING (shape SHAPE) (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

`(directive_label STRING (length LENGTH) (shape SHAPE) (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

Sheet pins use `input`, `output`, `bidirectional`, `tri_state`, or `passive`. Global, hierarchical, and directive labels also accept `dot`, `round`, `diamond`, and `rectangle`; `no_connect` is not a valid label or sheet-pin shape. For labels, angles are stored as the four cardinal directions: `0`, `90`, `180`, or `270`; a writer must use those values. Text and label records may additionally carry `(locked yes)` and `(custom_property NAME VALUE)`. `fields_autoplaced` is a boolean marker emitted as `yes` when field placement was automatically or manually recorded; its omission means no such placement record.

### Label and sheet-pin visibility

KiCad 10.0.0, the reviewed 10.99.0 source and the reviewed KiCad 11
source accept `(hide yes)` and `(hide no)` inside the effects of a
`label`, `global_label`, `hierarchical_label`, `directive_label`
(also written `netclass_flag`), or sheet `pin`. On load, the four
label types are visible regardless of this value. Schematic graphic
`text` is likewise visible. A sheet pin retains the visibility
setting for the loaded session. A native save omits this effects
member on all five types, so a hidden pin becomes visible when the
saved file is reopened. A reader can accept all five forms without a
parse error, ignore the value for labels, and apply it for a loaded
sheet pin. A source-preserving editor can retain the original
spelling if round-tripping the input syntax.

KiCad 8 and 9 could write these visibility settings through the
**Edit Text and Graphics Properties** dialog. Its **Visible** control
applied to global and hierarchical labels, sheet pins, and labels in
the selected wire or bus scope. Current KiCad applies that control to
fields. A modern file can therefore inherit object-level `hide`
from an older editor or receive it through an external edit.

| Item with `(hide yes)` in the input | Normal schematic editor | Native plot |
| --- | --- | --- |
| Local label | Draws its text. | Draws its text. |
| Global label | Draws its text and normal outline. The outline is sized from the resolved label text. | Same. |
| Hierarchical label | Draws its text and flag. | Same. |
| Directive label | Draws the stem and mark when directive labels are shown. An ordinary directive has an empty text string. | Draws the stem and mark. |
| Sheet pin | Draws the flag. **Show Hidden Fields** can reveal the pin text in the hidden-item colour. | Draws both flag and text. |

The table covers ordinary on-screen rendering. Applicable editor
connection indicators can still be drawn. Printing through the native
PDF route follows the plot column. The direct printer and its preview
use the editor's text visibility, including the **Show Hidden Fields**
setting. This is the printing path used by KiCad 10.0.0. In the reviewed
KiCad 11 source the PDF route is the default where supported.

Label fields follow their individual visibility. The **Show Hidden
Fields** setting can reveal hidden field text on screen. Intersheet
references follow the project setting
`drawing.intersheets_ref_show`, even when the label effects or the
stored field visibility say `hide yes`. See [intersheet
references](#intersheet-references).

Visibility has no effect on a name, connection anchor, hierarchy
match, or directive attachment. Netlist generation, schematic-to-board
update and ERC use the same connectivity and directive properties.
Dangling or single-pin labels, competing names on one net and
similar-label checks use their ordinary rules regardless of `hide`.

## Cached library symbols

`lib_symbols` contains library-definition symbols: `(lib_symbols (symbol CACHE-NAME LIBRARY-MEMBER...) ...)`. Cache names must be unique within the schematic file. The placed symbol looks up its nonempty `lib_name` when present, or its full `lib_id` otherwise. `lib_id` continues to identify the external library symbol. Important library members are:

| Member | Layout and meaning |
| --- | --- |
| inheritance | `(extends PARENT-LIBRARY-ID)` |
| power status | `(power)`, `(power global)`, or `(power local)` |
| pin names | `(pin_names [(offset LENGTH)] [(hide yes|no)])` |
| pin numbers | `(pin_numbers [(hide yes|no)])` |
| body styles | `(body_styles [demorgan] [STYLE-NAME...])` |
| assembly flags | `(exclude_from_sim yes|no)`, `(in_bom yes|no)`, `(on_board yes|no)`, `(in_pos_files yes|no)` |
| other flags | `(duplicate_pin_numbers_are_jumpers yes|no)`, properties, associated footprints, pin maps, and nested bodies |
| embedded resources | `(embedded_fonts yes|no)` and `embedded_files` belong to the outer cached definition. |

`power` with no value means global; the bare values, when present, are `global` or `local`. The four assembly flags are explicit yes/no in a current file. `pin_names`’ `offset` is a length. `body_styles` contains the optional bare atom `demorgan` followed by zero or more style names.

Each nested body is another `symbol`: `(symbol BODY-NAME GRAPHIC-OR-PIN...)`.
Its current name is `ITEM-NAME_UNIT_STYLE`, where `ITEM-NAME` is the item
component of the outer `CACHE-NAME`, with its library nickname and the
first separating `:` removed.  Thus the body of cached
`74xGxx:74AHCT1G125` is `74AHCT1G125_1_1`, not
`74xGxx:74AHCT1G125_1_1`. A local cache name such as
`74AHCT1G125_1` gives the body name `74AHCT1G125_1_1_1`.
`UNIT` and `STYLE` are decimal integers. Unit `0` is common artwork shared by
all units; positive units are the numbered logical units. Style `1` is the
normal body style, with other integers selecting the style indexed by
`body_styles` or the De Morgan alternative. This naming convention is the
storage of body unit and style: there are no separate child members.

This has been the S-expression schematic-cache spelling since the format's
first current baseline; it is not a version-gated change. A strict semantic
reader accepts the `ITEM-NAME_UNIT_STYLE` spelling only. A full cached-ID
prefix is malformed input, not an alternate canonical spelling. A lenient
lossless reader may retain such a body verbatim with a diagnostic, but must
not give it precedence over a valid body or silently treat the two spellings
as the same unit/style. Current writers always emit the item-name form.
Native schematic caches contain flattened definitions. The native cache
loader does not link derived symbols. A cached `extends` is unsupported
inheritance metadata. A cached copy contains the full effective definition,
including inherited fields, symbol attributes, artwork and pins for all units
and body styles, and any embedded resources belonging to the definition.
Placed fields and pin UUIDs stay on the placement. In a standalone symbol
library the parent name identifies a symbol in that library.

### Library pins

A library pin has two positional bare atoms immediately after `pin`:

`(pin ELECTRICAL-TYPE GRAPHICAL-STYLE [(at X Y ANGLE)] [(length LENGTH)] [(name STRING [(effects ...)])] [(number STRING [(effects ...)])] [(hide yes|no)] [(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)] [(custom_property NAME VALUE)]...)`

`ELECTRICAL-TYPE` is one of `input`, `output`, `bidirectional`, `tri_state`, `passive`, `unspecified`, `power_in`, `power_out`, `open_collector`, `open_emitter`, `free`, or `no_connect`. The legacy spelling `unconnected` is also readable. `GRAPHICAL-STYLE` is one of `line`, `inverted`, `clock`, `inverted_clock`, `input_low`, `clock_low`, `output_low`, `edge_clock_high`, or `non_logic`. Pin angle is restricted to `0`, `90`, `180`, or `270`.

The pin name and number are not positional: each is a child list with its string first and an optional effects child. `alternate` consists of its alternate name followed by its electrical type and graphical style, all positional. A library-pin `hide` is a visibility boolean.

Library graphics use the shape forms below. If the selected cache name has
no definition, retain the placed symbol and its raw members as unresolved
data.

When replacing a placed symbol, store the replacement’s flattened definition
in the cache of the schematic file that contains the placement. Use its
`lib_id` as the cache name when available, or share an equivalent cached
definition. If another placement still uses a different definition under
that name, retain that definition and give the replacement its own cache
name. KiCad 10.0.0 reuses an equivalent local copy when it finds one.
Otherwise it uses the first free `ITEM-NAME_1`, `ITEM-NAME_2`, and so on,
without the library nickname. Write that name in the replacement’s
`lib_name` and keep its external identifier in `lib_id`. The suffix is a
writer convention. A reader uses the stored cache name directly.

## Placed symbols and symbol instances

See [Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md) for how
placed symbols exchange design data with the board.

See [Schematic Annotation](Schematic%20Annotation.md) for how the editor
assigns and clears instance references.

A placed symbol is `(symbol [(lib_name STRING)] (lib_id LIBRARY-ID) (at X Y ANGLE) (unit INTEGER) (body_style INTEGER) [(mirror x [y])] (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (in_pos_files yes|no) (dnp yes|no) [(fields_autoplaced yes)] (uuid U) (property ...) (pin ...) [(instances ...)] [(custom_property NAME VALUE)]...)`.

`at`, `unit`, `body_style`, and all five assembly/simulation flags are required in current writer output. Symbol angle is cardinal. `unit` is the logical unit selected for this instance. An explicit `0` leaves the unit unfiltered in native plotting. The integer `body_style` selects the cached body style: `1` is normal, `2` is the De Morgan alternative when present, and higher values select named styles. `mirror` contains one or both bare axes, so `(mirror x y)` is valid. A strict current writer must reject a non-cardinal placed-symbol or label angle; a lenient lossless writer may retain it unchanged, but must not round it.

For a valid ordinary placement, select a unit and a body style supported by
the cached definition. KiCad 10.0.0 reads both selectors as integers and
does not clamp an unsupported positive value on load. Preserve the value
on a lossless read. For a sheet instance, use its effective unit selection.
If a positive selection has no matching body or pins, only the parts
common on that axis can appear, subject to the other selector. The
annotation check can report `extra_units` for a unit above the
definition’s count.

A placed pin is exactly `(pin PIN-NUMBER (uuid U) [(alternate ALTERNATE-NAME)])`. Its UUID is the placed pin's own persistent identity; it is not, and does not bind to, a library-pin UUID. The pin number selects the corresponding pin in the referenced library symbol. It supplies neither geometry nor electrical type. A `uuid` unexpectedly present on a library pin is unknown data and must be preserved as such, not used for this association.

After replacement, write a placed-pin record for each pin in the replacement
definition applicable to the placed body style, including common pins. In
KiCad 10.0.0 this includes pins in other units because the same placed
symbol record can serve sheet instances with different unit selections.
The pin number is a string. More than one pin can carry the same number,
so keep distinct records and UUIDs in that case. The format requires no
pin-number sort. Preserve the existing order on a lossless round trip.

KiCad 10.0.0 retains placed-pin UUIDs by matching the full pin number
first. It can then reuse UUIDs from unmatched old pins for unmatched
replacement pins, writing the replacement numbers. This reuse does not
establish electrical correspondence. Unmatched replacement pins with no
old record to reuse get new UUIDs. Surplus old records are omitted. The
format does not require the writer to reuse an unmatched UUID or encode a
tie-break among repeated numbers.

Symbol instance data, when present on the symbol, is `(instances (project PROJECT-NAME (path UUID-PATH (reference REFERENCE) (unit INTEGER) [(variant ...)]... )...)...)`. Within a symbol variant, current members are `(name STRING)`, flags using the same explicit booleans, `(field (name STRING) (value STRING))`, `(symbol_override LIBRARY-ID)`, and [pin-map overrides](#pin-map-overrides). A reader that does not implement variants must preserve every variant list unchanged.

### Placed-symbol visibility

The placed `symbol` record has no whole-symbol `hide` member. The
examined native readers from KiCad 6 through KiCad 10, the 10.99.0
source, and the reviewed KiCad 11 revision reject a schematic file
containing `(hide yes)` or `(hide no)` directly inside a placed
symbol. They also reject bare `hide` and `(hide)` there. This applies
at any position, including after `dnp`. The examined editors have no
whole-symbol visibility setting that writes this member. A native
save writes no member for it. A file containing it must be corrected
before KiCad can load and resave that file.

A strict KiCad reader reports an unrecognized placed-symbol member.
A permissive lossless reader can retain it as unknown data. A writer
producing a KiCad-compatible file omits it. Field visibility belongs
to the individual `property` records. Pin visibility and pin-name
and pin-number display belong to the [library symbol
definition](Symbol%20File%20Format.md#root-symbol-members).

If a permissive reader ignores the unknown member for evaluation,
treat the placement as ordinary. Draw its body, pins, fields and DNP
mark according to the usual editor, plot and printing rules. Apply the
normal eligibility rules for the PDF `Symbols` outline and property
popups. Connectivity, netlists, BOM and position files, board update,
simulation, annotation and ERC use the ordinary placement data. Test
rule-area contact against the usual bounding rectangle of the body,
pins and visible fields, as described under [effective rule-area
flags](#effective-rule-area-flags).

### Pin map overrides

The placed-symbol record and each of its instance-path variant records
may contain:

```
(pin_map_override
  (mode library_default|named_map|identity|delegate)
  [(map MAP-NAME)]
  [(edit PIN-NUMBER PAD-NUMBER)]...)
```

The vertical bars and brackets denote alternatives and optional members,
not literal tokens. Modes are unquoted keywords. Names and numbers are
strings, canonically quoted. The mode defaults to `library_default`;
`map` stores a named map selection, and each `edit` stores one sparse
pin-to-pad replacement. Readers accept these child members in any
order. Repeated mode or map members use the last value; edits retain
order and the first matching pin edit is used. A writer emits mode,
then a nonempty map name only for `named_map`, then edits in stored
order. The map name has no effect under other modes and is intentionally
omitted from canonical output for them, even if it was present on
input. Omit the entire override when its mode is `library_default`
and it has no edits. In canonical current output, place the base
override directly after the symbol's `dnp` member, before optional
`passthrough`, `locked`, `fields_autoplaced`, UUID, fields, pins and
`instances`. Within a variant, the override follows the other variant
attributes, fields and any `symbol_override`.

For an active variant, if the instance has a record for that variant,
use that variant's entire pin map override. On reading a variant,
initialize that override from the placed symbol's base override, then
replace it if the variant contains an explicit `pin_map_override`.
Consequently an omitted override inherits the base; an explicit
`(pin_map_override (mode library_default))` resets it. Without a
matching variant record, use the placed symbol's base override. The
native writer omits default-mode/no-edit overrides even in a variant,
so an explicitly reset variant can revert to base mapping on native
write/read when the base has a non-default override. A `delegate` override on a later unit resolves to
unit 1's override for the same base component reference, compared
case-insensitively, including the corresponding active variant. Search
sheet instances in hierarchy order and use the first matching unit-1
placement. If unit 1 is unavailable or improperly delegates, use
library default. Canonical delegates have no map or edits.

Resolve the effective library pin-map/associated-footprint bundle as
specified in [Symbol File Format](Symbol%20File%20Format.md#footprint-associations-and-pin-maps).
`named_map` selects that exact named map if present. `library_default`,
or a missing named map, selects the first association whose complete
footprint ID equals the instance's assigned footprint, and uses its
named map if present. `identity` bypasses both maps and sparse edits.
Except in identity mode, a matching sparse edit wins over a map's entry.
Then use an exact pin-number map entry if present. Otherwise fall back
to the pin's own number, checking for an exact or expanded stacked-pin
identity against available pad numbers when an actual footprint is loaded.

## Sheets and sheet instances

A hierarchical sheet is `(sheet (at X Y) (size WIDTH HEIGHT) (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (dnp yes|no) [(fields_autoplaced yes)] (stroke ...) (fill ...) (uuid U) (property ...) (pin ...) [(instances ...)] [(custom_property NAME VALUE)]...)`.

Its child file is the value of property `Sheetfile`, normally interpreted relative to the parent schematic. Its display name is property `Sheetname`. A sheet pin is `(pin TEXT SHAPE (at X Y ANGLE) (uuid U) (effects ...))`. Here `TEXT` is positional and `SHAPE` is the positional bare shape atom. Sheet pins can use the five shapes listed for labels. Sheet pins have no serialized fields or property members in any supported version.

Per-sheet instance data is `(instances (project PROJECT-NAME (path UUID-PATH (page PAGE) [(variant ...)]...)...)...)`. At the root, current writers emit `(sheet_instances (path UUID-PATH (page PAGE)) ...)`. An empty root path is serialized as `"/"`. A non-root canonical sheet path begins with `/` and contains slash-separated sheet UUIDs. Treat it as an identity path, not a filesystem path.

### Multiple top-level sheets

The project's `schematic.top_level_sheets` lists the top-level files.
When loading the declared project hierarchy, a non-nil project entry's
`uuid` supplies the leading UUID of that sheet's instance paths, even
if the file header contains a different UUID. An all-zero entry keeps
the UUID loaded from the file. The file's header UUID still identifies
the schematic document and is written from that document's UUID. The
native loader does not warn specifically about the mismatch or rewrite
existing instance paths as part of applying the project override. Paths
that use the displaced UUID may therefore fail to match. A standalone
schematic load uses the file UUID. The shared headless loader likewise
uses the file UUID on its single-file fallback path, and applies the
project override when loading the declared multi-root hierarchy.

Every top-level file stores its own page, including the second and
later top-level sheets. Its root-level record uses the empty parent path,
for example `(sheet_instances (path "/" (page "5")))`. Here `/` selects
that file's own root instance, independently of the UUID at the start of
symbol or descendant sheet paths. The project entry stores no page
number. A top-level sheet's index in the project list does not set its page.

### Load-time page number repair

KiCad assigns missing page numbers and repairs duplicates across the
complete hierarchy, including in command-line schematic plots, ERC and
netlist exports. It numbers the hierarchy from 1 if all pages are missing.
Otherwise it reserves every existing nonempty page string, keeps the
first claim to each string, and gives each missing or duplicate entry
the lowest unused positive decimal page number. Duplicate detection
compares the exact strings, so `1` and `01` can both be kept.

Repair scans the project's global page-number order. The page
comparison distinguishes equal numeric values by their exact spelling,
so `01` sorts before `1`. For equal page strings, KiCad uses the
depth-first position assigned separately within each top-level tree.
The root comes first, and sibling sheet symbols are visited by ascending
anchor X, Y and UUID. When positions also match, the lower native
UUID-path hash comes first. This tie can occur in an ordinary load,
including when two roots claim the same page. It can decide which path
keeps the original number and thereby affect the order after repair.

With identical paths and a fixed KiCad build, the hash order is stable
across runs unless the hashes collide. There is no further comparator
key for a collision. Builds can differ in hash order. An independent
reader can document project-list order as its own convention for this
tie.

The command-line jobs apply these changes in memory. A plot's
`--pages` selection matches the resulting page strings.

## Plotting and page semantics

This section specifies which stored schematic data contributes to a plotted
page.  It intentionally does **not** prescribe the visual design, proportions,
or exact glyph construction of pin decorations, labels, no-connect marks,
junctions, or DNP markers.  A renderer may give those conventional marks its
own compatible appearance.

### Pages and drawing sheets

A complete schematic plot has one page for every `SCH_SHEET_PATH`: every
hierarchical sheet *instance*, including the root, produces a page.  Thus a
single child file reached through two sheet symbols produces two pages, with
the instance-specific reference, field, page, and sheet values resolved anew
on each page.

KiCad 11's PDF plotter sorts the hierarchy by the effective sheet `page`
values after [load-time repair](#load-time-page-number-repair). A parent
precedes all of its descendants. At the first divergence between two paths,
the two sibling page strings determine the order of their subtrees.

PDF plotting and the global hierarchy use the same page-string comparison
in the reviewed KiCad 11 source. Signed integers sort by numeric value,
before non-integers. Non-integers use case-sensitive natural order, so
`A2` sorts before `A10`. If either comparison ties for distinct strings,
compare the exact spelling lexically. Thus `01` precedes `1`, and
`x01` precedes `x1`, regardless of where the sheet symbols are placed.
KiCad added the spelling tie-break in `8b909e8a7`. KiCad classifies
integers using the native `ToLong` conversion. An empty string still
present at comparison time sorts after integers and before nonempty
non-integer strings.

Identical page strings fall back to the original depth-first virtual-page
order, then the native sheet-path hash. The initial walk visits parents
before children, with child sheet symbols sorted by anchor X, then Y, then
UUID. As plotting orders whole subtrees, sibling `B` on page `3` and
all its descendants precede sibling `A` on page `5` and its descendants,
including any child of `A` on page `2`. A selected-pages plot filters
the sorted list by the exact effective page string. A current-sheet plot
contains only the selected instance. In KiCad 10.0.5, command-line SVG
export with `--pages` takes the current-sheet path instead. The PDF
export in that release applies the page filter.

The global hierarchy supplies [annotation](Schematic%20Annotation.md#order-and-numbering),
netlist sheet traversal and ERC report sheet order. It compares each
instance's own page string across the whole project, allowing descendants
of different branches to interleave. The initial depth-first number
starts at 1 for each top-level tree. After the global sort, KiCad assigns
consecutive virtual page numbers across the combined hierarchy.

The native PDF writer also creates a page outline independently of the
hierarchical-link option. A page is titled `SHEETNAME (Page PAGE)` when it has
a sheet name, otherwise `Page PAGE`, and is nested below the outline entry of
its parent page. This is a PDF presentation detail rather than an additional
file identifier: duplicate parent titles make the native parent lookup
ambiguous. `pdf_hierarchical_links` controls clickable navigation objects in
the plotted sheet symbols and hierarchical labels, not whether that page
outline exists.

The ordinary root page uses its sheet-name field, normally initialized to
`Root` by native loading. PAGE is the stored instance page string, not its
position in the ordered PDF. The hierarchical-link option creates direct
links from sheet objects and sheet pins to their child page, and from
hierarchical labels to the parent page when present. Local and global labels
do not receive those direct links. Their property popups and the global
label intersheet-reference field's page-link menu are separate annotations.

Each page outline also contains up to two named groups, normally
`Hierarchical Labels` and `Symbols` (localized by the application).
The Symbols group lists the displayed references of plotted non-power
symbols, including unit suffixes where applicable. The Hierarchical
Labels group lists the resolved displayed text of hierarchical labels.
Each entry navigates to the bounding rectangle of its object on that
page. Group entries navigate to the page itself. Within each group,
entries are sorted lexically by title, not by position or numeric part
of a reference. Empty groups are omitted. The groups precede child
page entries that are subsequently added to the page outline.

With PDF property popups enabled, clicking a normal symbol offers its
nonempty resolved field values and library keywords, including fields
whose text is hidden. A sheet offers a direct link to its child page
when hierarchical links are enabled, otherwise its popup includes
the child-page link and sheet fields. A hierarchical label links
directly to its immediate parent page if present; a sheet pin links
to its child page. These links take precedence over the label/pin
property popup. A local/global label can instead offer a popup
containing its resolved net name, effective net class and field values.
The global label's separately drawn intersheet-reference field offers
links to its referenced pages. There is no general direct link from
one global/local label to another.

An input `(hide yes)` leaves hierarchical-label outline entries,
parent and child navigation links, and property popups eligible for
export. These annotations use the label or pin's normal body bounds.
The local-label body includes its measured text and anchor, and the
hierarchical-label and sheet-pin bounds include their text extent.
Intersheet links use the intersheet field's own bounds. Global labels
with `hide yes` participate in the usual intersheet page lists in
both directions.

A label or sheet pin may carry an explicit `href` for the editor.
The editor's text hyperlink is available when that text is drawn.
A hidden pin's flag alone does not supply a text hyperlink. An
explicit `href` on these items does not create a PDF link. The PDF
navigation and property annotations above have their own targets.

Each page uses the `paper` setting of the screen/file shown by that sheet
instance, including a `User` page's stored dimensions and orientation.  The
absence of a `paper` record has KiCad's normal page default, A4 landscape.
An export job may request `auto` (this per-screen paper), `A4`, or `A`; the
latter two retain the screen's orientation and scale the plotted sheet to fit.

The active project's schematic drawing-sheet file supplies the worksheet.
For a job, a nonempty `drawing_sheet` setting successfully loaded by the job
overrides that project setting; an explicit `empty.kicad_wks` project setting
suppresses the worksheet.  The worksheet is evaluated once per plotted
instance.  Its page variables use that instance's page number, total page
count, sheet name, human-readable sheet path, and the filename of that
instance's screen.  The page's title block is the current screen's own
`title_block`; a missing child value is empty, not inherited from the root
screen's title block.  In ordinary schematic text, `${#}`, `${SHEETNAME}`, and
`${SHEETPATH}` likewise use the current instance.  `${##}` is the hierarchy's
total sheet count, not the count remaining after page selection.

Render the worksheet using the [Worksheet File Format](Worksheet%20File%20Format.md)
coordinate, repeat, anchor, margin, text-substitution and page-option rules.
If no custom layout is selected, use the application's built-in standard
worksheet. An empty layout explicitly allowed to remain empty draws nothing.
The worksheet occupies the schematic's actual paper rectangle, from (0,0)
to (paper width,paper height), using X right and Y down, before any common
plot scaling to the output paper. The title block is worksheet text and
geometry, with its variables resolved from that instance's title block and
project context. It has no independently positioned schematic rectangle.
For worksheet `page1only` and `notonpage1`, the first page is virtual
page 1 in the complete project's page-number hierarchy. If the plot
omits that instance, `page1only` draws on none of its pages and
`notonpage1` can draw even on its first output page. Draw worksheet
bitmaps first, then its remaining generated items in worksheet order, before
the schematic item passes. Use the worksheet layer colour (black in
monochrome), with explicit worksheet text colours in colour output. Plot
worksheet line/rectangle/polygon and text widths at least as wide as the
renderer default pen width.

The schematic plot has no editor grid, cursor, selection/highlight
overlays, or separate page-border primitive. The optional page
background is a rectangular colour fill, not a drawn frame. The
worksheet supplies the visible page frame and title block. Disabling
it or selecting the empty worksheet leaves no frame, apart from
explicit items drawn in the schematic. ERC markers are editor-only
and are not plotted. Persisted ERC exclusion data does not generate
plotted markers.

### Placed symbols, pins, and fields

A placed symbol draws library artwork and pins whose library `unit` is either
`0` (common) or the placed symbol's selected `unit`, and whose `body_style` is
either `0` (common) or the placed symbol's selected `body_style`.  The normal
placed body style is `1`; `0` is the library item's all-style value, not the
normal placed-style number. An absent placed body style defaults to 1; an
explicit 0 selects artwork of all styles in native plotting, just as an
explicit unit 0 selects artwork of all units. For a particular sheet instance
the matching instance path's `unit` takes precedence over the placed `unit`;
the latter remains the fallback when no instance entry matches.

Library geometry is transformed in this order: first apply the placed-symbol
rotation, then apply the mirror in page axes about the symbol's anchor, then
translate by the placed symbol's `at` position. `mirror x` negates the
rotated Y component; `mirror y` negates the rotated X component. In particular,
at 90 or 270 degrees the reflection exchanges axes relative to a local-first
reflection. Applying both is equivalent to a further 180-degree rotation.

Symbol fields are already placed in schematic/page coordinates.  The symbol
transform does not move their stored anchors.  KiCad does, however, derive
their effective text orientation and justification from the parent symbol's
rotation and mirror while drawing, so that a field stays attached and legible.
The stored field `at`, effects, and justification remain the authoritative
file data; do not rewrite them merely to record a drawing-time adjustment.

When Change Symbol or Update Symbol from Library resets field positions,
KiCad 10.0.0 takes the library field’s offset from the library symbol
origin, applies the placed symbol’s rotation and mirrors, and adds the
placed symbol’s anchor. Convert the library’s Y-up coordinates to Y-down
when forming the offset. Write the result as the field’s absolute page
`at` position. Field autoplacement can subsequently move the field.
Resetting position does not itself reset text style or visibility.

For symbol fields, a quarter-turn of the owner interchanges horizontal and
vertical text. The displayed text remains readable and unmirrored. Reflect
the justification as needed to keep the text on the transformed side of its
anchor. Library pin text likewise uses horizontal or readable vertical text.
Use the same page-axis mirror order when transforming the field's local
text box to determine those sides. Its serialized anchor is already in
page coordinates.

In plots, symbol fields use the centre of their transformed text bounding
box for the drawing anchor, with centred horizontal and vertical
justification. This preserves the original text's extent on the intended
side while keeping its glyphs readable. For symbol library graphic text,
transform its local anchor and select horizontal or vertical orientation
according to the transformed text axis. When that axis reverses, swap
left and right justification; when a reflection reverses the multiline
stacking direction, swap top and bottom justification accordingly.
Pin names and numbers use the transformed pin direction and the
readable horizontal or vertical pin-text placement rules below.

Ordinary local/global/hierarchical labels and sheet pins use readable
horizontal or vertical text, with the justification determined by
their extension direction. Free schematic text has its angle normalized
on loading to horizontal (0) or vertical (90), nearest cardinal axis:
after normalization to [0,360), intervals [0,45], (135,225] and
[315,360) become 0; other angles become 90. The stored text
justification is read independently. Text boxes retain their supplied
angle and line layout; a symbol-owned text box transforms its corners
and swaps horizontal/vertical orientation for a quarter-turn.
The schematic effects parser accepts a mirror justification atom for
compatibility but ignores it; it does not request mirrored glyphs.
An owner's mirror transforms placement and justification, not the
glyph outlines. In ordinary cardinal text, vertical reading is bottom
to top.

Only a visible field with nonempty resolved text is drawn.  A library pin is
drawn only when its own `hide` is false and the renderer has not globally
suppressed hidden pins.  `pin_names hide` and `pin_numbers hide` suppress the
corresponding text on every selected pin.  An empty pin name or number is not
drawn.  The historical literal `~` meant an empty pin name or number only
before version `20250318`; in a current file it is ordinary text.  There is no
separate plotting rule which hides a Value field on a power symbol or a
Reference beginning with `#`: visibility is controlled by the field itself.

Standard schematic plot jobs and the plot dialog explicitly disable
hidden pins and hidden fields; editor visibility preferences do not
change this. Pin names and numbers suppressed by the library's
pin_names/pin_numbers hide flags stay suppressed in plots.
Private library items are skipped. A force-visible field can pass the
initial field visibility test, but the standard plot still suppresses a
field whose visibility flag is false. Standalone symbol-library SVG
export has a separate include-hidden-pins option, which uses the
normal pin and text colours when enabled; that is not a schematic
plot option.

A nonzero library `pin_names offset` selects the inside-name layout: the name
is placed from the pin's inner/body end by that offset.  A zero offset selects
the outside layout alongside the pin.  Pin names and numbers are laid out on
opposite sides of the pin line when both are shown; with only one text it uses
the name-side layout.  Their exact clearance, font metrics, stacked-number
layout, and decoration geometry are renderer policy rather than serialized
geometry.

For pin decorations let B be the body end and e the unit vector toward the
connection anchor. The inversion circle has centre B+r*e and radius r, and
the pin line starts at B+2r*e. A clock triangle has base transverse to the
pin at B (half-width r) and tip B-2r*e. Falling-edge clock instead points
outward to B+2r*e, where its straight pin line starts. An inverted clock
combines the circle with the inward triangle. Active-low input adds a
right-angle flag from B+2r*e extending 2r to the upper side for horizontal
pins or left side for vertical pins, then returning diagonally to B. The
clock-low shape combines this with the inward clock triangle. Active-low
output uses the diagonal from B displaced 2r to that same side to B+2r*e.
Non-logic uses an X centred at B with half-width and half-height r.
The project's nonzero `drawing.pin_symbol_size` supplies r. Otherwise an
external decoration uses half the number text size, and a clock triangle
uses half the name size (number size if the name size is zero).

For pin text alongside the line, the perpendicular clearance from its
centreline is the default text pen width plus 4 mil plus
round(24 * `drawing.text_offset_ratio`) mil. The text is centred along the
pin length. The upper side of horizontal pins and left side of vertical
pins are the primary sides. With inside names, numbers use the primary
side and names extend inward from B by the stored pin-name offset. With
outside names and numbers, names use the primary side and numbers the
opposite side. If only one is visible it uses the primary side.

For a placed pin, an `alternate` names the matching library alternate.  It
replaces the effective pin name, electrical type, and graphical style; it does
not create independent placed-pin geometry.  A renderer that cannot resolve
the named alternate must retain the placed-pin record and use no invented
alternate geometry.

### Graphics, colours, and draw order

The plot performs a background pass over the selected symbol artwork of all
applicable units/styles before its foreground pass. Common unit 0 artwork
participates in both passes according to its own fill and stroke. In both
page passes the relative order of the major item kinds is sheet, symbol,
directive label, rule area, hierarchical label, global label, local label,
table, wire/bus/graphic line, bus entries, then no-connect flags. Fields and
pins belonging to a symbol or sheet are drawn as part of that owner. The DNP
cross belongs to the owner's foreground rendering. Junctions follow the
ordinary passes and the symbol-overlap field/pin redraw.

The native page background pass visits every item, but placed symbols
return without drawing in that pass. During the page foreground pass
each placed symbol performs its own local background and foreground
passes in succession. Its background fill can thus cover an earlier
symbol. After the ordinary page passes, repeat the fields (including
their local-power icon where applicable), selected pins and DNP cross
of every symbol whose full bounding box overlaps another symbol's.
The symbol body's other artwork is not repeated. Junctions follow
this redraw.

For software-stroked lines, let W be the effective stroke width, D the
project dash-length ratio (default 12) and G the gap ratio (default 3).
Centreline dash length is W*max(D-1,1), dot length is 0.2W, and gap length
is W*max(G+1,1). The style sequences are dash-gap, dot-gap, dash-gap-dot-gap,
and dash-gap-dot-gap-dot-gap. Plot backends may implement their own dashes.
For schematic shape hatching the hatch stroke width is half the effective
shape width (integer internal units), and the spacing parameter is forty
times the hatch stroke width, or approximately twenty times the shape width.

Free text boxes, free text and ordinary graphic shapes follow no-connect
flags in that order (descending item type). Images on the page precede
both main passes. A bitmap belonging to a symbol is drawn in that symbol's
background pass. The background pass draws background and explicit-colour
shape fills and hatch patterns, including page-level graphics and text-box
fills, as well as sheet fills. The foreground pass draws strokes and
outline-colour fills. In monochrome plots background body fills are omitted;
colour fills with a visible stroke are also omitted. The symbol overlap
test uses the full axis-aligned symbol bounding box, including pins and
visible fields.

`fill` has these file meanings: `none` is unfilled; `outline` fills with the
item's effective stroke colour; `background` fills with the schematic body
background colour; and `color` fills with its stored colour (or the item's
layer colour where that colour is unspecified).  `hatch`, `reverse_hatch`, and
`cross_hatch` are valid schematic fills from version `20250222`.  The file
stores only the mode, not a pitch, phase, or line geometry; those modes must
be retained and a renderer supplies its own transform-consistent pattern.

A stored stroke width of zero means the effective default width.  For ordinary
graphics that is the schematic default line width; for library-symbol graphics
it is the symbol line-width setting.  A negative historical width disables
the stroke.  An all-zero stored colour is unspecified and resolves to the
relevant stylesheet/layer colour.  A wire or bus with no explicit width,
colour, or non-`default` style instead obtains those values from its effective
net class after connectivity has resolved it.  Explicit wire/bus values take
precedence over the net class.  A non-connectable graphic with `default` style
is solid; a connectable wire or bus with `default` style receives its net
class's style.  The other stored style names are `solid`, `dash`, `dot`,
`dash_dot`, and `dash_dot_dot`.

Resolve the wire or bus connection in its current sheet instance first,
including hierarchical connectivity and the selected net-name driver
(labels, power symbols and automatically named pin nets). Apply the
project's net-class assignments and patterns to the resolved full name
using the [Project File Format](Project%20File%20Format.md#net-settings)
composite-class rules. Where no connection name exists use Default;
an automatically named connection is still a named net for this lookup.
The selected class supplies wire_width or bus_width, schematic colour
and line_style. The numeric line_style values are -1 default, 0 solid,
1 dash, 2 dot, 3 dash_dot and 4 dash_dot_dot.
Include schematic-local net-class assignments from resolved `Netclass`
fields on connected items and attached rule areas. Collect their names
across all subgraphs of the net; assignments on a bus also contribute
to its member nets.

### Colour ownership and precedence

The colour in an `effects` record is the colour of that record's text.  It is
not a general colour for every decoration belonging to the text object.  In
particular, a local, hierarchical, or global label's text has this resolution:
its explicit effects colour, then its effective net-class colour, then the
label or bus stylesheet colour according to its resolved connection.  The
label's flag/outline deliberately does **not** inherit the net-class colour:
it uses the explicit effects colour when present, otherwise the label-kind
stylesheet colour.  Thus an explicitly coloured label gives its text and flag
the same colour, but an uncoloured connected label can give them different
colours.  The same text/flag distinction applies to a sheet pin.  A sheet's
rectangle uses its own `stroke` and `fill`; its fields are independent text
objects and use their own `effects` colours.

Library-symbol graphics retain their own serialized stroke and fill colours
when drawn by a placed symbol.  Library text likewise retains its own text
effects colour.  A placed symbol has no member that overrides those library
colours; its fields are separate text objects whose effects colours apply only
to those fields.  Library-pin line/decorations and its name and number do not
have independently serialized colours in the current symbol grammar: their
fallbacks are the pin, pin-name, and pin-number stylesheet colours.  A pin
`name` or `number` effects record supplies text metrics, not a stored pin-text
colour for this purpose.

`bus_entry` is the bus-to-wire entry serialized by the schematic format.  It
is a wire-layer item: an explicit entry `stroke` wins; otherwise its width,
style, and colour resolve through the effective net class using the wire
members.  It is not coloured or widened as a bus merely because one endpoint
joins a bus.  (KiCad also has an internal bus-to-bus entry class; it is not a
distinct current S-expression record.)

A `net_chain`'s optional `color` is not normal plot data.  It is an
interactive-editor highlight override for the selected chain's wires; a
standard schematic/PDF plot does not apply it, so it neither replaces nor
interposes between the stored wire colour and net-class colour.

Junctions are an exception to the rule that only wires and buses inherit a
net-class colour.  A junction's explicit `color` wins; otherwise a resolved
junction uses its effective net-class colour, then its resolved junction-layer
stylesheet colour.  The file does not store whether a junction is a wire or
bus junction.  That can be resolved from connectivity and changes only the
fallback stylesheet layer; the stored zero `diameter` still means the
renderer/default junction size, subject to the net-class wire-width minimum.

The initial diameter is the explicit nonzero diameter or the project's
junction choice resolved against Default's wire width. Once connectivity
is known, increase it to at least 1.7 times the junction's own effective
net class wire width (also for bus junctions, using wire_width rather
than bus_width). This minimum applies to explicit and default sizes.
Native integer geometry truncates the minimum to internal units and
uses radius max(floor(diameter/2),1). The special initial diameter of
one internal unit bypasses the minimum (the no-junction size choice).
The bus junction fallback is the stylesheet's separate bus-junction
colour; it may be chosen equal to the bus colour by the stylesheet.

Schematic wires, buses, labels and junctions do not consult the project's
per-net `net_colors` map for their rendered colours. This applies equally
to automatic net names and bus member names. The colour theme's
override-item-colours option on the editor canvas bypasses both
explicit item and net-class colour selection. Native schematic plotting
does not honor this override for coloured wire, bus, junction and label
rendering. In a native colour plot, a wire's or bus's explicit stroke
colour and a junction's explicit colour still take precedence over
their resolved class's schematic colour; the same holds for a label's
explicit effects colour for its text. With no explicit colour, the
class colour still applies. Label outlines continue to use explicit
effects colour or their layer colour. The plot settings provide no
separate option to disable class colours while retaining different
layer colours. Monochrome is the built-in way to suppress these
colours in a plot. A colour renderer may independently offer a
layer-colours-only policy, but that is an application option.
No-connect marks and other non-connectable graphics do not acquire a
net-class colour merely by touching a net.

A `text_box` has three independent colour-bearing parts: its border uses
`stroke`, its fill follows the general `fill` rules above, and its text uses
`effects`.  A `table_cell` similarly stores a fill and text effects, but no
cell-local `stroke`: it contributes its fill/text and the enclosing `table`
draws borders and separators.  The table's `border` and `separators` records
each own a `stroke` (including its colour); no additional table-wide colour is
serialized.

KiCad's plot order is not file order.  It draws images first, then the
background pass and foreground pass of all other items sorted by item type and
layer.  A symbol involved in a symbol overlap has its visible fields and pins
overplotted after that normal pass.  Stored junctions are drawn last.  Order
between otherwise equal type/layer items is an implementation/container detail
and must not be used as a portable overlap rule.

### Connectivity marks, labels, and sheets

#### Wire and bus hop-overs

Hop-overs are generated display geometry. The stored segments, their endpoints,
and their electrical connectivity are unchanged. The project setting
`schematic.drawing.hop_over_size_choice` selects the radius multiplier for the
project's `drawing.default_line_thickness` (normally 6 mil). The radius is
independent of the individual wire or bus stroke width.

| Choice | Name | Radius multiplier | Diameter at 6 mil default |
| --- | --- | --- | --- |
| 0 | None | 0 | 0 |
| 1 | Smallest | 1.7 | 20.4 mil |
| 2 | Small | 4 | 48 mil |
| 3 | Medium | 6 | 72 mil |
| 4 | Large | 9 | 108 mil |
| 5 | Largest | 12 | 144 mil |

An absent or out-of-range choice uses the application's default schematic
choice, initially 0. The editor uses a positive radius to enable hop-overs.
Interactive plotting uses the same setting, across plot formats. A schematic
plot job (including PDF) additionally requires `show_hop_over` to be true.
A zero choice gives no visible bridge even when the job enables hop-overs.

Consider crossings of two finite straight wire or bus segments, including
wire/bus and bus/bus pairs. Graphic lines and bus entries do not participate.
The intersection must be strictly interior to both segments. Collinear
overlaps, shared endpoints and T-junctions produce no hop. A stored junction
dot is not separately tested by this geometry calculation: an ordinary
connected crossing has segments split at the junction, which excludes it.
An unsplit interior crossing with a stored junction can still acquire a hop.

The shallower segment hops: compare the absolute slopes `abs(dy/dx)` in
schematic coordinates, with vertical segments treated as infinitely steep.
For equal absolute slopes of opposite sign the negative slope hops. Thus a
horizontal wire hops over a vertical one, and of two crossing 45-degree
diagonals the one rising to the right hops. The decision is independent of
file order and applies equally to angled segments and buses.

For crossing point C and radius R, let u be the unit direction of the hopping
segment from its stored start to its end. Replace the straight interval from
`C - R*u` to `C + R*u` by a semicircle through `C + R*(sin(t), -cos(t))`,
where t is the segment's direction angle `atan2(dy, dx)` reduced modulo pi to
`[0, pi)`. With X right and Y down this bulges upwards for a horizontal
segment, and its side is invariant under reversal of the endpoints. The
centreline gap has length 2R. The native geometry rounds the two endpoints
to the schematic internal coordinate grid and truncates each midpoint offset
toward zero on that grid. The crossing itself is computed on that grid.
The crossed segment remains straight. The bridge uses the effective stroke
width and colour of the hopping segment, with a solid stroke regardless of
its dash style. The remaining straight pieces retain its resolved line
style, with the dash pattern restarted for each piece.

Crossing points are processed in increasing distance from the stored start.
KiCad suppresses adjacent duplicate crossing points during candidate
collection, before sorting. It does not merge overlapping bridges, clamp
their radii, or skip a crossing for being too close to an endpoint. Each
retained crossing receives the full radius, even if consecutive straight
pieces run backwards between overlapping bridges or beyond an original
segment endpoint.

A junction dot is drawn only for a stored `junction` record.  Connectivity can
be inferred for netlisting without creating a plotted junction.  A zero
`diameter` means the renderer's default junction diameter; it does not encode
an implied junction.  Dangling-end indicators are editor overlays: the PDF
plot path draws none for wires, labels, sheet pins, or symbol pins.

For ordinary local, hierarchical and global labels, `at` is the connection anchor. Its
cardinal angle chooses the direction away from that anchor: `0` is +X, `90` is
−Y, `180` is −X, and `270` is +Y in schematic coordinates.  The label or pin
body extends in that directed orientation.  `shape` selects the stored
electrical/graphic shape in the same orientation; it does not change the
anchor or connectivity point.  `fields_autoplaced` records placement history
only and adds no plotted object. A global label's intersheet-reference text
is a resolved field, described below.

A sheet draws its stored rectangle, effective stroke and fill, its visible
Sheetname and Sheetfile fields (and any other visible fields), and its stored
sheet pins at their own anchors and orientations.  Directive labels and rule
areas draw their ordinary stored label/boundary data.  A net-class flag is a
label/property convention, not a distinct plotted file primitive. See
[label and sheet-pin visibility](#label-and-sheet-pin-visibility) for
the appearance of items carrying `hide`. A `bus_alias` is connectivity
metadata and draws nothing by itself.

The effective DNP value is instance- and variant-sensitive: an active
variant's override replaces the placed symbol or sheet's stored `dnp` flag.
When it is true, KiCad dims the symbol/sheet and its fields and may add a DNP
overlay if that renderer option is enabled.  `exclude_from_sim`, `in_bom`,
`on_board`, and `in_pos_files` do not independently alter plotted geometry.

Dimmed symbol colours are desaturated and mixed equally with the page
background. The DNP symbol cross consists of the two diagonals of the
body bounding rectangle expanded toward the pins. If X and Y are the
maximum extensions of the body-and-pins box beyond the body box on each
axis, the expansion is x=max(0.6X,0.3Y), then y=max(0.6Y,0.3x). Round
these margins to internal units. The cross stroke is 18 mil and uses the
DNP marker colour.

Desaturation sets HSL saturation to zero, preserving lightness
(max(R,G,B)+min(R,G,B))/2 and alpha before mixing. A sheet's own DNP
state dims its border, fields and pins on the parent page; its border mixes
with its sheet fill colour. Descendant symbols are plotted according to
their own effective variant DNP flags, even when an ancestor sheet is DNP.
Inherited sheet DNP still contributes to their `${DNP}` value and assembly
status. The sheet cross uses the same expansion formula and 18 mil width
as the symbol cross, using the sheet rectangle and its full bounding box.

For local labels, the text anchor is offset above the horizontal connection
line or left of the vertical one by round(H*text_offset_ratio)+pen width,
where H is text height and the ratio defaults to 0.15. Hierarchical labels
and sheet pins instead offset along their extension direction by
round(H*text_offset_ratio)+the requested text width.

The local-label offset uses the label's effective text pen with no supplied
renderer default. The pin-text clearance uses the plot renderer's default
pen width, ordinarily the project default line thickness. For ordinary
text the effective pen is the explicit thickness if greater than one
internal unit, multiplied by 1.6 for bold stroke-font text. Otherwise
bold uses round(text width/5), and regular text uses the supplied renderer
default or, absent a positive default greater than one internal unit,
round(text width/8). Clamp the result to round(0.25*min(abs(width),
abs(height))). Outline fonts use their glyph outlines.

For hierarchical labels use the following closed polygons in units of
half the requested text height, relative to the anchor and extending left:

| Shape | Vertices |
| --- | --- |
| input | (0,0), (-1,-1), (-2,-1), (-2,1), (-1,1) |
| output | (-2,0), (-1,1), (0,1), (0,-1), (-1,-1) |
| bidirectional, tri_state | (0,0), (-1,-1), (-2,0), (-1,1) |
| passive | (0,-1), (-2,-1), (-2,1), (0,1) |

Rotate the polygon to the actual extension direction. Sheet pins use this
same geometry, but their stored angle identifies the outward-facing side:
0 right, 90 top, 180 left, 270 bottom. The flag and text extend inward from
that edge into the sheet. Exchange input and output polygon shapes for
sheet pins; the other three shapes are unchanged.

For global labels let M=round(H*label_size_ratio), normally 0.375H. The
text anchor offset along the extension is M, plus 0.75H for input,
bidirectional and tri-state shapes. Shift the anchor 0.0715H down for
horizontal labels or right for vertical labels. For a frame extending left,
let h=H/2+M, x=measured text box width+2M+pen width+3 internal units and
y=h+pen width+3 internal units. Its six successive vertices relative to
the connection are (0,0), (0,-y), (-x,-y), (-x,0), (-x,y), (0,y).
Input, bidirectional and tri-state shapes move the first vertex right by h
and then move all vertices left by h. Output, bidirectional and tri-state
shapes move the fourth vertex left by h. Close the outline and rotate it
to the label's extension direction.

Directive labels have a stem ending at a mark whose centre is the stored
pin length from the anchor. The round mark has radius `symbol_size`, the
filled dot radius 0.7 times that size, the diamond transverse half-width
twice that size and axial half-height equal to that size. The rectangle
uses the same extents with the size multiplied by 0.8. The stem ends at
the near axial edge of the mark.

The directive stem length is serialized as `(length L)`. Its mark size
is fixed at 20 mil for file-based rendering; there is no serialized
symbol-size member in the schematic directive-label grammar. Directive
labels have no separately drawn primary text: their visible properties
use their stored field anchors, effects and justification. For automatic
placement let S be the mark size (twice for diamond and rectangle), M the
text offset (1.5 times for italic), and L the stem length. In the default
downward-stem orientation the first field is at (S+M,L) from the anchor,
horizontal and left-justified; for an upward stem use (S+M,-L).
For stems to the left or right use (-L,-S-M) or (L,-S-M), respectively,
vertical and left-justified. For subsequent nonempty fields decrease L
by the preceding field height plus M.
The directive stem directions for stored angles 0, 90, 180 and 270 are
up, left, down and right, respectively.

### Text resolution and layout

#### Default and substitute fonts

An explicit font face in effects requests that face. Without it,
schematic text uses the renderer's default font, which can be supplied
by the plotting application (the native CLI has a font-name override).
The default native application font is KiCad's built-in Newstroke
stroke font. Its glyph artwork and individual advance widths are
font data, not part of the schematic file format. The KiCad
distribution includes that data in its Newstroke font resources, with
their accompanying licensing information. An independent renderer
may use an independently licensed substitute font; matching every
Newstroke contour and advance is needed only for exact visual
reproduction. This document does not reproduce the font artwork.

Use the requested text width and height independently when scaling
glyph metrics. Newstroke is proportionally spaced: glyph advances
are per-character metrics, not a fixed multiple of the requested
width. Its native normalized glyph coordinate unit is 1/21 of the
requested glyph size. A substitute should preserve the requested
nominal sizes, pen width, anchoring, justification and markup and
use its own measured glyph advances for text extents (including
label frames). Do not assume that all glyphs are one text-width wide.
For default Newstroke multi-line text the baseline pitch is
approximately 1.68 * 0.9583 * requested text height * line_spacing,
rounded to the schematic coordinate grid. The stored line_spacing
defaults to 1. Use this nominal pitch for a compatible substitute
stroke font unless the caller selects different font metrics.

Displayed label and sheet-pin text, including hierarchical-label PDF
bookmark titles, decodes the [shared brace escapes](KiCad%20File-Format%20Conventions.md#shared-brace-escapes-in-names-and-displayed-text)
in the stored text before variable resolution. For example, A{slash}B
is displayed as A/B. A variable's replacement text is inserted as
returned by its resolver, without a second shared brace-unescape pass.
A visible field with `show_name` displays its
name, followed by `: ` and its resolved value, both in the editor and in plots.
The decimal unit suffix is selected when `subpart_first_id` is an ASCII
digit, and is the unit's one-based decimal number regardless of that digit.
Custom `unit_name` values receive the configured separator too.
Footprint splitting uses colon-separated components: without a colon,
`FOOTPRINT_LIBRARY` is the entire field and `FOOTPRINT_NAME` is empty.
For true status flags the literal expansions are `DNP`, `Excluded from BOM`,
`Excluded from board`, `Excluded from simulation`, `Power Symbol`, and
`Local Power Symbol`, respectively. False flags expand to empty text.
The exclusion and DNP expansions include the enclosing sheet's effective
status. A leading `#` in a reference suppresses ordinary component netlisting;
power status itself comes from the library definition's `power` member.

Absent ordinary text and pin text sizes default to 50 mil (1.27 mm), pin
length to 100 mil (2.54 mm), pin-name offset to 20 mil (0.508 mm), and
directive stem length to 100 mil. The default directive is a round mark with
20 mil radius. Junction choice 3 is the default and gives a diameter of
six times the Default net class wire width. Choices 0–5 use multipliers
0, 1.7, 4, 6, 9, 12, with a minimum of one internal coordinate unit.

Local net names are qualified by their driving sheet instance's human-readable
path, including its trailing slash. At root this gives `/SDA`, and in A it
gives `/A/SDA`. Escape each sheet name for net-name use, including `{slash}`
for a literal slash within a name. Global labels and global power pins omit
the path; local power pins retain it. Automatic pin-generated net names are
already qualified by their generating pin identifiers and do not receive this
additional path prefix.

Schematic text, fields, labels, sheet-pin text, library text, text boxes, and
table cells use the shared text-variable and markup rules.  A placed-symbol
field additionally resolves its symbol fields and standard symbol values in
the current sheet instance.  The following details are part of that
resolution, rather than file rewriting rules.

For a multi-unit symbol, `REFERENCE` is the displayed full reference: its base
reference plus the selected unit suffix.  `SHORT_REFERENCE` is the base
reference without that suffix.  The suffix is not invariably one of `A`, `B`,
and so on: a library `unit_name` overrides it, and project schematic settings
can choose a first identifier, a separator, or decimal numbering.  Under the
ordinary letter setting, units continue `A` … `Z`, `AA`, `AB`, and so on; a
configured separator is included in both `REFERENCE` and `UNIT`.  `UNIT`
itself resolves to the unit's display suffix (or custom `unit_name`), not its
decimal `unit` member.  The pin-qualified `UNIT(PIN)` form is the exception:
it returns its suffix without that separator.

All non-private symbol fields are direct variable names.  Their lookup is
case-insensitive; built-in field names use their untranslated upper-case names
(`REFERENCE`, `VALUE`, `FOOTPRINT`, `DATASHEET`, and `DESCRIPTION`).  A symbol
also supplies `FOOTPRINT_LIBRARY`, `FOOTPRINT_NAME`, `SYMBOL_LIBRARY`,
`SYMBOL_NAME`, `SYMBOL_DESCRIPTION`, `SYMBOL_KEYWORDS`, `SYMBOL_IS_POWER`,
`SYMBOL_IS_LOCAL_POWER`, `EXCLUDE_FROM_BOM`, `EXCLUDE_FROM_BOARD`,
`EXCLUDE_FROM_SIM`, and `DNP`.  The latter flags resolve to their displayed
status text or the empty string. In ordinary resolved text, these four
variables include the selected rule-area and inherited sheet flags described
under [effective rule-area flags](#effective-rule-area-flags). Their English
true values are `Excluded from BOM`, `Excluded from board`,
`Excluded from simulation` and `DNP`, respectively. When KiCad 11 resolves
text as input to build connectivity, it uses the symbol's and sheets' own
flags only. Rule areas do not feed back into this connectivity input.
Pin-qualified forms are
`NET_NAME(PIN)`, `SHORT_NET_NAME(PIN)`, `NET_CLASS(PIN)`, `PIN_NAME(PIN)`,
`PIN_BASE_NAME(PIN)`, `PIN_ALT_LIST(PIN)`, `REFERENCE(PIN)`,
`SHORT_REFERENCE(PIN)`, and `UNIT(PIN)`.  Simulation `OP` forms are also
symbol-local.  `${PROPERTY.NAME}` is supported for the properties exposed by
the symbol property system; the `PROPERTY.` prefix is literal, underscores in
`NAME` stand for spaces, and the property-name comparison is case-insensitive.
Direct field names remain the portable way to read a custom field.

`SHEETPATH` is the human-readable path of the current instance: it starts and
ends with `/`, uses the displayed sheet names between them, and is `/` at the
ordinary root.  Sheet names are inserted literally, so a `/` in a sheet name
is not escaped and makes this display form ambiguous.  `SHEETNAME` is the
current sheet's display name.  Native loading assigns an unnamed root the
display name `Root` so that this variable resolves there; it is a display
default, not a missing root `Sheetname` record written into the file.

Labels supply their own non-private fields and their enclosing sheet
context. Label and sheet-pin contexts also supply `NET_NAME`,
`SHORT_NET_NAME`, and `NET_CLASS` from their resolved connection.
Hierarchical/global labels and sheet pins additionally supply
`CONNECTION_TYPE`. In an English-language application its values are
`Input`, `Output`, `Bidirectional`, `Tri-State` and `Passive` for
input, output, bidirectional, tri_state and passive respectively.
These are localized display strings. The sheet-pin icon's visual
input/output exchange does not change this value. A local or directive
label has no built-in CONNECTION_TYPE; directive mark shapes do not
produce type strings such as Dot or Round.

The label resolver checks operating-point variables and cross-references
first, then the built-in connection variables (and directive status
variables where applicable), then fields by exact case-sensitive field
name, then the sheet context. Thus a field named NET_NAME on a label
cannot override its connection name. Symbol lookup differs: ordinary
symbol fields are checked case-insensitively before the pin-qualified
functions, except that connectivity-input suppression and
cross-references take precedence.

The net-name variables return the connectivity name verbatim, including
`{slash}` for literal slashes. NET_NAME includes any hierarchy prefix;
SHORT_NET_NAME requests the item's published local name, not the
substring after the final hierarchy separator. See
[Local names and text variables](Schematic%20Connectivity.md#local-names-and-text-variables)
for its selection. NET_CLASS returns the complete effective class name,
including all comma-separated constituents for a composite class
(for example Power,Default if those are its constituents). An absent
connection yields empty text, but a lone named label is itself a naming
claim and normally has a connection after connectivity calculation,
even without any wire: the class may therefore resolve to Default.
Where a connection exists but has an empty name (e.g. an isolated
directive anchor), class lookup still runs for that name.

The pin-qualified symbol forms behave the same way, except
SHORT_NET_NAME(PIN) returns NC if the local name starts with
unconnected (case-insensitive). For an ordinary connected automatic
net it returns the automatic name itself. These are direct resolver
values and are not subjected to
the original stored text's brace-unescaping operation again. Thus a field
containing `${NET_NAME(1)}` can visibly contain `/A{slash}B`, even
though the label that named the net displays A/B. Connectivity-derived
name and class variables resolve empty while evaluating the input
names for the connectivity calculation, to prevent a circular dependency.
This also applies to a power symbol's Value using a pin-net function and
to cross-references that eventually invoke such a resolver. During
connectivity-input evaluation a thread-local input scope is inherited
through nested field and cross-reference evaluation. After the graph has
been calculated, these functions can use the published connections.

The pin argument is the exact complete effective pin-number string of
the resolved pin after the reader's historical conversions, compared
case-sensitively, without trimming or
expanding stacked notation. For the pin numbered [1,3] use
`${R1:NET_NAME([1,3])}`; neither 1 nor 3 individually selects that pin
unless a separate pin has that number. The same lookup is used by
`${NET_NAME([1,3])}` within the symbol. A cross-reference by symbol
reference or UUID path invokes the target symbol's resolver with its
own sheet context. For pin-net functions search the target's active
pins first. If absent, search the library's other units, then find the
first placed matching component reference and unit in the hierarchy and
resolve the connection on that instance. A known but unplaced unit
returns `<Unit U not placed>` (where U is its unit display suffix);
an unknown pin returns `<Unresolved: pin NUMBER>`. If the chosen
instance lacks that pin or its connection, return empty text.

The other-unit search tests only the candidate's instance-resolved
base reference and selected unit number. It does not also require
the same lib_id. It searches the entire hierarchy in its native
page-number order, taking the first matching symbol in the screen's
item traversal order, with no preference for the requesting sheet
instance. Repeated uses of one schematic file are visited as
separate instances using their own annotation. Ambiguous duplicate
references consequently need not resolve within the requesting sheet.

In a file older than 20250318, a library pin number consisting of
the single character ~ is loaded as the empty number. Its placed
pin is linked to that converted library number, and NET_NAME()
selects it. NET_NAME(~) selects only a pin whose effective number
is a literal tilde (as allowed from 20250318).

A free text or text box, a sheet-symbol field, or an unqualified
symbol field has no implicit current net: a bare NET_NAME,
SHORT_NET_NAME or NET_CLASS there is unresolved absent a user field
or other variable of that name. They may still resolve an explicit
cross-reference such as `${R1:NET_NAME(2)}`. A symbol's own text
and fields can use the pin-qualified forms directly. Merely placing
text geometrically on a wire does not establish a net context.
A global label additionally supplies `INTERSHEET_REFS` even if no such field
was stored: it is the current calculated intersheet-reference string, including
the project's configured prefix and suffix.  A directive label additionally
has its resolved `DNP` state.  A text box supplies no item-local names beyond
its text; it resolves through its current sheet.  Table cells additionally
supply their table/cell functions before the same sheet lookup.

#### Intersheet references

Build a map from each global label's resolved displayed text to the set of
virtual page numbers containing a global label with that text. Include
every sheet instance in the hierarchy, including repeated instances of
the same schematic file. Multiple matching labels on a page produce one
entry. Sort in the complete project's virtual page order and then replace
each virtual number with its effective page string. Plot selection leaves
this list intact. For example, if the same label is on pages `1` and `7`,
plotting only page `7` can still display `[1]` with the default
delimiters and own-page display disabled.
With `drawing.intersheets_ref_own_page` false,
remove the current instance's number before formatting (default true).
Join the strings with commas and no spaces. With
`drawing.intersheets_ref_short` true (default false), a list longer than
two entries instead uses its first and last page strings joined by `..`,
even if intervening page numbers are not contiguous. An empty resulting
list yields an empty interior; an unknown label yields `?`.
Always surround the result with `drawing.intersheets_ref_prefix` and
`drawing.intersheets_ref_suffix`, defaulting to `[` and `]`.

The special global-label field is named `Intersheetrefs` and normally
stores `${INTERSHEET_REFS}`. Native construction supplies this field if
missing, and recalculating references sets its visibility to
`drawing.intersheets_ref_show` (default false). Its stored position and
effects control its rendering; add the global label's schematic text
offset to the field position in the plot. For a newly supplied field
at the label anchor with no other fields, automatic placement moves it
along the label extension direction by the larger dimension of the
label's body bounding box plus twice the ordinary text offset.
It is horizontal for horizontal labels and vertical otherwise, with
right justification for left/down extensions and left justification
for right/up extensions. Preserve existing authored placement.
The PDF field can offer a menu of links to the listed pages independent
of the hierarchical-links option.

`${TARGET:MEMBER}` resolves a schematic cross-reference. `TARGET` can be an
instance/symbol UUID path (the hierarchical path ending in the target symbol
UUID) or a displayed reference.  UUID-path lookup is tried first. For a
reference, an exact displayed multi-unit reference, such as `U1A`, wins. An
unqualified parent reference such as `U1` then uses KiCad's legacy fallback:
it accepts a one-letter `A`–`Z` suffix and retains the last matching candidate
in its hierarchy reference-list traversal. That traversal order is not a
format ordering guarantee, so portable content must use the full displayed
reference or UUID path when units are ambiguous. The target member is resolved
in the target's own sheet-instance context, not the context of the text that
made the reference. A found target without that member displays
`<Unresolved: TARGET:MEMBER>`; a missing reference displays
`<Unresolved: TARGET>`, while a UUID/path that identifies no item displays
`<Unknown reference: TARGET>`.

Schematic rendered text evaluates `@{...}` arithmetic after resolving nested
`${...}` references, using the shared calculator. This applies to the text
forms above, not just board text. Project and current-sheet/title-block
variables are available through the normal contextual lookup chain.
Cross-reference results and instance fields must therefore be resolved
separately for every plotted sheet instance.

The current text markup is the shared `~{...}`, `^{...}`, and `_{...}` form.
Before `20210606`, apply the legacy overbar conversion described in the
compatibility section; before `20250318`, legacy `~` pin names/numbers convert
to empty text as described above.  Those historical forms do not imply a
separate schematic-only markup renderer.

Text boxes and table cells preserve explicit line breaks but have no
file-defined automatic word wrapping or clipping rule.  KiCad's plot path
lays out each explicit line inside the box/cell using its stored size, margins,
angle, and justification; overlong text is not clipped merely because it
extends beyond the box.  A portable renderer may add wrapping only as an
explicit application option, not as an interpretation of the stored file.

A legacy root `symbol_instances` store has entries of the form
`(path FULL-INSTANCE-PATH (reference REFERENCE) (unit INTEGER) [(value STRING)] [(footprint STRING)] ...)`.
The path ends in the placed symbol UUID. For a current per-symbol
instance, the path instead names the containing sheet and begins with
the effective top-level UUID. A current per-sheet instance uses the
parent sheet's path. The top-level sheet's own `sheet_instances` entry
uses `/`. See the [hierarchy-wide upgrade rules](KiCad%20File-Format%20Conventions.md#upgrading-schematic-instances)
for resolving the legacy paths and moving the annotation and pages into
the files that own the placed symbols and sheet symbols.

Netlists derived from this format are specified in [Netlist Export](Netlist%20Export.md).

## Connectivity, graphics, and areas

See [Electrical Rule Checking](Electrical%20Rule%20Checking.md) for how
the schematic hierarchy and its resolved connectivity are validated.

The derived electrical graph, name scopes, buses, pin contacts and
net-class assignments are specified in [Schematic Connectivity](Schematic%20Connectivity.md).

Canonical wire and bus forms have exactly two points: `(wire|bus (pts (xy X1 Y1) (xy X2 Y2)) (stroke ...) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`. More than two wire/bus points are non-canonical. A tolerant reader may retain them as one polyline but must not silently change connectivity by splitting or discarding them. `polyline` is a graphic shape, not a wire or bus; it may have two or more points and a two-point top-level polyline is compatible with an old graphic line.

`(junction (at X Y) (diameter D) (color R G B A) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`

`(no_connect (at X Y) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`

`(bus_entry (at X Y) (size DX DY) (stroke ...) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`

`size` on a bus entry is a signed displacement vector from its anchor, not a width/height rectangle.

| Shape | Geometry |
| --- | --- |
| polyline | `(polyline (pts (xy X Y) ...) (stroke ...) [(fill ...)] (uuid U) ...)` |
| arc | `(arc (start X Y) (mid X Y) (end X Y) (stroke ...) [(fill ...)] (uuid U) ...)` |
| circle | `(circle (center X Y) (radius R) (stroke ...) [(fill ...)] (uuid U) ...)` |
| rectangle | `(rectangle (start X Y) (end X Y) [(radius R)] (stroke ...) [(fill ...)] (uuid U) ...)` |
| bezier | `(bezier (pts (xy X Y) (xy X Y) (xy X Y) (xy X Y)) (stroke ...) [(fill ...)] (uuid U) ...)` |
| ellipse | `(ellipse (center X Y) (major_radius R) (minor_radius R) (rotation_angle A) (stroke ...) [(fill ...)] (uuid U) ...)` |
| ellipse arc | `(ellipse_arc (center X Y) (major_radius R) (minor_radius R) (rotation_angle A) (start_angle A) (end_angle A) (stroke ...) [(fill ...)] (uuid U) ...)` |

A Bezier has exactly four points: start, first control, second control, end. Shapes may also carry `locked`, `start_shape`, `end_shape`, and custom properties. A line ending is `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`, where `STYLE` is `arrow`, `circle`, `square`, `arrow_open`, or `none`.

A rule area contains exactly one boundary polyline plus flags: `(rule_area (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (dnp yes|no) [(locked yes)] (polyline ...) [(custom_property NAME VALUE)]...)`. The child polyline is closed by semantics even if its first point is not repeated. Other shape kinds are not rule-area boundaries. From `20261113` the area can also carry its [instance variants](#rule-area-variants-at-20261113).

## Text boxes, tables, images, groups, and net chains

A text box is `(text_box TEXT (exclude_from_sim yes|no) (at X Y ANGLE) (size WIDTH HEIGHT) (margins LEFT TOP RIGHT BOTTOM) (stroke ...) (fill ...) (effects ...) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`. The text is positional. `size` is width/height from `at`, not an end point. Older development files use `(start X Y)` and `(end X Y)` instead. There is no serialized cached rendering state; font rendering is recomputed from the text, effects, and geometry.

A table is `(table (column_count INTEGER) (border (external yes|no) (header yes|no) [(stroke ...)]) (separators (rows yes|no) (cols yes|no) [(stroke ...)]) (column_widths WIDTH...) (row_heights HEIGHT...) (uuid U) (cells (table_cell ...) ...) [(locked yes)] [(custom_property NAME VALUE)]...)`.

Each cell is text-box-like: `(table_cell TEXT (exclude_from_sim yes|no) (at X Y ANGLE) (size WIDTH HEIGHT) (margins LEFT TOP RIGHT BOTTOM) (span COLUMN-COUNT ROW-COUNT) (fill ...) (effects ...) (uuid U) ...)`.

An image is `(image (at X Y) [(rotate DEGREES)] [(scale NUMBER)] [(opacity NUMBER)] (uuid U) [(locked yes)] (data BASE64-CHUNK...) [(custom_property NAME VALUE)]...)`. `data` concatenates unquoted base64 chunks before decoding. Current schematic images embed their own data; they do not use an embedded-file reference.  `at` is the **centre** of the rendered image, not a corner.  KiCad coordinates have X rightward and Y downward, so at zero rotation the decoded image's top-left pixel is at `(X−W/2, Y−H/2)` and its bottom-right pixel is at `(X+W/2, Y+H/2)`, where `W` and `H` are displayed width and height.  A missing `scale` means 1.  For decoded pixel dimensions `px_w` and `px_h`, selected horizontal PPI `P`, and scale `S`, the displayed size is `px_w × 25.4 × S / P` by `px_h × 25.4 × S / P` millimetres.  The image's horizontal decoder resolution selects `P`; if that metadata is absent, invalid, or at most 1, `P` is 300.  Vertical image resolution is ignored. See the [KiCad 11 image members](#images-at-20261025) for the optional angle and opacity introduced in `20261025`.

### Embedded resources

At the schematic root, `(embedded_fonts yes|no)` is the
schematic-wide font-embedding preference. The same spelling as an
immediate child of an outer `(lib_symbols (symbol LIBRARY-ID ...))`
definition is that definition's own font-embedding preference. It
controls whether KiCad embeds eligible fonts for that definition on
save. With `no`, an ordinary KiCad save clears the definition's font
resources. The flag is independent of the schematic-wide preference
and does not certify that any font payload is present.

The value is one bare Boolean atom, `yes` or `no`. The absent
definition flag defaults to `no`. KiCad accepts and writes it in
cached definitions at the KiCad 10.0.0 baseline (`20260306`).
The schematic flag and the cached-definition flag date to `20240620`.
A placed `(symbol (lib_id ...) ...)` and a nested unit/body `symbol`
have no `embedded_fonts` member. For downgrade to KiCad 10,
preserve the flags at their existing valid owners and retain their
resource records. A format-only conversion does not need to
re-embed the fonts.

Embedded resources have the layout `(embedded_files (file (name STRING) (type TYPE) [(data | BASE64-CHUNK... |)] (checksum STRING))...)`, where `TYPE` is `datasheet`, `font`, `model`, `worksheet`, or `other`. The literal vertical-bar atoms delimit the base64 chunks. The data is standard base64 encoding of a Zstandard-compressed frame. Concatenate the chunks before decoding. A lossless interchange reader may preserve the payload and checksum verbatim without materializing it. Where an application needs the resource (for example for SPICE export), decode, decompress and validate it using the rules below. This is distinct from image `data`.

The native writer uses one Zstandard frame compressed at level 15. Its reader requires the first frame to declare an uncompressed size no greater than 1,000,000,000 bytes, allocates that many bytes and decompresses the entire decoded input with that capacity. A concatenation of frames producing more data fails. Additional empty or skippable frames that do not exceed this capacity may be accepted by the decompressor. The checksum covers all returned decompressed bytes. Plain base64-encoded bytes and other compression formats are invalid. A resource without data can be retained as a record but cannot supply a usable binary file from that record alone.

The checksum covers the decompressed original bytes. The current format is MurmurHash3 x64 128-bit with seed `0xABBA2345`, formatted as the two unsigned 64-bit digest words in order, each as exactly sixteen uppercase hexadecimal digits. Legacy 64-character checksums are SHA-256, spelled in lowercase hexadecimal. Older MurmurHash3 checksums also occur with the historical tail-alignment error. To validate that variant, process complete 16-byte blocks normally. If a final partial block has r bytes, append 4 - (r mod 4) zero bytes and include those padding bytes in the total hash length. Apply the usual MurmurHash3 tail and finalization to the resulting length, without processing an additional full block if the padded tail reaches 16 bytes. Accept the legacy hash if the current hash fails. Comparison is exact, including case. A checksum mismatch invalidates the decoded payload. On successful decoding native KiCad normalizes the in-memory checksum to the current digest, including when a legacy checksum was accepted. A lossless reader may still preserve the original checksum for round trips.

The checksum's validated spelling is hexadecimal (32 uppercase or 64 lowercase characters), not arbitrary alphanumeric text. Do not use unvalidated checksum text as a filename. All sheet-file embedded-resource records in a loaded schematic contribute to the schematic-wide collection. The first successfully inserted record of each case-sensitive file name wins. A normal fresh load parses the root before recursively loading child sheets in native screen-item traversal order, irrespective of plotted page numbering. Export-time extraction and caching are described in [SPICE Netlist Export](SPICE%20Netlist%20Export.md).

A group is `(group NAME (uuid U) [(locked yes)] [(lib_id LIBRARY-ID)] (members UUID...) [(custom_property NAME VALUE)]...)`. Its name is positional and members are UUID strings, not nested member records. A bus alias is `(bus_alias NAME (members MEMBER-STRING...))`.

A net chain is `(net_chain NAME (from REFERENCE PIN-NUMBER) (to REFERENCE PIN-NUMBER) [(net_class NAME)] [(color R G B A)] [(nets NET-NAME...)])`.

On load, restoring a committed net chain requires each saved terminal's
exact base reference and pin number to identify one active pin in one
sheet instance. A temporary connectivity lookup can encounter several
matches while looking for a possible chain. Before committing the chain,
KiCad resolves both terminals again across the whole hierarchy and
rejects a second match, even if both matches are on the same net. For
example, several `R?` placements with the specified pin number leave
that terminal ambiguous. The chain is not restored as a live committed
chain and the normal writer emits only committed chains. A lossless
reader can retain the unresolved record without binding either ambiguous
terminal.

## UUIDs, ordering, and validation

Current files require a root UUID and UUIDs on persistent sheet objects, placed pins, and group-referenced items. Library pins have no UUID member; the placed-pin UUID is its own persistent identity and the pin number associates that record with its corresponding library pin. UUID text uses the canonical `8-4-4-4-12` hexadecimal form in writer output. A clean-room reader should not reject a file solely for non-canonical UUID spelling; preserve it unless an application needs strong identity validation. IDs used as references must be unique in their relevant namespace. Duplicate cache names are an error. A missing cached definition makes a placed symbol unresolved, not discardable.

`at` angle is mandatory for properties, placed symbols, labels, text boxes, table cells, and library pins. It is omitted for sheets and images. It is optional only in generic contexts that explicitly permit `(at X Y)`.

## Compatibility and writer policy

The oldest current S-expression schematic baseline is `20200310`. A reader should accept every older version it chooses to support and preserve forms it cannot interpret. These differences are deliberate from the board format: schematics adopted `paper` at `20200506` and barred `|` from unquoted atoms at `20240620`.

| Version | Change and upgrade rule |
| --- | --- |
| `20200310` | First S-expression schematic baseline. Early sheet fields had incorrect IDs; interpret their first two fields as `Sheetname` then `Sheetfile`. |
| `20200506` | `page` was renamed `paper`; rewrite the spelling without changing its arguments. |
| `20200714` | Library pin alternates introduced. |
| `20200828`–`20201110` | Symbol and sheet instance data changed locations. The legacy root stores are defined below; write current per-symbol/per-sheet `instances`. |
| `20210123` | Library-pin electrical type `unconnected` became `no_connect`. |
| `20210125` | Persistent item and pin UUIDs introduced. When upgrading a UUID-less file, allocate stable new UUIDs for every affected existing object and preserve them thereafter. |
| `20210126` | First pin-UUID writer duplicated the parent symbol UUID. Allocate a fresh placed-pin UUID for every affected pin; it is not a library-pin UUID. |
| `20210406` | Root/schematic UUID introduced. On upgrade of an older root, allocate one stable root UUID before constructing instance paths. |
| `20210606`–`20210621` | Modern overbar text and bus aliases introduced. Convert old overbar notation to the current text representation. |
| `20211123` | Junction UUID introduced. |
| `20220101`–`20220126` | Sheet-level graphic shapes, richer strokes, label fields, fonts, and text boxes introduced. |
| `20220328` | Text-box `(start)/(end)` became `(at)/(size)`; convert end minus start to size and set the current text angle to zero. |
| `20220404` | A placed symbol could contain `(default_instance (reference R) (unit N) (value V) (footprint F))`. Copy those values to the symbol's normal fields/default instance and omit `default_instance` on current write. |
| `20221002` / `20221004` | Symbol instance data moved into each placed symbol: use its `(instances (project ... (path ...)))` form. |
| `20221110` | Sheet instance data moved into each sheet: use its `(instances (project ... (path ...)))` form. |
| `20221126` | `value` and `footprint` were removed from instance entries. Move them into the placed symbol's Value and Footprint properties on upgrade. |
| `20220822` | `href` in effects introduced. |
| `20220929` | Field `id` became legacy/ignorable. A current writer omits it; a reader accepts it only as inert historical metadata. |
| `20230121` | Image scaling stopped assuming 300 PPI. Use the image-scale conversion stated below. |
| `20230221` | `(power local)` introduced; empty `(power)` remains global. |
| `20240101` | Tables introduced. |
| `20240417` | Rule areas introduced. |
| `20240620` | Embedded files, root and cached-symbol font-embedding flags, and the vertical-bar atom delimiter introduced. |
| `20241004` | Display `hide` members normalized to `(hide yes|no)`. Before this, bare `hide` in `pin_names`, `pin_numbers`, and library pins meant hidden. |
| `20250318` | Literal `~` stopped meaning an empty property/pin string. |
| `20250425` | Table-cell UUIDs introduced. |
| `20250513` | Group library IDs. |
| `20250610` | Rule-area assembly flags. |
| `20250827` | Custom body styles. |
| `20250829` | Rounded rectangles. |
| `20250901` | Unescaped stacked-pin notation. |
| `20250922` | Schematic variants. |
| `20251012` | Multiple top-level sheets. |
| `20251028` | Updated field `do_not_autoplace` and `show_name` booleans. |
| `20260101` | Board-related variants and position-file inclusion. |
| `20260306` | Corrected variant BOM bit. |
| `20260326` | Item and field locks. |
| `20260508` | Ellipses and elliptical arcs. |
| `20260512` | Net chains. |
| `20260622` | Escaped stacked-pin notation. |
| `20260623` | Corrected image PPI calculation. |
| `20260629` | Pin maps. |
| `20260722` | Dedicated variant symbol overrides. |
| `20260803` | Normalized polygon closing edge. |
| `20260818` | Graphic line endings. |
| `20260826` | Bold stroke-font thickness stores the base width. |
| `20260830` | Custom user properties. |
| `20261015` | Custom user properties on shapes. |
| `20261025` | Image rotation and opacity. |
| `20261106` | Persist custom metadata on pins and sheet pins. |
| `20261113` | Named variants for schematic rule areas. |
| `20261123` | Stacked pin-number display modes. |
| `20261130` | Line endings on elliptical arcs. |

See [KiCad 10 conversion](KiCad%20File-Format%20Conventions.md#schematic-and-symbol-library-conversion-to-kicad-10)
for the target representations and losses.

The historical bare/presence boolean acceptance is intentionally narrow. Before `20241004`, bare `hide` is valid only in library `pin_names`, library `pin_numbers`, and library pins. Current readers may additionally accept legacy absent-value forms for `show_name`, `do_not_autoplace`, `locked`, and `fields_autoplaced` as true; current writers use explicit `yes` or `no`. `exclude_from_sim`, `in_bom`, `on_board`, `in_pos_files`, and `dnp` require explicit `yes` or `no`; do not infer them from presence.

### Required upgrade mappings

For versions before `20210606`, an overbar is delimited by a single tilde: `~TEXT~`. Convert an opening tilde to `~{`, the matching closing tilde to `}`, and close an unclosed overbar at end of string. A space, closing brace, or closing parenthesis terminates an open old-style overbar before that character. A doubled tilde means one literal tilde. Do not convert a string only when it begins with `~{`; apply the conversion everywhere else, including a later `~{` sequence. Thus the old text `a ~{x}` converts exactly to `a ~{{x}}`. Apply this to schematic drawing text, labels, sheet-pin text, library text, library pin names/numbers, and Value-field text; do not apply it blindly to arbitrary property names or values. `20210621` additionally applies the same rule to bus aliases and members.

Move legacy symbol and sheet instances using the
[hierarchy-wide upgrade rules](KiCad%20File-Format%20Conventions.md#upgrading-schematic-instances).
Existing per-item `instances` records keep their project names and
paths. Legacy nonempty Value and Footprint overrides become the placed
symbol's fields when that representation preserves each instance.
Omit the obsolete instance members in current output.

For image scale, let `S` be the stored scale, `P` the corrected PPI, and `Pold` the pre-`20260623` PPI. A missing `scale` means `S = 1`. To write current scale while preserving displayed size: for file versions through `20230121`, write `S × P / 300`; for versions `20230122` through `20260622`, write `S × P / Pold`; for `20260623` and later, write `S` unchanged. If the resulting scale is exactly `1`, omit the `scale` member; otherwise write it.

Both `P` and `Pold` use only the decoded image's horizontal resolution option. Vertical resolution is ignored. KiCad itself does not parse PNG `pHYs`, JPEG JFIF or EXIF, BMP, TIFF, or any other container metadata in the schematic reader; it relies on the image decoder to expose a horizontal resolution number and its unit. Consequently the file format does not define a per-image-format metadata-precedence rule. A compatible implementation must use the metadata interpretation of its selected image decoder, or preserve the stored scale and image bytes unchanged when that interpretation is unavailable. In the decoder interface KiCad uses, a PNG `pHYs` resolution is presented as a pixels-per-centimetre decimal value; other decoder-provided units are treated as pixels per inch unless explicitly marked pixels per centimetre.

Start with `P = 300`. Read horizontal resolution as a locale-independent decimal number. If it is greater than `1`, set `P` to the nearest integer of that number when the unit is pixels per inch, or to the nearest integer of that number multiplied by `2.54` when the unit is pixels per centimetre. If it is absent, invalid, or at most `1`, leave `P` at `300`. A PNG `pHYs` record whose unit is `0` declares only an aspect ratio, not a physical resolution: treat it as absent, irrespective of its X and Y values.

Start `Pold` from the same default. For a usable horizontal resolution, first truncate the pixels-per-centimetre value to an integer, then multiply by `2.54` and round to the nearest integer. For a pixels-per-inch value, first truncate directly to an integer. The truncation occurs before conversion and rounding, and only in the historical calculation. If horizontal resolution is absent, invalid, or at most `1`, `Pold` is `300`; this includes a PNG `pHYs` record with unit `0`.

Variant lists retain the same enclosing `(variant ...)` placement under a symbol or sheet path. Before `20260306`, the stored `(in_bom yes|no)` bit has inverted internal meaning: on conversion to current semantics, write the logical inverse of the old bit. The other common members—`name`, `dnp`, `exclude_from_sim`, `on_board`, `in_pos_files`, and field overrides—retain their values. Preserve unknown variant members. Later dedicated `symbol_override` and pin-map members must be retained and written in their current variant position; they do not require a value conversion.

The bad `20210126` placed-pin UUIDs are not library-pin UUIDs and must not be copied. Allocate a new UUID for each placed pin, associate it with its parent placed symbol and pin number, and retain that new UUID on later writes. A normal placed-pin UUID remains distinct from every library-pin record, which has no UUID.

For a pre-`20220328` text box, `(start X Y)` and `(end X Y)` define the two corners. Write `(at X Y 0)` using the start point and `(size END-X minus START-X, END-Y minus START-Y)`. The legacy form contains no rotation; set the current text angle to zero.

There is no `tstamp` spelling in this S-expression schematic format. Saving to the current format must set the current version and use current spellings, explicit booleans, UUIDs, and current instance locations. It must not retain an old header while adding newer constructs. An implementation offering an older target needs an explicit, tested downgrade path; otherwise it must refuse the conversion or preserve unsupported data without claiming a successful old-format export.

For ordinary edits, do not regenerate existing UUIDs, instance paths, pin UUIDs, cached definitions, embedded resource data, variants, or unknown forms.

## KiCad 11 changes

The source range and implementation checklist are in [KiCad 11 Format Changes](KiCad%2011%20Format%20Changes.md).

### Images at 20261025

An `image` can contain `(rotate DEGREES)` and `(opacity NUMBER)`. The centre remains the two-coordinate `at`. A positive quarter turn moves the right-hand side up in the Y-down drawing. Render around the centre of the scaled image using the original resolution and pixels. Opacity is clamped to 0–1. Absence means zero rotation and full opacity. The writer omits those defaults. Arbitrary-angle rotation or effective opacity below 1 cannot in general be converted exactly to an editable KiCad 10 image. See [Reference Image Transforms](Reference%20Image%20Transforms.md).

### Pin metadata at 20261106

A placed symbol’s pin record can be `(pin "NUMBER" (uuid "U") (custom_property "KEY" "VALUE") ... (alternate "NAME"))`, with the alternate optional. A sheet pin can carry the same repeatable metadata after its usual geometry, text effects and identity. The properties belong to the individual placed pin or sheet port. A cached library pin can carry its own distinct metadata under the library pin record. Library-pin custom properties use the existing `20260830` spelling. The `20261106` stamp covers the completed pin persistence change, including the new schematic pin placements. Preserve metadata with the pin UUID on a round trip and test separately from library metadata. KiCad 10's target cannot faithfully retain these custom properties.

### Rule-area variants at 20261113

The current schematic writer can emit this member inside a rule area.

    (instances
      (project "PROJECT"
        (path "SHEET-PATH"
          (variant (name "ASSEMBLY")
            (dnp yes)
            (exclude_from_sim yes)
            (in_bom no)))))

The path identifies the containing sheet instance, using the same UUID path conventions as the other instance tables. Include only flags that differ from the area’s base values. An absent flag inherits its base value. `in_bom yes` means included in BOM. The canonical order is optional `locked`, then `exclude_from_sim`, `in_bom`, `on_board`, `dnp`, optional `instances`, the boundary `polyline`, and area-level custom properties. The reader accepts `instances` elsewhere, but an omitted variant flag inherits the base value read up to that point. A later base flag does not retroactively change the saved variant value. A blank variant name is ignored. The area’s `on_board` flag has no per-variant form here. Omit empty variant/path/project groups. Scope a lookup to the active project, sheet instance and variant, including when the same sheet file is reused.

The introducing revision briefly emitted direct `(variant ...)` children under the rule area at this same stamp. The reviewed tip uses the `instances` form and does not read the direct child. A reader that elects to accept those development files needs an explicit migration from the area-wide override to its affected sheet instances. The version alone cannot distinguish the two layouts. Exact downgrade to a KiCad 10 project retaining multiple variants requires an equivalent representation for each affected item. Flattening one selected variant is a separate conversion.

### Pin display at 20261123 and elliptical arcs at 20261130

Use the [symbol-library pin and shape grammar](Symbol%20File%20Format.md#kicad-11-changes) in cached definitions as well. The placed `pin` instance record carries identity, alternate and metadata. The display members live on the library pin definition. An `ellipse_arc` drawn directly on a sheet can carry the same `start_shape` and `end_shape` records as a cached or library ellipse arc. Preserve its UUID and respect the chosen start/end orientation.

### Compatibility changes with the existing grammar

A sheet’s reserved property `"Reference Suffix"` entered during `20261025` without a format-date bump. Omit an empty field. Nonempty suffixes resolve in context from base sheet user fields, then ancestor user fields, and compose outermost to innermost with no inserted separator. The writer appends the composed suffix to saved annotated instance references. It keeps the unannotated `?` form and uses the base reference in clipboard instance data. A current reader loading the hierarchy derives the base by stripping the applicable suffix when present, while keeping track of references that do not match the suffix. An older reader can display the complete stored instance reference. See [sheet reference suffixes in annotation](Schematic%20Annotation.md#sheet-reference-suffixes) for reference recovery and numbering. The [multi-unit package rules](Schematic%20Annotation.md#packages-with-units-on-different-sheets) distinguish the per-unit saved reference from the effective component reference. Changing annotation behaviour and preserving effective instance references are separate downgrade questions. For a shared sheet, the writer selects the lowest page number for the fallback reference/unit, breaking equal page numbers by the ordered UUID path.

The `20261130` polygon round-trip correction emits the initial vertex as the last point of a closed ordinary `polyline` and folds it back into a closure flag on read. A rule area is intrinsically closed. For named variants on sheet and symbol instance records, discard the whole entry if the name is empty. When a placed symbol selects a variant-specific alternate definition, include that definition in the sheet’s `lib_symbols` cache as well as any definition still used in the base or by another instance.

### Effective rule-area flags

KiCad 10.0.0 uses the four base flags. KiCad 11 adds the named instance overrides described above. A rule area applies to a symbol or a hierarchical sheet symbol when the closed polygon overlaps or touches that item's bounding rectangle on the same page. Use the symbol's transformed body and pins plus visible fields. For a sheet symbol, use its body, ports and visible fields. The whole rectangle participates, including space between the contents. A boundary touch suffices and complete enclosure is unnecessary. A sheet symbol's resulting flags carry down its particular hierarchy branch, including nested sheets. The area's polygon is tested against the sheet symbol on its parent page.

### Field bounds during rule-area refresh

The editor uses live bounding rectangles. A fresh field measurement uses
the ordinary canvas text expansion, with the schematic's current sheet
and variant context. Status variables such as `${DNP}` can include
resolved area flags already visible in that context.

A refresh clears area memberships one screen at a time, then tests that
screen's areas in a single pass. The spatial index first filters
candidates by their indexed bounds. Field bounds can also be reused from
a previous measurement at the same text position, even if the expanded
text has changed. The refresh does not iterate to a fixed point. Other
screens can still have their previous memberships when a field is
measured. The result can therefore depend on prior measurements or
membership state. In an isolated case with no existing DNP source and
bounds that currently miss the area, a `${DNP}` field does not expand
and pull its owner into that same area.

### Flag resolution and consumers

For each flag, resolve each source independently in the active variant. Combine the symbol, each ancestor sheet and the areas touching any of those items by taking any DNP or exclusion. An area variant can turn off its own area's base exclusion or DNP. It cannot cancel a restriction contributed by the symbol, a sheet or another area. Evaluate a sheet symbol's area variant in the parent page's instance context. A position-file flag is a separate setting and is outside these rule-area overrides.

BOM generation uses effective BOM exclusion and effective DNP subject to the job's inclusion filters. Native XML netlist entries and schematic-to-board transfer use the applicable resolved flags. Effective board exclusion removes an otherwise eligible entry from the board-update netlist, while DNP can travel as an attribute of an included component. Simulation uses effective simulation exclusion. DNP alone does not omit a simulated component. The schematic canvas and schematic plots use the symbol's or sheet symbol's own selected DNP. The canvas's optional simulation-exclusion mark also uses the item's own setting. Area or ancestor flags alone do not add those marks. See [SPICE netlist export](SPICE%20Netlist%20Export.md).
