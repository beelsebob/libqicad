# Feedback on `Footprint File Format.md` (and `PCB File Format.md`)

There are no open questions. kicad_rw implements the current specifications,
including the seventh-round answers:

- **Legacy PPI.** The decoder's horizontal resolution is truncated to an
  integer before conversion, in pixels per inch as well as pixels per
  centimetre.
- **BMP resolution.** kicad_rw reads a BMP's resolution from its header and
  reports it in pixels per centimetre, the unit its decoder exposes. It
  therefore takes the pixels-per-centimetre path.
- **Converted image scales.** They are written as the shortest decimal that
  round-trips.
- **Footprint images.** They use the same conversion, selected by the
  footprint's effective version.
- **Typed 3D bodies.** A `model` whose first child is `(type ...)`, of any
  type, is kept verbatim. It is never read as a path model, and it is refused
  on `20260206` output. Strict reading does not report unknown body types
  separately, so such files stay readable losslessly.
- **Arcs in cached fills.** `arc` records in `filled_polygon` outlines are
  mapped like those in `polygon` outlines.

## Summary of the implementation

- **Versions.** Boards and footprints share one version sequence. kicad_rw
  reads up to `20261018` and writes `20260206`. Saving a later input is a
  downgrade that must be requested explicitly.
- **Written forms.** Every later-milestone form is refused on output, typed
  or kept verbatim. The exceptions are bold stroke-font thickness and image
  scales, which are converted to the written meaning when read.
- **Footprint frames.** Footprint children are held in the footprint's own
  frame and written back under `(at X Y [ANGLE])`. Legacy children that can't
  be mapped (text boxes, unknown zone outline records) stay as read, under
  their recorded placement.
- **Library writing.** The library writer follows KiCad's standard library
  serialization. Set `WriteOptions::keep_board_instance_data` to keep the
  members that belong to a placed footprint.

---

Tested against the hand-written fixtures `tests/data/full.kicad_mod` and
`tests/data/full.kicad_pcb`, using the cases in `tests/test_footprint.cpp` and
`tests/test_board.cpp`. Not yet tested against real KiCad files.
