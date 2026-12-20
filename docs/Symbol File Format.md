# KiCad Symbol Library File Format

This document specifies KiCad’s standalone modern symbol-library format: a UTF-8 `.kicad_sym` file. It is intentionally source-free and is intended to permit an independent implementation. It does not describe legacy `.lib` files, schematic `.kicad_sch` files, or symbol-library tables. The packed/unpacked directory convention is specified separately in [Symbol Library Directory Format](Symbol%20Library%20Directory%20Format.md).

A reader that edits a library must preserve an unknown list at the parent where it occurred. Do not infer electrical information, inheritance, or drawing geometry from a rendered preview.

Shared terminology for strict reading, lossless preservation, versions, UUIDs,
and text markup is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## File identity, version, and coordinate system

The root expression is:

`(kicad_symbol_lib (version INTEGER) (generator STRING) (generator_version STRING) SYMBOL...)`

The reviewed KiCad 11 writer uses `20261130`. `generator` and `generator_version` identify the producer; they do not alter semantics. A reader must reject a declared version newer than the highest version it implements, or retain the file as opaque source without claiming to understand it. The initial modern format version is `20200126`.

All coordinates, text sizes, pin lengths, line widths, radii, margins, and offsets are decimal millimetres. The library coordinate system has X increasing rightward and Y increasing upward. Geometry is therefore not in the same Y orientation as a schematic sheet. Angles are decimal degrees unless a layout explicitly says tenths of a degree. Positive geometric angles are counter-clockwise in this Y-up coordinate system. A tenth-of-a-degree text angle has the same direction; only its numeric unit differs. This matches the counter-clockwise visual orientation of the resulting library-symbol text and pins on a schematic.

The root may contain `generator`, historical `host`, `generator_version`, and `symbol` records. Historical host syntax is `(host eeschema [HOST-VERSION])`; the optional second value is producer metadata. A current writer emits `generator` and `generator_version`, then symbols. Symbol order matters for inheritance: write each parent before every symbol which extends it.

## Lexical grammar

The file is an S-expression document. A list is an opening parenthesis, a head atom, zero or more atoms or lists, and a closing parenthesis. Whitespace and indentation have no meaning. A line with `#` as its first non-whitespace character is a comment; comments are non-semantic and need not be reproduced.

Double quote is the only string delimiter. Quoted text is UTF-8 and may not contain a raw newline. Readers must accept escapes for quote, backslash, `a`, `b`, `f`, `n`, `r`, `t`, `v`, one to three octal digits, and `x` followed by one or two hexadecimal digits. There are no Unicode escapes; Unicode characters are ordinary UTF-8 text.

An unquoted atom is nonempty and excludes ASCII space, tab, carriage return, newline, parentheses, and, from version `20240529`, vertical bar. A number accepts an optional sign, decimal point, and exponent. Integers are acceptable wherever a decimal is expected. Writers should quote all user strings, including symbol names, property names and values, pin names and numbers, and footprint identifiers. Reserve unquoted atoms for keywords and enumerations.

Current Boolean members use `(name yes)` or `(name no)`. Boolean absence means that the member was not supplied; it is not a third Boolean spelling. The historical bare `hide` form is only permitted where this document explicitly notes it.

## Shared records

| Meaning | Layout |
| --- | --- |
| point | `(at X Y ANGLE)`, `(start X Y)`, `(mid X Y)`, `(end X Y)`, `(center X Y)`, or `(xy X Y)` |
| point list | `(pts (xy X Y) ...)` |
| stroke | `(stroke (width WIDTH) (type STYLE) [(color R G B ALPHA)])` |
| fill | `(fill [(type TYPE)] [(color R G B ALPHA)])` |
| custom user property | `(custom_property NAME VALUE)` |
| line ending | `(start_shape|end_shape ENDING-STYLE [(length LENGTH)] [(width WIDTH)] [(stroke ...)])` |

`STYLE` is one of `solid`, `dash`, `dot`, `dash_dot`, `dash_dot_dot`, or `default`. The spelling uses underscores, not hyphens. `ENDING-STYLE` is independently one of `arrow`, `circle`, `square`, `arrow_open`, or `none`. `TYPE` is `none`, `outline`, `background`, `color`, `hatch`, `reverse_hatch`, or `cross_hatch`. A missing fill type means no fill. Colour channels R, G, and B are integer channels; alpha is a decimal. A reader should retain rather than reject unusual numeric values, because rendering normalization is not a file-validity rule.

