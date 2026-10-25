# Feedback on the library table specifications

Covers `Library Table File Format.md`, `Footprint Library Table Format.md`
and `Symbol Library Table Format.md`. kicad_rw implements the current
versions of all three, including the answers to both rounds of
questions.

## Open

None at present.

## Settled

| Question | Implementation |
| --- | --- |
| Version placement | It must be the root's first child and appear at most once. A version anywhere else, a second one, or one without a single value is a syntax error. |
| Version value | An optionally signed decimal integer that fits in 64 bits, quoted or not. Any other single value is accepted with no typed version. |
| List heads | Must be unquoted atoms. Values may be quoted or not. |
| Flags | `hidden` and `disabled` take no value. |
| Byte-order mark | One leading mark is ignored on read and never written. |
| Non-canonical nicknames | Empty nicknames and nicknames containing a colon are read in both modes. Strict validation and writing refuse them. |
| Footprint type spelling | The writer canonicalizes only `KiCad` and `Table`, matched case-insensitively. Every other type keeps its spelling. |
| URI slashes | The writer replaces backslashes with forward slashes in every URI. |
| Option names | A `\|` in a name is escaped like one in a value. Empty names, names starting with ASCII whitespace, and names containing `=` are refused. |
| Option backslashes | Any entry except the last whose name or value ends in a backslash is refused. |
| Whitespace-only option segments | They are skipped, like empty segments. |
| `${}` and literal `${` | `${}` is literal text, and there is no escape for a literal `${`. |
| Process environment | It is consulted only when the application opts in through `LibraryTableResolveOptions::use_environment`, which is off by default. |
| Nested tables: rows passed on | A disabled nested table contributes nothing. Any other contributes all its rows, disabled ones included, so a disabled row masks a library with the same nickname. A hidden nested table marks its rows hidden. |
| Nested tables: errors | A nested table must have the same kind as the table that includes it. A nested table that cannot be read, or whose URI has an unresolved variable, fails strict resolution. Lenient resolution reports a diagnostic, and that table contributes nothing. |
| Project override position | The project row takes the masked global row's position. |
| Newer versions | Overwriting a table with a newer typed version needs `allow_version_downgrade`. |
