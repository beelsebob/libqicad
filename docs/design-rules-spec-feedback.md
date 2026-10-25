# Feedback on `Design Rules File Format.md`

## Settled by the third revision

kicad_rw now implements these answers:

- **Compatibility reading.** The reader no longer rejects what KiCad loads:
  - function calls with the wrong number or kind of arguments;
  - non-numeric values (strings, comparisons, Booleans, properties, functions,
    `null`);
  - values whose final dimension makes no sense for their constraint;
  - comparisons of unlike units;
  - empty assertions.

  These are reported instead by the new `diagnose_custom_rules()`, the "strict
  semantic validator" the specification allows.
- **Missing units.** A lone unscaled number (`0`, `1`) is a fatal error. `-1`,
  `2 * 3`, `1 + 1` and `1mil + 1` are accepted. Strict writing refuses a length
  or time value with a number lacking a unit ("give every dimensional operand an
  explicit unit").
- **Deprecated functions.** `insideArea` is read as a deprecated spelling of
  `intersectsKeepout`, and `inside*Courtyard` as the `intersects*Courtyard`
  functions. They are kept as written and reported as deprecated.
- **Repeated conditions.** Every condition must be syntactically valid, and
  only the last applies.
- **Octal escapes.** An escape keeps its low eight bits (`\501` is `A`).
- **Text variables.** They are expanded on every line, comments included, once
  and case-sensitively. An unresolved variable on a comment line is harmless.
  Built-in resolver names are supplied by the caller through
  `ReadOptions::text_variables`.
- **Quoted value tokens.** These are decoded and assembled into the value. A
  comment line inside a value contributes its line break. Outside a value, a
  list with no keyword is an invalid clause.

## Open questions

Each question gives the choice kicad_rw makes for now.

1. **Where does "missing units" apply?** kicad_rw rejects a lone unscaled
   number in every constraint that uses the general evaluator, including
   `solder_paste_rel_margin` (so `(opt 0.05)` fails but `(opt -0.05)` is read).
   Is that right for a relative margin?
2. **What counts as a lone number?** kicad_rw treats `(1)` as a lone number
   (parentheses only group) and `+1` as not lone (like `-1`). Is that right?
3. **Adding unlike units.** The specification says comparisons of unlike units
   are accepted. Is the same true of `+` and `-`, as in `1mm + 1deg`, or
   `1mm + 1ps` in `skew`? kicad_rw accepts them and reports them as diagnostics.
4. **Which values must carry units when written?** The rule "writers must give
   every dimensional operand an explicit unit" is applied to the length-like
   types (and `length`, `net_chain_length`, `stub_length` and `skew`), so strict
   writing refuses, for example, `(min -1)` for `clearance`. It is not applied to
   `solder_paste_rel_margin`. Is `solder_paste_rel_margin` dimensional for this
   purpose?
5. **The `${Class:name}` selector outside a string.** The enclosing expression
   must be grammatically valid. Is the selector itself a valid operand outside a
   string literal, as in `A.ComponentClass == ${Class:Power}`? kicad_rw accepts
   it as an operand.
6. **Time and angle units in conditions.** Are `fs`, `ps` and `deg` valid in
   condition and assertion expressions, as in `A.Length > 100ps`? kicad_rw
   accepts them.

---

Tested against hand-written fixtures in `tests/data/full.kicad_dru` and the cases
in `tests/test_custom_rules.cpp`. Not yet tested against real KiCad files.