An effects record is `(effects (font (size HEIGHT WIDTH) [(face STRING)] [(line_spacing NUMBER)] [(thickness WIDTH)] [(bold yes|no)] [(italic yes|no)] [(color R G B ALPHA)]) [(justify [left|right] [top|bottom] [mirror])] [(hide yes|no)] [(href URL)])`. Missing horizontal and vertical justification means centred. `mirror` is ignored on library text, but is syntactically accepted. `href`, not `hyperlink`, is the serialized hyperlink member in both symbol libraries and schematics. A current writer supplies explicit Boolean values. Before `20260826`, the thickness of bold stroke-font text was its rendered thickness; from that version it is the base thickness and bold renders at 1.6 times that width. The multiplier is rounded in internal units (10,000 units per millimetre); a writer converting old data must divide by 1.6 with nearest-unit rounding. A font with no `face`, and the explicit faces `Default Font` and `KiCad Font`, are stroke fonts; other faces are outline fonts.

## Top-level symbol

A symbol begins with a positional library item name:

`(symbol SYMBOL-NAME SYMBOL-MEMBER...)`

`SYMBOL-NAME` is the item name, not the filesystem name. A canonical standalone-library name is nonempty UTF-8 and does not contain `<`, `>`, double quote, backslash, colon, tab, carriage return, or newline. A current writer quotes it. A reader may accept a qualified input such as `Lib:Part`; `Lib:` is an external lookup nickname, not part of the local standalone-library namespace. It must use `Part` as the local name and a canonical standalone writer emits `Part` without the prefix. `extends` names are local names and must not carry that prefix. A slash is a valid item-name character. In a historical top-level symbol name, nested body name, or `extends` name only, the exact sequence `{slash}` means `/`; it is not an escape in other strings or property values.

There are two forms:

- A root symbol owns its fields, drawing bodies, pin definitions, and symbol-wide options.
- A derived symbol begins `(symbol DERIVED-NAME (extends PARENT-NAME) ...)`. It inherits the parent definition and normally has only overrides such as fields, pin-map data, embedded resources, and its own properties. A parent must occur before its derived symbol and must resolve by name in the same library.

Do not copy inherited graphics or pins into a derived symbol during a lossless read. Keep the inheritance relationship and apply normal inheritance at evaluation time. Canonical derived-symbol output contains `extends`, `property`, `associated_footprints`, `pin_maps`, `embedded_fonts`, and `embedded_files`. The four known Boolean flags `exclude_from_sim`, `in_bom`, `on_board`, and `in_pos_files` are also readable on a derived symbol and have their ordinary Boolean meanings. Current canonical output does not normally emit those derived overrides, so retain them verbatim in lossless data rather than merging them into the parent or dropping them. Other root-symbol members or nested body graphics in a derived symbol are non-canonical extension material: preserve them losslessly rather than silently applying, merging, or discarding them.

### Effective derived fields

For evaluation of a derived definition, begin with the root definition
and apply each descendant's overrides in inheritance order, from the
root's direct child through the requested symbol. Take the root's
body graphics, pins and units. For each mandatory field, a descendant's
nonempty stored text replaces the whole inherited field (including
its position, attributes and flags); an empty text inherits the
existing field regardless of the descendant's other effects. For a
nonmandatory field, match its exact, case-sensitive name, and either
replace the whole inherited field or add it. An explicitly empty
nonmandatory field is still an override. The deepest descendant's
nonempty keywords and footprint-filter list replace earlier ones;
an empty list or string inherits. Exclusion flags are inherited
from the root for this flattening operation. Resolve the effective
pin-map/associated-footprint bundle as described in the next section
on footprint associations and pin maps.
An effective flattened symbol takes the requested symbol's name
and library identifier. This evaluation does not change the stored
inheritance relationship. Cyclic or missing-parent inheritance is
invalid input and need not produce a meaningful effective definition.

### Root-symbol members

