# Survey: BoM and placement files sent with Gerbers

Surveyed 2026-12-14. This covers only the separate BoM and placement (pick-and-place, centroid,
XY, CPL) files that a fab or assembler takes alongside Gerbers. Whole-design containers such as
ODB++, IPC-2581 and native board files are out of scope. They come up below only where a fab
accepts nothing else.

Wording is taken from each vendor's public help pages and sample files, listed under Sources.
Where a page says nothing, this document says "not stated" rather than guessing.

## Summary

| Vendor | Takes BoM + XY with Gerbers? | BoM | Placement |
|---|---|---|---|
| JLCPCB | Yes | `Comment, Designator, Footprint, JLCPCB Part #（optional）` | `Designator, Mid X, Mid Y, Layer, Rotation`, mm |
| PCBWay | Yes | `Item #, *Designator, *Qty, Manufacturer, *Mfg Part #, Description / Value, *Package/Footprint, Type, Your Instructions / Notes` | Altium-style text file. Columns needed: designator, X, Y, rotation, side. mm |
| AISLER | **No.** Assembly needs a native board file or ODB++. A CSV BoM is rejected | — (MPN read from symbol fields) | — (taken from the board) |
| OSH Park | **No assembly service.** Bare boards only | — | — |
| Eurocircuits | Yes (xlsx/CSV, comma or tab) | MPN, refdes, description, value, qty, package. Manufacturer and supplier part number optional | refdes, X, Y, rotation, Top/Bottom. Rotation zero follows IEC 61188-7 |
| Seeed Fusion | Yes | No header row. Columns are Designator, MPN or Seeed SKU, Qty, optional link | Designator, X, Y, rotation, side. Headers not stated |
| NextPCB | Yes | MPN, Designator, Quantity, plus a `Customer Supply` column (Y / DNP) | Designator, X, Y, rotation, side, or separate top/bottom files |
| Elecrow | Yes (CSV/XLS/XLSX) | Reference, MPN, Description, Quantity, DNP, Customer supplied (from the upload preview) | refdes, X, Y, rotation, Top/Bottom |
| Bittele (7pcb) | Yes | — | `RefDes, Layer, X, Y, Rotation`, **inches to 0.0001**, lower-left origin, rotation viewed from the top on both sides |

"Eisler" is taken to mean AISLER, the German fab. If you meant Eurocircuits, it has its own row.

## Per vendor

### JLCPCB

Formats: `.csv`, `.xls` or `.xlsx` for both files.

**CPL.** The header below is copied from JLC's sample sheet `Sample-CPL_JLCSMT.xlsx`:

```
Designator | Mid X     | Mid Y     | Layer | Rotation
C1         | 95.0518mm | 22.6822mm | T     | 270
R2         | 109.5996mm| 16.6443mm | B     | 0
```

- Units must be mm. The sample appends `mm` to each value, and plain numbers are also accepted.
- Layer is `T`/`B` or `Top`/`Bottom`. Top and bottom parts go in one file.
- Rotation is in degrees, with positive meaning counter-clockwise. The zero orientation is not stated.
  In practice JLC's library has its own zero for each part, so community tools carry a per-footprint
  correction for it (KiBot `JLCPCB Rotation Offset`, KiKit `JLCPCB_CORRECTION`, the Fabrication
  Toolkit `JLC Rotation Offset`). JLC's own advice is to fix the rotation in the CPL after seeing
  their preview.
- The origin is not stated. JLC lists a mismatch between the CPL origin and the Gerber origin as the
  most common error.
- Different designators must be more than 0.2 mm apart.
- JLC's KiCad guide says KiCad's own position-file headers (`Ref, PosX, PosY, Rot, Side`) have to be
  renamed to the names above.

**BOM.** The header below is copied from `Sample-BOM_JLCSMT.xlsx`:

```
Comment | Designator | Footprint          | JLCPCB Part #（optional）
15K     | R5,R6      | R0603              | C22809
```

- Each line groups designators, separated by commas with no space. A line can hold at most 200
  designators; split larger groups across rows.
- Designators are upper-cased, so `r1` and `R1` collide. A designator may appear only once.
- The part-number column is named `JLCPCB Part #（optional）` in the sample, with a full-width
  bracket. JLC's KiCad page calls it `LCSC PN` or `LCSC Part #`. Accept these variants.
- There is no DNP column. Designators that appear in the CPL but not in the BOM are reported at
  matching, and you click "Continue" to leave them unplaced.

### PCBWay

Formats: BOM in `.xls`, `.xlsx` or `.csv`. PDF is refused. Centroid in Excel, `.txt` or `.pos`.

**BOM.** The header below is copied from `Sample_BOM_PCBWay.xlsx`. It starts on row 6, below a title
block. Asterisks mark the required columns:

