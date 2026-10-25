# Feedback on `Symbol File Format.md`

kicad_rw implements the current symbol-library specification. It also
implements the matching schematic rules:
- `href` and `hide` in effects;
- style 1 as the normal body style, for cached bodies and placed symbols;
- hidden library text and legacy-form arcs in caches.

The questions below remain open. Each says what kicad_rw does meanwhile.
What earlier rounds settled is summarized at the end.

## Open

1. **The historical default stroke.** A tolerant reader accepts a shape
   without `stroke` "using the historical default stroke", and a strict
   writer must emit an explicit one. What is that default (width, and
   `type`)?
   *Meanwhile:* the stroke is left absent on read. Strict writing refuses the
   shape, as for a pin missing a required member. Lenient writing omits it.
2. **Upgrading a literal `[...]` pin number.** Before 20250901 a number such
   as `[1,2]` is a literal string. Does the current format have an exact
   spelling for it? Likewise for a 20250901–20260621 stacked number
   containing a backslash. If neither has one, is refusing the upgrade right?
   *Meanwhile:* both are recorded as upgrade blockers, so writing fails with
   `ConversionRefused`.
3. **Root-level draw items in schematic caches.** In a library they move into
   `NAME_1_1`. Does the same rule apply to a symbol cached in a schematic's
   `lib_symbols`?
   *Meanwhile:* in a cache they are kept verbatim, in place.
4. **Position of a replaced `pin_map`.** When a later list replaces an
   earlier one of the same name, where does the survivor stand among the
   other maps?
   *Meanwhile:* at the later list's position. The earlier list is removed.
5. **`private` fields before 20241209.** Must a reader reject `private` on a
   field in an older file?
   *Meanwhile:* it is accepted at every version.

## Settled

| Question | Implementation |
| --- | --- |
| Hidden library text | At every version, in libraries and caches, it stays a hidden `text` primitive in place. No field is made, and a `property` inside a body is invalid. |
| Text with `uuid`, `locked`, `exclude_from_sim`, `fields_autoplaced` or fields | The whole `text` list is kept verbatim. |
| Bare `hide` in text effects | Means hidden, at every version. |
| Legacy arcs | Coordinates are rounded to 1e-6 mm, and the radius is \|CE\|. The sweep is counter-clockwise from E to S, or from S to E when that exceeds 180°; at exactly 180° it stays E to S. The midpoint is rounded to 1e-6 mm. `start` and `end` are written rounded. Radii are not compared. |
| Degenerate legacy arcs | Conversion is refused, with the arc kept verbatim and writing blocked, when C, S or E is missing, C equals S or E, or S and E share a radial direction. |
| Legacy arcs in caches | Selected by the legacy radius form, whatever the schematic version. |
| Stacked pin numbers | Opaque when read: malformed notation is kept, not rejected. |
| Overbars | Before 20210606, the state machine is applied to library text, pin names, pin numbers and the Value field only. Text boxes, alternate names and other fields are left alone. |
| Literal `~` | Before 20250318, a field value, pin name or pin number of `~` becomes empty. |
| Field `id` | Ignored at every version, never written. |
| Pin maps | A later `pin_map` of the same name replaces the earlier one. An association whose `map` names no pin map is kept. |
| Required pin members and strokes | Accepted as missing when read. Strict writing refuses them (see 1). |
| `private` | Accepted on shapes, text and text boxes at every version. It is invalid on pins. |
| Presence booleans | `(show_name)`, `(do_not_autoplace)`, `(bold)` and `(italic)` mean yes. They are written as `yes`/`no`. |
| Bold thickness | Before 20260826, the stored value is rounded to a whole internal unit, then divided by 1.6. The result is rounded to the nearest unit (an exact half away from zero), with a minimum of two units. |
| Root-level draw items | Moved into `NAME_1_1` on read, which is created when missing. |
| Body styles | Style 1 is normal and 2 is De Morgan, for cached bodies and placed symbols. Before 20250827, `(body_styles demorgan)` is added only when a style-2 body exists. |
| Derived symbols | The fields, the four assembly flags, associations, pin maps and embedded resources are typed and written back. Other members are kept verbatim. |
| Line endings, `href`, text angles, checksums, `host`, `{slash}`, names | As specified: see the README's symbol-library notes. |

---

Tested against the hand-written fixture `tests/data/full.kicad_sym` and the
cases in `tests/test_symbol_library.cpp`. Not yet tested against real KiCad
files.
