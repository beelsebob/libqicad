# Feedback on `Design Rules File Format.md`

There are no open questions. kicad_rw implements the current specification,
including the fifth-round answers:

- **`${Class:name}` in other strings.** It has its selector meaning only in a
  single-quoted argument of `memberOfFootprint` or a courtyard function
  (including the deprecated `inside...` spellings). In any other string it is
  ordinary literal text: valid, not reported, and not treated as a text
  variable. Outside a string, `$` is still a syntax error.
- **Relative paste margins.** `solder_paste_rel_margin` cannot be encoded
  portably, so a value written without a unit is handled as follows:
  - Strict writing refuses it, with an explanation.
  - Lenient writing keeps the original expression unchanged.
  - The constraint is never omitted or replaced by `solder_paste_abs_margin`.

---

Tested against hand-written fixtures in `tests/data/full.kicad_dru` and the cases
in `tests/test_custom_rules.cpp`. Not yet tested against real KiCad files.
