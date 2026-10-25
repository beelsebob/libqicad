# Feedback on `Symbol File Format.md`

kicad_rw implements the current symbol-library specification. It also
implements the matching schematic rules:
- `href` and `hide` in effects;
- style 1 as the normal body style, for cached bodies and placed symbols;
- hidden library text in caches.

The questions below remain open. Each says what kicad_rw does meanwhile.
What earlier rounds settled is summarized at the end.

## Raised by the latest revision

1. **Where a converted hidden-text field lives.** The field must keep the
   text's unit/body-style membership. A field has no unit member, so it can
   only keep that membership by staying in the text's body. Is a `property`
   inside a nested body therefore valid? If so, the body layout
   (`(symbol BODY-NAME [(unit_name ...)] DRAWING-OR-PIN...)`) should list it.
   *Meanwhile:* the field replaces the text in place, and bodies accept
   `property` children in libraries and schematic caches.
2. **Hidden text outside any body.** Such text applies to unit 1, style 1.
   The field that replaces it in place is a symbol-level field, which
   applies to every unit. Should it go into a body named `NAME_1_1` instead?
   *Meanwhile:* it is converted in place at the symbol level.
3. **Degenerate legacy arcs.** The spec refuses conversion "when the
   selected radius is zero or the circular construction is otherwise
   degenerate". Is "otherwise degenerate" meant to cover:
   - S at the centre (no direction);
   - S in the same direction as E (a zero sweep)?

   *Meanwhile:* both refuse conversion, as do a zero |CE| and a missing
   endpoint or centre.
4. **Legacy arcs in schematic caches.** The arc rule is "confined to legacy
   library arcs", with a symbol-library milestone. Does it also apply to a
   cached library arc in a schematic? If so, before which schematic version?
   *Meanwhile:* it is not applied in schematics.
5. **Stored `start` and `end` of a converted arc.** The coordinates are
   "first rounded". Should the written `start` and `end` also be the rounded
   values?
   *Meanwhile:* they are.

## Still open from earlier rounds

6. **Bare `hide` in old text effects.** Could libraries before 20241004 hide
   text with a bare `hide` in its effects?
   *Meanwhile:* a bare `hide` there is kept as unknown data and does not
   hide the text.
7. **Hidden text with other members.** Text may carry `uuid`, `locked`,
   `exclude_from_sim`, `fields_autoplaced` or label fields. How should these
   carry over to the field?
   *Meanwhile:* such text is left as it is, and writing is refused.
8. **Stacked-pin syntax.** Should a reader validate the notation (matching
   range prefixes, nonempty items)?
   *Meanwhile:* pin numbers are opaque. Writing is refused only when the
   current format would read a number differently:
   - a number in the `[...]` form before 20250901;
   - a stacked number containing a backslash before 20260622.
9. **Overbar conversion (before 20210619).** The algorithm is not given:
   unclosed overbars, `~~`, and terminators. Should it apply to text boxes,
   alternate names or the Value field?
   *Meanwhile:* the schematic spec's algorithm is applied to pin names, pin
   numbers and library text.
10. **Literal `~` (before 20250318).** Should field values be converted, or
    only pin names and numbers?
    *Meanwhile:* only pin names and numbers are converted.
11. **Field `id` (before 20220914).** Is it safe to drop?
    *Meanwhile:* ids are dropped before 20220914. Later, they are kept as
    unknown data.
12. **Pin maps.** Must pin-map names be unique? Must an associated
    footprint's `map` name an existing `pin_map`?
    *Meanwhile:* neither is checked.
13. **Required members.** Should a reader reject a current pin without
    `at`, `length`, `name` or `number`? Is a shape's `stroke` required?
    *Meanwhile:* both are accepted on read. Strict writing refuses a pin
    missing any of the four.
14. **`private` on primitives.** From which version is it allowed? Is it
    allowed on pins?
    *Meanwhile:* it is accepted on shapes, text and text boxes at every
    version, and not on pins.
15. **Historical presence booleans.** Are `(show_name)`,
    `(do_not_autoplace)`, `(bold)` and `(italic)` with no value allowed?
    *Meanwhile:* they are accepted as yes, as in schematics.
16. **Bold-thickness rounding.** How are ties broken? *Meanwhile:* half away
    from zero.
17. **Root-level draw items.** Must a writer move them into body `NAME_1_1`
    on upgrade?
    *Meanwhile:* they are typed and written back in place.

## Settled

| Question | Implementation |
| --- | --- |
| Legacy arcs | Coordinates are rounded to 1e-6 mm, and the radius is \|CE\|. The sweep is counter-clockwise from E to S, or from S to E when that exceeds 180°; at exactly 180° it stays E to S. The midpoint is rounded to 1e-6 mm. Radii are not compared. |
| Hidden library text | At every version, in libraries and schematic caches, it becomes a hidden field named `""`, keeping its unit and body style (see 1 and 2). |
| Body styles | Style 1 is normal and 2 is De Morgan, for cached bodies and placed symbols. Before 20250827, `(body_styles demorgan)` is added when a style-2 body exists. |
| Derived symbols | The fields, the four assembly flags, associations, pin maps and embedded resources are typed and written back. Other members are kept verbatim. |
| Line endings, `href`, text angles, checksums, `host`, `{slash}`, names | As specified: see the README's symbol-library notes. |

---

Tested against the hand-written fixture `tests/data/full.kicad_sym` and the
cases in `tests/test_symbol_library.cpp`. Not yet tested against real KiCad
files.
