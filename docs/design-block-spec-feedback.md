# Feedback on the design block specification

Covers `Design Block Directory Format.md`. kicad_rw implements it, including
the answers to the questions below.

## Open

None at present.

## Settled

| Question | Implementation |
| --- | --- |
| Ambiguous names | Names are compared byte for byte, so two directory entries never share a name. Names that are equal after full case folding and canonical normalization (`design_block_names_collide()`, Unicode 16.0) are distinct blocks. They get a DuplicateEntry warning in `DesignBlockLibrary::portability_warnings`, in strict and lenient reads alike. |
| Empty name | A child named exactly `.kicad_block` is a block with an invalid name. Strict reading refuses the library. Lenient reading lists it in `failures`. |
| Neither payload | An ordinary strict read refuses the block (MissingRequiredField). Lenient reading keeps it with a `Directory` problem and no payload, so it offers nothing to place. Strict writing refuses it. |
| Replacing a block | A new block is staged in a hidden sibling directory and renamed into place. An existing block is updated file by file, each file replaced atomically. A stale `NAME.kicad_sch` or `NAME.kicad_pcb` is removed, and all other entries are kept. Every payload is validated, and the version of every payload being replaced or removed is checked, before any file changes. |
| Payloads that are not regular files | A payload is present only as a regular file (or a link to one). A dangling link is absent. A directory or any other non-file at a payload name is an IoError: strict reading fails, and lenient reading records a problem. This holds even when that payload was not asked for. The metadata name is treated the same way. |
| Duplicate metadata members | Strict reading refuses them (DuplicateKey). Lenient reading reports them, and the last value is used. A repeated field keeps its first position. Writing two fields with the same name is refused in both modes. |
| Wrongly typed known members | Lenient reading keeps the member verbatim in `extra`, in its file position among the unknown members. It is written in place of the typed member while that typed member is still at its default. Strict (canonical) writing refuses it until it is repaired, either by setting the typed member or by erasing the kept one. |
| Writer name rules | `is_writable_design_block_name()` requires a valid nonempty name in valid UTF-8. It refuses `/`, NUL, other C0 controls, DEL, `?`, `*` and `|`. It refuses a trailing dot or space, and a Windows reserved base name: the part before the first dot, compared case-insensitively, being CON, PRN, AUX, NUL, COM1–COM9 or LPT1–LPT9. Reading applies only the library-item rule. |
| Comments in metadata | Refused. |
| `fields` order | Kept in file order and written in that order. |
| Unknown metadata members | Kept in `extra` (`OrderedJson`) in file order, at every nesting level, and written after the three known members. |
| Canonical metadata | Always `description`, `keywords` and `fields`, in that order, even when empty. |
| Library suffix | `create_design_block_library` requires `.kicad_blocks`. Reading accepts any directory. |
| Recursion | Only immediate children are examined. A regular file named `X.kicad_block` is not a block. |
