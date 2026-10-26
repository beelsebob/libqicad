# kicad_rw

A clean-room C++23 library for reading, validating and writing KiCad files,
implemented solely from the format specification in
`~/Documents/KiCad Format` (no KiCad source code was consulted).

Supported formats (the only ones currently specified):

| File | Model | Format version |
| --- | --- | --- |
| `*.kicad_pro` (portable project settings, JSON) | `kicad::Project` | schema 4 |
| `*.kicad_prl` (per-user local state, JSON) | `kicad::LocalState` | schema 7 |
| `*.kicad_pcb` (board, S-expression) | `kicad::Board` | writes 20260206, reads ≤ 20261018 |
| `*.kicad_mod` (footprint library item, S-expression) | `kicad::Footprint` | writes 20260206, reads ≤ 20261018 |
| `*.pretty` (footprint library directory of `.kicad_mod` items) | `kicad::FootprintLibrary` | none (each item has its own) |
| `*.kicad_sch` (schematic, S-expression) | `kicad::Schematic` | reads ≤ 20261015 |
| `*.kicad_sym` (symbol library, S-expression) | `kicad::SymbolLibrary` | writes 20261015, reads ≤ 20261015 |
| `*.kicad_symdir` (symbol library directory of `.kicad_sym` members) | `kicad::SymbolLibraryDirectory` | none (each member has its own) |
| `*.kicad_dru` (custom design rules) | `kicad::CustomRules` | version 2 |
| `fp-lib-table`, `sym-lib-table` (library tables) | `kicad::LibraryTable` | writes 7, reads any |
| `*.kicad_wks` (worksheet / drawing sheet, S-expression) | `kicad::Worksheet` | writes 20231118, reads ≤ 20231118 and legacy `page_layout` |
| `*.kicad_jobset` (jobset, JSON) | `kicad::Jobset` | schema 1 |
| `*.kicad_dbl` (database library descriptor, JSON) | `kicad::DatabaseLibrary` | writes 1, reads 0 and 1 (newer read as 1) |
| `*.kicad_block` (design block directory: schematic, board, JSON metadata) | `kicad::DesignBlock` | none (each payload has its own) |
| `*.kicad_blocks` (design-block library directory of `.kicad_block` blocks) | `kicad::DesignBlockLibrary` | none |

The board, footprint, schematic, symbol-library, design-rules and worksheet
codecs share an internal, lossless S-expression layer; it is not part of the
API, which deals only in typed structs. Value types shared by these formats
(points, strokes, text effects, paper, title blocks, groups, tables, embedded
files) are in `KiCad/Drawing.hpp` and `KiCad/EmbeddedFiles.hpp`. A form the
library does not type is held as an opaque `kicad::Unrecognized` (its keyword
and its text are readable) and a `#` comment line as `kicad::Comment`
(`KiCad/Unrecognized.hpp`); both are written back as they were read.

`KiCad/Vector.hpp` provides `kicad::Vector<N, T>`, a fixed-size vector of `N`
elements of arithmetic type `T` with element access by index or by name (`x()`
… `w()`, `r()` … `a()`, `red()` … `alpha()`), scalar and piecewise arithmetic,
dot and cross products, magnitude, normalising, angles, hashing and
`toString`, and the common `Vector2f` … `Vector4d`, `Point2f` … `Point4d`,
`Color3u8` … `Color4f` aliases.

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
#include <KiCad/KiCad.hpp>

auto project = kicad::Project::read("board.kicad_pro");      // Result<Project>
if (!project) {
    std::println("{}: {}", kicad::toString(project.error().code), project.error().message);
    return;
}
for (const auto& cls : project->netSettings()->classes.value_or({}))
    std::println("{} clearance={}", cls.name, cls.clearance.value_or(0.0));

project->textVariables().emplace()["REV"] = "C";
if (auto written = project->write("board.kicad_pro"); !written)
    /* written.error() */;
```

Boards work the same way:

```cpp
auto board = kicad::Board::read("board.kicad_pcb");          // Result<Board>
for (const auto& item : board->items())
    if (std::holds_alternative<kicad::board::Via>(item)) {         // typed objects...
        const auto& via = std::get<kicad::board::Via>(item);
        std::println("via at {} {}", via.at.x, via.at.y);
    }
// ...and forms the library does not type are kicad::Unrecognized items.
```

Each document type (`Board`, `Schematic`, `Project`, ...), and the top-level
`Footprint` and `Symbol` (the definitions: a footprint's pads and graphics, a
symbol's body, pins and fields), is a class whose members are reached through
accessors: `board.items()` gives a reference to
edit in place, and `board.setItems(...)` replaces the member. `Board`,
`Schematic`, `Footprint`, `SymbolLibrary` and `CustomRules` derive from
`KiCadFile`, which holds the `#` comment lines before and after the file's
content (`leadingComments()`, `trailingComments()`). A
default-constructed document is a new one, ready to be written: `Board()`,
`SymbolLibrary()` and `Worksheet()` are at the current format version with this
library as the generator (`Generator::currentLibKiCadRw`: `kicad_rw` and its
version), `Schematic()` also has a fresh root UUID, `Project()` and
`LocalState()` hold what a minimal writer emits, and `Footprint(name)` and
`LibraryTable(kind)` take what a new one needs. The structs inside them
(`board::Pad`, `schematic::SymbolBody`, ...) stay plain aggregates, among them
the placed forms: `board::FootprintInstance` (a board's copy of a footprint and
its placement), `schematic::SymbolInstance` (a symbol placed on a sheet,
naming its definition) and `schematic::SymbolSheetInstance` (a placed
symbol's annotation in one use of its sheet).

Members kept only for older files are set apart, so that code using them says
so: a document's are behind `_legacy()` (`project._legacy().sheets()`,
`schematic._legacy().symbolInstances()`, `library._legacy().host()`), and a
plain struct's are in its `_legacy` member (`pad._legacy.dieDelayLength`,
`net._legacy.code`, `settings._legacy.libraryDirectory`). They are read and written back
as the format requires, but new code should not create them.

### Command-line tools

`kicad_show` reads a project, board, footprint, schematic, symbol-library, design-rules, worksheet, jobset or database-library file, a library table (`fp-lib-table`, `sym-lib-table`), a footprint (`.pretty`) or symbol (`.kicad_symdir`) library directory, or a design block (`.kicad_block`) or design-block library (`.kicad_blocks`), and displays its contents. Every value present is
shown, with units (mm, mils, ps, Hz, internal units), enumeration names and the ERC
pin map as a grid. Members the library preserves but does not interpret are listed
as `[unknown]` (projects) or as compact S-expressions marked `[kept verbatim]`
(boards). Pass `--normalized` (or `--json` for projects) to print the validated
document as the library writes it, and `--lenient` to show a file that has invalid
values (they are reported as warnings on stderr).

```bash
./build/kicad_show path/to/project.kicad_pro
```

`kicad_rw_tool` validates or round-trips any of the ten file types (footprints
keep their pads' net assignments and their children's UUIDs), library tables, footprint library directories (whose items
are written in library context into the output directory) and symbol library
directories (any directory named `*.kicad_symdir`; written member by member
into the output directory, leaving its other files alone), design blocks
(`*.kicad_block`) and design-block libraries (`*.kicad_blocks`; blocks that
could only be read in part are reported and not written):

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
  `std::optional`, so absent stays absent. A list whose default is empty is a
  plain vector instead: an absent list reads as empty, and an empty one is not
  written. The lists with other defaults (`visible_items`, `top_level_sheets`,
  and the teardrop option lists) stay `std::optional`, as do maps.
