# KiCad Library Table File Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

KiCad uses two files with this shared table format:

| File name | Root record | Resolves |
| --- | --- | --- |
| fp-lib-table | fp_lib_table | footprint-library nicknames |
| sym-lib-table | sym_lib_table | symbol-library nicknames |

The table is configuration metadata. It maps a nickname to a library backend
and location; it does not contain footprints or symbols. A project table is
stored in the project directory. A global table is stored in KiCad's user
configuration location. The application combines the global and project
tables at runtime; neither file includes the other merely by being nearby.

This document covers the common syntax and semantics. The two concise
type-specific documents link back here.

## Lexical form

The table is one parenthesized S-expression and nothing else. A reader ignores
one leading UTF-8 byte-order mark; a writer must not add one. ASCII space, tab,
carriage return, and line feed are whitespace. Comments are not part of this
grammar; a writer must not emit them.

An unquoted atom is one or more characters excluding parentheses and ASCII
whitespace. List heads (fp_lib_table, sym_lib_table, lib, name, and so on)
must be unquoted atoms. A quoted string begins and ends with double quote.
Unlike most KiCad file formats, this table parser accepts a raw line break
inside a quoted string. A canonical writer should avoid raw line breaks and
quote every user-supplied value.

Within a quoted string, only these escape sequences are decoded:

| Written text | Decoded character |
| --- | --- |
| backslash n | line feed |
| backslash r | carriage return |
| two backslashes | one backslash |
| backslash double quote | double quote |

For every other character following a backslash, both the backslash and that
character remain literal. There are no hexadecimal, octal, Unicode, tab, or
generic C-style escapes.

## Grammar

Brackets mean optional material and an ellipsis means repetition.

table = ( ROOT [ (version INTEGER) ] row... )

row = ( lib property-or-flag... )

property-or-flag is one of:

| Form | Meaning |
| --- | --- |
| (name NICKNAME) | library nickname |
| (type TYPE) | backend type |
| (uri URI) | backend location |
| (options TEXT) | backend option string |
| (descr TEXT) | human description |
| (hidden) | hide from ordinary library-selection UI |
| (disabled) | do not contact or load the backend |

The optional version form, if present, must be the first child of the root
and may occur only once. INTEGER is an optionally signed decimal integer,
quoted or unquoted, that fits in a signed 64-bit integer. A version form in
any other position, a second version form, or a version form with no single
value is a syntax error. A syntactically valid non-integer version value is
compatibility input with no typed version value.

The child forms may occur in any order. A row must have at least one child
form. The parser accepts repeated properties and uses the last occurrence of
each property. Repeated hidden or disabled flags are equivalent to one flag;
neither flag takes a value. Unknown row children and unknown top-level lists
are syntax errors, not forward-compatible opaque extensions.

Current writer output includes every one of name, type, uri, options, and
descr exactly once, followed by disabled and hidden when set. It writes
version 7. The version is metadata; a typed version does not select alternate
grammar or semantics.

Nickname comparison is exact and case-sensitive Unicode text. A reader accepts
an empty nickname and a nickname containing a colon, so it can inspect and
repair existing tables. Strict validation and canonical writing reject both:
a canonical nickname is nonempty and has no colon because a library reference
uses the nickname and item name as a colon-separated pair. Duplicate
nicknames within one table are ambiguous and a strict reader must reject them.

## Row semantics

Name is the externally visible namespace key. It is not inferred from the URI
or from a library's directory or filename.

Type selects a backend. The native local backend is KiCad. Other recognized
backend names depend on the table kind and KiCad build; examples include
Legacy, HTTP, Database, and Table. Type matching for symbol tables is exact.
Footprint backend selection is case-insensitive. A footprint writer
canonicalizes only KiCad and Table; it retains the spelling of every other
type. A reader that does not implement a type must retain its row unchanged
and report it unavailable rather than reinterpret its URI as a native KiCad
library.

URI is backend-specific text. For a local KiCad footprint row it normally
identifies a .pretty directory. For a local KiCad symbol row it normally
identifies a .kicad_sym file or a .kicad_symdir directory. The URI is not
required to have one of those suffixes when another backend type governs it.

