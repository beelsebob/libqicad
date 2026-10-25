# Feedback on `Symbol File Format.md`

kicad_rw implements the current symbol-library specification. It also
implements the matching schematic rules:
- `href` and `hide` in effects;
- style 1 as the normal body style, for cached bodies and placed symbols;
- hidden library text, legacy-form arcs, loose draw items and missing
  shape strokes in caches.

No questions remain open. What the review rounds settled is summarized
below.

## Open

None at present.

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
| Pin maps | A later `pin_map` of the same name replaces the earlier one's contents, in the earlier one's place. An association whose `map` names no pin map is kept. |
| Required pin members | Accepted as missing when read. Strict writing refuses a pin without `at`, `length`, `name` or `number`. |
| Missing shape stroke | Read as `(stroke (width 0.1524) (type default))`, in libraries and schematic caches. A writer emits that when a typed shape has none. |
| Legacy stacked-pin numbers | Respelled with the current escapes instead of refusing the upgrade. Before 20250901, `[1,2]` becomes the one-item list `[\[1\,2\]]`, which is still the single pin `[1,2]`. Between 20250901 and 20260621, a backslash in a stacked number is doubled. |
| `private` | Accepted on shapes, text and text boxes at every version. It is invalid on pins. `private` fields are accepted at every read version; 20241209 only gates writer output. |
| Presence booleans | `(show_name)`, `(do_not_autoplace)`, `(bold)` and `(italic)` mean yes. They are written as `yes`/`no`. |
| Bold thickness | Before 20260826, the stored value is rounded to a whole internal unit, then divided by 1.6. The result is rounded to the nearest unit (an exact half away from zero), with a minimum of two units. |
| Root-level draw items | Moved into `NAME_1_1` on read, in libraries and schematic caches. The body is created when missing. |
| Body styles | Style 1 is normal and 2 is De Morgan, for cached bodies and placed symbols. Before 20250827, `(body_styles demorgan)` is added only when a style-2 body exists. |
| Derived symbols | The fields, the four assembly flags, associations, pin maps and embedded resources are typed and written back. Other members are kept verbatim. |
| Line endings, `href`, text angles, checksums, `host`, `{slash}`, names | As specified: see the README's symbol-library notes. |

---

Tested against the hand-written fixture `tests/data/full.kicad_sym` and the
cases in `tests/test_symbol_library.cpp`. Not yet tested against real KiCad
files.
