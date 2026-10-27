# KiCad File-Format Conventions

## Purpose and precedence

This is the shared reference for rules that recur across KiCad file formats.
It does not replace a format's own specification. When this document and a
format document differ, the format document wins: it selects its lexical
profile, coordinate frame, required members, version range, and conversion
rules.

In particular, do not assume that a rule applies merely because two formats
look alike. A board, schematic, symbol library, worksheet, footprint, project
settings document, and database descriptor have deliberately different
histories and compatibility obligations.

## Conformance vocabulary

These terms have the same meaning throughout this documentation:

| Term | Meaning |
| --- | --- |
| Reader | Parses stored data into an in-memory representation. |
| Strict reader | Rejects malformed structure and known members with invalid values required by the selected format profile. It does not reject unknown extension data solely for being unknown. |
| Lenient reader | Retains malformed or unsupported material when possible, reports it, and does not execute or reinterpret it. |
| Lossless editor | Retains unknown material at its original parent and writes it back unless the user explicitly requests a lossy normalization. |
| Canonical writer | Emits the current, documented spelling and ordering conventions for a declared target version. It need not preserve whitespace, comments, or object-member order unless the format says those are semantic. |
| Normalizing writer | Rewrites accepted legacy representations into the target format. It may do so only when the relevant format specifies a conversion. |
| Downgrade | Writing a target version older than the effective version of the parsed document or any of its versioned embedded content. It requires explicit caller authorization. |

“Preserve” means retain the original parsed representation, including its
placement in the containing object or S-expression list. It does not mean
guess a typed interpretation, move the data to a different parent, or rewrite
it under a newer version number.

## Version-control-friendly writing

KiCad-native documents are intended to work well in line-oriented version
control. A writer must therefore make the smallest practical textual change,
not merely produce an equivalent document. This policy applies to ordinary
saves and lossless edits. A requested canonical rewrite, format upgrade,
explicit reformat, or downgrade may necessarily change more.

For an existing document, a version-control-friendly writer should:

- retain its newline convention, indentation style, and final-newline state;
- retain comments, blank lines, and ordinary whitespace near unchanged
  material whenever the format parser retains them;
- retain the original order of JSON object members, S-expression child lists,
  fields, mappings, and all semantic arrays;
- retain the original lexical spelling of an unchanged scalar where possible,
  including quoting, numeric precision, escapes, and a legacy spelling that
  remains valid at the selected target version;
- emit edits at the narrowest enclosing object or list, leaving unrelated
  serialized regions byte-for-byte unchanged where practical;
- leave unknown data in its original position relative to known siblings; and
- insert a new member adjacent to the related existing members using the
  document's local layout. If no local placement exists, use the owning
  format's canonical order.

A writer should never sort a user-maintained list, mapping, or object merely
to obtain deterministic output. Determinism for newly created documents is
still valuable: use the canonical order stated by the owning format, stable
indentation, and a stable line-ending policy.

When a full parse-and-reserialize implementation cannot retain lexical tokens,
it should at least preserve semantic ordering, comments where supported,
unknown-data placement, the existing format version where safe, and the
document's newline convention. It should offer an explicit formatting or
normalization operation rather than silently performing one during an ordinary
save.

### Full-reformat profile

When the user explicitly requests a full reformat, the default output remains
version-control-friendly by being structurally readable. Do not collapse a
whole document, object, list, or collection of independent records into one
long line merely because the syntax permits it.

For JSON, use a stable indentation width and place each object member on its
own line. Put each array element on its own line when it is an object, array,
or independently meaningful record. A short array of scalar values may remain
on one line only when it is plainly one logical value and remains comfortably
readable. Nested objects and arrays are indented one level further. Preserve
the semantic order required by the owning format; formatting must never sort
keys or list entries.

For S-expressions, place each semantically distinct child list on its own
indented line. A simple, compact leaf form may remain on one line, such as a
coordinate pair or a short scalar attribute. Lists that contain several
children, repeated records, geometry points, fields, properties, or embedded
data must use one logical child or chunk per line. Keep matching parentheses
visually aligned with their containing form. Base64 or other encoded payloads
may be wrapped into stable-size chunks, but writers must not concatenate them
into an unreadable single-line blob.

