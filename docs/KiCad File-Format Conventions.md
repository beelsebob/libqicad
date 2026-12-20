# KiCad File-Format Conventions

## Purpose and precedence

This is the shared reference for rules that recur across KiCad file formats.
It does not replace a format's own specification. When this document and a
format document differ, the format document wins: it selects its lexical
profile, coordinate frame, required members, version range, and conversion
rules.

In particular, do not assume that a rule applies merely because two formats
look alike. A board, schematic, symbol library, worksheet, footprint, project
settings document, and database descriptor have deliberately different
histories and compatibility obligations.

## Conformance vocabulary

These terms have the same meaning throughout this documentation:

| Term | Meaning |
| --- | --- |
| Reader | Parses stored data into an in-memory representation. |
| Strict reader | Rejects malformed structure and known members with invalid values required by the selected format profile. It does not reject unknown extension data solely for being unknown. |
| Lenient reader | Retains malformed or unsupported material when possible, reports it, and does not execute or reinterpret it. |
| Lossless editor | Retains unknown material at its original parent and writes it back unless the user explicitly requests a lossy normalization. |
| Canonical writer | Emits the current, documented spelling and ordering conventions for a declared target version. It need not preserve whitespace, comments, or object-member order unless the format says those are semantic. |
| Normalizing writer | Rewrites accepted legacy representations into the target format. It may do so only when the relevant format specifies a conversion. |
| Downgrade | Writing a target version older than the effective version of the parsed document or any of its versioned embedded content. It requires explicit caller authorization. |

“Preserve” means retain the original parsed representation, including its
placement in the containing object or S-expression list. It does not mean
guess a typed interpretation, move the data to a different parent, or rewrite
it under a newer version number.

## Version-control-friendly writing

KiCad-native documents are intended to work well in line-oriented version
control. A writer must therefore make the smallest practical textual change,
not merely produce an equivalent document. This policy applies to ordinary
saves and lossless edits. A requested canonical rewrite, format upgrade,
explicit reformat, or downgrade may necessarily change more.

For an existing document, a version-control-friendly writer should:

- retain its newline convention, indentation style, and final-newline state;
- retain comments, blank lines, and ordinary whitespace near unchanged
  material whenever the format parser retains them;
- retain the original order of JSON object members, S-expression child lists,
  fields, mappings, and all semantic arrays;
- retain the original lexical spelling of an unchanged scalar where possible,
  including quoting, numeric precision, escapes, and a legacy spelling that
  remains valid at the selected target version;
- emit edits at the narrowest enclosing object or list, leaving unrelated
  serialized regions byte-for-byte unchanged where practical;
- leave unknown data in its original position relative to known siblings; and
- insert a new member adjacent to the related existing members using the
  document's local layout. If no local placement exists, use the owning
  format's canonical order.

A writer should never sort a user-maintained list, mapping, or object merely
to obtain deterministic output. Determinism for newly created documents is
still valuable: use the canonical order stated by the owning format, stable
indentation, and a stable line-ending policy.

When a full parse-and-reserialize implementation cannot retain lexical tokens,
it should at least preserve semantic ordering, comments where supported,
unknown-data placement, the existing format version where safe, and the
document's newline convention. It should offer an explicit formatting or
normalization operation rather than silently performing one during an ordinary
save.

### Full-reformat profile

When the user explicitly requests a full reformat, the default output remains
version-control-friendly by being structurally readable. Do not collapse a
whole document, object, list, or collection of independent records into one
long line merely because the syntax permits it.

For JSON, use a stable indentation width and place each object member on its
own line. Put each array element on its own line when it is an object, array,
or independently meaningful record. A short array of scalar values may remain
on one line only when it is plainly one logical value and remains comfortably
readable. Nested objects and arrays are indented one level further. Preserve
the semantic order required by the owning format; formatting must never sort
keys or list entries.

For S-expressions, place each semantically distinct child list on its own
indented line. A simple, compact leaf form may remain on one line, such as a
coordinate pair or a short scalar attribute. Lists that contain several
children, repeated records, geometry points, fields, properties, or embedded
data must use one logical child or chunk per line. Keep matching parentheses
visually aligned with their containing form. Base64 or other encoded payloads
may be wrapped into stable-size chunks, but writers must not concatenate them
into an unreadable single-line blob.

This profile is a presentation convention. Individual format documents may
specify a stricter canonical layout for a particular record or payload.

## Text encoding and line endings

All current KiCad-native documents use UTF-8. Writers emit UTF-8 without a
byte-order mark unless a format expressly says otherwise. A reader should
report malformed UTF-8 in a text position rather than silently replacing bytes
with a different Unicode character.

Line endings and indentation are normally presentation only. Writers may use
LF or the host platform's normal line ending unless a format specifies a
version-gated line-ending policy. Paths, strings, embedded base64 chunks, and
opaque extension data must not be normalized merely because a host platform
uses different line endings.

## Coordinates and ordinary rotation

The S-expression drawing formats use one of two coordinate frames.  Board,
footprint, schematic-sheet, and worksheet coordinates have X rightward and Y
downward.  An ordinary positive rotation in that frame is counter-clockwise as
seen on screen.  For a point relative to its rotation centre, it is:

`x' = x cos(a) + y sin(a)`

`y' = -x sin(a) + y cos(a)`

Thus a positive 90° turn maps `(x, y)` to `(y, -x)`: screen-right becomes
screen-up.  This is the convention for ordinary placement and text angles,
including `at` and `rotate` fields, unless the owning format explicitly
identifies a field as an exception.

Symbol-library source coordinates instead have Y upward.  Their ordinary
positive rotations use the usual mathematical formula and are likewise
counter-clockwise in that Y-up plane.  When a library symbol is rendered in a
schematic, this still produces the corresponding counter-clockwise visual
turn.

An angle that parameterizes a particular shape is not automatically an
ordinary rotation.  In particular, PCB/footprint ellipse
`rotation_angle`, `start_angle`, and `end_angle` have the separately documented
clockwise parametric convention.  Shape traversal rules, such as an explicit
rounded-rectangle outline order or dash starting point, are also independent
of the ordinary-rotation rule.

## JSON profile

Several settings and descriptor formats are JSON documents. Their common rules
are:

- A document is UTF-8 JSON, with objects, arrays, strings, numbers, Boolean
  values, and null having their standard JSON meanings.
- Object-member order is non-semantic unless the individual format explicitly
  declares it meaningful. Array order is semantic whenever it represents
  ordered jobs, fields, mappings, or user-visible lists.
- Unknown object members are extension data. A lossless editor preserves them
  at their original object nesting.
- Canonical writers emit strict JSON and ordinary JSON escapes. JSON comments,
  even where a KiCad reader accepts them, are non-semantic and need not be
  emitted or preserved.
- `null` is not interchangeable with an absent member. A format must state any
  exception explicitly.

Schema versions in JSON live in `meta.version` when the relevant format says
so. The integer is a schema selector, not a KiCad release number. Missing,
old, and future versions follow the individual format's rules; there is no
global implicit version.

The JSON profile applies to `.kicad_pro`, `.kicad_prl`, `.kicad_jobset`,
`.kicad_dbl`, and design-block metadata only to the degree stated by their
respective documents.

## S-expression profile

Boards, schematics, symbol libraries, footprint files, worksheets, and custom
design rules use parenthesized S-expressions. The shared structural model is a
tree of lists, atoms, and quoted strings:

- Parentheses delimit lists.
- Whitespace separates tokens.
- The first atom in a typed list is its keyword; its following atoms and child
  lists are its positional and named content.
- Keywords and enumeration atoms are case-sensitive.
- A quoted string uses double quotes. It cannot contain a raw physical line
  break. Writers quote user-controlled strings unless a format requires an
  atom.
- Common string escapes are escaped quote, escaped backslash, the conventional
  single-character control escapes, one to three octal digits, and one or two
  hexadecimal digits after `x`. There are no Unicode escapes; non-ASCII text
  is UTF-8.
- Comments, vertical-bar tokenization, permissible bare-atom characters,
  numeric notation, and the treatment of unknown escape sequences differ by
  format and sometimes by version. Consult the selected format's lexical
  section rather than importing a rule from another S-expression format.

Writers use enough decimal precision to recover the stored finite numeric
value. No shared fixed decimal-place count exists. An integer spelling is
normally acceptable where a decimal quantity is expected, but a format may
restrict a positional value to an integer.

## Versioned formats and conversion

Date-like S-expression version numbers are format dates, not application
release numbers. A `generator` or `generator_version` record identifies a
producer only; it does not select parsing semantics.

A reader selects syntax and interpretation from the document's declared
format version, including the effective version rules for embedded footprints.
It must not select a legacy interpretation merely because a legacy-looking
form appears in a newer document.

An ordinary save targets the document's supported current format unless the
format says it retains historical versions. A target version must be able to
represent every typed object and every known property being written. If a
conversion is not explicitly specified, preserve the original form or refuse
the conversion; do not invent geometry, identifiers, units, or semantics.

A lossless downgrade is semantic, not byte-for-byte: insignificant whitespace,
comments, and conventional ordering may change. It is permitted only when all
target-relevant data can be expressed with the same meaning. Any unsupported
known feature or unknown extension that cannot be represented prevents a
normalizing downgrade. The caller must opt in to the downgrade.

### KiCad 10 compatibility target

Use the format and vocabulary supported by **10.0.0** for a target named
KiCad 10. The revisions below are unchanged in the release tags checked
through 10.0.7. Some point releases recognize additional rule expressions
without changing the file revision. KiCad 10 has CLI upgrade commands for
boards, footprints, schematics and symbol libraries. Its CLI has no
corresponding downgrade command.

