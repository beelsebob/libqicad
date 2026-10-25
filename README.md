# kicad_rw

A clean-room C++23 library for reading, validating and writing KiCad files,
implemented solely from the format specification in
`~/Documents/KiCad Format` (no KiCad source code was consulted).

Supported formats (the only ones currently specified):

| File | Model | Format version |
| --- | --- | --- |
| `*.kicad_pro` (portable project settings, JSON) | `kicad::Project` | schema 4 |
| `*.kicad_prl` (per-user local state, JSON) | `kicad::LocalState` | schema 7 |
| `*.kicad_pcb` (board, S-expression) | `kicad::Board` | reads ≤ 20261018 |
| `*.kicad_sch` (schematic, S-expression) | `kicad::Schematic` | reads ≤ 20261015 |
| `*.kicad_dru` (custom design rules) | `kicad::CustomRules` | version 2 |

A generic, lossless S-expression layer (`kicad/sexpr.hpp`) underlies the board,
schematic and design-rules codecs and can be used on its own. Value types shared by both
(points, strokes, text effects, paper, title blocks, groups) are in
`kicad/drawing.hpp`.

## Building

Requires CMake ≥ 3.25, a C++23 compiler with `<expected>`, nlohmann_json ≥ 3.11
(found with `find_package`, or downloaded when `KICAD_RW_FETCH_JSON=ON`), libpng
and libjpeg (used only to read image resolution when old schematics are
upgraded).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build && ctest --test-dir build
```

Options: `KICAD_RW_BUILD_TESTS`, `KICAD_RW_BUILD_TOOLS`, `KICAD_RW_WARNINGS_AS_ERRORS`,
`KICAD_RW_FETCH_JSON`, `KICAD_RW_WITH_JPEG` (default on; when off, JPEG images in
old schematics keep their stored scale). The library installs a CMake package:
`find_package(kicad_rw)` → `kicad_rw::kicad_rw`.

## Usage

```cpp
#include <kicad/kicad.hpp>

auto project = kicad::read_project("board.kicad_pro");      // Result<Project>
if (!project) {
    std::println("{}: {}", kicad::to_string(project.error().code), project.error().message);
    return;
}
for (const auto& cls : project->net_settings->classes.value_or({}))
    std::println("{} clearance={}", cls.name, cls.clearance.value_or(0.0));

project->text_variables.emplace()["REV"] = "C";
if (auto written = kicad::write_project("board.kicad_pro", *project); !written)
    /* written.error() */;
```

Boards work the same way:

```cpp
auto board = kicad::read_board("board.kicad_pcb");          // Result<Board>
for (const auto& item : board->items)
    if (std::holds_alternative<kicad::Via>(item)) {         // typed objects...
        const auto& via = std::get<kicad::Via>(item);
        std::println("via at {} {}", via.at.x, via.at.y);
    }
