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
| `*.kicad_sch` (schematic, S-expression) | `kicad::Schematic` | reads ≤ 20261015 (initial spec) |

A generic, lossless S-expression layer (`kicad/sexpr.hpp`) underlies the board
and schematic codecs and can be used on its own. Value types shared by both
(points, strokes, text effects, paper, title blocks, groups) are in
`kicad/drawing.hpp`.

## Building

Requires CMake ≥ 3.25, a C++23 compiler with `<expected>` and nlohmann_json ≥ 3.11
(found with `find_package`, or downloaded when `KICAD_RW_FETCH_JSON=ON`).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build && ctest --test-dir build
```

Options: `KICAD_RW_BUILD_TESTS`, `KICAD_RW_BUILD_TOOLS`, `KICAD_RW_WARNINGS_AS_ERRORS`,
`KICAD_RW_FETCH_JSON`. The library installs a CMake package:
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

`kicad_show` reads a project, board or schematic file and displays its contents. Every value present is
shown, with units (mm, mils, ps, Hz, internal units), enumeration names and the ERC
pin map as a grid. Members the library preserves but does not interpret are listed
as `[unknown]` (projects) or as compact S-expressions marked `[kept verbatim]`
(boards). Pass `--normalized` (or `--json` for projects) to print the validated
document as the library writes it, and `--lenient` to show a file that has invalid
values (they are reported as warnings on stderr).

```bash
./build/kicad_show path/to/project.kicad_pro
```

`kicad_rw_tool` validates or round-trips any of the three file types:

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
  - header and metadata, plus `sheet_instances`, `symbol_instances` and
    `embedded_fonts`;
  - library symbols: `extends`, `power`, `pin_names`, `pin_numbers`,
    `body_styles`, flags, properties, and bodies with graphics, text, text boxes
    and pins with alternates; `body_unit_and_style()` decodes body names;
  - placed symbols with their pins and `instances`, and sheets with their pins
    and `instances`;
  - wires and buses, all seven shapes including line endings, junctions,
    no-connects, bus entries, text and the four label kinds;
  - text boxes, tables and cells, images, rule areas, groups, bus aliases and
    net chains.

  `custom_property`, `fields_autoplaced` and effects `hyperlink` are typed where
  the layouts allow them.
* **Kept verbatim:** variant lists, `embedded_files`, and every unknown member.
* **Validation:** strict by default. UUIDs are required in current files.
  Placed-symbol `unit`, `body_style` and the five assembly flags are required at
  version 20261015. Values are not range-checked.
* **Upgrades on read:**
  - `page` → `paper`;
  - `unconnected` → `no_connect`;
  - a literal `~` becomes an empty property or pin string (before 20250318);
  - bare `hide` is accepted where the specification allows it;
  - field `id` is dropped (before 20220929);
  - text box `start`/`end` → `at`/`size`;
  - the first format's sheet fields are renamed to `Sheetname`/`Sheetfile`;
  - new UUIDs are allocated for files that predate them, including the root, and
    the untrusted 20210126 pin UUIDs are regenerated.
* **Conversions that block writing.** The specification requires these but does
  not say how to do them. Each is recorded in `Schematic::upgrade_blockers`, and
  writing fails with `ConversionRefused`:
  - overbar notation (before 20210621);
  - historical instance-data locations (before 20221126);
  - legacy `symbol_instances` migration;
  - image scale (images before 20260623);
  - variant-list rewriting (variants before 20260326).
* **Writer policy:** the version is always 20261015. Labels, placed symbols and
  library pins must have cardinal angles; non-cardinal angles are kept on read
  but rejected by strict writing.
