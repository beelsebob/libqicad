# Assembly Profile Format

An assembly profile tells qicad how to write the bill of materials (BoM) and the placement
file (also called pick-and-place, centroid, XY or CPL) that a fab or assembler wants
alongside the Gerbers. There is one profile per vendor. The files are JSON. `Board::exportBom`
and `Board::exportPlacement` read them, as do the `qicad exportBom` and `qicad exportPlacement`
commands.

A profile only describes the vendor's file format. It holds no knowledge about individual parts.
Corrections a vendor needs for a particular part, such as a rotation offset, belong in the
footprint as a field. The profile only names that field (see `offsetFields`).

`docs/fab-bom-placement-survey.md` records what each vendor asks for and where that came from.
This format is this library's own: no vendor or other tool defines it.

## Where profiles live

Profiles are stored in the repository under `Data/AssemblyProfiles/`. They are installed to
`${CMAKE_INSTALL_DATADIR}/qicad/AssemblyProfiles`, which is `share/qicad/AssemblyProfiles` under
the install prefix. A profile is named by its file name without `.json`, for example `jlcpcb`.

The library looks a name up in these places, in order:

1. Each directory listed in the environment variable `QICAD_ASSEMBLY_PROFILES`, separated by
   `:` (or `;` on Windows).
2. The installed directory.

## Top level

```json
{
  "formatVersion": 1,
  "vendor": "JLCPCB",
  "notes": ["..."],
  "sources": ["https://..."],
  "placement": { ... },
  "bom": { ... }
}
```

| Member | Required | Meaning |
|---|---|---|
| `formatVersion` | yes | Always `1`. A larger number is refused with `UnsupportedVersion`. |
| `vendor` | yes | The vendor's name, for display. |
| `notes` | no | An array of strings for people reading the profile. Ignored by the library. |
| `sources` | no | An array of URLs the profile is based on. Ignored by the library. |
| `placement` | no | How to write the placement file. Without it, the vendor takes no placement file and exporting one fails. |
| `bom` | no | How to write the BoM. Without it, exporting a BoM fails. |

Unknown members are refused, so that a misspelt key does not go unnoticed. Members whose names
start with `_` are the exception: they are ignored and can be used as comments.

## Members shared by both sections

### `file`

```json
"file": { "name": "${BASENAME}-cpl.csv", "delimiter": ",", "header": true }
```

| Member | Default | Meaning |
|---|---|---|
| `name` | — (required) | The output file name. `${BASENAME}` is replaced by the base name given to the export, normally the board file's name without its extension. In `placement` only, `name` can be an object `{"top": "...", "bottom": "..."}`. Top-side and bottom-side parts then go to separate files, and both files are always written, even when one of them is empty. |
| `delimiter` | `","` | The field separator: a single character, e.g. `"\t"` for tab-separated output. |
| `header` | `true` | Whether the first line holds the column headers. |

Files are written as UTF-8 without a byte-order mark, with CRLF line ends. They are quoted as
RFC 4180 describes: a value containing the delimiter, a `"`, a CR or an LF is enclosed in `"`,
and each `"` inside it is doubled.

### `include`

```json
"include": { "smd": true, "tht": false, "other": false, "dnp": false }
```

This chooses which footprints are written, by mount type and by whether they are fitted. A
footprint's mount type is:

- `tht` if it has the `through_hole` attribute;
- otherwise `smd` if it has the `smd` attribute;
- otherwise `other`. This covers logos, mounting holes and test points left unspecified.

`dnp` decides whether footprints that are not fitted are written. Whether a footprint is fitted
follows its `dnp` attribute, under the selected variant (`Environment::variant`). When `dnp` is
`false`, a footprint that is not fitted is left out whatever its mount type. When it is `true`, it
is written if its mount type is included.

Defaults: in `placement`, `smd` is `true` and the others are `false`. In `bom`, `smd` and `tht`
are `true` and the others are `false`.

Two attributes always win over `include`, under the variant as well:

