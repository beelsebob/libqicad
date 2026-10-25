# Feedback on `Design Rules File Format.md`

## Settled by the second revision

kicad_rw now implements these answers:

- The arity table: single-item and pair-capable types, `AB` allowed only for
  `length`, `net_chain_length` and `skew`, and assertions refusing `B` and `AB`.
  (`track_width` is pair-capable; the first round had wrongly guessed otherwise.)
- Repeated `condition` clauses are accepted and the last one applies. The empty
  rule name, repeated `disallow` kinds and empty numeric constraints are valid.
- Constraint and severity keywords must be unquoted. `disallow` kinds and
  `zone_connection` values may be quoted. A quoted layer is always a name.
- Value text keeps its original whitespace. Nested lists in a value are
  grouping parentheses.
- Values use the numeric expression language: digit-leading decimals, no
  exponent, no `%`, and units `mm mil in deg fs ps` in lower case. Time units
  are allowed for `length`, `net_chain_length`, `stub_length` and `skew`.
  Unitless types refuse every unit. A lone number in a dimensional type is
  "missing units". A bare number inside a larger expression is accepted, and
  strict writing refuses it.
- `min_resolved_spokes` truncates toward zero and refuses quoted numbers.
- The function registry and arities, `L`/`L.Layer`, bare `A`/`B`/`AB`,
  functions on `A.Parent`/`B.Parent`, no string escapes, no `true`/`false`,
  case-insensitive `null`, and non-associative comparisons.
- Text variables are expanded before parsing (`ReadOptions::text_variables`).
  Without a project context, a rule that uses a variable is kept unvalidated.
- Octal escapes are reduced to one byte, a raw line break leaves the quoted
  atom unterminated, and `"a"b` is an error.
- Any integer version is read with the same vocabulary.

## Open questions

Each question gives the choice kicad_rw makes for now.

1. **`inside*` functions.** The list of built-in functions includes
   `insideArea`, `insideCourtyard`, `insideFrontCourtyard` and
   `insideBackCourtyard`, but the registry ("recognises only these signatures")
   does not. Are they valid, and if so, are they aliases (of what?) taking one
   argument? kicad_rw accepts them with one argument.
2. **Argument checks.** Beyond the argument count, which calls "cannot satisfy
   their function"? For example, is `A.existsOnLayer(1)` or
   `A.memberOfGroup(null)` invalid? kicad_rw checks the count only.
3. **"Missing units".** Is the diagnosis for a lone number in a dimensional
   constraint an error, so that the file does not load, or a warning? Does it
   also apply to `0` and to a signed literal such as `-1`? kicad_rw rejects all
   three.
4. **Expressions without units.** Is an expression made only of bare numbers,
   such as `2 * 3` or `1 + 1`, accepted in a dimensional constraint (it has no
   unit to infer from)? kicad_rw rejects it as a plain number. And for
   `1mil + 1`, which unit does the bare `1` take? kicad_rw accepts the
   expression but leaves its value undetermined.
5. **Non-numeric values.** A value expression may syntactically contain strings,
   comparisons, Boolean operators, properties, functions and `null`. kicad_rw
   rejects a value whose result is not a number of known dimension, for example
   `(min "'1mm'")`, `(min "1mm < 2mm")` or `(min A.Width)`. Is that right?
6. **`solder_paste_rel_margin`.** Which final dimension is appropriate? kicad_rw
   accepts a plain number or a length, and rejects a time or an angle.
7. **`deg` in constraint values.** No constraint type in this file is angular,
   so kicad_rw rejects `deg` in every constraint value. Is there a constraint
   that accepts it?
8. **Numbers in conditions.** Do `.5` and exponent notation, invalid in values,
   also fail in conditions and assertions? kicad_rw rejects them in both.
   Should a condition comparing literals of different dimensions, such as
   `1mm < 1ps`, be rejected? (kicad_rw rejects it.)
9. **Text-variable expansion details.** Are comment lines expanded? kicad_rw
   does not expand them and does not report unresolved variables in them. Are
   variable names case-sensitive (kicad_rw: yes)? Is an expanded value expanded
   again (kicad_rw: no)? Are there built-in variables besides the project's
   own, such as a project name?
10. **`${Class:name}`.** Where may the selector appear: only inside string
    arguments such as `A.memberOfFootprint('${Class:Power}')`, or anywhere?
    kicad_rw accepts it anywhere and never expands it.
11. **Repeated conditions.** Must an earlier, superseded condition still be
    valid? kicad_rw validates every condition. It keeps only the last one, so a
    superseded condition is not written back.
12. **Octal escapes.** Does "converts an octal escape to one byte" mean keeping
    the low eight bits, so that `\501` is `A` (0x41)? kicad_rw does that.
13. **Value lists.** Are quoted tokens in a value list decoded and their quotes
    dropped, so that `(min "1mm" + "2mm")` is `1mm + 2mm`? kicad_rw does that.
    A comment line inside a value list counts as its line break. Outside
    values, a list with no keyword is rejected (as an unknown clause or
    top-level form).
14. **Empty assertion.** Is `(constraint assertion "")` valid? kicad_rw rejects
    it.

---

Tested against hand-written fixtures in `tests/data/full.kicad_dru` and the cases
in `tests/test_custom_rules.cpp`. Not yet tested against real KiCad files.