This profile is a presentation convention. Individual format documents may
specify a stricter canonical layout for a particular record or payload.

## Text encoding and line endings

All current KiCad-native documents use UTF-8. Writers emit UTF-8 without a
byte-order mark unless a format expressly says otherwise. A reader should
report malformed UTF-8 in a text position rather than silently replacing bytes
with a different Unicode character.

Line endings and indentation are normally presentation only. Writers may use
LF or the host platform's normal line ending unless a format specifies a
version-gated line-ending policy. Paths, strings, embedded base64 chunks, and
opaque extension data must not be normalized merely because a host platform
uses different line endings.

## JSON profile

Several settings and descriptor formats are JSON documents. Their common rules
are:

- A document is UTF-8 JSON, with objects, arrays, strings, numbers, Boolean
  values, and null having their standard JSON meanings.
- Object-member order is non-semantic unless the individual format explicitly
  declares it meaningful. Array order is semantic whenever it represents
  ordered jobs, fields, mappings, or user-visible lists.
- Unknown object members are extension data. A lossless editor preserves them
  at their original object nesting.
- Canonical writers emit strict JSON and ordinary JSON escapes. JSON comments,
  even where a KiCad reader accepts them, are non-semantic and need not be
  emitted or preserved.
- `null` is not interchangeable with an absent member. A format must state any
  exception explicitly.

Schema versions in JSON live in `meta.version` when the relevant format says
so. The integer is a schema selector, not a KiCad release number. Missing,
old, and future versions follow the individual format's rules; there is no
global implicit version.

The JSON profile applies to `.kicad_pro`, `.kicad_prl`, `.kicad_jobset`,
`.kicad_dbl`, and design-block metadata only to the degree stated by their
respective documents.

## S-expression profile

Boards, schematics, symbol libraries, footprint files, worksheets, and custom
design rules use parenthesized S-expressions. The shared structural model is a
tree of lists, atoms, and quoted strings:

- Parentheses delimit lists.
- Whitespace separates tokens.
- The first atom in a typed list is its keyword; its following atoms and child
  lists are its positional and named content.
- Keywords and enumeration atoms are case-sensitive.
- A quoted string uses double quotes. It cannot contain a raw physical line
  break. Writers quote user-controlled strings unless a format requires an
  atom.
- Common string escapes are escaped quote, escaped backslash, the conventional
  single-character control escapes, one to three octal digits, and one or two
  hexadecimal digits after `x`. There are no Unicode escapes; non-ASCII text
  is UTF-8.
- Comments, vertical-bar tokenization, permissible bare-atom characters,
  numeric notation, and the treatment of unknown escape sequences differ by
  format and sometimes by version. Consult the selected format's lexical
  section rather than importing a rule from another S-expression format.

Writers use enough decimal precision to recover the stored finite numeric
value. No shared fixed decimal-place count exists. An integer spelling is
normally acceptable where a decimal quantity is expected, but a format may
restrict a positional value to an integer.

## Versioned formats and conversion

Date-like S-expression version numbers are format dates, not application
release numbers. A `generator` or `generator_version` record identifies a
producer only; it does not select parsing semantics.

A reader selects syntax and interpretation from the document's declared
format version, including the effective version rules for embedded footprints.
It must not select a legacy interpretation merely because a legacy-looking
form appears in a newer document.

An ordinary save targets the document's supported current format unless the
format says it retains historical versions. A target version must be able to
represent every typed object and every known property being written. If a
conversion is not explicitly specified, preserve the original form or refuse
the conversion; do not invent geometry, identifiers, units, or semantics.

A lossless downgrade is semantic, not byte-for-byte: insignificant whitespace,
comments, and conventional ordering may change. It is permitted only when all
target-relevant data can be expressed with the same meaning. Any unsupported
known feature or unknown extension that cannot be represented prevents a
normalizing downgrade. The caller must opt in to the downgrade.

