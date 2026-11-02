# Request: Design Rule Checking specification

We are adding design rule checking to kicad_rw, a clean-room library built
only from the specifications in this folder. `Design Rules File Format.md`
explains the custom-rule language and what each constraint means.
`Project File Format.md` and `PCB File Format.md` describe the project limits,
net classes and board items. None of them say what the checker itself must do.
Please write a new document, `Design Rule Checking.md`, in the same style as the
existing specifications. It should be complete and precise enough that two
independent implementations would report the same violations for the same board.

## What we need

### 1. Violation catalogue

For every check KiCad's board DRC runs:

- The stable identifier used as a key in `board.design_settings.rule_severities`
  (for example the key for a copper clearance violation).
- Its default severity (`error`, `warning` or `ignore`) when the project does not
  list it.
- Which constraint type or types it enforces, if any. Some checks, such as
  unconnected items or a malformed board outline, have no constraint.
- Any identifiers that are deprecated or aliased, and how a reader should treat
  them.

A table is fine for this part.

### 2. Where each requirement comes from

For each constraint the checker enforces, state the order in which the required
value is resolved. Cover custom rules in file order (already specified), net
classes, footprint and pad overrides, zone settings and the project `rules.min_*`
limits. Say which project limit each check falls back to, and what happens when
nothing sets a value. Say whether a project limit acts as a floor beneath custom
rules or is overridden by them. `Design Rules File Format.md — Clearance
resolution` already does this for `clearance`; we need the same for every other
constraint.

### 3. What each check compares and measures

For each check, specify:

- Which item kinds take part (tracks, arcs, vias, pads, zone fills or zone
  outlines, graphics, text, holes, footprints and courtyards), and on which
  layers. Say how padstacks and per-layer pad shapes are handled.
- Which pairs are tested: different nets only, the same net, any net, items
  within one footprint, and net-tie exemptions.
- The geometry used: exact outlines or approximations (and the tolerance, for
  example `max_error`), how hole shapes and plating are treated, and whether
  zones are measured by their fill or their outline.
- The exact comparison: whether a distance equal to the minimum passes, and any
  epsilon.
- Whether one root cause produces one violation or several, and how duplicates
  are merged.

Please give particular detail on the areas we cannot reliably infer:

- **Edge clearance:** the Edge.Cuts outline compared with its strokes, the legacy
  stroke-based mode, milled slots and oval holes, items outside the outline, and
  what counts as a malformed outline.
- **Connectivity:** which items connect to which (overlapping copper per layer,
  vias, through-hole pads, zone fills and thermal spokes, net ties), the
  definition of "unconnected items", dangling tracks and vias, isolated copper,
  and copper touching a different net (shorts).
- **Courtyards:** what counts as overlap, missing or malformed courtyards, and
  the behaviour on the front and back sides.
- **Silkscreen:** what silk is checked against (other silk, mask openings, pads,
  the board edge), and whether footprint text and graphics are included.
- **Solder mask:** how mask openings are built from expansion values, and the
  definitions of sliver and bridged mask (`solder_mask_sliver`, `bridged_mask`).
- **Thermals:** how resolved spokes are counted for `min_resolved_spokes`, and the
  definition of a starved thermal.
- **Length and skew:** what counts toward a net's length (tracks, vias with
  `use_height_for_length_calcs`, pad-to-die lengths), how skew groups are formed,
  diff-pair coupling and uncoupled length, and net chains and stubs.
- **Creepage and return path:** the algorithm, if KiCad's DRC implements them.
- **Footprint checks:** library parity, duplicate references and footprint
  attributes, if DRC reports these.

### 4. Preconditions

Say whether DRC refills zones first, or uses the stored fills and reports
unfilled or stale zones. Say how keep-out zones and `disallow` interact. Give the
layers and item states that are skipped (hidden layers, locked items, DNP or
excluded footprints).

### 5. Exclusions and reporting

- The format of `drc_exclusions` entries, and how an entry is matched to a
  violation (identifier, item UUIDs, position, and whether item order matters).
- The information a violation carries: items, position, layer, measured value
  and required value, and the rule or source of the requirement. Include the
  standard message wording if it is stable.
- Where markers are placed, if markers or the report file format are part of the
  specification.

## Format notes

- Use the conventions of the existing documents (`KiCad File-Format
  Conventions.md`): millimetres, the names used in the PCB and project specs, and
  links to existing sections instead of repeating them.
- Where KiCad's behaviour is a historical quirk, describe the quirk and mark it
  as compatibility behaviour, as the other specifications do.
- If some check is out of scope or unstable between versions, say so explicitly
  rather than omitting it, so that we know it is a deliberate gap.