| Member | Layout and meaning |
| --- | --- |
| power status | `(power)`, `(power global)`, or `(power local)`; bare/no argument means global |
| body styles | `(body_styles [demorgan] [STYLE-NAME...])` |
| pin-name display | `(pin_names [(offset LENGTH)] [(hide yes|no)])` |
| pin-number display | `(pin_numbers [(hide yes|no)])` |
| simulation/assembly state | `(exclude_from_sim yes|no)`, `(in_bom yes|no)`, `(on_board yes|no)`, `(in_pos_files yes|no)` |
| jumper state | `(duplicate_pin_numbers_are_jumpers yes|no)` and `(jumper_pin_groups (PIN-NUMBER...)...)` |
| field | `property` as specified below |
| footprint association | `associated_footprints` as specified below |
| pin-to-pad maps | `pin_maps` as specified below |
| body | nested `symbol` as specified below |
| resources | `(embedded_fonts yes|no)` and `embedded_files` |

The four simulation/assembly members use their stated positive sense. For example, `in_bom no` means excluded from the bill of materials. Pin-name offset is a length. Pin-name and pin-number `hide` are visibility controls, not deletion instructions.

Before `20241004`, the display records may use a bare `hide`: `(pin_names hide)` and `(pin_numbers hide)`. A current writer must emit `(hide yes)` instead. The same historical bare `hide` is accepted on an individual pin.

`body_styles` uses the bare atom `demorgan` for the traditional alternate body. Otherwise each quoted or unquoted item is a body-style name. The normal style is number `1`; further style numbers select entries in body-style order. Before `20250827`, libraries did not reliably declare all body styles; a reader may infer the legacy De Morgan alternative only for an old file with no declaration.

Jumper groups are nested anonymous lists. Each group lists one or more pin numbers, typically quoted: `(jumper_pin_groups ("1" "2") ("3" "4"))`. The group relation declares pins which may share a number as jumpers; it does not redefine pin identity.

### Fields and ordinary properties

Fields are visible or hidden symbol metadata and use `property`, not `custom_property`:

`(property [private] NAME VALUE (at X Y ANGLE) [(show_name yes|no)] [(do_not_autoplace yes|no)] [(hide yes|no)] [(effects ...)] [(custom_property NAME VALUE)]...)`

`private` is a positional bare atom before the field name. It was introduced for writer output at `20241209`, but readers accept it at every version. `at` is required in current output. `show_name` controls the field-name label; `do_not_autoplace` prevents automatic placement; `hide` controls visibility. A historical `(id INTEGER)` child is ignored at every read version and is never written. Standard names such as `Reference`, `Value`, `Footprint`, `Datasheet`, and `Description` identify the mandatory fields. The following historical property names use the same syntax but have special model semantics.

| Property name | Meaning |
| --- | --- |
| `ki_keywords` | Symbol keyword string. |
| `ki_fp_filters` | Whitespace-separated footprint filters, with the shared name escapes decoded per filter. |
| `ki_description` | Legacy spelling of the mandatory `Description` field (used through KiCad 7); only its text is transferred. Current output uses `Description`. |
| `ki_locked` | Unit lock. Presence locks the symbol units against interchange, irrespective of the property value. Absence means unlocked. Canonical output for a locked root uses an empty-valued `ki_locked` property with ordinary field position/effects. Derived symbols inherit the root lock. |

The five mandatory fields always exist in the parsed definition, even if
no corresponding property occurs in the file. An omitted field has
empty text, position `(0, 0)`, angle zero, default stroke font (no
explicit face), size 1.27 × 1.27 mm, thickness zero, centre justification,
line spacing 1, no bold or italic, unspecified colour, name not shown,
and no private flag. Reference and Value are visible; Footprint,
Datasheet and Description are hidden. These values participate in enabled
library parity comparisons. A present mandatory property replaces the
entire default field; mandatory names are recognized ignoring case.

If both `Description` and `ki_description` occur, read them in file order.
A `Description` property replaces the entire field, and a subsequent
`ki_description` updates only its text. Thus the last occurrence controls
the text, and the ordinary property, if present, controls its attributes.
The `ki_description` property itself never supplies effects or position.
When a descendant is flattened, however, its mandatory Description field
with nonempty text replaces the whole inherited field. This applies even
when that field's text came from `ki_description`, in which case the
remaining attributes are those of the descendant's default Description
field (or its own ordinary Description property, if present).

