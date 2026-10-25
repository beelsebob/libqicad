# Feedback on `Design Rules File Format.md`

## Settled by the fourth revision

kicad_rw now implements these answers:

- **Lone numbers.** `(1)` and `+1` are lone unscaled numbers and fail to read,
  like `0`. Only unary minus avoids the error, as in `-1`.
- **`solder_paste_rel_margin`.** It follows the general evaluator: `(opt 0.05)`
  fails, and `(opt -0.05)` is read through the unary-minus quirk.
- **Unlike units.** Arithmetic with unlike units, like comparisons, is
  accepted. It is reported only by `diagnose_custom_rules()`.
- **Writing values.** Strict writing refuses any general-evaluator value
  (relative margin included) that has a number without a unit. That rules out
  lone numbers and the `-1` loophole.
- **`${Class:name}` placement.** The selector is not an expression operand. The
  expression lexer has no `$`, so `$` outside a string is a syntax error, and
  `A.ComponentClass == ${Class:Power}` is rejected.
- **Units in conditions.** All six unit spellings are valid in conditions and
  assertions. The time-unit restriction applies only to constraint values.

## Open questions

1. **A `${Class:name}` selector in another string.** The selector "must occur
   inside a single-quoted string argument of a footprint-selector function".
   Elsewhere, as in `A.Reference == '${Class:Power}'` or
   `A.getField('${Class:X}')`, is it a read error, or just literal text that
   matches nothing? kicad_rw reads it and reports it as a diagnostic, since the
   lexer sees an ordinary string.
2. **Writing a relative paste margin.** With the rule above, a strict writer
   has no form for `solder_paste_rel_margin` that is both portable and
   meaningful. A plain ratio is refused (`0.05` fails to read; `-0.05` relies on
   the loophole), and no unit means "relative". Is there a recommended portable
   spelling? If not, should writers omit the constraint and use another
   mechanism? kicad_rw refuses to write it strictly and writes it unchanged when
   writing leniently.

---

Tested against hand-written fixtures in `tests/data/full.kicad_dru` and the cases
in `tests/test_custom_rules.cpp`. Not yet tested against real KiCad files.