- A footprint with `exclude_from_pos_files` is never written to a placement file.
- A footprint with `exclude_from_bom` is never written to a BoM.

Footprints with an empty reference are always left out.

### `columns`

`columns` is an ordered array. Each entry is one column of output:

```json
{ "header": "Mid X", "field": "x" }
{ "header": "Comment", "text": "${VALUE}" }
{ "header": "JLCPCB Part #", "text": ["${LCSC Part #}", "${LCSC PN}"], "default": "" }
{ "header": "Type", "field": "mountType", "map": { "smd": "SMD", "tht": "THT", "dnp": "DNS" } }
{ "header": "Original", "literal": "Y" }
```

| Member | Meaning |
|---|---|
| `header` | The column's header text. Required. |
| `field` | A value qicad computes (see the lists below). |
| `text` | A string, or an array of strings, expanded as footprint text: `${VALUE}`, `${REFERENCE}`, `${FOOTPRINT_NAME}`, `${DNP}`, any footprint field by name, and the other footprint text variables `docs/PCB File Format.md` lists, all under the selected variant. With an array, the first entry that expands to non-empty text with every variable resolved is used. |
| `default` | Used with `text` when no entry qualifies. The default default is `""`. |
| `literal` | A fixed string. |
| `map` | An object mapping a value to what is written instead. Values it does not list are written as they are. It can be used with any source. |

Each column takes exactly one of `field`, `text` or `literal`.

## `placement`

```json
"placement": {
  "file":     { "name": "${BASENAME}-cpl.csv" },
  "units":    { "unit": "mm", "decimals": 4, "suffix": false },
  "origin":   "drill",
  "include":  { "smd": true, "tht": false },
  "side":     { "top": "Top", "bottom": "Bottom" },
  "rotation": { "min": 0, "decimals": 2, "bottom": "asTop",
                "offsetFields": ["JLCPCB Rotation Offset"] },
  "columns":  [ ... ]
}
```