## Unknown data and extension safety

Unknown list forms and unknown child lists of recognized S-expression forms
must be stored with their original parent. Unknown JSON members must be stored
with their original object. Their relative ordering should be preserved where
the host representation can do so.

Do not apply apparently harmless global rewrites to opaque material. Examples
include changing a UUID spelling, splitting a token, expanding a text variable,
renaming a field, changing coordinate frames, or decoding/re-encoding embedded
binary data. Such a rewrite can change the meaning of a future-format form.

## Identity and references

Many KiCad formats use UUID text in the canonical `8-4-4-4-12` hexadecimal
shape. UUID scope, requiredness, and the legacy `tstamp` spelling are
format- and object-specific. A reader therefore preserves an otherwise usable
non-canonical UUID string unless the selected format requires strong UUID
validation. A canonical writer validates references before changing an ID and
never silently allocates a replacement for an existing referenced identity.

IDs that are used as references must be unique in their documented namespace.
Reference strings are compared exactly unless the format expressly specifies
case folding or normalization.

## Coordinates, units, and angles

Millimetres and decimal degrees are common but not universal. The PCB,
schematic, worksheet, footprint, and symbol formats define their own coordinate
frames; in particular, board and schematic sheet Y coordinates increase
downward, whereas symbol-library Y coordinates increase upward. A positive
angle must always be interpreted in the frame specified by the containing
format.

Never transfer geometry between formats by copying coordinate tuples without
the required frame conversion. Unit conversion, rounding, image scaling,
legacy arc construction, and footprint placement conversion remain
format-specific rules.

## Text and environment-variable substitution

### Stored text versus resolved text

A string that permits text substitution stores the source spelling, not its
displayed result.  Thus `"Batch ${REV}"` remains that exact logical string in
the file; a renderer, exporter, path resolver, or API expansion operation may
produce `"Batch A3"` later.  A reader and ordinary lossless writer must not
expand a stored string merely because it recognizes the notation.  The
containing format decides which strings are substitution-aware and when they
are resolved.

There are two deliberately separate substitution systems:

| System | Principal spelling | Normal use |
| --- | --- | --- |
| Text variables | `${TOKEN}` | Rendered text, title-block text, fields, and other format-defined text. |
| Environment variables | `${NAME}`, `$(NAME)`, or `$NAME`; `%NAME%` is also accepted on Windows | Paths, URIs, library-table locations, and an explicitly requested API expansion. |

The common braced spelling is ambiguous by design.  The operation performing
the expansion selects the system; it does not infer the source from the
spelling.  A text-only expansion tries only its text resolver.  An
environment-enabled expansion first performs text resolution, then performs
environment resolution on the resulting string.  Therefore a project text
variable of a given name takes precedence over a process environment variable
when both passes are enabled.

Text-variable names are case-sensitive.  In `${TOKEN}`, the token is the text
inside the matching braces; nested braces are recognized, so a contextual
form can contain another substitution, for example
`${J601:UNIT(${ROW})}`.  An unresolved text token is left visibly as
`${TOKEN}`.  This is not an empty-string substitution and it must not be
silently deleted by a writer.

Use `\${TOKEN}` to request the literal displayed text `${TOKEN}` rather than
substitution.  Similarly, `\@{...}` is literal arithmetic markup.  In a
normal text-display context the protecting backslash is not displayed.  In an
internal/raw-preserving context it remains present.  URI resolution is a
special case: a backslash is a path separator there, so it does not introduce
this escape.  A path resolver must account for this distinction before
interpreting Windows-style paths.

Some text contexts also recognise `@{EXPRESSION}`.  Its body is an arithmetic
expression after any nested `${...}` references have been resolved; it is not
an environment-variable form.  Arithmetic evaluation and the accepted
expression language are features of the consuming text context, not a general
file-parser transformation.  Do not evaluate it in strings that a format has
not declared as text-bearing.

