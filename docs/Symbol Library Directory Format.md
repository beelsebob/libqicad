# KiCad Symbol Library Directory Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

A KiCad unpacked symbol library is a directory conventionally named with the
suffix .kicad_symdir. It contains one or more complete .kicad_sym library
documents. It is not itself an S-expression document and has no manifest,
directory header, directory version, UUID, or central index.

The syntax of every member document is specified by
[Symbol File Format](Symbol%20File%20Format.md). This document specifies how
those files compose one library. A symbol-library table maps a library nickname
to the directory; that table is an external format and is not stored in the
directory.

## Directory identity

The name of the directory, without .kicad_symdir, is not the symbol-library
nickname and does not form part of a symbol name. A library table may assign
any nickname to the directory, and multiple nicknames may refer to it.

The .kicad_symdir suffix is the conventional portable spelling. The library
reader recognizes a directory based on the path being a directory; a library
table may therefore refer directly to a directory with another name. Tools
which discover unpacked libraries should use the .kicad_symdir suffix.

The directory has no aggregate format version. Each member document has its
own kicad_symbol_lib header and version. A strict reader validates every
member against the version it declares.

## Members

A member is an immediate regular file whose name ends in the exact lower-case
extension .kicad_sym. A file whose extension differs only in case is not a
member. Directories are not members, and the reader does not recursively
search subdirectories.

Each member is a complete kicad_symbol_lib document, including its own header.
A member may contain one symbol or multiple symbols. It is incorrect to treat
each member as a fragment to be concatenated beneath a shared outer
kicad_symbol_lib list.

The filename is not a symbol identifier. Symbol identity comes exclusively
from the top-level symbol name inside a member. In particular, a member named
passives.kicad_sym may define many symbols, and a member filename need not
match any of them.

Dot-prefixed files are ordinary candidates if their names end in .kicad_sym.
An implementation must apply its normal strict or best-effort malformed-file
handling to such a file, rather than assuming it is nonsemantic metadata.
Other files, including documentation and version-control metadata, are not
symbol members and are left untouched.

## Aggregating symbols

Read every member into one library-wide symbol namespace. The result is the
union of all root and derived symbols from all successfully parsed members.
Inheritance may cross member-file boundaries: a derived symbol may extend a
parent in another member. Collect definitions first, then resolve inheritance
against the aggregate namespace; member-directory order must not decide
whether the parent is visible.

The resulting inheritance graph must be acyclic. An inheritance loop,
including one spanning member files, is an error: no ordering can make every
parent precede its derived symbol.

Canonical libraries contain each symbol name once. A strict reader must report
duplicate symbol definitions as ambiguous. A compatibility reader processes
member filenames in ascending order of their exact Unicode scalar values,
without case folding or normalization; the definition in the member whose
name sorts last replaces earlier definitions of the same symbol. It retains
source-location information for the replacement and emits a diagnostic naming
both definitions and the survivor. It must never make the surviving definition
depend on arbitrary filesystem enumeration order.

After aggregation, apply the ordinary symbol-file requirement that every
derived symbol's parent resolve in the same logical library. A parent need not
be in the same member file.

The exact decoded symbol name is the identity. Do not apply ASCII-only or
Unicode case folding. Names which differ only in case are distinct at the
symbol-format level, although portable library authors should avoid them.

## Reading procedure

To load an unpacked library:

1. List immediate member files ending in .kicad_sym.
2. Parse each one independently as a complete symbol-library file.
3. Aggregate its symbol definitions and retain, for every definition, the
   source member file.
4. Diagnose malformed members and duplicate symbol names according to the
   selected strict or compatibility policy.
5. Resolve derived-symbol inheritance across the aggregate namespace.

An empty directory is a valid empty container but is not a useful symbol
library for automatic library-type discovery. Directory order has no semantic
meaning.

If any member has a parse error, a library editor must not perform a
whole-library rewrite that would discard data from that member. It must retain
the unread source unchanged or refuse the save until the error is repaired.

## Writing procedure

A directory writer writes each member as a complete symbol-library document,
including a header and the symbols assigned to that member. It does not create
a manifest or a directory-level header.

When editing an existing unpacked library, preserve the member grouping of
symbols that were successfully read. Saving an unchanged or edited symbol
writes it back to its tracked source member, along with any other symbols that
shared that member. When no remaining symbol is assigned to a tracked source
member, delete that member file on save. Comments alone do not prevent this:
they are non-semantic and do not make an otherwise empty member survive.

Before deleting such a file, a lossless implementation must check whether it
contains retained unrecognized or opaque material. If it does, preserve that
file unchanged (or refuse the save if it cannot do so); do not delete data just
because it has no currently typed symbol. A member with a parse error likewise
blocks a whole-library save unless the original material can be retained
losslessly.

A new symbol has no source member. A current KiCad-style writer creates a
separate member file whose stem is the symbol name after substituting these
characters:

| Symbol-name character | Filename text |
| --- | --- |
| slash | {slash} |
| backslash | {backslash} |
| double quote | {dblquote} |
| less-than sign | {lt} |
| greater-than sign | {gt} |
| vertical bar | {bar} |
| colon | {colon} |
| tab | {tab} |
| carriage return or line feed | {return} |

It then appends .kicad_sym. This filename transformation is not reversible:
literal text such as {slash} is not specially escaped. A writer must detect
any resulting filename collision and refuse to overwrite an unrelated member.
The filename is still only storage placement; it does not change the symbol's
identifier.

A writer may instead deliberately regroup symbols, but that is a content
organization change. It must preserve all symbol definitions and inheritance
relationships, write parents before derived symbols within every member where
they coexist, and publish each replacement member atomically. It must not
rewrite unrelated non-member files.

## Relationship to a packed library

A packed .kicad_sym file and an unpacked .kicad_symdir directory represent the
same logical kind of library. The packed form has one header and contains all
symbols in one file. The unpacked form has one header per member and aggregates
their symbols into one namespace.

Conversion between the forms changes storage organization, not symbol
identity. Packing writes one document containing the aggregate library.
Unpacking may place symbols in separate member files or preserve compatible
groups, subject to the filename-collision rule above. Neither conversion may
silently discard duplicate definitions, unresolved inheritance, or malformed
member source.
