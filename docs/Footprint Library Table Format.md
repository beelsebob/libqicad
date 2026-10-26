# KiCad Footprint Library Table Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

The file named fp-lib-table is a footprint-library table. Its complete shared
grammar, lexical rules, options syntax, nested-table handling, and
global/project precedence are specified in
[Library Table File Format](Library%20Table%20File%20Format.md).

## Root and native rows

The root record is fp_lib_table. A reader opening fp-lib-table must reject a
table with the symbol-table root record.

A normal native row uses type KiCad. Its URI identifies a native footprint
library, normally a .pretty directory. The row name is the library nickname:
a footprint reference with a qualified identifier selects this row by the text
before the first colon, then uses the text after that colon as the footprint
item name.

The item name is interpreted by the selected footprint backend. For a .pretty
directory, it selects a .kicad_mod member by the rules in
[Footprint Library Directory Format](Footprint%20Library%20Directory%20Format.md).
The nickname need not match the .pretty directory name.

## Backend types

Type names select registered footprint backends. Their matching is
case-insensitive on input, but a writer must preserve or emit the registered
canonical spelling. KiCad is the portable native spelling. Other types are
backend- and build-dependent, so a clean-room reader that lacks one must mark
the row unavailable while retaining all row data.

The Table type is not a footprint backend; it includes another footprint
library table as described in the common table specification.

## Options

Options are forwarded to the selected footprint backend. The common table
format defines their transport syntax only. A native .pretty reader does not
need table options for normal local access, but it must preserve them because
another implementation or future backend version may use them.
