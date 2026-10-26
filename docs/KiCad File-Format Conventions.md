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
