# KiCad Design Block Directory Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

A KiCad design block is a directory, not a single file. Its directory name
ends in `.kicad_block`. It is stored inside a design-block library directory,
normally ending in `.kicad_blocks`.

The directory bundles an optional schematic, an optional board, and JSON
metadata. A usable block contains at least one of the schematic or board
payloads. Both may be present, allowing the same named block to be offered in
either editor.

This document describes the directory container and metadata only. The payload
files use the separate Schematic File Format and PCB File Format
specifications.

## Library layout

A library is a directory. Each immediate child directory whose name has the
exact suffix `.kicad_block` is one design block. Its block name is the child
directory name with that final suffix removed.

For a block named `NAME`, canonical layout is:

    LIBRARY.kicad_blocks/
      NAME.kicad_block/
        NAME.kicad_sch
        NAME.kicad_pcb
        NAME.json

`NAME.kicad_sch` and `NAME.kicad_pcb` are independently optional, but at least
one must exist in a canonical block. `NAME.json` is optional on input and is
always emitted by a canonical writer. A reader ignores files and directories
whose names do not identify a direct `.kicad_block` child; it must not recurse
through arbitrary descendants while enumerating blocks. A payload name
advertises a payload only when it is a readable regular file. A directory or
unreadable non-file at a payload name is an error; a dangling symbolic link is
treated as absent.

The spelling and case of `NAME` are significant. Suffix removal occurs exactly
once, so distinct immediate directory names cannot derive the same byte-string
name. A directory named exactly `.kicad_block` does identify a block, but has
an empty invalid name. Names must be valid KiCad library-item names: they must
not contain `<`, `>`, double quote, backslash, colon, tab, line feed, or
carriage return. The library-table nickname is not stored in the block
directory; it is supplied by the design block library table.

A strict reader compares names byte-for-byte and accepts distinct names that
differ only in case or Unicode normalization. It should warn that these names
are not portable to every host filesystem. A canonical writer additionally
requires nonempty valid UTF-8 and rejects a path separator, NUL, any other C0
control character or DEL, `?`, `*`, and `|`; a name ending in dot or space; and
a Windows reserved base name (`CON`, `PRN`, `AUX`, `NUL`, `COM1` through
`COM9`, or `LPT1` through `LPT9`, case-insensitively). These extra writer
rules provide a portable directory name; they do not retroactively make an
otherwise readable existing block ambiguous.

## Payload files

`NAME.kicad_sch` is a standalone KiCad schematic payload. `NAME.kicad_pcb` is
a KiCad board payload. When a design block is loaded, the presence of each
file advertises the corresponding payload type; no metadata switch selects
one.

Payload identifiers, coordinates, and instance data have the meanings they
have in their own formats. A design-block container does not rewrite them.
On placement, the receiving editor applies its normal import, annotation,
grouping, and UUID policies; those actions are outside the on-disk design-block
format.

If a present payload cannot be parsed, the block is unavailable for that
editor. A reader may still expose the other valid payload and its metadata in
best-effort mode, but a strict validation pass reports the bad payload.

## Metadata file

`NAME.json` is a UTF-8 JSON object. It has these members:

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `description` | string | `""` | Description shown in the design-block chooser. |
| `keywords` | string | `""` | Search keywords. |
| `fields` | object | `{}` | Ordered mapping from field name to field value. |

Every `fields` key and value is a string. The member order of `fields` is
meaningful and a writer preserves it. These fields are metadata for the block
chooser and placement workflow; they are not schematic symbol fields or board
properties unless a consuming workflow explicitly maps them.

The metadata object has no version member. JSON whitespace and standard JSON
string escapes are allowed. Comments are not part of the format. Unknown
metadata members are ignored by KiCad; a lossless reader retains them. A
canonical writer may preserve unknown members but must not assign them
semantics.

When metadata is missing, a reader uses empty description, keywords, and
fields. When metadata exists but is not valid JSON, is not an object, repeats
an object member name, or has a present known member of the wrong type, strict
reading rejects the block's metadata. A best-effort reader reports the failure
and may still identify the block from its directory name. For duplicate keys,
the last value supplies the best-effort typed value. A wrong-typed known member
is retained as opaque raw metadata, rather than discarded; it prevents a
canonical metadata rewrite until repaired.

## Identity and lookup

Within a design-block library, a block's item name is `NAME`. A full library
identifier combines the nickname configured in the design-block library table
with that item name. The directory does not carry a duplicate nickname or an
independent block identifier.

Exact duplicate names cannot arise from two distinct immediate directory
entries under the byte-string naming rule. Case-only or normalization-only
collisions are distinct blocks on a case-sensitive filesystem and are handled
by the portability warning above.

## Validation and writing

A strict reader validates the library and block path structure, valid block
name, optional metadata JSON, and every payload it is asked to use. An ordinary
strict read, not merely a later canonical-validation pass, rejects a block with
neither payload. A lenient reader may retain such a metadata-only directory as
unusable data, but must not present it as placeable.

A canonical writer creates `NAME.kicad_block`, writes each payload under the
names above, and writes `NAME.json` with `description`, `keywords`, and
`fields`, even when those values are empty. It must not delete unrelated files
inside the block directory without explicit user authorization. A stale
canonical payload file (`NAME.kicad_sch` or `NAME.kicad_pcb`) is not unrelated:
remove it when the replacement block lacks that payload, because otherwise it
would advertise obsolete block content.

For a new block, a writer may stage a sibling directory and rename it into
place. For an existing block containing unrelated entries, atomic directory
replacement would delete data it does not own. Update the owned payload and
metadata files individually through atomic file replacement where supported,
after validating every new payload and target-version compatibility before
changing any file.
