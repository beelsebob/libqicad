# KiCad schematic file format

This document specifies the current KiCad schematic interchange format in `.kicad_sch` files. It is written for an independent clean-room reader and writer. It covers the S-expression schematic format, not legacy `.sch` files, project settings, or standalone symbol-library files.

A reader that edits a file must retain every unknown list at its original parent. Identity, hierarchy, cached symbols, and instance data cannot safely be recreated from rendered drawing geometry.

Shared terminology for strict reading, lossless preservation, versions, UUIDs,
and text markup is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope and conventions

The current file version is `20261015`. A file is a UTF-8 S-expression. In the layouts below, upper-case words are values, square brackets are optional, and an ellipsis means repetition. These layouts are grammar, not program source.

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

An effects record is `(effects (font (size HEIGHT WIDTH) [(face STRING)] [(line_spacing NUMBER)] [(thickness WIDTH)] [(bold yes)] [(italic yes)] [(color R G B A)]) [(justify [left|right] [top|bottom] [mirror])] [(hide yes|no)] [(href STRING)])`. The `href` child is a URL string. `left`/`right` and `top`/`bottom` are independent alternatives; their absence means centred. `hide` may occur in effects for graphic text; visible fields use their sibling `hide` member.

A visible field is `(property [private] NAME VALUE (at X Y ANGLE) [(hide yes|no)] [(show_name yes|no)] [(do_not_autoplace yes|no)] [(effects ...)] [(custom_property NAME VALUE)]...)`. The `at` triple is required for a current field. `private` is a positional bare atom before the name. `hide yes` means invisible. Standard field names are opaque strings to an interchange implementation, except that sheets use the exact keys `Sheetname` and `Sheetfile` to identify their display name and child file respectively.

Text and label records have positional text first:

`(text STRING (exclude_from_sim yes|no) (at X Y ANGLE) (effects ...) (uuid U) ...)`