Each footprint written gets one row. Rows are sorted by reference in natural order (see
[Natural order](#natural-order)).

### Fields

| Field | Value |
|---|---|
| `designator` | The footprint's reference, as shown under the variant. |
| `x`, `y` | The position of the footprint's anchor, measured from `origin` with y pointing up, in `units`. |
| `rotation` | The rotation, as defined in [Rotation](#rotation). |
| `side` | `side.top` or `side.bottom`. A footprint is on the bottom when its layer is `B.Cu`. |
| `mountType` | `smd`, `tht` or `other`, or `dnp` for a footprint that is not fitted. |

### `units`

| Member | Default | Meaning |
|---|---|---|
| `unit` | `"mm"` | One of `mm`, `mil` or `in`. |
| `decimals` | `4` | The number of decimal places, always written in full. |
| `suffix` | `false` | Whether the unit is written after each number, e.g. `95.0518mm`. |

Negative zero is written as zero.

### `origin`

The origin is the point measured from:

| Value | Origin |
|---|---|
| `"absolute"` | The board file's (0, 0). |
| `"drill"` (default) | The board's drill/place origin (`setup`'s `aux_axis_origin`), or (0, 0) when none is set. |
| `"grid"` | The board's grid origin (`setup`'s `grid_origin`), or (0, 0) when none is set. |
| `"boardLowerLeft"` | The lower-left corner of the box around the board's Edge.Cuts shapes, including those in footprints. When there are none, it is the board file's (0, 0). |

Output coordinates are X = x − ox and Y = oy − y, where (x, y) is the anchor in board
coordinates (y grows downward) and (ox, oy) is the origin.

### `side`

| Member | Default |
|---|---|
| `top` | `"Top"` |
| `bottom` | `"Bottom"` |

### `rotation`

| Member | Default | Meaning |
|---|---|---|
| `min` | `0` | Rotations are written in the half-open range `[min, min + 360)`. |
| `decimals` | `2` | The most decimal places written. Trailing zeros and a trailing `.` are dropped. |
| `bottom` | `"asTop"` | How bottom-side rotations are measured: `"asTop"` or `"negated"` (see below). |
| `offsetFields` | `[]` | Footprint fields that may hold this vendor's rotation correction, in order of preference. |

#### Rotation

Let *a* be the footprint's angle in degrees, as the board stores it. For a footprint on either
side, this is the angle by which its own x axis is turned anticlockwise from the board's x axis,
seen from the front. Let *o* be the correction: the value of the first field in `offsetFields`
that the footprint has and that is not empty. It is read as a decimal number of degrees,
anticlockwise in the footprint's own frame. *o* is 0 when the footprint has none of the fields.
A value that is not a number makes the export fail with `InvalidValue`, and the message names the
footprint.

The rotation is then worked out in four steps:

1. On the top, *r* = *a* + *o*. On the bottom, *r* = *a* − *o*, because a bottom-side
   footprint's own frame is mirrored, so anticlockwise in it is clockwise seen from the front.
2. With `"bottom": "negated"`, a bottom-side footprint's *r* becomes −*r*, so 90 becomes 270.
   This is rotation as seen from below. With `"asTop"`, it stays as seen from the front.
3. *r* is rounded to `decimals` places.
4. *r* is brought into `[min, min + 360)` by adding or subtracting multiples of 360.

## `bom`

```json
"bom": {
  "file":        { "name": "${BASENAME}-bom.csv" },
  "include":     { "smd": true, "tht": true },
  "designators": { "separator": ",", "maxPerRow": 200 },
  "columns":     [ ... ]
}
```

### Fields

| Field | Value |
|---|---|
| `designators` | The row's references, in natural order, joined by `designators.separator`. |
| `quantity` | The number of references in the row. |
| `lineNumber` | The row's position, counting from 1. |
| `mountType` | As in `placement`. |

### Rows

Footprints share a row when every column other than `designators`, `quantity` and `lineNumber`
writes the same value for them. They must also have the same `${VALUE}` and the same footprint
library identifier. That extra condition means that parts with nothing in their part-number
column never merge across different values or packages.

Rows are ordered by their first reference, in natural order. A row that would hold more than
`designators.maxPerRow` references is split into rows of at most that many, in order. The
split rows follow one another.

### `designators`

| Member | Default | Meaning |
|---|---|---|
| `separator` | `","` | Placed between references. |
| `maxPerRow` | none | The most references in one row. Must be at least 1 when given. |

## Natural order

References are compared in three steps:

1. The leading run of letters (and any other characters that are not digits), as text.
2. The number that follows, numerically, so that `R2` comes before `R10`.
3. Whatever remains, as text.

A reference with no number comes before the same prefix with one.

## Example

This is a complete profile for JLCPCB, as `Data/AssemblyProfiles/jlcpcb.json` ships it:

```json
{
  "formatVersion": 1,
  "vendor": "JLCPCB",
  "placement": {
    "file": { "name": "${BASENAME}-cpl.csv" },
    "units": { "unit": "mm", "decimals": 4 },
    "origin": "drill",
    "include": { "smd": true, "tht": false },
    "side": { "top": "Top", "bottom": "Bottom" },
    "rotation": { "min": 0, "bottom": "asTop",
                  "offsetFields": ["JLCPCB Rotation Offset", "JLC Rotation Offset"] },
    "columns": [
      { "header": "Designator", "field": "designator" },
      { "header": "Mid X", "field": "x" },
      { "header": "Mid Y", "field": "y" },
      { "header": "Layer", "field": "side" },
      { "header": "Rotation", "field": "rotation" }
    ]
  },
  "bom": {
    "file": { "name": "${BASENAME}-bom.csv" },
    "designators": { "separator": ",", "maxPerRow": 200 },
    "columns": [
      { "header": "Comment", "text": "${VALUE}" },
      { "header": "Designator", "field": "designators" },
      { "header": "Footprint", "text": "${FOOTPRINT_NAME}" },
      { "header": "JLCPCB Part #", "text": ["${LCSC Part #}", "${LCSC PN}", "${LCSC}", "${JLCPCB Part #}"] }
    ]
  }
}
```