Before opening a normal URI, KiCad expands environment and project variables,
including the commonly used ${KIPRJMOD} form and compatible $(NAME) form.
Expansion is one pass, variable names are case-sensitive, and an unresolved
variable remains unresolved. An empty-braced sequence, ${}, is literal text;
there is no separate escape for a literal ${ sequence. An unresolved variable
makes the row unusable when opened. The set of available variables is supplied
by the calling application. An independent resolver may explicitly opt in to process-environment
variables, as described below. For portable project tables, use ${KIPRJMOD}; do not rely on a bare
relative URI. For an ordinary local library row a bare relative URI
is resolved against the process working directory when opened. There
is no implicit base of either the table directory or the project
directory. KiCad's graphical application changes its working directory
to the active project directory on activation, while the CLI leaves
the working directory alone. A nested `Table` row instead has the
separate containing-table relative rule below.

Description is display-only text. It has no effect on lookup. Hidden affects
presentation but does not disable the row. Disabled prevents validation,
opening, enumeration, and normal use of the row.

### Installed libraries and path variables

The standard symbol library table names the installation's stock
symbol directory using `${KICAD10_SYMBOL_DIR}` in KiCad 10 (the major
version number changes with the application). Its built-in default is
the `symbols` directory within the installation's stock library data
location. Common installations use the following paths:

| Platform | Usual stock symbol directory |
| --- | --- |
| macOS | `/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols` (relative to the actual application bundle) |
| Windows | `<KiCad installation>/share/kicad/symbols` |
| Linux | `/usr/share/kicad/symbols` (or the distribution/build's configured stock library directory) |
| Linux AppImage | `${APPDIR}/share/kicad/symbols` |

These are installation defaults rather than fixed file-format paths.
A typical Windows installation root is `%ProgramFiles%\KiCad\10.0`.
This is a conventional location rather than a required installation
path or a fallback compiled into the library resolver. It can be
relocated. KiCad determines its actual root from the executable in
`bin` below the installation root,
so the stock root is the sibling `share/kicad` directory and the
symbol root its `symbols` child. The stock EDA data root may differ
from the general application data root. On Windows `KICAD_STOCK_DATA_HOME` can override the latter root
used for libraries. It names the directory directly containing
`symbols`, `footprints` and the other stock subdirectories; do not
append `share/kicad` to the override. Linux compiled installations use the configured
stock-library root, and macOS uses the running application's bundle.
A separate tool may obtain the path from an explicitly configured
installation root or from the user without needing to find KiCad's
executable. The other standard library roots, including
`KICAD10_FOOTPRINT_DIR`, follow the same installation root convention.

KiCad's Configure Paths preferences are stored in `kicad_common.json`
in the same versioned user configuration directory as the global
`sym-lib-table` (see [Electrical Rule Checking](Electrical%20Rule%20Checking.md#erc-report-file-layout)
for that location). The `environment.vars` member is a JSON object
mapping variable names to string values. For example:

```json
{
  "environment": {
    "vars": {
      "KICAD10_SYMBOL_DIR": "/opt/eda/symbols",
      "MY_SYMBOLS": "/home/user/my_symbols"
    }
  }
}
```

Built-in defaults are normally omitted from this object. A built-in
variable explicitly set in the process environment to a nonempty
value overrides the saved preference and built-in default. The user
preference supplies the value when there is no external override.
KiCad exports its configured path variables to its own environment;
other processes do not automatically inherit them. Variables not
found by the native expansion can fall back from historical forms
such as `KICAD_SYMBOL_DIR`, or `KICAD` followed by any nonempty
sequence of decimal digits and `_SYMBOL_DIR`, to the active major
version's `KICAD10_SYMBOL_DIR`. This is not restricted to KiCad 6–9;
versioned forms of `FOOTPRINT_DIR`, `3DMODEL_DIR`, and `3RD_PARTY`
likewise fall back to the active version. The historical unversioned
`KICAD_SYMBOL_DIR` and `KISYS3DMOD` are also supported. An explicit
value for the requested name takes precedence over the alias fallback.
The unversioned names `KICAD_FOOTPRINT_DIR`, `KICAD_3DMODEL_DIR`
and `KICAD_3RD_PARTY` do not have that automatic alias fallback.
An explicitly defined environment variable of any of these names
can still be expanded normally.

`KICAD10_3RD_PARTY` defaults to `BASE/KiCad/10.0/3rdparty` on
macOS/Windows and `BASE/kicad/10.0/3rdparty` on Linux. If
`KICAD_DOCUMENTS_HOME` is defined, its value is BASE. Otherwise BASE
is the OS Documents directory on macOS and Windows (including any
redirected folder, such as a Windows OneDrive Documents folder).
On Linux, BASE is the XDG user data directory (`XDG_DATA_HOME`, normally
`~/.local/share` if unset or empty), not the XDG Documents directory.
Thus the usual Linux default is `~/.local/share/kicad/10.0/3rdparty`.
A standalone tool without access to the Windows known-folder resolver may
use `%USERPROFILE%\Documents` as a clearly documented fallback.

Project text-variable resolution precedes environment lookup.
`KIPRJMOD` is reserved for the absolute loaded project directory;
KiCad sets the process variable on project activation, replacing
any pre-existing value. For an independent resolver with project
context, use that directory in preference to an inherited process
environment value consistently for library table and schematic
resolution. A project text variable explicitly named `KIPRJMOD`
would take the ordinary earlier text-variable resolution path in
the native expansion, but is not the normal use of the reserved
name.

For independent library resolvers, provide an explicit variable map
or tool-level overrides, optionally seed it from the process
environment and the selected version's user settings and known
installation defaults. Explicit tool options can take precedence over
that environment. Report an unresolved URI as unavailable rather than
inventing a stock library. Preserve the URI text as stored when writing
library tables.

## Options string

Options is one string which is later parsed into a map. It is not another
S-expression. Split it at unescaped vertical bars. Skip an empty segment or a
segment consisting only of ASCII whitespace. For every other segment, ignore
leading ASCII whitespace, split at the first equals sign, and use the left
portion as the option name and the right portion as its value. A segment
without an equals sign is a present option with an empty value. Later segments
with the same option name replace earlier values.

Inside an option segment, backslash followed immediately by a vertical bar
represents a literal vertical bar. No other backslash sequence has a special
meaning at this layer. A canonical options writer orders option names by their
exact byte sequence, separates entries with vertical bars, omits the equals
sign for an empty value, and prefixes a vertical bar in an option name or
value with a backslash. It must reject an empty name, a name beginning with
ASCII whitespace, or a name containing an equals sign. It must also refuse to
write any non-final entry whose name or value ends in a backslash: that
sequence is not unambiguously representable by this grammar. Backend-specific
option names and value meanings are outside this shared format and must be
retained as text when not understood.

## Nested tables

A row with type Table is a nested library-table reference rather than a
library backend. Its URI identifies another table file. Variable expansion is
applied, and a relative nested-table URI is resolved relative to the containing
table file. Nested-table cycles are errors.

Disabled nested tables contribute no rows. A non-hidden nested table
contributes all of its rows, including disabled rows; consequently a disabled
same-named child row can mask an otherwise usable row. A hidden nested table
also contributes all of its rows, but presents them as hidden in
library-selection UI. A nested table must have the same root kind as its
containing table. A nested table that cannot be read, or whose variables
cannot be resolved, is a strict-read error; lenient handling reports the
problem and contributes no rows. A nested-table row's own nickname is
organizational metadata and does not create a library nickname.

## Global and project precedence

When both scopes are active, global rows are considered first and project rows
afterward. A project row with the same exact nickname replaces the global row
for lookup and loading. It also masks the global row when the project row is
disabled or unavailable; the application does not fall back to the global row.
For presentation order, the effective project row occupies the position where
the global row first appeared, rather than moving to the end of the combined
list.

Within one scope, table and nested-table traversal preserves the first
appearance position for UI ordering, while a later row of the same nickname
replaces the row selected for that nickname. Because duplicate rows make
configuration difficult to audit, canonical writers must not emit them and
strict readers should reject them.

## Read and write rules

A lossless reader preserves the original spelling of recognized values where
possible, plus unknown option text. A semantic strict reader rejects malformed
syntax, a wrong root record for the requested table kind, duplicate nickname
definitions, invalid nested-table cycles, and a row missing any of name, type,
or uri.

A canonical writer uses the applicable root record, version 7, quoted values,
forward slashes in URI text, and explicit empty options and description
strings. It writes disabled and hidden as bare marker lists only when true.
It may reorder row child forms into the canonical order name, type, uri,
options, descr, disabled, hidden, but it must preserve row order unless the
caller explicitly requests a table reorganization. It must not overwrite a
table with a newer typed version unless the caller has explicitly authorized a
version downgrade.
