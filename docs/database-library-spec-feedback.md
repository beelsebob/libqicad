# Feedback on the database library specification

Covers `Database Library File Format.md`. kicad_rw implements schema version 1
and reads version 0, including the answers to both rounds of questions.

## Open

None at present.

## Settled

| Question | Implementation |
| --- | --- |
| Missing `meta` or `meta.version` | A strict-read error (MissingRequiredField), as is a version that is not an integer or is negative. There is no implicit version 0 or 1. Lenient reading reports it and reads the descriptor as version 1. |
| `libraries` type | A `libraries` that is not an array is rejected. |
| Newer versions | Read in both modes, with all material kept, and marked (`is_newer_version()`, plus a diagnostic in lenient mode). Writing refuses it (UnsupportedVersion) unless `allow_version_downgrade`, and then only when provably lossless. |
| Proving a downgrade lossless | Every member must be one version 1 defines, with a version-1 value type. Any member this library does not interpret refuses the downgrade (ConversionRefused). That covers the root, `meta`, `source`, `cache`, a table mapping, `properties` and a field mapping, including a member lenient reading kept because of its type. No meaning is inferred from a member's spelling. Formatting, member order and comments are not preserved. |
| Version-0 migration | Records are processed in fields order, and the last `ki_description` or `ki_fp_filters` record wins, even over a property already present. Every record stays in place as an ordinary field mapping, is applied, and is written in version-1 output. |
| Negative values | `timeout_seconds` has no range. Strict writing refuses negative cache values. |
| Duplicate sub-library names | Two tables sharing a nonempty name (exact comparison) are refused by strict reading (DuplicateEntry). Lenient reading keeps them and reports each repeat. `database_mapping_problems()` also lists them. Empty names are reported as empty, not as duplicates. |
| List separators | Items are split on `;`, tab, CR and LF. Empty items are dropped, and spaces are not trimmed. |
| `${CWD}` | The lexically normalized absolute directory of the descriptor, with no trailing separator. `resolved_connection_string()` refuses a relative descriptor path (InvalidArgument), because the caller must resolve it first. |
| Symbol identity | The sub-library name, `/` and the sanitized key (`database_symbol_name()`). Sanitization (`sanitize_database_key()`) replaces each `<`, `>`, `"`, backslash, colon, tab, LF and CR with one `_`. With `globally_unique_keys`, the name is the same sanitized key without the prefix: sanitizing does not depend on that setting. |
| Comments | `//` and `/* */` comments are accepted on reading. The writer emits strict JSON. |
| Password on save | A password already in the file is kept and written back. `WriteOptions::omit_database_password` removes it. No credential store is read. |
| Empty `properties` and `fields` | Either is allowed. This writer always emits both. |

## Out of scope

Connecting to the database, boolean-like value interpretation, pin-map JSON
in the `pins` column, and checks that named columns exist. These need the
database, not the descriptor.
