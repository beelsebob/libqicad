# KiCad Custom Design Rules File Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

A KiCad custom design-rules file has the extension `.kicad_dru`.  It is a UTF-8, parenthesized rule-language document associated with a PCB; it is not part of the `.kicad_pcb` document.  Its purpose is to add conditional DRC and routing constraints to the board defaults.

This document specifies the language written by current KiCad.  It deliberately does not cover DRC exclusions or board-setup defaults: exclusions are stored with project data, and the defaults belong to the board/project settings rather than to this file.

The file has no enclosing root list.  Its top-level lists are a version list followed by zero or more rule lists.  A conforming writer emits version `2`.

## Lexical format

The document is UTF-8 text.  Space, tab, carriage return, and line feed separate tokens.  Parentheses delimit lists and cannot occur unquoted in an atom.

An unquoted atom is a non-empty sequence of characters other than whitespace and parentheses.  This makes quoting technically optional for a simple rule name, a layer name, and many literals.  A writer should nevertheless quote all user-provided text, except where the syntax expressly calls for a keyword or a numeric expression.  This avoids ambiguity with keywords and punctuation.

Double quotes delimit a quoted atom.  The reader decodes these backslash escapes: `\\`, `\"`, `\a`, `\b`, `\f`, `\n`, `\r`, `\t`, `\v`, a one- or two-digit `\x` hexadecimal byte escape, and a one- to three-digit octal byte escape.  There is no Unicode `\u` escape.  A historical reader converts an octal escape to one byte; it does not impose an explicit `377` upper bound and retains the low eight bits. Thus `\501` decodes as byte `0x41` (`A`). A writer must limit octal escapes to `000` through `377` for portable output.  An unrecognised backslash sequence leaves the backslash as data and processes the following character normally.  A raw line break terminates the physical input line and makes a quoted atom unterminated.  A quoted atom must be separated from the following atom; `"a"b` is not one combined string.

`#` begins a comment only when it is the first non-whitespace character of a physical line.  The comment runs to the end of that line.  An inline `#` is not a comment and is part of the atom.  Writers may indent comments and otherwise use any whitespace and indentation.

Numbers accepted by the lexer have an optional sign, digits on either side of an optional decimal point (at least one digit total), and an optional `e` or `E` exponent with an optional sign.  Thus `1`, `-1`, `.5`, `1.`, and `1e-3` are lexical numbers.  Constraint values are expressions, not merely number tokens, so writers should use ordinary decimal notation with an explicit unit where a dimensional value is required.

The expression language inside a `condition` or `assertion` is itself carried as one double-quoted file string.  Its own text literals use single quotes.  Therefore a writer escapes any double quote in an expression for the outer file string, and uses single quotes for values such as a net name.

## Document grammar

The notation below uses `[]` for optional material and `{}` for repetition.  Literal keywords are shown in backticks.  It describes the file language, not program source.

`file = version { rule }`

`version = ( version integer )`

`rule = ( rule rule-name { rule-clause } )`

`rule-clause = constraint | condition | layer | severity`

`condition = ( condition expression-string )`

`layer = ( layer layer-selector )`

`severity = ( severity severity-name )`

`rule-name`, `expression-string`, a named layer, and a net name may be either a quoted atom or an unquoted atom where that atom contains no separators.  For portable output, quote them.

