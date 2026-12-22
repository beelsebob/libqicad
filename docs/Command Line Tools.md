# The command-line tools

There are two: `qicad`, which does most of what the library can, and `kicad_show`, which shows
what is in a file.

## kicad_show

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

## qicad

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
./build/release/qicad --lenient roundtrip in.kicad_pro out.kicad_pro
```

Most of `qicad`'s options have a one-letter form. These are the same in every command that
has the option:

| Short | Long |
| --- | --- |
| `-p FILE` | `--project FILE` |
| `-s FILE` | `--stylesheet FILE` |
| `-z` | `--refill-zones` |
| `-u UNITS` | `--units UNITS` |
| `-DNAME=VALUE` | `--var NAME=VALUE` |
| `-F FILE` | `--fp-lib-table FILE` |
| `-S FILE` | `--sym-lib-table FILE` |
| `-V NAME` | `--variant NAME` |
| `-l` (before the command) | `--lenient` |
| `-n` (before the command) | `--dry-run` |
| `-T` (before the command) | `--timing` |
| `-v` (before the command) | `--verbose` |

`--lenient` skips what cannot be read, with a warning, rather than fail. `--dry-run` says what
would change but writes nothing; commands that write files but have no dry run, such as the
exports, refuse it. `--verbose` logs the library's debugging messages, whatever the command, and with `check`,
the electrical and design rule checks that did not run and why.

The other letters are for options particular to a command, such as `check -j` for `--json`;
`qicad COMMAND --help` lists a command's own, and `qicad --help` the commands. Several can be given together (`-nv`), the last
of them taking a value if it needs one, as the next argument (`-zp FILE`, not `-pFILE`). Only
`-D` has its value straight after it (`-DNAME=VALUE`, not `-D NAME=VALUE`):

```bash
./build/release/qicad exportPdf -zp path/to/project.kicad_pro -s style.json path/to/board.kicad_pcb board.pdf
```

Drawings of a board (`exportPdf`, `exportPs`, `exportSvg` and `exportPng`) have a rats nest: a
line for each connection its nets still lack, the same ones `qicad check` reports. Leave it out
with `--no-rats-nest`, or `"rats_nest": false` in a stylesheet's `pcb.drawing`. The connections
are found in the zone fills the file holds, unless `--refill-zones` fills them again.

## upgrade

`qicad upgrade` writes each file that is in an older format in the newest one libqicad
writes ([Using the Library](Using%20the%20Library.md#files-and-versions) lists them), in place, keeping its layout where it can. It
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
./build/release/qicad --dry-run upgrade path/to/root.kicad_sch path/to/library.pretty
```

## downgrade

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

## check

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

## annotate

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
./build/release/qicad --dry-run annotate path/to/root.kicad_sch
```

## renumberPages

`qicad renumberPages` saves the page numbers that plots, ERC and netlists give to sheets
with none, or with one another sheet has, which KiCad can only do from its Schematic
Editor. It finds the project as `annotate` does, changes no other number, writes each
schematic in its own KiCad major version's format as `annotate` does, and takes
`--dry-run` too. It exits with 0, or 2 if it could not be done:

```bash
./build/release/qicad --dry-run renumberPages path/to/root.kicad_sch
```

## updateBoard and updateSchematic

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
list each with `qicad --verbose updateBoard`), take `--dry-run`, and exit with 0, or 2 if it could
not be done:

```bash
./build/release/qicad --dry-run updateBoard path/to/project.kicad_pro
./build/release/qicad updateBoard --fp-lib-table path/to/fp-lib-table --delete-unused path/to/board.kicad_pcb
./build/release/qicad updateSchematic --no-net-names path/to/project.kicad_pro
```

## boardSetting and schematicSetting

`qicad boardSetting` and `qicad schematicSetting` list, read and change the settings of a
board or schematic, its own and its project's, by the names [Using the Library](Using%20the%20Library.md#settings) describes. `ls` lists those at one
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

## assignFootprints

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

## installLibrary

`qicad installLibrary` installs a library, or collection of them, from a URL as
`LibraryManager::install()` does, in libqicad's directory for the user (or the one
`--to` names), asking on the terminal for any credentials a clone needs, and whether to
trust an SSH host it does not know. On a terminal it shows a clone's progress as git does,
and a download's as a progress bar:

```bash
./build/release/qicad installLibrary https://github.com/example/kicad-libraries.git
```

## filterSymbols

`qicad filterSymbols` lists the library symbols a predicate chooses, `LIBRARY:NAME` a line
each, as `SymbolLibrary::filterAll()` finds them. The predicate is in the expression
language of `modifyItems`, with the attributes of library symbols: `@library`, `@name`,
`@symbol` (`LIBRARY:NAME`), `@extends`, `@power`, `@pinCount`, `@pinNames` and
`@pinNumbers`, the function `pinName(N)`, and fields as `$(Value)`:

```bash
./build/release/qicad filterSymbols '@library == "Device" && @pinCount == 2'
./build/release/qicad filterSymbols '$(Value) ~~ "LM3.*" && pinName("4") == "V-"'
```

Without libraries named, it searches those libqicad finds where KiCad and libqicad keep
them, through an index of them kept in the application's own directory (on macOS, in
Application Support), which it makes the first time and again whenever a library changes.
Name libraries (`.kicad_sym` files and `.kicad_symdir` directories), or directories to look
in for them, to search only those; they are read, unless `--index FILE` names an index to
keep for them. `--no-index` always reads the libraries. `--paths` follows each symbol with
its library's path, and `--json` prints a JSON array of `library`, `name` and `path`
instead:

```bash
./build/release/qicad filterSymbols --json 'contains(@pinNames, "GND")' path/to/libraries
```

It exits with 0 when it finds any, 1 when it finds none (as `grep` does), and 2 when the
predicate is not in the language or cannot be worked out on a symbol, which it names.

## check, on a board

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
