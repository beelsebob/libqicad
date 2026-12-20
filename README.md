# qicad

A clean-room C++23 library for reading, validating and writing KiCad files,
implemented solely from the format specification in
[`docs/`](docs/) (no KiCad source code was consulted).

Supported formats (the only ones currently specified):

| File | Model | Format version |
| --- | --- | --- |
| `*.kicad_pro` (portable project settings, JSON) | `qicad::Project` | schema 4 |
| `*.kicad_prl` (per-user local state, JSON) | `qicad::LocalState` | schema 7 |
| `*.kicad_pcb` (board, S-expression) | `qicad::Board` | writes 20260206, reads ≤ 20261217 |
| `*.kicad_mod` (footprint library item, S-expression) | `qicad::Footprint` | writes 20260206, reads ≤ 20261217 |
| `*.pretty` (footprint library directory of `.kicad_mod` items) | `qicad::FootprintLibrary` | none (each item has its own) |
| `*.kicad_sch` (schematic, S-expression) | `qicad::Schematic` | writes 20261130, reads ≤ 20261130 |
| `*.kicad_sym` (symbol library, S-expression) | `qicad::SymbolLibrary` | writes 20261130, reads ≤ 20261130 |
| `*.kicad_symdir` (symbol library directory of `.kicad_sym` members) | `qicad::SymbolLibraryDirectory` | none (each member has its own) |
| `*.kicad_dru` (custom design rules) | `qicad::CustomRules` | version 2 |
| `fp-lib-table`, `sym-lib-table` (library tables) | `qicad::LibraryTable` | writes 7, reads any |
| `*.kicad_wks` (worksheet / drawing sheet, S-expression) | `qicad::Worksheet` | writes 20231118, reads ≤ 20231118 and legacy `page_layout` |
| `*.kicad_jobset` (jobset, JSON) | `qicad::Jobset` | schema 1 |
| `*.kicad_dbl` (database library descriptor, JSON) | `qicad::DatabaseLibrary` | writes 1, reads 0 and 1 (newer read as 1) |
| `*.kicad_block` (design block directory: schematic, board, JSON metadata) | `qicad::DesignBlock` | none (each payload has its own) |
| `*.kicad_blocks` (design-block library directory of `.kicad_block` blocks) | `qicad::DesignBlockLibrary` | none |

Each file type provides a strongly typed API. Value types shared by these
formats (text, strokes, drawn shapes, paper, title blocks, groups, tables,
embedded files) are in `KiCad/Drawing.hpp` and `KiCad/EmbeddedFiles.hpp`, and
the `qicad::geo` vectors, lines, boxes and polygons they are built on (and
matrices to transform them with) in `KiCad/Geometry/`.

There are currently no known parts of any format that the parser cannot
handle. `qicad::Unrecognized` (`KiCad/Unrecognized.hpp`) is there just in case:
if a file turns out to contain something the library does not understand, that
part is held as an opaque `qicad::Unrecognized` (its keyword and its text are
readable) and written back exactly as it was read, so it is preserved. A `#`
comment line is kept the same way, as a `qicad::Comment`.

## Building

Requires CMake ≥ 3.25, a C++23 compiler with `<expected>`, nlohmann_json ≥ 3.11
(found with `find_package`, or downloaded when `QICAD_FETCH_JSON=ON`), libpng
(reading and writing PNG images), libjpeg (used only to read image resolution
when old schematics are upgraded), FreeType, HarfBuzz and Fontconfig (used only by
`Font::measureText`), ICU's common library (Unicode case mapping in
rendered-text arithmetic), libgit2 ≥ 1.5 (repository information in rendered
text, and cloning libraries; found with pkg-config), and libcurl and libarchive ≥ 3.3
(downloading and unpacking libraries; on macOS Homebrew's libarchive is found
automatically).

```bash
cmake --preset release
```

```bash
cmake --build --preset release && ctest --preset release
```

The presets (`CMakePresets.json`) need Ninja. `release`, in `build/release`, is what the tests
normally run against, with all the effects of optimisation. `debug`, in `build/debug`, is
unoptimised, with assertions, for finding out what is going on. Without a preset or a build
type, CMake builds Release.

A release build holds the unit tests to a time limit: each case may take at most 0.5 s, and
all of them 0.2 s on average (`Tests/CMakeLists.txt`). `qicad_tests` prints how long each case
took and lists the slowest; `qicad_tests NAME` runs only the cases whose names contain `NAME`.

The performance tests are left out of those runs. Run them when a change may affect speed, all
of them or one area's (`brep`, `clearances`, `copper`, `designRules`, `drawing`,
`spatialIndex` or `zoneFill`):

```bash
ctest --preset performance
```

```bash
ctest --preset performance -R performance_zoneFill
```

The tests read the PDFs the library draws back with PDFium, which they build from the
submodules `ThirdParty/pdfium`, `ThirdParty/dragonbox` and `ThirdParty/fast_float`
(`git submodule update --init ThirdParty/pdfium ThirdParty/dragonbox ThirdParty/fast_float`)
with abseil, Highway, HarfBuzz's subsetter, ICU, FreeType, libjpeg and zlib, and Clang or
GCC. Without them those checks are left out; the library does not use PDFium.

Options: `QICAD_BUILD_TESTS`, `QICAD_BUILD_TOOLS`, `QICAD_WARNINGS_AS_ERRORS`
(default on), `QICAD_USE_CONDA` (default off: conda environments on PATH are
not searched for dependencies), `QICAD_FETCH_JSON`, `QICAD_WITH_JPEG` (default on; when off, JPEG images in
old schematics keep their stored scale), `QICAD_WITH_FONTS` (default on; when
off, `Font::measureText` fails with `RenderingFailed`), and `QICAD_EVENT_LOOP`, the event
loop that calls the functions given to `startJob()`: `COCOA` (the default on Apple systems),
`WIN32` (on Windows), `GLIB` (for GTK, and most Qt programs on Linux; it needs GLib, which is
under the LGPL) or `NONE` (the default elsewhere). The library installs a CMake package:
`find_package(qicad)` → `qicad::qicad`.

### Reference documentation

