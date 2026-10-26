# KiCad Symbol Library Table Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

The file named sym-lib-table is a symbol-library table. Its complete shared
grammar, lexical rules, options syntax, nested-table handling, and
global/project precedence are specified in
[Library Table File Format](Library%20Table%20File%20Format.md).

## Root and native rows

The root record is sym_lib_table. A reader opening sym-lib-table must reject a
table with the footprint-table root record.

A normal native row uses type KiCad. Its URI identifies a native symbol
library: either a packed .kicad_sym file or an unpacked .kicad_symdir
directory. The row name is the library nickname. A qualified symbol identifier
selects this row by the text before the first colon and selects the symbol by
the text after it.

For a packed URI, symbol identity and syntax follow
[Symbol File Format](Symbol%20File%20Format.md). For an unpacked URI, the
directory aggregates member files into one symbol namespace according to
[Symbol Library Directory Format](Symbol%20Library%20Directory%20Format.md).
The nickname need not match a library filename or directory name.

## Backend types

Symbol backend type names are exact case-sensitive spellings. Current known
names include KiCad, Legacy, Database, HTTP, and Table, along with selected
import backends. The set may grow. A reader that does not implement a type
must retain the row and report it unavailable rather than treating its URI as
a native library.

Table is a nested symbol-table reference, not a symbol backend. Its URI is
processed under the common nested-table rule.

## Options

Options are forwarded to the selected symbol backend. The shared table format
defines their transport syntax only. Native packed and unpacked KiCad symbol
libraries normally need no options, but a lossless tool must retain the
option string because other backend implementations may use it.