The version list must be the first top-level list.  A reader should require it, retain its integer, and still validate all actual clauses and vocabulary.  Current output is `(version 2)`. For a KiCad 10 target, see the
[rule compatibility and diagnostics](KiCad%20File-Format%20Conventions.md#custom-rules-in-kicad-10).

Each rule may contain any number of constraints, at most one `layer` clause, and at most one `severity` clause.  A rule must not contain the same constraint type twice.  The current parser accepts more than one `condition` clause and uses the last one; every supplied condition is parsed and must be syntactically valid even though an earlier one is superseded.  A writer must emit at most one.  A missing or empty condition means that the rule is unconditional.  A missing layer clause means all layers.  A missing severity leaves the board `rule_severities` setting for the emitted report identifier in force; that setting defaults to error when it is absent.  The empty string is a valid rule name, and repeated item kinds in `disallow` are harmless duplicates.

Unknown top-level forms or unknown rule clauses are invalid.  A clean-room reader that preserves text for round-trip purposes may retain comments and layout separately, but must not silently treat an unknown rule clause as a valid semantic constraint.

## Rule application and severity

The rule name is an informational label used in diagnostics; it is not an identifier and duplicate names are permitted.

Rules are evaluated in file order.  For ordinary constraints, each later matching rule replaces the corresponding value supplied by an earlier matching rule.  `min`, `opt`, and `max` are independently replaceable: a later rule containing only `max` preserves an earlier matching `min` and `opt`.  Consequently writers should place general rules first and progressively more specific overrides later.

### Clearance resolution

Clearance has one additional compatibility-resolution path outside the
ordinary custom-rule sequence.  A clearance test first recognises a net tie
inside one footprint; that special case resolves to zero clearance.

Next, a legacy local clearance override on either tested pad takes precedence
over every net-class and custom-rule clearance.  A pad's own `clearance` wins
over the clearance of its parent footprint; when both tested pads provide an
override, the larger value wins.  A footprint-level `clearance` is therefore
inherited by its pads that do not provide their own value.  It does **not**
apply to the footprint's tracks, graphic copper, text, or other copper
objects.

If neither pad supplies that legacy override, matching explicit custom
`clearance` rules are considered in file order.  A later matching rule replaces
an earlier matching rule.  In the absence of a matching explicit rule, the
implicit net-class clearance is the larger clearance required by either
tested net class.  A zone's local clearance then raises that default when it is
larger; it does not replace it.

The board setup's minimum clearance is applied to legacy pad/footprint
overrides and to this no-explicit-rule fallback.  It is not an unconditional
floor: a net tie is zero, and a matching explicit custom clearance rule
supplies its own result.  In particular, it is incorrect to apply the board
minimum after every custom rule.  Negative custom clearances are consequently
meaningful where the rule language accepts them.

`error` is the default severity.  The valid severity names are:

| Name | Meaning |
|---|---|
| `error` | Report a normal DRC error. |
| `warning` | Report a warning. |
| `ignore` | Suppress the report. |
| `exclusion` | Report it as an exclusion-class result. |

The severity form is `(severity error)`, `(severity warning)`, `(severity ignore)`, or `(severity exclusion)`.  Severity has no presence-only form.

## Layer selector

The layer form selects the layer at which a rule is evaluated:

`(layer outer)` selects the two outer copper layers.

`(layer inner)` selects all internal copper layers.

`(layer "F.Cu")` selects one named board layer.  The canonical names, such as `F.Cu`, `B.Cu`, `F.SilkS`, and `Edge.Cuts`, are portable.  A reader may also resolve a board-specific layer name.  Only one named layer may appear in a `layer` form; it is not a list.

## Constraint grammar

Every ordinary numeric constraint has the following shape:

`(constraint constraint-type { (min value-expression) | (opt value-expression) | (max value-expression) | (within_diff_pairs) })`

The value text is collected from the entire nested value list, so a value can be a unit-aware arithmetic expression rather than a single atom.  For example, `1mm`, `-1`, and `"1.5mm + 2mm"` are valid value expressions.  The latter uses quotes because the expression contains spaces.

Only `skew` accepts `(within_diff_pairs)`.  It has no value.  `min`, `opt`, and `max` may be stated in any order but not more than once each.  A numeric constraint with no value clauses is accepted and creates an empty constraint.  The parser accepts negative values where its quantity evaluator accepts them; notably a negative `clearance` is used to allow copper overlap.

Syntactically, every constraint in the following table that uses nested value clauses accepts `min`, `opt`, and `max`.  The “intended value clauses” column identifies the values KiCad uses for that constraint.  A compatibility reader must accept the full syntax; a strict semantic validator may diagnose an otherwise accepted but ineffective value clause.  This distinction prevents a reader from rejecting files that KiCad itself loads.

Use the following constraint forms.

| Constraint type | Intended value clauses | Meaning |
|---|---|---|
| `annular_width` | min, max | Effective via or drilled-pad annular-ring width. |
| `clearance` | min | Electrical copper clearance between different nets. |
| `creepage` | min | Creepage distance between copper objects of different nets. |
| `connection_width` | min | Width of a pad-to-zone connection. |
| `courtyard_clearance` | min | Clearance between footprint courtyards. |
| `diff_pair_gap` | min, opt, max | Gap between parallel sections of a differential pair. |
| `diff_pair_uncoupled` | max | Allowed uncoupled differential-pair distance. |
| `edge_clearance` | min | Clearance from effective copper bodies to `Edge.Cuts` and `Margin` graphical obstacles. It is not a separate drilled-hole check; see [edge and physical-clearance checking](Design%20Rule%20Checking.md#outline-edge-courtyard-silk-and-mask). |
| `hole_clearance` | min | Electrical clearance from a drilled hole to unassociated copper. Same-net routed items, a defined-net zone and its same-net item, and a pad with another connected item on the same defined net are waived; see [DRC hole handling](Design%20Rule%20Checking.md#holes-lands-and-stacks). |
| `hole_size` | min, opt, max | Pad or via drill diameter.  For an oval drill, min tests the minor diameter and max tests the major diameter. |
| `hole_to_hole` | min | Mechanical drill-to-drill clearance. |
| `hole_aspect_ratio` | max | Plated-hole depth divided by drill diameter.  This is unitless. |
| `length` | min, opt, max | Total routed length for a net. |
| `net_chain_length` | min, max | Routed trunk length of a named multi-net chain. |
| `stub_length` | min, max | Routed length of a branch off a multi-net chain's trunk. |
| `microvia_stack_depth` | max | Number of stacked microvias.  This is unitless. |
| `physical_clearance` | min | Physical separation between items, irrespective of net and including non-copper layers. |
| `physical_hole_clearance` | min | Physical separation from a drilled hole or slot, irrespective of net. |
| `silk_clearance` | min | Clearance between silkscreen and other items. |
| `solder_mask_expansion` | opt | Mask expansion for pads, shapes, and tracks. |
| `solder_mask_sliver` | min | Grammar for a minimum solder-mask web rule. Current native board DRC retains and displays this constraint but takes the effective web width from the board's `solder_mask_min_width` setting; it does not select this constraint during the mask-web pass. |
| `solder_paste_abs_margin` | opt | Absolute paste-margin adjustment. |
| `solder_paste_rel_margin` | opt | Relative paste-margin adjustment. |
| `text_height` | min, max | Text and text-box height. |
| `text_thickness` | min, max | Text and text-box stroke thickness in KiCad 10. Legacy alias of `line_width` in KiCad 11. |
| `line_width` | min, max | KiCad 11. Text stroke, graphic stroke and text-box border widths. |
| `thermal_relief_gap` | min | Gap around a thermal-relief connection. |
| `thermal_spoke_width` | opt | Thermal-relief spoke width. |
| `track_width` | min, opt, max | Track and track-arc width. |
| `track_angle` | min, max | Angle between connected track segments.  This is unitless degrees. |
| `track_segment_length` | min, max | Length of an individual track or track-arc segment. |
| `via_count` | min, max | Number of vias on each matching net.  This is unitless. |
| `via_diameter` | min, opt, max | Via diameter. |
| `skew` | min, opt, max, within_diff_pairs | Length skew across matching nets; with `within_diff_pairs`, evaluate each differential pair separately. |

`min_resolved_spokes` is exceptional: its entire form is `(constraint min_resolved_spokes integer)`.  It has no nested `min` list and specifies the minimum number of resolved thermal spokes on a pad.  KiCad lexes this as a number and converts it to an integer; a writer must emit a non-negative decimal integer. It is a DRC requirement, not a fill-generation control: the fill retains whatever spokes resolve after clipping, and a pad with too few produces a starved-thermal diagnostic rather than losing its remaining spokes or being disconnected.

`zone_connection` is exceptional: its form is `(constraint zone_connection solid)`, `(constraint zone_connection thermal_reliefs)`, or `(constraint zone_connection none)`.

`disallow` is exceptional: its form is `(constraint disallow item-kind { item-kind })`.  At least one item kind is required.  Valid item kinds are `track`, `via`, `through_via`, `blind_via`, `buried_via`, `micro_via`, `pad`, `zone`, `text`, `graphic`, `hole`, and `footprint`.  `via` means all via kinds.

`via_dangling` and `bridged_mask` are presence constraints: their entire forms are `(constraint via_dangling)` and `(constraint bridged_mask)`.  They take no value clauses.

`assertion` has the form `(constraint assertion "expression")`.  The expression is evaluated for the item selected by the enclosing rule.  An assertion cannot refer to `B`, because it is always a single-item test.  The parser requires the expression-string member, but accepts an empty expression string; writers should emit a non-empty Boolean expression.

`return_path` has the form `(constraint return_path (layer layer-name) [(net net-name-or-pattern)])`.  A writer must supply the layer clause.  The optional net clause limits qualifying reference zones; without it any zone on that layer qualifies.  Layer and net values may be quoted or unquoted atoms, but writers should quote them.  For compatibility, a reader may accept an empty return-path constraint as an incomplete rule with no usable reference layer.  It also accepts unrecognised nested option lists for this constraint by skipping them; a writer must not emit such extensions without a documented meaning.

Deprecated input spellings `mechanical_clearance`, `mechanical_hole_clearance`, and `hole` mean `physical_clearance`, `physical_hole_clearance`, and `hole_size`, respectively.  A writer must emit the current spellings.

## Conditions and assertions

The `condition` form controls whether a rule applies.  The expression must evaluate true.  `A` denotes the first item, `B` the second item of a binary test, and `L` the layer under test.  `AB` is used by pair-oriented expression functions.  Unary constraints have no `B`; using `B` in their condition is invalid.  A condition containing no text is treated as unconditional, but writers should omit an empty condition rather than emit one.

For a pair constraint, item order is deliberately not significant. KiCad
evaluates the condition once with the tested pair bound as `A`, `B`, and again
with the bindings reversed. The rule matches when either evaluation is true.
Thus a condition may select either item with `A` or `B`; writers need not
duplicate an asymmetric condition merely to cover the reverse order.

Expressions use case-insensitive variable, property, and function names.  Property values and identifiers returned by the PCB model preserve their own spelling; string comparison should therefore be implemented with the same comparison semantics as the expression evaluator, rather than by lowercasing stored board data.

The expression grammar supports parentheses; unary `!`, unary `+`, and unary `-`; multiplication and division; addition and subtraction; comparisons `==`, `!=`, `<`, `<=`, `>`, and `>=`; and boolean `&&` and `||`.  It has no `%` remainder operator, Boolean `true`/`false` literals, or escape convention inside a single-quoted string.  The usual precedence applies in that order, with comparisons non-associative and `&&` binding more tightly than `||`.  Literals include numbers with units, single-quoted strings, and case-insensitive `null`.  Pattern-taking functions use simple wildcards: `*` matches any sequence and `?` matches one character.

Common item properties include `Type`, `Layer`, `Net`, `NetName`, `NetClass`,
`Reference`, `Value`, `Pad_Number`, `Pad_Type`, `Pad_Shape`, `Via_Type`,
`Hole_Size_X`, `Hole_Size_Y`, `Line_Width`, `Soldermask_Margin_Override`, and
footprint-related properties.  Property names ignore case.  Except for the
three compact special names `NetName`, `NetClass`, and `ComponentClass`,
underscores in an expression property name stand for spaces in its display
name.  Thus `Pad_Type` addresses `Pad Type`, while `Net_Name` is not an alias
for `NetName`.

On a zone, including a rule area, `Name` is the string from its
`(name ...)` member. KiCad 10.0.0 supports this property. For example,
`A.Name == '*FP'` matches a zone named `KeepoutFP`. Use `NetName` for
the name of the assigned net.

`A.Net` is the numeric board net code, not the net name. `A.NetName` is the
displayed net name. Comparing two `NetName` values tests net identity; comparing
one with a quoted literal compares the name.  A property not applicable to an
item evaluates as undefined, not as a fabricated value.  For a child of a
footprint, a footprint property such as `Reference` may be resolved from the
parent footprint.  `A.Parent` and `B.Parent` explicitly select that parent; no
other navigation segment is valid.

For a project component-class `CUSTOM` condition, `A` is specifically a
footprint. Consequently the usable footprint-property vocabulary is the
footprint display-property vocabulary in [PCB File Format — Footprint-context
text variables](PCB%20File%20Format.md#footprint-context-text-variables):
`Layer`, `Orientation`, `Scale X`, `Scale Y`, `Reference`, `Library Link`,
`Library Description`, `Keywords`, `Height`, `Component Class`, `Footprint
Type`, `Not in Schematic`, `Exclude From Position Files`, `Exclude From Bill
of Materials`, `Exclude From Simulation`, `Do not Populate`, `Exempt From
Courtyard Requirement`, `Clearance Override`, `Solderpaste Margin Override`,
`Solderpaste Margin Ratio Override`, and `Zone Connection Style`, together
with each footprint field. Write spaces as underscores in an expression, so
`A.Library_Link`, `A.Component_Class`, and `A.My_Custom_Field` are examples.
Property and function names are case-insensitive; field/property lookup uses
the property system's case-insensitive display-name match after underscores
become spaces. `Orientation` is a numeric degree value normalized to
`[-180°, 180°)`, sizes and coordinate-like values are numeric board internal
lengths, Boolean values are numeric zero/nonzero, and strings/enumerations
compare as their stored display strings. A field whose text happens to look
numeric is treated as numeric by the evaluator; otherwise it is text.

The numeric domain for a bare length-like number is KiCad's board internal
unit, one nanometre (1e-6 mm), not millimetres.  Thus portable rules must give
units (for example `0.2mm`) whenever comparing a physical quantity.  `A.Net`,
counts, and enumerated numeric properties are ordinary unscaled numbers.

The exact canonical values of the common type properties are:

| Property | Values |
| --- | --- |
| `Type` | `Footprint`, `Pad`, `Graphic`, `Reference Image`, `Generator`, `Text`, `Text Box`, `Table`, `Drill Chart`, `Drill Map`, `Table Cell`, `Track`, `Via`, `Dimension`, `Leader`, `Target`, `Point`, `Zone`, `Group`, `Barcode`, `Grid`, `3D Body`, plus internal diagnostic values where relevant. Routed arcs have type `Track`, not `Arc`. |
| `Pad_Type` | `Through-hole`, `SMD`, `Edge connector`, `NPTH, mechanical`, and in KiCad 11 `Non-component` |
| `Pad_Shape` | `Circle`, `Rectangle`, `Oval`, `Trapezoid`, `Rounded rectangle`, `Chamfered rectangle`, `Custom` |
| `Via_Type` | `Through`, `Blind`, `Buried`, `Micro` |

`Type` is the effective type in the particular rule evaluation, rather than
always the item's stored record kind.  In every DRC custom-rule condition, a
zone carrying `(attr (teardrop ...))` has effective `Type` `Track`, for both
`padvia` and `track_end` teardrops.  It therefore matches `A.Type == 'Track'`
and does not match `A.Type == 'Zone'`.  This override is limited to choosing
and evaluating rules: the object remains a zone in the board model and retains
the zone file layout.  In particular, it does not make the area a routed track
for checks whose traversal is specifically over tracks.  See [Design Rule
Checking](Design%20Rule%20Checking.md#constraint-resolution) for the resulting
clearance, filling, and `disallow` behaviour.

Ordinary string comparisons with `==` and `!=` ignore case. A quoted
pattern on the right can use `*` for any sequence of characters and
`?` for one character. The pattern is matched against the whole
string. Missing,
inapplicable, or absent optional properties are undefined (or `null` for an
absent optional numeric property). They do not become a stored zero, empty
string, or default enum, although their Boolean/numeric coercion is zero.
Consequently `!undefined` is true; `undefined && X` is false; and
`undefined || X` has the Boolean value of `X`.  `&&` and `||` short-circuit.
Both `undefined == X` and `undefined != X` are false.

The ordered comparisons and arithmetic operators coerce their operands to
numbers. They do not provide a lexical ordering for text: a text value's
numeric coercion is zero.  A type mismatch may be diagnosed, but evaluation
still follows that numeric coercion. This makes `CUSTOM` unsuitable for
inventing a meaningful value for a missing field or for ordering arbitrary
text.

Built-in member functions include `enclosedByArea`, `existsOnLayer`, `fromTo`, `getField`, `customProperty`, `hasCustomProperty`, `hasComponentClass`, `hasExactNetclass`, `hasNetclass`, `inDiffPair`, `inNetChain`, `hasNetChain`, `inNetChainClass`, `insideArea`, `insideCourtyard`, `insideFrontCourtyard`, `insideBackCourtyard`, `intersectsArea`, `intersectsKeepout`, `intersectsCourtyard`, `intersectsFrontCourtyard`, `intersectsBackCourtyard`, `isBlindBuriedVia`, `isBlindVia`, `isBuriedVia`, `isCoupledDiffPair`, `isMicroVia`, `isPlated`, `isStackedVia`, `memberOfGroup`, `memberOfFootprint`, `memberOfSheet`, and `memberOfSheetOrChildren`.  They are invoked as members of `A`, `B`, or `AB` as appropriate.  Most are predicates; `getField` and `customProperty` return a value for comparison.  `insideArea(name)` is a deprecated compatibility spelling for `intersectsKeepout(name)`, not for `intersectsArea(name)`.  `insideCourtyard(footprint)`, `insideFrontCourtyard(footprint)`, and `insideBackCourtyard(footprint)` are respectively deprecated spellings for the corresponding `intersects...Courtyard` functions.

For a `CUSTOM` footprint expression, the functional contract is as follows.
Each name-taking argument accepts a single-quoted string; matching is
case-sensitive KiCad wildcard matching (`*` any sequence, `?` one character)
where the table says *pattern*. A missing item, board service, or required
argument makes a predicate false and a value function undefined/empty; it is
not a load error.

| Function | Result |
| --- | --- |
| `existsOnLayer(pattern)` | Whether the item exists on any board layer whose name matches `pattern`. |
| `isPlated()` | Whether the item is a plated through-hole pad or a via. |
| `memberOfFootprint(selector)` | For an item inside a footprint, whether its parent matches a reference pattern, or a library-link pattern containing `:`. A `${Class:name}` selector is valid here. |
| `memberOfSheet(pattern)` | Whether the parent footprint's sheet path matches `pattern`, after ignoring one trailing `/`. Root is empty or `/`. |
| `memberOfSheetOrChildren(pattern)` | Whether each slash-separated component of `pattern` matches the corresponding leading component of the parent footprint's sheet path. |
| `memberOfGroup(pattern)` | Whether the item or any ancestor group has a matching name. `memberOf` is its legacy alias. |
| `getField(name)` | The selected-variant value of named footprint field for a footprint; otherwise the empty value. |
| `customProperty(name)` / `hasCustomProperty(name)` | Respectively the custom-property value and whether the item or its parent footprint has that property. |
| `hasComponentClass(pattern)` | Whether the item/parent footprint's effective component class matches `pattern`. |
| `hasNetclass(pattern)` / `hasExactNetclass(name)` | Whether `pattern` wildcard-matches any constituent of the connected item's effective class / whether `name` exactly equals the complete comma-separated effective-class name. See [effective composite classes](Project%20File%20Format.md#effective-composite-classes). |
| `inDiffPair(pattern)` / `isCoupledDiffPair()` | Whether a connected item belongs to a recognized differential pair with matching base name / whether the tested pair is the two coupled nets. |
| `inNetChain(pattern)`, `hasNetChain()`, `inNetChainClass(pattern)` | Whether its connected net has a matching chain, any chain, or a chain in a matching class. |
| `fromTo(from, to)` | Whether a connected item belongs to the cached path between two `REFERENCE-PAD` endpoints. |
| `isMicroVia()`, `isBlindVia()`, `isBuriedVia()`, `isBlindBuriedVia()`, `isStackedVia()` | The corresponding via classification; false for a non-via. |
| `intersectsArea(pattern)` / `enclosedByArea(pattern)` | Whether the item intersects / is enclosed by a named rule area. |
| `intersectsKeepout(pattern)` | Whether it intersects a named keepout area. `insideArea` is the legacy alias. |
| `intersectsCourtyard(selector)`, `intersectsFrontCourtyard(selector)`, `intersectsBackCourtyard(selector)` | Whether the item's effective shape intersects a selected footprint's all/front/back courtyard. Selector `A` or `B` means the matching tested footprint; otherwise use the `memberOfFootprint` selector rules. The `inside...Courtyard` names are legacy aliases. |

For compatibility, a reader should recognise the older `memberOf` spelling as an alias of `memberOfGroup`.  The selector `${Class:name}` is a special component-class footprint selector, not an ordinary unresolved text variable.  Other unresolved `${...}` text-variable substitutions are invalid after board/project variable expansion.

### Constraint arity and compatibility details

The following constraints are single-item (unary): `annular_width`, `assertion`, `bridged_mask`, `disallow`, `hole_aspect_ratio`, `hole_size`, `length`, `net_chain_length`, `stub_length`, `return_path`, `microvia_stack_depth`, `solder_mask_expansion`, `solder_paste_abs_margin`, `solder_paste_rel_margin`, `skew`, `text_height`, `text_thickness`, `track_segment_length`, `via_count`, `via_dangling`, and `via_diameter`.

All other constraint types in this specification are pair-capable: `clearance`, `connection_width`, `courtyard_clearance`, `creepage`, `diff_pair_gap`, `diff_pair_uncoupled`, `edge_clearance`, `hole_clearance`, `hole_to_hole`, `min_resolved_spokes`, `physical_clearance`, `physical_hole_clearance`, `silk_clearance`, `solder_mask_sliver`, `thermal_relief_gap`, `thermal_spoke_width`, `track_angle`, `track_width`, and `zone_connection`.

`B` always denotes the second item. `AB` is a combined pair reference and requires a pair just as `B` does, although it is not itself a reference to `B`'s properties.  Therefore it is invalid in the first list, with three deliberate exceptions: `length`, `net_chain_length`, and `skew` permit `AB` while still rejecting explicit `B`.  An assertion rejects both `B` and `AB`.

Constraint and severity keywords are not freely quotable. `(severity "warning")` and `(constraint "clearance" ...)` are invalid. `disallow` item names and the `solid`, `thermal_reliefs`, and `none` values of `zone_connection` may be quoted or unquoted. A quoted layer value is always a layer name: `(layer "outer")` does not select outer copper layers; only bare `(layer outer)` does that.

Value text is made by concatenating the tokens inside `min`, `opt`, or `max` with their original separating whitespace. Thus whitespace is allowed between a number and its unit, and an implementation must not replace tabs, newlines, or multiple spaces with an assumed single space before evaluating. Parentheses in the value list become ordinary arithmetic grouping parentheses; parenthesized arithmetic is valid, while a list-like prefix expression is not.

The value evaluator is the numeric expression language, not an independent S-expression language. It accepts decimal digit-leading numbers, single-quoted strings, identifiers/properties/functions, parentheses, unary plus/minus, multiplication, division, addition, subtraction, comparisons, and Boolean operators. It does not accept a leading-decimal literal such as `.5`, exponent notation, or `%` in a value expression even though the outer file lexer recognises some of those number spellings.

The missing-unit diagnostic is an implementation quirk, not a complete dimensional type check. A lone unscaled number such as `0`, `1`, `(1)`, or `+1` is a fatal read error, not merely a warning. Parentheses only group, and unary plus preserves the same single numeric node. A negative literal such as `-1` is nevertheless accepted because unary minus introduces a synthetic zero-valued numeric node. Unscaled arithmetic expressions such as `2 * 3` and `1 + 1` are also accepted. `1mil + 1` is accepted as well. Its unscaled operand is not reliably converted to the preceding unit, so writers must give every dimensional operand an explicit unit and must not depend on this behaviour.

The evaluator also accepts expressions whose run-time result is not a number, including string literals, property references, function calls, comparisons, Boolean expressions, and `null`. The file reader does not reject these on final result type; where evaluation supplies no numeric result it retains the evaluator's default numeric value and general-unit tag. Comparisons and arithmetic with unlike unit categories are likewise accepted rather than statically rejected. For arithmetic, the stored numeric values are combined directly and the result is tagged using a simple operand-order heuristic; it is not dimensional analysis. A compatibility reader must retain and accept this syntax. A strict validator may issue diagnostics for it, but an editor must preserve the original expression instead of inventing a converted numeric value.

The supported unit spellings are lower-case `mil`, `mm`, `in`, `deg`, `fs`, and `ps`. These spellings are valid in conditions and assertions as well as in general-evaluator constraint values. `deg` is available to the general evaluator but not to unitless constraints. `fs` and `ps` are accepted only by `length`, `net_chain_length`, `stub_length`, and `skew`; other constraint types reject time units. `hole_aspect_ratio`, `microvia_stack_depth`, `track_angle`, `via_count`, `via_dangling`, `bridged_mask`, and `min_resolved_spokes` use a unitless evaluator and reject units. `solder_paste_rel_margin` is not unitless in this file reader: its lone numeric literals are subject to the same missing-unit failure as every other general-evaluator constraint, even though the intended meaning is relative. The current reader does not enforce a constraint-specific final dimension for general-evaluator constraints: lengths and `deg` can therefore be parsed in many places where they make no semantic sense. A clean-room reader seeking KiCad compatibility must accept those values; a strict semantic mode may report them, but must not silently reinterpret them.

Therefore a portable writer must not write a lone unscaled literal for any general-evaluator constraint, including `solder_paste_rel_margin`. It must not use the accepted negative-literal loophole to bypass that rule. There is no documented unit spelling that means a dimensionless relative paste ratio, and substituting a length, angle, or time unit changes neither this limitation nor the intended meaning. A strict writer that has a relative-margin value cannot encode it portably in the current language. It must preserve the original expression unchanged in a lossless or lenient mode, or refuse the write; it must not silently omit the constraint or replace it with `solder_paste_abs_margin`, which has different semantics.

`min_resolved_spokes` reads an unquoted numeric token and converts it by truncation toward zero. Quoted numbers are not accepted. A writer must use a non-negative decimal integer.

Quoted tokens within a `min`, `opt`, or `max` list are decoded by the outer lexer and contribute their decoded text without quotation marks to the expression. Consequently quoted fragments can form an expression, but writers should write one ordinary expression rather than rely on this token assembly. A comment line encountered while collecting a multi-line value contributes its physical line break before that comment is discarded; outside a value, a parenthesized list without a recognized keyword is not a valid clause.

The documented function signatures are: `existsOnLayer(name)`, `isPlated()`, `enclosedByArea(name)`, `intersectsArea(name)`, `intersectsKeepout(name)`, `intersectsCourtyard(footprint)`, `intersectsFrontCourtyard(footprint)`, `intersectsBackCourtyard(footprint)`, `isMicroVia()`, `isBlindVia()`, `isBuriedVia()`, `isBlindBuriedVia()`, `isStackedVia()`, `memberOfGroup(name)`, `memberOfFootprint(footprint)`, `memberOfSheet(path)`, `memberOfSheetOrChildren(path)`, `fromTo(from-pad, to-pad)`, `isCoupledDiffPair()`, `inDiffPair(name)`, `inNetChain(name)`, `hasNetChain()`, `inNetChainClass(name)`, `getField(name)`, `hasNetclass(name)`, `hasExactNetclass(name)`, `hasComponentClass(name)`, `customProperty(name)`, and `hasCustomProperty(name)`. Deprecated aliases stated above remain readable. The file parser checks a function name but does not statically enforce its argument count or argument type. It therefore accepts syntactically valid calls such as a numeric argument where a layer name is intended, and lets evaluation determine their result. Writers should use the documented arities and string-like argument kinds; a strict validator may diagnose deviations, but a compatibility reader must not reject them merely from static argument analysis.

`L` and `L.Layer` both denote the layer under test. `A`, `B`, and `AB` without a property are syntactically accepted item references but evaluate as undefined scalar values; comparisons such as `A == null` are therefore false, not a way to test object existence. A member function may be called on `A.Parent` or `B.Parent`; `Parent` is the only navigation member. Single-quoted expression strings end at the next single quote and have no escape syntax. Comparison chaining is not valid because comparisons are non-associative.

Before rule parsing, KiCad expands project text variables on every physical input line, including comment lines. Variable names are case-sensitive. An expansion result is not recursively expanded a second time. The built-in names available through the board/project resolver include `PROJECTNAME`, `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`, `CURRENT_TIME_LOCALE`, `VCSHASH`, `VCSSHORTHASH`, `VARIANTNAME`, `VARIANT`, and `VARIANT_DESC`, in addition to project-defined names. A comment line is then discarded by lexical processing, so an unresolved variable left in a comment does not make the file invalid. Any unresolved `${...}` in material that is parsed is an error, except `${Class:name}`, which is the component-class selector.

The component-class selector has special meaning only inside a single-quoted string argument of a footprint-selector function, such as `memberOfFootprint`, `intersectsCourtyard`, `intersectsFrontCourtyard`, or `intersectsBackCourtyard` (including their deprecated `inside...` aliases). In every other single-quoted string it is ordinary literal text: a comparison can match that literal text, and `getField` can request a field whose literal name contains it. Such uses are valid to read and are not selector expressions. It is not an unquoted expression operand: a comparison such as `A.ComponentClass == ${Class:Power}` is invalid because the expression lexer does not recognize the `$` token. A lossless reader without a project context may retain unresolved text, but must not claim that it validated or evaluated that rule.

The version integer does not select a different grammar in the current parser. Readers may accept any integer after `version` using the same vocabulary, and writers emit `2`.

## Required reader and writer behaviour

A strict reader must reject an absent version list, a non-list top-level token, unbalanced parentheses, an unterminated quoted string, an unknown top-level keyword, an unknown rule clause, a duplicate constraint type within one rule, a duplicate layer clause, a malformed severity, or a malformed constraint-specific form.

It must validate the syntax of a condition or assertion expression while reading.  It must also reject a condition that explicitly refers to `B` for a unary constraint.  It must retain numeric expression text or its evaluated typed value with units; do not reduce all values to an untyped floating-point number.  A compatibility reader must not add static function-argument or final-result type checks that current KiCad does not make.

A writer should produce UTF-8, `(version 2)` first, quoted user text, canonical current keywords, and one rule list per semantic rule.  Indentation, line wrapping, comments, and rule names do not affect evaluation.  A writer that does not preserve formatting should write a final newline.

When a reader is intended to round-trip a file, preserve comments and unrecognised future material only as opaque text.  Do not claim semantic support for it.  A semantic editor that changes a rule must either retain its unmodified opaque material exactly or refuse that edit.

## Minimal valid file

The smallest useful document is a version list and an empty rule set.  In compact notation it is `(version 2)`.  A typical conditional rule then consists of one rule name, one constraint, and one quoted condition, with no enclosing document list.

## KiCad 11 line width

KiCad 11 adds this vocabulary without a version bump. Current editor output uses `(version 2)`, and version-1 files are also readable. It adds `(constraint line_width (min D) (max D))`, where each present bound is a length. The reader accepts the older `text_thickness` spelling as an alias and resolves it as the same KiCad 11 constraint. Its receiver is the tested item `A`. The check covers text strokes, outlines of graphic shapes when they are not solid-filled, and enabled text-box borders. A text box may have both a border width and a text stroke width to check. The board-setup minimum applies to both silkscreen layers. An explicit custom rule can target other layers. Use the `line_width` severity and violation key in current output. The loaded graphic width, default minima and marker aliases are detailed in [Design Rule Checking](Design%20Rule%20Checking.md#line-width-in-kicad-11).

KiCad 10.0.0 accepts the `text_thickness` spelling with its text-only scope. A rename can preserve a custom rule’s exact effect only when graphic and border checks cannot affect the result. The [project format](Project%20File%20Format.md#kicad-11-project-and-local-state-changes) specifies the related settings migration. A constraint with a `test` expression that fails compilation is rejected by the current reader. The KiCad 11 `track_angle` parser treats a bare bound as degrees and also accepts explicitly dimensioned angle expressions. This applies to `min`, `opt` and `max`. A writer for the older grammar should express an equivalent bound in bare degrees.
