# KiCad Footprint Library Directory Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

A KiCad native footprint library is a directory conventionally named with the
suffix .pretty. It is a container of independent footprint files, not a
single database or S-expression document. There is no library header,
manifest, library UUID, library format version, or required index file.

This document specifies the on-disk .pretty directory. The contents and
syntax of each footprint file are specified by
[Footprint File Format](Footprint%20File%20Format.md). A footprint-library
table (fp-lib-table) maps an application-visible library nickname to this
directory; it is a separate format and is not stored inside the .pretty
directory.

## Directory identity

The directory name, without the trailing .pretty, is a customary human name
only. It does not establish the nickname used in a LIBRARY:ITEM footprint
identifier. A library table may give the directory any nickname, and more than
one nickname may refer to the same directory.

For interoperable discovery, a native library directory should end exactly in
.pretty. A direct library-table entry may name a directory independently of
that suffix, but tools which scan a general library location commonly
recognize only directories with the .pretty suffix.

The directory itself contains no version. Each member footprint supplies its
own version, if any, and is read according to the footprint-file rules.

## Members

A member footprint is a regular file directly in the library directory whose
file name ends in the exact, lower-case extension .kicad_mod. Extension
recognition is an ASCII spelling rule, not a case-insensitive filesystem
lookup: X.KICAD_MOD is not a native-library member. A name beginning with a
dot has no special exemption. Consequently, a hidden file such as
._X.kicad_mod is a candidate member named ._X and is parsed like every other
candidate. A strict enumeration reports it if it is malformed; best-effort
enumeration reports the per-file failure while retaining usable members.

The library item name is the file-name stem, not the positional name in the
file's footprint record, including one nested under `kicad_footprint_lib` from `20261028`. For example, the item selected by a reference
whose item part is SOIC-8 is the file SOIC-8.kicad_mod. A reader must use the
stem as the library item's identity even if the footprint record contains a
different local name.

The extension is removed once only. Thus A.B.kicad_mod identifies the item
A.B. A reader must not treat dots in the stem as additional extensions.
Library-item identity is the exact decoded filename stem. It is case-sensitive
and uses no ASCII-only or Unicode case folding. On a case-sensitive filesystem,
X.kicad_mod and x.kicad_mod are distinct valid members. A portable library
should nevertheless avoid such names because they cannot coexist on common
case-insensitive filesystems.

A .kicad_mod file contributes one footprint record. A file that cannot be
parsed does not contribute an item. An implementation may either fail a
strict enumeration with a diagnostic naming the bad member, or provide a
best-effort enumeration containing the successfully read members and report
the failures separately. It must not silently substitute another footprint
for the failed item.

Only immediate children are members. Do not recursively search subdirectories.
Files with other extensions, editor backup files, documentation, licence
files, and version-control metadata are not footprint items and must not be
parsed as such. They may remain in the directory when a library is read or
updated.

## Name and file-system safety

A canonical writer writes an item named ITEM to ITEM.kicad_mod. The on-disk
format does not impose a universal filename-length limit or a cross-platform
reserved-name table; a reader must not reject an otherwise usable member just
because its stem is a Windows device name or exceeds an implementation's
temporary-file naming budget. The target filesystem decides whether a write
can succeed.

For portable new output, writers should use a nonempty stem free of path
separators, colon, NUL, and the characters forbidden by common host
filesystems; they should also avoid . and .., Windows reserved device names,
and names that differ only by case. A writer may impose a documented target
filesystem length limit, but 241 bytes is an implementation policy, not a
KiCad format limit. Its temporary-file strategy must accommodate every name it
claims to write. Quoting in the file's S-expression does not make an unsafe
item name safe as a filename.

Do not derive the file stem by parsing the footprint record's local name. If
an importer must repair an unsafe legacy item name, it must choose a
deterministic safe stem, record that it has changed the library item identity,
and avoid overwriting another member after normalization.

## Read behaviour

To enumerate a .pretty library:

1. List immediate files ending in .kicad_mod.
2. For each file, derive the candidate item name from its stem.
3. Read the file as one standalone footprint using the footprint-file format.
4. Associate the parsed footprint with the stem-derived item name.

Directory order has no semantic meaning. A writer may choose a stable
lexicographic order for reproducible directory creation, but the filesystem
does not encode an item order.

A library cannot contain two distinct files with the same exact filename. On
a case-insensitive filesystem, names which differ only by case also collide.
On a case-sensitive filesystem, they remain distinct and a strict reader must
not reject the library for that reason. A portability diagnostic is
appropriate, but it is not a format error. No case-insensitive or Unicode-folded
lookup is defined.

## Write behaviour

Saving one library item updates only that item's .kicad_mod file. It must
not rewrite unrelated member files or depend on a generated central index.
The writer must serialize the footprint in library context, as specified by
the footprint format: it omits board-instance placement and net assignments,
and it uses the item name as the canonical footprint record name.

Writers should replace a member atomically using a temporary file in the same
directory followed by a rename, so a crash cannot leave a partially written
footprint. They should preserve unrelated non-member files.

Deleting one item removes only its corresponding .kicad_mod member. Deleting
the library directory itself is a separate, potentially destructive operation:
a strict implementation must refuse it when the directory contains
subdirectories or non-member files unless the caller has explicitly requested
their removal.

## Relationship to boards and standalone files

A .kicad_mod file can be read independently without a .pretty directory.
Conversely, putting a valid standalone footprint into a .pretty directory
makes it a library member under the filename-derived name.

A board may embed a footprint with a qualified library identifier, but that
identifier is provenance rather than a live directory link. Resolving it to a
.pretty directory requires the external footprint-library table. Changing a
file's stem changes the library item selected by future LIBRARY:ITEM
references; it does not automatically rewrite boards, schematics, or library
tables.