KiCad's rendered-text resolver may make several passes so that a resolved
value containing another text reference can itself be resolved.  The maximum
depth is a user-configurable bounded setting (six by default, with a maximum
of ten).  Implementations must bound recursion and leave any remaining source
notation intact rather than loop on self-references.  The IPC
`expand_text_variables` operation is intentionally a one-pass expansion of
each supplied string; it does not promise the rendered-text recursion
behaviour.

### Text-variable lookup order

There is no one global lookup chain because a text item may add a local
resolver.  The following order is the interoperable model; a source earlier
in its applicable chain wins over a later source with the same name.

1. The item's own contextual values: for example, a footprint's fields,
   `REFERENCE`, `VALUE`, layer, pad/net functions, or a placed schematic
   symbol's fields and instance-dependent values.
2. The enclosing contextual object: in a schematic, the current sheet's
   fields, title block, page and hierarchy values, then ancestor sheets; in a
   board, the board's document values and title block.  Cross-reference forms
   such as an item reference followed by `:` are resolved at this contextual
   stage.
3. Built-in document/project names.  The universally project-backed names are
   `PROJECTNAME`, `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`,
   `CURRENT_TIME_LOCALE`, `VCSHASH`, and `VCSSHORTHASH`; board and schematic
   contexts add their documented filename, variant, sheet, drill, and similar
   names.
4. The `text_variables` map in the active `.kicad_pro` file.
5. On a board only, legacy cached board properties are a final compatibility
   fallback after the live project map.  They do not override a project value.

Title-block names such as `TITLE`, `ISSUE_DATE`, `REVISION`, `COMPANY`,
and `COMMENT1` through `COMMENT9` are contextual names, and consequently win
before project-defined text variables.  Reserved built-in names likewise win
over a same-named entry in `text_variables`.  A clean-room implementation
should expose the resolver context explicitly rather than claiming that a
project map alone reproduces the displayed text of a schematic or board.

### Environment-variable lookup order

Environment expansion is normally used only for paths, URIs, library-table
URIs, and callers that explicitly request it.  It is separate from text
rendering because process state is host-specific and is not portable project
content.

For each environment-style reference, lookup proceeds in this order:

1. The active project's built-in and `text_variables` names.
2. The application's effective process environment.  KiCad's configured
   environment-variable settings are installed into that effective
   environment for the application session, and therefore supersede an
   externally supplied process value of the same name.
3. For a small set of historical KiCad library-path names only, a compatible
   current versioned KiCad path variable, if one is available.  This fallback
   covers the historical 3D-model, symbol-library, footprint-library, and
   third-party path families; it is not a general fuzzy name lookup.

An unresolved environment reference is retained verbatim.  Environment values
may themselves contain variable references; expansion recurses with cycle
detection.  This behaviour is useful for paths but is a reason never to save
the expanded host result back into a portable project file unless the user
explicitly requested that materialization.

The IPC `expand_text_variables` operation follows the same split: with
`expand_env_vars` false it performs text resolution only; with it true it
performs text resolution first and then the environment lookup above.  The
operation returns strings in request order and does not modify the document.

## Text markup and overbars

The modern KiCad overbar markup is `~{TEXT}`: the characters between the
opening `~{` and its matching `}` are rendered with an overbar. This is text
markup, not a universal escape sequence. Apply it only to a member that the
containing format declares to be markup-bearing text. Do not automatically
apply it to net names, property names, arbitrary property values, paths,
identifiers, or opaque extension data.

Historical single-tilde overbar notation and its conversion are not global.
They apply only to the format versions and text-bearing members identified in
the Schematic and Symbol Library format documents. A format that accepts a
string containing `~{` but does not opt into this markup stores literal text.

## Names, paths, and security-sensitive data

Library item names, library nicknames, filesystem names, URIs, ODBC connection
strings, and project-variable expressions are distinct domains. Quoting a
string in an S-expression does not make it safe as a filename, shell argument,
or URI. Apply the validation and variable-expansion rules stated by the
containing format at the point the value is used.

Credentials, local UI state, and host keychain data are not portable project
content. Preserve an explicitly stored credential only under an explicit
writer policy; never add a credential obtained from the host environment to a
file implicitly.