```
Item # | *Designator | *Qty | Manufacturer | *Mfg Part # | Description / Value | *Package/Footprint | Type | Your Instructions / Notes
2      | U2,U4       | 2    | Fairchild    | LM2904M     | IC OPAMP DUAL ...   | 8-SOIC             | DNS  |
```

- Designators are comma-separated, and the sample mixes `R14,R18` with `R16, R31`.
- `Type` is `SMD`, `THT`/thru-hole, or `DNS`. **DNS (do not stuff) is how DNP is marked.**
- Parts without an MPN, such as resistors and capacitors, need value and package. LEDs need colour.
- A designator must not repeat. Designator prefixes should match the part type.

**Centroid.** PCBWay's sample is the old Protel/Altium text layout:

```
Designator Footprint Mid X Mid Y Ref X Ref Y Pad X Pad Y TB Rotation Comment
```

- Only SMT parts belong in the centroid, so THT parts are left out.
- Units: the help page says mm, but the sample is in mil (`660.236mil`). Write mm.
- Side is `Top`/`Bottom`, or `T`/`B` in the sample's `TB` column. One help page asks for separate top
  and bottom files.
- The rotation convention and the origin are not stated.
- The number of designators must match the BOM, and the designators must match the silkscreen.

### AISLER

AISLER takes assembly data only from a native board file (KiCad, EAGLE, etc.) or ODB++. Its forum
says plain Gerbers cannot be assembled. A 2022 request for a generic BOM/XYRS import was declined,
on the grounds that separate files drift out of step with the board. A 2026 change made the BOM tab
say more plainly that a CSV BoM is not accepted.

What a writer can influence is the field AISLER reads for each symbol's MPN:

- KiCad: `MPN`, `Mpn`, `mpn` or `AISLER_MPN`. A part is assigned automatically only on an exact MPN
  match. If no MPN field is present, the Value field is matched instead.
- ODB++: `MPN`, `MPN1`, `MPN_1`, `ManufacturerPartNumber`, `Manufacturer_Part_Number`,
  `Manufacturer_Part_Number_1`, `Part Number`, `PartNumber`, `Part_Number`, `Bestellbezeichnung`,
  `Best. Nr.`, `Artikelnummer`, `Comment`, `VALUE`.
- "Smart Match" lets R, C, LED and D parts put parameters in the MPN field instead of a part number,
  e.g. `10k 0402 1%`.
- Orientation rules: pin 1 or A1 sets the orientation of parts with three or more pads. For two-pad
  parts, polarity comes from the designator prefix and the pad names.

### OSH Park

OSH Park makes bare boards only. Its docs and site have no assembly service, no named assembly
partner, and no BOM or XY upload. It takes `.kicad_pcb`, `.brd` or zipped Gerbers for fabrication.
Its store (store.oshpark.com) was not checked.

### Eurocircuits

- BoM and CPL are accepted as Excel or CSV, comma- or tab-delimited. Eurocircuits will not take a BoM
  from native CAD files. It does take the CPL from native EAGLE and KiCad boards.
- The BoM must have MPN, reference designators, full description, value, quantity and package.
  Manufacturer, supplier and supplier part number are optional.
- The CPL has one row per designator, with refdes, X, Y, rotation and `Top`/`Bottom`. The exact
  header strings appear only in screenshots and were not read.
- **Rotation reference is IEC 61188-7**: pin 1 at the lower left, positive rotation counter-clockwise.
  Eurocircuits contrasts this with IPC-7351 Level A, where pin 1 is at the upper left. This is the
  only vendor in the survey that names a zero-orientation standard.
- Rotations are not corrected automatically. The CPL editor flags pads that don't land on copper, and
  its "Mirror" tool maps 90° to 270°. It does not say whether a submitted file should already be
  mirrored for the bottom side.
- Units, origin and DNP handling are not stated.

### Other assemblers

- **Seeed Fusion.** The BoM has no header row, no merged cells and no totals. Its columns are
  Designator, MPN or Seeed SKU, Qty and an optional link. Designators are separated by commas only:
  `C1; C2` and `C1-C7` are misread. Leave out fiducials and test points, and leave out parts you will
  fit yourself (that is how DNP works there). The XY file covers SMT parts only, either with a side
  column or as separate top and bottom files.
- **NextPCB.** The BoM needs MPN, Designator and Quantity, plus a `Customer Supply` column holding `Y`
  or `DNP`. The centroid has one line per designator, with a side column or separate top/bottom
  files. THT parts are excluded.
- **Elecrow.** Its upload preview shows `Reference | MPN | Description | Original | Quantity |
  Purchase Link | DNP | Customer supplied`. The pick-and-place guide is a PDF that could not be read.