`(label STRING (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

`(global_label|hierarchical_label STRING (shape SHAPE) (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

`(directive_label STRING (length LENGTH) (shape SHAPE) (at X Y ANGLE) [(fields_autoplaced yes)] (effects ...) (uuid U) [(property ...)] ...)`

Sheet pins use `input`, `output`, `bidirectional`, `tri_state`, or `passive`. Global, hierarchical, and directive labels also accept `dot`, `round`, `diamond`, and `rectangle`; `no_connect` is not a valid label or sheet-pin shape. For labels, angles are stored as the four cardinal directions: `0`, `90`, `180`, or `270`; a writer must use those values. Text and label records may additionally carry `(locked yes)` and `(custom_property NAME VALUE)`. `fields_autoplaced` is a boolean marker emitted as `yes` when field placement was automatically or manually recorded; its omission means no such placement record.

## Cached library symbols

`lib_symbols` contains library-definition symbols: `(lib_symbols (symbol LIBRARY-ID LIBRARY-MEMBER...) ...)`. Library IDs must be unique in this container. Important library members are:

| Member | Layout and meaning |
| --- | --- |
| inheritance | `(extends PARENT-LIBRARY-ID)` |
| power status | `(power)`, `(power global)`, or `(power local)` |
| pin names | `(pin_names [(offset LENGTH)] [(hide yes|no)])` |
| pin numbers | `(pin_numbers [(hide yes|no)])` |
| body styles | `(body_styles [demorgan] [STYLE-NAME...])` |
| assembly flags | `(exclude_from_sim yes|no)`, `(in_bom yes|no)`, `(on_board yes|no)`, `(in_pos_files yes|no)` |
| other flags | `(duplicate_pin_numbers_are_jumpers yes|no)`, properties, associated footprints, pin maps, and nested bodies |

`power` with no value means global; the bare values, when present, are `global` or `local`. The four assembly flags are explicit yes/no in a current file. `pin_names`’ `offset` is a length. `body_styles` contains the optional bare atom `demorgan` followed by zero or more style names.

Each nested body is another `symbol`: `(symbol BODY-NAME GRAPHIC-OR-PIN...)`.
Its current name is `ITEM-NAME_UNIT_STYLE`, where `ITEM-NAME` is the item
component of the outer cached `LIBRARY-ID`, with its library nickname and the
first separating `:` removed.  Thus the body of cached
`74xGxx:74AHCT1G125` is `74AHCT1G125_1_1`, not
`74xGxx:74AHCT1G125_1_1`.  `lib_name` on a placed symbol is not involved.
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
Derived cached symbols use the same parsing rule if they contain a nested
body; current writers normally serialize a derived symbol through `extends`
and do not emit inherited body records.

### Library pins

A library pin has two positional bare atoms immediately after `pin`:

`(pin ELECTRICAL-TYPE GRAPHICAL-STYLE [(at X Y ANGLE)] [(length LENGTH)] [(name STRING [(effects ...)])] [(number STRING [(effects ...)])] [(hide yes|no)] [(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)] [(custom_property NAME VALUE)]...)`

`ELECTRICAL-TYPE` is one of `input`, `output`, `bidirectional`, `tri_state`, `passive`, `unspecified`, `power_in`, `power_out`, `open_collector`, `open_emitter`, `free`, or `no_connect`. The legacy spelling `unconnected` is also readable. `GRAPHICAL-STYLE` is one of `line`, `inverted`, `clock`, `inverted_clock`, `input_low`, `clock_low`, `output_low`, `edge_clock_high`, or `non_logic`. Pin angle is restricted to `0`, `90`, `180`, or `270`.

The pin name and number are not positional: each is a child list with its string first and an optional effects child. `alternate` consists of its alternate name followed by its electrical type and graphical style, all positional. A library-pin `hide` is a visibility boolean.

Library graphics use the shape forms below. A placed symbol refers to the definition via `lib_id`; if no matching cached definition is present, retain the placed symbol and its raw members as unresolved data rather than inventing geometry.

## Placed symbols and symbol instances

A placed symbol is `(symbol [(lib_name STRING)] (lib_id LIBRARY-ID) (at X Y ANGLE) (unit INTEGER) (body_style INTEGER) [(mirror x [y])] (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (in_pos_files yes|no) (dnp yes|no) [(fields_autoplaced yes)] (uuid U) (property ...) (pin ...) [(instances ...)] [(custom_property NAME VALUE)]...)`.

`at`, `unit`, `body_style`, and all five assembly/simulation flags are required in current writer output. Symbol angle is cardinal. `unit` is the logical unit selected for this instance; `0` selects common/no-unit artwork. The integer `body_style` selects the cached body style: `1` is normal, `2` is the De Morgan alternative when present, and higher values select named styles. `mirror` contains one or both bare axes, so `(mirror x y)` is valid. A strict current writer must reject a non-cardinal placed-symbol or label angle; a lenient lossless writer may retain it unchanged, but must not round it.

A placed pin is exactly `(pin PIN-NUMBER (uuid U) [(alternate ALTERNATE-NAME)])`. Its UUID is the placed pin's own persistent identity; it is not, and does not bind to, a library-pin UUID. The pin number selects the corresponding pin in the referenced library symbol. It supplies neither geometry nor electrical type. A `uuid` unexpectedly present on a library pin is unknown data and must be preserved as such, not used for this association.

Symbol instance data, when present on the symbol, is `(instances (project PROJECT-NAME (path UUID-PATH (reference REFERENCE) (unit INTEGER) [(variant ...)]... )...)...)`. Within a symbol variant, current members are `(name STRING)`, flags using the same explicit booleans, `(field (name STRING) (value STRING))`, `(symbol_override LIBRARY-ID)`, and pin-map overrides. A reader that does not implement variants must preserve every variant list unchanged.

## Sheets and sheet instances

A hierarchical sheet is `(sheet (at X Y) (size WIDTH HEIGHT) (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (dnp yes|no) [(fields_autoplaced yes)] (stroke ...) (fill ...) (uuid U) (property ...) (pin ...) [(instances ...)] [(custom_property NAME VALUE)]...)`.

Its child file is the value of property `Sheetfile`, normally interpreted relative to the parent schematic. Its display name is property `Sheetname`. A sheet pin is `(pin TEXT SHAPE (at X Y ANGLE) (uuid U) (effects ...))`. Here `TEXT` is positional and `SHAPE` is the positional bare shape atom. Sheet pins can use the five shapes listed for labels.

Per-sheet instance data is `(instances (project PROJECT-NAME (path UUID-PATH (page PAGE) [(variant ...)]...)...)...)`. At the root, current writers emit `(sheet_instances (path UUID-PATH (page PAGE)) ...)`. An empty root path is serialized as `"/"`. A non-root canonical sheet path begins with `/` and contains slash-separated sheet UUIDs. Treat it as an identity path, not a filesystem path.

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

KiCad's PDF plotter first builds the hierarchy and then sorts it
hierarchically by the persisted sheet `page` values.  A parent precedes its
descendants; siblings are ordered by page number using KiCad's page-number
comparison.  Equal page numbers fall back to the original hierarchy walk and
then to the instance identity.  It is therefore not simply raw file order or
an unsorted depth-first traversal.  A selected-pages plot filters that ordered
list by stored page number.  A current-sheet plot contains only its selected
instance.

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

### Placed symbols, pins, and fields

A placed symbol draws library artwork and pins whose library `unit` is either
`0` (common) or the placed symbol's selected `unit`, and whose `body_style` is
either `0` (common) or the placed symbol's selected `body_style`.  The normal
placed body style is `1`; `0` is the library item's all-style value, not the
normal placed-style number.

Library geometry is transformed in this order: first apply the local mirror,
then the placed-symbol rotation, then translate by the placed symbol's `at`
position.  `mirror x` reflects the local coordinate's Y component (across the
local X axis); `mirror y` reflects its X component.  Applying both is the
equivalent 180-degree local reflection.  This convention is compatible with
the schematic's stored-coordinate angle rule in **Scope and conventions**.

Symbol fields are already placed in schematic/page coordinates.  The symbol
transform does not move their stored anchors.  KiCad does, however, derive
their effective text orientation and justification from the parent symbol's
rotation and mirror while drawing, so that a field stays attached and legible.
The stored field `at`, effects, and justification remain the authoritative
file data; do not rewrite them merely to record a drawing-time adjustment.

Only a visible field with nonempty resolved text is drawn.  A library pin is
drawn only when its own `hide` is false and the renderer has not globally
suppressed hidden pins.  `pin_names hide` and `pin_numbers hide` suppress the
corresponding text on every selected pin.  An empty pin name or number is not
drawn.  The historical literal `~` meant an empty pin name or number only
before version `20250318`; in a current file it is ordinary text.  There is no
separate plotting rule which hides a Value field on a power symbol or a
Reference beginning with `#`: visibility is controlled by the field itself.

A nonzero library `pin_names offset` selects the inside-name layout: the name
is placed from the pin's inner/body end by that offset.  A zero offset selects
the outside layout alongside the pin.  Pin names and numbers are laid out on
opposite sides of the pin line when both are shown; with only one text it uses
the name-side layout.  Their exact clearance, font metrics, stacked-number
layout, and decoration geometry are renderer policy rather than serialized
geometry.

For a placed pin, an `alternate` names the matching library alternate.  It
replaces the effective pin name, electrical type, and graphical style; it does
not create independent placed-pin geometry.  A renderer that cannot resolve
the named alternate must retain the placed-pin record and use no invented
alternate geometry.

### Graphics, colours, and draw order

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

A junction dot is drawn only for a stored `junction` record.  Connectivity can
be inferred for netlisting without creating a plotted junction.  A zero
`diameter` means the renderer's default junction diameter; it does not encode
an implied junction.  Dangling-end indicators are editor overlays: the PDF
plot path draws none for wires, labels, sheet pins, or symbol pins.

For every label kind and sheet pin, `at` is the connection anchor.  Its
cardinal angle chooses the direction away from that anchor: `0` is +X, `90` is
−Y, `180` is −X, and `270` is +Y in schematic coordinates.  The label or pin
body extends in that directed orientation.  `shape` selects the stored
electrical/graphic shape in the same orientation; it does not change the
anchor or connectivity point.  `fields_autoplaced` records placement history
only and adds no plotted object.  A global label's intersheet-reference text
is a resolved text field: it is drawn only when that field is present and
visible.

A sheet draws its stored rectangle, effective stroke and fill, its visible
Sheetname and Sheetfile fields (and any other visible fields), and its stored
sheet pins at their own anchors and orientations.  Directive labels and rule
areas draw their ordinary stored label/boundary data.  A net-class flag is a
label/property convention, not a distinct plotted file primitive.  A
`bus_alias` is connectivity metadata and draws nothing by itself.

The effective DNP value is instance- and variant-sensitive: an active
variant's override replaces the placed symbol or sheet's stored `dnp` flag.
When it is true, KiCad dims the symbol/sheet and its fields and may add a DNP
overlay if that renderer option is enabled.  `exclude_from_sim`, `in_bom`,
`on_board`, and `in_pos_files` do not independently alter plotted geometry.

### Text resolution and layout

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
status text or the empty string.  Pin-qualified forms are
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

Labels and sheet pins supply their own non-private fields, then their enclosing
sheet context; they do not expose a generic net-name or connection-type token.
A global label additionally supplies `INTERSHEET_REFS` even if no such field
was stored: it is the current calculated intersheet-reference string, including
the project's configured prefix and suffix.  A directive label additionally
has its resolved `DNP` state.  A text box supplies no item-local names beyond
its text; it resolves through its current sheet.  Table cells additionally
supply their table/cell functions before the same sheet lookup.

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

There is an intentional historical-conversion exception. Converted legacy symbol entries retain their complete legacy path, including the final symbol UUID. Converted legacy sheet entries likewise retain their complete path, including the final sheet UUID. Do not remove that final component merely because a current canonical path is described in terms of sheet UUIDs. Likewise, when the historical conversion says to prefix a root path with the generated or read root UUID, convert legacy `/` to `/ROOT-UUID` exactly; do not normalize it back to current writer output `/`.

`symbol_instances` is a legacy root-level annotation store: `(symbol_instances (path FULL-INSTANCE-PATH (reference REFERENCE) (unit INTEGER) [(value STRING)] [(footprint STRING)] ...)...)`. `FULL-INSTANCE-PATH` ends in the placed symbol UUID; preceding UUIDs identify the sheet hierarchy. To convert an entry, locate the placed symbol by that final UUID, attach an `instances` entry to it, and retain the full path unchanged. The project name is not stored in the legacy entry: use the current project name supplied by the host project context, or the empty string when no project context is available.

If the final UUID cannot name a placed symbol in this file, do not discard or attach the entry to an arbitrary object. Keep it in a root-level legacy-instance store and write it back there. This is required for a root document that carries entries for other files in its hierarchy. Apply the same rule to a legacy `sheet_instances` entry whose final UUID names no sheet in this file.

Move legacy `value` and `footprint` to the placed symbol's Value and Footprint fields, then omit them from the current instance entry. If the destination field is absent, create a hidden field at the symbol position with angle `0`. Apply legacy entries in file order; when more than one supplies a value for the same destination field, the last one wins. Current writers place resolvable symbol instance data under each placed symbol and do not normally emit `symbol_instances`.

## Connectivity, graphics, and areas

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

A rule area contains exactly one boundary polyline plus flags: `(rule_area (exclude_from_sim yes|no) (in_bom yes|no) (on_board yes|no) (dnp yes|no) [(locked yes)] (polyline ...) [(custom_property NAME VALUE)]...)`. The child polyline is closed by semantics even if its first point is not repeated. Other shape kinds are not rule-area boundaries.

## Text boxes, tables, images, groups, and net chains

A text box is `(text_box TEXT (exclude_from_sim yes|no) (at X Y ANGLE) (size WIDTH HEIGHT) (margins LEFT TOP RIGHT BOTTOM) (stroke ...) (fill ...) (effects ...) (uuid U) [(locked yes)] [(custom_property NAME VALUE)]...)`. The text is positional. `size` is width/height from `at`, not an end point. Older development files use `(start X Y)` and `(end X Y)` instead. There is no serialized cached rendering state; font rendering is recomputed from the text, effects, and geometry.

A table is `(table (column_count INTEGER) (border (external yes|no) (header yes|no) [(stroke ...)]) (separators (rows yes|no) (cols yes|no) [(stroke ...)]) (column_widths WIDTH...) (row_heights HEIGHT...) (uuid U) (cells (table_cell ...) ...) [(locked yes)] [(custom_property NAME VALUE)]...)`.

Each cell is text-box-like: `(table_cell TEXT (exclude_from_sim yes|no) (at X Y ANGLE) (size WIDTH HEIGHT) (margins LEFT TOP RIGHT BOTTOM) (span COLUMN-COUNT ROW-COUNT) (fill ...) (effects ...) (uuid U) ...)`.

An image is `(image (at X Y) [(scale NUMBER)] (uuid U) (data BASE64-CHUNK...) [(locked yes)] [(custom_property NAME VALUE)]...)`. `data` concatenates unquoted base64 chunks before decoding. Current schematic images embed their own data; they do not use an embedded-file reference.  `at` is the **centre** of the rendered image, not a corner.  KiCad coordinates have X rightward and Y downward, so the decoded image's top-left pixel is at `(X−W/2, Y−H/2)` and its bottom-right pixel is at `(X+W/2, Y+H/2)`, where `W` and `H` are displayed width and height.  A missing `scale` means 1.  For decoded pixel dimensions `px_w` and `px_h`, selected horizontal PPI `P`, and scale `S`, the displayed size is `px_w × 25.4 × S / P` by `px_h × 25.4 × S / P` millimetres.  The image's horizontal decoder resolution selects `P`; if that metadata is absent, invalid, or at most 1, `P` is 300.  Vertical image resolution is ignored.

`(embedded_fonts yes|no)` is the schematic-wide font-embedding flag. Embedded resources have the layout `(embedded_files (file (name STRING) (type TYPE) [(data | BASE64-CHUNK... |)] (checksum STRING))...)`, where `TYPE` is `datasheet`, `font`, `model`, `worksheet`, or `other`. The literal vertical-bar atoms delimit the base64 chunks. The file format does not specify either a compression algorithm or a checksum algorithm. Therefore an interchange reader must retain the base64 chunks and checksum verbatim; it must neither decompress the payload nor verify or recompute the checksum. This is distinct from image `data`.

A group is `(group NAME (uuid U) [(locked yes)] [(lib_id LIBRARY-ID)] (members UUID...) [(custom_property NAME VALUE)]...)`. Its name is positional and members are UUID strings, not nested member records. A bus alias is `(bus_alias NAME (members MEMBER-STRING...))`.

A net chain is `(net_chain NAME (from REFERENCE PIN-NUMBER) (to REFERENCE PIN-NUMBER) [(net_class NAME)] [(color R G B A)] [(nets NET-NAME...)])`.

## UUIDs, ordering, and validation

Current files require a root UUID and UUIDs on persistent sheet objects, placed pins, and group-referenced items. Library pins have no UUID member; the placed-pin UUID is its own persistent identity and is used to associate the placed pin with its corresponding library pin. UUID text uses the canonical `8-4-4-4-12` hexadecimal form in writer output. A clean-room reader should not reject a file solely for non-canonical UUID spelling; preserve it unless an application needs strong identity validation. IDs used as references must be unique in their relevant namespace. Duplicate cached library IDs are an error. A missing cached definition makes a placed symbol unresolved, not discardable.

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
| `20240620` | Embedded files and the vertical-bar atom delimiter introduced. |
| `20241004` | Display `hide` members normalized to `(hide yes|no)`. Before this, bare `hide` in `pin_names`, `pin_numbers`, and library pins meant hidden. |
| `20250318` | Literal `~` stopped meaning an empty property/pin string. |
| `20250425` | Table-cell UUIDs introduced. |
| `20250513`–`20250922` | Group library IDs, custom symbol bodies, rounded rectangles, and stacked-pin notation introduced; preserve if unsupported. |
| `20251012`–`20260326` | Flat hierarchy, updated property members, variants, and corrected variant BOM semantics introduced. Write current variant lists. |
| `20260508` / `20260512` | Ellipses/ellipse arcs and net chains introduced. |
| `20260623` | Image PPI calculation was corrected. Use the image-scale conversion stated below. |
| `20260722`–`20261015` | Dedicated variant overrides, pin maps, polyline closing behavior, ending shapes, font defaults, and custom user properties introduced. Polyline closing behavior and font defaults do not require a data conversion; preserve the stored geometry and explicit font members. |

The historical bare/presence boolean acceptance is intentionally narrow. Before `20241004`, bare `hide` is valid only in library `pin_names`, library `pin_numbers`, and library pins. Current readers may additionally accept legacy absent-value forms for `show_name`, `do_not_autoplace`, `locked`, and `fields_autoplaced` as true; current writers use explicit `yes` or `no`. `exclude_from_sim`, `in_bom`, `on_board`, `in_pos_files`, and `dnp` require explicit `yes` or `no`; do not infer them from presence.

### Required upgrade mappings

For versions before `20210606`, an overbar is delimited by a single tilde: `~TEXT~`. Convert an opening tilde to `~{`, the matching closing tilde to `}`, and close an unclosed overbar at end of string. A space, closing brace, or closing parenthesis terminates an open old-style overbar before that character. A doubled tilde means one literal tilde. Do not convert a string only when it begins with `~{`; apply the conversion everywhere else, including a later `~{` sequence. Thus the old text `a ~{x}` converts exactly to `a ~{{x}}`. Apply this to schematic drawing text, labels, sheet-pin text, library text, library pin names/numbers, and Value-field text; do not apply it blindly to arbitrary property names or values. `20210621` additionally applies the same rule to bus aliases and members.

For legacy root `(symbol_instances ...)`, use the conversion rule in the sheet-instances section: the final UUID in each path identifies the placed symbol, but the full path is retained in that symbol's current instance entry. Its project name is supplied by the containing project; use empty string when unavailable. For a root `(sheet_instances ...)` read before `20221002`, prefix the path with the root UUID that was generated or read for that schematic. In particular, legacy `/` becomes `/ROOT-UUID`; do not collapse it to `/`. For historical sheet instance records stored at the root, attach each path to the sheet named by the final sheet UUID; retain the full hierarchy path and page. If that symbol or sheet is not in this file, retain the entry in the root-level legacy store rather than dropping it. For symbol and sheet records already carrying `(instances (project ...))`, no structural conversion is needed: retain the project group, path, reference/unit or page, and move only the obsolete `value`/`footprint` members to symbol properties at `20221126`. Create a hidden field at the symbol position with angle `0` when the destination field is absent; when multiple historical entries supply the same field, the final entry wins.

For image scale, let `S` be the stored scale, `P` the corrected PPI, and `Pold` the pre-`20260623` PPI. A missing `scale` means `S = 1`. To write current scale while preserving displayed size: for file versions through `20230121`, write `S × P / 300`; for versions `20230122` through `20260622`, write `S × P / Pold`; for `20260623` and later, write `S` unchanged. If the resulting scale is exactly `1`, omit the `scale` member; otherwise write it.

Both `P` and `Pold` use only the decoded image's horizontal resolution option. Vertical resolution is ignored. KiCad itself does not parse PNG `pHYs`, JPEG JFIF or EXIF, BMP, TIFF, or any other container metadata in the schematic reader; it relies on the image decoder to expose a horizontal resolution number and its unit. Consequently the file format does not define a per-image-format metadata-precedence rule. A compatible implementation must use the metadata interpretation of its selected image decoder, or preserve the stored scale and image bytes unchanged when that interpretation is unavailable. In the decoder interface KiCad uses, a PNG `pHYs` resolution is presented as a pixels-per-centimetre decimal value; other decoder-provided units are treated as pixels per inch unless explicitly marked pixels per centimetre.

Start with `P = 300`. Read horizontal resolution as a locale-independent decimal number. If it is greater than `1`, set `P` to the nearest integer of that number when the unit is pixels per inch, or to the nearest integer of that number multiplied by `2.54` when the unit is pixels per centimetre. If it is absent, invalid, or at most `1`, leave `P` at `300`. A PNG `pHYs` record whose unit is `0` declares only an aspect ratio, not a physical resolution: treat it as absent, irrespective of its X and Y values.

Start `Pold` from the same default. For a usable horizontal resolution, first truncate the pixels-per-centimetre value to an integer, then multiply by `2.54` and round to the nearest integer. For a pixels-per-inch value, first truncate directly to an integer. The truncation occurs before conversion and rounding, and only in the historical calculation. If horizontal resolution is absent, invalid, or at most `1`, `Pold` is `300`; this includes a PNG `pHYs` record with unit `0`.

Variant lists retain the same enclosing `(variant ...)` placement under a symbol or sheet path. Before `20260306`, the stored `(in_bom yes|no)` bit has inverted internal meaning: on conversion to current semantics, write the logical inverse of the old bit. The other common members—`name`, `dnp`, `exclude_from_sim`, `on_board`, `in_pos_files`, and field overrides—retain their values. Preserve unknown variant members. Later dedicated `symbol_override` and pin-map members must be retained and written in their current variant position; they do not require a value conversion.

The bad `20210126` placed-pin UUIDs are not library-pin UUIDs and must not be copied. Allocate a new UUID for each placed pin, associate it with its parent placed symbol and pin number, and retain that new UUID on later writes. A normal placed-pin UUID remains distinct from every library-pin record, which has no UUID.

For a pre-`20220328` text box, `(start X Y)` and `(end X Y)` define the two corners. Write `(at X Y 0)` using the start point and `(size END-X minus START-X, END-Y minus START-Y)`. The legacy form contains no rotation; set the current text angle to zero.

There is no `tstamp` spelling in this S-expression schematic format. Saving to the current format must set the current version and use current spellings, explicit booleans, UUIDs, and current instance locations. It must not retain an old header while adding newer constructs. An implementation offering an older target needs an explicit, tested downgrade path; otherwise it must refuse the conversion or preserve unsupported data without claiming a successful old-format export.

For ordinary edits, do not regenerate existing UUIDs, instance paths, pin UUIDs, cached definitions, embedded resource data, variants, or unknown forms.