* **Validated writes.** The writer re-validates the JSON it produces with the same
  rules as the reader. It always writes standard JSON (comments are accepted on read),
  retains an existing root `meta.version` (writing the current version only when it
  is missing), refuses to discard a newer schema version (in the model or in the
  file being overwritten) unless `allowVersionDowngrade` is set, and replaces files
  atomically. Every format applies the same overwrite rule: an existing file is
  protected only when it readably declares a newer version, so an unreadable file, or
  one that declares no usable version, is replaced. A default-constructed `Project` contains what a minimal writer emits: `meta`,
  `text_variables` and `net_settings`. `Project::validate()` / `LocalState::validate()` list
  every problem at once.
* **Version-control-friendly writing**, for every format (the conventions
  document's policy):
  - *Saving over an existing file* changes only what changed. The new text is
    merged into the old, node by node: unchanged material, comments and
    whitespace are copied byte for byte; a changed value is replaced in
    place; children keep the file's order. A new item goes beside its related
    siblings, laid out like the nearest sibling of the same kind (one line if
    those are on one line), else in the canonical layout re-indented to fit.
    The file keeps its newline convention, indentation and final newline, and
    unchanged values keep their spelling (`1.60`, quoting, escapes).
  - *The merge never decides what a file means.* Each merged text is read
    back with the format's own reader and used only if it reads exactly as the
    canonical text does; otherwise the canonical text is written.
  - *New files, `serialize_*` results and `WriteOptions::normalize`* use the
    canonical layout, which is structurally readable: every JSON member and
    array element on its own line; each S-expression child list on its own
    indented line, with only compact leaf forms such as `(at 1 2 90)` or
    `(xy 0 0)` on one line, and a leaf too wide for a line (encoded data
    chunks, long lists of references) one atom per line.
  - `normalize = true` asks for an explicit reformat to that canonical text.
* **UUIDs** are shared vocabulary (`KiCad/Common.hpp`): every UUID in a model
  (object identities, group members, jobset ids) is a `kicad::Uuid`, which
  holds the text exactly as read; `newUuid()` makes a version-4 one and
  `Uuid::isCanonical()` (or `isCanonicalUuid()` on raw text) checks the
  lower-case 8-4-4-4-12 shape. UUID text is otherwise opaque and compared byte
  for byte. Instance paths (`/UUID/UUID...`) remain strings.
* No raw pointers or manual memory management.

## Specification status

Implemented from the current `Project File Format.md`, including every member it
names. Notes:

* `net_colors`, `netclass_assignments`, `net_chain_classes` and `net_chain_netclasses`
  may be `null`, meaning empty. Such a map reads as an empty map and is recorded in
  `NetSettings::nullMaps`; it is written back as `null` until it gains entries. Any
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
  whole-line `#` comments (preserved), and the `|` rule from format 20240706: `|`
  is then a token of its own even when it touches other text, so `a|b` is three
  tokens and `(data |abc|)` reads as `(data | abc |)`. Lists without a head
  keyword are accepted only as the groups of `jumper_pad_groups`.
  Errors carry a `line L, column C` location; board errors also give a form path
  such as `kicad_pcb/footprint[0]/pad[1]/size`.
* **Typed:** header (`version`, `generator`, `general`, `paper`/`page`, `title_block`),
  layer definitions, board properties, net definitions, footprints (`module`
  accepted) with their properties, `fp_text`, graphics, pads, zones and groups,
  board graphics (`gr_line` … `gr_ellipse_arc`), `segment`, `arc`, `via`, zones,
  groups and reference points (also in footprints). Text effects, strokes and
  fills are typed where they occur.
  Also typed: `setup` (stackup, mask and paste clearances, via protection,
  origins; `pcbplotparams` is kept), board text and text boxes, tables,
  images, dimensions, targets, generated objects (their settings kept),
  embedded fonts and files, pad `primitives` and `padstack`, and line endings
  on graphics.
* **Kept verbatim** (as `kicad::Unrecognized`, in place): barcodes, grid items,
  constraints, board variants, net chains, drill charts and maps, legacy
  positional dimensions, and every unknown member of a typed form.
* **Lists** (layers, `pts`, pad primitives, footprint attributes, embedded
  files, ...) are plain vectors: an absent list and an empty one mean the
  same, so a list the file omits is empty, and an empty list is not written.
  The same holds in footprints, symbols and schematics (`lib_symbols`,
  `sheet_instances`, instance lists, ...).
  Footprints also type the members the footprint specification gives layouts
  for (see the footprint notes below), including 3D models and variants.
* **Older boards are converted on read** (the specification's writer policy:
  saving upgrades to the current format). The model always holds current-format
  data and `Board::version` records the source version (a board without one is
  read as the legacy fallback 20201115). Conversions, each selected by the
  declared version:
  - `page` → `paper` (before 20200512), the other spelling being an error for
    that version; `module` → `footprint` at any version, also in a board
    without a version;
  - legacy arcs `(start C) (end S) (angle A)` (through 20210925) → start S, mid and
    end obtained by rotating S about C by A/2 and A, in `gr_arc`/`fp_arc` anywhere
    in the tree;
  - code-only `(net CODE)` (non-pad) and `(net CODE NAME)` (pads), before 20251028,
    → `(net "NAME")` via the board's net table;
  - graphic `(width W)` (before 20211229) → `(stroke (width W) (type solid))`, for
    `gr_*`/`fp_*` shapes only (tracks, pads and dimensions keep their `width`);
  - group `id` → `uuid` (through 20231214); `tstamp` → `uuid` on typed objects.
    A group in content older than 20200811, when groups began, is still
    accepted, with `id` or `uuid` as its identity. Recognized forms are
    generally accepted before their milestone (the date governs output); the
    exception is thieving zone fill, refused before 20260513;
  - footprint placement: the model holds every footprint's children in its own
    frame, with its placement as a `transform`. Before 20260616, `(at X Y R)` →
    `(transform (translate X Y) (rotate R) (scale 1 1))`; text angles become
    relative to R, and every point of a footprint-zone outline (`xy`, and the
    `start`, `mid` and `end` of an `arc` record) is mapped from board
    coordinates into the footprint frame, as are reference-point positions (the
    full inverse transform, scale included). Children that cannot be mapped —
    text boxes, whose legacy frame is unspecified, and zones with an unknown
    outline record — stay as read, and the placement is recorded in
    `board::FootprintInstance::unresolvedFrame`: since the written format uses the same frame,
    the footprint is written with them unchanged, but only under that same
    placement. Either placement form is accepted for recovery: a legacy
    footprint's `transform` is kept exactly (scale included) and its children
    are mapped through it, and from 20260616 an `at` becomes a `transform`
    without touching the children;
  - pad `die_delay` before 20250927 is a length in mm, kept as
    `Pad::_legacy.dieDelayLength`; there is no lossless conversion to the
    current picoseconds, so writing refuses it;
  - from 20260826 a bold stroke font's `thickness` is its base width: it is
    read as the rendered width that the written format stores, the base width
    times 1.6 rounded to internal units (1e-6 mm). A stroke font has no `face`,
    or `KiCad Font` or `Default Font`;
  - from 20260623 an image's scale is relative to its corrected PPI: it is read
    as the written format's, scale × legacy PPI ÷ corrected PPI (a missing
    scale is 1). The PPI come from the horizontal resolution of the embedded
    PNG (libpng), JPEG (libjpeg) or BMP (its header, reported in pixels per
    centimetre); without one both are 300. The legacy PPI truncates the
    resolution to an integer first, in either unit. The same applies to images
    in footprints, by their effective version.
  A footprint is governed by its *effective* version: the greater of the
  board's and its own `version`, which selects all of the rules above inside it.
  Presence-only booleans are accepted where the specifications allow them
  (footprint, pad and graphic `locked`, `placed`, `hide`, font `bold`/`italic`,
  pad and via flags, the positional group `locked` atom right after its
  name), but not for text `locked`/`unlocked` or zone and group `(locked)`;
  all are written as `yes`/`no`. A member given under both its legacy and
  current spelling (`thermal_width` and `thermal_bridge_width`, model `at` and
  `offset`), or text `hide` beside and inside `effects`, is accepted when both
  decode to the same value (model offsets compared as exact decimals, inches
  times 25.4); conflicting values are refused strictly, and leniently the
  later one in the file is used, with a diagnostic. `zone_connect` must be -1
  to 3. A bare `locked` elsewhere than right after a group's name makes the
  group malformed: refused strictly, kept whole leniently.