| Document | KiCad 10 output | KiCad 10 input and save behavior |
| --- | --- | --- |
| Board and standalone footprint | `20260206` | A later revision is rejected. An unknown construct in a supported revision can also cause a parse error. |
| Schematic | `20260306` | A later revision is rejected. An unknown construct in a supported revision can also cause a parse error. |
| Standalone symbol library | `20251024` | A later revision is rejected. An unknown construct in a supported revision can also cause a parse error. The schematic revision governs a schematic's cache. |
| Worksheet | `20231118` | KiCad 10.0.5 opens a worksheet with a later header if the content parses. An unknown top-level form is an error, reported as a future-format error if the header is later. A plot can fall back to its ordinary worksheet after a load error. |
| Design rules | `1` for KiCad 10 output | KiCad 10 accepts `2` too. The header does not select rule grammar or establish a useful maximum revision. The syntax and meaning of the rules determine compatibility. |
| Symbol and footprint library tables | `7` | No maximum-version check on the integer. An unknown row member or top-level form fails the grammar. Canonical saving emits `7`. |
| Jobset | `1` | The higher schema integer alone does not block reading. Unknown job or output types cannot run. An unfamiliar setting can be lost when a recognized job is saved. |
| Database library | `1` | The JSON schema reader can load recognized settings from a file with a higher version, subject to the database library's required settings. There is no promise that a newer configuration is usable. |
| Project root | `3` | See project settings below. |
| Project `net_settings` | `5` | Independent schema. |
| Project `board.design_settings` | `2` | Independent schema. |
| Project `schematic` | `1` | Schematic preferences in the project. |
| Project `schematic.ngspice` | `0` | Simulator preferences in the project. |
| Project `erc` | `0` | Independent schema. |
| Project `tuning_profiles` | `0` | Independent schema. |
| Project `component_class_settings` | `0` | Independent schema. |
| Local state | `5` | See project settings below. |

The rejection results above for board, footprint, schematic and symbol
library were checked with a known document and again with either a later
header or an invented top-level member. They do not imply that every record
is equally strict. Some records have specifically documented ignored
members or deprecated spellings. Assume an unknown member is unsafe for a
semantic conversion unless the target grammar and its effect are known.

### Schematic and symbol-library conversion to KiCad 10

The schematic milestones before and at the target include variant records
(`20250922`), multiple top-level sheets (`20251012`), explicit field
`do_not_autoplace` and `show_name` booleans (`20251028`), board-related
variants and position-file inclusion (`20260101`), and the corrected
variant `in_bom` bit (`20260306`). The corresponding field-format
milestone for standalone symbol libraries is `20251024`. Retain these
features in a KiCad 10 conversion when the source has them. A particular
command-line loader may select only one top-level file even when the
editor supports the complete hierarchy.