- **Bittele (7pcb).** This is the most precise written spec in the survey. The centroid is a CSV with
  RefDes, Layer, X, Y and Rotation. X and Y are in inches to four decimal places. The origin is the
  lower-left corner seen from the top, and it is the same for both sides. Rotation runs 0–360 and is
  measured as seen from the top for both sides, so the bottom view is not mirrored.
- **MacroFab and Screaming Circuits.** Both are significant US assemblers, but neither published
  spec could be reached. MacroFab's knowledge base returned 403 or a TLS error. Screaming Circuits
  keeps its spec in `.docx`/`.xlsx` guides that were not read. MacroFab's "XYRS" format, with
  separate size and populate columns, is commonly cited and worth chasing.

## De-facto conventions across vendors

No formal standard governs these files. In practice they are CSV or spreadsheets whose headers
descend from three CAD exports, which vendors either accept or ask you to rename to:

1. **Altium/Protel pick-and-place.** Gives `Designator`, `Footprint`, `Mid X/Y` (Altium now says
   "Center"), `Ref X/Y`, `Pad X/Y`, `TB`/`Layer`, `Rotation` and `Comment`. Units are chosen in the
   exporter (imperial or metric, with or without a suffix). A "Y-flip bottom side" option exists.
   JLC's `Mid X`/`Mid Y` and PCBWay's sample both come from here. Altium's current literal header
   strings were not confirmed.
2. **EAGLE `mountsmd.ulp`.** Writes `.mnt` (top) and `.mnb` (bottom), whitespace-separated with no
   header. Several vendors still list it.
3. **KiCad `.pos`.** Its headers (`Ref, Val, Package, PosX, PosY, Rot, Side`) are cited by JLC and
   NextPCB as needing renaming.

These points hold across the vendors:

- **Columns everyone needs.** Placement needs designator, X, Y, rotation and side. The BoM needs
  grouped designators, quantity, MPN (or a vendor part number), value or description, and package.
- **One placement row per designator, grouped BoM rows.** Designators in a BoM row are joined with
  `,` (Seeed rejects `;` and ranges). JLC caps a row at 200 designators.
- **Side spelling.** `Top`/`Bottom` and `T`/`B` are both widely accepted. A single file with a side
  column is accepted everywhere surveyed except PCBWay's older advice, which asks for separate files.
- **Units.** mm is the default for Asian fabs. Bittele wants inches. Writing the unit explicitly
  (either a suffix or `(mm)` in the header) is the safest choice, since a unit mix-up is one of the
  errors vendors list.
- **Origin.** No vendor fixes one numerically. What they require is that the XY origin matches the
  Gerber origin. Bittele adds that the origin is the board's lower-left corner.
- **Rotation.** Every vendor uses counter-clockwise degrees, but the zero orientation varies:
  - Eurocircuits uses IEC 61188-7, with pin 1 at the lower left.
  - IPC-7351 Level A puts pin 1 at the upper left.
  - JLC is effectively "whatever our library says", and the community keeps tables of corrections.
  - Bottom side: Bittele measures as seen from the top. Eurocircuits' tool mirrors (90↔270). Others
    don't say.

  An exporter therefore needs a per-footprint and per-vendor rotation offset hook, plus an explicit
  bottom-side convention.
- **DNP.** There is no common mechanism:
  - PCBWay puts `DNS` in `Type`.
  - NextPCB puts `DNP` in `Customer Supply`.
  - Elecrow has a `DNP` column.
  - JLC and Seeed want DNP parts omitted from the BoM, and JLC asks you to confirm the unmatched CPL
    rows.
- **THT parts.** Most vendors keep THT parts out of the placement file but keep them in the BoM if
  they are to be fitted.
- **Fiducials and test points.** Seeed excludes them from the BoM. PCBWay's sample keeps `_MARK`
  rows in the placement file.

### What this suggests for an exporter

One placement writer and one BoM writer, each driven by a small per-vendor profile, would cover
every vendor that accepts these files:

