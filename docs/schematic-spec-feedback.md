# Feedback on `Schematic File Format.md`

There are no open questions. kicad_rw implements the current specification,
including the fourth-round confirmations:

- A missing image `scale` means `1`. A converted scale of exactly `1` is
  omitted.
- A PNG `pHYs` record with unit `0` declares only an aspect ratio, so the
  resolution is absent and `P = Pold = 300`.

The omission rule applies only to scales that are actually converted (images in
files before 20260623 that libpng or libjpeg can read). An explicit `(scale 1)`
in a current file, or on an image no decoder can read, is preserved unchanged.

---

Tested against hand-written fixtures in `tests/data/full.kicad_sch`, and against
small PNG/JPEG images produced by an independent encoder, using the cases in
`tests/test_schematic.cpp`. Not yet tested against real KiCad schematics.
