# The public API

This is the reference for programs that use the `qicad` library: everything its
headers declare for them. The [README](https://github.com/beelsebob/libqicad/blob/main/README.md)
says how to build the library, and
[Using the Library](https://github.com/beelsebob/libqicad/blob/main/docs/Using%20the%20Library.md)
shows the API in use.

`#include <QiCad/KiCad.hpp>` includes every header; a program that wants less can
include the headers named below. Everything is in the namespace `qicad`.

## Documents

Each kind of KiCad file is a class, with functions to read, check, change and
write it:

| Files | Class | Header |
| --- | --- | --- |
| Projects, `*.kicad_pro` | qicad::Project | `QiCad/Project.hpp` |
| A user's local state, `*.kicad_prl` | qicad::LocalState | `QiCad/LocalState.hpp` |
| Boards, `*.kicad_pcb` | qicad::Board | `QiCad/Board.hpp` |
| Schematics, `*.kicad_sch` | qicad::Schematic | `QiCad/Schematic.hpp` |
| Footprints, `*.kicad_mod` | qicad::Footprint | `QiCad/Footprint.hpp` |
| Footprint libraries, `*.pretty` | qicad::FootprintLibrary | `QiCad/FootprintLibrary.hpp` |
| Symbol libraries, `*.kicad_sym` | qicad::SymbolLibrary | `QiCad/SymbolLibrary.hpp` |
| Symbol libraries, `*.kicad_symdir` | qicad::SymbolLibraryDirectory | `QiCad/SymbolLibraryDirectory.hpp` |
| Library tables | qicad::LibraryTable | `QiCad/LibraryTable.hpp` |
| Database libraries, `*.kicad_dbl` | qicad::DatabaseLibrary | `QiCad/DatabaseLibrary.hpp` |
| Design blocks, `*.kicad_block` | qicad::DesignBlock | `QiCad/DesignBlock.hpp` |
| Design block libraries, `*.kicad_blocks` | qicad::DesignBlockLibrary | `QiCad/DesignBlockLibrary.hpp` |
| Custom design rules, `*.kicad_dru` | qicad::CustomRules | `QiCad/CustomRules.hpp` |
| Worksheets, `*.kicad_wks` | qicad::Worksheet | `QiCad/Worksheet.hpp` |
| Jobsets, `*.kicad_jobset` | qicad::Jobset | `QiCad/Jobset.hpp` |

What they share is in qicad::Document: the content, the identifiers of its
elements, and the transactions that change it, which can be undone.
qicad::ProjectContext opens a project with all of its documents.

## A first program

This program turns one footprint on a board. It reads `board.kicad_pcb`, finds
the footprint whose reference is `U12`, turns it by 90°, refills the zones around
it, and saves the board. The steps below explain it a piece at a time, and the
whole program follows them.

### Read the board

\snippet{trimleft} TurnFootprint.cpp read

What can fail returns a qicad::Result, which holds either the value or a
qicad::Error. Test it before using it: here `board` is a qicad::Board when
reading worked, and `board.error().message` says what went wrong when it did not.

### Find the footprint

\snippet{trimleft} TurnFootprint.cpp find

qicad::Board::footprints() gives every footprint with that reference, as nothing
in a board file stops two from sharing one. The program stops unless there is exactly
one.

The qicad::Environment holds what a board file does not, such as the project, its
text variables and the variant to show. References seldom depend on any of it, so
an empty one is enough here.

### Turn it

A document is read-only, so first turn a copy of the footprint:

\snippet{trimleft} TurnFootprint.cpp turn

Angles always name their unit, and a positive one turns a footprint anticlockwise
as seen on screen. The footprint turns about its own origin, and its pads, text
and graphics turn with it, because their places are relative to the footprint.
Tracks do not follow it.

Then put the copy in the place of the original:

\snippet{trimleft} TurnFootprint.cpp replace

Every change is made in a transaction, through the qicad::Mutable it is given. If
any part of a transaction fails, the board is left as it was. If it succeeds, it is
one step that `board->undo()` can take back, and its name, "Turn U12", is there for
an undo menu to show. The copy has kept the `id` of the original, which is how
`replaceItem()` knows what to replace.

The pointers in `found` are good only until the board changes, so do not use them
after this.

### Refill the zones

A zone's fill leaves room for the pads near it, so it is out of date once the
footprint has turned. The board keeps the old fills until it is asked for new ones:

\snippet{trimleft} TurnFootprint.cpp refill

A zone has a clearance of its own, but the board file does not say everything about
how much room to leave: the project's clearances and net classes are in
`board.kicad_pro`, and custom rules are in `board.kicad_dru`. qicad::ProjectContext
finds both beside the board. Here it is told not to read the board, as the program
already has it. Without those files the zones are still filled, by what the board
file says and the default settings.

Filling is a job: it works on a copy of the board, on another thread.
`runJob()` starts it, waits for it, and puts the new fills in the board.

Fills are worked out from the rest of the board, so refilling is not a change to
undo. If the program undid the turn, it would have to refill the zones again.

### Save the board

\snippet{trimleft} TurnFootprint.cpp save

This writes over the file that was read. To keep the original, give another name
ending in `.kicad_pcb`. The file is written in the newest format the library knows,
whatever it was read in; qicad::WriteOptions::release keeps it to what
KiCad 10 reads.

### The whole program

\include TurnFootprint.cpp

To build it with CMake, once the library is installed:

```cmake
cmake_minimum_required(VERSION 3.25)
project(TurnFootprint LANGUAGES CXX)

find_package(qicad REQUIRED)
add_executable(turnFootprint TurnFootprint.cpp)
target_link_libraries(turnFootprint PRIVATE qicad::qicad)
```

Run it in the directory that holds `board.kicad_pcb`.

## What Documents Contain

**Most documents are made up of a list of `Item`s, and what you are looking for is
usually one of them.** A board's items are its footprints, tracks, vias, zones, text and
graphics; a schematic's are its symbols, wires, labels and sheets. `items()` gives
them all, in the order the file has them, so when you want to find something, start
there:

```cpp
// Every item, whatever it is.
for (const board::Item& item : board->items()) {
    if (const auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
        std::println("zone with priority {}", zone->priority.value_or(0));
    }
}

// Only the vias.
for (const board::ViaItem& via : board->items<board::ItemType::Via>()) {
    std::println("via at {}, {}", via.position().position.x(), via.position().position.y());
}
```

- Items can hold items of their own. A footprint on a board has its pads, text and
  graphics in `footprint.items`, and `board->items()` does not look inside it.
  qicad::Board::pads() gives the pads of every footprint, and
  qicad::Board::allItems() gives items of a type wherever they are, such as zones
  and graphics.
- What is drawn on a board or a schematic, from a via to a symbol, is a qicad::Item.
  Each one can say how much space it takes up, and whether a point is on it.
- Common searches have functions of their own, such as qicad::Board::footprints(),
  which finds footprints by reference, and `items()` with a net's name, which finds
  what is on that net.

What is not an item is mostly settings, such as a board's layers, page and title
block, which have functions of their own. A few documents have no items, but a list
by another name or none: a project is all settings, a symbol library has `symbols()`,
a library table has `rows()`, and a jobset has `jobs()` and `outputs()`.

The types of all these are in a namespace for each kind of file, such as
qicad::board, qicad::schematic and qicad::project. What several kinds of file share
is in two places: `QiCad/Drawing.hpp` has text, strokes, title blocks and tables,
and qicad::geo has vectors, matrices, angles, curves and shapes.

## Built-in Operations

Much of what a program wants to do with a document is a function of that document.
This opens a project, fills its board's zones, checks its design rules, and writes
the files to have it made:

```cpp
Result<ProjectContext> context = ProjectContext::open("amplifier.kicad_pcb");
if (!context || !context->board) {
    return EXIT_FAILURE;
}
Board& board = *context->board;

// Checking the design rules fills the zones first.
board.setStandardInputs(*context);
const auto report = board.runJob<board::JobKind::DesignRules>();
if (!report) {
    std::println(stderr, "Cannot check the board: {}", report.error().message);
    return EXIT_FAILURE;
}
for (const drc::Violation& violation : (*report)->violations) {
    std::println("{}: {}", to_string(violation.severity), drc::describe(violation, board));
}

if (drc::totals(**report).errors == 0) {
    const auto gerbers = board.exportGerbers("fabrication", *context, {.baseName = "amplifier"});
    const auto drill = board.exportDrill("fabrication", context->boardEnvironment(), {.baseName = "amplifier"});
    const auto model = board.exportStep("amplifier.step", *context);
}
```

### Running jobs

Filling the zones and checking the design rules are *jobs*: work that can take a
while, done on other threads.

**`runJob()` is synchronous.** It runs the job, and returns its result once it has
finished:

```cpp
const auto report = board.runJob<board::JobKind::DesignRules>();
```

**To run a job asynchronously, call `startJob()`.** It returns at once, with a token.
The job runs to its end by itself, and the token is how to get its result:

```cpp
const auto token = board.startJob<board::JobKind::DesignRules>();
```

**While the job is running, you can carry on running transactions.** The job works on
a copy of the board, so neither has to wait for the other:

```cpp
const Result<void> changed = board.transaction("Remove a via", [&](Mutable<Board>& change) {
    return change.removeItem(via);
});
```

**The result is always for the board as it is now**, not as it was when the job was
started. Here, the report is for the board without the via:

```cpp
const auto report = board.waitForJob(token);
```

If the board has changed since the job started, asking for the result runs the job
again, refilling only the zones that the change could have affected. If nothing has
changed, and the job has finished, the result is there at once.

qicad::Board::waitForJob() waits for the result. If your program must not wait, as when
it has a window to keep alive, qicad::Board::checkForJob() returns the result if it is
ready, and otherwise nothing.

**Or give `startJob()` a function to call with the result.** The program's own event
loop calls it once the job has finished, on the thread that started the job, so it can
use the board freely:

```cpp
board.startJob<board::JobKind::DesignRules>([&](Result<std::shared_ptr<const drc::Report>> report) {
    showReport(report);
});
```

It is called once, with the result for the board as it is by then: if the board has
changed, the job runs again first. This is there when the library was built for the
event loop the program runs, by the CMake option `QICAD_EVENT_LOOP`:

| `QICAD_EVENT_LOOP` | Calls it from | Default on |
| --- | --- | --- |
| `COCOA` | the thread's `CFRunLoop`, as in any Mac or iOS application | Apple systems |
| `WIN32` | the thread's Windows message loop | Windows |
| `GLIB` | the thread's default `GMainContext`, as in GTK, and most Qt programs on Linux | |
| `NONE` | nothing: there is no such `startJob()` | everything else |

With `GLIB`, a thread other than the main one needs a context of its own
(`g_main_context_push_thread_default()`).

A program that runs no event loop, such as a command-line tool, should use `runJob()` or
`waitForJob()`, as the function would never be called.

### Boards

| To | Use |
| --- | --- |
| Fill the zones | \ref qicad::Board::runJob "runJob()" with `ZoneFill`, or \ref qicad::Board::refillZones "refillZones()" to fill some of them or under other rules |
| Check the design rules | \ref qicad::Board::runJob "runJob()" with `DesignRules`, or \ref qicad::Board::checkDesignRulesAndWait "checkDesignRulesAndWait()" to check the fills as they are |
| Update it from the schematic | \ref qicad::Board::updateFromSchematic "updateFromSchematic()", \ref qicad::Board::updateFromNetlist "updateFromNetlist()" |
| Change many items at once | \ref qicad::Board::modifyItems "modifyItems()", in the language of qicad::modification |
| Draw it | \ref qicad::Board::exportPdf "exportPdf()", \ref qicad::Board::exportSvg "exportSvg()", \ref qicad::Board::exportPng "exportPng()", \ref qicad::Board::exportPostScript "exportPostScript()" |
| Have it made | \ref qicad::Board::exportGerbers "exportGerbers()", \ref qicad::Board::exportDrill "exportDrill()" |
| Have it assembled | \ref qicad::Board::exportBom "exportBom()", \ref qicad::Board::exportPlacement "exportPlacement()" |
| Model it in 3D | \ref qicad::Board::exportStep "exportStep()", \ref qicad::Board::exportGltf "exportGltf()", \ref qicad::Board::scene3d "scene3d()" |
| Get the exact shapes on a layer | \ref qicad::Board::layerShape "layerShape()", \ref qicad::Board::copperShapes "copperShapes()", \ref qicad::Board::outline "outline()" |

### Schematics

| To | Use |
| --- | --- |
| Check the electrical rules | \ref qicad::Schematic::checkElectricalRulesAndWait "checkElectricalRulesAndWait()" |
| Give symbols their references | \ref qicad::Schematic::annotate "annotate()", \ref qicad::Schematic::clearAnnotation "clearAnnotation()" |
| Number the pages | \ref qicad::Schematic::renumberPages "renumberPages()" |
| Update it from the board | \ref qicad::Schematic::updateFromBoard "updateFromBoard()" |
| Change many items at once | \ref qicad::Schematic::modifyItems "modifyItems()", in the language of qicad::modification |
| Draw it | \ref qicad::Schematic::exportPdf "exportPdf()" |
| Write a netlist, SPICE included | \ref qicad::Schematic::exportNetlist "exportNetlist()", \ref qicad::Schematic::netlist "netlist()" |
| Visit every sheet | \ref qicad::Schematic::forEachSheet "forEachSheet()", \ref qicad::Schematic::hierarchy "hierarchy()" |

### Libraries and projects

| To | Use |
| --- | --- |
| Check a footprint | qicad::footprintChecker::check() |
| Check a symbol | qicad::symbolChecker::check() |
| Install and find libraries | qicad::LibraryManager |
| Read or change a setting by its name | \ref qicad::Board::settings "settings()" and \ref qicad::Board::setSetting "setSetting()", or a schematic's, which reach the project's settings too |
| See whether KiCad 10 can read a document | its `compatibility()` |

### What they have in common

- An operation that can fail gives a qicad::Result. A check that finds faults has not
  failed: they are in its report, as is what it could not check, in `skipped`.
- Only writing a document changes its file. The operations that
  change a document, such as updating or annotating, do so in a transaction, so they
  can be undone, and it is for the program to save the result.
- A schematic's operations cover its whole project. Those that change other sheets
  give them in their report, as `sheets`, each with the path to save it to.
- Boards are filled, checked and made under the project's settings and custom rules,
  so those operations take a qicad::ProjectContext. Others take a qicad::Environment,
  which the context gives: `boardEnvironment()` or `schematicEnvironment()`.
- Jobs, such as `ZoneFill`, run on other threads. A board keeps their results, and does
  again only what a change could have affected. The functions whose names end in
  `AndWait` do their work once and return it.

## What the pages leave out

Values are copied, moved and compared member by member, with `==`, and the pages
do not say so again for each type. Nor do they describe the types that the
standard library asks an iterator to name. What is in a namespace called
`detail` is not for programs to use, and is left out.
