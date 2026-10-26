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

auto project = kicad::Project::read("board.kicad_pro");  // Result<Project>
if (!project) {
    std::println("{}: {}", kicad::toString(project.error().code), project.error().message);
    return;
}
for (const auto& cls : project->netSettings()->classes.value_or({})) {
    std::println("{} clearance={}", cls.name, cls.clearance.value_or(0.0));
}

project->textVariables().emplace()["REV"] = "C";
if (auto written = project->write("board.kicad_pro"); !written) {
    // written.error()
}
```

Boards work the same way:

```cpp
auto board = kicad::Board::read("board.kicad_pcb");  // Result<Board>
for (const auto& item : board->items()) {
    if (std::holds_alternative<kicad::board::Via>(item)) {  // typed objects...
        const auto& via = std::get<kicad::board::Via>(item);
        std::println("via at {} {}", via.at.x, via.at.y);
    }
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
