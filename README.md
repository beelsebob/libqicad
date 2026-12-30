<p align="center"><img src="images/icon-trimmed.png" alt="qicad" width="160"></p>

# qicad

A clean-room C++23 library for reading, validating and writing KiCad files, with fast
implementations of much of what KiCad does with them, and a command-line tool.

- [Files](#files): every KiCad file format, read and written without losing anything
- [Boards](#boards): zone filling, design rules, mass changes, schematic sync and exports
- [Schematics](#schematics): electrical rules, annotation, PDFs and netlists
- [Symbols](#symbols) and [footprints](#footprints): checking libraries
- [Beyond KiCad](#beyond-kicad): glTF models with melted solder, and meshes for rendering
- [Command-line tool](#command-line-tool)
- [Installing](#installing)

<!-- IMAGE hero: a glTF render of a populated board, about 1600 px wide -->

## Files

qicad reads, validates and writes projects, user state, boards, schematics, footprints, symbols,
footprint and symbol libraries, design rules, library tables, worksheets, jobsets, database
libraries, design blocks and design block libraries. It needs no copy of KiCad to do so.

Whatever it does not recognise is kept and written back as it was, and saving over a file changes
only the parts that changed, so version control shows only your edits. Changes made through the
library can be undone and redone.

## Boards

### Zone filling

Fills copper zones under the board's, project's and custom rules, much faster than KiCad does.
Filling is incremental: after an edit, only the zones it could affect are filled again, so a small
change to a large board takes a small fraction of the time of a full fill.

<!-- IMAGE zones: one layer of a board with filled zones, from exportPng -->

### Design rule checking

Checks a board against its net classes, board settings and custom rules, much faster than KiCad
does. Each violation says what was measured, what was needed and which rule asked for it, as data,
readable text, JSON or a KiCad-style report. Any check that could not be run is listed too.
A board kept open is checked again only where an edit could have changed something.

### Mass modification

Changes every item on a board or in a schematic that matches a condition, in one command. A small
expression language reads and sets fields, positions, sizes, layers, nets and more, with regular
expressions and arithmetic, and can swap symbols and footprints for others from the libraries.

```bash
qicad modifyItems '@type == "Segment" && @netClass == "Power"' '@lineWidth = 0.5' board.kicad_pcb
```

### Updating boards from schematics, and back

Brings a board up to date with its schematic, or a schematic with its board, with the options KiCad
gives. New footprints are not left in a heap: qicad tries to group related parts, such as an IC and
its decoupling capacitors, each near the pin it connects to, so that layout starts from a better place.

![The board straight after updateBoard, showing the groups of footprints](images/updateBoard.png)

### PDF

Draws a board as a vector PDF, a page for each group of layers, with its worksheet. Colours, line
widths and which layers share a page come from a JSON stylesheet, and nets can be drawn in their
colours from the project. From the library, footprints can have notes giving reference and value.

![A page of a board PDF](images/board-pdf.png)

### PostScript

Writes the same pages as the PDF, in the same styles, as a PostScript document that follows the
Document Structuring Conventions. It is there for printers, plotters and prepress tools that want
PostScript rather than PDF.

### SVG

Draws any one page as SVG, in the same styles as the PDF, for web pages and vector editors.
Repeated shapes such as text glyphs are defined once and reused, to keep files small. From the
library, hovering over a footprint can show its reference and value.

### PNG

Draws any one page as a PNG image, in the same styles, at whatever resolution you ask for. It needs
no display or graphics card, so it suits documentation builds, continuous integration and
before-and-after pictures of a change.

![A board drawn by exportPng in the default style](images/board-png.png)

### Gerber and drill files

Writes Gerber X2 files, one for each layer, with a Gerber job file, and drill files as Excellon or
Gerber. Circular arcs stay arcs rather than becoming short lines, and custom rules for solder mask
and paste openings are followed. Drill maps and IPC-4761 via protection files are not written yet.

### Bills of materials and positioning files

Writes the bill of materials and pick-and-place file laid out as a particular manufacturer wants
them. Profiles are included for JLCPCB, PCBWay, Eurocircuits, Seeed Fusion, NextPCB, Elecrow and
Bittele. Each is a [small JSON file](docs/Assembly%20Profile%20Format.md), so adding another is easy.

### STEP

Writes a mechanical model of the board and its components, with curves kept exact. It is more
organised than KiCad's: copper is in a folder for each net, components in a folder for each
reference, and each part of the board is named and has its material, density and colour.

![The model tree beside the model, in FreeCAD](images/board-step.jpg)

### Upgrading and downgrading

Upgrades boards, schematics, libraries and projects from older formats to the newest qicad writes,
or downgrades them so that KiCad 10 can open them. Anything the older version has no place for is
reported, and nothing is written until you say to go ahead without it.

## Schematics

### Electrical rule checking

Checks a whole hierarchy against its project's rules, much faster than KiCad does: unconnected and
undriven pins, conflicting pin types, mismatched labels, missing units and the rest. Symbols and
footprint assignments are compared with their libraries, and KiCad-style reports can be written.

### PDF

Draws every sheet of a schematic as a vector PDF that is easy to find your way round. Bookmarks
list its sheets, hierarchical labels and symbols, and links lead from a sheet to its contents and
from a hierarchical label to its pin on the sheet above, and back.

![A schematic PDF in a viewer with its bookmarks open](images/schematic-pdf.png)

### Annotation

Numbers a project's symbols across all of its sheets, keeping the references there are or starting
afresh, in the order and from the numbers you choose. It can be kept to one sheet, can clear numbers
instead of giving them, and can number a schematic's pages too.

### Netlists

Writes KiCad's own netlist and its XML form, OrCAD PCB II, CADSTAR, PADS and Allegro netlists, and
SPICE circuits for ngspice. Components' simulation models can also be read as data. This is in the
library only; the command-line tool has no netlist command yet.

## Symbols

### Symbol checking

Checks library symbols as KiCad's Symbol Checker does, by KiCad 10's rules or KiCad 11's: duplicate
pin numbers, faulty power symbols, pins off the grid and so on. It takes whole libraries at once,
or every symbol a project uses.

## Footprints

### Footprint checking

Checks footprints as KiCad's Footprint Checker does, by KiCad 10's rules or KiCad 11's: courtyards,
pads, holes, net ties, and silkscreen over mask openings. It takes single footprints, whole
libraries, or every footprint a project uses.

## Beyond KiCad

### glTF

Writes a 3D model of the board and its components as glTF, ready for Blender, web pages and other
renderers. Materials are physically based, with subtle surface textures. Solder paste is shown melted
into joints around the components' leads, or, if you prefer, as it was printed.

![A close-up render of melted solder joints](images/gltf.jpg)

### Meshes for rendering

Gives a program the same 3D scene in memory, with no file in between: triangle meshes, materials,
textures and the placement of each component. Meshes are shared between identical components, and
the board's heights and origin come with them, so it can go straight to a renderer.

## Command-line tool

`qicad` does most of the above from a terminal or a script. `qicad --help` lists its commands and
`qicad COMMAND --help` a command's options; [Command Line Tools](docs/Command%20Line%20Tools.md)
describes them in full, with the interactive settings editor and footprint assigner.

```bash
qicad check keyboard.kicad_pro
```

```bash
qicad exportGltf keyboard.kicad_pcb keyboard.glb
```

```bash
qicad exportBom --profile jlcpcb keyboard.kicad_pcb fab
```

```bash
qicad downgrade --to 10 keyboard.kicad_pcb
```

## Installing

qicad is developed on macOS, and has been built and tested on Windows 11 for ARM64 with Visual
Studio 2022, and on Ubuntu 26.04 for ARM64 with GCC 15.

### Dependencies

| Needed | For |
| --- | --- |
| A C++23 compiler with `<expected>` | Building |
| CMake ≥ 3.25, pkg-config, and Ninja for the presets | Building |
| [nlohmann/json](https://github.com/nlohmann/json) ≥ 3.11 | JSON files (downloaded if it is not installed) |
| libpng and zlib | PNG images and compressed STEP |
| libjpeg | JPEG images (optional: `QICAD_WITH_JPEG=OFF`) |
| FreeType, HarfBuzz and Fontconfig | Text in outline fonts (optional: `QICAD_WITH_FONTS=OFF`) |
| ICU | Unicode text |
| libgit2 ≥ 1.5 | Version-control text variables, and cloning libraries |
| libcurl and libarchive ≥ 3.3 | Downloading and unpacking libraries |
| SQLite 3 | The symbol index (macOS has it already) |

With Xcode's command-line tools installed, [Homebrew](https://brew.sh) has the rest:

```bash
brew install cmake ninja pkgconf nlohmann-json libpng jpeg-turbo freetype harfbuzz fontconfig icu4c libgit2 libarchive
```

On Debian and Ubuntu these should be the packages:

```bash
sudo apt install g++ cmake ninja-build pkg-config nlohmann-json3-dev libpng-dev zlib1g-dev libjpeg-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev libicu-dev libgit2-dev libcurl4-openssl-dev libarchive-dev libsqlite3-dev
```

On Windows, Visual Studio 2022 (17.14 is what it is tested with) or its Build Tools, with the C++
tools, has the compiler, and [vcpkg](https://vcpkg.io) the libraries:
[Building on Windows](docs/Building.md#building-on-windows) has the steps.

### Building

```bash
git clone https://github.com/beelsebob/libqicad.git
```

```bash
cd libqicad
```

```bash
cmake --preset release
```

```bash
cmake --build --preset release
```

```bash
sudo cmake --install build/release
```

This installs the library, its headers, the `qicad` tool and the manufacturers' profiles under
`/usr/local`; `--prefix` chooses somewhere else. A CMake project can then use the library:

```cmake
find_package(qicad REQUIRED)
target_link_libraries(my_program PRIVATE qicad::qicad)
```

[Building](docs/Building.md) covers the build options, the tests and making the reference
documentation.

### Getting libraries

If KiCad is installed, qicad uses the symbol, footprint and 3D model libraries it is set up with.
`qicad installLibrary` installs others, from an archive or a git repository. KiCad's own 3D models,
for example, which exports then find by themselves (this is a very large download):

```bash
qicad installLibrary https://gitlab.com/kicad/libraries/kicad-packages3D.git
```

Symbols and footprints are found through library tables, so list any you install in the project's
`sym-lib-table` or `fp-lib-table`, or give a table with `--sym-lib-table` or `--fp-lib-table`.

`qicad filterSymbols` searches every library it finds for the symbols matching a condition,
in the expression language of `modifyItems`, through an index it keeps up to date:

```bash
qicad filterSymbols '@pinCount == 8 && contains(@pinNames, "V+")'
```

## More documentation

- [Using the Library](docs/Using%20the%20Library.md): the C++ API, with examples
- [Command Line Tools](docs/Command%20Line%20Tools.md): every command in detail
- [Building](docs/Building.md): build options, tests and the API reference

## Clean-room approach

No KiCad source code was used to write the library.  The file formats were documented by AI, and this was then implemented from scratch based on those documents.  A lot of cleanup then made it consistent and pleasant to use.

## License

Copyright (c) 2026 Tom Davie

qicad is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It
comes with no warranty; see [LICENSE](LICENSE). [ACKNOWLEDGEMENTS](ACKNOWLEDGEMENTS) holds the notices of the work it is
generated from or built with.