// ...and untyped forms (text, dimensions, tables, ...) are sexpr::Node items.
```

### Command-line tools

`kicad_show` reads a project, board, schematic or design-rules file and displays its contents. Every value present is
shown, with units (mm, mils, ps, Hz, internal units), enumeration names and the ERC
pin map as a grid. Members the library preserves but does not interpret are listed
as `[unknown]` (projects) or as compact S-expressions marked `[kept verbatim]`
(boards). Pass `--normalized` (or `--json` for projects) to print the validated
document as the library writes it, and `--lenient` to show a file that has invalid
values (they are reported as warnings on stderr).

```bash
./build/kicad_show path/to/project.kicad_pro
```

`kicad_rw_tool` validates or round-trips any of the five file types:

```bash
./build/kicad_rw_tool validate path/to/project.kicad_pro path/to/project.kicad_prl
```

```bash
./build/kicad_rw_tool roundtrip --lenient in.kicad_pro out.kicad_pro
```

## Design

* **Errors.** Every fallible call returns `std::expected<T, kicad::Error>`.
  `Error` holds an `ErrorCode` enumerator and a message that begins with the JSON
  Pointer of the offending value, e.g.
  `/net_settings/classes/0/clearance: number -0.1 is out of range (must be >= 0)`.
* **Strict by default.** Wrong JSON types (including `null` for a defined member,
  except the four nullable `net_settings` maps), bad enumeration strings, wrong
  array dimensions, duplicate JSON member names, duplicate net-class names and
  missing required members all fail. Numbers are read permissively: no range
  checks, and numeric enumerations (pin-map cells, profile `type`) keep values
  outside the defined set. UUID-like strings, colours and layer names are opaque.
  Applications diagnose or clamp values when they use them.
* **Lenient on request** (`ReadOptions{.validation = Validation::Lenient}`): problems
  are returned as `ReadResult::diagnostics`. An invalid object member is moved
  verbatim into that object's `extra` (so it is written back unchanged); an invalid
  array element or map entry is dropped.
* **Lossless.** Every model object has an `extra` JSON object holding members the
  library does not interpret, and they are written back. Optional members are
  `std::optional`, so absent stays absent.
* **Validated writes.** The writer re-validates the JSON it produces with the same
  rules as the reader. It always writes standard JSON (comments are accepted on read),
  retains an existing root `meta.version` (writing the current version only when it
  is missing), refuses to discard a newer schema version (in the model or in the
  file being overwritten) unless `allow_version_downgrade` is set, and replaces files
  atomically. `Project::make_new()` contains what a minimal writer emits: `meta`,
  `text_variables` and `net_settings`. `validate_project()` / `validate_local_state()` list
  every problem at once.
* No raw pointers or manual memory management.

## Specification status

Implemented from the current `Project File Format.md`, including every member it
names. Notes:

* `net_colors`, `netclass_assignments`, `net_chain_classes` and `net_chain_netclasses`
  may be `null`, meaning empty. Such a map reads as an empty map and is recorded in
  `NetSettings::null_maps`; it is written back as `null` until it gains entries. Any
  other non-object value for these maps is a type error.
* Unknown members are preserved at every level, including unknown `td_*` teardrop
  members of any type.
* Constraints still enforced because the specification states them: `erc.pin_map`
  is 12×12; severity strings are `ignore`/`warning`/`error`; `ALL`/`ANY`; condition
  kinds and decimal suffixes; non-empty bus alias names and members; two-element
  legacy `sheets`/`boards` entries; `visible_items` is an array whose `none` element
  must be its only element.
* `visible_layers` is a `LayerSet` (`std::bitset<128>`, bit N = layer ID N). It is
  read from hexadecimal in either case, with underscores ignored and no `0x`
  prefix, and written as 32 lowercase digits grouped by eight with underscores
  (e.g. `00000000_00000000_00000008_82002663`).

**Still unnamed:** the specification says the intersheet-reference prefix and suffix
in `schematic.drawing` are strings but does not give their member names, and the
members of `defaults.zones` and `defaults.dimensions` are described only by kind
(they are read as `ScalarGroup`). These are preserved, not typed.

## Board format (`.kicad_pcb`) notes

* **Lexical layer.** Implements the specification's grammar: double-quoted strings
  with the listed escapes (no raw line breaks), atoms, the number grammar,
  whole-line `#` comments (preserved), and the `|` atom rule from format 20240706.
  Errors carry a `line L, column C` location; board errors also give a form path
  such as `kicad_pcb/footprint[0]/pad[1]/size`.
* **Typed:** header (`version`, `generator`, `general`, `paper`/`page`, `title_block`),
  layer definitions, board properties, net definitions, footprints (`module`
  accepted) with their properties, `fp_text`, graphics, pads, zones and groups,
  board graphics (`gr_line` … `gr_ellipse_arc`), `segment`, `arc`, `via`, zones
  and groups. Text effects, strokes and fills are typed where they occur.