Other property names, including unrecognized `ki_` names, are ordinary user fields. Preserve them. The four reserved keys above are consumed into their corresponding model attributes or mandatory field; their original property styling is not separately compared.

Library symbols have no serialized `dnp` flag. The placed schematic symbol and its variants carry that state. The library parity option `dnp_flags` therefore normally compares false on both sides of a file-based comparison.

A field angle is part of its text style, even though it is stored as the third value of `at`. The underlying text attributes `underline`, `keep_upright` and `multiline` have no separate native symbol-file field or effects keywords. For library fields their default values are false, false and true respectively. Ordinary file readers need no extra members for them; they compare equal after loading.

`custom_property` is a metadata pair attached to the enclosing field, pin, text, text box, or—starting with `20261015`—graphic shape. It is not an alias for a visible `property` field. It was introduced for symbol data at `20260830`; shape custom properties begin at `20261015`.

### Footprint associations and pin maps

Footprint associations are:

`(associated_footprints (footprint FOOTPRINT-LIBRARY-ID [(map MAP-NAME)])...)`

A map name selects a named pin-to-pad relation. Pin maps are:

`(pin_maps (pin_map MAP-NAME (entry PIN-NUMBER PAD-NUMBER)...)...)`

Entries are strings; neither a pin number nor a pad number is necessarily numeric. Pin maps were added at `20260629`. Map names are unique in canonical data: when duplicate `pin_map` lists occur, the later contents replace the earlier contents but retain the earlier list's position among distinct maps. An associated-footprint `map` is allowed to name no map; retain that unresolved association rather than rejecting the whole symbol.

Pin maps and associated footprints inherit as **one bundle**. Starting from the requested symbol, choose the first ancestor (including the symbol itself) with a nonempty pin-map collection or nonempty associated-footprint list. Use both of that definition's collections, even if one is empty. If both collections are empty, inherit both from the parent. Do not merge map names or footprint entries between ancestors. Explicitly empty records are equivalent to empty collections and do not block inheritance. A named map with no entries still counts as a map.

## Unit and body storage

Every root symbol may contain nested body records:

`(symbol BODY-NAME [(unit_name DISPLAY-NAME)] DRAWING-OR-PIN...)`

The current body name is `ROOT-NAME_UNIT_STYLE`, where `ROOT-NAME` is the
outer symbol's item name and `UNIT` and `STYLE` are decimal integers. A
standalone symbol library stores its outer symbols by item name, without a
library nickname, so this is the same unprefixed spelling used when that
symbol is copied into a schematic cache. Unit `0` means artwork common to all
logical units. Positive units are the numbered logical units. Style `1` is
normal; style `2` is the De Morgan alternate when `body_styles` contains
`demorgan`, and higher values select later declared named styles. This encoded
name is the only storage for unit/style membership; the child has no separate
`unit` or `style` member.

Do not split an unfamiliar body name by guessing. Preserve it as an opaque nested body or reject it in semantic strict mode. `unit_name` was added at `20220914` and labels a logical unit for display.

The only children of a nested body are `unit_name` and drawing primitives or pins. In particular, `property` is not valid inside a body. Any draw item in a body applies to that body’s unit/style. A root-level draw item is compatible input and applies to unit 1, style 1 for historical reasons; a current writer moves it into an explicit `ROOT-NAME_1_1` nested body. This normalization also applies to library symbols cached in a schematic’s `lib_symbols` section. Fields are symbol-level metadata and never have unit/style membership. On upgrade, add `(body_styles demorgan)` only when the old library has an actual alternate (style 2) body. Do not manufacture that declaration merely because the file predates `20250827`; when it is absent, determine the old De Morgan state from the bodies present.

## Pins

Pins have two positional tokens—electrical type and graphical style—followed by members:

`(pin ELECTRICAL-TYPE GRAPHICAL-STYLE (at X Y ANGLE) (length LENGTH) [(hide yes|no)] (name TEXT [(effects ...)]) (number TEXT [(effects ...)]) [(number_display MODE)] [(stack_icon_on_name yes|no)] [(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)] [(custom_property NAME VALUE)]...)`