With [Doxygen](https://www.doxygen.nl) installed (1.18 is what it is made with), the `docs`
target makes two references from the comments in the source: `docs/api/index.html`, the public
API, for programs that use the library, and `docs/project/index.html`, the whole project, with
what implements it, the tools and the tests.

```bash
cmake --build --preset release --target docs
```

They are made, not kept in the repository. `docs/doxygen` has their settings and front pages.

## Usage

Each file type is represented by a class (`Project`, `Board`, `Schematic`,
...) that provides read-only accessors to get at the various things stored in
that file, over a plain content struct (`project::Content`, `board::Content`,
...).  A document is changed only through a named `transaction`, whose
`Mutable` records every change: transactions can be undone and redone (their
names, from `undoName()` and `redoName()`, can label an undo menu), and
`documentModificationState()` says whether the document is where it was last
read or saved.  A project file, for example, is read, inspected, edited and
written back like this:

```cpp
#include <QiCad/KiCad.hpp>

using namespace qicad;

Result<Project> project = Project::read("board.kicad_pro");
if (!project) {
    std::println("{}: {}", to_string(project.error().code), project.error().message);
    return;
}

const std::optional<project::NetSettings>& netSettings = project->netSettings();
if (netSettings) {
    for (const project::NetClass& netClass : netSettings->classes) {
        std::println("{} clearance={}", netClass.name, netClass.clearance.value_or(0.0));
    }
}

StringMap textVariables = project->textVariables().value_or(StringMap{});
textVariables["REV"] = "C";
Result<void> changed = project->transaction("Set revision", [&](Mutable<Project>& m) { m.setTextVariables(textVariables); });

Result<void> written = project->write("board.kicad_pro");
if (!written) {
    // written.error()
}
```

Boards work the same way:

```cpp
Result<Board> board = Board::read("board.kicad_pcb");
for (const board::Item& item : board->items()) {
    if (const board::ViaItem* via = qicad::getIf<board::ViaItem>(&item)) {  // typed objects...
        std::println("via at {} {}", via->at.x(), via->at.y());
    }
}
// ...and forms the library does not type are qicad::Unrecognized items.
// Typed items are held by pointer (qicad::Indirect), so Board.hpp need only
// declare them: qicad::getIf, qicad::get, qicad::holdsAlternative and
// qicad::visit see through the pointer, and KiCad/Board/Items.hpp (included by
// KiCad/KiCad.hpp) defines every item.

// Each element of a list has an ItemId; items with a UUID can be found by it.
board->transaction("Add via", [&](Mutable<Board>& m) -> Result<void> {
    ItemId added = m.addItem(board::ViaItem{});
    return m.removeItem(Uuid("0b6b1f9a-0000-4c1e-8b7a-0000000000aa"));
});
std::println("Undo {}", board->undoName().value_or(""));  // "Undo Add via"
board->undo();
```

### Opening a project

`ProjectContext` opens a whole project from any one of its files (`.kicad_pro`,
`.kicad_pcb` or `.kicad_sch`): the project, its board, the board's custom rules, the
top-level schematics, and the library tables and path variables they are shown under.

```cpp
auto context = ProjectContext::open("Keyboard Hub.kicad_pcb");
if (!context) {
    // context.error() names the file that is there but cannot be read
}
if (context->board) {                                              // null without one
    auto mask = context->board->layerShape("F.Mask", *context);    // under its custom rules
    auto drawn = context->board->exportPdf("hub.pdf", *context);
}
for (std::size_t i = 0; i < context->schematics.size(); ++i) {
    Environment environment = context->schematicEnvironment(i);
    auto report = context->schematics[i].schematic->checkElectricalRulesAndWait(environment);
}
```

A file that is missing leaves its member empty, but one that cannot be read is an error, so
no `rules` always means that there are none. What custom rules can change (masks' and
paste's openings, zones' fills and drawings that refill them, design rule checks, Gerber
files and 3D models) takes the
context itself; with an `Environment` instead, the rules are an argument of their own, null
for none. Everything else takes an `Environment`.

Copying an `Environment` is cheap: its copies share one stylesheet (a `qicad::Shared`) until one
changes it. So it is read through a pointer, `environment.stylesheet->pcb`, and changed through
`environment.stylesheet.edit().pcb` or by assigning a whole `Stylesheet`.

`changedFiles()` says which files have changed, appeared or gone since, sheets read later
included; open a new context to read them again, and tell it of a file the program itself has
written with `markCurrent()`. The schematics are shared with the environment's cache, so edit
a copy of one. A context can be moved, and the environments it gave stay valid.

A file's contents can be read from elsewhere while its path, and everything found from that, stay
its own: from another file, or from memory, such as what an editor has not saved. This works for
the project, board, custom rules and schematics, with the sheets below them, even for files not
there yet. A substitute that cannot be read is an error, never replaced by the saved file, and
`changedFiles()` watches both.

`autosave::findNewestUnsaved()` finds what KiCad 10 holds of a project that its files do not, in
autosaves and in the history it keeps, without changing either. It gives the newest version of each
file the project uses, leaving out those that only KiCad's history still remembers:

```cpp
auto unsaved = autosave::findNewestUnsaved("Keyboard Hub.kicad_pro");
ProjectContextOptions options;
for (const auto& each : unsaved->value) {
    options.substitutes[each.source] = each.substitute();
}
auto newer = ProjectContext::open("Keyboard Hub.kicad_pro", options);
```

`unsaved->diagnostics` says what could not be looked in: only when it is empty too does finding
nothing mean that there was nothing to find. `autosave::findUnsaved()` gives every version of every
file instead, for a program that lets its user choose.

### Checking design rules

A board's design rules are checked under the rules its files specify, or any others
a program makes (`drc::RuleSet`), with the results as data: each violation's check,
severity, items, locations, measured and required values, and the marker that a
project's `drc_exclusions` can exclude it by (see `KiCad/DesignRules.hpp`).

```cpp
auto context = ProjectContext::open("board.kicad_pcb");

// As KiCad's own check does, this measures the zone fills stored in the board.
auto report = context->board->checkDesignRulesAndWait(*context);
for (const auto& violation : report->violations) {
    std::println("{}: {}", to_string(violation.severity), drc::describe(violation, *context->board));
}
std::println("{} errors", drc::totals(*report).errors);
```

`drc::groupViolations()` gathers a report's violations of one check between the same
nets, as two tracks run too close report a violation for each pair of their segments,
and `drc::describeNets()` shows those nets without repeating the path they share.

`Board::checkDesignRules()` is the same without waiting, its report arriving on
another thread, while the `DesignRules` job fills the zones first and keeps the
board's authoritative list up to date.

So far copper clearance and shorts are checked (`clearance`, `shorting_items` and
`tracks_crossing`), and holes (`hole_clearance`, `physical_hole_clearance`,
`hole_to_hole`, `holes_co_located`, `drill_out_of_range`,
`microvia_drill_out_of_range`, `hole_aspect_ratio`, `annular_width`, `via_diameter`,
`microvia_stack_depth`, `microvia_stack_not_filled`, `malformed_microvia_stack_span`,
`microvia_crosses_core` and `through_hole_pad_without_hole`), how pads are made
(`padstack` and `padstack_invalid`), the board's edge (`copper_edge_clearance`,
`copper_outside_board`, `invalid_outline` and `text_on_edge_cuts`), `physical_clearance`,
items one at a time (`track_width`, `track_segment_length`, `track_angle`,
`text_height`, `text_thickness`, `items_not_allowed`, `assertion_failure`, `via_dangling`
and `connection_width`), how copper connects (`unconnected_items`, `track_dangling`,
`isolated_copper` and `starved_thermal`), copper's shape (`copper_sliver`), footprints' courtyards (`courtyards_overlap`,
`malformed_courtyard`, `missing_courtyard`, `pth_inside_courtyard` and
`npth_inside_courtyard`), the silkscreen (`silk_overlap`, `silk_over_copper`
and `silk_edge_clearance`), footprints, text and layers an item at a
time (`footprint`, `footprint_type_mismatch`, `footprint_scaled_with_pads`,
`mirrored_text_on_front_layer`, `nonmirrored_text_on_back_layer` and
`item_on_disabled_layer`), the solder mask (`solder_mask_bridge`, which reports openings
reaching copper of another net, apertures of the mask alone over copper of two nets, and copper's
openings that meet or come nearer than the board's `solder_mask_min_width`), and routes
(`length_out_of_range`, `too_many_vias`, `skew_out_of_range`, `diff_pair_gap_out_of_range` and
`diff_pair_uncoupled_length_too_long`, in space or in time by the project's tuning profiles,
routed arcs measured along their curves), net chains (their trunks' and stubs' lengths, and
`net_chain_return_path`) and `missing_tuning_profile`. Tuning profiles' geometry and creepage
need generated data that no file holds. Every other
check is listed in `Report::skipped`, so a report with no violations does not yet mean a board
passes everything KiCad checks.

### Projects with several top-level sheets

A KiCad project can list several top-level sheets, each with a hierarchy of its own below
it, which make one design. `ProjectContext` sets this up; by hand, given the project, every operation on a whole schematic covers
them all, and gives the same from whichever of them it is asked: plots, connectivity, the
electrical rules, netlists, annotation and page numbers. The environment says which project,
and which of its sheets the schematic is:

```cpp
environment.project = &project;
environment.projectPath = "amp.kicad_pro";
auto written = logic->exportPdf("amp.pdf", environment.forSchematic(*logic, "logic/logic.kicad_sch"));
```

The other top-level sheets are read from where the project has them. Names and paths then
start with each one's name, as in KiCad: the net `/Logic/Timing/CLK`, where the only
top-level sheet's would be `/Timing/CLK`. `Schematic::hierarchy()` and `forEachSheet()` are
still of the one schematic and what is below it.

### Checking symbols and footprints

`symbolChecker::check()` and `footprintChecker::check()` look at one library symbol or
footprint as KiCad's checkers do, with KiCad 10's rules or KiCad 11's, as `docs/Symbol
Checker.md` and `docs/Footprint Checker.md` describe them: duplicate pin numbers, power
symbols, pins off the grid; courtyards, pads, holes, net ties, and silkscreen over the
mask's openings. `QiCad/SymbolChecker.hpp` and `QiCad/FootprintChecker.hpp` list what is
done where those are silent.

```cpp
const auto report = qicad::footprintChecker::check(footprint->content(), environment,
                                                   {.release = qicad::CheckerRelease::KiCad11});
for (const auto& finding : report.findings) {
    std::println("{}: {}", to_string(finding.severity), describe(finding, footprint->content()));
}
```

### Checking electrical rules

A schematic hierarchy's electrical rules are checked in the same way, under the rules
its project specifies or any others (`erc::RuleSet`): pins left unconnected or
undriven, conflicting pin types by the project's pin matrix, labels and sheet pins
that do not match, names at odds, units missing, text variables left unresolved and
the rest of `docs/Electrical Rule Checking.md`. Each violation carries its items,
locations and the marker a project's `erc_exclusions` can exclude it by (see
`KiCad/ElectricalRules.hpp`).

```cpp
auto report = schematic->checkElectricalRulesAndWait(environment.forSchematic(*schematic, "root.kicad_sch"));
for (const auto& violation : report->violations) {
    std::println("{}: {}", to_string(violation.severity), erc::describe(violation));
}
```

Placed symbols are compared with their libraries' definitions (`lib_symbol_issues`,
`lib_symbol_mismatch`) when the environment carries `SymbolLibraries`: the libraries a
global and a project `sym-lib-table` name, read when first wanted, derived symbols
flattened onto their roots. `libraryPaths::pathVariables()` sets up the path variables
their URIs use as KiCad would (the process environment, `kicad_common.json`, the stock
library defaults), and `libraryPaths::userSettingsDirectory()` finds the global table:

```cpp
const auto settings = qicad::libraryPaths::userSettingsDirectory();
qicad::libraryTable::ResolveOptions options{.validation = qicad::Validation::Lenient,
                                            .variables = qicad::libraryPaths::pathVariables(),
                                            .useEnvironment = true,
                                            .fallbackName = qicad::libraryPaths::historicalAlias};
auto libraries = qicad::SymbolLibraries::open(*settings / "sym-lib-table", projectDirectory / "sym-lib-table", options);
environment.symbolLibraries = libraries->value;
```

Variants' symbol overrides are checked against the same libraries
(`variant_symbol_invalid`, `variant_symbol_incompatible`). With `FootprintLibraries` (the
same, from `fp-lib-table`s) in `environment.footprintLibraries`, placed symbols' footprint
fields and pin maps are checked against the footprints they name (`footprint_link_issues`,
`pin_map_bad_pad`, `pin_map_unmapped_pin`). Checks without what they need, simulation
models among them, are not run, and the report's `skipped` says so. `Schematic::checkElectricalRules()` is the same without
waiting, and the `ElectricalRules` job keeps the authoritative report up to date.
`erc::reportFile()` and `erc::reportJson()` write a report in the text and JSON forms
KiCad writes its own in, with KiCad's English messages and item descriptions
(`erc::kicadItemDescription()`).

### Annotating

`Schematic::annotate()` gives a project's symbols their references, as `docs/Schematic
Annotation.md` describes: in the whole schematic, one sheet or a selection
(`schematic::AnnotationScope`), keeping the references there are or numbering afresh, in
the order and from the numbers the project's settings or `schematic::AnnotationOptions`
choose. Each placement of a sheet has references of its own, and a project's top-level
sheets are numbered together. Net chains go on naming the symbols they did.
`Schematic::clearAnnotation()` takes the numbers away.

```cpp
auto report = schematic->annotate(environment.forSchematic(*schematic, "root.kicad_sch"), {.reset = true});
for (const auto& change : report->changes) {
    std::println("{}: {} -> {}", change.sheetName, change.before, change.after);
}
```

The schematic itself is changed by one transaction, which can be undone. Other sheets'
documents are shared, so those that change are copied: `report->sheets` has the new ones and
their paths, for the caller to write, and the environment's cache gives them from then on.
`report->usedDesignators` is the project's new history of references, when it has changed,
and `report->problems` is what the electrical rules' annotation checks still find.

### Numbering pages

KiCad gives a page number to each sheet without one, and a new one to each whose number
another sheet has, whenever it loads a schematic, and so do plots, ERC, netlists and
annotation here: sheets are taken by the numbers they have, so the first sheet to claim one
keeps it. If two top-level sheets claim one, the one the project lists first keeps it here,
where KiCad's choice can vary between its builds. None of them saves the numbers.
`Schematic::renumberPages()` does, across all of a project's top-level sheets, leaving
alone every number that is neither missing nor repeated:

```cpp
auto report = schematic->renumberPages(environment.forSchematic(*schematic, "root.kicad_sch"));
for (const auto& change : report->changes) {
    std::println("{}: {} -> {}", change.sheetName, change.before.value_or("none"), change.after);
}
```

As for annotating, the schematic is changed by one transaction, `report->sheets` has the
other documents that change, and nothing is written.

### Settings

A board or schematic is configured partly in its own file and partly in its project's.
`Board::settings()` and `Schematic::settings()` gather both, each setting named by its path
in the file that holds it: `setup.pad_to_mask_clearance` and `title_block.rev` in the
board, `board.design_settings.rules.min_clearance` and `text_variables.VERSION` in the
project. Each `Setting` says which file holds it, its type and unit, what it does, its
value if stored and its default where the documentation gives one. An entry of a list
is named by its own name, though it holds dots or spaces: `layers.In1.Cu.type`,
`setup.stackup.layers.dielectric 1.thickness` (a dielectric's further sections by number,
`...dielectric 1.sections.1.thickness`), `property.REV`, `net_settings.classes.Power.clearance`.
An entry with no name is numbered from 1: `board.design_settings.track_widths.2`,
`board.design_settings.via_dimensions.2.drill`, `net_settings.netclass_patterns.1.pattern`.
Setting the number after the last adds an entry, and unsetting one removes it. Setting a
whole entry (`net_settings.classes.Signal` to `{"clearance": 0.2}`) adds or replaces it.
A member of an entry that isn't there is refused, so a misspelt name never makes a new one.
Colours (`colour`) are written as the value already there is, `rgba(R, G, B, A)` in the
project and `#RRGGBBAA` in a board's stackup when there is none. Neither convention comes
from the documentation, which says only that a colour's text is to be kept.
A setting that the documentation limits to a few values lists them in `choices` and has a
`kind` of its own: `severity` (the DRC and ERC rule severities), `layer type`,
`dielectric model`, `teardrop target` and `edge connector`. `typeName()`, which `ls --long`
and the menu show, gives that kind in place of `string`.

Some of these are stored as numbers, each with a documented name, listed in
`choiceValues`:
- `line style` (a net class's `line_style`);
- the zone defaults `zone fill`, `zone border`, `pad connection`, `corner smoothing` and
  `island removal`;
- `annotation order` and `annotation method`;
- `simulator mode`;
- `pin conflict` (the ERC pin map).

Such a setting is set by name or by number (`set ... line_style dash`). It is stored as the
number, and `choiceName()` gives the name back.

A net class named by a netclass pattern or assignment, and a class's `tuning_profile`, list
the names the project has as their choices (`openChoices`). Any other name is accepted too.
`addProjectChoices()` fills them in for a setting not yet there.

`settingLabel()` gives a friendly name for a setting or group, for menus to show
(`Pad to mask clearance` for `setup.pad_to_mask_clearance`). It looks the name up by
pattern (`layers.*.type` is `Type`); a key itself, such as a layer's or a net class's, has
none.
The members of `setup.pcbplotparams`, which the library keeps without interpreting, are
settings too, typed by what they hold:

```cpp
auto clearance = board->setting("board.design_settings.rules.min_hole_clearance", &project);
std::println("{}", qicad::settingText(*clearance->effectiveValue()));  // 0.25 when unset
board->setSetting("setup.pad_to_mask_clearance", qicad::Json(0.05));
board->setSetting("board.design_settings.rules.min_clearance", qicad::Json(0.15), &project);
board->setSetting("board.design_settings.rules.min_clearance", std::nullopt, &project);  // back to its default
```

A setting changes the file that holds it, the board, schematic or project, by one
transaction, and nothing is written. `Board::readSettings()` reads only the forms of a board file that
hold its settings, and `Board::writeSettings()` writes back only those that changed, leaving
the rest of the file byte for byte; `Schematic` has the same. A board reads the project's `board`,
`net_settings`, `text_variables`, `pcbnew`, `component_class_settings` and
`tuning_profiles`; a schematic its `schematic`, `erc`, `net_settings` and
`text_variables`. The per-user `.kicad_prl` is not among them.

### Exporting netlists

A schematic hierarchy exports its netlist in the formats `docs/Netlist Export.md`
describes: the native version-E file a board is updated from, its generic XML form,
the OrCAD PCB II, CADSTAR, PADS-PCB and Allegro/Telesis text formats, and the ngspice
circuit and subcircuit of `docs/SPICE Netlist Export.md`. Connectivity is derived afresh
under the chosen variant and the job's text-variable overrides (`netlist::Options`).
Annotation and duplicate sheet names are checked first, but their warnings do not stop
the export. `Schematic::netlist()` gives the version-E tree itself (`KiCad/Schematic/Netlist.hpp`).

```cpp
netlist::Options options{.format = netlist::Format::Pads};
auto warnings = schematic->exportNetlist("board.asc", environment.forSchematic(*schematic, "root.kicad_sch"), options);
```

Library URIs and variants' alternate symbols come from `environment.symbolLibraries`.
Footprints' pads come from `environment.footprintLibraries`, and pins map onto them as
pin maps say. An Allegro export also writes its device files into a `devices` directory
beside the main file.

A SPICE export writes each component as its simulation fields (`Sim.Device`, `Sim.Type`,
`Sim.Library`, `Sim.Name`, `Sim.Params`, `Sim.Pins` and the older `Spice_*` names) or its
reference and Value describe it. Built-in models are declared in the file. Library models
are included from where the project directory or `SPICE_LIB_DIR` finds them, or are
decompressed from the files the schematic embeds, and are derived when their parameters
are overridden. A library model whose type, level or version has no built-in element is
called as the library defines it and takes no overrides. So is a switch or transmission-line
card, and a semiconductor card that assigns what its type does not know, though these keep
their type's element letter and terminals. The schematic's directive text is written as it is. A component whose
model cannot be made fails the export, and the error names each one; `exportNetlist`
still writes the rest of the netlist. So does a library whose own `.include` cannot be found
or read, though its other models are still used, and a library that does not parse: a
`.subckt` with no name, no `.ends` or a bare word after its parameters, or a `.model` with
no name, no type, a parameter's name that is no identifier, or a name with nothing after it
ending its statement, even inside a subcircuit.

Libraries are read as KiCad's declaration grammar, quirks included, straight from the text
rather than line by line:

- A line ends at LF, CR LF or CR CR LF, never a lone CR, which is kept as a character, as
  are a form feed, a vertical tab and a byte-order mark (so a leading one hides the first
  keyword). A statement starts a line, perhaps after spaces and tabs, and a `*` line is a
  comment.
- A continuation is a line ending, perhaps after a comment, then any `*` lines, then a line
  starting `+`. A blank line, or a line of a `;`, `$` or `//` comment, is no `*` line, so it
  ends the statement and a `+` line after it is passed over.
- Spaces, tabs and continuations separate words, and so do `(`, `)`, `,` and `=` between a
  model's words, around a subcircuit's name and between a header's parameters; parentheses
  need not balance. A comment (`;`, `$` or `//`) is found only where a statement could end,
  so `X$1` is a name, `1$c` a value and `${KIPRJMOD}/x.lib` an empty unquoted path.
- `.model` and `.subckt` are matched in any case by prefix and need a separator or line
  ending after them, so `.model(D1 D)` is read and `.modelx` fails. A name or type runs to a
  separator and may start with anything: `.model $x D` names `$x`, and `D;c` and `D-1` are
  types. A VDMOS's `nchan` or `pchan` after any separator is its type's. A model's parameter
  is a name, a separator, then a value, perhaps empty, with no look ahead: `D(off is=1n)`
  makes `is` the value of `off` and fails at `1n`, and `D(= is 5)` is `is=5`. Parameters'
  names, in a model or a header, are identifiers (a letter or `_`, then letters, digits or
  `_`).
- A value starting `{` with a `}` anywhere after it runs to that `}`, comment markers and
  the lines between kept as written, and a comment's `}` closes it too; any other value runs
  to a separator or `;`, so `r=f(1)` fails while `r={f(1)}` is kept. Elsewhere braces, and
  quotes everywhere, are ordinary characters: `.subckt S {a b}` and `.subckt S "a b"` have
  two terminals, and `is='a;b'` is `'a` and a comment.
- A `.subckt` header's terminals run to white space (`S(a b)` has `a` and `b)`), a nameless
  `=` between them only separating. Its parameters start at its first assignment, perhaps
  after `params:`, and every word after must assign. Before an assignment's `=` any white
  space is passed over, blank lines too, then a continuation if that crossed no line ending,
  the `=` straight after its `+`: `rload` then `= 5` on a later line assigns, but not across
  a comment line, nor after a `+`; `rload ; note` then `+= 5` assigns, but then `+ = 5` has
  `5` a terminal. After the `=` come a continuation and then any white space, so `rload=`
  then `.ends` takes `.ends` as its value. A form feed, vertical tab or lone CR among its
  terminals fails. A header with no parameters whose line ends in a space or tab takes a
  `.param` (any suffix, so `.paramx=2` is `x=2`) starting the very next line as its
  parameters when its first assignment reads, and then fails if the rest does not. Its body
  is read as the file is, to a `.ends` with any suffix, its declarations its own.
- An include is `.inc` with any suffix, a separator, then its path: quoted, to the closing
  quote wherever it is (the lines between its own); else as written, to a comment or a line
  ending, either with no `+` line straight after it: spaces, and a continuation's comment,
  newline and `+`, are kept. The statement must end there, else it is no include. So
  `.include a.lib ; note` looks for `a.lib ` with its space, as KiCad does, and
  `.include a.lib ; c` then `+ b` for all of that, comment and newline too.
- Anything else (`.lib`, `.endl`, `.end`, an outer `.ends`, a lone `+` line) is passed over,
  so a section's models are the file's.

A library type selects the first built-in type, in table order, whose `.model` type begins
it, apart from case: `Diode` and `D-1` a diode, `npnx` an NPN by its level and version; any
type beginning `VDMOS` is one, P-channel when it holds `PCHAN`. The potentiometer's
`potentiometer` is a written spelling only: a library card of that type is a fallback. A
library that does not parse adds none of its models, and one included that does not parse
adds none of its own. A legacy component whose library lookup fails or finds such a
problem becomes raw SPICE, and its problem is not reported. A raw element's library is
included once for each way it is written, apart from the library models' includes, so one
file can be included more than once, as KiCad does. `netlist::SpiceOptions` chooses the
analysis commands, the save directives, the include paths, the sheet subtree exported and
where embedded libraries are decompressed.

Older schematics' `Spice_*` fields are migrated as the document describes, with deliberate
differences where KiCad changes a value's meaning:

- KiCad first respells the old `Meg` suffix as `M` across the whole legacy model text. That
  makes a source's `sin(0 1 2Meg)` 2 millihertz, and makes raw `x 2Meg` read as milli by
  SPICE. Here only a library model's name is respelt, so `OPA1Meg` is still looked up as
  `OPA1M`. A source's arguments are read in SPICE notation as written, and raw text is kept
  as written, so mega stays mega.
- When the library lacks the model, the raw element KiCad makes calls it by the respelt name,
  which that library does not define. Here the name is the one written.
- KiCad writes a lone `dc` argument into Value as it is, so `dc 1M` becomes 1 mega. Here it
  is read in SPICE notation first, as the other source arguments are, so it stays 1 milli.
- KiCad copies a library model's trailing parameters unconverted, so `1N4148 rs=1M` sets 1
  mega. Here they are read in SPICE notation as written, so `rs=1M` is 1 milli and `rs=1Meg`
  is 1 mega.

The semiconductor models' parameters are taken from ngspice 47, since the document leaves
each family's vocabulary to the implementation: every settable instance parameter that is
not an alias, then every model parameter in the order its table declares them. A family
has `level` and `version` wherever ngspice's table has them. Aliases and the flags that
select a polarity (the diode's `d` among them) are left out of that list. They resolve
library cards, through the identifier ngspice gives each parameter, and a polarity flag set
explicitly is written `name=value`. Where KiCad's own vocabulary differs, the
parameters a component may set and the order a derived model writes them in differ too:
this is a known limitation. `Tools/GenerateSpiceDevices.py` reads the device tables and
header identifiers of the ngspice release in `ThirdParty/ngspice` (a submodule) into
`src/Detail/SpiceDevices.inc`. The build needs only the generated file, not the submodule.

```cpp
netlist::Options spice{.format = netlist::Format::Spice};
spice.spice.saveAllVoltages = true;
auto files = schematic->netlistFiles(environment.forSchematic(*schematic, "root.kicad_sch"), spice);
```

### Reading components' simulation models

`Schematic::simulationModels()` gives each component's simulation model rather than a whole
netlist's text (`QiCad/Schematic/Simulation.hpp`). The SPICE export resolves models with the
same code, and the elements given here are expanded from the lines it writes, so the two
agree.

```cpp
auto models = schematic->simulationModels(environment.forSchematic(*schematic, "root.kicad_sch"));
for (const simulation::ComponentModel& model : *models) {
    if (model.status == simulation::Status::Error) { /* model.error says why; the others stand */ }
    for (const simulation::Element& element : model.elements) { /* "RN1.R1", its nodes, 10000 ohms */ }
}
```

- Each terminal lists the pads of the pin `Sim.Pins` assigns it, so pins sharing a net are
  told apart. `symbolPaths` are spelled as footprints' `path`.
- Subcircuits are expanded into primitive elements, their parameters evaluated. When one
  cannot be (a subcircuit that is not defined, or that has an `.if`, `.include` or `.lib`
  inside it), `elements` is empty and `expansionError` says why; the rest still stands.
  `.lib` sections of other files are not followed.
- An R, L or C's `value` has its `scale` and multiplicities applied. It is empty when it
  depends on a voltage, time or temperature, and for a number with anything but letters
  after it: ngspice reads a library's `4k7` as 4k.
- A model repeated for several units (`Sim.Decomposition`) has each copy's terminals in turn,
  and its elements are under the copy's number (`U1.2.R1`).

Numbers and expressions are read as ngspice reads them, with these deliberate differences:

- A call's parameter is evaluated where the call is, as other simulators do. ngspice 46
  evaluates `X1 a b S r={c}` with the `c` of `S` when `S` declares one.
- Multiplicities of nested calls and of the element multiply. In ngspice 46 the outermost
  replaces the others.
- A subcircuit's port named `0` or `GND` is that port, so it leads to the component's pin.
  ngspice takes it as ground.

### Exporting Gerber and drill files

A board exports its layers as Gerber X2 files (`docs/Gerber Export.md`) and its holes
as Excellon or Gerber drill files (`docs/Drill Export.md`). The options
(`board::GerberOptions`, `board::DrillOptions`) are the jobset's, with a fresh job's
defaults. The writers are separate classes too, `gerber::Writer` (`KiCad/Gerber.hpp`)
and `excellon::Writer` (`KiCad/Excellon.hpp`).

```cpp
board::GerberOptions gerbers{.baseName = "keyboard"};
auto files = board->exportGerbers("fab", context, gerbers);       // one file per layer, and the .gbrjob

board::DrillOptions drills{.baseName = "keyboard"};
auto holes = board->exportDrill("fab", environment, drills);       // keyboard.drl, ...
```

Curves stay exact: circular arcs are written as Gerber arcs. Regions with holes are written
as single contours with cut-ins. Standard pad and via shapes are flashed. These are not
written yet: the worksheet, pad numbers on fab layers, drill maps and the via-protection
(IPC-4761) files.

### What a board is as made

`Board` gives what its Gerber and STEP exports and design rule checks work from, so that a
program using it need not work it out again:

```cpp
auto mask = board->layerShape("F.Mask", context);       // openings: margins, untented vias, webs healed
auto parts = board->layerShapes(item, "F.Paste", context); // one item's, a part at a time
auto lands = board->copperShapes(item, "F.Cu", environment, board::LandHoles::Undrilled); // whole, as plotted
for (const geo::PolygonWithHoles2d& polygon : mask->polygons(0.005)) {}   // points: an outline, its holes

std::vector<board::UndrawnItem> undrawn;                       // to show what can be drawn:
auto shown = board->layerShape("F.Mask", context, &undrawn);   // all but these, each with its layer and error

board::Outline outline = board->outline();                     // Edge.Cuts, footprints' included
for (const board::OutlineFault& fault : outline.faults) {}     // its condition, places and items
// outline.region is what the loops that close enclose, whatever was left out for a fault.

board::Stackup stackup = board->effectiveStackup();            // stored, or this board's default
board::ResolvedViaProtection via = board->protection(viaItem); // its own, else the board's, else none
```

`context` is a `ProjectContext`, whose custom rules' `solder_mask_expansion` and solder paste
margins set the openings, the same in the exports. `GerberOptions::rules` and
`StepOptions::rules` (`MeshOptions::model.rules` for glTF) override them for one export, with
null for none. Without a list for `UndrawnItem`s, one text in a font that is not found fails the
whole layer. With one, only that item or footprint child is left out; the exports and design rule
checks never leave anything out this way.

A stackup's layers run from the front to the back. Each says what it is and gives its sections as
one list, so neither its name nor how the file splits a dielectric matters:

```cpp
for (const board::StackupLayer& layer : stackup.layers) {
    if (layer.conductor() == board::ConductorType::Copper) {}      // or SolderPaste
    if (layer.insulator() == board::InsulatorType::SolderMask) {}  // or Core, Prepreg, Silkscreen, Other
    if (layer.isSubstrate()) {                                     // the board's body: Core, Prepreg or Other
        for (const board::StackupSublayer& section : layer.sections()) {
            section.thickness, section.epsilonR, section.lossTangent;  // each unset if not stored
        }
    }
}
```

`InsulatorType::Other` is a `dielectric ...` layer that does not say whether it is core or prepreg.
A layer whose name and type say nothing known has neither a conductor nor an insulator type.

A default stackup leaves permittivity and loss tangent unset, and nothing is filled in for what a
stored one leaves out: which values to take is for the program using it.

### Finding items and where they are

`items<type>()` looks at the board's own items; `allItems` at those inside footprints too, in
board order. An item knows the footprint it is in, and can be copied out of it into board
coordinates, with the footprint's placement and scale worked into its sizes:

```cpp
for (const board::ShapeItem& shape : board->allItems<board::ItemType::Graphic>()) {
    const board::FootprintInstanceItem* footprint = shape.parent();  // null on the board itself
    qicad::Matrix3x3d placement = shape.parentTransform();           // the footprint's, as it is now
    board::ShapeItem placed = shape.toBoardSpace();                  // has no parent
}
for (const board::ItemView& item : board->allItems({board::ItemType::Graphic, board::ItemType::Via})) {}

for (const board::SegmentItem& track : board->items<board::ItemType::Segment>()) {
    track.startPoint(), track.endPoint(), track.centreline();        // on the board; arcs have them too
}
for (const board::DrilledHole& hole : board->drilledHoles()) {}      // vias' and pads', with their layers

for (const auto& [symbol, sheet] : schematic->allItems<schematic::ItemType::SymbolInstance>(environment)) {
    std::println("{}", sheet.path);                                  // a sheet used twice gives its items twice
}
```

Footprints and pads are found by name, all of them, as several may share one:

```cpp
for (const board::FootprintInstanceItem* u14 : board->footprints("U14", environment.forBoard(*board, "board.kicad_pcb"))) {
    for (const board::PadItem* pad : u14->pads("C1")) { pad->toBoardSpace(); }
    auto grounds = u14->padsWithFunction("GND");
}
```

A copied item has no parent, and `==` takes no notice of it. `allItems<ItemType::Text>()` leaves
out footprints' texts and properties, which are types of their own (`FootprintText`,
`FootprintProperty`); pads are found with `pads()`, and table cells through their table.
`drilledHoles()` leaves out backdrills. A shape that can't stay its own kind where a footprint is
scaled unevenly becomes one that can: a circle an ellipse, a turned rectangle a polygon.

### Layers

Pads, zones and vias name layers by canonical name or wildcard. `Board` finds the layers meant:

```cpp
board->layers(pad.layers);                          // `*.Cu`, `F&B.Cu`, `*.Mask` expanded, none twice
board->copperLayers();                              // front to back
board->findLayer("Ground");                         // std::optional, by canonical or else display name
for (const board::LayerDefinition& layer : board->layersInDisplayOrder()) {
    std::println("{}", layer.shownName());          // the display name, or else the canonical one
    if (layer.content() == board::KnownLayerContent::SolderMask) {}  // either side's
}
```

`layers(names)` skips names the board does not define, and takes no display names, since items
never use them. `content()` goes by the canonical name; a layer libqicad does not know is `Other`,
with its name in `otherLayerName`. `Eco1.User`, `Eco2.User` and `User.1` on are `UserCustom`.

### Reading components' properties

A placed symbol or footprint gives its component's electrical properties, whichever way its
fields hold them:

```cpp
const ComponentProperties c = footprint.componentProperties(environment.forBoard(*board, "board.kicad_pcb"));
c.capacitance();             // Result<std::optional<double>>, in farads
c.ratedVoltage();            // volts
c.tolerance();               // a fraction: 5% is 0.05
c.temperatureCoefficient();  // "X7R"
c.mpn();
bool inferred = false;
c.componentType(inferred);   // std::optional<ComponentType>: Capacitor

for (const auto& [symbol, sheet] : schematic->allItems<schematic::ItemType::SymbolInstance>(environment)) {
    symbol.componentProperties(sheet.path, environment).resistance();  // set environment.schematic, and variant
}
```

It is best to give each property a field of its own; `fieldName(property)` is the name to use:

| Component | Fields |
|---|---|
| Capacitor | `Capacitance`, `Rated Voltage`, `Tolerance`, `Type`, `Temperature Coefficient` |
| Resistor | `Resistance`, `Power Dissipation`, `Tolerance`, `Composition` |
| Inductor | `Inductance`, `Rated Current`, `Saturation Current`, `DC Resistance`, `Tolerance` |
| Any | `ComponentType`, `MPN` |

Other common spellings are read too (`Manufacturer_Part_Number`, `ESR`, a capacitor's `Voltage`;
see `QiCad/ComponentProperties.hpp`). What has no field is looked for in Value, which may be a
number alone (`100µ`), one with its unit (`2R2`, `220µF`), or a description of several
(`1mF, 50V`, `10k 1% 1/4W`).

- `componentType()` is the type the `ComponentType` field names (`Capacitor`,
  `Resistor Network`), else one inferred from `Sim.Device` or the reference's letters;
  `inferred` says which. A field naming no type is passed over.
- A number alone is read only for a resistor, capacitor, inductor, fuse or crystal, or for a
  relative (a resistor network, an oscillator) whose type is stored.
- A unit is believed over the type, so any part can have any of these properties: `R1` with a
  Value of `100nF` has a capacitance. Its `resistance()` is an error, as the Value gives none,
  until its `ComponentType` says `Capacitor`; then it is empty.
- A property nothing gives is empty. One that is there but cannot be read is an error naming
  the field and its text: a `Capacitance` of `lots`, a Value with two voltages, or, for the
  capacitance of `C1`, a Value of `DNP`.
- A decimal comma (`4,7k`) is an error, as it can't be told from a thousands separator or a list.

### Exporting the BoM and placement file for assembly

The bill of materials and placement (pick-and-place) file an assembler wants with the
Gerbers are laid out by a vendor's assembly profile, a small JSON file
(`docs/Assembly Profile Format.md`). Profiles for JLCPCB, PCBWay, Eurocircuits, Seeed
Fusion, NextPCB, Elecrow and Bittele are installed to `share/qicad/AssemblyProfiles`
(`qicad_ASSEMBLY_PROFILES_DIR` in the CMake package). Corrections for individual parts,
such as rotation offsets, belong in footprint fields, which a profile names.

```cpp
auto jlc = board::AssemblyProfile::named("jlcpcb");     // or ::read("my-vendor.json")
auto bom = board->exportBom("fab", environment, *jlc, "keyboard");             // keyboard-bom.csv
auto placement = board->exportPlacement("fab", environment, *jlc, "keyboard"); // keyboard-cpl.csv
```

From the command line: `qicad exportBom --profile jlcpcb keyboard.kicad_pcb fab` and
`qicad exportPlacement --profile jlcpcb keyboard.kicad_pcb fab`.

### Finding and installing libraries

`LibraryManager` finds the symbol libraries (`.kicad_sym`, `.kicad_symdir`) and
footprint libraries (`.pretty`) in a list of directories, without a library table,
naming each by its file name as KiCad's stock tables do. Make one and keep it: it reads
each library the first time its contents are wanted.

```cpp
qicad::LibraryManager libraries;  // LibraryManager::defaultSearchPaths()
for (const auto& symbol : libraries.findSymbols("Device:R")) {  // or "R", in any library
    std::println("{} in {}", symbol.libraryId(), symbol.libraryPath().string());
}
std::span<const qicad::InstalledFootprint> all = libraries.footprints();
```

`kicadDirectories()` names where KiCad keeps libraries (its installations' `symbols`
and `footprints`, each version's `3rdparty`, and what its configuration says), and
`storageDirectory()` where libqicad and the running application keep their own:
`~/Library/Application Support/libqicad` or `…/<bundle identifier>` (and
`/Library/Application Support/…`) on macOS, `$XDG_DATA_HOME/…` (and
`/usr/local/share/…`) on Linux, and `%LOCALAPPDATA%\…` (and `%ProgramData%\…`) on
Windows. `LibraryManager::install()` downloads an archive (`http`, `https` or `ftp`:
zip, 7z, tar, gz, bz2, xz, lz, zst) or clones a `.git` repository (`http`, `https` or
`ssh`), checks that it holds a library that can be read, puts it in place, and adds it
to the manager, which finds it at once (spans it gave before are no longer valid):

```cpp
const std::string url = "https://example.com/MyLibraries.zip";
auto installed = libraries.install(
    url, *qicad::LibraryManager::storageDirectory(qicad::libraryManager::Owner::LibQiCad,
                                                   qicad::libraryManager::Scope::User) /
             qicad::LibraryManager::installationName(url));
```

A clone that must authenticate tries the SSH agent's keys, then asks
`InstallOptions::credentials` for a user name and password (HTTP) or an SSH key file and
passphrase; `InstallOptions::unverifiedHost` decides whether to go on with an SSH host not
in `~/.ssh/known_hosts` (else it is refused). `InstallOptions::progress`,
`cloneProgress` and `remoteText` report how far a download or clone has got.

### Command-line tools

Two small utility tools are provided, mostly for the purposes of testing the
library.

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

`qicad` validates, round-trips or upgrades any of the ten file types (footprints
keep their pads' net assignments and their children's UUIDs), library tables, footprint library directories (whose items
are written in library context into the output directory) and symbol library
directories (any directory named `*.kicad_symdir`; written member by member
into the output directory, leaving its other files alone), design blocks
(`*.kicad_block`) and design-block libraries (`*.kicad_blocks`; blocks that
could only be read in part are reported and not written):

```bash
./build/release/qicad validate path/to/project.kicad_pro path/to/project.kicad_prl
```

```bash
./build/release/qicad roundtrip --lenient in.kicad_pro out.kicad_pro
```

Most of `qicad`'s options have a one-letter form. These are the same in every command that
has the option:

| Short | Long |
| --- | --- |
| `-l` | `--lenient` |
| `-n` | `--dry-run` |
| `-p FILE` | `--project FILE` |
| `-s FILE` | `--stylesheet FILE` |
| `-v` | `--verbose` |
| `-z` | `--refill-zones` |
| `-u UNITS` | `--units UNITS` |
| `-DNAME=VALUE` | `--var NAME=VALUE` |
| `-F FILE` | `--fp-lib-table FILE` |
| `-S FILE` | `--sym-lib-table FILE` |
| `-V NAME` | `--variant NAME` |
| `-T` (before the command) | `--timing` |

The other letters are for options particular to a command, such as `check -j` for `--json`;
a command given no arguments lists its own. Several can be given together (`-nv`), the last
of them taking a value if it needs one, as the next argument (`-zp FILE`, not `-pFILE`). Only
`-D` has its value straight after it (`-DNAME=VALUE`, not `-D NAME=VALUE`):

```bash
./build/release/qicad exportPdf -zp path/to/project.kicad_pro -s style.json path/to/board.kicad_pcb board.pdf
```

`qicad upgrade` writes each file that is in an older format in the newest one libqicad
writes (the table at the top lists them), in place, keeping its layout where it can. It
takes files, libraries (`.pretty`, `.kicad_symdir`, `.kicad_blocks`) and design blocks, and
converts all of a directory's files before it writes any. It leaves alone files that are
up to date, and, with a warning, those in a newer format than it writes. `--dry-run` only
says what would change. A root schematic from before November 2022 is given its project's name
for the references it records: the project's beside it, or the one `--project` names.
Projects and local state in an older schema have their settings converted by the migrations
`docs/` documents, each versioned group from its own version; those without a version, or
older than the first migration, are refused, as are projects whose mask and paste settings
have since moved to the board. It exits with 0, or 1 if any file could not be upgraded:

```bash
./build/release/qicad upgrade --dry-run path/to/root.kicad_sch path/to/library.pretty
```

`qicad downgrade --to VERSION` writes each file that is in a newer format than KiCad VERSION
reads, in the newest one it does, in place, as `upgrade` does, and leaves the others alone.
10 is the only major version this library writes for; the revisions it targets are in
`docs/KiCad File-Format Conventions.md` ("KiCad 10 compatibility target"). It takes the same
files and directories as `upgrade`. What that version has no place for, such as net chains,
ellipses, graphic line endings and custom properties, is refused with the reason, and
nothing of that file or directory is written. Whether it understands some things is not
documented, such as item properties its design rules read beyond the documented baseline:
those are refused too, unless `--lenient`, which keeps them as they are with a warning.
KiCad 10 reads no editing-lock member on schematic items, fields or groups, so removing an
effective lock is a known loss of editing behavior: refused, or kept with a warning under
`--lenient`. Projects and local state are checked member by member even when their schemas
already match the target, as a file at them can still carry settings KiCad 10 ignores or
interprets differently, and one whose root schema version is missing or 0 has no usable
schema at all; those fail an exact run, and `--lenient` passes them through unchanged with
a warning. Jobsets are checked the same way: a saved job option, such as an IPC-2581
export's data set or variant selection, can be later than the baseline whatever the
jobset's schema, and a job whose type has no documented 10.0.0 execution schema is
unverified even when KiCad registers it. Members this library does not interpret are
kept as opaque data, and their effect in either release is not established; those fail
an exact run too, and `--lenient` passes them through unchanged with a warning. What
is left out without changing the design, such as later visibility categories in local
state, is said in a warning. Design rules are checked whatever their version, as the
version does not say what they need, and are written with the version KiCad 10 uses;
their area tests are judged against its dedicated DRC checks, and other callers of a
rule, such as rule inspection, previews, router queries and zone refill, are outside
that claim. A standalone rule file cannot settle what an area selector matches, so
those calls are reported with the receiver verified and the rest conditional on the
board. `--project FILE.kicad_pro` names the project whose board, the one of the same
name beside it, the selectors are matched against: one that matches none of its zones
and rule areas is false in both releases, and one that matches only rule areas, the
board's own or those of footprints turned by a whole number of right angles, keeps its
result; a copper zone, or a footprint's rule area whose outline the frame conversion
rounds, is reported. The run fails without the project or its board. `--force` writes
each file whatever the checks find, each finding said in a warning: what KiCad 10
cannot read, such as net chains, ellipses, rules it cannot compile and forms unknown
here from a newer file, is left out so that it can open the file, and the rest is
written as it is. The exit status then follows the files it could not read or write,
not the findings. Its output and exit status are as `upgrade`'s:

```bash
./build/release/qicad downgrade --to 10 path/to/board.kicad_pcb path/to/root.kicad_sch
```

`qicad check` checks any of these, and changes nothing:

| Given | It checks |
|---|---|
| `SCHEMATIC.kicad_sch` | The electrical rules |
| `BOARD.kicad_pcb` | The design rules |
| `LIBRARY.kicad_sym`, `LIBRARY.kicad_symdir` | Each symbol, as KiCad's Symbol Checker does, or only those `--symbol NAME` names |
| `FOOTPRINT.kicad_mod`, `LIBRARY.pretty` | Each footprint, as KiCad's Footprint Checker does |
| `PROJECT.kicad_pro` | All four: its schematics, its board, the symbols its sheets use, and the footprints on its board or named by its symbols |

```bash
./build/release/qicad check path/to/project.kicad_pro
./build/release/qicad check path/to/board.kicad_pcb path/to/library.pretty
```

It exits with 0 if there are no errors, 1 if there are any, and 2 if any file could not be
read or checked; the others still are. `--json` writes whole reports for programs: one
file's own, or several as `{"files": [...]}`. An option that none of the files use is
refused.

Of a schematic, it checks the project's top-level sheets and those below them. The project
is the one beside it (or the one `--project` names); `qicad exportPdf` finds a schematic's
project in the same way. It lists errors and then warnings by sheet; `--rpt` or
`--rpt-json` writes a report file in KiCad's text or JSON form (positions in
`--units mm|in|mils`). It compares placed symbols with
their libraries through KiCad's global symbol library table (in its settings directory,
`KICAD_CONFIG_HOME/10.0` when that is set; or the table `--sym-lib-table` names) and the
project's, with KiCad's path variables, the project's text variables and any
`--var NAME=VALUE`; `--no-libraries` leaves them out.

Symbols and footprints are checked as KiCad 10 does unless `--kicad 11`. The symbol editor's
grid, which no file holds, is 1.27 mm unless `--grid` says otherwise, and the board setting
KiCad 11 grows mask openings by is the project's board's, or 0 for a library, unless
`--mask-expansion` is given. Nothing the Symbol Checker finds is an error.

A project gets one report of every issue: all the errors, wherever they are, then all the
warnings, then one summary. The placed footprints in which the same is found share a line:

```
project.kicad_pro: error: (22.86, 25.40) on /: Pin not connected: pin 1 of R1
board.kicad_pcb: error: Lib:R_0603 (R1, R2, R3 and 5 more): (0.00, -0.50) pad 1 and pad 2 touch on F.Cu
```

With `--json` its `issues` are one list too, in the same order, each with the `file` and the
kind of thing it was `found_in`: `schematic`, `board`, `symbol` or `footprint`.

`qicad annotate` gives a project's symbols their references, in all its top-level sheets
and those below them, and writes the files that change in place: the schematics and the
project's history of references. It takes the project, or a top-level sheet, whose project
is then the one beside it (or the one `--project` names). `--dry-run` only says what would
change. It keeps the references there are unless `--reset` is given (`--regroup` then also
chooses afresh which units share a package), and `--clear` takes their numbers away
instead. `--sheet /PATH/` keeps to one sheet and those below it, or with `--no-recurse` to
that one alone. The project's numbering can be overridden with `--sort x|y`, `--numbering
first-free|sheet-x100|sheet-x1000`, `--after N` and `--reuse` or `--no-reuse`. Each
schematic it writes keeps the KiCad major version of its format: one in KiCad 10's is
written in KiCad 10's, with a warning that it is out of date and `upgrade` is
recommended, and one in an older format than KiCad 10's is not written at all, so the
run fails until it is upgraded. The project file keeps its own versions. It exits
with 0 if the annotation is then sound, 1 if it has errors left, such as two symbols with
one reference, and 2 if it could not be done:

```bash
./build/release/qicad annotate --dry-run path/to/root.kicad_sch
```

`qicad renumberPages` saves the page numbers that plots, ERC and netlists give to sheets
with none, or with one another sheet has, which KiCad can only do from its Schematic
Editor. It finds the project as `annotate` does, changes no other number, writes each
schematic in its own KiCad major version's format as `annotate` does, and takes
`--dry-run` too. It exits with 0, or 2 if it could not be done:

```bash
./build/release/qicad renumberPages --dry-run path/to/root.kicad_sch
```

`qicad updateBoard` updates a board from its schematic, as KiCad's Update PCB from
Schematic does: footprints are added from the footprint libraries (grouped round the
ICs and connectors they are nearest in the schematic, each next to the pin it joins and
turned to point away from the IC, a part joined at both ends placed by its end that is
not ground, or near both, a part in the way stepping aside, the groups arranged as their
ICs are on the schematic), replaced when their assignment changed, given their symbols' references,
values, fields and flags, and their pads the schematic's nets, and tracks, vias and zones
follow the pads to their new nets. The options are those of KiCad's dialog, starting as it
does (`--relink`, `--keep-footprints`, `--delete-unused`, `--override-locks`, `--group`,
`--keep-fields`, `--remove-extra-fields`). `qicad updateSchematic` goes the other way, as
Update Schematic from PCB does: references, values, footprint assignments, attributes,
other fields and net names come from the board (each but `--no-...`), net changes being
explained by swapping units and, with `--allow-pin-swaps`, pins where they can. Each takes
a project (every sheet of it), a schematic or a board, or a board and its project, and
finds the other by the project's name. Both write the files that change in place, as
`modifyItems` does, list warnings as `check` does, at the footprint each is about
(`board.kicad_pcb: warning: (148.50, 105.00) R1: ...`), print a count of the changes (and
list each with `--verbose`), take `--dry-run`, and exit with 0, or 2 if it could
not be done:

```bash
./build/release/qicad updateBoard --dry-run path/to/project.kicad_pro
./build/release/qicad updateBoard --fp-lib-table path/to/fp-lib-table --delete-unused path/to/board.kicad_pcb
./build/release/qicad updateSchematic --no-net-names path/to/project.kicad_pro
```

`qicad boardSetting` and `qicad schematicSetting` list, read and change the settings of a
board or schematic, its own and its project's, by the names above. `ls` lists those at one
level, the top or the group it is given, each group below as one line (`--recursive`
for all of them, `--set` for those stored, `--long` for what each is),
`get` writes one's value, `set` gives it one and `unset` removes it, writing the file that
holds it in place (`--dry-run` writes nothing). Only the forms holding settings are read
from a board or schematic, and only the one changed is written back into it, so even a large
board takes a moment and the rest of its file is left as it was. A board's project is the one beside it
(or `--project`); a schematic's is found as `modifyItems` finds it, so a sheet below the
top-level ones has its project's settings:

```bash
./build/release/qicad boardSetting ls path/to/board.kicad_pcb board.design_settings.rules
./build/release/qicad boardSetting set path/to/board.kicad_pcb board.design_settings.rules.min_clearance 0.15
./build/release/qicad schematicSetting get path/to/sheet.kicad_sch schematic.connection_grid_size
```

`interact` opens a full-screen menu of the settings on the terminal instead. It shows a
level at a time, with the unit, default and meaning of the one selected below. Each row
gives a setting's friendly name, its type and its value, in columns that stay in the same
place at every level. Every other row is shaded slightly.
- Return opens a group or changes a setting in its place: it turns a yes/no over, offers a
  list of the few values allowed, opens a colour picker (sliders by RGB or HSL and for opacity, with the new
  and old colours side by side), or edits the value where it is shown.
- Esc goes back up, and Right and Left unfold and fold a group in place.
- A list or map (via sizes, net class patterns, net colours, text variables) has `+ Add` at
  its top. Each entry has `− Delete`, on red, at the bottom of its own menu, or `d`
  deletes it.
- `true` is shown on green and `false` on red. A severity is shown on its own colour: red
  for error, yellow for warning, black for ignore.
- `/` finds settings by name, `u` unsets, `z`/`y` undo and redo, and `s` saves only what
  changed.
- `q` quits, asking whether to save.

```bash
./build/release/qicad boardSetting interact path/to/board.kicad_pcb
```

`qicad assignFootprints` opens a full-screen list of the components of a project that go on
the board, in rows of those alike: of one symbol and footprint, with the same fields. Each
row says what tells it from the others of its symbol, leaving out a value most of them share
(a `Value` of `C` on most capacitors). A row's footprint is shown at the right of its
references, and the row is drawn on green; rows with footprints come after those without
(a row grouped from several footprints says so, and is not green). Only the line describing
the row chosen is highlighted. Its fields come in the order rows are sorted by: the symbol,
then the quantity its kind of component is chosen by (Capacitance for a `C`, Resistance
for an `R`), then Value, then the others. Numbers sort by size, SI prefixes and RKM
notation (`4k7`) read, before text, and a missing value last. For sorting only, a Value
of quantities separated by commas is read as the fields their units give: `100nF, 100V`
sorts as Capacitance 100nF and Voltage 100V, and `4k7` on a resistor as its Resistance.
The row still shows the Value as written:

```
  symbol = Device:C_Small  |  Capacitance = 100nF  |  Voltage = 100V
  C1, C9, C10, C11, C18

  symbol = Device:C_Small  |  Value = 100nF
  C2, C3
```

- The rows are in sections by the letters of their references (IEEE 315-1975's class
  designation letters and others in common use: Capacitors for `C`, Capacitor networks
  for `CN`, Resistors for `R`, and so on), in order of those names, each header saying how many components
  it has and how many have footprints, on green when all do. Every section starts folded:
  Right unfolds one (and again goes into it), Left goes up to its header (and again folds
  it), and Return on a header shows that section alone, until Esc. Every other section's
  header, and every other row of a section, is shaded a little off the background (or off
  the green), to tell them apart.
- Return on a row opens the footprint picker: the footprint libraries (as `check` finds them, with
  `--fp-lib-table` and `--var` as for it) in a column on the left, `All` first and the
  rest by name, beside the footprints of the one chosen. Up, Down, PageUp, PageDown, Home
  and End choose in the column in use; Right (or Tab, or Return) goes to the footprints
  and Left back. Typing finds a name in the column in use, ignoring case, or the nearest
  to it when none starts with what was typed: of those agreeing with it longest, the one
  whose next character is nearest the one typed there (`C_122` finds `C_1210` after
  `C_1206`). In `All` a footprint is found by its name with or without its library
  (`R_0603` finds `Resistor_SMD:R_0603`), and what is found is shown in the middle of its
  column, as near as there are names before and after it; so is the footprint chosen on
  opening the picker or choosing another library. After a second without typing, what is typed
  starts afresh. Backspace takes a character back, and Esc stops finding. It opens in the libraries' column. Return on a footprint gives it to the
  row's components, and Esc leaves without. A row with a footprint opens at it. A
  capacitor, resistor or inductor without one opens at the footprint it is likely to
  have: the smallest chip size in which parts of its value and rating are plentiful, by
  our own estimates (a 1µF 100V capacitor can be had in 0603, but few; in 0805,
  hundreds), from its fields or its Value read as quantities:

  | Components | Value | Rating (the least if none is given) | Surface mounted | Through hole |
  | --- | --- | --- | --- | --- |
  | `C`, ceramic | Capacitance | Voltage, Rated Voltage | chips, 0201 to 2220 | discs, 3 to 10mm |
  | `C`, electrolytic | Capacitance | Voltage, Rated Voltage | cans, 4×5.4 to 16×17.5 | radial cans, 5 to 18mm |
  | `C`, tantalum | Capacitance | Voltage, Rated Voltage | chips, EIA 2012 (R) to 7343-43 (X) | dipped beads, 4.5 to 10.5mm |
  | `R` | Resistance | Power, Rated Power | thick-film chips, 0201 to 2512 | axial film, DIN 0207 to 0516, flat |
  | `L` | Inductance | Current, Rated Current, Saturation Current | chips, 0201 to 1210 | none |
  | `FB`, ferrite beads | Impedance, else Value before any `@` (`600R@100MHz`) | Current, Rated Current, else a Value part in A | chips, 0201 to 1206 | none |

  A capacitor is tantalum when its symbol's name or any of its fields says `tantal`
  (`Dielectric = Tantalum`), else electrolytic when its symbol's name starts `CP` or says
  it is polarised (`Device:C_Polarized`), else ceramic. The board is taken as through hole when more of the footprints
  given so far are in libraries named `THT` than `SMD`, and then the likely libraries
  below are tried through hole first.

  So `100nF, 3.3V` opens at `Capacitor_SMD:C_0201_0603Metric`, `1µF, 3.3V` at
  `C_0402_1005Metric` and `1µF, 100V` at `C_0805_2012Metric`. Choosing another library
  looks again, in it: from `Capacitor_THT` to `Capacitor_SMD` a capacitor goes from its
  disc to its chip size, and in a library its own dielectric has none in (a ceramic in
  `Capacitor_Tantalum_SMD`), to another's. A row's own footprint is chosen in its library. Others open on the first
  library there is (whatever its case) of those its references' letters are likely in, by our own
  table of KiCad's standard library names (`C`: `Capacitor_SMD`, `Capacitor_THT`,
  `Capacitor_Tantalum_SMD`; `R`: `Resistor_SMD`, `Resistor_THT`; `U`: `Package_SO`,
  `Package_QFP`, …), else on `All`. KiCad's library format says nothing of what a
  library's footprints are for, so the table stands in until libraries can say.
- Space on a row starts marking rows: the row is marked `*`, Space marks and unmarks
  others (in any section), and Return opens the footprint picker for all of them at once,
  as for one row: at the footprint they all have or are all likely to have, else on a
  library. Picking gives it to every component of every row marked; Esc in the picker goes
  back to the marks, and Esc while marking leaves them all unmarked.
- While marking, `g` joins the rows marked into one row, where the first of them was.
  To take a row apart again, split it with `s`.
- `s` splits a row: Left and Right choose a reference, Space marks some, `c` makes a new row
  of them, and `m` moves them to another row, chosen with Up, Down and Return.
- `w` saves the footprints given since last saved: each component's Footprint field is
  set on every unit, as `modifyItems` sets fields, and the files that changes are
  written as it writes them. A row given a footprint not yet saved has `*` after it. A
  sheet used more than once has one Footprint per symbol, so its uses cannot be given
  different ones, and unannotated components (`R?`) cannot be saved until annotated.
- `:` writes a command in a bar at the bottom, as in vi: Return runs it, and Esc (or
  Backspace with nothing written) leaves it unrun. The commands:
  - `:w` saves, as `w` does.
  - `:q` quits, unless footprints given are not saved: then it says so and stays.
  - `:q!` quits without saving.
  - `:wq` saves and quits; if the save fails it says why and stays.
  - `:set smallestPackage 0402` (or `=0402`, or a metric size, `1005Metric`) gives no
    default footprint smaller than an 0402: a 100nF capacitor that would open at an 0201
    opens at an 0402, and those already larger stay as they are. It holds for chip sizes
    named so in their footprints (`_1005Metric`, the tantalum cases' `EIA-3216`), not
    cans, discs or leaded parts. `none` takes it away; without a size it says what it is.
    It lasts until the assigner is left.
- `q` quits, asking first whether to save any footprints not saved. What is logged while
  the list is on the terminal is printed when it is left.

```bash
./build/release/qicad assignFootprints path/to/project.kicad_pro
./build/release/qicad assignFootprints --fp-lib-table path/to/fp-lib-table path/to/project.kicad_pro
```

`qicad installLibrary` installs a library, or collection of them, from a URL as
`LibraryManager::install()` does, in libqicad's directory for the user (or the one
`--to` names), asking on the terminal for any credentials a clone needs, and whether to
trust an SSH host it does not know. On a terminal it shows a clone's progress as git does,
and a download's as a progress bar:

```bash
./build/release/qicad installLibrary https://github.com/example/kicad-libraries.git
```

`qicad check` checks a board's design rules under the project and custom rules
beside it (or those named by `--project` and `--rules`):

```bash
./build/release/qicad check path/to/board.kicad_pcb
```

It lists errors, then warnings, and ends with a summary saying how many of the checks
ran. Violations of one check between the same nets are grouped, as two tracks run too
close report a violation for each pair of their segments, and sorted by layer, in the
board's order, then by x and y. Positions are to 0.01 mm, padded so that any on the
board lines up, and items go by the last component of their nets, in the order of the
nets above them. Clearances say what they measured
and what they needed, to two places or as many more as tell them apart, and what
required it:

```
board.kicad_pcb: error: Clearance violations in /USB/Port 1/{D+, D-}:
    (  0.00, 100.10) D+ track and D- track on F.Cu
                     (clearance: 0.145mm, required: 0.15mm)
                     Required by net class Default
    (  0.00, 120.10) D+ track and D- track on F.Cu
                     (clearance: 0.1mm, required: 0.15mm)
                     Required by net class Default

board.kicad_pcb: warning: Tracks crossing in GND and VCC:
    ( 60.00,   0.00) GND track and VCC track on F.Cu

board.kicad_pcb: 2 error(s), 1 warning(s), 0 ignored, 0 excluded; 24 of 80 checks run; measured the zone fills stored in the board
```

Layers go by the names the board's layer table gives them to show, `F.Silkscreen` for
`F.SilkS`, say, and by their canonical names where it gives none. Text is quoted as it is
drawn, its variables expanded, up to the end of its first line and twenty characters, with
`...` if that leaves some out: `text "I^{2}C SDA" on F.Silkscreen`.

On a terminal, errors are labelled in red and warnings in yellow. Net names are bold,
on their colour from the project if they have one, and layer names bold, on the colour
the default stylesheet draws them in, each as near as the terminal can show it.
`--colour auto|always|never` says when; `auto` follows the terminal and `NO_COLOR`.

`--all` also lists ignored and excluded violations and the checks that did not run,
and `--json` writes the whole report for programs, each violation with the marker to
add to `drc_exclusions` to exclude it. `--rpt` writes it as a report file in the form
KiCad writes one (`drc::reportFile()`), for what reads those; `--all` adds the ignored
and excluded violations there too:

```bash
./build/release/qicad check --rpt path/to/board.kicad_pcb > board.rpt
```

```
** Drc report for board.kicad_pcb **
** Created on 2026-11-04T02:58:57 **
** Report includes: Errors, Warnings **

** Found 2 DRC violations **
[clearance]: Clearance violation (netclass 'Default' clearance 0.2000 mm; actual 0.1000 mm)
    Rule: netclass 'Default'; error
    @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm
    @(10.0000 mm, 20.3000 mm): Pad 1 [VCC] of R1 on F.Cu
[track_dangling]: Track has unconnected end
    Local override; warning
    @(40.0000 mm, 10.0000 mm): Track [GND] on F.Cu, length 5.0000 mm

** Found 0 Footprint errors **

** Ignored checks **
    - Footprint has no courtyard defined

** End of Report **
```

`--refill-zones` fills every zone first, and
says so: its results are not comparable with KiCad's own check, which measures the
stored fills.

## Design

* **Errors.** Every fallible call returns `std::expected<T, qicad::Error>`.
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
* No raw pointers or manual memory management.

## Clean-room approach

The library was written in three steps, keeping KiCad's source code out of it:

1. ChatGPT generated the file-format documentation in [`docs/`](docs/) by
   looking at KiCad.
2. Claude then implemented the library from that documentation alone,
   completely independently of KiCad's original source.
3. A lot of cleanup was then done to make the library into something
   consistent, C++ish and usable.

## License

qicad is released under the MIT License; see [LICENSE](LICENSE).
[ACKNOWLEDGEMENTS](ACKNOWLEDGEMENTS) holds the notices of the work it is
generated from or built with: ngspice's device tables, Unicode's data,
nlohmann/json and the libraries it links.
