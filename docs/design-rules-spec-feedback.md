# Feedback on `Design Rules File Format.md`

kicad_rw implements the specification as written. The points below are not
settled by it; each one lists the choice kicad_rw makes for now, so the answer
may change behaviour in the place named.

## Rules and conditions

1. **Which constraints test a single item?** The specification says a
   condition naming `B` is invalid for a unary constraint, but does not say
   which constraint types are unary. kicad_rw currently refuses `B` only with:
   `annular_width`, `hole_size`, `hole_aspect_ratio`, `length`,
   `net_chain_length`, `stub_length`, `microvia_stack_depth`,
   `solder_mask_expansion`, `solder_paste_abs_margin`, `solder_paste_rel_margin`,
   `text_height`, `text_thickness`, `track_width`, `track_segment_length`,
   `via_count`, `via_diameter`, `via_dangling` (and in assertions). It does not
   check `connection_width`, `diff_pair_gap`, `diff_pair_uncoupled`, `disallow`,
   `min_resolved_spokes`, `return_path`, `skew`, `thermal_relief_gap`,
   `thermal_spoke_width`, `track_angle`, `zone_connection` or `bridged_mask`.
   Please give the classification for every type. Does `AB` count as naming `B`
   (kicad_rw assumes it does)?
2. **More than one `condition` in a rule.** The limits are stated for `layer`
   and `severity` only. Is a second condition valid, and if so what does it mean
   (both must hold, or the last one wins)? kicad_rw rejects it.
3. **Quoted keywords.** Are `(severity "warning")`, `(constraint "clearance" ...)`
   and `(constraint zone_connection "solid")` the same as the unquoted forms?
   kicad_rw accepts them. Is `(layer "outer")` the `outer` selector or a layer
   named `outer`? kicad_rw treats a quoted `outer`/`inner` as a layer name.
4. **Empty forms.** Is a numeric constraint with no value clauses, e.g.
   `(constraint clearance)`, valid? (accepted.) Is an empty assertion valid?
   (rejected.) Is an empty rule name valid? (accepted.) Are repeated `disallow`
   item kinds valid? (accepted.)

## Value expressions

5. **Several atoms in a value list.** "The value text is collected from the
   entire nested value list": for `(min 1.5mm + 2mm)`, how are the atoms joined
   (kicad_rw joins them with one space)? Is whitespace allowed between a number
   and its unit, as in `1 mm` (accepted)? Can a value list contain a nested list
   (rejected)?
6. **Dimensions.** What unit does a plain number have in a length constraint
   (the example `-1` for `clearance`)? Is `1mm + 1` valid (rejected: `+`, `-`
   and `%` need matching dimensions)? Is `(min 1mm) (max 2)` "compatible"
   (accepted)? Must a final value be a length or plain number, so that
   `1mm * 1mm` is invalid (kicad_rw requires this)? Do the unitless types
   (`hole_aspect_ratio`, `microvia_stack_depth`, `track_angle`, `via_count`)
   reject lengths (kicad_rw rejects them)? Is `solder_paste_rel_margin` unitless
   (not checked)?
7. **Units.** Are `mm`, `mil` and `in` the complete set (for example, are there
   angle units for `track_angle` or time units for `length`/`skew`)? Are unit
   names case-sensitive (kicad_rw accepts lower case only)?
8. **Value grammar.** Is a value expression the arithmetic subset only
   (numbers, units, parentheses, unary `+`/`-`, `*`, `/`, `%`, `+`, `-`), or the
   whole condition language? kicad_rw accepts the arithmetic subset and
   `${...}` text variables.
9. **`min_resolved_spokes` numbers.** How is a non-integer such as `2.7`
   converted (kicad_rw truncates towards zero)? Is a quoted number accepted
   (rejected)?

## Condition and assertion language

10. **Function names.** Is the list of member functions complete? kicad_rw
    rejects any other function name. What arguments does each take (kicad_rw
    accepts any number of expressions)?
11. **Variables.** Can `L` be used on its own (`L == 'F.Cu'`) and with members
    (both accepted)? Can `A`, `B` or `AB` be used without a member, e.g.
    `A == null` (rejected)? Can a function be called on `A.Parent` (accepted)?
    Are `true`/`false` literals (rejected), and is `null` case-insensitive like
    other names (accepted)?
12. **String literals.** Do single-quoted strings have escapes, e.g. for a
    single quote inside a net name? kicad_rw has none: a string ends at the next
    `'`.
13. **Comparisons.** Can comparisons be chained (`a < b < c`)? kicad_rw accepts
    them as left-associative.
14. **Text variables.** Where can `${...}` appear: anywhere in the expression
    text before parsing, or only inside string literals? kicad_rw accepts it
    inside strings and as an operand, and cannot tell whether a variable will
    resolve, so it does not reject "unresolved" variables.

## Lexical details

15. **Escapes.** Is an octal escape above `\377` an error (kicad_rw rejects
    it)? Can a quoted atom be followed directly by an atom character, as in
    `"a"b` (rejected)? Is a raw line break inside a quoted atom an error for
    readers (rejected)?
16. **Versions.** Does any version other than 2 (for example 1) change how a
    file is read? kicad_rw reads every integer version with the same
    vocabulary and writes 2.

---

Tested against hand-written fixtures in `tests/data/full.kicad_dru` and the cases
in `tests/test_custom_rules.cpp`. Not yet tested against real KiCad files.