* **Kept verbatim** (as `sexpr::Node`, in place): `setup` and its stackup, board
  text/text boxes, dimensions, tables, images, barcodes, targets/points/grid items,
  constraints, generated objects, variants, net chains, embedded resources, 3D
  models, pad `primitives`/`padstack`, and every unknown member of a typed form.
* **Older boards are converted on read** (the specification's writer policy:
  saving upgrades to the current format). The model always holds current-format
  data and `Board::version` records the source version. Conversions, each selected
  by the declared version:
  - `page` → `paper` (before 20200512) and `module` → `footprint` (before 20201115);
    the other spelling is an error for that version;
  - legacy arcs `(start C) (end S) (angle A)` (through 20210925) → start S, mid and
    end obtained by rotating S about C by A/2 and A, in `gr_arc`/`fp_arc` anywhere
    in the tree;
  - code-only `(net CODE)` (non-pad) and `(net CODE NAME)` (pads), before 20251028,
    → `(net "NAME")` via the board's net table;
  - graphic `(width W)` (before 20211229) → `(stroke (width W) (type solid))`, for
    `gr_*`/`fp_*` shapes only (tracks, pads and dimensions keep their `width`);
  - group `id` → `uuid` (20200811–20231214); `tstamp` → `uuid` on typed objects;
  - footprint `(at X Y R)` (before 20260616) → `(transform (translate X Y) (rotate R)
    (scale 1 1))`; text angles become relative to R, and footprint-zone outlines are
    mapped from board coordinates into the footprint frame. A footprint containing
    `fp_text_box` or `point` (whose legacy frame is unspecified) is kept verbatim and
    makes writing fail with `ConversionRefused`.
  Presence-only booleans are accepted on typed fields and written as `yes`/`no`.
* **Writing:** always declares format 20261018 and current spellings (`uuid`,
  `(net NAME)`, `yes`/`no`), strings quoted, keywords as atoms, shortest exact
  decimal numbers. A board read from a newer version is refused unless
  `allow_version_downgrade` is set.
* **Rotation convention:** x′ = x·cos a − y·sin a, y′ = x·sin a + y·cos a on the
  stored coordinates, so a positive angle is clockwise on screen (Y grows
  downward); this applies to arc sweeps, `at` angles and footprint transforms.
  Converted coordinates are rounded to 1e-6 mm.

## Schematic format (`.kicad_sch`) notes

Implemented from `Schematic File Format.md`; see
[docs/schematic-spec-feedback.md](docs/schematic-spec-feedback.md) for what the
specification still needs.

* **Typed:** everything with a layout in the specification:
  - header and metadata, plus `sheet_instances`, `symbol_instances`,
    `embedded_fonts` and `embedded_files` (the base64 chunks between the `|`
    atoms are kept as they are; the payload is not decompressed);
  - library symbols: `extends`, `power`, `pin_names`, `pin_numbers`,
    `body_styles`, flags, properties, and bodies with graphics, text, text boxes
    and pins with alternates; `body_unit_and_style()` decodes body names
    (`LIBRARY-ID_UNIT_STYLE`, with the full `lib:item` ID);
  - placed symbols with their pins and `instances`, and sheets with their pins
    and `instances`;
  - wires and buses, all seven shapes including line endings, junctions,
    no-connects, bus entries, text and the four label kinds;
  - text boxes, tables and cells, images, rule areas, groups, bus aliases and
    net chains.

  `custom_property`, `locked`, `fields_autoplaced` and effects `hyperlink` are
  typed where the layouts allow them.
* **Kept verbatim:** variant lists, embedded-file records without a name or with
  an unknown type, and every unknown member (including a `uuid` on a library
  pin, which has none, and `tstamp`, which is not a schematic spelling).
* **Validation:** strict by default. UUIDs are required in current files.
  Placed-symbol `unit`, `body_style` and the five assembly flags are required at
  version 20261015. Values are not range-checked.