- Column names and order, plus aliases (e.g. JLC's part-number column).
- Delimiter and file type (CSV or xlsx), and whether there is a header row (Seeed has none).
- Units, and whether each value carries a unit suffix.
- Side tokens, and whether top and bottom go in one file or two.
- Whether THT parts and fiducials are included.
- How DNP is shown: omitted, a column value, or a separate column.
- How designators are joined, and the maximum per row.
- Rotation: a zero-orientation offset table and the bottom-side rule.

## Open gaps

- Exact header strings for Eurocircuits, Seeed, NextPCB and Elecrow. Their templates are images or
  unread files.
- MacroFab XYRS and Screaming Circuits specs. The sites could not be reached.
- An authoritative source for IPC-7351 versus EIA-481 tape orientation. None was found in this pass.

## Sources

- JLCPCB: [pick & place file](https://jlcpcb.com/help/article/pick-place-file-for-pcb-assembly),
  [BOM](https://jlcpcb.com/help/article/bill-of-materials-for-pcb-assembly),
  [advice for BOM/CPL](https://jlcpcb.com/help/article/advice-for-bom-and-cpl-files-preparation),
  [matching issues](https://jlcpcb.com/help/article/common-bom-and-cpl-matching-issues-and-explanations),
  [KiCad 8 guide](https://jlcpcb.com/help/article/how-to-generate-bom-and-centroid-files-from-kicad-8),
  [sample CPL](https://s3.amazonaws.com/helpscout.net/docs/assets/59f1de7804286313cffbb22c/attachments/5d83250e04286364bc8f4c5e/Sample-CPL_JLCSMT.xlsx),
  [sample BOM](https://s3.amazonaws.com/helpscout.net/docs/assets/59f1de7804286313cffbb22c/attachments/60ee4acd9e87cb3d0124d284/Sample-BOM_JLCSMT.xlsx)
- PCBWay: [assembly file requirements](https://www.pcbway.com/assembly-file-requirements.html),
  [SMT ordering guide](https://www.pcbway.com/smt_ordering_guide.html),
  [files requested](https://www.pcbway.com/helpcenter/pcb_assembly_ordering/What_files_are_requested_for_assembly_production_.html),
  [top 13 problems](https://www.pcbway.com/helpcenter/Assembly_files_problems/Top_13_suggestions_for_solving_PCB_Assembly_files_problems.html),
  [sample BOM](https://www.pcbway.com/img/images/pcbway/Sample_BOM_PCBWay.xlsx?v=1.1),
  [sample centroid](https://www.pcbway.com/img/images/pcbway/a-sample-of-PCBWay-Centroid-File.txt)
- AISLER: [documenting parts](https://community.aisler.net/t/documenting-parts/56),
  [generic BOM and PnP request](https://community.aisler.net/t/generic-bom-and-pnp/946),
  [KiCad](https://community.aisler.net/t/kicad/88),
  [tool support matrix](https://community.aisler.net/t/pcb-design-tool-support-matrix/103),
  [CSV BOM not accepted](https://community.aisler.net/t/please-improve-warning-that-csv-bom-is-not-accepted/5748),
  [orientation rules](https://community.aisler.net/t/component-orientation-and-polarity-rules-for-assembly/45)
- OSH Park: [docs](https://docs.oshpark.com/), [services](https://docs.oshpark.com/services/),
  [pre-order checklist](https://docs.oshpark.com/submitting-orders/preorder-checklist/)
- Eurocircuits: [BOM & CPL data](https://www.eurocircuits.com/technical-guidelines/pcb-assembly-guidelines/bom-cpl-data/),
  [upload CPL](https://www.eurocircuits.com/ec-smart-tools-user-guides/upload-cpl-data/),
  [upload BOM](https://www.eurocircuits.com/ec-smart-tools-user-guides/upload-bom-data/),
  [pin 1 / zero rotation](https://www.eurocircuits.com/technical-guidelines/pcb-assembly-guidelines/defining-pin-1-zero-point-rotation/),
  [CPL editor](https://www.eurocircuits.com/user-guides/visualizer-user-guides/cpl-editor-user-guide/)
- Seeed: [BOM](https://support.seeed.cc/portal/en/kb/articles/how-do-i-prepare-the-bill-of-materials-bom-file-for-seeed-fusion-pcba-orders),
  [XY](https://support.seeed.cc/portal/en/kb/articles/how-do-i-export-pcb-pick-and-place-xy-files-for-seeed-fusion-pcba-orders)
- NextPCB: [files explanation](https://www.nextpcb.com/helpcenter/files-explanation),
  [centroid export](https://www.nextpcb.com/helpcenter/how-to-export-centroid-files-for-pcb-assembly)
- Elecrow: [PCB assembly](https://www.elecrow.com/pcb-assembly.html)
- Bittele: [creating a centroid file](https://www.7pcb.com/blog/procedure-creating-centroid-file)
- Altium: [assembly data](https://www.altium.com/documentation/altium-designer/preparing-for-manufacture/output-jobs/assembly-data)
- Rotation corrections: [KiBot position notes](https://kibot.readthedocs.io/en/latest/notes_position.html),
  [KiKit JLCPCB](https://yaqwsx.github.io/KiKit/latest/fabrication/jlcpcb/),
  [Fabrication Toolkit](https://github.com/bennymeg/Fabrication-Toolkit)