* **Writing:** always declares format 20260206 and its spellings (`uuid`,
  `(net NAME)`, `yes`/`no`), strings quoted, keywords as atoms, shortest exact
  decimal numbers. Footprints are placed with `(at X Y [R])`, their children
  mapped back to that frame (text angles absolute, zone outlines in board
  coordinates, reference points in board coordinates); a footprint with a
  non-unit scale, an unknown zone outline record or a text box in its own
  frame under a non-identity placement, or children kept in the frame of a
  different placement, makes writing fail with `ConversionRefused`. A
  footprint's own `version` is not written and an inherited `zone_connect`
  (-1) is omitted. Known string fields are always quoted; an unquoted atom
  containing `|` (from content before 20240706 kept as read) would be split by
  the written format, and quoting it would change its kind, so it is refused.
  Every form of the milestones
  after 20260206, typed or kept verbatim, is refused (`ConversionRefused`):
  typed 3D bodies, ellipses, stackup `dielectric_model`/`spec_frequency`,
  `net_chains`, thieving fill, pad `sim_electrical_type`, table-cell
  `knockout`, `constraint`, `grid_item`, `via_stitch` and `via_stack`
  generators, graphic line endings, `exclude_from_sim` (attribute and variant
  override), `custom_property`, `drill_chart`/`drill_map`, footprint `height`
  and placement-area `link`s (in a rule area's `placement`). Writing a
  board, or a footprint in it, read from a version newer than 20260206 is a
  downgrade, refused unless `allowVersionDowngrade` is set.
* **Rotation convention:** x′ = x·cos a − y·sin a, y′ = x·sin a + y·cos a on the
  stored coordinates, so a positive angle is clockwise on screen (Y grows
  downward); this applies to arc sweeps, `at` angles and footprint transforms.
  Converted coordinates are rounded to 1e-6 mm.

## Footprint format (`.kicad_mod`) notes

Implemented from `Footprint File Format.md`; see
[docs/footprint-spec-feedback.md](docs/footprint-spec-feedback.md) for the
questions it still leaves open and the choices made meanwhile.

```cpp
auto file = kicad::Footprint::read("SOIC-8.kicad_mod");      // Result<Footprint>
for (const auto& item : file->items())
    if (const auto* pad = std::get_if<kicad::board::Pad>(&item))
        std::println("pad {} at {} {}", pad->number, pad->at->x, pad->at->y);
```

* **Shared record.** A library file holds one `footprint` record, read into
  the same `kicad::Footprint` a board holds in each `board::FootprintInstance`;
  the comments around it go to `leadingComments()` and `trailingComments()`
  (not written in a board). Reading and writing reuse the board's footprint
  binding, so the members below are typed in board footprints too.
* **No placement.** A footprint file holds a definition. The members that
  place a footprint on a board (`uuid`, `at`/`transform`, `locked`, `placed`,
  `path`, `sheetname`, `sheetfile`, and a `layer` other than `F.Cu`), which a
  record copied from a board may carry, are dropped on read: silently when
  strict, with one diagnostic naming them when lenient. The layer is always
  written as `F.Cu`.
* **Typed:** everything the board footprint types, plus `height`,
  `net_tie_pad_groups`, `duplicate_pad_numbers_are_jumpers`,
  `jumper_pad_groups` (pad numbers are strings: an unquoted numeric one is
  refused), the local mask/paste/clearance settings, `zone_connect`,
  `component_classes`, `embedded_fonts`, `stackup`, `units`, `custom_property`,
  reference points, 3D `model`s (a legacy `(at (xyz ...))` offset in inches becomes `offset` in
  mm) and `variant`s. On pads: `property` (`pad_prop_*`), `custom_property`,
  `rect_delta`, `die_delay`, `zone_connect`, `zone_layer_connections`,
  `thermal_bridge_width` (legacy `thermal_width` accepted),
  `thermal_bridge_angle`, `backdrill`, `tertiary_drill` and
  `front_`/`back_post_machining`. Text `hide` inside `effects` (older files)
  is read as the sibling `hide`.
  Also typed: text boxes, tables, images, dimensions, extruded 3D bodies (a
  `model` whose first child is `(type extruded)`, never read as a path model)
  and `embedded_files`.
* **Kept verbatim:** barcodes, constraints, 3D bodies of other types, and
  every unknown member.
* **Versions.** Footprints and boards share one version sequence: footprint
  files are written at 20260206 and read up to 20261018. A missing `version`
  is the unversioned legacy baseline, before every date gate (it stays absent
  in the model). Older content is converted exactly as in a board footprint,
  selected by the declared version, including the `|` rule and placement.
  Additionally, at any version:
  - the `module` root is accepted;
  - `attr virtual` becomes `exclude_from_pos_files` and `exclude_from_bom`;
  - a legacy footprint under a non-identity `at` whose children cannot be
    mapped into its own frame (text boxes, zones with an unknown outline
    record) is refused with `ConversionRefused`, in either mode: a footprint
    file has no placement to keep them under;
  - a legacy pad `(net CODE NAME)` keeps the name; a code-only `(net CODE)`
    (before 20251028) is valid but cannot be resolved without a board, so it
    is kept as `NetReference::_legacy.code`. A library write omits it with the other net
    assignments; any other write refuses it, since `(net 3)` in the written
    format names a net "3".
* **Writer policy:** a single `footprint` root at the current version, a
  quoted `generator` and `generator_version` (`Generator::currentLibKiCadRw`
  when none is set), current spellings,
  `yes`/`no` booleans, `hide` as a text sibling. Like KiCad's standard library
  serialization, it omits UUIDs on typed objects (a group keeps its own and
  its members'; UUIDs inside verbatim forms are untouched) and `net`,
  `pinfunction` and `pintype` assignments, and writes the unqualified item
  name (`Lib:Part` → `Part`; an item name containing a colon is refused). Set
  `WriteOptions::keepBoardInstanceData` to write all of them. Forms of later milestones are
  refused as in a board (`height`, `custom_property` and `exclude_from_sim`
  among them). A footprint
  read from a newer version is refused unless `allowVersionDowngrade` is
  set.

## Footprint library directory (`.pretty`) notes

Implemented from `Footprint Library Directory Format.md`.

```cpp
auto library = kicad::FootprintLibrary::read("Package_SO.pretty"); // Result<FootprintLibrary>
for (const auto& item : library->items())
    std::println("{} ({} pads)", item.name, item.file.items().size());

auto part = kicad::FootprintLibrary::readItem("Package_SO.pretty", "SOIC-8");
part->setDescription("updated");
if (auto written = part->writeToLibrary("Package_SO.pretty", "SOIC-8"); !written)
    /* written.error() */;
```

* **Members.** A library is a directory; its members are the regular files
  (or links to them) directly in it named `ITEM.kicad_mod` (exactly that
  lower-case extension; dot-prefixed names such as `._ITEM.kicad_mod`
  included), each read as a
  standalone footprint file. Subdirectories are not searched, and other files
  are never parsed and are left alone by every operation except deleting the
  whole library. There is no index or library version.
* **Item names** are file-name stems with the extension removed once
  (`A.B.kicad_mod` is `A.B`), never the record's own name, which is kept as
  read in `file.libraryId()`. Identity is exact and case-sensitive, with
  no case folding: `R` and `r` are distinct items. Items are listed in byte
  order of name.
* **Reading** a whole library is strict by default: the first member that
  cannot be read fails it, naming the file. In lenient mode it is
  best-effort: such members are listed in `FootprintLibrary::failures` and
  provide no item, member diagnostics name their file, and names differing
  only in the case of ASCII letters get a portability warning
  (`DuplicateEntry`). `FootprintLibrary::list` lists members without reading
  them.
* **Lookup** by name is exact.
* **Writing** an item replaces only `ITEM.kicad_mod`, atomically (a
  temporary file in the same directory with a short name of its own, then a
  rename), in library context: the record is named after the
  item and its board-copy members (child UUIDs, net assignments) are omitted
  (`keep_board_instance_data` is refused). The name must be portable
  (`isPortableFootprintItemName`: no path separators, colon, control or
  Windows-forbidden characters, reserved device names, `.` or `..`; at most
  245 bytes, for a 255-byte file name); this is write policy only, and existing members are read
  whatever their names. A write is refused when the host filesystem resolves
  the new file name to another member's file (a case-insensitive filesystem
  and a name differing only by case). `FootprintLibrary::create` requires the
  `.pretty` suffix; reading and writing accept any directory.
* **Deleting** an item removes only its file. `FootprintLibrary::deleteLibrary`
  refuses a directory holding anything but members unless explicitly asked to
  remove it too.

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
    and pins with alternates; `bodyUnitAndStyle()` decodes body names
    (`LIBRARY-ID_UNIT_STYLE`, with the full `lib:item` ID);
  - placed symbols with their pins and `instances`, and sheets with their pins
    and `instances`;
  - wires and buses, all seven shapes including line endings, junctions,
    no-connects, bus entries, text and the four label kinds;
  - text boxes, tables and cells, images, rule areas, groups, bus aliases and
    net chains.

  `custom_property`, `locked`, `fields_autoplaced` and effects `hide` and
  `href` (`Effects::hyperlink`) are typed where the layouts allow them; an
  effects `hyperlink` is not a schematic spelling and is kept as unknown data.
  Library text angles in the cache are tenths of a degree, as stored, and
  library text hidden by its effects (including a bare `hide` there) stays a
  hidden `text`, as in symbol libraries. A cached arc in the legacy radius
  form is converted as in symbol libraries, whatever the schematic version,
  drawing items and pins outside any cached body move into its
  `LIB-ID_1_1` body, and a cached shape without `stroke` gets the default
  `(stroke (width 0.1524) (type default))`, which is written explicitly.
* **Kept verbatim:** embedded-file records without a name or with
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
    symbols and sheets they name, under `ReadOptions::projectName`. A field the
    symbol lacks is added hidden at the symbol's position. Entries naming
    objects in other files stay at the root;
  - variant `in_bom` is inverted (before 20260306).
  - image scales (before 20260623) are converted to keep the displayed size,
    using the horizontal resolution libpng (PNG `pHYs`) or libjpeg (JFIF
    density) reports; a PNG `pHYs` with unit 0 (aspect ratio only) counts as no
    resolution. A missing scale counts as 1, and a converted scale of exactly 1
    is omitted. An image neither library can read keeps its stored scale.

  Every conversion the specification requires is implemented, so
  `Schematic::upgradeBlockers` stays empty and old files write in the
  current format.
* **Writer policy:** the version is always 20261015. Labels, placed symbols and
  library pins must have cardinal angles; non-cardinal angles are kept on read
  but rejected by strict writing.

## Symbol library format (`.kicad_sym`) notes

Implemented from `Symbol File Format.md`; see
[docs/symbol-spec-feedback.md](docs/symbol-spec-feedback.md) for the
questions it still leaves open and the choices made meanwhile.

```cpp
auto library = kicad::SymbolLibrary::read("Device.kicad_sym");  // Result<SymbolLibrary>
if (const kicad::Symbol* r = library->find("R"))
    for (const auto& item : r->items())
        if (const auto* body = std::get_if<kicad::schematic::SymbolBody>(&item))
            if (auto unitStyle = kicad::schematic::bodyUnitAndStyle(*r, *body))
                std::println("{}: unit {}, style {}", body->name, unitStyle->first, unitStyle->second);
```

* **Shared record.** A library symbol is the same `kicad::Symbol` a
  schematic caches in `lib_symbols`, bound by the same code with the symbol
  library's milestones. Members only the symbol specification gives layouts
  for are typed in libraries and kept verbatim in schematic caches:
  `jumper_pin_groups` (headless groups of pin numbers, quoted or not),
  `associated_footprints`, `pin_maps`, `embedded_fonts`, `embedded_files`
  (base64 chunks and checksum kept as they are, also across upgrades), body
  `unit_name`, and the positional `private` flag on shapes, text and text
  boxes (at every version; never on pins).
* **Names** are local: a qualified `Lib:Part` is read as `Part` (and bodies
  named `Lib:Part_U_S` as `Part_U_S`). A name must be canonical (nonempty,
  without `< > " \ :`, tab, CR or LF; `isCanonicalSymbolName()`), when
  read and when written, and `extends` names a local symbol defined earlier
  in the file. Names are unique.
* **Derived symbols** keep `extends` and are never expanded. Only their
  canonical members (fields, footprint associations, pin maps, embedded
  resources) and the four assembly/simulation flags (recognized overrides)
  are typed; anything else in them (bodies, `power`, `pin_names`, ...) is
  kept verbatim in `items`, and strict writing refuses such members set as
  typed fields.
* **Kept as written:** body names (`bodyUnitAndStyle()` decodes
  `NAME_UNIT_STYLE`, style 1 being normal; an unfamiliar body name is not
  split), text angles (tenths of a degree), pin numbers (stacked-pin notation
  is opaque: malformed items are not rejected; only the older forms below are
  respelled), associations whose `map`
  names no pin map, and every unknown member. Hidden library text stays a
  `text` primitive in its body; text carrying `uuid`, `locked`,
  `exclude_from_sim`, `fields_autoplaced` or fields is kept whole, verbatim.
  A field (`property`) inside a body is invalid.
* **Validation:** strict by default. The version is required; a newer one
  fails strictly and reads with a diagnostic leniently. Lists without a head
  are accepted only inside `jumper_pin_groups`; from 20240529 `|` may not
  appear in an unquoted atom except as the embedded-data delimiters.
* **Upgrades on read:**
  - bare `hide` in `pin_names`, `pin_numbers` and pins (before 20241004),
    and in library text effects (any version, meaning hidden); absent-value
    `show_name`, `do_not_autoplace`, `bold` and `italic` mean yes;
  - a field value, pin name or pin number of `~` becomes empty (before
    20250318);
  - `~TEXT~` overbars become `~{TEXT}` in library text, pin names and
    numbers and the Value field (before 20210606; not text boxes, alternate
    names or other fields). `~~` is a literal `~`; a space, `}` or `)` closes
    an open overbar, as does the end of the string; a string that is exactly
    `~` or contains `~{` is left alone;
  - `unconnected` becomes `no_connect`; text box `start`/`end` become
    `at`/`size` (before 20220328); field `id`s are dropped (any version);
  - drawing items and pins outside any body move into the `NAME_1_1` body
    (created when missing);
  - a shape without `stroke` gets `(stroke (width 0.1524) (type default))`;
  - a `[...]` pin number before 20250901 (one literal number) becomes a
    one-item stacked list with `[ ] , - \` escaped (`[1,2]` →
    `[\[1\,2\]]`, still the one pin `[1,2]`), and a backslash in a stacked number before 20260622 is
    escaped (`[A\B]` → `[A\\B]`);
  - a later `pin_map` with the name of an earlier one replaces its contents,
    in the earlier one's place;
  - `{slash}` becomes `/` in symbol names, body names and `extends`;
  - legacy arcs `(radius (at C) (length R) (angles A B))` (before 20211014)
    become start/mid/end: with the coordinates rounded to 1e-6 mm, the
    midpoint lies halfway along the counter-clockwise sweep from E to S (or
    from S to E when that one exceeds 180 degrees; E to S at exactly 180) on
    the circle about C of radius |CE|, rounded to 1e-6 mm; the radii are not
    compared and `length`/`angles` play no part; `start`/`end` are written
    rounded. A degenerate legacy arc (a missing centre or endpoint, an endpoint
    at the centre, or both endpoints in the same direction), which KiCad could
    not draw either, is dropped. This applies to cached symbols in a schematic
    too, at any version;
  - before 20250827, a symbol without `body_styles` but with a style-2 body
    gains `(body_styles demorgan)`;
  - a bold stroke font's `thickness` (before 20260826) is rounded to a whole
    internal unit (1e-6 mm), divided by 1.6 and rounded to the nearest unit
    again (an exact half away from zero), and is at least two units;
  - a historical `(host eeschema [VERSION])` is kept in
    `SymbolLibrary::_legacy().host()` but not written.
* **Refused conversions:** none. Every conversion the specification requires
  is implemented, so `SymbolLibrary::upgradeBlockers` stays empty.
* **Writer policy:** always version 20261015, `generator` (and, when this
  library is the producer, `generator_version`), symbols in model order,
  names and strings quoted, keywords bare, `yes`/`no` booleans; footprint
  associations and pin maps follow the fields and precede the bodies, and
  embedded resources come last. Strict writing also refuses a library pin
  without `at`, `length`, `name` and `number`, or with a non-cardinal angle
  (accepted when read). A typed shape without a stroke is written with the
  default one. `private` fields are accepted at every version and written
  in the current format.

## Symbol library directory (`.kicad_symdir`) notes

Implemented from `Symbol Library Directory Format.md`.

```cpp
auto library = kicad::SymbolLibraryDirectory::read("Device.kicad_symdir"); // Result<SymbolLibraryDirectory>
for (const auto& name : library->symbolNames())
    std::println("{} (in {})", name, library->memberOf(name)->fileName);

library->find("R")->inBom = false;          // edited where it is stored
(void)library->removeSymbol("R_Old");       // a member left empty is removed
(void)library->addSymbol(new_symbol);        // a new member, e.g. "L{slash}Coil.kicad_sym"
if (auto written = library->write("Device.kicad_symdir"); !written)
    /* written.error() */;

auto packed = library->pack();   // Result<SymbolLibrary>
auto unpacked = packed->unpack();      // Result<SymbolLibraryDirectory>
```

* **Members.** A library is a directory with no header, manifest or version
  of its own; its members are the regular files (or links to them) directly
  in it whose names end in exactly lower-case `.kicad_sym`, dot-prefixed ones
  included. Each is a complete `.kicad_sym` document, read with the symbol
  library rules and holding any number of symbols. Subdirectories are not
  searched, and other files are never parsed and are left alone.
* **One namespace.** Symbols are identified by their names, exactly and
  case-sensitively, never by member file names, which are only where they
  are stored (`symbolLibraryDirectory::Member::fileName`). A derived symbol's parent
  may be in another member; within one member it must come first.
  Library-wide, every parent must resolve, inheritance must not form a cycle,
  and a name must be defined in one member only.
* **Reading** is strict by default: a member that cannot be read, or a
  library-wide violation, fails it. In lenient mode unreadable members are
  listed in `SymbolLibraryDirectory::failures`, member diagnostics name their
  file, and library-wide violations are diagnostics. Duplicate definitions
  are then all kept in their members, and a name resolves to the definition
  in the member whose file name sorts last by Unicode scalar values, without
  case folding (later loads replaced earlier ones historically); the
  diagnostic says which is used.
* **Writing** (`SymbolLibraryDirectory::write`) stores each member under its
  file name, atomically, as a complete document, so editing a symbol rewrites
  the member it came from with the symbols it shares that file with. A member
  unchanged since it was read is not rewritten: reading keeps a copy of each
  member's document (`symbolLibraryDirectory::Member::source`), and a member still equal
  to it, saved back to the file it came from, is left as it is (not
  serialized or version-checked either). Saving into another directory writes
  every member. The model is not updated by a save, so a member written once
  is written again by the next save unless the directory is read again.
  Failing is preferred to losing data. Removing a member's last symbol
  (`removeSymbol`) removes the member and records its file in
  `removedMembers`, and saving deletes that file; comments do not keep it.
  The removal fails, changing nothing, when the member also holds material
  kept verbatim (unknown forms, symbols kept verbatim), and the save fails,
  changing nothing, when a file to delete can no longer be read or has
  gained such material. No other file is deleted: the files of `failures`,
  member files the model does not know about, and non-member files are left
  alone, and no member may take a failure's name. Every member is serialized
  and every file it replaces is version-checked before anything is changed.
  A member whose file the host filesystem would merge with another
  (case-insensitive filesystems) is refused. `SymbolLibraryDirectory::create`
  requires the `.kicad_symdir` suffix; reading and writing accept any
  directory.
* **New symbols** (`addSymbol`) get a member of their own named after the
  symbol with `/ \ " < > | :`, tab, CR and LF replaced by `{slash}`,
  `{backslash}`, `{dblquote}`, `{lt}`, `{gt}`, `{bar}`, `{colon}`, `{tab}` and
  `{return}` (`symbolLibraryMemberFileName`). The mapping is not
  reversible, so a name that maps onto an existing member's file is refused.
* **Packing** produces one document with each derived symbol moved after its
  parent when that is in a later member, and is refused while any member is
  unreadable or the library has a library-wide violation. **Unpacking**
  places each symbol in its own member; comments and kept forms go with the
  symbol that follows them.

## Library tables (`fp-lib-table`, `sym-lib-table`) notes

Implemented from `Library Table File Format.md` and its footprint and symbol
companions. See
[docs/library-table-spec-feedback.md](docs/library-table-spec-feedback.md)
for the choices made where the documents are silent.

```cpp
auto table = kicad::LibraryTable::read("fp-lib-table", kicad::libraryTable::Kind::Footprint);
for (const auto& row : table->rows())
    std::println("{} -> {}", *row.name, *row.uri);

auto libs = kicad::LibraryTable::resolve(kicad::libraryTable::Kind::Symbol, config_dir / "sym-lib-table", project_dir / "sym-lib-table");
if (const kicad::libraryTable::ResolvedLibrary* library = libs->value.find("Device"))
    std::println("{} ({})", library->uri.text, library->availability == kicad::libraryTable::Availability::Available);
```

* **Lexical layer.** The table has its own lexer:
  - quoted strings may hold raw line breaks;
  - only `\n`, `\r`, `\\` and `\"` are escapes, and any other backslash
    stays literal along with the character after it;
  - there are no comments;
  - list names must be unquoted, while values may be quoted or not.

  Anything outside the grammar is a syntax error in both modes, because the
  format has no opaque extensions. That covers unknown top-level lists or
  row members, an empty `(lib)`, a flag with a value, and a version after
  the rows or given twice.
* **Kinds.** The caller always gives the kind. A table with the other kind's
  root is refused (`InvalidValue`). `libraryTable::kindOf()` recognizes the
  conventional file names, but any file name can be read, as nested tables
  may be named anything.
* **Rows** keep the file's spelling: the type as written, the URI with its
  variables unexpanded, and the options string as text.
  - Properties may come in any order, and a repeated one replaces the
    earlier one.
  - Strict reading refuses a row without `name`, `type` or `uri`, and a
    nickname defined twice (exact, case-sensitive comparison).
  - Lenient reading keeps such rows and reports diagnostics; `find()` then
    returns the last definition.
  - A missing or non-integer version reads as no version.
* **Backends.** `libraryTable::backend()` classifies a type as `KiCad`, `Table`
  (a nested table) or `Other`. Footprint types match case-insensitively and
  symbol types exactly. Rows of other backends are kept unchanged and
  reported as unsupported, never reinterpreted.
* **Options strings.** `libraryTable::parseOptions()` and
  `libraryTable::formatOptions()` implement the `|`-separated `name=value`
  transport syntax. The writer itself never reinterprets a row's option
  text.
* **Writer policy.** The canonical form is:
  - the root record, then `(version 7)`;
  - each row as a `lib` list with one member per line: `name`, `type`,
    `uri`, `options` and `descr`, all quoted, with empty options and
    descriptions written explicitly;
  - then `(disabled)` and `(hidden)` when set;
  - rows in model order.

  Footprint types `KiCad` and `Table` get their canonical spelling (other
  types keep theirs), and backslashes in every URI become `/`. Strict
  writing also refuses a non-canonical nickname: an empty one, or one
  containing `:`. A table read from a newer version, or an existing file
  declaring one, is refused unless `allowVersionDowngrade` is set.
* **Resolution.** `LibraryTable::resolve()` combines a global and a project
  table the way an application sees them:
  - **Variables.** `${NAME}` and `$(NAME)` are expanded once,
    case-sensitively, from the given variables (the process environment only
    if asked). `KIPRJMOD` defaults to the
    project table's directory.
  - **Nested tables.** `Table` rows are followed relative to the table that
    includes them; the nested table must be of the same kind, and cycles
    are detected. Disabled nested tables contribute nothing. Any other
    contributes all its rows, disabled ones included, so a disabled row
    masks a library with its nickname. Hidden ones mark their rows hidden.
  - **Duplicates within a scope.** A nickname keeps its first position but
    takes its later definition. Strict resolution refuses this; lenient
    resolution reports a diagnostic.
  - **Project over global.** A project row masks the global row with the
    same nickname, even when the project row is disabled or unusable.

  Each library carries its expanded URI and its availability: available,
  disabled, unsupported type or unresolved variable.

## Custom design-rules format (`.kicad_dru`) notes

Implemented from `Design Rules File Format.md`; see
[docs/design-rules-spec-feedback.md](docs/design-rules-spec-feedback.md) for the
questions the specification still leaves open and the choices made meanwhile.

```cpp
auto rules = kicad::CustomRules::read("board.kicad_dru");   // Result<CustomRules>
for (const kicad::customRules::Rule* rule : rules->rules())
    for (const auto& c : rule->constraints)
        if (c.type == kicad::customRules::ConstraintType::Clearance && c.min)
            std::println("{}: clearance {}", rule->name, *c.min); // "0.2mm", "1.5mm + 2mm"
```

* **Lexical layer.** The S-expression reader with every lexical variation
  enabled: an unrecognised backslash sequence (including `\x` without a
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
  or turned into `solder_paste_abs_margin`). `customRules::analyzeValue()`
  and `customRules::checkValue()` expose this; values are computed in mm, ps or degrees
  where they are determined.
* **Conditions and assertions** are validated on read with
  `customRules::checkExpression()`: their syntax, `A`, `B`, `AB` (with or without a
  member), `L` and `L.Layer`, `A.Parent`/`B.Parent`, properties, registered
  function names (case-insensitive, with the deprecated `memberOf` and `inside*`
  spellings), single-quoted strings without escapes, case-insensitive `null`,
  numbers with any of the six units, and non-associative comparisons. `$` is
  only valid inside a string: a `${Class:name}` selector selects footprints in
  a quoted argument of `memberOfFootprint` or a courtyard function, and is
  ordinary literal text in any other string. Function arguments are not checked, as KiCad
  does not check them statically. `customRules::arity()` gives each constraint type's
  arity: a condition naming `B` is refused with single-item types, and `AB` too
  except for `length`, `net_chain_length` and `skew`; assertions refuse both.
  An empty assertion is accepted.
* **Semantic diagnostics.** `diagnoseCustomRules()` lists what a strict
  semantic validator may report about rules KiCad loads: ineffective value
  clauses, values without units or of the wrong dimension, inferred or mixed
  units, non-numeric values, function calls not matching the documented
  signatures, deprecated function spellings, empty assertions and unvalidated
  rules. `kicad_show` prints them as notes.
* **Text variables.** KiCad expands project text variables before parsing. With
  `ReadOptions::textVariables` (project-defined and any built-in names such as
  `PROJECTNAME`) the reader does the same: once, case-sensitively, on every line
  including comments, leaving the `${Class:name}` selector alone; an unresolved
  variable is an error except on a comment line.
  Without them, a rule that uses a variable is kept exactly as written as a
  `customRules::UnexpandedRule`, not validated, and written back unchanged.
* **Validation:** strict by default. Rejected: a missing or misplaced version, an
  unknown top-level form or rule clause, a duplicate constraint type (deprecated
  spellings count as their current type), layer or severity, quoted constraint or
  severity keywords (item kinds and `zone_connection` values may be quoted; a
  quoted layer is always a layer name), malformed constraint forms, invalid
  expressions and values. Value clauses a type does not use are accepted;
  `intendedValueClauses()` tells them apart.
* **Lenient reading** keeps what it cannot interpret verbatim: an unknown
  top-level form, and a rule whose name, condition, layer or severity is invalid
  (so that it is never applied more broadly than written), stay as
  `kicad::Unrecognized` items; an invalid constraint or unknown clause goes to its rule's `extra`.
  Strict writing refuses kept material.
* **Writer policy:** always `(version 2)` first (a newer declared version is
  refused unless `allowVersionDowngrade`), current constraint spellings, rule
  names, conditions, assertions, layer and net names quoted, keywords unquoted,
  value expressions unquoted when they are one atom and quoted otherwise, at most
  one condition and no empty one, no octal escapes, and a final newline. A
  negative spoke count, a return path without a layer or with undocumented
  options, a general-evaluator value with a number lacking a unit and members a
  constraint type does not use are refused by strict writing.

## Worksheet format (`.kicad_wks`) notes

Implemented from `Worksheet File Format.md`, including the answers to the
questions in [docs/worksheet-spec-feedback.md](docs/worksheet-spec-feedback.md).

```cpp
auto sheet = kicad::Worksheet::read("custom.kicad_wks");   // Result<Worksheet>
for (const auto& item : sheet->items())
    if (const auto* text = std::get_if<kicad::worksheet::Text>(&item); text && text->position) {
        const auto at = kicad::worksheet::resolveCoordinate(*text->position, sheet->setup(), {297, 210});
        std::println("{} at ({}, {}) mm on A4", text->text, at.x, at.y);
    }
```

* **Lexical layer.** The ordinary S-expression reader: the KiCad escapes, no raw
  line breaks in quoted strings, whole-line `#` comments, which are not
  worksheet data and are dropped (and never written). A leading byte-order mark
  is ignored. Grammar keywords (anchors, page options, justification words,
  `bold`, `italic`) must be unquoted.
* **Roots and versions.** `kicad_wks` and the legacy `drawing_sheet` need a
  `(version N)` as their first child; `page_layout` is read as version 0. A
  version newer than 20231118 fails strictly and is a diagnostic leniently.
  Features are accepted before their introduction date. Text older than
  20210606 has its paired-tilde overbars converted to `~{...}` and then its
  percent substitutions (`%T`, `%C0`..`%C8`, `%%`, ...) to `${VARIABLE}`
  references; other percent sequences are consumed, `%C` always with the
  character after it (`worksheet::convertLegacyText()`). Hexadecimal `pngdata` bitmaps are
  decoded at any version.
* **Typed:** the header, the setup (missing members take the documented
  defaults: text size 1.5 × 1.5, margins 10, widths 0), and every item kind:
  `line`, `rect`, `polygon` (one contour per `pts`), `bitmap` (the decoded
  image bytes) and `tbtext` (font, resolved justification, rotation, limits,
  label increment), with the shared `name`, `comment`, `option`, `repeat`,
  `incrx` and `incry`. Coordinates keep their anchor corner; an omitted one is
  `0 0 rbcorner`, and an omitted bitmap scale is 1.
  `worksheet::resolveCoordinate()` places a coordinate (and its repeated
  copies) on a page of a given size.
* **Repeated members** are compatibility input accepted in both modes: the last
  value wins. Setup records may appear anywhere and repeat; they, font records
  and justification records apply in order on top of each other. Repeated
  `bold` or `italic` flags stay set; `pts` records are separate contours.
* **Validation:** strict by default. Rejected: a missing or misplaced version,
  an unknown root record or item member (including `linewidth` directly in
  `tbtext` and `(bold yes)` for the bare flag), malformed numbers, anchors,
  page options and justifications, a repeat count outside 1..100, colour
  components outside 0..255 or opacity outside 0..1, a polygon contour with
  fewer than three points, and a bitmap without image data or whose data is
  not base64 (or hex) for a PNG or JPEG image that decodes completely
  (libpng, and libjpeg when built with it; truncated or corrupt data fails). A
  bitmap `linewidth` is historical input: accepted and dropped.
* **Lenient reading** keeps unknown root records verbatim among the items and
  unknown or invalid members in the item's `extra`, clamps the repeat count, and
  keeps undecodable image bytes; each is a diagnostic.
* **Writer policy:** always `kicad_wks` with `(version 20231118)`, generator
  `kicad_rw` with this library's version (a writer identifies itself, so the
  file's own producer is not repeated), one setup with all seven members, then
  the items in order. Every text value is quoted, the default `rbcorner` anchor
  and default justification are omitted, and image bytes (PNG or JPEG) are
  written unchanged as quoted base64 `(data ...)` chunks of 76 characters.
  Strict writing refuses kept material, out-of-range values, and a missing
  start or end (lines, rectangles), pos
  (text, polygons, bitmaps), scale (bitmaps) or contour (polygons); both modes
  refuse a bitmap without image data that decodes completely, and a newer
  version unless `allowVersionDowngrade`.

## Jobset format (`.kicad_jobset`) notes

Implemented from `Jobset File Format.md`, including its answers to the
questions in [docs/jobset-spec-feedback.md](docs/jobset-spec-feedback.md).

```cpp
auto jobset = kicad::Jobset::read("fab.kicad_jobset");   // Result<Jobset>
for (const auto& entry : jobset->outputs())
    if (const auto* output = std::get_if<kicad::jobset::Output>(&entry))
        for (const kicad::jobset::Job* job : kicad::selectedJobs(*jobset, *output))
            std::println("{} -> {}", job->type, output->outputPath.value_or("(none)"));
```

* **Lexical layer.** Plain JSON: comments are a syntax error (unlike project
  files). Duplicate member names fail, as for every JSON format here. The writer
  emits UTF-8 without a byte-order mark.
* **Job settings are opaque** (`Job::settings`, always an object). Schema
  version 1 defines no job type's settings, so every settings object is kept
  verbatim: never decoded, defaulted or type-checked, and the conventional
  `description`, `output_filename` and `output_dir` are neither required nor
  added. This library executes nothing. `registeredJobTypes()`,
  `Job::isRegistered()` and `isDeprecatedJobType()` (the HPGL exports)
  report the type registry; no meaning is inferred from a prefix.
* **Typed:** `meta.version`, jobs (id, type, description, settings), and
  outputs of type `folder` and `archive` (id, `only`, description,
  `settings.output_path`, and an archive's `settings.format`). Unknown members
  of the root, `meta`, jobs, outputs and output settings are kept in `extra`;
  a folder's `format` is such a member. An absent description is the empty
  string, an absent `only` the empty array. An absent archive format stays
  absent and means `zip` (`archiveFormat()`); any other format string is kept.
* **Selection:** `selectedJobs()` gives the jobs an output runs: every job in
  jobs order for an empty `only`, otherwise each listed id that names a job, in
  `only` order, repeated as often as listed. Ids compare byte for byte; one
  naming no job is a dangling selection, kept and written but skipped.
* **Validation:** strict by default. Rejected: a missing `meta`, `jobs` or
  `outputs`; a `meta.version` that is missing, not an integer or below 1; a
  version above 1 (UnsupportedVersion); a job without an id, type or object
  settings; an output without a type or object settings, or whose type is not
  `folder` or `archive`; an `only`, `output_path` or archive `format` of the
  wrong JSON type; and a job or output id used twice. Accepted: non-canonical
  and empty ids and types, a missing `only`, output path or archive format, a
  repeated or dangling `only` entry, and `meta` extensions. An output without
  an id (older development files) is given a fresh one
  (`jobset::Output::idAllocated`).
* **Lenient reading** keeps a job or output record it cannot interpret,
  including an output of an unknown type or with a member of the wrong JSON
  type (even one bad `only` element), verbatim as a `jobset::KeptRecord` in its
  place, and reads a newer version; each is a diagnostic.
* **Writer policy:** `meta.version` 1, then every job and output in model order
  with id, type, description (empty when none), settings and each output's
  `only`. Job settings and kept records are written verbatim and never
  rewritten canonically. Strict writing refuses kept records; a job or output
  id that is not a canonical lower-case 8-4-4-4-12 UUID (`isCanonicalUuid()`),
  which is never re-spelled or replaced since `only` entries refer to it; an
  empty job type; a missing or empty output path; a format on a folder; a job
  id listed twice in one `only`; and everything strict reading refuses. A
  jobset read from (or a file declaring) a newer version is refused unless
  `allowVersionDowngrade`. `jobset::makeJob()` and `jobset::makeOutput()` create
  records with fresh canonical ids (an archive with format `zip`).

## Database library format (`.kicad_dbl`) notes

Implemented from `Database Library File Format.md`, including its answers to
the questions in
[docs/database-library-spec-feedback.md](docs/database-library-spec-feedback.md).

```cpp
auto dbl = kicad::DatabaseLibrary::read("parts.kicad_dbl");   // Result<DatabaseLibrary>
for (const auto& table : dbl->libraries())
    for (const auto& field : table.fields)
        if (table.applies(field))
            std::println("{}: column {} -> field {}", table.name, field.column, field.name);
for (const auto& problem : kicad::databaseMappingProblems(*dbl))
    std::println("{}", problem.message);
```

* **Scope.** The descriptor only: nothing connects to a database. The helpers
  cover what the descriptor itself defines:
  * `databaseLibrary::splitList()` splits a column value on `;`, tab, CR or LF. Empty
    items are dropped, and nothing is trimmed.
  * `databaseLibrary::Source::resolvedConnectionString()` replaces each exact
    `${CWD}` with the descriptor's lexically normalized directory, with no
    trailing separator. The path passed in must be absolute.
  * `databaseSymbolName()` gives a row's symbol name: the sub-library name,
    `/` and the key with `<>":\`, tab, LF and CR replaced by `_`
    (`databaseLibrary::sanitizeKey()`). With `globally_unique_keys`, it is the
    sanitized key alone.
  * `databaseLibrary::TableMapping::applies()` reports whether a field mapping is
    applied. A `Footprint` mapping of the `footprints` column is not.
* **Lexical layer.** JSON, with `//` and `/* */` comments accepted on reading.
  The writer never emits comments. Duplicate member names fail.
* **Typed:** `meta` (version, advisory `filename`), root name, description,
  `source`, `libraries`, `cache` and `globally_unique_keys`, and in each table
  the five required columns, `pins`, `properties` and `fields`. Scalars with a
  documented default are optional: absent means the default
  (`*_or_default()`), and is not written. Zero is an ordinary value. Unknown
  members at every level are kept in `extra`.
* **Validation:** strict by default. Rejected:
  * a root that is not an object;
  * a missing `meta` or `meta.version`, or a version that is not a
    non-negative integer;
  * a `libraries` that is not an array;
  * a table or field entry that is not an object;
  * any known member of the wrong JSON type;
  * two tables sharing a nonempty name (DuplicateEntry).

  Other missing members take their defaults. The required table and field
  members are then empty, and `databaseMappingProblems()` reports them,
  along with duplicate names. Those are mapping problems, and they do not stop
  reading or writing. Lenient reading keeps a wrongly typed member in its
  object's `extra` (and writes it back), keeps duplicate names, and drops a
  non-object table or field entry, each with a diagnostic.
* **Versions.** Version 0 is upgraded. Each `ki_description` or
  `ki_fp_filters` field record transfers its column into
  `properties.description` or `properties.footprint_filters`. Records are
  processed in order, so the last one wins, even over a property already
  present. The records remain ordinary fields and are written. A newer version
  is read and marked (`isNewerVersion()`, plus a diagnostic in lenient
  mode), with all unknown material kept. It is rewritten as version 1 only
  with `allowVersionDowngrade`, and only when no object holds members this
  library does not interpret. A member counts as uninterpreted if version 1
  doesn't define it, or if it has the wrong value type. Otherwise the write
  fails with ConversionRefused. Overwriting a file
  that declares a newer version also needs `allowVersionDowngrade`.
* **Writer policy:** `meta.version` 1; every table's name, table, key, symbols
  and footprints, even when empty; its `properties` object and `fields` array;
  and the optional scalars that are present. Table and field order is kept.
  Strict writing also refuses a `/` in a sub-library name and a negative cache
  value. `timeout_seconds` has no range.
* **Password.** `source.password` is kept as read and written back, unless
  `WriteOptions::omitDatabasePassword` is set. The library never reads a
  credential store, and `kicad_show` never displays the password.

## Design blocks (`.kicad_block`, `.kicad_blocks`) notes

Implemented from `Design Block Directory Format.md`, including its answers to
the questions in
[docs/design-block-spec-feedback.md](docs/design-block-spec-feedback.md).

```cpp
auto library = kicad::DesignBlockLibrary::read("Blocks.kicad_blocks"); // Result<DesignBlockLibrary>
for (const auto& item : library->items())
    std::println("{}: {} (schematic: {}, board: {})", item.name, item.block.metadata().description,
                 item.hasSchematic, item.hasBoard);

auto block = kicad::DesignBlockLibrary::readItem("Blocks.kicad_blocks", "Divider");
block->block.metadata().fields.push_back({"Reviewed", "yes"});
if (auto written = block->block.writeToLibrary("Blocks.kicad_blocks", "Divider"); !written)
    /* written.error() */;
```

* **Layout.** A block is a directory `NAME.kicad_block` holding optional
  `NAME.kicad_sch`, `NAME.kicad_pcb` and `NAME.json`. A payload is offered
  only when its file is a regular file (or a link to one). A dangling link is
  absent. A directory or any other non-file at one of those names is an
  error. Payloads are ordinary schematic and board files, read
  and written exactly as standalone ones (the same options, version rules and
  conversions); the container never rewrites them. A library's blocks are its
  immediate child directories (or links to them) named `*.kicad_block`, with
  the suffix removed once. Nothing is searched recursively, and other entries
  are ignored. Names are compared exactly, and blocks are listed in byte
  order. Names that differ only in case or Unicode normalization are distinct
  blocks. They get a warning in `DesignBlockLibrary::portabilityWarnings`,
  even on a strict read. `designBlockNamesCollide()` applies Unicode 16.0
  full case folding and canonical equivalence, using tables generated by
  `Tools/GenerateUnicodeTables.py`. The library-table nickname is not stored in
  the library.
* **Names.** `isValidDesignBlockName` (the reading rule): nonempty,
  without `<`, `>`, `"`, `\`, `:`, tab, LF or CR. Writing
  (`isWritableDesignBlockName`) also requires valid UTF-8. It refuses `/`,
  `?`, `*`, `|`, C0 controls and DEL, and a trailing dot or space. It also
  refuses a Windows reserved base name: CON, PRN, AUX, NUL, COM1–9 or LPT1–9
  before the first dot, in any case.
* **Metadata** (`designBlock::Metadata`): `description`, `keywords` and the
  ordered `fields` mapping (kept in file order, names unique), with unknown
  members kept in file order in `extra` (`OrderedJson`). A missing file means
  empty values. Plain JSON: comments are refused, and so are duplicate member
  names (leniently, the last value is used). Lenient reading keeps a wrongly
  typed known member verbatim in `extra`, and strict writing refuses it until
  it is repaired. The writer always emits all three members in that order,
  then the kept ones.
* **Reading** is strict by default. It refuses an invalid name, a block with
  neither payload, metadata that is not valid (bad JSON, a root that is not an
  object, a wrongly typed known member, a non-string field value), and any
  payload it is asked to read that fails. `designBlock::Parts` selects which
  payloads to read. Metadata is always read, and `has_*` always reports which
  files exist. Lenient reading is best-effort. An unreadable part is recorded
  in `designBlockLibrary::Item::problems`, and the rest of the block stays available.
  A block whose name is invalid goes in `DesignBlockLibrary::failures`. A
  block with neither payload is kept, but it offers nothing to place.
* **Writing** (`DesignBlock::writeToLibrary`) validates everything before it touches
  the disk. A new block is staged in a hidden sibling directory and renamed
  into place. An existing one is updated file by file, each file replaced
  atomically. A stale payload the new block lacks is removed, and other
  entries in the block directory are kept. Existing payloads declaring a
  newer format version are protected, as for `Schematic::write` and
  `Board::write`, and are checked before any file changes. Strict
  writing refuses a block with neither payload. `DesignBlockLibrary::deleteItem` refuses
  a block directory holding unrelated entries unless explicitly asked to
  remove them too.
