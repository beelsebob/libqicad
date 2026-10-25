# Feedback on the worksheet specification

Covers `Worksheet File Format.md`. kicad_rw implements format version
20231118 and the legacy `page_layout` and `drawing_sheet` input, including
the answers to both rounds of questions.

## Open

None at present.

## Settled

| Question | Implementation |
| --- | --- |
| Legacy overbar notation | Before 20210606, `~` toggles an overbar and `~~` is a literal tilde. An open overbar ends before a space, `}` or `)`, or at the end of the text, and is written `~{TEXT}`. Text that is exactly `~`, or that already contains `~{`, is left alone. Overbars are converted before the percent forms. |
| Percent forms | The listed forms are converted. Any other sequence is consumed: `%` with the character after it, `%C` always with the character after it (so `%C9` and `%Cx` are dropped), and a final lone `%`. Only `tbtext` text is converted. |
| Repeated members | Accepted in both modes, and the last value wins: header records (`version` included, once the first child is a version), setup children, coordinates, font members and item members. Font and justification records are applied in order on top of each other. Repeated `bold` and `italic` flags stay set. The writer emits each member once. |
| Setup position | Setup records may appear anywhere in the root and may repeat. Each one applies its settings on top of the earlier ones. The writer emits one setup, before the items. |
| `linewidth` on text | Valid only inside `font`. A sibling `linewidth` on `tbtext` is an unknown member. |
| `linewidth` on bitmaps | Historical input with no effect. It is checked as a number, then dropped, and never written. |
| Omitted members on read | A missing name is empty, a missing coordinate is `0 0 rbcorner` and a missing bitmap scale is 1. The model keeps them absent so that strict writing can refuse them. |
| Polygons | A contour with fewer than three points, an empty one included, fails strict reading. Strict writing also needs at least one contour. |
| Image kind | The image must decode completely, every pixel and the trailing chunks, as a PNG (libpng) or a JPEG (libjpeg, when built with it). For JPEG, any libjpeg warning (corrupt or truncated data) counts as a failure. A bitmap with no image data fails strict reading. |
| Writing images | The encoded bytes are written unchanged as base64 `data`, in both modes, whether they are PNG or JPEG. They are never transcoded. |
| `pngdata` | Accepted at any version and written as base64 `data`. A later image record replaces an earlier one. |
| Version-gated features | A font `face` or `generator_version` before its introduction date is accepted. |
| Generator | The writer always identifies itself: generator `kicad_rw` and the library version. The values read from a file are kept in the model, but they are not written back. |
| Raw line breaks | Refused inside quoted strings. The writer uses `\n`. |
| Quoted keywords | Anchors, page options, justification words, `bold` and `italic` must be unquoted. A quoted spelling is refused. |
| Comments | Whole-line `#` comments are discarded on read and never written. |
| Base64 chunking | Written as quoted chunks of 76 characters. Chunks are read whether or not they are quoted. |