| Schematic revision | Standalone symbol revision | Construct and KiCad 10 conversion |
| --- | --- | --- |
| `20260326` | — | Schematic editing locks have no readable equivalent in the KiCad 10 baseline, including group and field locks. See [schematic editing locks](#schematic-editing-locks). |
| `20260508` | `20260508` | A circular ellipse or elliptical arc is representable as a circle or circular arc if its centre, endpoints, sweep, stroke and fill are representable exactly. General ellipses have no native equivalent. Polygonal approximations change appearance and curve geometry. |
| `20260512` | — | Net chains cannot be stored. Dropping them can leave ordinary wire and pin connectivity intact while losing chain membership, naming, class intent and routing checks. |
| `20260622` | `20260622` | KiCad 10 has stacked numbers but lacks the escapes for literal stacked items. See the inverse conditions below. |
| `20260623` | — | Image scale uses the older PPI interpretation. See below. |
| `20260629` | `20260629` | Pin maps and associated-footprint map selection have no general representation. A map can be omitted without changing pin-to-pad connectivity only when the effective KiCad 10 mapping is identical in every affected assignment. Dropping a nonidentity map can change connectivity on PCB transfer. |
| `20260722` | — | A variant's dedicated alternate-symbol selection has no equivalent in a retained KiCad 10 variant list. Flattening a selected variant makes a different, single-variant deliverable and loses the ability to switch variants. Merely removing the override can change fields, artwork, pin mapping and BOM output. |
| `20260803` | — | Preserve stroke and fill separately using the older point-list convention. See [polyline closure](#schematic-polyline-closure). |
| `20260818` | `20260710` | Later graphic line endings have no corresponding style member. Drawing the ink explicitly is an appearance conversion that can lose editability. Omitting an ending loses its ink. |
| `20260826` | `20260826` | Bold stroke-font width changed meaning. See below. |
| `20260830` | `20260830` | Custom metadata on fields, pins and text has no equivalent. Ordinary visible properties have different semantics. Removal can change property lookups and text or rule results, even if the drawing stays unchanged. |
| `20261015` | `20261015` | Custom metadata on shapes has the same restriction. |
| `20261025` | — | Image rotation and opacity require a representation preserving rendered appearance and editability. See [reference image transforms](Reference%20Image%20Transforms.md). |
| `20261106` | `20261106` | Placed pin and sheet-pin metadata have no equivalent in the KiCad 10 target. Library pin metadata uses the existing metadata form. |
| `20261113` | — | Variant-specific rule-area flags require preserving the effective member flags for every affected sheet instance and variant. Dropping an effective override is a loss. |
| `20261123` | `20261123` | Nondefault pin-stack notation and icons can change the drawing. The pin numbers and electrical map remain independent. |
| `20261130` | `20261130` | Elliptical arc endings have no native equivalent in the target. See the earlier line-ending and ellipse entries. |

An explicit font, size and other effects that KiCad 10 supports can be
retained. If a source depended on a new default, spell out the equivalent
supported value. There is no single date or guaranteed data mapping here
for every font-default change.

#### Schematic editing locks

KiCad 10.0.0 does not read an editing-lock member on schematic
items or fields, including groups. The KiCad 10 writer can emit
`(locked yes)` for a group, but that spelling fails to load in
10.0.5. The test also rejected `(locked no)` and bare `locked`
on the group. This limit concerns schematic editing locks. The
historical symbol-library `ki_locked` property concerns unit
interchangeability.

Omitting `(locked no)` preserves the unlocked state. An effective
`(locked yes)` is a known loss of editing behavior and blocks
lossless output. The fact that the target has no lock for that
object does not make its source lock ineffective. Treat an
otherwise inert lock as exact only when the source format establishes
that it has no effect.

Keep the diagnostic for a known loss distinct from a diagnostic for
unverified compatibility. A converter can share the same permission
gate for both if its permissive mode explicitly accepts the relevant
risk and the diagnostic says which case applies. Any status reported
as warning-only in lossless mode is unsuitable for a material loss.

#### Schematic polyline closure

Convert the effective point sequence after interpreting the source file.
For a filled polyline ending in two copies of the same point, the
`20260803` normalization replaces the final duplicate with the first
point when there are at least three points. Carry that effective closing
edge into the older point list explicitly. An open stroke keeps its open
point list, even if the fill encloses an area. Do not add a stroked
closing edge solely because a fill is present.

The older `polyline` can represent an open or explicitly closed stroke
with `none`, `outline`, `background`, or `color` fill, using the original
supported stroke width and style. For example, points `A B C` can fill
the triangle while retaining only the stroked edges `A–B` and `B–C`.
Use `A B C A` only when the closing stroke is required. This applies
to dashed strokes as well as solid strokes. Repeating the endpoint
of an unfilled open shape does not create a closing edge.

Hatched sheet polylines have an additional limitation. KiCad 10.0.5
read `hatch`, `reverse_hatch`, and `cross_hatch` in an SVG plot test
but rendered no hatch inside the polyline, even with the first
point repeated at the end. A later sheet polyline with visible hatching
has no exact conversion based on rewriting the point list. Refuse it
as a lossless conversion. A static approximation of the fill requires a
separate loss-aware policy. This test covers polylines placed directly
on a schematic sheet. Treat other hatch contexts as unverified unless
their output has been checked. There is no additional known refusal
boundary for ordinary supported stroke styles and solid fills.

### Board and footprint conversion to KiCad 10

| Revision | Construct | Effect of dropping it or rule for converting it |
| --- | --- | --- |
| `20260410` | Typed extruded 3D bodies | No native parametric equivalent. A separately supplied equivalent model is a different representation and must actually reproduce the body. Dropping it changes 3D output. |
| `20260508` | Ellipses and elliptical arcs | The circular special case can use the matching circular primitive if all of its effects fit. General curves need an explicitly accepted approximation. On copper, a pad primitive, or an outline the change can affect fabrication or checking. |
| `20260511` | Stackup dielectric model and specification frequency | KiCad 10 has ordinary stackup dielectric constants and losses. A genuinely frequency-dependent model cannot be replaced by one constant without changing electrical calculations. A redundant setting may be omitted only if the old model gives the same result. |
| `20260512` | Net chains | Ordinary item nets can be kept. Chain identity, classes and chain-dependent checks or tuning cannot. |
| `20260513` | Copper thieving | No refillable thieving equivalent. Cached copper or separate shapes alone cannot reproduce later refill, interaction or rule behavior. Dropping the feature can change copper. |
| `20260521` | Pad simulation electrical type | No equivalent. Removal loses source/sink semantics used in electrical modeling. |
| `20260603` | Table-cell knockout | No cell setting with the same meaning. Removal changes printed geometry and can change copper or mask output on fabrication layers. |
| `20260616` | Affine footprint placement | Unit scale can use legacy `at` with the same anchor, orientation and side. Apply the inverse of the documented frame conversion for each child type. Text/fields use board-frame angles, and legacy zone outlines and points use board coordinates. Preserve already-board-frame fill geometry. A non-unit scale has no editable `at` equivalent. Baking it into every child requires independently checked geometry, text, drills, rules and model transforms, and is outside the general lossless mapping. |
| `20260623` | Reference-image PPI | Use the older image scale as described below. |
| `20260624` | Geometric constraints | Existing geometry can remain fixed when dropping the constraints. The editable relationships are lost. |
| `20260728` | Subgrids | Removing them loses guided snapping, routing and placement settings. Existing item coordinates can stay fixed. |
| `20260816` | Via stitching and guarding | Keeping generated copper as ordinary items can preserve geometry and connectivity. The generator and its regeneration policy are lost. |
| `20260818` | Graphic line endings | No line-end style member in the target. Dropping an ending changes printed geometry and can change fabrication output on copper or mask. |
| `20260826` | Bold stroke-font thickness | Convert the effective stroke width as described below. |
| `20260828` | Footprint exclusion from simulation | No matching PCB attribute. Removal changes simulation inclusion where that attribute was used. |
| `20260830` | Microvia stack generator | Existing vias and connecting copper can remain ordinary items. Generator ownership and editability are lost. |
| `20260831` | Custom user properties | Removal loses metadata and can change dependent rule or text results. Previously supported ordinary fields remain available and have their own semantics. |
| `20260901` | Drill charts and maps | No live generated object. A static drawing can preserve a particular appearance if reproduced, while losing regeneration and source links. Removing these drawings does not remove the actual drills. |
| `20260930` | Extruded 3D body UUID | The target lacks the body itself. Removing only its UUID is insufficient. |
| `20261017` | Explicit footprint height | No equivalent footprint member. Removal loses that value and can change checks, reports or mechanical output that use it. |
| `20261018` | Linked placement-rule areas | Retain an otherwise supported area and existing placement where possible. Dropping an effective link loses coordinated movement or routing and ownership behavior. |
| `20261025` | Reference image rotation and opacity | Use the image conversion rules. Preserving a placed image’s effective geometry also requires respecting its saved coordinate frame. |
| `20261028` | Standalone footprint library header | Remove the wrapper for the KiCad 10 target, convert the footprint content separately, and write one supported bare footprint per file. |
| `20261030` | Live stackup tables | Static cells can retain the saved drawing under a loss-aware policy. Dropping the generating schema loses automatic refresh. |
| `20261031` | Non-component pads | No matching pad type. Replacing the type can change connectivity or checking. |
| `20261217` | Drill tolerances | Board tolerances and their chart column have no native equivalent. Loss includes drill-tolerance intent and affected exports. |

For rigid footprint conversions, verify coordinates after quantization to
the target coordinate grid. In particular, rotating a point to an old
board-frame position and converting it back need not recover every
internal coordinate exactly. A compatibility tolerance is a separate
export policy, not an intrinsic guarantee of the format.

### Inverse conversions

- **Image scale.** To target KiCad 10 from a source using the corrected
  interpretation, write the current scale multiplied by legacy PPI and
  divided by corrected PPI. Compute both PPI values from the same decoded
  image and horizontal resolution as specified in the
  [schematic image migration](Schematic%20File%20Format.md#required-upgrade-mappings).
  Treat omitted scale as 1. Write enough decimal precision to round-trip a
  finite scale. If the PPI cannot be established, or matching the scale
  after rereading is required and cannot be achieved, refuse the conversion.
- **Bold text.** Write the current rendered bold stroke width as the
  historical thickness, keeping the bold flag. For an explicit current
  base thickness, the effective width is 1.6 times the base width rounded
  to the nearest internal unit, with exact halves away from zero. Use
  the owning format's grid (100 nm for schematic and library text, 1 nm
  on boards). Use the effective width after any applicable width limits.
  This preserves the width when printed by the target. It cannot recover
  an original old width lost by upgrade rounding or clamping. Verify
  implicit/automatic widths separately. Outline font weight is separate.
- **Stacked pins.** There is no unconditional inverse. Compare the literal
  pin numbers and their meaning after decoding the candidate with
  KiCad 10's unescaped grammar. Removing an escape is safe only if the
  older parser yields the same numbers in the same order, with the same
  stored pin identities wherever those identities are used. In particular,
  a literal delimiter that would turn into a list or range is unsafe.
  Without an established equivalent, refuse. One pin record per expanded
  number is not a general substitute for the stacked pin relationship.
- **Variant BOM bit.** Both KiCad 10 and current schematics use the corrected
  spelling and meaning. Preserve the bit at `20260306`. For a target that
  both supports the variant form and predates `20260306`, write the inverse
  of a present bit. An omitted bit keeps its inheritance/default behavior.
  This concerns variant records, not the placed symbol's ordinary `in_bom`.

### Custom rules in KiCad 10

Write `(version 1)` for a KiCad 10 target, as in KiCad 10's
[custom rules file format](https://docs.kicad.org/10.0/en/pcbnew/pcbnew.html#custom-design-rules).
The parser accepts a `2` header with compatible rules. Changing the
header alone cannot make a newer rule compatible.

The 10.0.0 baseline does not recognize `hole_aspect_ratio`,
`microvia_stack_depth`, `net_chain_length`, `stub_length` or `return_path`.
It has neither the return-path layer/net subclauses nor the later
net-chain and stack predicates. In the documented condition and
assertion functions, `customProperty`, `hasCustomProperty`, `inNetChain`,
`hasNetChain`, `inNetChainClass` and `isStackedVia` require later versions.
`intersectsKeepout` is available from 10.0.7 among the releases checked.
In 10.0.0, `insideArea` and `intersectsArea` are two names for the
same overlap test. If the tested item (the receiver) is a copper
zone, the test uses its filled copper against the selected area's
outline. In 10.0.7, `insideArea` follows `intersectsKeepout` and
retains this fill-based test. `intersectsArea` instead tests the
receiver zone's outline. The fill-versus-outline distinction only applies to a zone receiver.
The same non-zone test applies in both releases when the selector
resolves to the same area, the tested layers agree, and the
receiver and area have equivalent effective geometry. This is
not limited to pads and tracks. For example, an ordinary item
uses its effective body on the tested layer, a footprint uses
its applicable courtyard geometry, and a pad or via evaluated
as a hole uses its effective drill geometry.

A non-zone type guard or a dedicated consumer can establish that
the fill-versus-outline distinction is irrelevant. Check the
other inputs before making an exact claim. A footprint-owned
rule area is one example where geometry must be checked. Current
KiCad tests the area's board-space outline, so a change of
footprint coordinate frame or a lossy placement conversion can
change the result even for a non-zone receiver. The same applies
when a conversion changes a tested text outline, stroke, or
courtyard. A receiver proven non-zone does not by itself establish
the whole predicate's agreement.

Later KiCad also handles a filled
receiver zone in contexts where 10.0.0 can miss a collision,
including evaluation without the prepared zone geometry used
during DRC. Consequently an unchanged `insideArea` spelling can
still change results. Treat a potentially relevant zone receiver
as unverified unless the source and target are known to agree for
that rule's scope and evaluation context. If a result difference
is established, the rule is incompatible with lossless conversion.
A check that only promises syntax acceptance may accept the name.

A sufficient receiver restriction can come from a documented
evaluation context or from the rule's effective Boolean condition.
For example, `A.Type == 'Pad' && A.insideArea('K')` limits the
successful use of that area test to pads when the guard and the
call both refer to `A`, and `K` selects a named rule area.
`A.Type == 'Pad' && B.insideArea('K')` places no such restriction
on `B`. Apply the check to every branch that can affect the result
and every evaluation of the rule, including reversed bindings for
a pair check. Do not infer a restriction merely because a type
name occurs in the expression.

A constraint may supply the restriction when its documented
consumer is known. For example, the routed segment-length DRC
test uses a track or routed arc as `A`, so `A.insideArea('K')`
has no zone receiver in that test. This does not establish the
same restriction in other consumers of the rule, such as rule
inspection on selected items. Clearance alone allows a zone
receiver. Apply the receiver check to `intersectsArea` as well,
since its zone behavior changed. If all relevant receivers and
the selected geometry are known compatible, the rule need not
be marked unverified on account of the area test.

Use the rule expression's parsed structure when checking a guard.
A converter can reuse the parser with a read-only tree or a visitor,
or expose a query that returns the receiver restrictions. The file
format imposes no public API for this. Matching fragments of the
expression text is insufficient because of precedence, negation,
strings and alternative branches. A guard on `A` cannot prove a
restriction on `B`. A separate guard in another rule does not scope
this one.

An ordinary named rule area is a sufficient selector for the example
above. If `K` instead matches a copper zone, matches several names,
or resolves through a variable, check the actual matches before
claiming equivalence. Without the board or required expansion context,
an unresolved selector remains unverified. A standalone `.kicad_dru`
file supplies neither area geometry nor ownership. A literal selector
such as `'K'` does not establish that it names an ordinary rule area
or that its matches are all board-level. A same-receiver guard or a
dedicated-consumer proof can complete the receiver check on its own.
A standalone converter can report that part as verified and state the
remaining board-dependent condition. A whole-design exact result
requires evidence for the condition.

When checking a particular board, compare the effective selector and
its matches in both versions, including zones and rule areas owned by
footprints. Use the same rule variables and evaluation context.
Verify the matched areas' effective board-space outlines, layers,
and the effective bodies tested by the rule. A documented
geometry-preserving conversion can establish those inputs without
running a separate collision test for every item. Writing the
same item data only establishes their preservation where the old
and new readers interpret those data equivalently. For example,
compare a footprint-owned area's effective outline after conversion
to the target coordinate frame.

If both releases are proven to find no matching area in the particular
board and rule environment, the predicate is false in both.
An unrestricted or reusable rule file cannot assume that proof carries
to other boards.

#### Type strings and zone receivers

The KiCad 10.0.0 PCB `Type` strings are `Footprint`, `Pad`,
`Graphic`, `Reference Image`, `Generator`, `Text`, `Text Box`,
`Table`, `Table Cell`, `Track`, `Via`, `Dimension`, `Leader`,
`Target`, `Point`, `Zone`, `Group` and `Barcode`. Internal PCB
types also have `Marker`, `ItemList` and `NetInfo` labels. They
do not imply ordinary DRC inputs. A routed arc returns `Track`
and a footprint field returns `Text`. There is no separate `Type`
string for a PCB rule area. It is a `Zone`. Current additions are
listed in [Design Rules File Format](Design%20Rules%20File%20Format.md#conditions-and-assertions).

A positive comparison to a single known non-zone type can constrain
the receiver when both versions assign that type only to non-zone
items in the relevant consumer. `Pad`, `Via` and `Footprint` are
examples. For current-format inputs, a teardrop zone can satisfy
`Type == 'Track'`, so use a consumer that supplies actual tracks
or prove the teardrop case separately. `Type != 'Zone'` has the
same limitation. A quoted wildcard such as `'*'` does not prove a
non-zone type.

#### Receiver domains of the dedicated checks

This table describes the normal DRC or output consumer for the named
constraint. The subjects are the items bound while selecting the
rule, which can differ from the items named in a finding. For a pair,
the expression can see the reverse binding as well. A unary check
only supplies `A`. Rule inspection, rule-match previews, router
queries and other callers can supply different objects. The table
does not establish a complete receiver domain for those callers or
for every point release.

If the compatibility claim explicitly covers dedicated DRC only, use
the DRC rows to establish the receiver domain for that claim. Router
queries, rule inspection and match previews are outside that proof.
Zone refill and other non-DRC output consumers likewise require their
own checks if the claim includes them. A receiver guard can establish
the same restriction across consumers when it holds for every relevant
binding in both releases. In either case, verify the predicate's other
inputs and behavior before calling the rule exact.

| Constraint | Subjects in its dedicated consumer | Can a subject be a zone? |
| --- | --- | --- |
| `track_width`, `track_segment_length` | One routed track or arc in the corresponding DRC test | No |
| `track_angle` | Two connected routed segments in the angle test | No |
| `diff_pair_gap`, `diff_pair_uncoupled` | Routed tracks, arcs and vias in per-item rule collection. Gap checking can re-evaluate the two coupled route pieces as a pair. | No in that pass |
| `length`, `skew`, `via_count` | The matched-length provider selects rules on individual tracks, arcs, vias and pads, then aggregates them | No in that pass |
| `annular_width`, `hole_size` | One via or drilled pad, as applicable | No |
| `hole_to_hole` | Two hole-bearing pads or vias | No in the dedicated drill-pair test |
| `via_diameter`, `via_dangling` | One via | No |
| `courtyard_clearance` | Two footprints in the courtyard overlap check | No |
| `text_height`, `text_thickness` | One eligible text item, including footprint fields, text boxes, table cells and dimensions | No |
| `solder_paste_abs_margin`, `solder_paste_rel_margin` | One pad in paste-opening calculation | No |
| `solder_mask_expansion` | Pad, eligible routed item or copper graphic whose opening margin is being resolved | No in opening-margin calculation |
| `bridged_mask` | Each mask-opening or copper participant is tested separately in the native item-pair bridge evaluation. Separate aperture-to-zone geometry does not establish a zone-free domain for other callers. | No for that item-pair override lookup |
| `solder_mask_sliver` | The normal web pass uses the board's minimum web setting. There is no DRC rule-subject binding in that pass. | Not evaluated by that pass |
| `clearance`, `hole_clearance` | Electrical copper pairs, or a drilled item and nearby copper, including applicable zone fills | Yes |
| `edge_clearance` | Board-edge geometry and an item that can include copper zone fill | Yes |
| `physical_clearance`, `physical_hole_clearance` | Physical bodies, or a drilled item and a tested body. Zone fill can be a tested body. | Yes |
| `connection_width` | The first one or two contributing copper items selected around a candidate span | Yes |
| `zone_connection`, `thermal_relief_gap`, `thermal_spoke_width`, `min_resolved_spokes` | The tested pad or applicable via and the zone involved in the connection. The minimum-spoke check tests a pad and a zone. | Yes |
| `silk_clearance` | Depends on silk collision path. It can involve silk with edge, mask, copper or other silk geometry. Some paths supply only one item. | Do not exclude zones using this constraint alone |
| `assertion`, `disallow` | The eligible item selected for the assertion or prohibition. A condition can test a zone. The prohibited kind is not a general prefilter for all condition evaluation. | Yes in general |
| `creepage` | KiCad 10.0.0 uses track-like subjects representing the two nets. Current conditional checks can also use the actual conducting endpoints. | No baseline zone binding in that pass. Check current endpoint types and changed selection semantics before inferring equivalence. |
| `hole_aspect_ratio`, `microvia_stack_depth`, `net_chain_length`, `stub_length`, `return_path` | The KiCad 10.0.0 target lacks these constraints. | No compatibility inference from their current subject types |

The old `mechanical_clearance`, `mechanical_hole_clearance` and
`hole` spellings use the same domains as `physical_clearance`,
`physical_hole_clearance` and `hole_size` respectively.

The 10.0.0 function names supported in rule expressions are:

- `enclosedByArea`, `existsOnLayer`, `fromTo`, `getField`,
  `hasComponentClass`, `hasExactNetclass`, `hasNetclass`, `inDiffPair`.
- `insideArea`, `insideCourtyard`, `insideFrontCourtyard`,
  `insideBackCourtyard`, `intersectsArea`, `intersectsCourtyard`,
  `intersectsFrontCourtyard`, `intersectsBackCourtyard`.
- `isBlindBuriedVia`, `isBlindVia`, `isBuriedVia`, `isCoupledDiffPair`,
  `isMicroVia`, `isPlated`, `memberOf`, `memberOfFootprint`,
  `memberOfGroup`, `memberOfSheet`, `memberOfSheetOrChildren`.

Call them with the supported receiver and arguments for the selected
test. Availability by name is independent of applicable geometry and
of behavior changes between releases.

`A.Type == 'Pad'` and the corresponding test on `B` are supported in
10.0.0. A pad has `Type` with value `Pad`. This is distinct from
`Pad_Type`, which identifies its mounting or hole category. Common
baseline properties include `Type` and `Layer` on board items,
`Net`, `NetName` and `NetClass` on net-bearing items, and
`Pad_Number`, `Pad_Type`, `Pad_Shape`, `Hole_Size_X` and
`Hole_Size_Y` on pads. Zones, including rule areas, support `Name`
for their stored zone name. The baseline supports comparisons such
as `A.Name == '*FP'` when `A` is a zone. Keep a pad type test without special
permission when the rest of the rule is compatible. Explicit
`A.Parent.NAME` and `B.Parent.NAME` navigation was added after
the KiCad 10 baseline and is unsupported in 10.0.0 through
10.0.7, including `A.Parent.Type`. Treat such expressions as
unsupported unless a separately verified rewrite preserves the
same result. Implicit parent lookup of an unqualified property
and functions such as `memberOfFootprint` are separate cases.
Check implicit parent lookup per property and point release.
For example, `Scale_X`, `Scale_Y` and `Exclude_From_Simulation` on a
footprint require later data and rule support. Do not blacklist a name
globally when the target has another property with that name, such as
`Height` on a text item. Conversely, a property name that can be parsed
may still be undefined for the tested type. In particular, the presence of
an enum-valued property does not establish that numeric comparisons to it
work. The old `Origin_X` and `Origin_Y` property aliases are available
from 10.0.6 among the tags checked. A hex/string literal containing a
newer-looking word does not use that newer property or function.

Actual rule incompatibilities are errors, not permission to silently keep
the rest of the custom rules in force. The rule editor can report several
errors from a file. A load or compilation that fails can leave board
checking without any user rules. Some inapplicable properties instead
produce undefined values or conditions that never match. Keep the whole
rule, including its condition, severity and constraint, only when it has
the same meaning in the target release. A full release-by-release matrix
of every display-property alias and item-specific enum value has not been
established. Refuse any rule whose target behavior remains unverified.

### Upgrading schematic instances

The modern placed-symbol syntax dates to `20200310` and already had a
`unit` member. A missing placed unit means 1, subject to the unit on the
matching hierarchical instance when there is one. An explicit 0 retains
its own meaning. `body_style` superseded `convert` at `20250827`. Read an
old `(convert N)` as the same selected style number and write
`(body_style N)`. An absent style is 1.

| Placed-symbol flag | First format milestone | Effective value when absent |
| --- | --- | --- |
| `in_bom` | `20200512` | `yes` |
| `on_board` | `20200602` | `yes` |
| `dnp` | `20220914` | `no` |
| `exclude_from_sim` | `20230409` | `no`, subject to the legacy simulation field |
| `in_pos_files` | `20260101` | `yes` |

The four sheet flags other than `in_pos_files` arrived at `20240602` and
have the same defaults. Old `Sim.Enable` text `0` excludes a placed
symbol from simulation; migrate that setting to `exclude_from_sim`
(the `20230808` field migration). Legacy sheet fields `Sheet name` and
`Sheet file`, matched case-insensitively, become `Sheetname` and
`Sheetfile`. The old `page` paper-size spelling became `paper` at
`20200506`. Other documented field migrations include `Description` in
place of `ki_description` (`20230620`), dropping historical property IDs
(`20220929`), and the field visibility booleans described in the
[schematic format](Schematic%20File%20Format.md). A legacy
`default_instance` supplies local reference, unit, value and footprint
fallbacks. Preserve the effective fields and local unit as well as the
actual per-project instances. There is no exhaustive inventory of every
historical alias. An unknown member is insufficient evidence of an alias.

For an old root `symbol_instances` entry, the path as stored ends in the
symbol UUID and omits the root UUID. Match the complete placement in
its old project. The destination's `instances` path names the containing
sheet. Prepend the effective root UUID and remove the final symbol UUID.
For example, old `/CHILD/SYMBOL` becomes `/ROOT/CHILD` on `SYMBOL`. An
old `/SYMBOL` becomes `/ROOT`. Match the entire path, since one symbol
in a shared sheet can have a different reference for each use. A
current entry ending in the symbol UUID does not match the sheet path.
KiCad can still display a fallback reference from an existing instance
or the placed symbol's Reference field. This can make a single instance
appear correct while losing distinct annotations in reused sheets.
Write the reference and unit to the corresponding project and sheet path. A
nonempty historical Value or Footprint supplies that field; empty
historical overrides leave the local field alone. If different instances
require different values for a single shared field, preserve the
difference with a verified representation or refuse the conversion.

For historical root `sheet_instances`, prepend the root UUID where the
legacy syntax omitted it (before `20221002`). The full resulting path
identifies the sheet, including its final UUID, when locating the
destination. A per-sheet `instances` record stores that sheet placement's
**parent path**, so remove the final sheet UUID when moving the page to
the sheet symbol. Store the actual root's own page under the empty
parent path `/`. Keep the owning project's name on the project-specific
records.

The hierarchy loader applies legacy `symbol_instances` from a root
below `20221002`. Raising that root's header while leaving the old
annotation store in place loses those annotations from the loaded
design. KiCad 10.0.5 exported an annotation supplied by the old store
on an unmodified legacy test file and omitted it when only the header
was raised. Its CLI `sch upgrade --force` also failed to carry that
annotation forward on the fixture. A preserving upgrade must write
annotations into the files that own the placed symbols, including
subsheets. For a shared file, add or update only the entries for the
known project and matched instance paths, and retain the entries of
other projects. The same hierarchy-wide requirement applies to moving
pages into placed sheet symbols. If some destination file, instance or
project identity cannot be resolved, leave the legacy set intact in its
old format or refuse a current-format rewrite.

### Project and local-state migration

Project and local-state JSON may load a recognizable subset when their
schema is newer. KiCad's settings diagnostics can flag the newer
version. A later nested schema is independently significant. Saving
generally retains unfamiliar object members outside rewritten settings,
but arrays or tables reconstructed from recognized data can lose
unfamiliar children. A newer schema integer may also be replaced.
Successful load or save gives no guarantee of preservation or equivalent
interpretation.

KiCad 10 can use recognizable current settings from valid JSON
with a missing schema version or an explicit root/local-state version
of 0. It skips numbered migrations when it has no usable version
and has no 0 → 1 migration for either of these two documents.
Versioned child groups still have their own migration rules.
KiCad 10.0.5 was verified to expand a project text variable with
either project-root spelling. The associated schematic opened with
both local-state spellings as well. That plot does not establish that
every local UI setting was applied.

Accepting a file and applying the expected settings are separate
compatibility checks. A converter may copy such a file unchanged
and report that its effective settings are unverified. An exact
downgrade should require evidence that all material settings have
the same meaning. An unknown source schema cannot justify relabeling
the file or applying a migration. An explicit permissive mode can
allow warned pass-through. The schema-0 restriction here applies to
the project root and local state. Schema 0 remains a defined version
of groups such as `erc` and `tuning_profiles`.

These are the numbered JSON migration steps for the groups in scope.
An optional setting first appearing within an existing schema does not
necessarily have a version step. Use the documented default when the
field is absent, subject to the historical exceptions shown here.

| Object | From → to | Migration |
| --- | --- | --- |
| Project root | 1 → 2 | In `board.layer_presets` remap `layers` and `activeLayer` from KiCad 8 numeric board-layer IDs to the IDs of the same named KiCad 9 layers. |
| Project root | 2 → 3 | Replace the numeric `renderLayers` entries of each layer preset with the names of corresponding visibility controls. Unmapped render categories have no new visibility name. |
| Project root | 3 → 4 | An empty object at `schematic.bus_aliases` becomes absent or null so old per-sheet aliases can be imported. This is different from turning a nonempty alias table into an empty one. |
| `schematic` | 0 → 1 | Copy the stored numeric `drawing.text_offset_ratio` to `drawing.label_size_ratio` if present. |
| `net_settings` | 0 → 1 | Rewrite old overbar markup in each class's `nets` strings. |
| `net_settings` | 1 → 2 | No JSON rewrite is needed. Bus names cease to serve as class member nets. |
| `net_settings` | 2 → 3 | Turn the old class `nets` lists into `netclass_patterns` entries. Use the stored net string as the pattern and its containing class name as the assignment. |
| `net_settings` | 3 → 4 | Give non-Default classes priorities 0 upward in array order and Default priority `2147483647`. Change each `netclass_assignments` value from one string to a list containing that string, or an empty list if it was empty. |
| `net_settings` | 4 → 5 | Set each class's `tuning_profile` to the empty string. |
| `board.design_settings` | 0 → 1 | Change `defaults.dimension_precision` from a unit-dependent enum to the number of fractional digits. Add 3 for inches (units 0), 0 for mils (1), or 2 for millimetres (2). Apply this to the legacy pair of integer settings. |
| `board.design_settings` | 1 → 2 | Move the four global mask/paste settings from the project `rules` object to the board `setup`. See below. |
| `board.design_settings` | 2 → 3 | Resolve legacy DRC exclusions to structured exclusions. Read a bare marker string or a two-string marker/comment pair; preserve already-structured objects. |
| `board.design_settings` | 3 → 4 | Rename `rule_severities.text_thickness` to `line_width` and `rules.min_text_thickness` to `min_silk_line_width`. The new key wins if both exist. Remove the old keys. See [KiCad 11 line width](Design%20Rules%20File%20Format.md#kicad-11-line-width) for the wider execution scope. |
| `erc` | 0 → 1 | Resolve the old ERC marker string and optional comment against the schematic hierarchy. Write structured exclusions with item and sheet paths. Migration requires enough schematic context to identify the referenced items. |
| `tuning_profiles` | 0 → 1 | In each `tuning_profiles_impedance_geometric` entry set `frequency` to 1 GHz and `model_solder_mask` to false. |
| `tuning_profiles` | 1 → 2 | In each geometric profile set `net_chain_bridge_prop_delay` to 0. |
| `component_class_settings` | — | Schema 0. No earlier numbered migration is defined. |
| Local state | 1 → 2 | Add Pads and Zones to an existing `board.visible_items` array. An invalid non-array value is cleared. |
| Local state | 2 → 3 | Remap the old numeric visible-item offsets to their corrected categories. See below. |
| Local state | 3 → 4 | Add Filled Shapes to a nonempty `board.visible_items` array. Clear an empty or invalid value to use defaults. |
| Local state | 4 → 5 | Translate the supported historical numeric categories into named visibility controls. Categories with no named control are omitted. |
| Local state | 5 → 6 | Add the subgrid visibility control to a nonempty named list. Clear an empty or invalid value to use defaults. |
| Local state | 6 → 7 | Add the via-stitching visibility control to a nonempty named list. Clear an empty or invalid value to use defaults. |

For board-settings 1 → 2, `rules.solder_mask_clearance` becomes
`pad_to_mask_clearance`, `rules.solder_mask_min_width` becomes
`solder_mask_min_width`, `rules.solder_paste_clearance` becomes
`pad_to_paste_clearance` and `rules.solder_paste_margin_ratio` becomes
`pad_to_paste_clearance_ratio`. The three lengths use millimetres in both
files. Native migration truncates towards zero to a whole nanometre.
The ratio is unchanged. Remove the old project settings only after
transferring them to the owning board.

For the project layer-preset 1 → 2 conversion, old IDs 0 and 31 denote
`F.Cu` and `B.Cu`, and 1–30 denote the corresponding inner layers. IDs
32–49 denote, in order, back/front adhesive, back/front paste,
back/front silkscreen, back/front mask, drawings, comments, Eco1, Eco2,
Edge.Cuts, Margin, back/front courtyard and back/front fabrication.
IDs 50–58 are User.1–User.9. Translate by layer identity. An unverified
legacy ID must not be reused as a new ID. For 2 → 3, the old
`renderLayers` numbers use a different namespace from board layers.
For the migration to the KiCad 10 baseline, subtract 125 from an old
preset's render number and use the named tokens in the table below.
For presets, offset 6 selects `footprint_text` in place of 5, and
offsets 44 and 45 select `board_outline_area` and `ly_points`.
Other offsets have no named counterpart in the baseline migration.

For local state 2 → 3, the old-to-corrected changes are
`22→34, 23→22, 24→35, 25→23, 26→36, 27→37, 28→38, 29→24, 30→25,
31→26, 32→27, 33→28, 34→29, 35→30, 39→32, 40→33`.
Other integer values are unchanged. The version-4 numeric list denotes
these named categories in version 5:

| Old offset | Stored token | Old offset | Stored token |
| --- | --- | --- | --- |
| 0 | `vias` | 5 | `footprint_text` |
| 8 | `footprint_anchors` | 11 | `ratsnest` |
| 12 | `grid` | 15 | `footprints_front` |
| 16 | `footprints_back` | 17 | `footprint_values` |
| 18 | `footprint_references` | 19 | `tracks` |
| 23 | `drc_errors` | 24 | `drawing_sheet` |
| 30 | `bitmaps` | 32 | `pads` |
| 33 | `zones` | 36 | `drc_warnings` |
| 37 | `drc_exclusions` | 39 | `locked_item_shadows` |
| 40 | `conflict_shadows` | 41 | `shapes` |

The new legacy visibility entries for Pads and Zones in 1 → 2 are
39 and 40 before that remap. The Shapes entry in 3 → 4 is 41. The later named tokens for local-state 5 → 6 and 6 → 7 are
`subgrids` and `via_stitching`. Project root 0 and local state 0 have
no complete documented JSON migration into the first version listed
above.

### Settings conversion to KiCad 10

Apply the member-level compatibility checks regardless of whether
the schema versions already equal the target. A file with no schema
rewrite needed can still carry settings that the target ignores or
interprets differently. Report compatibility only after checking
their effective values. If an unsupported value is equivalent to
absence, it can stay in an unchanged file. If the value has a
known effect that the target loses, fail exact compatibility.
If the effect is unverified, fail exact compatibility and report
the uncertainty. An explicitly permissive check can leave the file
untouched and warn about either case. Successful parsing alone
does not establish that the target applies the settings.

- Write legacy exclusion strings and their optional comments for board
  schema 2 and ERC schema 0. Preserve every representable marker's
  identity and scope. A structured exclusion beyond the legacy marker's
  capacity, or for a check KiCad 10 lacks, has no exact downgrade.
  See [DRC exclusions](Design%20Rule%20Checking.md#zones-keepouts-exclusions-and-skips)
  and [ERC exclusions](Electrical%20Rule%20Checking.md#exclusions-and-reports).
- In tuning profile schema 0, the frequency, mask-model and chain bridge
  delay settings have no corresponding members. Their upgrade defaults
  are `1000000000`, `false` and `0` respectively. Different values can
  change tuning results. Preserve supported tuning profiles and
  net-class references to them.
- Net-chain class definitions and per-chain class assignments have no
  effect in KiCad 10. Likewise, later via-stack presets, footprint/BOM
  export options, later zone-default members, and newer symbol comparison
  switches need per-member compatibility checks. Existing shared settings
  and ordinary component classes can remain.
- For local state 5 remove the later subgrid and via-stitching visibility
  categories only as an explicit loss of UI state. Keep recognized
  named categories. Later net-chain grouping in the net inspector
  likewise has no equivalent.
- Before writing project schema 3, verify how `schematic.bus_aliases`
  interacts with any legacy per-sheet aliases in the affected project.
  Retain a compatible nonempty alias table when the expansion is the
  same. Do not generate an empty table that suppresses expected import
  of aliases from the sheets.

Several settings need a member-level check even if the target
accepts the declared schema. Examples include:

| Path | KiCad 10 baseline behavior |
| --- | --- |
| `net_settings.net_chain_classes`, `net_settings.net_chain_netclasses` | The baseline uses the same net settings schema 5 but has no chain class semantics. Nonempty mappings have no equivalent. |
| `board.design_settings.teardrop_parameters[].td_enabled` | Absent from 10.0.0 through 10.0.6. The setting is read from 10.0.7 with the same board-settings schema 2. `false` is equivalent to absence. `true` in the entry with `td_target_name: "td_track_end"` enables track-to-track regeneration that the baseline does not enable from the saved project. Pad and via enables on the board itself are separate. |
| `board.ipc2581.mode`, `sections`, `custom_sections`, `net_names`, `ref_des` under `board.ipc2581` | These later options are outside the 10.0.0 export settings. A non-default value can affect IPC-2581 output. |
| `pcbnew.last_paths.step` | Project schema 3, read as a saved STEP export path from 10.0.5. An empty path has the same effect as absence. A nonempty path is a saved export preference the baseline does not apply. |
| `schematic.ngspice` | Schema 0 supports `workbook_filename`, `fix_include_paths` and `model_mode` with the same types, values and defaults. Valid settings can pass exact conversion. This checks the saved preferences and does not establish identical numerical simulation results. See [Ngspice preferences](Project%20File%20Format.md#ngspice-preferences). |
| `schematic.compare_symbols` and `schematic.drawing.show_dnp_markers` | Later schematic settings. KiCad 10 does not use these switches. Their presence in a project with schema 3 does not make the selected comparison or display behavior available. |
| `net_inspector_panel.group_by_net_chain` in local state | The target cannot group the inspector by chain. This is a UI-state loss. |

For `board.ipc2581`, consider the five options together. Native
KiCad 10 exports its legacy data set with net names and reference
designators included. The following saved choices in the newer
exporter select that behavior:

| Member | Equivalent to the KiCad 10 behavior |
| --- | --- |
| `mode` | Absent, `""`, or `"USERDEF"` (case-insensitive). |
| `sections` and `custom_sections` | Absent or `""` for `sections` with `custom_sections` absent or `false`. This leaves section selection to the default data set. An explicit selection also qualifies if it resolves to the legacy section set, whose canonical key is `KBCASUMPLRDOIEF`. An empty string with `custom_sections: true` is an explicit empty selection and does not qualify. |
| `net_names` | Absent, `""`, or `"include"`. |
| `ref_des` | Absent, `""`, or `"include"`. |

A different data set, different effective sections, anonymized net
names or omitted reference designators are outside this exact mapping.
An unknown token needs validation even where a particular importer
would fall back to a default. Apply these rules to the project
settings. Check `pcb_export_ipc2581` jobset records separately
using the [IPC-2581 job settings](Jobset%20File%20Format.md#pcb_export_ipc2581-settings).
The project dialog's preferences and the job's saved options are
independent.

For `td_enabled`, identify the preset by `td_target_name` in
`teardrop_parameters`. The `teardrop_options` key `td_ontrackend` does
not identify that preset. A missing target name or an unrecognized
target-name string makes the whole entry inactive in the known
source reader. In that case even `td_enabled: true` is equivalent
to absence for behavior. Keep the entry as extension data if it
can be preserved safely. If the source version assigns an unknown
target its own meaning, or that version's treatment is unverified,
this equivalence cannot be assumed.

For the `td_round_shape` and `td_rect_shape` presets, omission of
a true value requires verification that the preset enable cannot
affect source behavior. A pad or via that is already enabled in
the board keeps that state in its own board record.
For `schematic.bus_aliases`, KiCad 10 already reads the project
alias table. Compare the effective alias definitions, including
whether an empty table changes import of legacy sheet aliases.

This list is partial. For an exact compatibility claim, check
known members even when they are absent from this inventory.
For whole-document semantic compatibility, review unknown members
at the root and in nested settings, including groups that are being
converted. Opaque retention preserves their encoding. It does not
establish their effect in either release. An arbitrary root member
such as `"future": 1` is unverified under that claim.

Evidence of equivalence can be a documented or tested source and
target behavior for that member, including its type, defaults and
dependencies. For example, an omitted or documented default value
qualifies if both versions give it the same effective result and
presence does not select a different mode, suppress migration or
alter inheritance. A valid-looking value or equality to one
release's default is insufficient on its own. A documented but
obsolete field can be inert when the source and target both ignore
it in the relevant workload. A scope exclusion must follow from
what the compatibility command actually promises. For example, an
explicitly fabrication-only check may exclude personal UI state.
An unknown member name alone is insufficient evidence that it
falls outside that scope.

Keep the same distinction for job types and their settings. An
explicit permissive pass-through can retain opaque data with a
warning. Ordinary lossless editing and a check that only claims
container readability may preserve unknown members without claiming
equivalent behavior. A diagnostic should distinguish unverified
behavior from a known unsupported feature and identify the path
of the affected setting.

## Unknown data and extension safety

Unknown list forms and unknown child lists of recognized S-expression forms
must be stored with their original parent. Unknown JSON members must be stored
with their original object. Their relative ordering should be preserved where
the host representation can do so.

Do not apply apparently harmless global rewrites to opaque material. Examples
include changing a UUID spelling, splitting a token, expanding a text variable,
renaming a field, changing coordinate frames, or decoding/re-encoding embedded
binary data. Such a rewrite can change the meaning of a future-format form.

## Identity and references

Many KiCad formats use UUID text in the canonical `8-4-4-4-12` hexadecimal
shape. UUID scope, requiredness, and the legacy `tstamp` spelling are
format- and object-specific. A reader therefore preserves an otherwise usable
non-canonical UUID string unless the selected format requires strong UUID
validation. A canonical writer validates references before changing an ID and
never silently allocates a replacement for an existing referenced identity.

IDs that are used as references must be unique in their documented namespace.
Reference strings are compared exactly unless the format expressly specifies
case folding or normalization.

## Coordinates, units, and angles

Millimetres and decimal degrees are common but not universal. The PCB,
schematic, worksheet, footprint, and symbol formats define their own coordinate
frames; in particular, board and schematic sheet Y coordinates increase
downward, whereas symbol-library Y coordinates increase upward. A positive
angle must always be interpreted in the frame specified by the containing
format.

Never transfer geometry between formats by copying coordinate tuples without
the required frame conversion. Unit conversion, rounding, image scaling,
legacy arc construction, and footprint placement conversion remain
format-specific rules.

## Text and environment-variable substitution

### Stored text versus resolved text

A string that permits text substitution stores the source spelling, not its
displayed result.  Thus `"Batch ${REV}"` remains that exact logical string in
the file; a renderer, exporter, path resolver, or API expansion operation may
produce `"Batch A3"` later.  A reader and ordinary lossless writer must not
expand a stored string merely because it recognizes the notation.  The
containing format decides which strings are substitution-aware and when they
are resolved.

There are two deliberately separate substitution systems:

| System | Principal spelling | Normal use |
| --- | --- | --- |
| Text variables | `${TOKEN}` | Rendered text, title-block text, fields, and other format-defined text. |
| Environment variables | `${NAME}`, `$(NAME)`, or `$NAME`; `%NAME%` is also accepted on Windows | Paths, URIs, library-table locations, and an explicitly requested API expansion. |

The common braced spelling is ambiguous by design.  The operation performing
the expansion selects the system; it does not infer the source from the
spelling.  A text-only expansion tries only its text resolver.  An
environment-enabled expansion first performs text resolution, then performs
environment resolution on the resulting string.  Therefore a project text
variable of a given name takes precedence over a process environment variable
when both passes are enabled.

Text-variable names are case-sensitive.  In `${TOKEN}`, the token is the text
inside the matching braces; nested braces are recognized, so a contextual
form can contain another substitution, for example
`${J601:UNIT(${ROW})}`.  An unresolved text token is left visibly as
`${TOKEN}`.  This is not an empty-string substitution and it must not be
silently deleted by a writer.

Use `\${TOKEN}` to request the literal displayed text `${TOKEN}` rather than
substitution.  Similarly, `\@{...}` is literal arithmetic markup.  In a
normal text-display context the protecting backslash is not displayed.  In an
internal/raw-preserving context it remains present.  URI resolution is a
special case: a backslash is a path separator there, so it does not introduce
this escape.  A path resolver must account for this distinction before
interpreting Windows-style paths.

Some text contexts also recognise `@{EXPRESSION}`.  Its body is an arithmetic
expression after any nested `${...}` references have been resolved; it is not
an environment-variable form.  Arithmetic evaluation and the accepted
expression language are features of the consuming text context, not a general
file-parser transformation.  Do not evaluate it in strings that a format has
not declared as text-bearing.

In rendered board text, `@{...}` **is** evaluated. Its expression grammar is
parentheses; unary `+` and `-`; binary `+`, `-`, `*`, `/`, `%`, and `^`; and
the comparisons `<`, `>`, `<=`, `>=`, `==`, and `!=`. It has no `!`, `&&`, or
`||` operators. `+` concatenates when either operand is text; other arithmetic
coerces text to a number and fails if that is impossible. Comparisons yield
`1` or `0`. String literals may use either quotation mark and support the
calculator's backslash escapes. The text context supplies no arithmetic
variables beyond values introduced by nested text-variable substitution.
From lowest to highest precedence, comparisons bind first, then `+`/`-`, then
`*`/`/`/`%`, unary sign, and finally right-associative `^`; operators at each
other level are left-associative.

Numeric unit suffixes are `mm`, `cm`, `um`, `in`, `"`, `mil`, `mils`, `thou`,
`deg`, `°`, `ps`, `fs`, `ps/mm`, `ps/cm`, and `ps/in`. Board text uses a
millimetre-default evaluator. Length units convert to millimetres (`1in` is
`25.4`, for example). The evaluator does not retain a physical dimension. In
that millimetre-default context, `ps`, `fs`, `ps/mm`, `ps/cm`, and `ps/in` all
leave the written numeric value unchanged: `1ps`, `1fs`, `1ps/mm`, `1ps/cm`,
and `1ps/in` each evaluate to numeric `1`. The same is true of `deg` and `°`.
These suffixes are accepted syntax, not a time/angle/delay unit system for
rendered text. A writer must not rely on cross-dimension arithmetic to convey
a physical-unit meaning.

The complete function vocabulary is below. Argument counts shown as `…` accept
one or more arguments. Names are lower-case.

| Function | Result |
| --- | --- |
| `abs(x)`, `sqrt(x)`, `pow(x,y)`, `floor(x)`, `ceil(x)` | Ordinary numeric absolute value, non-negative square root, power, floor, and ceiling. |
| `round(x[,p])` | Round to `p` decimal places, default zero. |
| `min(x,…)`, `max(x,…)`, `sum(x,…)`, `avg(x,…)` | Numeric aggregate. |
| `shunt(a,b)` | Parallel value `a*b/(a+b)`; returns zero when `a+b` is not positive. |
| `db(x)`, `dbv(x)`, `fromdb(x)`, `fromdbv(x)` | Respectively `10 log10(x)`, `20 log10(x)`, `10^(x/10)`, and `10^(x/20)`; the first two require a positive argument. |
| `enearest(x[,series])`, `eup(x[,series])`, `edown(x[,series])` | Nearest, next-higher, and next-lower E-series value; default `E24`, with `E3`, `E6`, `E12`, `E24`, `E48`, `E96`, and `E192` accepted. |
| `upper(s)`, `lower(s)` | Unicode upper/lower case conversion. |
| `concat(a,b,…)` | Concatenate values after display conversion. |
| `beforefirst(s,c)`, `beforelast(s,c)`, `afterfirst(s,c)`, `afterlast(s,c)` | Portion of `s` before/after first/last occurrence of the first character of `c`. |
| `replace(s,old,new)` | Replace every non-empty `old` substring in `s` with `new`. |
| `format(x[,p])`, `fixed(x[,p])` | Fixed-point numeric text with `p` fractional digits, default two. |
| `currency(x[,symbol])` | Fixed two-decimal text prefixed by `symbol`, default `$`. |
| `if(condition,yes,no)` | `yes` when numeric `condition` is nonzero; otherwise `no`. |
| `today()`, `now()` | Current local date as days since 1970-01-01, and current Unix timestamp seconds. |
| `dateformat(days[,style])`, `timeformat(seconds[,style])` | Date/time text; default `ISO`. Date styles are `ISO`, `US`, `EU`/`european`, `long`, `short`, `Chinese`/`CN`, `Japanese`/`JP`, and `Korean`/`KR`, case-insensitively. |
| `datestring(text)`, `weekdayname(days)` | Parse a supported date string to epoch days, and English weekday name. |
| `random()` | A new pseudo-random real in `[0,1]`. |
| `vcsidentifier([n])`, `vcsbranch()`, `vcsauthor()`, `vcsauthoremail()`, `vcscommitter()`, `vcscommitteremail()`, `vcscommitdate([style])` | Current repository HEAD information; default identifier length is 40. |
| `vcsnearestlabel([pattern[,any_tags]])`, `vcslabeldistance([pattern[,any_tags]])`, `vcsdirty([include_untracked])`, `vcsdirtysuffix([suffix[,include_untracked]])` | Nearest tag/distance and working-tree status. `any_tags` and `include_untracked` are nonzero/zero flags. |
| `vcsfileidentifier(file[,n])`, `vcsfileauthor(file)`, `vcsfileauthoremail(file)`, `vcsfilecommitter(file)`, `vcsfilecommitteremail(file)`, `vcsfilecommitdate(file[,style])` | Corresponding information for the last commit affecting `file`. |

#### VCS evaluation context

VCS evaluation is relative to the **context path** supplied by the embedding
application.  It is not intrinsically tied to a project directory.  Board and
project renderers should normally supply their board or project context; absent
an explicit context, KiCad uses the process working directory.  A repository
is discovered from that context.

For every `vcsfile...` function, an absolute `file` argument identifies that
path directly.  A relative argument is resolved relative to the context
directory (or, when the context is itself a file, its parent directory).  The
resolved path must lie inside the discovered working tree.  Thus saying that a
file is “relative to the project folder” is correct only when the host chose
the project folder as its evaluation context.

The optional length of `vcsidentifier` and `vcsfileidentifier` is converted to
an integer by truncation toward zero, then clamped to **4 through 40**
characters.  Omission requests 40 characters.  Thus zero, a negative value,
and a value between zero and four all request four characters; a value above
40 requests 40.  Current KiCad's VCS evaluator has a fixed 40-hex-character
object-ID interface; it does not dynamically widen this result for a
SHA-256-format repository.

`vcscommitdate` and `vcsfilecommitdate` first reduce the selected commit
timestamp to whole epoch days, then apply the same date-style vocabulary as
`dateformat`.  They do **not** apply the timezone stored in the commit and are
not a commit-local-calendar-date operation.  A writer or clean-room renderer
that needs stable matching should use the timestamp divided by 86,400 seconds
(toward zero) before formatting that day.

`vcsnearestlabel` and `vcslabeldistance` search tags reachable from `HEAD`.
Their optional pattern uses Git's tag-name glob matching.  By default only
annotated tags participate; a nonzero `any_tags` also permits lightweight tags.
The matcher is the Git library's case-sensitive `fnmatch` matcher: `*` can
match a slash in a tag name, `?` matches one character, and bracket ranges
(including POSIX character classes such as `[[:digit:]]`) are accepted.

When several eligible tags name the same selected commit, KiCad does not apply
a semantic preference such as “first name” or “shortest name”.  It builds a
commit-to-tag map while iterating the matching tag-name array, so the **last**
name returned by the Git library for that commit replaces earlier names.  A
clean-room implementation that needs KiCad compatibility must reproduce that
library-result order; a canonical implementation should avoid relying on this
ambiguous case.

The search walks reachable commits in topological/time order and the reported
distance is the number of commits visited before the selected tag.  This is
similar to, but is not specified as, an exact reproduction of every
`git describe` option or first-parent mode.

`vcsdirty` returns decimal `1` when repository status has an index or working
tree entry and `0` otherwise.  Ignored paths do not count.  A nonzero
`include_untracked` makes untracked paths count; with its default zero they do
not.  `vcsdirtysuffix` returns its first argument when dirty and the empty
string when clean; its default suffix is `-dirty`.

The “last commit affecting file” used by the `vcsfile...` functions is not
defined by comparing each commit with its first parent.  KiCad walks history
from `HEAD` in time order and compares the file's blob identity with the
preceding encountered revision.  It retains the oldest consecutive revision
that has the current blob, stopping when an older encountered revision differs
or lacks the file.  On a simple linear history this normally identifies the
commit that introduced the current contents.  Merge and timestamp ordering can
make it differ from a first-parent or a command-line Git history query.

The lookup is against committed tree entries, not the working-tree object.  A
path absent from `HEAD` can therefore still return an older historical result
if it occurs in reachable history; an untracked-only path produces
`<unknown>`.  The evaluator does not require the path to name a regular file:
a directory can be treated as its tree entry and return history for changes to
that entry.  If the history walk encounters an unavailable object, including
at a shallow-history boundary, it retains the most recent result already found
rather than discarding it.  `vcsbranch()` has no detached-HEAD spelling:
detached, unborn, missing, or unresolvable branch state yields `<unknown>` in
rendered text.

Bare numeric output is decimal text: a value within `1e-10` of an integer is
shown without a decimal point; otherwise it uses the evaluator's shortest
general decimal formatting. Thus Boolean comparison output is `1` or `0`, not
`true` or `false`. Formatting functions are the portable way to request a
fixed number of decimal places. VCS functions without data yield `<unknown>`.
An invalid expression, unknown calculator variable/function, or calculation
error leaves the containing displayed text unchanged rather than substituting a
guessed number. This applies only to `@{...}`: a bare `{...}` has no special
meaning.

Equality and inequality compare two text operands as exact UTF-8 byte strings;
they do not case-fold or apply locale collation. When either comparison operand
is numeric, including a quoted string which parses as a number, both operands
are converted to numbers. Ordering comparisons always attempt numeric
conversion, so ordering arbitrary text is an evaluation error rather than a
lexical comparison.

Text-to-number conversion accepts only a complete decimal floating literal in
the calculator parser's numeric grammar: no surrounding whitespace, no unit
suffix, and no hexadecimal notation. Decimal exponent notation is accepted.
Do not rely on a leading `+` in converted text; portable input uses an optional
leading `-` only. Thus `"1e3"` is numeric, while `" 1"`, `"1mm"`, and
`"0x10"` are not. Non-numeric text used as an `if` condition is an evaluation
error, not false.

Inside calculator string literals, the recognised escapes are `\\`, `\"`,
`\'`, `\n`, `\t`, `\r`, `\0`, and `\xH` or `\xHH` for one or two hexadecimal
digits. `\x` with no hexadecimal digit remains literal `\x`. Any other
backslash sequence remains the two literal characters; there are no octal,
`\uXXXX`, or `\UXXXXXXXX` escapes. A raw newline terminates the string as an
error.

`round(x,p)` accepts an integral conversion of any numeric `p`, including a
negative value for tens/hundreds rounding; halves follow the host numeric
rounding operation, away from zero. `format` and `fixed` likewise convert
their precision argument to an integer without an application-defined clamp.
A negative or otherwise unsupported dynamic precision is a formatter error,
which leaves the containing rendered text unchanged; writers should use a
non-negative, modest precision. `currency` has fixed two decimal places and
places its symbol before the formatted signed amount, so a default negative
amount is `$-3.50`. Remainder uses floating `fmod` semantics: its sign follows
the dividend.

The E-series functions accept only positive values. They normalize a value
into its base-10 decade `[1,10)`, multiply by 100, and select from that
series' tabulated 100–999 values. `enearest` minimizes the **linear absolute
difference** in that normalized range, not logarithmic error; it does not
consider the adjacent decade's `1000` value. Ties retain the earlier table
entry. `eup` returns the first strictly greater series value and `edown` the
first strictly smaller one: an exact series value is skipped, not returned.
When no such value exists in the normalized decade, the result wraps to the
first entry of the next decade or the last entry of the preceding decade.
Series names are exactly `E3`, `E6`, `E12`, `E24`, `E48`, `E96`, or `E192`,
with only their lower-case `e` equivalents also accepted. The series argument
is converted to text, so numeric `24` becomes `"24"` and is invalid. An
invalid series or a non-positive value is an evaluation error.

`upper` and `lower` delegate Unicode case conversion to KiCad's host string
library. They are Unicode-aware but are not a format-level, locale-independent
case-mapping specification: platform/library versions may differ, including on
expanding mappings such as German sharp S. A clean-room implementation seeking
stable cross-platform output should select and document one Unicode case-mapping
library rather than promise byte-for-byte equivalence for every Unicode string.

`dateformat` produces these exact forms: `ISO` `YYYY-MM-DD`; `US`
`MM/DD/YYYY`; `EU`/`european` `DD/MM/YYYY`; `long` `Month D, YYYY`; `short`
`Mon D, YYYY`; Chinese and Japanese `YYYY年MM月DD日`; Korean
`YYYY년 MM월 DD일`. `timeformat` produces `HH:MM:SS` for `ISO`/`24h` and an
unknown style, `H:MM:SS AM` or `PM` for `12h`, `HHhMMmSSs` for
`HH_MM_SS`/`filename`, and `HH:MM` for `short`. These use local time.
`datestring` accepts a valid CJK `YYYY年MM月DD日` or `YYYY년MM월DD일` form
(Chinese/Korean markers may be mixed), eight digits `YYYYMMDD`, or integers
separated by `-`, `/`, or `.`. One part means year/January/1; two parts mean
year/month/1. With three slash-separated parts, `MM/DD/YYYY` wins when the
first part is at most 12 and the second at most 31; otherwise `DD/MM/YYYY`
wins when the second part is at most 12; all other three-part forms are
`YYYY/MM/DD`. Month/day ranges, including leap years, are validated.

An unknown `dateformat` style also falls back to ISO. The case variants
recognized by `dateformat` are only those named above (for example `ISO`/`iso`,
`US`/`us`, and `Chinese`/`chinese`/`CN`/`cn`); it does not generally
case-fold arbitrary style names. `timeformat` is narrower: only `ISO`/`iso`
have the documented case pair; `24h`, `12h`, `HH_MM_SS`, `filename`, and
`short` are otherwise exact spellings. A fractional `timeformat` timestamp is
converted to the host integral time type by truncation toward zero before its
local-time fields are extracted.

`datestring` uses integer parsing rather than a fixed-width grammar. Leading
and trailing whitespace accepted by integer parsing is accepted, and year,
month, and day parts need not be zero-padded; a CJK year likewise need not
have four digits. The parser first chooses one separator kind (`-` before `/`
before `.`) and parses each resulting part as an integer prefix. Consequently
mixed separators are not a portable input: a form such as `2000-01/01` can be
accepted as a two-part date because the integer parser stops at the unexpected
`/`. Writers must emit the zero-padded, single-separator forms documented
above and must not rely on this permissive behavior.

For `beforefirst`, `beforelast`, `afterfirst`, and `afterlast`, `c` is reduced
to its first display character; an empty `c` is therefore a single space. If
that character does not occur, a `before...` function returns all of `s` and
an `after...` function returns the empty string. Only that one character is a
delimiter; the remainder of `c` is ignored.

KiCad's rendered-text resolver may make several passes so that a resolved
value containing another text reference can itself be resolved.  The maximum
depth is a user-configurable bounded setting (six by default, with a maximum
of ten).  Implementations must bound recursion and leave any remaining source
notation intact rather than loop on self-references.  The IPC
`expand_text_variables` operation is intentionally a one-pass expansion of
each supplied string; it does not promise the rendered-text recursion
behaviour.

### Text-variable lookup order

There is no one global lookup chain because a text item may add a local
resolver.  The following order is the interoperable model; a source earlier
in its applicable chain wins over a later source with the same name.

1. The item's own contextual values: for example, a footprint's fields,
   `REFERENCE`, `VALUE`, layer, pad/net functions, or a placed schematic
   symbol's fields and instance-dependent values.  The complete board-footprint
   vocabulary and its item-specific precedence are specified in the PCB format
   document's **Footprint-context text variables** subsection.
2. The enclosing contextual object: in a schematic, the current sheet's
   fields, title block, page and hierarchy values, then ancestor sheets; in a
   board, the board's document values and title block.  Cross-reference forms
   such as an item reference followed by `:` are resolved at this contextual
   stage.
3. Built-in document/project names.  The universally project-backed names are
   `PROJECTNAME`, `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`,
   `CURRENT_TIME_LOCALE`, `VCSHASH`, and `VCSSHORTHASH`; board and schematic
   contexts add their documented filename, variant, sheet, drill, and similar
   names.
4. The `text_variables` map in the active `.kicad_pro` file.
5. On a board only, legacy cached board properties are a final compatibility
   fallback after the live project map.  They do not override a project value.

Title-block names such as `TITLE`, `ISSUE_DATE`, `REVISION`, `COMPANY`,
and `COMMENT1` through `COMMENT9` are contextual names, and consequently win
before project-defined text variables.  Reserved built-in names likewise win
over a same-named entry in `text_variables`.  A clean-room implementation
should expose the resolver context explicitly rather than claiming that a
project map alone reproduces the displayed text of a schematic or board.

When a token resolves to a footprint field, that field first resolves its own
text in the field's normal context (its layer, parent footprint, board, and
project). If it leaves an inner `${...}` unresolved, the outer multi-pass
rendering can subsequently resolve that remaining token in the context of the
item that referenced the field. Thus the field's own values win where defined;
the requesting text's values are a fallback for residual notation. This is a
consequence of bounded repeated expansion, not file-read-time substitution.

### Environment-variable lookup order

Environment expansion is normally used only for paths, URIs, library-table
URIs, and callers that explicitly request it.  It is separate from text
rendering because process state is host-specific and is not portable project
content.

For each environment-style reference, lookup proceeds in this order:

1. The active project's built-in and `text_variables` names.
2. The application's effective process environment.  KiCad's configured
   environment-variable settings are installed into that effective
   environment for the application session, and therefore supersede an
   externally supplied process value of the same name.
3. For a small set of historical KiCad library-path names only, a compatible
   current versioned KiCad path variable, if one is available.  This fallback
   covers the historical 3D-model, symbol-library, footprint-library, and
   third-party path families; it is not a general fuzzy name lookup.

An unresolved environment reference is retained verbatim.  Environment values
may themselves contain variable references; expansion recurses with cycle
detection.  This behaviour is useful for paths but is a reason never to save
the expanded host result back into a portable project file unless the user
explicitly requested that materialization.

The IPC `expand_text_variables` operation follows the same split: with
`expand_env_vars` false it performs text resolution only; with it true it
performs text resolution first and then the environment lookup above.  The
operation returns strings in request order and does not modify the document.

## Text markup and overbars

The modern text-markup forms are `~{TEXT}` (overbar), `^{TEXT}`
(superscript), and `_{TEXT}` (subscript).  They are interpreted after ordinary
text-variable resolution, and only in a member that the containing format
declares to be markup-bearing text.  Do not automatically apply them to net
names, property names, arbitrary property values, paths, identifiers, or
opaque extension data.

Markup groups may nest, including groups of different kinds.  A nested
subscript or superscript remains at the font's one reduced-script size; the
sizes do not compound.  If both script styles are inherited, the subscript
placement takes precedence.  Each nested overbar produces its own bar.  A
literal `^`, `_`, or `~` that is not immediately followed by `{` is ordinary
text.  An incomplete opening sequence is ordinary text as well.  Outside a
completed markup group, braces are ordinary text; inside one, its first `}`
ends that group.  There is no separate backslash escape for a complete markup
opening sequence.

The renderer uses the following metrics, where `H` and `W` are the text
height and width in its local frame and positive Y is down:

| Face | Script glyph scale | Superscript baseline shift | Subscript baseline shift |
| --- | --- | ---: | ---: |
| KiCad stroke font | `0.8` in both axes | `−0.28 H` | `+0.12 H` |
| Outline face | `0.64` in both axes | `−0.4032 H` | `+0.224 H` |

Script runs are shaped at their reduced size, so their horizontal advances
shrink by the same factor.  An outline face's ordinary em is `1.4 H`; its
script shifts above are therefore `−0.288 em` and `+0.16 em`, respectively.

An overbar is one separate stroked glyph, even when the enclosed characters
use an outline face.  In the unrotated local frame its centreline runs from
`0.1 W` after the marked run's start to `0.1 W` before its end, at `1.23 H`
above the baseline.  It has round end caps, so its visible ends extend by half
its stroke width beyond those centreline endpoints.  It uses the text item's
effective stroke width (including an explicit text thickness where present),
rather than a thickness inherent in the outline face.  The bar geometry is
based on the enclosing text size, not on a reduced script run.  A thickness
check that erodes outline glyphs does not test this separate stroke glyph; it
is governed by the ordinary text stroke-width handling instead.

Historical single-tilde overbar notation and its conversion are not global.
They apply only to the format versions and text-bearing members identified in
the Schematic and Symbol Library format documents. A format that accepts a
string containing `~{` but does not opt into this markup stores literal text.

## Names, paths, and security-sensitive data

### Shared brace escapes in names and displayed text

The following case-sensitive brace tokens are decoded by the shared
display-string unescaping operation. They are distinct from the lexical
backslash escapes used to quote a string in a file.

| Token | Decoded character |
| --- | --- |
| `{slash}` | / |
| `{backslash}` | backslash |
| `{dblquote}` | double quote |
| `{quote}` | apostrophe |
| `{lt}` | < |
| `{gt}` | > |
| `{bar}` | vertical bar |
| `{comma}` | comma |
| `{colon}` | colon |
| `{space}` | space |
| `{dollar}` | dollar sign |
| `{tab}` | horizontal tab |
| `{return}` | line feed |
| `{brace}` | opening brace |

Unknown tokens retain their braces and text. Braces immediately introduced
by $, ~, ^ or _ retain their variable/markup role, even if their contents
spell an escape name. Escapes nested inside those braces are decoded.
Decoded characters are not themselves subjected to a second unescape
pass. This decoding operation is broader than any particular domain's
encoding operation. In particular, the net-name encoder replaces
only literal slashes with `{slash}` and removes carriage returns and
line feeds. It does not encode the other characters in the table.
See [Schematic Connectivity](Schematic%20Connectivity.md#names-and-name-scopes)
for the distinction between a stored label, its displayed text and its
resolved connectivity name.

Library item names, library nicknames, filesystem names, URIs, ODBC connection
strings, and project-variable expressions are distinct domains. Quoting a
string in an S-expression does not make it safe as a filename, shell argument,
or URI. Apply the validation and variable-expansion rules stated by the
containing format at the point the value is used.

Credentials, local UI state, and host keychain data are not portable project
content. Preserve an explicitly stored credential only under an explicit
writer policy; never add a credential obtained from the host environment to a
file implicitly.

## KiCad 11 implementation index

The reviewed release-candidate delta and all native format gates are indexed in [KiCad 11 Format Changes](KiCad%2011%20Format%20Changes.md). Unchanged JSON or rule schema numbers do not establish equivalent behaviour across releases.