* **Upgrades on read:**
  - `page` → `paper`;
  - `unconnected` → `no_connect`;
  - a literal `~` becomes an empty property or pin string (before 20250318);
  - bare `hide` is accepted where the specification allows it, and absent-value
    `show_name`, `do_not_autoplace`, `locked` and `fields_autoplaced` mean yes;
  - field `id` is inert and dropped (any version);
  - old `~TEXT~` overbars become `~{TEXT}` in text, labels, sheet pins, pin
    names and numbers and Value fields (before 20210606), and in bus aliases
    (before 20210621);
  - text box `start`/`end` → `at` (angle 0)/`size`;
  - the first format's sheet fields are renamed to `Sheetname`/`Sheetfile`;
  - new UUIDs are allocated for files that predate them, including the root, and
    the untrusted 20210126 placed-pin UUIDs are reallocated;
  - `default_instance` (from 20220404) is copied to the symbol's Reference,
    Value and Footprint fields and unit, and not written;
  - instance `value`/`footprint` (before 20221126) move to the symbol's fields;
  - root `symbol_instances` (older files) and root `sheet_instances` (before
    20221110; paths before 20221002 prefixed with the root UUID) move to the
    symbols and sheets they name, under `ReadOptions::project_name`. A field the
    symbol lacks is added hidden at the symbol's position. Entries naming
    objects in other files stay at the root;
  - variant `in_bom` is inverted (before 20260306).
  - image scales (before 20260623) are converted to keep the displayed size,
    using the horizontal resolution libpng (PNG `pHYs`) or libjpeg (JFIF
    density) reports; a PNG `pHYs` with unit 0 (aspect ratio only) counts as no
    resolution. A missing scale counts as 1, and a converted scale of exactly 1
    is omitted. An image neither library can read keeps its stored scale.

  Every conversion the specification requires is implemented, so
  `Schematic::upgrade_blockers` stays empty and old files write in the
  current format.
* **Writer policy:** the version is always 20261015. Labels, placed symbols and
  library pins must have cardinal angles; non-cardinal angles are kept on read
  but rejected by strict writing.

## Custom design-rules format (`.kicad_dru`) notes

Implemented from `Design Rules File Format.md`; see
[docs/design-rules-spec-feedback.md](docs/design-rules-spec-feedback.md) for the
questions the specification still leaves open and the choices made meanwhile.

```cpp
auto rules = kicad::read_custom_rules("board.kicad_dru");   // Result<CustomRules>
for (const kicad::DrcRule* rule : rules->rules())
    for (const auto& c : rule->constraints)
        if (c.type == kicad::DrcConstraintType::Clearance && c.min)
            std::println("{}: clearance {}", rule->name, *c.min); // "0.2mm", "1.5mm + 2mm"
```

* **Lexical layer.** The S-expression reader with every `sexpr::ParseOptions`
  member set: an unrecognised backslash sequence (including `\x` without a
  hexadecimal digit) keeps its backslash, an octal escape above `\377` keeps its
  low eight bits, and a list may begin with `(` (grouping parentheses in values).
  A raw line break ends a quoted atom as unterminated; `"a"b` is an error.
  Whole-line `#` comments are preserved; an inline `#` is part of an atom.
* **Typed:** the version, rules (name, condition, layer selector, severity),
  and every constraint form: numeric constraints with `min`/`opt`/`max` and
  skew's `within_diff_pairs`, `min_resolved_spokes`, `zone_connection`,
  `disallow`, `via_dangling`, `bridged_mask`, `assertion` and `return_path`.
  `CustomRules::items` keeps rules and comments between them in order; comments
  before a constraint stay with it; other comments in a rule go to its `extra`.
  A repeated `condition` is accepted (all are validated) and the last one is kept.