`at`, `length`, `name`, and `number` are required in current-writer output. A tolerant reader accepts an older or incomplete pin lacking one or more of them, using its retained source or a display default; a strict current writer must refuse to invent a missing member. Pin angles are exactly `0`, `90`, `180`, or `270`. They specify the direction from the pin’s connection end toward its body. A pin with `hide yes` remains electrically present but is not drawn.

Electrical types are `input`, `output`, `bidirectional`, `tri_state`, `passive`, `unspecified`, `power_in`, `power_out`, `open_collector`, `open_emitter`, `free`, and `no_connect`. The historical spelling `unconnected` is readable as `no_connect`.

Graphical styles are `line`, `inverted`, `clock`, `inverted_clock`, `input_low`, `clock_low`, `output_low`, `edge_clock_high`, and `non_logic`.

The two [stack display members](#kicad-11-changes) were introduced at `20261123`. Pin name and number are strings. Their optional effects control their displayed text size and style. An `alternate` gives an alternate pin function, positional alternate name, electrical type, and graphical style. Library pins do not have persistent UUIDs; any UUID child is unknown material, not a link target.

For a declared version before `20210606`, legacy overbar conversion applies to library graphic text, pin names, pin numbers, and the Value field only; it does not apply to text boxes, alternate-pin names, or other field values. The conversion is a left-to-right state machine: a lone `~` opens or closes an overbar; `~~` produces one literal `~`; a space, `}`, or `)` closes an open overbar before that character; and an unclosed overbar is closed at end of string. If the input is exactly `~`, or contains the newer `~{` sequence, leave the entire string unchanged. The writer representation is `~{text}`. Before `20250318`, a field value, pin name, or pin number consisting exactly of `~` represents empty text. A modern writer writes an actual empty string instead.

Starting at `20250901`, the text in a pin `number` may use stacked-pin notation: `[ITEM,ITEM,...]`. An item is ordinarily a literal pin number or an inclusive range such as `1-4`, `A1-A4`, or `AA1-AA3`; ranges conventionally use matching nonnumeric prefixes. The outer number remains one quoted string in the file. From `20260622`, a literal item escapes the structural characters `[`, `]`, comma, hyphen, and backslash by preceding each with backslash. Pin-number text remains syntactically opaque at file-read time: a reader does not reject empty items, unmatched range prefixes, or other malformed stacked notation. It preserves the string exactly.

For a conversion preserving historical meaning, the following rules apply. Direct KiCad 11 checking instead interprets the loaded number with current escapes at every file date. Keep the original spelling available for that check.

To upgrade a pre-`20250901` literal pin number that resembles stacked syntax, encode that complete literal as one current stacked item and escape each structural character. Thus the old literal `[1,2]` becomes the current spelling `[\[1\,2\]]`, which resolves to the one literal pin number `[1,2]`. Likewise, to preserve a literal backslash inside a `20250901`–`20260621` stacked item, escape that backslash in current output. Therefore an upgrade to a current target need not refuse either case. A writer targeting before `20250901` must not emit bracketed notation, and a writer targeting `20250901` through `20260621` must not emit backslash-escaped stacked items because those targets would interpret them differently.

## Drawing primitives

Each shape, graphic text, or text box can begin with positional bare `private` before its normal positional content, at every version. It marks library-internal artwork. `private` is not valid on a pin. A primitive may carry the members stated below and, where supported by the version, custom properties.

| Primitive | Layout |
| --- | --- |
| arc | `(arc [private] (start X Y) (mid X Y) (end X Y) (stroke ...) [(fill ...)] [(start_shape ...)] [(end_shape ...)] ...)` |
| Bezier | `(bezier [private] (pts (xy X Y) (xy X Y) (xy X Y) (xy X Y)) (stroke ...) [(fill ...)] [(start_shape ...)] [(end_shape ...)] ...)` |
| circle | `(circle [private] (center X Y) (radius R) (stroke ...) [(fill ...)] ...)` |
| rectangle | `(rectangle [private] (start X Y) (end X Y) [(radius R)] (stroke ...) [(fill ...)] ...)` |
| polyline | `(polyline [private] (pts (xy X Y) ...) (stroke ...) [(fill ...)] [(start_shape ...)] [(end_shape ...)] ...)` |
| text | `(text [private] TEXT (at X Y TENTHS-DEGREE) (effects ...) ...)` |
| text box | `(text_box [private] TEXT (at X Y ANGLE) (size WIDTH HEIGHT) (margins LEFT TOP RIGHT BOTTOM) (stroke ...) (fill ...) (effects ...) ...)` |
| ellipse | `(ellipse [private] (center X Y) (major_radius R) (minor_radius R) (rotation_angle A) (stroke ...) [(fill ...)] ...)` |
| elliptical arc | `(ellipse_arc [private] (center X Y) (major_radius R) (minor_radius R) (rotation_angle A) (start_angle A) (end_angle A) (stroke ...) [(start_shape ...)] [(end_shape ...)] [(fill ...)] ...)` |

A Bezier has exactly four points: start, first control, second control, end. A filled polyline is closed by meaning; a writer should either repeat the first point as the last point or write a closed outline consistently. Rectangle radius is a length. `stroke` is required in current writer output. For library shapes, an entirely absent `stroke` retains the stored default width of zero and type `default`. A present `stroke` with no `width` instead starts at six mil (0.1524 mm) and type `default`; explicit `(width 0)` retains zero. These are the values used for library parity, regardless of the width substituted when drawing a zero-width stroke. The rule applies equally to standalone and cached library definitions. A current writer emits an explicit stroke.

Text is exceptional: its stored angle is tenths of a degree, not degrees. This applies at every symbol-library version and also to a library symbol cached in a schematic. Text-box angle is degrees. Text effects contain the text’s visible font and justification. A library graphic text is hidden by `(effects ... (hide yes))`; historical bare `hide` in its effects also means `hide yes`. Hidden graphic text remains a `text` primitive. Do not convert it to `property`: `property` is not legal in a nested body, a field cannot preserve unit/body-style membership, and an empty property name is invalid. A lossless writer retains the text primitive in place. A graphic text does not validly carry `uuid`, `locked`, `exclude_from_sim`, `fields_autoplaced`, or label-field members. If such an extension accompanies hidden text, retain the whole original text list or refuse canonical writing; do not partially convert it. Modern designs should use fields for new hidden metadata where unit/style-specific placement is not required.

Current arcs use start, midpoint, and end. Before `20211014`, a legacy arc has `(start SX SY)`, `(end EX EY)`, and `(radius (at CX CY) (length R) (angles START END))`. `length` and `angles` identify the legacy radius form; its geometry is recovered from centre and endpoints. Coordinates are first rounded independently to the nearest `0.000001` mm. There is no radius-consistency tolerance: do not compare `length`, distance C-to-S, and distance C-to-E as a validity test. The converted radius is the distance C-to-E, not their mean and not `length`.

To upgrade, use the counter-clockwise direction in the file’s Y-up coordinates. Start with the directed circular sweep E-to-S. If that sweep is greater than 180 degrees, instead use S-to-E; if it is exactly 180 degrees retain E-to-S. The midpoint is the point halfway along the selected sweep, rounded independently to the nearest `0.000001` mm. Write the converted `start` and `end` as their rounded input coordinates. The legacy `length` and `angles` do not choose a different sweep. When C, S, or E is missing; C equals S or E; or S and E have the same radial direction, including a zero sweep, the arc defines no drawable geometry (KiCad could not draw it either), so drop it. This special rule also applies to a cached library-symbol arc in a schematic whenever the arc uses the legacy radius form; it is selected by that form, not by the enclosing schematic version. Do not replace it with generic screen-coordinate rotation.

Native ellipse primitives begin at `20260508`. Line-ending shapes begin at `20260710`. A target older than either milestone cannot faithfully represent the later construct and must refuse conversion unless it has an explicitly selected, loss-aware downgrade policy.

## Embedded resources

`(embedded_fonts yes|no)` is a Boolean preference on the outer
library symbol definition, including a derived definition in KiCad
10.0.0. The value is the unquoted atom `yes` or `no`, and omission
means `no`. It controls embedding of eligible fonts for that symbol
on save. Payload availability is determined separately by the stored
resources. This flag began in library revision `20240529` and is
supported in the KiCad 10.0.0 library revision `20251024`. It also
appears on outer cached definitions in schematics. Preserve the
preference and its resource records when converting to KiCad 10.

The payload records are:

`(embedded_files (file (name NAME) (type TYPE) [(data | BASE64-CHUNK... |)] (checksum CHECKSUM))...)`

`TYPE` is `datasheet`, `font`, `model`, `worksheet`, or `other`. The literal vertical-bar atoms delimit base64 data. These resources begin at `20240529`; the checksum algorithm changed at `20240819`. The payload uses the Zstandard compression and checksum rules described under embedded resources in [Schematic File Format](Schematic%20File%20Format.md). An implementation that cannot process the resource must preserve every base64 chunk and checksum verbatim.

## Compatibility and writing rules

The historical presence forms `(show_name)`, `(do_not_autoplace)`, `(bold)`, and `(italic)` mean `yes`. Readers accept them at every version; current writers emit explicit `yes` or `no`. For pre-`20260826` bold stroke-font migration, first round the parsed decimal thickness to the nearest internal unit (10,000 units per millimetre). Then divide that integer by 1.6, round to the nearest internal unit, and break an exact half away from zero; finally clamp the base thickness to at least two internal units. Do not divide the raw decimal value before its initial internal-unit rounding.

| Version | Change relevant to a reader or writer |
| --- | --- |
| `20200827` | `generator` replaced historical `host`. |
| `20200908` | `in_bom` and `on_board` state added. |
| `20210619` | New `~{...}` pin/text overbar notation in writer output. The compatibility conversion threshold is `20210606`, as specified under Pins. |
| `20211014` | Modern arc representation. |
| `20220126` | Text boxes. |
| `20220328` | Text boxes use `at`/`size` rather than `start`/`end`. |
| `20220914` | Unit display names; fields no longer serialize legacy numeric IDs. |
| `20231120` | `generator_version`. |
| `20240529` | Embedded files and vertical-bar token rule. |
| `20240819` | Embedded-file checksum algorithm changed. Preserve old checksum text verbatim when upgrading; do not recalculate it solely because the enclosing library version changes. |
| `20241209` | Private fields. |
| `20250318` | A literal `~` no longer denotes empty pin text. |
| `20250324` | Jumper pin groups. |
| `20250827` | Explicit custom body-style declaration. |
| `20250829` | Rounded rectangles. |
| `20250901` | Stacked-pin notation. |
| `20260508` | Native ellipses and elliptical arcs. |
| `20260622` | Escaped special characters in stacked-pin notation. |
| `20260629` | Pin-to-pad maps. |
| `20260710` | Line ending shapes. |
| `20260826` | Bold/thickness semantics. |
| `20260830` | Custom user properties. |
| `20261015` | Custom user properties on shapes. |
| `20261106` | Pin metadata persistence update shared with schematic files. |
| `20261123` | Per-pin stacked number display. |
| `20261130` | Line endings on elliptical arcs. |

A current writer emits version `20261130`, quoted user strings, explicit Boolean values, modern arc/text-box spellings, and nested unit bodies. It must not claim an older target version while emitting constructs introduced later. For a requested older target, preserve the requested version only when every construct has an exact representation at that target; otherwise refuse the conversion or require an explicitly loss-aware downgrade policy.

When saving an old library normally, upgrading to the current format is the safe default. Never silently lower a declared format version. If a lossless writer cannot type an unknown or future list, it must retain that list verbatim and must not claim to have canonicalized the library.

## KiCad 11 changes

Apply these forms both to standalone symbol libraries, including files in a `.kicad_symdir`, and to matching cached definitions inside a schematic. The latter use the schematic header version. The [review checklist](KiCad%2011%20Format%20Changes.md) also lists same-version fixes.

At `20261106` the symbol-library header advances with the pin metadata persistence change. The library pin’s repeatable `(custom_property "KEY" "VALUE")` keeps its existing name/value grammar. The newly persisted instance-pin and sheet-pin placements are described in the [schematic format](Schematic%20File%20Format.md#kicad-11-changes).

At `20261123`, a library pin can include these siblings of `number`.

    (number_display all|first|first_and_icon|first_and_count|icon_only)
    (stack_icon_on_name yes|no)

`all` and `no` are the defaults and are normally omitted. For a stack of at least two pins, the first three non-default number modes draw the first display number alone, with a stack icon, or with the multiplicity respectively. `icon_only` draws the icon at the number position. The name-side flag independently requests an icon beside the pin name. The first display number is the natural minimum of the expanded stack. Electrical expansion, pin mapping and authored number spelling remain independent. Effective non-default notation with no equivalent in the old renderer is an appearance loss on downgrade.

At `20261130`, `ellipse_arc` accepts the existing line-ending `start_shape` and `end_shape` forms after its stroke in normal output. Omit the forms for no ending, and preserve positions, colours and stroke/fill under the same rules as other line endings. Full `ellipse` has no endpoints. The same-version polygon writer also restores the duplicated final point on closed ordinary polylines, with the reader keeping one copy of that point and a closed flag internally.

### Stacked-pin count and icon

For `first_and_count`, draw the first displayed pin number, the stack icon, then the count as plain decimal digits. For three pins the layout is the first number, the icon and `3`, without an `x` character. The count uses three fifths of the configured number text size and its centre is one fifth of that size below the normal number-text centre. Measure the first number using the configured font, then leave one quarter of the icon size before the icon. Leave one eighth of the icon size from the icon to the count. `first_and_icon` omits the count and its gap. With `icon_only`, centre the icon on the number line before applying any outward shift needed to fit the line relative to the pin.

Use the number text size for the icon's size basis. If it is zero, use the name text size, then 50 mil if that also vanishes. Cap the size basis at 1.5 mm. The icon consists of three parallel filled bars, each four fifths of that basis long and one eighth thick, with centres three tenths of the basis apart. Length runs in the text direction. Rotate with vertical text. The thickness is at least one schematic coordinate unit, and positions and sizes are quantised to the schematic grid of internal coordinates.

A name-side icon uses the name's text size capped at 1.5 mm. Its centre is three quarters of that size beyond the appropriate edge of the name's text rectangle, leaving a nominal gap of 0.35 times the size. It goes farther into the body for inside names and outward for outside names. On the canvas, a visible alternate-function icon takes the first slot and moves the stack icon one more icon size outward. The plot has no such alternate-function icon. Only a valid stack of at least two pins receives these icons.

### Line-ending placement and automatic size

A terminal shape is anchored at the original endpoint. For a segment or an open polyline it faces outward along the adjacent segment. For circular and elliptical arcs it faces along the outward tangent at the original endpoint, even when the stroked arc stops short under the ending. An elliptical arc uses the tangent of the rotated ellipse. For a cubic Bézier with a shortened body, point from the shortened curve's visible endpoint towards the original endpoint. If that direction is unavailable, use the endpoint direction away from the adjacent control point, falling back to the first or last segment of the drawn curve for a coincident control point. For an open arrow on a Bézier, use the chord from a point one effective arrow length in along the curve back to the original endpoint, limited to the available curve length.

Positive stored length and width each supply the corresponding dimension. If just one is positive, use it for both dimensions. When neither is positive, length and width are each five times the effective width of the parent stroke. For a 6 mil stroke this is 30 mil (0.762 mm) in both dimensions. The parent's effective width includes the relevant schematic or symbol line default and applicable minimum pen width. These rules apply to schematic graphics and library artwork. The ending's own stroke controls its outline and also changes where the parent stroke stops.

For a closed arrow, shorten the parent stroke by the full effective ending length. For a circle or square, use half that length along the line. Subtract half the ending's own positive stroke width from this distance, clamping the result to zero. An omitted or zero ending stroke has no such reduction. An open arrow leaves the parent stroke unshortened. The ending stays anchored at the original endpoint in every case. For example, a 1 mm ending with a 0.2 mm outline shortens the parent stroke by 0.9 mm for a closed arrow or 0.4 mm for a circle or square.

Measure the distance along a segment, circular arc or open Bézier. If the two ends consume the whole body, draw only the endings. For an open polyline or the drawn approximation to an elliptical arc, each end moves only along its adjacent segment, at most to the next point.