* **Values** are kept as written: the tokens of `min`/`opt`/`max` with their
  original whitespace, nested lists becoming grouping parentheses, quoted tokens
  decoded. They are parsed as the numeric expression language (digit-leading
  decimals, no exponent, no `%`; units `mm`, `mil`, `in`, `deg`, `fs`, `ps`) and
  checked only as KiCad checks them: unitless types (`hole_aspect_ratio`,
  `microvia_stack_depth`, `track_angle`, `via_count`) refuse every unit, only
  `length`, `net_chain_length`, `stub_length` and `skew` accept time units, and
  the other (general-evaluator) types, `solder_paste_rel_margin` included, refuse
  a lone unscaled number such as `0`, `(1)` or `+1` ("missing units"). Everything
  else is accepted, including `-1`, `2 * 3`, `1mil + 1`, `45deg` in a length
  constraint, non-numeric results and unlike units in comparisons and
  arithmetic. Strict writing refuses a general-evaluator value with a number
  lacking a unit, so neither a lone number nor the `-1` loophole is written. A
  relative paste margin therefore cannot be written portably: strict writing
  refuses it, and lenient writing keeps it exactly as read (it is never dropped
  or turned into `solder_paste_abs_margin`). `analyze_drc_value()`
  and `check_drc_value()` expose this; values are computed in mm, ps or degrees
  where they are determined.
* **Conditions and assertions** are validated on read with
  `check_drc_expression()`: their syntax, `A`, `B`, `AB` (with or without a
  member), `L` and `L.Layer`, `A.Parent`/`B.Parent`, properties, registered
  function names (case-insensitive, with the deprecated `memberOf` and `inside*`
  spellings), single-quoted strings without escapes, case-insensitive `null`,
  numbers with any of the six units, and non-associative comparisons. `$` is
  only valid inside a string: a `${Class:name}` selector selects footprints in
  a quoted argument of `memberOfFootprint` or a courtyard function, and is
  ordinary literal text in any other string. Function arguments are not checked, as KiCad
  does not check them statically. `drc_arity()` gives each constraint type's
  arity: a condition naming `B` is refused with single-item types, and `AB` too
  except for `length`, `net_chain_length` and `skew`; assertions refuse both.
  An empty assertion is accepted.
* **Semantic diagnostics.** `diagnose_custom_rules()` lists what a strict
  semantic validator may report about rules KiCad loads: ineffective value
  clauses, values without units or of the wrong dimension, inferred or mixed
  units, non-numeric values, function calls not matching the documented
  signatures, deprecated function spellings, empty assertions and unvalidated
  rules. `kicad_show` prints them as notes.
* **Text variables.** KiCad expands project text variables before parsing. With
  `ReadOptions::text_variables` (project-defined and any built-in names such as
  `PROJECTNAME`) the reader does the same: once, case-sensitively, on every line
  including comments, leaving the `${Class:name}` selector alone; an unresolved
  variable is an error except on a comment line.
  Without them, a rule that uses a variable is kept exactly as written as a
  `DrcUnexpandedRule`, not validated, and written back unchanged.
* **Validation:** strict by default. Rejected: a missing or misplaced version, an
  unknown top-level form or rule clause, a duplicate constraint type (deprecated
  spellings count as their current type), layer or severity, quoted constraint or
  severity keywords (item kinds and `zone_connection` values may be quoted; a
  quoted layer is always a layer name), malformed constraint forms, invalid
  expressions and values. Value clauses a type does not use are accepted;
  `intended_value_clauses()` tells them apart.
* **Lenient reading** keeps what it cannot interpret verbatim: an unknown
  top-level form, and a rule whose name, condition, layer or severity is invalid
  (so that it is never applied more broadly than written), stay as `sexpr::Node`
  items; an invalid constraint or unknown clause goes to its rule's `extra`.
  Strict writing refuses kept material.
* **Writer policy:** always `(version 2)` first (a newer declared version is
  refused unless `allow_version_downgrade`), current constraint spellings, rule
  names, conditions, assertions, layer and net names quoted, keywords unquoted,
  value expressions unquoted when they are one atom and quoted otherwise, at most
  one condition and no empty one, no octal escapes, and a final newline. A
  negative spoke count, a return path without a layer or with undocumented
  options, a general-evaluator value with a number lacking a unit and members a
  constraint type does not use are refused by strict writing.
