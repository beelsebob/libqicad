/// @file
/// qicad: validate or round-trip KiCad files, draw a board to PDF,
/// PostScript, SVG or PNG, export its Gerber and drill files, or check
/// schematics, boards, libraries and projects.
///
///       qicad [-l|--lenient] [-n|--dry-run] [-T|--timing] [-v|--verbose] COMMAND ...
///       qicad [COMMAND] -h|-?|--help
///
/// where COMMAND is one of:
///
///       validate FILE|DIRECTORY...
///       roundtrip INPUT OUTPUT
///       upgrade [--project FILE.kicad_pro] FILE|DIRECTORY...
///       downgrade --to VERSION [--force] [--project FILE.kicad_pro] FILE|DIRECTORY...
///       exportPdf [--refill-zones] [--net-colours] [--no-rats-nest]
///                 [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf
///       exportPdf [--project FILE.kicad_pro] [--stylesheet FILE.json]
///                 [--kicad-quirk NAME]... [--kicad-quirks] SCHEMATIC.kicad_sch OUTPUT.pdf
///       exportPs [--refill-zones] [--net-colours] [--no-rats-nest]
///                [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps
///       exportSvg [--refill-zones] [--net-colours] [--no-rats-nest]
///                 [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]
///                 BOARD.kicad_pcb OUTPUT.svg
///       exportPng [--refill-zones] [--net-colours] [--no-rats-nest]
///                 [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]
///                 BOARD.kicad_pcb OUTPUT.png
///       check [--json | --rpt | --rpt-json] [--colour auto|always|never] [OPTION]...
///             SCHEMATIC.kicad_sch|BOARD.kicad_pcb|PROJECT.kicad_pro|
///             LIBRARY.kicad_sym|LIBRARY.kicad_symdir|FOOTPRINT.kicad_mod|LIBRARY.pretty...
///             for schematics, boards and projects: [--all] [--project FILE.kicad_pro]
///             for schematics and projects: [--sym-lib-table FILE] [--fp-lib-table FILE]
///                                          [--var NAME=VALUE]... [--no-libraries]
///             for schematics: [--units mm|in|mils]
///             for boards and projects: [--refill-zones] [--rules FILE.kicad_dru]
///                                      [--kicad-quirk NAME]... [--kicad-quirks]
///             for symbols, footprints and projects: [--kicad 10|11]
///             for symbols: [--symbol NAME]...
///             for symbols and projects: [--grid MM]
///             for footprints and projects: [--mask-expansion MM]
///       annotate [--sheet PATH [--no-recurse]]
///                [--reset [--regroup]] [--sort x|y] [--numbering first-free|sheet-x100|sheet-x1000]
///                [--after N] [--reuse | --no-reuse]
///                PROJECT.kicad_pro | SCHEMATIC.kicad_sch [--project PROJECT.kicad_pro]
///       annotate --clear [--sheet PATH [--no-recurse]]
///                PROJECT.kicad_pro | SCHEMATIC.kicad_sch [--project PROJECT.kicad_pro]
///       renumberPages [--dry-run]
///                     PROJECT.kicad_pro | SCHEMATIC.kicad_sch [--project PROJECT.kicad_pro]
///       modifyItems [--recursive | --whole-project]
///                   [--sym-lib-table FILE] [--var NAME=VALUE]...
///                   PREDICATE TRANSFORM SCHEMATIC.kicad_sch...
///       modifyItems --whole-project [--sym-lib-table FILE] [--var NAME=VALUE]...
///                   PREDICATE TRANSFORM PROJECT.kicad_pro...
///       modifyItems [--project FILE.kicad_pro]
///                   [--fp-lib-table FILE] [--var NAME=VALUE]...
///                   PREDICATE TRANSFORM BOARD.kicad_pcb...
///       updateBoard [--relink] [--keep-footprints] [--delete-unused]
///                   [--override-locks] [--group] [--keep-fields] [--remove-extra-fields]
///                   [--variant NAME] [--fp-lib-table FILE] [--var NAME=VALUE]...
///                   [PROJECT.kicad_pro | SCHEMATIC.kicad_sch] [BOARD.kicad_pcb]
///       updateSchematic [--relink] [--no-references] [--no-values]
///                       [--no-footprints] [--no-attributes] [--no-other-fields] [--no-net-names]
///                       [--no-unit-swaps] [--no-pin-swaps] [--allow-pin-swaps]
///                       [PROJECT.kicad_pro | SCHEMATIC.kicad_sch] [BOARD.kicad_pcb]
///       exportGerbers [--refill-zones] [--project FILE.kicad_pro]
///                     [--layers LIST] [--common-layers LIST] [--precision 5|6] [--no-protel-ext]
///                     [--no-x2] [--no-netlist] [--no-job-file] [--subtract-soldermask]
///                     [--use-drill-file-origin] [--exclude-refdes] [--exclude-value]
///                     [--sketch-pads-on-fab-layers] [--hide-dnp-on-fab] [--no-crossout-dnp-on-fab]
///                     [--variant NAME] BOARD.kicad_pcb DIRECTORY
///       exportDrill [--project FILE.kicad_pro] [--format excellon|gerber]
///                   [--drill-origin absolute|plot] [--units mm|in]
///                   [--zeros decimal|suppressleading|suppresstrailing|keep] [--mirror-y]
///                   [--minimal-header] [--separate-th] [--oval-format alternate|route]
///                   [--gerber-precision 5|6] [--report] [--report-path FILE]
///                   BOARD.kicad_pcb DIRECTORY
///       exportBom [--project FILE.kicad_pro] [--variant NAME]
///                 --profile NAME|FILE.json BOARD.kicad_pcb DIRECTORY
///       exportPlacement [--project FILE.kicad_pro] [--variant NAME]
///                       --profile NAME|FILE.json BOARD.kicad_pcb DIRECTORY
///       exportStep [--refill-zones] [--project FILE.kicad_pro] [--stylesheet FILE.json]
///                  [--no-board-body] [--no-tracks] [--no-pads] [--no-zones]
///                  [--no-inner-copper] [--no-silkscreen] [--no-soldermask]
///                  [--no-finish] [--no-solder] [--solder-through-hole] [--net-filter LIST] [--no-cut-vias-in-body]
///                  [--no-fill-all-vias] [--no-extra-pad-thickness] [--fuse-shapes | --no-fuse-shapes]
///                  [--drill-origin | --grid-origin]
///                  [--user-origin XxY[mm|in]] [--variant NAME] [--no-components] [--board-only]
///                  [--no-unspecified] [--no-dnp] [--subst-models] [--component-filter LIST]
///                  [--fp-lib-table FILE] [--var NAME=VALUE]... BOARD.kicad_pcb OUTPUT.step|OUTPUT.stpz
///       exportGltf [the options of exportStep] [--max-error MM] [--estimate-materials]
///                  [--no-melt-solder] [--solder-max-error MM] [--image-cache DIRECTORY]
///                  BOARD.kicad_pcb OUTPUT.glb|OUTPUT.gltf
///       boardSetting [--project FILE.kicad_pro] ls [--long] [--set] [--recursive] BOARD.kicad_pcb [NAME]
///       boardSetting [--project FILE.kicad_pro] get BOARD.kicad_pcb NAME
///       boardSetting [--project FILE.kicad_pro] set BOARD.kicad_pcb NAME VALUE
///       boardSetting [--project FILE.kicad_pro] unset BOARD.kicad_pcb NAME
///       boardSetting [--project FILE.kicad_pro] interact BOARD.kicad_pcb
///       schematicSetting [the same, with SCHEMATIC.kicad_sch for BOARD.kicad_pcb]
///       assignFootprints [--fp-lib-table FILE] [--var NAME=VALUE]...
///                        PROJECT.kicad_pro | SCHEMATIC.kicad_sch
///       installLibrary [--to DIRECTORY] URL
///       filterSymbols [--json] [--paths] [--index FILE | --no-index] PREDICATE [LIBRARY|DIRECTORY]...
///
/// Most options have a one-letter form too (shortOptions() below).  Several can be
/// given together, `-nv` for `-n -v`, and the last of them can take a value, as the
/// next argument: `-p FILE` or `-zp FILE`, not `-pFILE`.  `-D` (`--var`) is the
/// exception, its value following it at once: `-DNAME=VALUE`, not `-D NAME=VALUE`.
/// `-p` (`--project`), `-s` (`--stylesheet`), `-z` (`--refill-zones`), `-u`
/// (`--units`), `-D` (`--var`), `-F` (`--fp-lib-table`), `-S` (`--sym-lib-table`)
/// and `-V` (`--variant`) are the same in every command that has them.  The usage
/// of each command, which `qicad COMMAND --help` writes to standard output, lists
/// all of its own.
///
/// The options that come before the command are the tool's, for any command:
/// `--lenient` skips what cannot be read, with a warning, rather than fail, and
/// `--dry-run` says what would change but writes nothing.  A command that writes
/// files but has no dry run refuses it.
///
/// Progress, warnings and errors are logged on standard error, a line each
/// giving the time, the level, the component (read, write, zones, export, drc, check,
/// annotate, pages, symbols, assign, upgrade or timing) and the message.
///
/// `--verbose`, an option of the tool that comes before the command, logs the
/// library's debugging messages too, whatever the command, has `check` log the
/// electrical and design rule checks that did not run, with why (unless `--all`,
/// which lists them in the report), and has `updateBoard` and `updateSchematic`
/// list each change they make.
///
/// `--timing`, another that comes before the command, logs the
/// wall-clock time each stage took as it ends (reading each file, filling zones,
/// drawing and writing the drawing, checking design rules, writing each output),
/// then the whole run's.
///
/// FILE / INPUT / OUTPUT must end in .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch,
/// .kicad_sym, .kicad_dru, .kicad_wks, .kicad_jobset or .kicad_dbl, be named fp-lib-table or sym-lib-table, or be a
/// directory: a design block if its name ends in .kicad_block, a design-block library if it ends in
/// .kicad_blocks, a symbol library if it ends in .kicad_symdir, a footprint library otherwise.  A
/// footprint file is round-tripped with its board-instance members; a footprint library's items are
/// written in library context into OUTPUT (created if missing), leaving other files there alone.  A
/// symbol library is written into OUTPUT (created if missing) member by member, leaving other files
/// there alone.  A design block is written as OUTPUT (named after it); a design-block library's blocks
/// are written into OUTPUT (created if missing), leaving other entries there alone.  A block with
/// problems (lenient mode) is reported and not written.
///
/// `upgrade` writes each file that is in an older format in the newest one this
/// library writes (the versions docs/Using the Library.md lists), in place, keeping its layout where
/// it can, and leaves alone those already in it, and any in a newer one, with a
/// warning.  DIRECTORY is a library or a design block, whose files are all read and
/// converted before any is written.  What an older root schematic records for its
/// whole project is moved to the symbols and sheets it is for, under the project's
/// name (FILE.kicad_pro's, else that of the one `exportPdf` finds), and the files
/// below it that this changes are written with it; a root that records anything
/// for other files is refused without a project.  Projects and local state
/// (.kicad_pro, .kicad_prl) have their settings converted, each versioned group
/// from its own version, by the documented migrations; those without a version, or
/// older than the first migration, are refused, as are projects whose mask and
/// paste settings have since moved to the board.  `--dry-run` converts everything
/// but writes nothing.  What `--lenient` skips on reading, each with a warning, is
/// not always written.  It writes to standard output a line for each file
/// upgraded, with its versions, and a summary.  Its exit status is 0, or 1 if any
/// FILE or DIRECTORY could not be upgraded; the others still are.
///
/// `downgrade` writes each file that is in a newer format than KiCad VERSION (a
/// major version: 10 is the only one) reads in the newest one it does, in place,
/// as `upgrade` does, and leaves the others alone.  What that version has no place
/// for is refused, with the reason, and nothing of that FILE or DIRECTORY is
/// written.  Whether KiCad VERSION understands some things is not documented, such
/// as which item properties its design rules read beyond the documented baseline:
/// those are refused too, unless `--lenient`, which writes them as they are, with a
/// warning.  KiCad 10 reads no editing-lock member on schematic items, fields or
/// groups, so removing an effective lock is a known loss of editing behavior:
/// refused, or written with a warning under `--lenient`.  Projects and local state
/// are checked member by member even when their schemas already match the target,
/// as a file at them can still carry settings KiCad 10 ignores or interprets
/// differently, and one whose root version is missing or 0 has no usable schema at
/// all; those fail an exact run, and `--lenient` passes them through unchanged with
/// a warning.  Jobsets are checked the same way: a saved job option, such as an
/// IPC-2581 export's data set or variant selection, can be later than the baseline
/// whatever the jobset's schema, and a job whose type has no documented 10.0.0
/// execution schema is unverified even when KiCad registers it.  Members this
/// library does not interpret are kept as opaque data, and their effect in either
/// release is not established; those fail an exact run too, and `--lenient` passes
/// them through unchanged with a warning.  What is left out without changing the
/// design, such as later visibility categories in local state, is said in a warning.
/// Design rules are checked whatever their version, as it does not say what they
/// need, and are written with the version KiCad 10 uses; their area tests are judged
/// against its dedicated DRC checks, and other callers of a rule, such as rule
/// inspection, previews, router queries and zone refill, are outside that claim.
/// A standalone rule file cannot settle what an area selector matches, so those
/// calls are reported with the receiver verified and the rest conditional on the
/// board.  `--project FILE.kicad_pro` names the project whose board, the one of
/// the same name beside it, the selectors are matched against: one that matches
/// none of its zones and rule areas is false in both releases, and one that
/// matches only rule areas, the board's own or those of footprints turned by a
/// whole number of right angles, keeps its result; a copper zone, or a rule area
/// whose outline the frame conversion rounds, is reported.  The run fails without
/// the project or its board.  `--force` writes each file whatever the checks find,
/// each finding said in a warning: what KiCad VERSION cannot read, such as net
/// chains, ellipses, rules it cannot compile and forms unknown here from a newer
/// file, is left out so that it can open the file, and the rest is written as it
/// is.  The exit status then follows the files it could not read or write, not
/// the findings.  Its output and exit status are as `upgrade`'s.
///
/// `exportPdf` draws the zone fills cached in the file.  With `--refill-zones` it
/// first refills every zone (Board::refillZones()), so the plot shows the
/// fills this library makes rather than those cached in the file (hatched
/// and thieving zones, which it does not fill yet, keep theirs), under
/// the project (FILE.kicad_pro, else the board's namesake beside it, if there
/// is one) and the custom rules beside the board (its namesake .kicad_dru, if
/// there is one).  Drawing a board with and without it compares KiCad's
/// fills with this library's.  It then writes the board's copper with
/// Board::exportPdf: a white page for each copper layer, in stack order, at
/// one scale across the pages, each layer filled in the plain copper colour,
/// vias in it too, and non-plated holes in dark grey (plated holes show the
/// page).
/// `exportPdf` of a schematic draws its project's top-level sheets and those below
/// them with Schematic::exportPdf: a page for each use of a sheet, in the
/// stylesheet's schematic styles (the library's defaults without `--stylesheet`).
/// The project is FILE.kicad_pro, else the schematic's namesake beside it, else the
/// one there that has it as a top-level sheet, if there is one; without any, the
/// schematic and the sheets below it are drawn.  `--refill-zones` and
/// `--net-colours` do not apply.  `--kicad-quirk NAME` reproduces one of
/// KiCad's drawing behaviours that the library otherwise does not, on top of
/// the stylesheet's `kicad_quirks` (see schematic::KiCadQuirk); `--kicad-quirks`
/// reproduces all of them.  Their names: `visible-hidden-labels`.
/// `exportPs` draws the same as PostScript with Board::exportPostScript.
/// `exportSvg` draws page `--page` (from 0, default 0) of the same as an SVG
/// with Board::exportSvg.
/// `exportPng` draws the same, then renders one page of it with
/// Board::exportPng: page `--page` (from 0, default 0) at `--dpi` dots per
/// inch (default 300).
/// `exportGerbers` writes a Gerber file for each layer, and the Gerber job
/// file, into DIRECTORY with Board::exportGerbers, named after the board file.
/// The settings are a fresh plot job's (see board::GerberOptions); the
/// switches change them, `--layers` and `--common-layers` taking comma-separated
/// layer names or groups (`*.Cu`, `*.Mask`, ...).  It plots the zone fills
/// stored in the file, or with `--refill-zones` refills them first as
/// `exportPdf` does, under the project and custom rules.  The custom rules beside
/// the board (its namesake .kicad_dru, if there is one) also set the solder mask's
/// and paste's openings, where they have rules for those.
/// `exportDrill` writes the drill files into DIRECTORY with Board::exportDrill,
/// named after the board file, its settings a fresh drill job's (see
/// board::DrillOptions) but in millimetres unless `--units in`; `--report`
/// adds the drill report, at `--report-path` when given.  Vias without a drill
/// take their net class's from the project.
/// `exportBom` and `exportPlacement` write the bill of materials and the
/// placement (pick-and-place) file into DIRECTORY with Board::exportBom and
/// Board::exportPlacement, laid out as the vendor's assembly profile says
/// (docs/Assembly Profile Format.md): `--profile` takes a profile's name, looked
/// up as board::AssemblyProfile::named() does, or a path to one (any name
/// ending `.json` or holding a directory).  The files are named after the board
/// file, its footprints' text under `--variant`.
/// `exportStep` writes the board as a STEP model with Board::exportStep, its
/// settings a fresh 3D export job's (see board::StepOptions) as `kicad-cli pcb
/// export step` names them, gzipped when OUTPUT ends in .stpz.  Its parts take
/// their materials from the stylesheet's `3d` section (`--stylesheet`, else the
/// library's defaults), where the mask, silkscreen, finish and solder
/// thicknesses can also be set.  Unlike `kicad-cli`, it exports by default the
/// tracks, pads, zones, inner copper, silkscreen, solder mask, exposed copper's surface
/// finish and solder on the paste openings (the last two this library's
/// additions), each via cut through the board and filled, as is each via in a
/// pad (thermal vias in an exposed pad, plated over: this library's addition);
/// `--no-tracks`, `--no-pads`, `--no-zones`, `--no-inner-copper`, `--no-silkscreen`,
/// `--no-soldermask`, `--no-finish`, `--no-solder`, `--no-cut-vias-in-body`
/// and `--no-fill-all-vias` leave each out.  `--solder-through-hole` adds solder on plated
/// through-hole pads, on the side of the board opposite their component, where
/// a wave or hand-soldered joint forms (StepOptions::solderThroughHole): on each
/// such pad of a footprint with the `through_hole` attribute, and on those of a
/// footprint with the `smd` attribute that share no number with its
/// surface-mount pads (not thermal vias), a washer as thick as the stencil,
/// marking the joint.  Each part's touching bodies are united, the copper
/// one `Copper` part with a solid for each connected piece, unless
/// `--no-fuse-shapes`; `--fuse-shapes`, KiCad's switch, asks for what is
/// already the default here.  `--net-filter` takes comma-separated wildcard
/// patterns; `--user-origin` a point such as `25x40mm` (millimetres without a
/// unit).  It exports the zone fills stored in the file, or with
/// `--refill-zones` refills them first as `exportPdf` does.  The custom rules
/// beside the board set the mask's and paste's openings as for `exportGerbers`.
/// Footprints'
/// STEP models are copied in unless `--no-components` or `--board-only`;
/// `--component-filter` takes wildcard patterns of references separated by
/// commas or spaces.  As with `kicad-cli`, a VRML model is replaced by the
/// STEP file beside it only with `--subst-models`.  Model paths are expanded
/// with KiCad's configured path variables (as `check` finds them), the
/// project's directory as `KIPRJMOD`, and each `--var`, which wins; a
/// relative one is also looked for in its footprint's library, found through
/// `--fp-lib-table`, else the settings directory's table, and the project's.
/// Models that cannot be used are left out with a warning on standard error,
/// one for each footprint, as `check` lists what it finds: the board's
/// file name, `warning`, the footprint's position to 0.01 mm, its reference,
/// the model and why (`board.kicad_pcb: warning: (21.00, 8.00) R1: the 3D
/// model X.wrl was not found`), the label yellow on a terminal unless NO_COLOR
/// is set or TERM is "dumb".  A footprint naming no model at all is listed the
/// same way (`R1: the footprint L:R has no 3D model`).
/// `exportGltf` writes the same model as glTF 2.0 with Board::exportGltf,
/// binary for `.glb` and JSON for `.gltf`: each part a mesh, its curves
/// divided to within `--max-error` millimetres (0.001 unless given), with the
/// stylesheet's materials, and each footprint's STEP models meshed alike, with
/// their files' colours.  It takes exportStep's options and defaults, footprint
/// models' included, and warns of the models it leaves out as exportStep does,
/// and of what in a model's file cannot be meshed.  `--estimate-materials`
/// gives the models' surfaces the materials their colours suggest (tinned
/// leads, gold contacts, moulded bodies: metals metallic, each as rough as it
/// is likely to be, plastics stippled and metals grained), and takes a light
/// grey or white body folded from a sheet 0.4 mm thick or less for sheet metal
/// (a shield, a jack's shell), as their files name none (Board::gltfData()).
/// The board's materials have the stylesheet's surfaces, by default each
/// subtle.  The solder paste is shown melted (GltfOptions::meltSolder): each
/// deposit the shape its molten solder takes on its pad, climbing the leads
/// standing in it (the models' metal-coloured faces and sheet metal), to
/// within `--solder-max-error` millimetres (0.005 unless given), as the
/// stylesheet's `3d.reflow` says it melts; paste that would bridge two pieces
/// of metal, or that it cannot melt, is left as printed with a warning.  With
/// `--solder-through-hole` each through-hole pad's washer is melted too: the
/// solder fills the barrel round the pin standing in the hole and makes a
/// fillet from the pad's edge up the part of the pin that pokes through, or
/// with no pin fills the barrel and domes over the pad; it holds the barrel's
/// gap round the pin and a fillet as wide as the pad's ring
/// (docs/SolderReflow.md, §11), and any paste on that side of the pad.  A pin
/// that ends inside its hole, crosses its edge or runs off its pad, or metal
/// joining another pad's, keeps its washer, with a warning.
/// `--no-melt-solder` leaves all of it as printed.  The images it makes from
/// the materials' numbers (surfaces' roughness and bumps) are kept for later
/// runs in `--image-cache`'s directory, else in `Textures` in this library's
/// user storage directory
/// (LibraryManager::storageDirectory(): `~/Library/Application Support/libqicad`
/// on macOS, `%LOCALAPPDATA%\libqicad` on Windows, `$XDG_DATA_HOME/libqicad`
/// (else `~/.local/share/libqicad`) on Linux).
/// `--stylesheet` draws in the styles of a stylesheet file (see
/// Stylesheet.hpp) instead: its pages, layer groups, colours and drawing
/// settings.  Zones it asks to be refilled are refilled as `--refill-zones`
/// refills them, and it is read leniently under `--lenient`.
/// `--net-colours` fills each part on a net, vias included, in that net's
/// colour from the project's `net_colors`, else in its net class's
/// `pcb_color`; a fully transparent colour counts as none (this tool's
/// convention).  The project is FILE.kicad_pro, or the board's namesake
/// beside it.  A net colour wins over a layer colour.
/// A line is drawn for each connection a board's nets still lack, as `check`
/// finds them, unless `--no-rats-nest` or the stylesheet leaves them out.
///
/// `check` checks each file as what it is, and writes what it finds to standard
/// output.  It changes nothing.
///  * A schematic has its electrical rules checked, and a board its design rules.
///  * A symbol library (a file, a directory or one file of such a directory) has
///    each of its symbols checked as KiCad's Symbol Checker does, or with
///    `--symbol` only those named.
///  * A footprint, or each one of a footprint library, is checked as KiCad's
///    Footprint Checker does.
///  * A project has all four: its schematics, its board (its namesake), the
///    symbols its sheets use, and the footprints on its board and those its
///    symbols name that are not on it yet.  One without a schematic or a board
///    has the other checked.  It gets one report of every issue: errors first,
///    wherever they are, then warnings, then one summary.
/// The kind is told by the file's suffix, or for a directory with another by what
/// is in it.  An option that none of the files use is refused.
///
/// Its exit status is 0 if there are no errors, 1 if there are any, and 2 if any
/// file could not be read or checked; the others still are.  Warnings, ignored
/// and excluded violations do not make it fail.
///
/// `--json` writes whole reports instead: for one file its own, and for several
/// `{"files": [...]}`, libraries last, without those that could not be checked.
/// A board's is drc::encode()'s with its path as `board`; a schematic's is
/// erc::encode()'s with the path of the first top-level sheet as `schematic`; a
/// library's or footprint's is `{"file": PATH, "symbols": [...]}` or
/// `"footprints"`, each as symbolChecker::encode() or footprintChecker::encode()
/// gives it, with its `name`.  A project's has its path as `project`; `complete`,
/// false if anything could not be checked; `totals`; what was `checked` (the
/// `schematic` and `board`, and how many `symbols` and `footprints`); and all its
/// `issues` in one list, errors first, each with the `file` and the kind of thing
/// it was `found_in` (`schematic`, `board`, `symbol` or `footprint`), its `check`,
/// `severity` and `description`, and what else the report it is from gives; the
/// name of a `symbol` or `footprint`, with the `references` of those on the board;
/// then the checks `skipped`, and `warnings` met in checking.  `--rpt` writes one
/// schematic's or board's as a report file in the text form KiCad writes one (see
/// erc::reportFile() and drc::reportFile()), and `--rpt-json` one schematic's in
/// its JSON form (erc::reportJson()), each created at the local time, listing the
/// checks the rules ignore; with `--all`, excluded violations too, and for a board
/// ignored ones.  A schematic's is positioned in `--units`, millimetres unless
/// asked.
///
/// On a terminal, errors are labelled in red and warnings in yellow.  Net names are bold,
/// on their colour from the project if they have one, and layer names bold, on the colour
/// the default stylesheet draws them in, each as near as the terminal can show it (by
/// COLORTERM and TERM), in black or white as reads better.  `--colour`
/// says when: `auto`, the default, if standard output is a terminal, NO_COLOR is unset
/// or empty and TERM is not "dumb"; `always`, whatever those say; or `never`.
///
/// Of a board, it lists errors first, then a summary saying how many of each there are and how
/// many checks ran, as not all are implemented yet.  Violations of one check between
/// the same nets are grouped, even just the one: a line with the file's name, the check
/// and the nets, less the path they share, and then an indented line for each, by layer
/// in the board's order and then by x and y, and a blank line after them.  Each gives its
/// position to 0.01 mm, padded for
/// any position on the board to line up, and its items by the last component of their
/// nets, in the order of the nets above, then its layer, by the name the board's layer
/// table gives it to show, F.Silkscreen for F.SilkS, say.  Text is quoted as it is
/// drawn, its variables expanded, up to the end of its first line and twenty characters,
/// with `...` if that leaves some out.  A clearance adds two lines
/// under that, its figures, to two places or as many more as tell them apart, and what
/// required it.  It
/// checks under the project (FILE.kicad_pro, else the board's namesake beside it, if
/// there is one) and the custom rules (FILE.kicad_dru, else the board's namesake).
/// It measures the zone fills stored in the file, as KiCad's own check does, so the
/// results compare with KiCad's; with `--refill-zones` it fills every zone first,
/// and says so, as those results do not.  Violations at ignore severity, excluded
/// ones and checks that did not run are only counted, unless `--all` lists them too.
///
/// `--kicad-quirk NAME` reproduces one of KiCad's defects that the check otherwise
/// does not, so that its results compare with KiCad's (see drc::KiCadQuirk);
/// `--kicad-quirks` reproduces all of them.  Their names: `courtyard-inset`.
///
/// Of a schematic, it checks the project's top-level sheets and those
/// below them, the annotation checks included, under the project: the one
/// `--project` names, else SCHEMATIC's
/// namesake beside it, else the one there that has it as a top-level sheet, if there
/// is one; without any, it checks SCHEMATIC and the sheets below it.  It lists by sheet
/// in page order, errors then warnings, a line each with the file's name, its label,
/// its position to 0.01 mm, the sheet's path and the violation (erc::describe());
/// then a summary as a board's.  `--all` lists ignored and excluded violations, and
/// the checks that could not run, too.
///
/// Of symbols and footprints, it lists what KiCad 10's checkers find, unless
/// `--kicad 11`: a line each with the file's name, its label, the symbol or
/// footprint and what is wrong, a footprint's with its position to 0.01 mm; then a
/// summary of all the symbols, and one of all the footprints.  Nothing the Symbol
/// Checker finds is an error.  `--grid` is the Symbol Editor's horizontal grid in
/// millimetres, which no file holds: 1.27 unless given.  `--mask-expansion` is the
/// board setting for pads with none of their own, which only KiCad 11's checker
/// looks at: the project's board's, or 0 for a library's footprints, unless given.
/// A project's symbols are checked as its sheets hold them, each different
/// definition once.  The footprints on its board are checked as they are there,
/// those on the back as seen from the front, and those of one library footprint in
/// which the same is found are listed together with their references
/// (`Lib:R_0603 (R1, R2, R3 and 5 more)`); a missing courtyard is a warning there.
/// Those not on it yet are checked as their libraries have them, and not at all
/// with `--no-libraries`.
///
/// For a schematic it compares each placed symbol's embedded definition with its library's
/// (lib_symbol_issues, lib_symbol_mismatch) and checks its variants' symbol
/// overrides (variant_symbol_invalid, variant_symbol_incompatible), finding
/// the libraries through the global symbol library table (`--sym-lib-table`,
/// else `sym-lib-table` in KiCad's settings directory: KICAD_CONFIG_HOME/10.0,
/// else the platform's) and the project's (`sym-lib-table` beside the
/// project).  It looks footprints up likewise (footprint_link_issues,
/// pin_map_bad_pad, pin_map_unmapped_pin) through `--fp-lib-table`, else the
/// settings directory's `fp-lib-table`, and the project's.  Their paths expand
/// KiCad's path variables (the process environment, `kicad_common.json` and the
/// stock defaults, libraryPaths::pathVariables(), historical names falling back
/// on current ones), then the project's text variables, then each `--var`;
/// KIPRJMOD is the project's directory.
/// `--no-libraries` reads no table, and so does not run those checks.
///
/// `annotate` gives a reference to each symbol without a number in the hierarchy
/// with SCHEMATIC as its root, and in those of the project's other top-level
/// sheets, with Schematic::annotate(), and writes the schematic files that change
/// in place, as KiCad saves them: the top-level sheets', their sheets', and the
/// project's, which keeps the references given.  The project is as for `check` of a schematic.
/// Each schematic is written in the newest format of the KiCad major version its
/// own is in, so that an edit does not take it to a newer one: one in KiCad 10's
/// format is written in it, with a warning that it is out of date and `upgrade`
/// is recommended, and one in a newer format than KiCad 10's in the current one
/// (with a warning if that converts it).  One in an older format than KiCad 10's
/// is not written, and the run fails: `upgrade` it first.  The project file keeps
/// its schemas' versions.  `--dry-run` writes nothing.  `--sheet` looks at one sheet and those below it,
/// or with `--no-recurse` it alone, by its path as `check` writes it (`/Power/`;
/// `/Logic/Power/` when the project has several top-level sheets, Logic one) or its
/// instance path.  `--reset` numbers again the symbols that have a number,
/// keeping together the units that share a reference unless `--regroup`.
/// Symbols are numbered by page, then left to right (`--sort x`) or top to bottom
/// (`--sort y`), from the first free number after N (`--after`), or after the
/// page number times 100 or 1000 (N can be negative, but a symbol whose turn comes
/// below 0 is left without a number); `--no-reuse` gives no number given before that
/// no symbol has now.  Without these options the project's settings count.
/// `--clear` takes the number from every reference instead, leaving `R?`.
/// It writes to standard output a line for each reference changed, one for each
/// problem the annotation check then finds, and a summary.  Its exit status is
/// as `check`'s, 1 when that check finds errors (the files are still written).
///
/// `renumberPages` gives each sheet of the project its own page number, with
/// Schematic::renumberPages(), and writes the schematic files that change in
/// place.  The project, its files, the formats they are written in and
/// `--dry-run` are as for `annotate`.  KiCad
/// finds these numbers whenever it loads a schematic with missing or repeated
/// ones, as plots, `check` and netlists here do, and only its editor saves them.
/// Other page numbers are left alone, so a second run changes nothing.
/// It writes to standard output a line for each number changed and a summary,
/// and its exit status is 0, or 2 when it could not be done.
///
/// `modifyItems` changes the fields and attributes of the items PREDICATE
/// chooses, or replaces placed symbols and footprints, as TRANSFORM says, with
/// Schematic::modifyItems() or Board::modifyItems(), and writes the files that
/// change in place, each in the format `annotate` would write it in (a board in
/// that of the KiCad version it is in).  Every top-level item is looked at:
/// `@type` tells them apart, and an item whose type lacks an attribute the
/// predicate reads is not chosen.  PREDICATE and TRANSFORM are in the text forms
/// `QiCad/Schematic/ItemModification.hpp` and `QiCad/Board/ItemModification.hpp`
/// describe:
///
///       qicad modifyItems '$(Value) == "100nF" && $(Reference) ~~ "C.*" && $(Reference) != "C12"'
///           '[Value = "1µF", Modification Count = 1 if $(Modification Count) == "" else number($(Modification Count)) + 1]' power.kicad_sch
///       qicad modifyItems '@symbol == "Device:C"' '[@symbol = "Device:C_Small", Footprint = null]' power.kicad_sch
///       qicad modifyItems '@type == "Wire" && @net == "GND"' '@lineWidth = 0.3' power.kicad_sch
///       qicad modifyItems '@footprint ~~ "Resistor_SMD:R_0603.*" && $(Reference) ~~ "R.*"'
///           '[@footprint = "Resistor_SMD:R_0402_1005Metric", @locked = true]' board.kicad_pcb
///       qicad modifyItems '@type == "Segment" && @netClass == "Power"' '@lineWidth = 0.5' board.kicad_pcb
///
/// (each one command line).  A shell expands `$(...)` and `$$` between double quotes,
/// so PREDICATE and TRANSFORM are best put between single ones, and their
/// strings between double.  The files are all schematics (or projects) or all
/// boards.
///
/// The items of a schematic looked at are those on each SCHEMATIC; with
/// `--recursive`, and those on the sheets below it; with `--whole-project`, all
/// those of its project, which can then be named by its PROJECT.kicad_pro
/// instead.  An item is looked at on every use of its sheet, with the text
/// variables that use shows, so each SCHEMATIC is read as a sheet of its
/// project: that whose file, or a top-level sheet's, it is (as for `annotate`);
/// else, for a sheet below those, the project in the nearest directory, from
/// its own up, that has any whose hierarchy has it; else by itself, with a
/// warning.  A replacing symbol is found in the symbol libraries, as for `check`:
/// those of the project's table and the global one (`--sym-lib-table FILE` for
/// another), their URIs expanded with `--var` as there.
///
/// Each board is read with its project (`--project FILE`, else its namesake
/// beside it, if there is one), whose text variables and net classes its items
/// read.  A replacing footprint is found in the footprint libraries, as for
/// `exportStep`: those of the project's table and the global one
/// (`--fp-lib-table FILE` for another), their URIs expanded with `--var`.
///
/// Every file is read and changed before any is written, and none is if any
/// cannot be; `--dry-run` writes nothing.  It writes to standard output a line
/// for each field and attribute changed and a summary, and its exit status is
/// 0, or 2 when it could not be done.
///
/// Each takes a project or schematic (every top-level sheet of its project, and
/// every sheet below them), a board, or both, in either order: the project or
/// schematic named, else the board's namesake project, else its namesake
/// schematic, read as for `modifyItems`; the board named, else the project's
/// namesake board (the schematic's, with no project).
///
/// `updateBoard` updates the board from its schematic (Update PCB from
/// Schematic, with Board::updateFromSchematic()).  Footprints added or replaced come from the footprint
/// libraries, as for `modifyItems`.  The options are those of KiCad's dialog,
/// each starting as it does: `--relink` matches footprints to symbols by
/// reference, `--keep-footprints` keeps footprints whose assignment changed,
/// `--delete-unused` deletes footprints with no symbol, `--override-locks`
/// lets locked footprints be replaced and deleted, `--group` puts footprints in
/// their symbols' groups, `--keep-fields` leaves fields but Reference and Value
/// alone, and `--remove-extra-fields` removes the fields symbols lack.
/// `--variant NAME` takes the schematic's fields in that variant.
///
/// `updateSchematic` updates the schematic from the board (Update Schematic from
/// PCB, with Schematic::updateFromBoard()).  Everything is updated unless an option
/// says not: `--no-references`, `--no-values`, `--no-footprints`,
/// `--no-attributes`, `--no-other-fields` and `--no-net-names`, and net changes
/// are explained by swapping units and pins where they can be unless
/// `--no-unit-swaps` or `--no-pin-swaps`; pins are swapped only with
/// `--allow-pin-swaps`, as KiCad's own setting defaults to forbidding it.
/// `--relink` matches by reference, leaving references alone, then relinks the
/// board, writing it too.
///
/// Both write the files that change in place, as `modifyItems` does, and nothing
/// with `--dry-run`.  They write to standard output a line for each warning, as
/// `check` does (`board.kicad_pcb: warning: (21.00, 8.00) R1: ...`, at the
/// position of the footprint with the reference it is about, if one has it),
/// before it a line for each change with `--verbose`, and a summary, and their exit status is 0, or 2 when it could
/// not be done.
///
/// `boardSetting` and `schematicSetting` list, read and change the settings of
/// a board or schematic, with Board::settings() and Schematic::settings(): those
/// its own file holds (`setup.pad_to_mask_clearance`, `paper`,
/// `title_block.rev`) and those of its project it reads
/// (`board.design_settings.rules.min_clearance`, `schematic.connection_grid_size`,
/// `erc.rule_severities.pin_not_connected`, `text_variables.VERSION`), each
/// named by its path in the file holding it, as `QiCad/Settings.hpp` describes.
/// A layer, stackup layer, property, net class or other entry of a list is
/// named by its own name, dots and spaces and all (`layers.F.Cu.type`,
/// `setup.stackup.layers.dielectric 1.epsilon_r`, `property.REV`,
/// `net_settings.classes.Power.clearance`); a further section of a dielectric by
/// its number from 1 (`setup.stackup.layers.dielectric 1.sections.1.thickness`);
/// and a member of `pcbplotparams`, which is kept rather than interpreted, by its
/// keyword (`setup.pcbplotparams.outputdirectory`).
///
///       qicad boardSetting ls board.kicad_pcb
///       qicad boardSetting ls board.kicad_pcb board.design_settings.rules
///       qicad boardSetting get board.kicad_pcb setup.pad_to_mask_clearance
///       qicad boardSetting set board.kicad_pcb board.design_settings.rules.min_clearance 0.15
///       qicad boardSetting set board.kicad_pcb layers.In1.Cu.type power
///       qicad boardSetting set board.kicad_pcb "setup.stackup.layers.dielectric 1.material" FR408
///       qicad schematicSetting set power.kicad_sch title_block.rev B
///       qicad schematicSetting unset power.kicad_sch schematic.connection_grid_size
///
/// A board's project is `--project FILE`, else its namesake beside it; a
/// schematic's is found as for `modifyItems`, so a sheet below the top-level
/// ones has its project's settings.  Without one, the project's settings
/// have their defaults and cannot be changed.
/// `ls` lists the settings at one level, every one known and every one stored:
/// the top, or with NAME (`/` for the top) the group so named, or the setting.
/// It gives one a line, by its name at that level: a setting's value and its
/// unit, or its default followed by `(default)`, or `(unset)`; and for a group
/// below, how many settings it holds.  `--recursive` lists, by their whole
/// names, every setting at or below the level instead; `--set` only those
/// stored; `--long` adds for each setting a line saying which file holds it,
/// its type and what it does.  `get` writes the value, else the default, alone
/// (a string as it is, anything else as JSON), and its exit status is 1 when
/// there is neither.  `set` gives a setting VALUE: `true` or `false` (or `yes`
/// or `no`), a number (in the setting's unit), text, `X,Y` for a point, or JSON
/// for a list or group; `unset` removes it, so its default is in effect.  Each
/// changes the file holding the setting, and writes it in place unless
/// `--dry-run`: the project keeping its schemas' versions, and the board or
/// schematic in the format of its KiCad version as `modifyItems` writes
/// it.  Only the forms holding settings are read from a board or schematic
/// (Board::readSettings()), and only the one changed is written into it, the
/// rest of the file left as it is (Board::writeSettings()); unless that would be
/// in another format version than the rest, when it is all read and written.  It says
/// what changed, as `FILE: NAME: BEFORE -> AFTER`.  What follows
/// NAME is VALUE, whatever it looks like (`-5`, `-r`, `--long`); options go
/// before it or after.  A `--` before that ends the options.  The exit status is
/// 0, or 2 when it could not be done.
///
/// `interact` takes over the terminal for a menu of the settings (see
/// SettingsMenu.hpp), level by level as `ls` lists them, in columns of name,
/// type and value, with what each is below.  Return opens a group, or changes a
/// setting in its place: a yes/no is turned over, one of a few values (a layer's
/// type, a rule's severity) chosen from a list below it, a colour picked on a
/// screen of RGB or HSL and opacity sliders, and any other typed where its value is, `e`
/// typing one for any.  Esc goes back up a level; Right and Left unfold and
/// fold a group in place.  A list or map has an Add row at its top, and each
/// entry a Delete row in its own menu (or `d`).  `/` finds settings by words of
/// their names, `u` unsets one, `z` and `y` undo and redo, `s` saves as `set`
/// writes, and `q` quits, asking whether to save any changes.  `*` marks what
/// changed since saved.  Its exit status is 0, or 2 when there is no terminal.
///
/// `assignFootprints` takes over the terminal for a list of the components of
/// the project (see FootprintAssigner.hpp), those that go on the board, in
/// rows of those alike: of one symbol, with the same fields, each row saying
/// what tells it from the others of its symbol.  The rows are in sections by
/// their references' letters (IEEE 315-1975's class letters, and
/// others in common use: Capacitors, Capacitor networks, Resistors), folded at first:
/// Right unfolds one and Left folds it, and Return shows it alone.  `g` groups rows, Space
/// marking them and Return joining them (`g` on a grouped row takes it apart
/// again), and `s` splits a row's components off, `c` into a new row and `m`
/// into another.  `w` saves the footprints given since last saved, setting each
/// component's Footprint field on every unit as `modifyItems` would (so a
/// sheet used more than once cannot have its uses given different ones), and
/// writing the files that changes as it writes them; `q` asks first whether to
/// save any not saved.  What is logged meanwhile is logged on quitting.
/// Return on a row opens the footprint picker: the footprint
/// libraries, as `check` finds them (`--fp-lib-table` and `--var` as for it), in
/// a column, `All` first then by name, beside the footprints of the one
/// chosen.  The arrows, PageUp, PageDown, Home and End choose, and Return
/// gives the footprint to the row's components.  `q` quits.  A schematic is taken with its project as
/// `modifyItems` finds it.  Its exit status is 0, or
/// 2 when the schematic cannot be read or there is no terminal.
///
/// `installLibrary` fetches the library, or collection of libraries (symbol,
/// footprint and 3D model `.3dshapes` libraries), at URL and
/// installs it with LibraryManager::install: an archive over http, https or ftp
/// (zip, 7z, tar, gz, bz2, xz, lz, zst), or a `.git` repository over http, https
/// or ssh.  It goes in DIRECTORY, else in libqicad's directory for the user
/// (LibraryManager::storageDirectory()) under the name the URL gives it
/// (LibraryManager::installationName()).  When a clone must authenticate, SSH
/// tries the agent's keys, then asks on the terminal for a key file and its
/// passphrase; HTTP asks for a user name and password (or token).  A server
/// whose identity cannot be verified (an SSH host not in `~/.ssh/known_hosts`)
/// is gone on with only if the terminal says so.  Without a terminal, nothing
/// is asked.  When standard error is a terminal, a clone shows its progress as
/// git does (`Cloning into`, the server's `remote:` text, `Receiving objects`,
/// `Resolving deltas` and, when it takes a while, `Updating files`), and a
/// download a progress bar.  The libraries installed are printed, a line each.
/// `exportStep` and `exportGltf` look in installed 3D model libraries for a
/// footprint's model `.../NAME.3dshapes/FILE` found nowhere else.
///
/// `filterSymbols` prints the library symbols PREDICATE chooses, `LIBRARY:NAME`
/// a line each, in library order and then name order (SymbolLibrary::filterAll).
/// PREDICATE is of the language of library symbols (SymbolLibrary/Filter.hpp),
/// the expression language of `modifyItems` with `@library`, `@name`,
/// `@symbol`, `@extends`, `@power`, `@pinCount`, `@pinNames`, `@pinNumbers`
/// and `pinName(N)`:
///
///       qicad filterSymbols '@library == "Device" && @pinCount == 2'
///       qicad filterSymbols '$(Value) ~~ "LM3.*" && contains(@pinNames, "V+")'
///
/// Without LIBRARY or DIRECTORY it searches the libraries LibraryManager finds
/// in its default search paths, through the symbol index for them
/// (SymbolLibrary::defaultSymbolIndexPath()), which it writes first when there
/// is none or it is out of date.  Given libraries (`.kicad_sym` files and
/// `.kicad_symdir` directories) or directories to look in for them, it
/// searches those, reading them, unless `--index` names an index to keep for
/// them.  `--no-index` reads the libraries in either case.  `--paths` follows
/// each with its library's path, after a tab; `--json` prints instead an array
/// of `{"library", "name", "path"}` objects.  Its exit status is 0 when it
/// finds any, 1 when it finds none, and 2 when PREDICATE is not of the
/// language or cannot be worked out on a symbol (named in the message).
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/DesignBlockLibrary/Members.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintChecker.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/SymbolChecker.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/Stylesheet.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/Worksheet.hpp"

#include "Detail/Copper.hpp"
#include "Detail/LibraryManager.hpp"
#include "Detail/Logger.hpp"
#include "FootprintAssigner.hpp"
#include "QiCad/Schematic/Netlist.hpp"
#include "SettingsMenu.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");
    const Logger zonesLogger("zones");
    const Logger exportLogger("export");
    const Logger drcLogger("drc");
    const Logger ercLogger("erc");
    const Logger checkLogger("check");
    const Logger timingLogger("timing");

    /// Whether to say more (`--verbose`): what the library logs for debugging, the
    /// checks that did not run, and each change `updateBoard` and
    /// `updateSchematic` make.
    bool verbose = false;

    /// Whether to report how long each stage takes (`--timing`).
    bool reportTimings = false;

    /// Times a stage from its construction until it stops, at the latest when
    /// it is destroyed, and then reports the stage under `--timing`.
    class StageTimer {
    public:
        explicit StageTimer(std::string stage) : _stage(std::move(stage)) {}
        StageTimer(const StageTimer&) = delete;
        StageTimer& operator=(const StageTimer&) = delete;
        ~StageTimer() { stop(); }

        /// Ends the stage, if it has not ended, and reports it.
        void stop() {
            if (_stopped) {
                return;
            }
            _stopped = true;
            if (reportTimings) {
                const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - _start;
                timingLogger.info("{:10.1f} ms  {}", elapsed.count(), _stage);
            }
        }

    private:
        std::string _stage;
        std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
        bool _stopped = false;
    };

    /// `run()`'s result, the time it took reported as `stage`.
    template <class Run>
    decltype(auto) timed(std::string stage, Run&& run) {
        const StageTimer timer(std::move(stage));
        return std::forward<Run>(run)();
    }

    /// Logs `error`, about `file`, from `logger`.
    void logError(const Logger& logger, const fs::path& file, const qicad::Error& error) {
        // File-level errors already name the file in their message.
        const std::string name = file.string();
        if (error.message.find(name) == std::string::npos) {
            logger.error("{}: {}: {}", name, qicad::to_string(error.code), error.message);
        } else {
            logger.error("{}: {}", qicad::to_string(error.code), error.message);
        }
    }

    /// What follows "OK" when `problems` problems were skipped.
    std::string skipped(std::size_t problems) {
        return problems == 0 ? std::string() : std::format(" ({} problem(s) skipped)", problems);
    }

    /// An option of a command.
    struct CommandOption {
        std::string_view option;
        std::string_view value;  ///< What its value is, or empty if it takes none.
        std::string_view help;   ///< What it does, in lines.
    };

    /// How a command is used.
    struct CommandHelp {
        std::string_view command;
        std::string_view summary;                ///< What it does, for the list of commands; empty to leave it out.
        std::vector<std::string_view> operands;  ///< What it takes after its options, for each way to use it.
        std::vector<CommandOption> options;
    };

    /// Every command, in alphabetical order, each with its options in theirs.
    const std::vector<CommandHelp>& commandHelps() {
        static const std::vector<CommandHelp> helps = [] {
            // Options that mean the same in several commands.
            constexpr CommandOption project{"--project", "FILE", "Use this project, not the one found for the file"};
            constexpr CommandOption stylesheet{"--stylesheet", "FILE", "Draw in the styles of this stylesheet (JSON)"};
            constexpr CommandOption refill{"--refill-zones", "", "Fill the zones again first, not use the fills in the file"};
            constexpr CommandOption footprintTable{"--fp-lib-table", "FILE", "Find footprints through this table, not KiCad's global one"};
            constexpr CommandOption variable{"--var", "NAME=VALUE", "Set a path variable, as used in library and model paths"};
            constexpr CommandOption variant{"--variant", "NAME", "Use this variant of the design"};
            constexpr CommandOption netColours{"--net-colours", "", "Draw each net in its colour from the project"};
            constexpr CommandOption noRatsNest{"--no-rats-nest", "", "Leave out the lines between copper not yet connected"};
            constexpr CommandOption page{"--page", "N", "Draw this page, counting from 0 (default 0)"};
            constexpr CommandOption profile{"--profile", "NAME|FILE.json", "Lay the file out for this assembly service (required)"};

            const std::vector<CommandOption> modelOptions = {
                project,
                refill,
                {"--stylesheet", "FILE", "Take materials and thicknesses from this stylesheet (JSON)"},
                footprintTable,
                variable,
                variant,
                {"--board-only", "", "Leave out every footprint's 3D model"},
                {"--component-filter", "LIST", "Include the models of only these references (wildcards)"},
                {"--drill-origin", "", "Put the origin at the board's drill/place origin"},
                {"--fuse-shapes", "", "Unite each part's touching bodies (the default)"},
                {"--grid-origin", "", "Put the origin at the board's grid origin"},
                {"--net-filter", "LIST", "Include the copper of only these nets (wildcards)"},
                {"--no-board-body", "", "Leave out the board's dielectrics"},
                {"--no-components", "", "Leave out footprints' 3D models"},
                {"--no-cut-vias-in-body", "", "Do not drill vias through the board's body"},
                {"--no-dnp", "", "Leave out the models of footprints not populated"},
                {"--no-extra-pad-thickness", "", "Do not raise outer pads slightly above the copper"},
                {"--no-fill-all-vias", "", "Leave vias open unless the board fills them"},
                {"--no-finish", "", "Leave out the surface finish on exposed copper"},
                {"--no-fuse-shapes", "", "Keep each part's touching bodies separate"},
                {"--no-inner-copper", "", "Leave out the inner copper layers"},
                {"--no-pads", "", "Leave out pads"},
                {"--no-silkscreen", "", "Leave out the silkscreen"},
                {"--no-solder", "", "Leave out the solder paste"},
                {"--no-soldermask", "", "Leave out the solder mask"},
                {"--no-tracks", "", "Leave out tracks and vias"},
                {"--no-unspecified", "", "Leave out the models of footprints neither SMD nor through-hole"},
                {"--no-zones", "", "Leave out zones"},
                {"--solder-through-hole", "", "Add solder to plated through-hole pads"},
                {"--subst-models", "", "Use the STEP file beside a VRML model in its place"},
                {"--user-origin", "XxY[mm|in]", "Put the origin at this point (default 0x0mm)"},
            };
            std::vector<CommandOption> gltfOptions = modelOptions;
            gltfOptions.insert(gltfOptions.end(), {
                {"--estimate-materials", "", "Guess the models' materials from their colours"},
                {"--image-cache", "DIRECTORY", "Keep the surface textures it makes here, for later runs"},
                {"--max-error", "MM", "How far triangles may stray from curves (default 0.001)"},
                {"--no-melt-solder", "", "Show solder as printed, not melted"},
                {"--solder-max-error", "MM", "As --max-error, for melted solder (default 0.005)"},
            });
            const std::vector<CommandOption> settingOptions = {
                project,
                {"--long", "", "Say which file holds each setting, its type and meaning (ls)"},
                {"--recursive", "", "List the settings at every level below (ls)"},
                {"--set", "", "List only the settings that are stored (ls)"},
            };

            std::vector<CommandHelp> out = {
                {"annotate",
                 "Number a schematic's symbols, or clear their numbers",
                 {"PROJECT.kicad_pro|SCHEMATIC.kicad_sch"},
                 {project,
                  {"--after", "N", "Number from the first free number after N"},
                  {"--clear", "", "Take the numbers away instead, leaving R?"},
                  {"--no-recurse", "", "With --sheet, leave out the sheets below it"},
                  {"--no-reuse", "", "Do not give a number used before, even if it is free now"},
                  {"--numbering", "METHOD", "Start from first-free, or the page number times 100 or 1000:\nfirst-free, sheet-x100 or sheet-x1000"},
                  {"--regroup", "", "With --reset, choose afresh which units share a package"},
                  {"--reset", "", "Number again the symbols that already have a number"},
                  {"--reuse", "", "Give numbers used before that are free now"},
                  {"--sheet", "PATH", "Number only this sheet and those below it, such as /Power/"},
                  {"--sort", "x|y", "Number left to right (x) or top to bottom (y)"}}},
                {"assignFootprints",
                 "Choose components' footprints, in the terminal",
                 {"PROJECT.kicad_pro|SCHEMATIC.kicad_sch"},
                 {footprintTable, variable}},
                {"boardSetting",
                 "List, read or change a board's settings",
                 {"ls BOARD.kicad_pcb [NAME]", "get BOARD.kicad_pcb NAME", "set BOARD.kicad_pcb NAME VALUE", "unset BOARD.kicad_pcb NAME",
                  "interact BOARD.kicad_pcb"},
                 settingOptions},
                {"check",
                 "Check schematics, boards, libraries and projects against their rules",
                 {"PROJECT.kicad_pro|SCHEMATIC.kicad_sch|BOARD.kicad_pcb...", "LIBRARY.kicad_sym|LIBRARY.kicad_symdir|LIBRARY.pretty|FOOTPRINT.kicad_mod..."},
                 {{"--all", "", "List ignored and excluded violations, and checks that did not run"},
                  {"--colour", "WHEN", "Colour the output: auto, always or never (default auto)"},
                  {"--fp-lib-table", "FILE", "Find footprints through this table, not KiCad's global one\n(schematics, projects)"},
                  {"--grid", "MM", "The symbol editor's grid (default 1.27; symbols, projects)"},
                  {"--json", "", "Write the whole report as JSON"},
                  {"--kicad", "10|11", "Check as this KiCad does (default 10; symbols, footprints,\nprojects)"},
                  {"--kicad-quirk", "NAME", "Reproduce this defect of KiCad's check (boards, projects)"},
                  {"--kicad-quirks", "", "Reproduce all of them (boards, projects)"},
                  {"--mask-expansion", "MM", "The board's solder mask expansion (footprints, projects)"},
                  {"--no-libraries", "", "Do not compare with the libraries (schematics, projects)"},
                  {"--project", "FILE", "Use this project, not the one found for the file\n(schematics, boards)"},
                  {"--refill-zones", "", "Fill the zones again first, not use the fills in the file\n(boards, projects)"},
                  {"--rpt", "", "Write a report file in KiCad's text form (one schematic or board)"},
                  {"--rpt-json", "", "Write a report file in KiCad's JSON form (one schematic)"},
                  {"--rules", "FILE", "Use these custom rules, not those beside the board\n(boards, projects)"},
                  {"--sym-lib-table", "FILE", "Find symbols through this table, not KiCad's global one\n(schematics, projects)"},
                  {"--symbol", "NAME", "Check only this symbol; can be repeated (symbols)"},
                  {"--units", "UNITS", "The units of --rpt and --rpt-json: mm, in or mils (schematics)"},
                  {"--var", "NAME=VALUE", "Set a path variable, as used in library paths\n(schematics, projects)"}}},
                {"downgrade",
                 "Convert files to the formats an older KiCad reads, in place",
                 {"--to VERSION FILE|DIRECTORY..."},
                 {{"--project", "FILE", "The project whose board its design rules' areas are on"},
                  {"--force", "", "Write files whatever is lost, with a warning for each loss"},
                  {"--to", "VERSION", "The KiCad major version to write for: 10 (required)"}}},
                {"exportBom", "Write a board's bill of materials", {"--profile NAME|FILE.json BOARD.kicad_pcb DIRECTORY"}, {project, profile, variant}},
                {"exportDrill",
                 "Write a board's drill files",
                 {"BOARD.kicad_pcb DIRECTORY"},
                 {project,
                  {"--drill-origin", "ORIGIN", "Measure from absolute or plot (default absolute)"},
                  {"--format", "FORMAT", "Write excellon or gerber (default excellon)"},
                  {"--gerber-precision", "5|6", "Decimals of a millimetre, for gerber (default 6)"},
                  {"--minimal-header", "", "Write a minimal header (excellon)"},
                  {"--mirror-y", "", "Mirror the Y axis (excellon)"},
                  {"--oval-format", "FORMAT", "Drill slots by alternate or route (default alternate; excellon)"},
                  {"--report", "", "Also write a drill report"},
                  {"--report-path", "FILE", "Write the drill report here (with --report)"},
                  {"--separate-th", "", "Put plated and non-plated holes in separate files (excellon)"},
                  {"--units", "mm|in", "The files' units (default mm; excellon)"},
                  {"--zeros", "FORMAT", "How to write numbers: decimal, suppressleading,\nsuppresstrailing or keep (default decimal; excellon)"}}},
                {"exportGerbers",
                 "Write a board's Gerber files",
                 {"BOARD.kicad_pcb DIRECTORY"},
                 {project,
                  refill,
                  variant,
                  {"--common-layers", "LIST", "Draw these layers in every file too"},
                  {"--exclude-refdes", "", "Leave out footprints' references"},
                  {"--exclude-value", "", "Leave out footprints' values"},
                  {"--hide-dnp-on-fab", "", "Leave footprints not populated off the fabrication layers"},
                  {"--layers", "LIST", "Write only these layers, such as *.Cu,Edge.Cuts"},
                  {"--no-crossout-dnp-on-fab", "", "Do not cross out footprints not populated on the fabrication layers"},
                  {"--no-job-file", "", "Do not write the Gerber job file"},
                  {"--no-netlist", "", "Leave out the net, pin and component of each object"},
                  {"--no-protel-ext", "", "Name every file .gbr, not .gtl, .gbl and so on"},
                  {"--no-x2", "", "Write attributes as comments, not X2 commands"},
                  {"--precision", "5|6", "Decimals of a millimetre (default 5)"},
                  {"--sketch-pads-on-fab-layers", "", "Draw pads' outlines on the fabrication layers"},
                  {"--subtract-soldermask", "", "Cut the solder mask's openings out of the silkscreen"},
                  {"--use-drill-file-origin", "", "Measure from the board's drill/place origin"}}},
                {"exportGltf", "Write a 3D model of a board as glTF", {"BOARD.kicad_pcb OUTPUT.glb|OUTPUT.gltf"}, gltfOptions},
                {"exportPdf",
                 "Draw a board or schematic as PDF",
                 {"BOARD.kicad_pcb|SCHEMATIC.kicad_sch OUTPUT.pdf"},
                 {project,
                  stylesheet,
                  {"--net-colours", "", "Draw each net in its colour from the project (boards only)"},
                  {"--no-rats-nest", "", "Leave out the lines between copper not yet connected\n(boards only)"},
                  {"--refill-zones", "", "Fill the zones again first, not use the fills in the file\n(boards only)"},
                  {"--kicad-quirk", "NAME", "Reproduce this behaviour of KiCad's drawing (schematics only)"},
                  {"--kicad-quirks", "", "Reproduce all of them (schematics only)"}}},
                {"exportPlacement",
                 "Write a board's pick-and-place file",
                 {"--profile NAME|FILE.json BOARD.kicad_pcb DIRECTORY"},
                 {project, profile, variant}},
                {"exportPng",
                 "Draw a page of a board as PNG",
                 {"BOARD.kicad_pcb OUTPUT.png"},
                 {project, stylesheet, refill, netColours, noRatsNest, page, {"--dpi", "DPI", "Draw at this many dots per inch (default 300)"}}},
                {"exportPs", "Draw a board as PostScript", {"BOARD.kicad_pcb OUTPUT.ps"}, {project, stylesheet, refill, netColours, noRatsNest}},
                {"exportStep", "Write a 3D model of a board as STEP", {"BOARD.kicad_pcb OUTPUT.step|OUTPUT.stpz"}, modelOptions},
                {"exportSvg", "Draw a page of a board as SVG", {"BOARD.kicad_pcb OUTPUT.svg"}, {project, stylesheet, refill, netColours, noRatsNest, page}},
                {"filterSymbols",
                 "List the library symbols that match a condition",
                 {"PREDICATE [LIBRARY.kicad_sym|LIBRARY.kicad_symdir|DIRECTORY]..."},
                 {{"--index", "FILE", "Keep the symbol index here (the libraries named)"},
                  {"--json", "", "Print a JSON array of the symbols found"},
                  {"--no-index", "", "Read the libraries, with no index"},
                  {"--paths", "", "Print each symbol's library path after it"}}},
                {"installLibrary",
                 "Download and install a library",
                 {"URL"},
                 {{"--to", "DIRECTORY", "Install it here, not in qicad's own directory"}}},
                {"modifyItems",
                 "Change the items of schematics or boards that match a condition",
                 {"PREDICATE TRANSFORM SCHEMATIC.kicad_sch...", "PREDICATE TRANSFORM BOARD.kicad_pcb...",
                  "--whole-project PREDICATE TRANSFORM PROJECT.kicad_pro|SCHEMATIC.kicad_sch..."},
                 {{"--fp-lib-table", "FILE", "Find footprints through this table, not KiCad's global one\n(boards)"},
                  {"--project", "FILE", "Use this project, not the one beside the board (boards)"},
                  {"--recursive", "", "Change the sheets below each schematic too"},
                  {"--sym-lib-table", "FILE", "Find symbols through this table, not KiCad's global one\n(schematics)"},
                  variable,
                  {"--whole-project", "", "Change every sheet of the schematics' projects"}}},
                {"renumberPages",
                 "Number a schematic's pages in order",
                 {"PROJECT.kicad_pro|SCHEMATIC.kicad_sch"},
                 {project}},
                {"roundtrip", "", {"INPUT OUTPUT"}, {}},  // For testing this library, so not listed.
                {"schematicSetting",
                 "List, read or change a schematic's settings",
                 {"ls SCHEMATIC.kicad_sch [NAME]", "get SCHEMATIC.kicad_sch NAME", "set SCHEMATIC.kicad_sch NAME VALUE", "unset SCHEMATIC.kicad_sch NAME",
                  "interact SCHEMATIC.kicad_sch"},
                 settingOptions},
                {"updateBoard",
                 "Update a board from its schematic",
                 {"[PROJECT.kicad_pro|SCHEMATIC.kicad_sch] [BOARD.kicad_pcb]"},
                 {footprintTable,
                  variable,
                  {"--variant", "NAME", "Take the schematic's fields in this variant"},
                  {"--delete-unused", "", "Delete footprints that have no symbol"},
                  {"--group", "", "Put footprints in their symbols' groups"},
                  {"--keep-fields", "", "Change no fields but Reference and Value"},
                  {"--keep-footprints", "", "Keep footprints whose assignment has changed"},
                  {"--override-locks", "", "Replace and delete locked footprints too"},
                  {"--relink", "", "Match footprints to symbols by reference"},
                  {"--remove-extra-fields", "", "Remove fields that the symbols do not have"}}},
                {"updateSchematic",
                 "Update a schematic from its board",
                 {"[PROJECT.kicad_pro|SCHEMATIC.kicad_sch] [BOARD.kicad_pcb]"},
                 {{"--allow-pin-swaps", "", "Allow swapping pins to explain net changes"},
                  {"--no-attributes", "", "Do not update DNP and the exclusions from BOM and placement"},
                  {"--no-footprints", "", "Do not update footprint assignments"},
                  {"--no-net-names", "", "Do not update net names"},
                  {"--no-other-fields", "", "Update no fields but Value and Footprint"},
                  {"--no-pin-swaps", "", "Do not explain net changes by swapping pins"},
                  {"--no-references", "", "Do not update references"},
                  {"--no-unit-swaps", "", "Do not explain net changes by swapping units"},
                  {"--no-values", "", "Do not update values"},
                  {"--relink", "", "Match symbols to footprints by reference, and relink the board"}}},
                {"upgrade",
                 "Convert files in older formats to the newest, in place",
                 {"FILE|DIRECTORY..."},
                 {{"--project", "FILE", "The project an old root schematic's references are for"}}},
                {"validate", "Check that files can be read", {"FILE|DIRECTORY..."}, {}},
            };
            for (CommandHelp& help : out) {
                std::ranges::sort(help.options, {}, &CommandOption::option);
            }
            return out;
        }();
        return helps;
    }

    /// The one-letter form of an option.
    struct ShortOption {
        char letter;
        std::string_view option;
        /// Where its value is, if it takes one.
        enum class Value {
            None,
            Next,      ///< The next argument: `-p FILE`.
            Attached,  ///< The rest of this one: `-DNAME=VALUE`.
        } value = Value::None;
        /// The commands it is for, or none if for every command with the option.
        std::vector<std::string_view> commands = {};
    };

    /// The one-letter options.  Those for every command come first, and their
    /// letters are used for nothing else; other letters may be for different
    /// options in different commands, but an option's letter is always the same.
    /// Kept free: -b, for a board.
    const std::vector<ShortOption>& shortOptions() {
        using enum ShortOption::Value;
        static const std::vector<ShortOption> options = {
            {'h', "--help"},
            {'?', "--help"},
            {'l', "--lenient"},  // These only before the command.
            {'n', "--dry-run"},
            {'T', "--timing"},
            {'v', "--verbose"},
            {'p', "--project", Next},
            {'s', "--stylesheet", Next},
            {'z', "--refill-zones"},
            {'u', "--units", Next},
            {'D', "--var", Attached},
            {'F', "--fp-lib-table", Next},
            {'S', "--sym-lib-table", Next},
            {'V', "--variant", Next},

            {'t', "--to", Next, {"downgrade", "installLibrary"}},
            {'i', "--index", Next, {"filterSymbols"}},
            {'I', "--no-index", None, {"filterSymbols"}},
            {'j', "--json", None, {"check", "filterSymbols"}},
            {'P', "--paths", None, {"filterSymbols"}},
            {'f', "--force", None, {"downgrade"}},

            {'c', "--net-colours", None, {"exportPdf", "exportPs", "exportSvg", "exportPng"}},
            {'P', "--page", Next, {"exportSvg", "exportPng"}},
            {'d', "--dpi", Next, {"exportPng"}},

            {'R', "--rpt", None, {"check"}},
            {'J', "--rpt-json", None, {"check"}},
            {'c', "--colour", Next, {"check"}},
            {'a', "--all", None, {"check"}},
            {'L', "--no-libraries", None, {"check"}},
            {'r', "--rules", Next, {"check"}},
            {'q', "--kicad-quirk", Next, {"check", "exportPdf"}},
            {'Q', "--kicad-quirks", None, {"check", "exportPdf"}},
            {'k', "--kicad", Next, {"check"}},
            {'y', "--symbol", Next, {"check"}},
            {'g', "--grid", Next, {"check"}},
            {'m', "--mask-expansion", Next, {"check"}},

            {'c', "--clear", None, {"annotate"}},
            {'r', "--reset", None, {"annotate"}},
            {'g', "--regroup", None, {"annotate"}},
            {'o', "--sort", Next, {"annotate"}},
            {'N', "--numbering", Next, {"annotate"}},
            {'a', "--after", Next, {"annotate"}},

            {'r', "--recursive", None, {"modifyItems", "boardSetting", "schematicSetting"}},
            {'w', "--whole-project", None, {"modifyItems"}},
            {'L', "--long", None, {"boardSetting", "schematicSetting"}},

            {'r', "--relink", None, {"updateBoard", "updateSchematic"}},
            {'k', "--keep-footprints", None, {"updateBoard"}},
            {'d', "--delete-unused", None, {"updateBoard"}},
            {'o', "--override-locks", None, {"updateBoard"}},
            {'g', "--group", None, {"updateBoard"}},
            {'K', "--keep-fields", None, {"updateBoard"}},
            {'x', "--remove-extra-fields", None, {"updateBoard"}},
            {'a', "--allow-pin-swaps", None, {"updateSchematic"}},

            {'L', "--layers", Next, {"exportGerbers"}},
            {'C', "--common-layers", Next, {"exportGerbers"}},
            {'P', "--precision", Next, {"exportGerbers"}},
            {'m', "--subtract-soldermask", None, {"exportGerbers"}},
            {'o', "--use-drill-file-origin", None, {"exportGerbers"}},

            {'f', "--format", Next, {"exportDrill"}},
            {'o', "--drill-origin", Next, {"exportDrill"}},
            {'Z', "--zeros", Next, {"exportDrill"}},
            {'O', "--oval-format", Next, {"exportDrill"}},
            {'P', "--gerber-precision", Next, {"exportDrill"}},
            {'y', "--mirror-y", None, {"exportDrill"}},
            {'m', "--minimal-header", None, {"exportDrill"}},
            {'r', "--report", None, {"exportDrill"}},
            {'R', "--report-path", Next, {"exportDrill"}},

            {'P', "--profile", Next, {"exportBom", "exportPlacement"}},

            {'o', "--drill-origin", None, {"exportStep", "exportGltf"}},
            {'g', "--grid-origin", None, {"exportStep", "exportGltf"}},
            {'U', "--user-origin", Next, {"exportStep", "exportGltf"}},
            {'B', "--board-only", None, {"exportStep", "exportGltf"}},
            {'N', "--net-filter", Next, {"exportStep", "exportGltf"}},
            {'C', "--component-filter", Next, {"exportStep", "exportGltf"}},
            {'H', "--solder-through-hole", None, {"exportStep", "exportGltf"}},
            {'M', "--subst-models", None, {"exportStep", "exportGltf"}},
            {'e', "--max-error", Next, {"exportGltf"}},
            {'E', "--solder-max-error", Next, {"exportGltf"}},
            {'m', "--estimate-materials", None, {"exportGltf"}},
            {'I', "--image-cache", Next, {"exportGltf"}},
        };
        return options;
    }

    /// Whether `option` is the tool's, given before the command.
    bool isToolOption(std::string_view option) {
        return option == "--lenient" || option == "--dry-run" || option == "--timing" || option == "--verbose";
    }

    /// Puts in place of `args[at]`, if it is one-letter options of `command`
    /// (`-n`, or several together as `-nv`), the options in full, each an argument
    /// of its own.  Only the last of several can take a value: the next argument,
    /// or for `-DNAME=VALUE` the rest of this one.  Not for an argument that is an
    /// option's value, which is to be taken as it is.  Returns what is wrong with
    /// it, if anything is, such as being the tool's own option (unless `command`
    /// is empty).
    std::optional<std::string> spellOut(std::string_view command, std::vector<std::string_view>& args, std::size_t at) {
        using enum ShortOption::Value;
        const std::string_view argument = args[at];
        const auto misplaced = [&](std::string_view option) { return !command.empty() && isToolOption(option); };
        if (misplaced(argument)) {
            return std::format("{} goes before the command", argument);
        }
        // Not a negative number.
        if (argument.size() < 2 || argument[0] != '-' || (std::isalpha(static_cast<unsigned char>(argument[1])) == 0 && argument[1] != '?')) {
            return std::nullopt;
        }
        std::vector<std::string_view> full;
        for (std::size_t i = 1; i < argument.size(); ++i) {
            const auto known = std::ranges::find_if(shortOptions(), [&](const ShortOption& option) {
                return option.letter == argument[i] && (option.commands.empty() || std::ranges::contains(option.commands, command));
            });
            if (known == shortOptions().end()) {
                return argument.size() == 2 ? std::format("{} is not an option of this command", argument)
                                            : std::format("-{} (in {}) is not an option of this command", argument[i], argument);
            }
            if (misplaced(known->option)) {
                return std::format("{} goes before the command", known->option);
            }
            full.push_back(known->option);
            const std::string_view rest = argument.substr(i + 1);
            if (known->value == Attached) {
                if (rest.empty()) {
                    return std::format("-{0} takes NAME=VALUE straight after it: -{0}NAME=VALUE", known->letter);
                }
                full.push_back(rest);
                break;
            }
            if (known->value == Next && !rest.empty()) {
                return std::format("-{} (in {}) takes its value as the next argument, so must be the last letter", known->letter, argument);
            }
        }
        args[at] = full.front();
        args.insert(args.begin() + static_cast<std::ptrdiff_t>(at) + 1, full.begin() + 1, full.end());
        return std::nullopt;
    }

    /// How `command` is used, or null if there is none of that name.
    const CommandHelp* helpOf(std::string_view command) {
        const auto found = std::ranges::find(commandHelps(), command, &CommandHelp::command);
        return found == commandHelps().end() ? nullptr : &*found;
    }

    /// Writes how to use `command` to `out`, or without one, or one there is not,
    /// what commands there are.
    void writeUsage(std::ostream& out, std::string_view command = {}) {
        // An option or command and what it does, in lines, from the column after `width`.
        const auto entry = [&](std::string_view name, std::string_view help, std::size_t width) {
            for (const auto line : std::views::split(help, '\n')) {
                out << std::format("  {:<{}}  {}\n", name, width, std::string_view(line));
                name = {};
            }
        };
        if (const CommandHelp* help = helpOf(command)) {
            std::string_view lead = "usage: ";
            for (const std::string_view operands : help->operands) {
                out << std::format("{:<7}qicad ... {} {}{}\n", lead, command, help->options.empty() ? "" : "[OPTIONS] ", operands);
                lead = {};
            }
            if (help->options.empty()) {
                return;
            }
            std::vector<std::string> names;
            for (const CommandOption& option : help->options) {
                const auto letter = std::ranges::find_if(shortOptions(), [&](const ShortOption& known) {
                    return known.option == option.option && (known.commands.empty() || std::ranges::contains(known.commands, command));
                });
                std::string name = letter == shortOptions().end()                        ? "    "
                                   : letter->value == ShortOption::Value::Attached ? std::format("-{}{}, ", letter->letter, option.value)
                                                                                   : std::format("-{}, ", letter->letter);
                name += option.option;
                if (!option.value.empty()) {
                    name += std::format(" {}", option.value);
                }
                names.push_back(std::move(name));
            }
            const std::size_t width = std::ranges::max(names | std::views::transform(&std::string::size));
            out << "\noptions:\n";
            for (std::size_t i = 0; i < names.size(); ++i) {
                entry(names[i], help->options[i].help, width);
            }
            return;
        }
        out << "usage: qicad [OPTIONS] COMMAND ...\n"
               "\noptions:\n";
        constexpr std::size_t width = 16;
        entry("-h, -?, --help", "Show this, or after COMMAND, what it takes", width);
        entry("-l, --lenient", "Skip what cannot be read, with a warning, rather than fail; downgrade also\nwrites what the older KiCad may not understand", width);
        entry("-n, --dry-run", "Say what would change, but write nothing (commands that change files in place)", width);
        entry("-T, --timing", "Log how long each stage of the command takes", width);
        entry("-v, --verbose", "Log debugging messages, checks that did not run, and each change by updates", width);
        out << "\ncommands:\n";
        for (const CommandHelp& help : commandHelps()) {
            if (!help.summary.empty()) {
                entry(help.command, help.summary, width);
            }
        }
        out << "\nRun `qicad COMMAND --help` for details.\n";
    }

    /// Says how to use `command`, as writeUsage() does, on standard error.  Returns
    /// the exit status of a command that is not understood.
    int usage(std::string_view command = {}) {
        writeUsage(std::cerr, command);
        return 2;
    }

    /// As usage(command), after saying what is wrong with the arguments given.
    int wrongArguments(std::string_view command, std::string_view problem) {
        std::cerr << "qicad " << command << ": " << problem << "\n";
        return usage(command);
    }

    /// What is wrong with `option`, which a command does not take as it stands.
    std::string unknownOption(std::string_view option, bool last) {
        return std::format("{} is not an option of this command{}", option, last ? ", or needs a value after it" : "");
    }

    /// The file a command on a whole project is to start from: the schematic or
    /// project that is the one of `files`, else `project`, which is then taken from
    /// there.  What is wrong, if there is no such file or more than one.
    std::expected<fs::path, std::string> projectInput(const std::vector<std::string_view>& files, std::optional<fs::path>& project) {
        const auto isProject = [](const fs::path& path) {
            return path.extension() == ".kicad_pro";
        };
        if (files.size() > 1) {
            return std::unexpected(std::format("give one schematic or project, not both {} and {}", files[0], files[1]));
        }
        if (files.empty()) {
            if (!project) {
                return std::unexpected("give a schematic or a project");
            }
            if (!isProject(*project)) {
                return std::unexpected(std::format("{} does not end in .kicad_pro, so give the schematic too", project->string()));
            }
            return *std::exchange(project, std::nullopt);
        }
        const fs::path input(files.front());
        if (project && isProject(input) && input != *project) {
            return std::unexpected(std::format("give one project, not both {} and {}", input.string(), project->string()));
        }
        return input;
    }

    template <class T>
    void logDiagnostics(const fs::path& file, const qicad::ReadResult<T>& result) {
        for (const auto& diagnostic : result.diagnostics) {
            readLogger.warning("{}: {}: {}", file.string(), qicad::to_string(diagnostic.code), diagnostic.message);
        }
    }

    /// Reads `input`; writes it to `output` when given.  Returns success.
    template <class Doc, class Reader, class Writer>
    bool processFile(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options, Reader read, Writer write) {
        auto result = timed("read " + input.string(), [&] { return read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        if (!output) {
            readLogger.info("{}: OK{}", input.string(), skipped(result->diagnostics.size()));
            return true;
        }
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = timed("write " + output->string(), [&] { return write(*output, result->value, writeOptions); }); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output->string());
        return true;
    }

    /// Reads the library at `input`; writes its items into `output` when given.
    /// Returns success: members that could not be read (lenient mode) are failures.
    bool processLibrary(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return qicad::FootprintLibrary::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, failure.path, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} item(s)){}", input.string(), result->value.items().size(), skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = qicad::FootprintLibrary::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (auto written = qicad::Footprint(item.file).writeToLibrary(*output, item.name, writeOptions); !written) {
                logError(writeLogger, *output, written.error());
                ok = false;
            }
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
        }
        return ok;
    }

    /// Reads the symbol library directory at `input`; writes it to `output` when
    /// given.  Returns success: members that could not be read (lenient mode) are
    /// failures.
    bool processSymbolDirectory(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return qicad::SymbolLibraryDirectory::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, input / failure.fileName, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} symbol(s) in {} member(s)){}", input.string(), result->value.symbolNames().size(), result->value.members().size(),
                                skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = qicad::SymbolLibraryDirectory::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = result->value.write(*output, writeOptions); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
        }
        return ok;
    }

    /// The name of a directory, even when the path ends in a separator.
    fs::path directoryName(const fs::path& path) {
        return path.has_filename() ? path.filename() : path.parent_path().filename();
    }

    /// Prints a block's problems.  Returns whether it had none.
    bool reportBlock(const qicad::designBlockLibrary::Item& item) {
        for (const auto& problem : item.problems) {
            logError(readLogger, item.path, problem.error);
        }
        return item.problems.empty();
    }

    /// Reads the design block at `input`; writes it as `output` when given.
    bool processDesignBlock(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return qicad::DesignBlock::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        if (!reportBlock(result->value)) {
            return false;
        }
        if (!output) {
            readLogger.info("{}: OK{}", input.string(), skipped(result->diagnostics.size()));
            return true;
        }
        const std::string name = directoryName(*output).stem().string();
        const fs::path library = output->has_filename() ? output->parent_path() : output->parent_path().parent_path();
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = timed("write " + output->string(),
                                 [&] { return qicad::DesignBlock(result->value.block).writeToLibrary(library.empty() ? fs::path(".") : library, name, writeOptions); });
            !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output->string());
        return true;
    }

    /// Reads the design-block library at `input`; writes its blocks into `output`
    /// when given.  Returns success: blocks that could not be read, or only in
    /// part (lenient mode), are failures and are not written.
    bool processDesignBlockLibrary(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return qicad::DesignBlockLibrary::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        for (const auto& warning : result->value.portabilityWarnings()) {
            readLogger.warning("{}: {}: {}", input.string(), qicad::to_string(warning.code), warning.message);
        }
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, failure.path, failure.error);
            ok = false;
        }
        for (const auto& item : result->value.items()) {
            ok = reportBlock(item) && ok;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} design block(s)){}", input.string(), result->value.items().size(), skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = qicad::DesignBlockLibrary::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (!item.problems.empty()) {
                continue;
            }
            if (auto written = qicad::DesignBlock(item.block).writeToLibrary(*output, item.name, writeOptions); !written) {
                logError(writeLogger, *output, written.error());
                ok = false;
            }
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
        }
        return ok;
    }

    bool handle(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options) {
        if (std::error_code ec; fs::is_directory(input, ec)) {
            if (directoryName(input).extension() == qicad::designBlockSuffix) {
                return processDesignBlock(input, output, options);
            }
            if (directoryName(input).extension() == qicad::designBlockLibrarySuffix) {
                return processDesignBlockLibrary(input, output, options);
            }
            if (input.extension() == qicad::symbolLibraryDirectorySuffix ||
                (!input.has_filename() && input.parent_path().extension() == qicad::symbolLibraryDirectorySuffix)) {
                return processSymbolDirectory(input, output, options);
            }
            return processLibrary(input, output, options);
        }
        if (const auto kind = qicad::libraryTable::kindOf(input)) {
            return processFile<qicad::LibraryTable>(
                input, output, options, [kind](const fs::path& p, const qicad::ReadOptions& o) { return qicad::LibraryTable::read(p, *kind, o); },
                [](const fs::path& p, const qicad::LibraryTable& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        const auto extension = input.extension();
        if (extension == ".kicad_pro") {
            return processFile<qicad::Project>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Project::read(p, o); },
                [](const fs::path& p, const qicad::Project& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_prl") {
            return processFile<qicad::LocalState>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::LocalState::read(p, o); },
                [](const fs::path& p, const qicad::LocalState& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_pcb") {
            return processFile<qicad::Board>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Board::read(p, o); },
                [](const fs::path& p, const qicad::Board& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_mod") {
            return processFile<qicad::Footprint>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Footprint::read(p, o); },
                [](const fs::path& p, const qicad::Footprint& v, qicad::WriteOptions o) {
                    o.keepBoardInstanceData = true;
                    return v.write(p, o);
                });
        }
        if (extension == ".kicad_sch") {
            return processFile<qicad::Schematic>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Schematic::read(p, o); },
                [](const fs::path& p, const qicad::Schematic& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_sym") {
            return processFile<qicad::SymbolLibrary>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::SymbolLibrary::read(p, o); },
                [](const fs::path& p, const qicad::SymbolLibrary& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dru") {
            return processFile<qicad::CustomRules>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::CustomRules::read(p, o); },
                [](const fs::path& p, const qicad::CustomRules& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_wks") {
            return processFile<qicad::Worksheet>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Worksheet::read(p, o); },
                [](const fs::path& p, const qicad::Worksheet& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_jobset") {
            return processFile<qicad::Jobset>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Jobset::read(p, o); },
                [](const fs::path& p, const qicad::Jobset& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dbl") {
            return processFile<qicad::DatabaseLibrary>(
                input, output, options, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::DatabaseLibrary::read(p, o); },
                [](const fs::path& p, const qicad::DatabaseLibrary& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        readLogger.error(
            "{}: not a .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch, .kicad_sym, .kicad_dru, .kicad_wks, .kicad_jobset or .kicad_dbl file, "
            "a library table (fp-lib-table, sym-lib-table) or a library directory",
            input.string());
        return false;
    }

    /// How the export commands draw the board.
    struct DrawingOptions {
        /// The format drawn in.
        enum class Format { Pdf, PostScript, Svg, Png };
        Format format = Format::Pdf;
        bool nets = false;
        bool ratsNest = true;  ///< False leaves it out, whatever the stylesheet says.
        std::optional<fs::path> project;  ///< Else the board's namesake.
        std::optional<fs::path> stylesheet;  ///< Else this tool's own styles.
        std::size_t page = 0;  ///< For SVG and PNG: the page drawn.
        double dotsPerInch = 300;  ///< For PNG: its resolution.
        /// For schematics: KiCad's drawing behaviours to reproduce, besides the stylesheet's.
        std::set<qicad::schematic::KiCadQuirk> schematicQuirks;
    };

    /// The plain copper colour.
    const qicad::Color4f copperColour(184, 115, 51, 1.0f);

    /// The colour non-plated holes are filled in.
    const qicad::Color4f holeColour(64, 64, 64, 1.0f);

    /// The colour of the rats nest, on white.
    const qicad::Color4f ratsNestColour(0, 90, 200, 1.0f);

    /// Refills every zone of the board of `context`, and writes the new fills
    /// back.  Returns success.
    bool refillZones(qicad::ProjectContext& context, const fs::path& input) {
        qicad::Board& board = *context.board;
        // The zones refilled: all but rule areas.
        std::size_t expected = 0;
        for (const auto& zone : board.zones()) {
            if (!zone.keepout && !(zone.placement && zone.placement->enabled)) {
                ++expected;
            }
        }
        if (expected == 0) {
            return true;
        }
        // The fill runs on another thread; what it reports to is kept alive
        // by the completion as long as it needs it.
        struct Collected {
            std::mutex mutex;
            std::condition_variable changed;
            std::vector<qicad::board::ZoneFillResult> results;
            std::optional<qicad::Error> failure;
        };
        StageTimer filling("fill zones");
        auto collected = std::make_shared<Collected>();
        board.refillZones(context, [collected](qicad::Result<qicad::board::ZoneFillResult> result) {
            const std::lock_guard lock(collected->mutex);
            if (result) {
                collected->results.push_back(std::move(*result));
            } else {
                collected->failure = std::move(result.error());
            }
            collected->changed.notify_all();
        });
        std::vector<qicad::board::ZoneFillResult> results;
        {
            std::unique_lock lock(collected->mutex);
            collected->changed.wait(lock, [&] { return collected->results.size() == expected || collected->failure; });
            if (collected->failure) {
                logError(zonesLogger, input, *collected->failure);
                return false;
            }
            results = std::move(collected->results);
        }
        filling.stop();
        StageTimer applying("apply zone fills");
        std::size_t kept = 0;
        for (const auto& result : results) {
            if (auto applied = board.applyZoneFill(result); !applied) {
                logError(zonesLogger, input, applied.error());
                return false;
            }
            kept += result.regenerated ? 0 : 1;
        }
        applying.stop();
        if (kept > 0) {
            zonesLogger.info("{}: refilled {} zone(s), kept the cached fill of {} hatched or thieving zone(s)", input.string(), results.size() - kept, kept);
        } else {
            zonesLogger.info("{}: refilled {} zone(s)", input.string(), results.size());
        }
        return true;
    }

    /// Opens the project of the file at `path`, as ProjectContext::open() finds
    /// it, logging what that warns of, but of the project file itself if it has
    /// been `readBefore`.  None on failure, which has been logged.
    std::optional<qicad::ProjectContext> openProject(const fs::path& path, const qicad::ProjectContextOptions& options, bool readBefore = false) {
        auto opened = timed("open " + path.string(), [&] { return qicad::ProjectContext::open(path, options); });
        if (!opened) {
            // The message names the file.
            const bool unnamed = opened.error().code == qicad::ErrorCode::InvalidArgument && !options.project;
            readLogger.error("{}: {}{}", qicad::to_string(opened.error().code), opened.error().message, unnamed ? " (--project names it)" : "");
            return std::nullopt;
        }
        for (const auto& [file, error] : opened->warnings) {
            std::error_code unseen;
            if (readBefore && file == opened->environment.projectPath) {
                continue;
            }
            if (!fs::exists(file, unseen)) {
                continue;  // What needs a top-level sheet that is not there says so.
            }
            readLogger.warning("{}: {}: {}", file.string(), qicad::to_string(error.code), error.message);
        }
        return std::move(*opened);
    }

    /// How a command on a board opens its project: without its schematics or
    /// libraries, the project and rules those named, else the board's namesakes.
    qicad::ProjectContextOptions boardOptions(const qicad::ReadOptions& options, const std::optional<fs::path>& project,
                                              const std::optional<fs::path>& rules = std::nullopt) {
        qicad::ProjectContextOptions out;
        out.schematics = false;
        out.libraries = false;
        out.project = project;
        out.rules = rules;
        out.read = options;
        return out;
    }

    /// Opens the board at `input` with its project and custom rules.  None on
    /// failure, which has been logged.
    std::optional<qicad::ProjectContext> openBoard(const fs::path& input, const qicad::ProjectContextOptions& options, bool readBefore = false) {
        if (input.extension() != ".kicad_pcb") {
            // Not the board of a project or schematic given by mistake.
            logError(readLogger, input, qicad::Board::read(input).error());
            return std::nullopt;
        }
        auto context = openProject(input, options, readBefore);
        if (context && !context->project) {
            // Text naming a project that is not there is drawn as it is stored.
            context->environment.projectPath.reset();
        }
        return context;
    }

    /// Reads the board at `input`, refills its zones if `refill`, and writes
    /// it, a layer group a page, to `output` as `colours` asks: as a PDF, or
    /// one page as a PNG.  Returns success.
    bool exportBoard(const fs::path& input, const fs::path& output, const qicad::ReadOptions& options, bool refill,
                     const DrawingOptions& colours) {
        // The project, which net colours need and zone fills use when there is one,
        // and the custom rules beside the board.
        std::optional<fs::path> named = colours.project;
        if (!named && colours.nets) {
            named = fs::path(input).replace_extension(".kicad_pro");
        }
        auto context = openBoard(input, boardOptions(options, named));
        if (!context) {
            return false;
        }
        const qicad::Board& board = *context->board;

        // The stylesheet: the one named, else white pages with each copper
        // layer in the plain copper colour.
        const auto solid = [](const qicad::Color4f& colour) { return qicad::ItemStyle{colour, 0.0, qicad::board::FillType::Solid}; };
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return qicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            context->environment.stylesheet = std::move(read->value);
        } else {
            qicad::Stylesheet& stylesheet = context->environment.stylesheet.edit();
            stylesheet.pcb.background = solid(qicad::Color4f(255, 255, 255, 1.0f));
            stylesheet.pcb.via = solid(copperColour);
            stylesheet.pcb.nonPlatedHole = solid(holeColour);
            stylesheet.pcb.ratsNest.color = ratsNestColour;
        }
        // Zones are refilled here, rather than by the export, so that what
        // was filled is logged and timed.
        if ((refill || context->environment.stylesheet->pcb.drawing.refillZones) && !refillZones(*context, input)) {
            return false;
        }
        // Taken after the refilling, which may have kept the stylesheet as it was.
        qicad::Stylesheet& stylesheet = context->environment.stylesheet.edit();
        stylesheet.pcb.drawing.refillZones = false;
        stylesheet.pcb.drawing.netColours = stylesheet.pcb.drawing.netColours || colours.nets;
        stylesheet.pcb.drawing.ratsNest = stylesheet.pcb.drawing.ratsNest && colours.ratsNest;

        // Without a stylesheet, each copper layer in the plain copper colour.
        std::size_t copperLayers = 0;
        for (const auto& definition : board.layers()) {
            if (!definition.name.ends_with(".Cu")) {
                continue;
            }
            if (!colours.stylesheet) {
                stylesheet.pcb.layers[definition.name] = solid(copperColour);
            }
            ++copperLayers;
        }
        if (copperLayers == 0) {
            exportLogger.error("{}: the board has no copper layers", input.string());
            return false;
        }

        const std::size_t pages = stylesheet.pcb.drawing.layers.empty() ? copperLayers : stylesheet.pcb.drawing.layers.size();
        using Format = DrawingOptions::Format;
        if (colours.format == Format::Png) {
            auto written = timed("draw, render and write " + output.string(),
                                 [&] { return board.exportPng(output, *context, colours.page, colours.dotsPerInch); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {} at {} dpi)", input.string(), output.string(), colours.page, pages, colours.dotsPerInch);
            return true;
        }
        if (colours.format == Format::Svg) {
            auto written = timed("draw and write " + output.string(), [&] { return board.exportSvg(output, *context, colours.page); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {})", input.string(), output.string(), colours.page, pages);
            return true;
        }
        auto written = timed("draw and write " + output.string(), [&] {
            return colours.format == Format::PostScript ? board.exportPostScript(output, *context) : board.exportPdf(output, *context);
        });
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {} ({} page(s))", input.string(), output.string(), pages);
        return true;
    }

    /// The options of a manufacturing export, the command's own.
    struct FabricationRequest {
        std::optional<fs::path> project;
        bool refill = false;
        std::optional<qicad::board::GerberOptions> gerbers;
        std::optional<qicad::board::DrillOptions> drills;
    };

    /// Reads the board at `input`, with its project and custom rules, refills its
    /// zones if asked, and writes its Gerber or drill files into `directory`.
    /// Returns success.
    bool exportFabrication(const fs::path& input, const fs::path& directory, const qicad::ReadOptions& options, FabricationRequest request) {
        auto context = openBoard(input, boardOptions(options, request.project));
        if (!context) {
            return false;
        }
        if (request.refill && !refillZones(*context, input)) {
            return false;
        }
        const qicad::Board& board = *context->board;
        const std::string baseName = input.stem().string();
        auto written = timed("write " + directory.string(), [&]() -> qicad::Result<std::vector<fs::path>> {
            if (request.gerbers) {
                request.gerbers->baseName = baseName;
                return board.exportGerbers(directory, *context, *request.gerbers);
            }
            request.drills->baseName = baseName;
            return board.exportDrill(directory, context->boardEnvironment(), *request.drills);
        });
        if (!written) {
            logError(writeLogger, directory, written.error());
            return false;
        }
        for (const auto& path : *written) {
            writeLogger.info("{} -> {}", input.string(), path.string());
        }
        writeLogger.info("{} -> {} ({} file(s))", input.string(), directory.string(), written->size());
        return true;
    }

    /// The options of a BoM or placement export, the command's own.
    struct AssemblyRequest {
        std::optional<fs::path> project;
        std::optional<std::string> variant;
        std::string profile;
        bool bom = false;
    };

    /// The assembly profile `name` names: a file when it ends in `.json` or
    /// holds a directory, else an installed profile.
    qicad::Result<qicad::board::AssemblyProfile> assemblyProfile(const std::string& name) {
        if (name.ends_with(".json") || name.find_first_of("/\\") != std::string::npos) {
            return qicad::board::AssemblyProfile::read(fs::path(name));
        }
        auto profile = qicad::board::AssemblyProfile::named(name);
        if (!profile && profile.error().code == qicad::ErrorCode::IoError) {
            std::string known;
            for (const std::string& each : qicad::board::AssemblyProfile::names()) {
                known += (known.empty() ? "" : ", ") + each;
            }
            profile.error().message += known.empty() ? " (none is installed)" : " (there are " + known + ")";
        }
        return profile;
    }

    /// Reads the board at `input`, with its project, and writes its BoM or
    /// placement file into `directory` as `request.profile` lays them out.
    /// Returns success.
    bool exportAssembly(const fs::path& input, const fs::path& directory, const qicad::ReadOptions& options, const AssemblyRequest& request) {
        auto profile = assemblyProfile(request.profile);
        if (!profile) {
            logError(readLogger, fs::path(request.profile), profile.error());
            return false;
        }
        auto context = openBoard(input, boardOptions(options, request.project));
        if (!context) {
            return false;
        }
        context->environment.variant = request.variant;
        const qicad::Board& board = *context->board;
        const qicad::Environment environment = context->boardEnvironment();
        const std::string baseName = input.stem().string();
        auto written = timed("write " + directory.string(), [&]() -> qicad::Result<std::vector<fs::path>> {
            if (request.bom) {
                auto path = board.exportBom(directory, environment, *profile, baseName);
                if (!path) {
                    return std::unexpected(path.error());
                }
                return std::vector<fs::path>{*path};
            }
            return board.exportPlacement(directory, environment, *profile, baseName);
        });
        if (!written) {
            logError(writeLogger, directory, written.error());
            return false;
        }
        for (const auto& path : *written) {
            writeLogger.info("{} -> {} ({})", input.string(), path.string(), profile->vendor);
        }
        return true;
    }

    /// A point `XxY` with an optional shared unit suffix (`mm`, `in` or `inch`), in millimetres.
    /// `text` as a decimal number, all of it, if it is one.
    std::optional<double> decimal(std::string_view text) {
        double value = 0.0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc() || end != text.data() + text.size()) {
            return std::nullopt;
        }
        return value;
    }

    std::optional<qicad::Point2d> userOrigin(std::string_view text) {
        double scale = 1.0;
        for (const auto& [suffix, factor] : {std::pair<std::string_view, double>{"inch", 25.4}, {"in", 25.4}, {"mm", 1.0}}) {
            if (text.ends_with(suffix)) {
                text.remove_suffix(suffix.size());
                scale = factor;
                break;
            }
        }
        const std::size_t x = text.find('x');
        if (x == std::string_view::npos) {
            return std::nullopt;
        }
        const auto number = [](std::string_view part) -> std::optional<double> {
            double value = 0.0;
            const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
            return error == std::errc{} && end == part.data() + part.size() && !part.empty() ? std::optional<double>(value) : std::nullopt;
        };
        const auto px = number(text.substr(0, x));
        const auto py = number(text.substr(x + 1));
        if (!px || !py) {
            return std::nullopt;
        }
        return qicad::Point2d(*px * scale, *py * scale);
    }

    /// `text` split at its commas.
    std::vector<std::string> commaList(std::string_view text) {
        std::vector<std::string> out;
        for (std::size_t start = 0; start <= text.size();) {
            const std::size_t comma = std::min(text.find(',', start), text.size());
            out.emplace_back(text.substr(start, comma - start));
            start = comma + 1;
        }
        return out;
    }

    /// Opens the project of the schematic or project at `input`: the one
    /// `options` names, else as ProjectContext::open() finds it, saying from
    /// `logger` if it is one that lists the schematic.  None on failure, which
    /// has been logged.
    std::optional<qicad::ProjectContext> openSchematicProject(const fs::path& input, qicad::ProjectContextOptions options, const Logger& logger) {
        if (input.extension() != ".kicad_sch" && input.extension() != ".kicad_pro") {
            // Not the schematic of a board given by mistake.
            logError(readLogger, input, qicad::Schematic::read(input).error());
            return std::nullopt;
        }
        options.board = false;
        options.libraries = false;
        auto context = openProject(input, options);
        if (context && context->project && !options.project && input.extension() == ".kicad_sch" &&
            *context->environment.projectPath != fs::path(input).replace_extension(".kicad_pro")) {
            logger.info("{}: a top-level sheet of {}", input.string(), context->environment.projectPath->string());
        }
        return context;
    }

    /// A project's schematic, to be changed, with the project.
    struct OpenSchematic {
        qicad::ProjectContext context;
        fs::path path;
        /// The context's, copied.
        qicad::Schematic schematic;

        /// The project's file, or where it would be.
        [[nodiscard]] const fs::path& projectPath() const { return *context.environment.projectPath; }

        /// Refers to `schematic` and to the context's project.
        [[nodiscard]] qicad::Environment environment() const {
            qicad::Environment out = context.environment;
            out.schematic = &schematic;
            out.schematicPath = path;
            return out;
        }
    };

    /// Opens the project of `input` as openSchematicProject() does, and its
    /// schematic: `input` if it is one, else the first; none, having logged
    /// why, if it cannot be.
    std::optional<OpenSchematic> openSchematic(const fs::path& input, const std::optional<fs::path>& project, const qicad::ReadOptions& options,
                                               const Logger& logger) {
        qicad::ProjectContextOptions opening;
        opening.project = project;
        opening.read = options;
        auto context = openSchematicProject(input, opening, logger);
        if (!context) {
            return std::nullopt;
        }
        const auto& schematics = context->schematics;
        const auto found = input.extension() == ".kicad_sch" ? std::ranges::find(schematics, input, &qicad::ProjectContext::TopLevelSchematic::path)
                                                             : schematics.begin();
        if (found == schematics.end()) {
            const fs::path missing = context->warnings.empty() ? fs::path(*context->environment.projectPath).replace_extension(".kicad_sch")
                                                               : context->warnings.back().file;
            logError(readLogger, missing, qicad::Schematic::read(missing).error());
            return std::nullopt;
        }
        fs::path path = found->path;
        qicad::Schematic schematic{*found->schematic};
        return OpenSchematic{std::move(*context), std::move(path), std::move(schematic)};
    }

    /// Reads the schematic at `input` and writes its project's top-level sheets,
    /// and those below them, to `output` as a PDF, a page for each use of a sheet.
    /// Returns success.
    bool exportSchematic(const fs::path& input, const fs::path& output, const qicad::ReadOptions& options, const DrawingOptions& colours) {
        const auto root = openSchematic(input, colours.project, options, readLogger);
        if (!root) {
            return false;
        }
        qicad::Environment environment = root->environment();
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return qicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            environment.stylesheet = std::move(read->value);
        }
        if (!colours.schematicQuirks.empty()) {
            environment.stylesheet.edit().schematic.drawing.kicadQuirks.insert(colours.schematicQuirks.begin(), colours.schematicQuirks.end());
        }
        auto written = timed("draw and write " + output.string(), [&] { return root->schematic.exportPdf(output, environment); });
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output.string());
        return true;
    }

    /// How `check` checks and reports.
    struct CheckOptions {
        bool refill = false;
        bool json = false;
        bool rpt = false;
        bool rptJson = false;
        qicad::erc::ReportUnits units = qicad::erc::ReportUnits::Millimetres;
        bool all = false;
        qicad::detail::logging::Colour colour = qicad::detail::logging::Colour::Automatic;
        std::optional<fs::path> project;  ///< Else the file's, as ProjectContext::open() finds it.
        std::optional<fs::path> rules;    ///< Else the board's namesake.
        /// KiCad's defects to reproduce.
        std::set<qicad::drc::KiCadQuirk> kicadQuirks;
        /// Whether to find the libraries of schematics, the global tables (else
        /// the settings directory's) and the path variables that win over all
        /// others.
        bool libraries = true;
        std::optional<fs::path> symbolLibraryTable;
        std::optional<fs::path> footprintLibraryTable;
        qicad::StringMap variables;
        /// Whose Symbol Checker and Footprint Checker to check as.
        qicad::CheckerRelease release = qicad::CheckerRelease::KiCad10;
        double gridSpacing = qicad::symbolChecker::Options{}.gridSpacing;
        std::optional<double> maskExpansion;  ///< Else the board's, or 0 without one.
        std::vector<std::string> symbols;     ///< The symbols of a library to check; all if empty.
    };

    /// The libraries of `kind` (SymbolLibraries or FootprintLibraries) `check`
    /// looks placed symbols' library IDs up in, as `asked` finds them for the
    /// project at `projectPath`, with `table` as the global table if given (see
    /// the header comment).  None if no table could be resolved, which has
    /// been logged.
    template <class Libraries>
    std::shared_ptr<const Libraries> openLibraries(qicad::libraryTable::Kind kind, const fs::path& projectPath, const qicad::Project* project,
                                                   const CheckOptions& asked, const std::optional<fs::path>& table) {
        namespace paths = qicad::libraryPaths;
        const std::string fileName(qicad::libraryTable::fileName(kind));
        std::vector<qicad::Error> warnings;
        paths::VariableOptions about;
        qicad::StringMap variables = paths::pathVariables(about, &warnings);
        for (const auto& warning : warnings) {
            readLogger.warning("{}: {}", qicad::to_string(warning.code), warning.message);
        }
        // KIPRJMOD is the project's directory, whatever the process
        // environment says; the project's text variables come before both.
        std::error_code error;
        const fs::path directory = fs::absolute(projectPath, error).parent_path();
        variables["KIPRJMOD"] = directory.generic_string();
        if (project && project->textVariables()) {
            for (const auto& [name, value] : *project->textVariables()) {
                variables[name] = value;
            }
        }
        for (const auto& [name, value] : asked.variables) {
            variables[name] = value;
        }
        std::optional<fs::path> global = table;
        if (!global && about.settingsDirectory) {
            global = *about.settingsDirectory / fileName;
        }
        std::optional<fs::path> local = directory / fileName;
        if (!fs::exists(*local, error)) {
            local.reset();
        }
        qicad::libraryTable::ResolveOptions resolving;
        resolving.validation = qicad::Validation::Lenient;
        resolving.variables = std::move(variables);
        resolving.useEnvironment = true;
        resolving.fallbackName = paths::historicalAlias;
        auto opened = timed(kind == qicad::libraryTable::Kind::Symbol ? "read symbol library tables" : "read footprint library tables", [&] { return Libraries::open(global, local, resolving); });
        const fs::path named = local.value_or(global.value_or(fs::path(fileName)));
        if (!opened) {
            logError(readLogger, named, opened.error());
            return nullptr;
        }
        logDiagnostics(named, *opened);
        return opened->value;
    }

    /// The options of a STEP export, the command's own.
    struct StepRequest {
        /// Written as glTF, not STEP.
        bool gltf = false;
        double maxError = 0.001;
        /// Footprints' models' materials guessed from their colours.
        bool estimateMaterials = false;
        /// The solder paste melted, to within `solderMaxError`.
        bool meltSolder = true;
        double solderMaxError = 0.005;
        /// Where the images made from materials' numbers are kept, else in the
        /// library's user storage.
        std::optional<fs::path> imageCache;
        std::optional<fs::path> project;
        std::optional<fs::path> stylesheet;
        bool refill = false;
        std::optional<fs::path> footprintLibraryTable;
        qicad::StringMap variables;
        qicad::board::StepOptions step;
    };

    /// Reads the board at `input`, with its project and custom rules, refills its
    /// zones if asked, and writes it as a STEP model to `output`.  Returns success.
    bool errorIsTerminal();
    std::string shownCoordinate(double value);

    bool exportStepModel(const fs::path& input, const fs::path& output, const qicad::ReadOptions& options, StepRequest request) {
        auto context = openBoard(input, boardOptions(options, request.project));
        if (!context) {
            return false;
        }
        qicad::Environment& environment = context->environment;
        if (request.stylesheet) {
            auto read = timed("read " + request.stylesheet->string(), [&] { return qicad::Stylesheet::read(*request.stylesheet, options); });
            if (!read) {
                logError(readLogger, *request.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*request.stylesheet, *read);
            environment.stylesheet = std::move(read->value);
        }
        if (request.refill && !refillZones(*context, input)) {
            return false;
        }
        if (request.step.components && !request.step.boardOnly) {
            // Where models are found: KiCad's path variables, then each --var.
            for (const auto& [name, value] : request.variables) {
                environment.environmentVariables[name] = value;
            }
            CheckOptions asked;
            asked.variables = request.variables;
            const fs::path projectPath = environment.projectPath.value_or(fs::path(input).replace_extension(".kicad_pro"));
            environment.footprintLibraries = openLibraries<qicad::FootprintLibraries>(qicad::libraryTable::Kind::Footprint, projectPath,
                                                                                      environment.project, asked, request.footprintLibraryTable);
            // Installed 3D model libraries, looked in last.
            environment.installedLibraries = std::make_shared<const qicad::LibraryManager>();
        }
        std::string extension = output.extension().string();
        std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        request.step.compressed = extension == ".stpz";
        std::vector<qicad::board::StepWarning> warnings;
        auto written = timed("write " + output.string(), [&] {
            if (request.gltf) {
                qicad::board::GltfOptions gltf;
                gltf.model = request.step;
                gltf.maxError = request.maxError;
                gltf.estimateMaterials = request.estimateMaterials;
                gltf.meltSolder = request.meltSolder;
                gltf.solderMaxError = request.solderMaxError;
                // The images made from materials' numbers kept for later runs,
                // by default with the libraries this library installs for the user.
                if (request.imageCache) {
                    gltf.imageCache = request.imageCache;
                } else if (const auto storage = qicad::LibraryManager::storageDirectory(qicad::libraryManager::Owner::LibQiCad, qicad::libraryManager::Scope::User)) {
                    gltf.imageCache = *storage / "Textures";
                }
                return context->board->exportGltf(output, *context, gltf, &warnings);
            }
            return context->board->exportStep(output, *context, request.step, &warnings);
        });
        // As `check` lists what it finds: the file, the label, the
        // footprint's position and what is wrong, a line each.
        const bool coloured = errorIsTerminal() && !(std::getenv("NO_COLOR") && *std::getenv("NO_COLOR")) &&
                              !(std::getenv("TERM") && std::string_view(std::getenv("TERM")) == "dumb");
        for (const auto& warning : warnings) {
            std::cerr << std::format("{}: {}: ({}, {}) {}\n", input.filename().string(), coloured ? "\x1b[1;33mwarning\x1b[0m" : "warning",
                                     shownCoordinate(warning.position.x()), shownCoordinate(warning.position.y()), warning.message());
        }
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output.string());
        return true;
    }

    /// `check`'s exit statuses, the greatest standing for several files.
    constexpr int boardClean = 0;
    constexpr int boardHasErrors = 1;
    constexpr int couldNotCheck = 2;

    /// The local time now, to the second, as `2026-11-04T02:58:57`.
    std::string localTimeNow() {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        std::array<char, 32> text{};
        return std::string(text.data(), std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%S", &local));
    }

    /// A position along one axis, to the 10 µm that matters to someone looking for it.
    std::string shownCoordinate(double value) {
        const std::string out = std::format("{:.2f}", value);
        return out == "-0.00" ? "0.00" : out;
    }

    /// How wide positions show along each axis, for them all to line up.
    struct PositionWidths {
        std::size_t x = 0;
        std::size_t y = 0;
    };

    /// Enough for anywhere on `board`, and for anything in `report` off it.
    PositionWidths positionWidths(const qicad::Board& board, const qicad::drc::Report& report) {
        PositionWidths out;
        const auto reach = [&](const qicad::Point2d& point) {
            out.x = std::max(out.x, shownCoordinate(point.x()).size());
            out.y = std::max(out.y, shownCoordinate(point.y()).size());
        };
        if (const qicad::geo::BRep2d outline = qicad::detail::boardRegion(board); !outline.loops.empty()) {
            const qicad::geo::Box2d box = outline.boundingBox();
            reach(box.min());
            reach(box.max());
        }
        for (const auto& violation : report.violations) {
            for (const auto& location : violation.locations) {
                reach(location.point);
            }
        }
        return out;
    }

    /// What a violation is listed as, those listed first being the least.
    enum class Listing {
        Error,
        Warning,
        Ignored,
        Excluded
    };

    Listing listingOf(const qicad::drc::Violation& violation) {
        if (violation.exclusion) {
            return Listing::Excluded;
        }
        return violation.severity == qicad::Severity::Error     ? Listing::Error
               : violation.severity == qicad::Severity::Warning ? Listing::Warning
                                                                : Listing::Ignored;
    }

    Listing listingOf(const qicad::erc::Violation& violation) {
        if (violation.exclusion) {
            return Listing::Excluded;
        }
        return violation.severity == qicad::Severity::Error     ? Listing::Error
               : violation.severity == qicad::Severity::Warning ? Listing::Warning
                                                                : Listing::Ignored;
    }

    /// How many colours standard output can show.
    enum class ColourDepth {
        None,
        Basic,
        Palette,
        Full
    };

    /// What the terminal says it can show: at the least, the basic colours.
    ColourDepth terminalDepth() {
        const char* colourTerm = std::getenv("COLORTERM");
        const std::string_view colours = colourTerm ? colourTerm : "";
        if (colours == "truecolor" || colours == "24bit") {
            return ColourDepth::Full;
        }
        const char* term = std::getenv("TERM");
        return term && std::string_view(term).find("256color") != std::string_view::npos ? ColourDepth::Palette : ColourDepth::Basic;
    }

    /// A colour, each part from 0 to 255.
    struct Rgb {
        int red = 0;
        int green = 0;
        int blue = 0;
    };

    /// How far apart two colours look: their distance, weighted by how much red
    /// there is, as the eye is not equally sensitive to all three.
    int lookDistance(const Rgb& a, const Rgb& b) {
        const int mean = (a.red + b.red) / 2;
        const int red = a.red - b.red;
        const int green = a.green - b.green;
        const int blue = a.blue - b.blue;
        return (((512 + mean) * red * red) >> 8) + 4 * green * green + (((767 - mean) * blue * blue) >> 8);
    }

    /// The 256-colour palette's nearest to `colour`, and its index: of its colour cube
    /// and grey ramp, as its first sixteen are whatever the terminal's theme makes them.
    std::pair<int, Rgb> nearestInPalette(const Rgb& colour) {
        static constexpr std::array<int, 6> levels = {0, 95, 135, 175, 215, 255};
        std::pair<int, Rgb> best{16, Rgb{}};
        const auto consider = [&](int index, const Rgb& candidate) {
            if (lookDistance(colour, candidate) < lookDistance(colour, best.second)) {
                best = {index, candidate};
            }
        };
        for (int r = 0; r < 6; ++r) {
            for (int g = 0; g < 6; ++g) {
                for (int b = 0; b < 6; ++b) {
                    consider(16 + 36 * r + 6 * g + b,
                             Rgb{levels[static_cast<std::size_t>(r)], levels[static_cast<std::size_t>(g)], levels[static_cast<std::size_t>(b)]});
                }
            }
        }
        for (int step = 0; step < 24; ++step) {
            consider(232 + step, Rgb{8 + 10 * step, 8 + 10 * step, 8 + 10 * step});
        }
        return best;
    }

    /// The basic colour nearest to `colour`, and the code for it as a background, going by
    /// the usual values of them, though a terminal's theme may change them.
    std::pair<int, Rgb> nearestBasic(const Rgb& colour) {
        static constexpr std::array<std::pair<int, Rgb>, 16> colours = {
            {{40, {0, 0, 0}},
             {41, {205, 0, 0}},
             {42, {0, 205, 0}},
             {43, {205, 205, 0}},
             {44, {0, 0, 238}},
             {45, {205, 0, 205}},
             {46, {0, 205, 205}},
             {47, {229, 229, 229}},
             {100, {127, 127, 127}},
             {101, {255, 0, 0}},
             {102, {0, 255, 0}},
             {103, {255, 255, 0}},
             {104, {92, 92, 255}},
             {105, {255, 0, 255}},
             {106, {0, 255, 255}},
             {107, {255, 255, 255}}}};
        return *std::ranges::min_element(colours, {}, [&](const auto& entry) { return lookDistance(colour, entry.second); });
    }

    /// Whether black text reads better on `colour` than white, by its luminance.
    bool blackTextOn(const Rgb& colour) {
        const auto linear = [](int channel) {
            const double value = channel / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(colour.red) + 0.7152 * linear(colour.green) + 0.0722 * linear(colour.blue) > 0.179;
    }

    /// Styles text for standard output: not at all, at ColourDepth::None.
    class Painter {
    public:
        Painter(ColourDepth depth, const qicad::Project* project, const qicad::Stylesheet& stylesheet)
            : _depth(depth), _project(project), _stylesheet(stylesheet) {}

        /// A listing's label, red for an error and yellow for a warning.
        [[nodiscard]] std::string label(Listing listing) const {
            static constexpr std::array<std::string_view, 4> names = {"error", "warning", "ignored", "excluded"};
            const std::string_view name = names[static_cast<std::size_t>(listing)];
            if (_depth == ColourDepth::None || listing > Listing::Warning) {
                return std::string(name);
            }
            return std::format("\x1b[1;{}m{}\x1b[0m", listing == Listing::Error ? 31 : 33, name);
        }

        /// `name`, what is shown of `net`: in bold, on the net's colour if it has one,
        /// as near as the terminal can show it.  Without styling to mark where it starts
        /// and ends, in double quotes if it has a space.
        [[nodiscard]] std::string net(const std::string& net, const std::string& name) const {
            if (_depth == ColourDepth::None) {
                return name.find(' ') == std::string::npos ? name : '"' + name + '"';
            }
            return std::format("\x1b[{}m{}\x1b[0m", styleOf(net), name);
        }

        /// `name`, what is shown of `layer`: in bold, on the colour it is drawn in, as near as
        /// the terminal can show it.  Without styling to mark where it starts and ends, in
        /// double quotes if it has a space.
        [[nodiscard]] std::string layer(const std::string& layer, const std::string& name) const {
            if (_depth == ColourDepth::None) {
                return name.find(' ') == std::string::npos ? name : '"' + name + '"';
            }
            const qicad::Color4f& colour = _stylesheet.pcb.layerStyle(layer).color;
            return std::format("\x1b[{}m{}\x1b[0m", colour[3] > 0.0f ? boldOn(colour) : "1", name);
        }

    private:
        /// The escape's codes for `net`.
        [[nodiscard]] const std::string& styleOf(const std::string& net) const {
            const auto [found, added] = _styles.try_emplace(net, "1");
            if (added && _project) {
                if (const auto colour = _project->netColour(qicad::NetName{net})) {
                    found->second = boldOn(*colour);
                }
            }
            return found->second;
        }

        /// Bold, on `shade`, in whichever of black or white reads better on what is shown.
        [[nodiscard]] std::string boldOn(const qicad::Color4f& shade) const {
            const auto channel = [&](std::size_t i) { return std::clamp(static_cast<int>(std::lround(shade[i])), 0, 255); };
            const Rgb colour{channel(0), channel(1), channel(2)};
            if (_depth == ColourDepth::Full) {
                const int text = blackTextOn(colour) ? 0 : 255;
                return std::format("1;38;2;{0};{0};{0};48;2;{1};{2};{3}", text, colour.red, colour.green, colour.blue);
            }
            if (_depth == ColourDepth::Palette) {
                const auto [index, shown] = nearestInPalette(colour);
                return std::format("1;38;5;{};48;5;{}", blackTextOn(shown) ? 16 : 231, index);
            }
            const auto [code, shown] = nearestBasic(colour);
            return std::format("1;{};{}", blackTextOn(shown) ? 30 : 97, code);
        }

        ColourDepth _depth;
        const qicad::Project* _project;
        const qicad::Stylesheet& _stylesheet;
        mutable std::map<std::string, std::string> _styles;
    };

    /// Whether what `check` measures is how far apart two things are.
    bool separates(qicad::drc::Check check) {
        using qicad::drc::Check;
        return check == Check::Clearance || check == Check::HoleClearance || check == Check::PhysicalHoleClearance || check == Check::HoleToHole ||
               check == Check::CopperEdgeClearance || check == Check::PhysicalClearance;
    }

    /// `group` as it is listed: its nets in full, on a line that names `file`, then each of its
    /// violations by where it is, its items in the order of those nets, by their short names.
    std::string groupText(const qicad::drc::ViolationGroup& group, const Painter& paint, const qicad::Board& board, const std::string& file,
                          const PositionWidths& widths) {
        namespace drc = qicad::drc;
        const Listing lead = listingOf(group.violations.front());
        const std::vector<std::string> leaves = drc::netLeaves(group.nets);
        const auto itemsOf = [&](const drc::Violation& violation) {
            std::vector<const drc::ViolationItem*> items;
            items.reserve(violation.items.size());
            for (const auto& item : violation.items) {
                items.push_back(&item);
            }
            std::ranges::stable_sort(items, {}, [](const drc::ViolationItem* item) { return std::string_view(item->net); });
            if (items.empty()) {
                return std::string("the board");
            }
            std::string out;
            for (std::size_t i = 0; i < items.size(); ++i) {
                out += i == 0 ? "" : i + 1 == items.size() ? " and " : ", ";
                if (!items[i]->net.empty()) {
                    // A group of what is nothing to do with nets names none, so its items' own.
                    const auto net = std::ranges::find(group.nets, items[i]->net);
                    const std::string leaf = net != group.nets.end() ? leaves[static_cast<std::size_t>(net - group.nets.begin())]
                                                                     : drc::netLeaves(std::span<const std::string>(&items[i]->net, 1)).front();
                    out += paint.net(items[i]->net, leaf) + " ";
                }
                out += drc::itemName(*items[i], board);
            }
            return out;
        };
        // What sets a violation apart from the group's label.
        const auto noteOf = [&](const drc::Violation& violation) {
            if (violation.exclusion && violation.exclusion->comment) {
                return " (excluded: " + *violation.exclusion->comment + ")";
            }
            return listingOf(violation) == lead ? std::string() : " (" + paint.label(listingOf(violation)) + ")";
        };

        std::ostringstream text;
        text << file << ": " << paint.label(lead) << ": " << drc::groupTitle(group);
        if (!group.nets.empty()) {
            text << " in " << drc::describeNets(group.nets, [&](const std::string& net, const std::string& name) { return paint.net(net, name); });
        }
        text << ":\n";
        for (const auto& violation : group.violations) {
            // What is of the project, not the board, has no place on it.
            const std::string place = violation.locations.empty()
                                          ? std::string(4, ' ')
                                          : std::format("    ({:>{}}, {:>{}}) ", shownCoordinate(violation.locations.front().point.x()), widths.x,
                                                        shownCoordinate(violation.locations.front().point.y()), widths.y);
            if (const auto* missing = std::get_if<drc::MissingProfile>(&violation.detail)) {
                text << place << "net class " << missing->netClass << " names tuning profile " << missing->profile << ", which the project has not got";
            } else {
                text << place << itemsOf(violation);
            }
            const std::vector<std::string> layers = drc::layersOf(violation);
            for (std::size_t i = 0; i < layers.size(); ++i) {
                text << (i == 0 ? " on " : i + 1 == layers.size() ? " and " : ", ") << paint.layer(layers[i], drc::layerName(layers[i], board));
            }
            text << noteOf(violation) << '\n';
            if (const auto* problem = std::get_if<drc::PadProblem>(&violation.detail)) {
                text << std::string(place.size(), ' ') << '(' << drc::to_string(problem->condition) << ")\n";
            }
            if (const auto* assertion = std::get_if<drc::FailedAssertion>(&violation.detail)) {
                text << std::string(place.size(), ' ') << '(' << assertion->expression << ")\n";
            }
            if (const auto* fault = std::get_if<drc::NetTieFault>(&violation.detail)) {
                text << std::string(place.size(), ' ') << "(net tie " << drc::describe(*fault) << ")\n";
            }
            if (const auto* outline = std::get_if<drc::OutlineProblem>(&violation.detail)) {
                text << std::string(place.size(), ' ') << '(' << drc::to_string(outline->condition) << ")\n";
            }
            if (const auto* disallowed = std::get_if<drc::DisallowedKind>(&violation.detail)) {
                text << std::string(place.size(), ' ') << '(' << qicad::customRules::to_string(disallowed->kind) << " not allowed)\n";
            }
            if (violation.measurement) {
                const drc::MeasurementText figures = drc::measurementText(*violation.measurement);
                const std::string margin(place.size(), ' ');
                text << margin
                          << std::format("({}: {}, {}: {})\n", separates(violation.check) ? "clearance" : "measured", figures.measured,
                                         violation.measurement->maximum ? "at most" : "required", figures.required)
                          << margin << "Required by " << figures.source << '\n';
            }
        }
        return std::move(text).str();
    }

    /// What is listed of `report`, errors first, then warnings, and in each group by
    /// layer, in the board's order, then by x and then y as they are shown.
    std::vector<std::pair<Listing, std::string>> boardIssues(const qicad::drc::Report& report, const qicad::Board& board, const fs::path& input, bool all,
                                                             const Painter& paint) {
        namespace drc = qicad::drc;
        const PositionWidths widths = positionWidths(board, report);
        const std::string file = input.filename().string();
        std::map<std::string, std::size_t> layerOrder;
        for (const auto& layer : board.layers()) {
            layerOrder.try_emplace(layer.name, layerOrder.size());
        }
        const auto rank = [&](const drc::Violation& violation) {
            const drc::Location location = violation.locations.empty() ? drc::Location{} : violation.locations.front();
            // No layer, or one the board does not list, comes after those it does.
            const auto found = location.layer ? layerOrder.find(*location.layer) : layerOrder.end();
            const std::size_t layer = found == layerOrder.end() ? layerOrder.size() : found->second;
            return std::tuple{listingOf(violation), layer, std::lround(location.point.x() * 100.0), std::lround(location.point.y() * 100.0)};
        };
        std::vector<drc::ViolationGroup> groups = drc::groupViolations(report);
        for (auto& group : groups) {
            if (!all) {
                std::erase_if(group.violations, [](const drc::Violation& violation) { return listingOf(violation) > Listing::Warning; });
            }
            std::ranges::stable_sort(group.violations, {}, rank);
        }
        std::erase_if(groups, [](const drc::ViolationGroup& group) { return group.violations.empty(); });
        std::ranges::stable_sort(groups, {}, [](const drc::ViolationGroup& group) { return listingOf(group.violations.front()); });
        std::vector<std::pair<Listing, std::string>> out;
        for (const auto& group : groups) {
            out.emplace_back(listingOf(group.violations.front()), groupText(group, paint, board, file, widths));
        }
        return out;
    }

    /// How `report`'s zones were measured.
    std::string_view fillsMeasured(const qicad::drc::Report& report) {
        return report.measured == qicad::drc::MeasuredFills::Latest ? "measured the zone fills stored in the board" : "filled the zones first";
    }

    /// A line for each check that `report`, a board's or a schematic's, says did not run.
    std::string notRun(const auto& report) {
        std::string out;
        for (const auto& skipped : report.skipped) {
            out += std::format("not run: {} ({})\n", to_string(skipped.check), to_string(skipped.reason));
        }
        return out;
    }

    /// Logs, under `--verbose`, each check that `report`, of `input`, says did not
    /// run, unless `all`, when the report lists them itself.
    void logNotRun(const Logger& logger, const fs::path& input, const auto& report, bool all) {
        if (all) {
            return;
        }
        for (const auto& skipped : report.skipped) {
            logger.debug("{}: not run: {} ({})", input.string(), to_string(skipped.check), to_string(skipped.reason));
        }
    }

    /// Writes `report` for people.
    void printReport(const qicad::drc::Report& report, const qicad::Board& board, const fs::path& input, bool all, const Painter& paint) {
        namespace drc = qicad::drc;
        for (const auto& [listing, text] : boardIssues(report, board, input, all, paint)) {
            std::cout << text << '\n';
        }
        if (all) {
            std::cout << notRun(report);
        }
        const drc::Totals counted = drc::totals(report);
        const std::size_t checks = drc::allChecks().size();
        std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run; {}\n", input.filename().string(),
                                 counted.errors, counted.warnings, counted.ignored, counted.excluded, checks - report.skipped.size(), checks,
                                 fillsMeasured(report));
    }

    /// Whether what standard output is given is coloured.
    bool coloured(qicad::detail::logging::Colour colour) {
        namespace logging = qicad::detail::logging;
        return colour == logging::Colour::Always || (colour == logging::Colour::Automatic && logging::wantsColour(stdout));
    }

    /// What checking a file, or several, comes to.
    struct Checked {
        /// The exit status.
        int status = boardClean;
        /// For `--json`, what was found in each file that could be checked.
        std::vector<qicad::Json> reports;

        void add(Checked other) {
            status = std::max(status, other.status);
            std::ranges::move(other.reports, std::back_inserter(reports));
        }
    };

    /// The one report of a project's check, gathered from all that is checked of it.
    class ProjectReport {
    public:
        ProjectReport(fs::path project, const CheckOptions& asked) : _project(std::move(project)), _asked(asked) {}

        /// Adds an issue as it is listed, of no `listing` if it is for information.
        /// `block` is whether it takes several lines, set apart by blank ones.
        void list(std::optional<Listing> listing, std::string text, bool block) {
            _listed.push_back({rank(listing), block, std::move(text)});
        }

        /// Adds an issue for `--json`, found in a `kind` (`schematic`, `board`,
        /// `symbol` or `footprint`) of `file`.
        void encode(std::optional<Listing> listing, std::string_view kind, const fs::path& file, qicad::Json issue) {
            issue["found_in"] = std::string(kind);
            issue["file"] = file.string();
            _encoded.emplace_back(rank(listing), std::move(issue));
        }

        /// Adds what was found of a schematic or board: for `--json`, the violations
        /// of `encoded`, which are those of `report`.
        void addRules(std::string_view kind, const fs::path& file, const auto& report, const auto& totals, std::size_t checks, qicad::Json encoded) {
            _errors += totals.errors;
            _warnings += totals.warnings;
            _ignored += totals.ignored;
            _excluded += totals.excluded;
            _checks += checks;
            _checksRun += checks - report.skipped.size();
            _notRun += notRun(report);
            if (!_asked.json) {
                return;
            }
            qicad::Json about{{"file", file.string()}};
            for (auto& [key, value] : encoded.items()) {
                if (key == "violations") {
                    auto violation = report.violations.begin();
                    for (auto& issue : value) {
                        encode(listingOf(*violation++), kind, file, std::move(issue));
                    }
                } else if (key == "skipped") {
                    for (auto& skipped : value) {
                        skipped["found_in"] = std::string(kind);
                        _skipped.push_back(std::move(skipped));
                    }
                } else if (key == "warnings") {
                    for (const auto& warning : value) {
                        _readWarnings.push_back(qicad::Json{{"file", file.string()}, {"message", warning}});
                    }
                } else if (key == "fills" || key == "sheets") {
                    about[key] = std::move(value);
                }
            }
            _checked[std::string(kind)] = std::move(about);
        }

        /// Notes what a board's zones were measured as.
        void measured(std::string_view fills) { _fills = fills; }

        /// Adds how much was found of `count` things of `kind`, `symbols` or `footprints`.
        void addCounts(const std::string& kind, std::size_t count, std::size_t errors, std::size_t warnings, std::size_t information) {
            _errors += errors;
            _warnings += warnings;
            _information += information;
            _checked[kind] = count;
        }

        /// Adds, for `--json`, the findings of `one`, a symbol or footprint as
        /// LibraryCheck encodes it, of `file`, with the `references` it has there.
        void addFindings(std::string_view kind, const std::string& name, const fs::path& file, qicad::Json one, const std::vector<std::string>& references = {}) {
            for (auto& finding : one["findings"]) {
                // Named as the rules' violations have them.
                qicad::Json issue = std::move(finding);
                for (const auto& [from, to] : {std::pair{"message", "description"}, std::pair{"level", "severity"}}) {
                    if (issue.contains(from)) {
                        issue[to] = std::move(issue[from]);
                        issue.erase(from);
                    }
                }
                const std::string severity = issue["severity"].get<std::string>();
                issue[std::string(kind)] = name;
                if (!references.empty()) {
                    issue["references"] = references;
                }
                encode(severity == "error"     ? std::optional(Listing::Error)
                       : severity == "warning" ? std::optional(Listing::Warning)
                                               : std::nullopt,
                       kind, file, std::move(issue));
            }
            for (const auto& warning : one["warnings"]) {
                _readWarnings.push_back(qicad::Json{{"file", file.string()}, {std::string(kind), name}, {"message", warning}});
            }
        }

        /// Writes the report, or for `--json` returns it with `status`, which says
        /// whether everything could be checked.
        [[nodiscard]] Checked finish(int status) {
            const bool complete = status != couldNotCheck;
            if (_asked.json) {
                std::ranges::stable_sort(_encoded, {}, &std::pair<int, qicad::Json>::first);
                qicad::Json issues = qicad::Json::array();
                for (auto& [order, issue] : _encoded) {
                    issues.push_back(std::move(issue));
                }
                qicad::Json out{{"project", _project.string()}, {"complete", complete}};
                out["totals"] = qicad::Json{
                    {"errors", _errors}, {"warnings", _warnings}, {"information", _information}, {"ignored", _ignored}, {"excluded", _excluded}};
                out["checked"] = std::move(_checked);
                out["issues"] = std::move(issues);
                out["skipped"] = std::move(_skipped);
                out["warnings"] = std::move(_readWarnings);
                return {.status = status, .reports = {std::move(out)}};
            }
            // Those of a line each come before those of several.
            std::ranges::stable_sort(_listed, {}, [](const Listed& each) { return std::pair{each.rank, each.block}; });
            bool apart = true;
            for (const Listed& each : _listed) {
                if (each.block && !apart) {
                    std::cout << '\n';
                }
                std::cout << each.text << (each.block ? "\n" : "");
                apart = each.block;
            }
            if (_asked.all) {
                std::cout << _notRun;
            }
            std::cout << std::format("{}: {} error(s), {} warning(s), ", _project.filename().string(), _errors, _warnings);
            if (_information > 0) {
                std::cout << _information << " for information, ";
            }
            std::cout << std::format("{} ignored, {} excluded; {} of {} rule checks run, and {} symbol(s) and {} footprint(s) checked", _ignored, _excluded,
                                     _checksRun, _checks, _checked.value("symbols", std::size_t{0}), _checked.value("footprints", std::size_t{0}));
            if (!_fills.empty()) {
                std::cout << "; " << _fills;
            }
            std::cout << (complete ? "\n" : "; not everything could be checked\n");
            return {.status = status};
        }

    private:
        /// An issue as the report lists it.
        struct Listed {
            int rank = 0;
            bool block = false;
            std::string text;
        };

        /// Where an issue comes in the report: information after warnings.
        static int rank(std::optional<Listing> listing) {
            return !listing ? 2 : *listing <= Listing::Warning ? static_cast<int>(*listing) : static_cast<int>(*listing) + 1;
        }

        fs::path _project;
        const CheckOptions& _asked;
        std::vector<Listed> _listed;
        std::vector<std::pair<int, qicad::Json>> _encoded;
        qicad::Json _checked = qicad::Json::object();
        qicad::Json _skipped = qicad::Json::array();
        qicad::Json _readWarnings = qicad::Json::array();
        std::string _notRun;
        std::string _fills;
        std::size_t _errors = 0;
        std::size_t _warnings = 0;
        std::size_t _information = 0;
        std::size_t _ignored = 0;
        std::size_t _excluded = 0;
        std::size_t _checks = 0;
        std::size_t _checksRun = 0;
    };

    /// Checks the design rules of the board of `context`, read from `input`, and
    /// writes what it finds, or adds it to `project`'s report if given.
    Checked checkBoard(qicad::ProjectContext& context, const fs::path& input, const CheckOptions& asked, ProjectReport* project = nullptr) {
        namespace drc = qicad::drc;
        Checked out;
        qicad::Board& board = *context.board;

        // Filling first is the job's, whose report says that it did.
        std::optional<drc::Report> own;
        std::shared_ptr<const drc::Report> report;
        if (asked.refill) {
            const StageTimer checking("fill zones and check design rules");
            board.setStandardInputs(context, asked.kicadQuirks);
            auto checked = board.runJob<qicad::board::JobKind::DesignRules>();
            if (!checked) {
                logError(drcLogger, input, checked.error());
                return {.status = couldNotCheck};
            }
            report = std::move(*checked);
        } else {
            drc::RuleSet ruleSet = board.designRules(context);
            ruleSet.kicadQuirks = asked.kicadQuirks;
            auto checked = timed("check design rules", [&] { return board.checkDesignRulesAndWait(std::move(ruleSet), context.boardEnvironment()); });
            if (!checked) {
                logError(drcLogger, input, checked.error());
                return {.status = couldNotCheck};
            }
            report = std::make_shared<const drc::Report>(std::move(*checked));
        }
        for (const auto& warning : report->warnings) {
            drcLogger.warning("{}: {}", input.string(), warning.message);
        }
        logNotRun(drcLogger, input, *report, asked.all);
        const Painter paint(coloured(asked.colour) ? terminalDepth() : ColourDepth::None, context.project.get(), *context.environment.stylesheet);
        if (project != nullptr) {
            project->addRules("board", input, *report, drc::totals(*report), drc::allChecks().size(),
                              asked.json ? drc::encode(*report, board) : qicad::Json::object());
            project->measured(fillsMeasured(*report));
            if (!asked.json) {
                for (auto& [listing, text] : boardIssues(*report, board, input, asked.all, paint)) {
                    project->list(listing, std::move(text), /*block=*/true);
                }
            }
        } else if (asked.json) {
            qicad::Json encoded{{"board", input.string()}};
            encoded.update(drc::encode(*report, board));
            out.reports.push_back(std::move(encoded));
        } else if (asked.rpt) {
            drc::ReportFileOptions about;
            about.boardName = input.filename().string();
            about.created = localTimeNow();
            about.checks = board.designRules(context).checks;
            about.all = asked.all;
            std::cout << drc::reportFile(*report, board, about);
        } else {
            printReport(*report, board, input, asked.all, paint);
        }
        out.status = drc::totals(*report).errors > 0 ? boardHasErrors : boardClean;
        return out;
    }

    /// Gives `root` the libraries that `asked` finds for its project.
    void findLibraries(OpenSchematic& root, const CheckOptions& asked) {
        using enum qicad::libraryTable::Kind;
        qicad::Environment& environment = root.context.environment;
        environment.symbolLibraries =
            openLibraries<qicad::SymbolLibraries>(Symbol, root.projectPath(), environment.project, asked, asked.symbolLibraryTable);
        environment.footprintLibraries =
            openLibraries<qicad::FootprintLibraries>(Footprint, root.projectPath(), environment.project, asked, asked.footprintLibraryTable);
    }

    /// Checks the electrical rules of the project of `root`, found from `input`,
    /// and writes what it finds, or adds it to `project`'s report if given.
    Checked checkSchematic(const OpenSchematic& root, const fs::path& input, const CheckOptions& asked, ProjectReport* project = nullptr) {
        namespace erc = qicad::erc;
        Checked out;
        const qicad::Schematic& schematic = root.schematic;
        const qicad::Environment environment = root.environment();
        auto checked = timed("check electrical rules", [&] { return schematic.checkElectricalRulesAndWait(environment); });
        if (!checked) {
            logError(ercLogger, input, checked.error());
            return {.status = couldNotCheck};
        }
        const erc::Report& report = *checked;
        for (const auto& warning : report.warnings) {
            ercLogger.warning("{}: {}", input.string(), warning.message);
        }
        logNotRun(ercLogger, input, report, asked.all);
        if (project != nullptr) {
            project->addRules("schematic", root.path, report, erc::totals(report), erc::allChecks().size(),
                              asked.json ? erc::encode(report) : qicad::Json::object());
        }
        if (project != nullptr && asked.json) {
            // All of it is there.
        } else if (asked.json) {
            qicad::Json encoded{{"schematic", root.path.string()}};
            encoded.update(erc::encode(report));
            out.reports.push_back(std::move(encoded));
        } else if (asked.rpt || asked.rptJson) {
            erc::ReportFileOptions about;
            about.schematicName = root.path.filename().string();
            about.created = localTimeNow();
            about.checks = schematic.electricalRules(environment).checks;
            about.exclusions = asked.all;
            about.units = asked.units;
            if (asked.rpt) {
                std::cout << erc::reportFile(report, about);
            } else {
                std::cout << erc::reportJson(report, about).dump(4) << '\n';
            }
        } else {
            const Painter paint(coloured(asked.colour) ? terminalDepth() : ColourDepth::None, environment.project, *environment.stylesheet);
            const std::string file = input.filename().string();
            for (const auto& group : erc::bySheet(report)) {
                for (const std::size_t index : group.violations) {
                    const erc::Violation& violation = report.violations[index];
                    const Listing listing = listingOf(violation);
                    if (!asked.all && listing > Listing::Warning) {
                        continue;
                    }
                    const qicad::Point2d at = violation.locations.empty() ? qicad::Point2d{} : violation.locations.front().point;
                    std::string line = std::format("{}: {}: ({}, {}) on {}: {}\n", file, paint.label(listing), shownCoordinate(at.x()), shownCoordinate(at.y()),
                                                   report.sheets[group.sheet].name, erc::describe(violation));
                    if (project != nullptr) {
                        project->list(listing, std::move(line), /*block=*/false);
                    } else {
                        std::cout << line;
                    }
                }
            }
            if (asked.all && project == nullptr) {
                std::cout << notRun(report);
            }
            if (project == nullptr) {
                const erc::Totals counted = erc::totals(report);
                const std::size_t checks = erc::allChecks().size();
                std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run\n", file, counted.errors,
                                         counted.warnings, counted.ignored, counted.excluded, checks - report.skipped.size(), checks);
            }
        }
        out.status = erc::totals(report).errors > 0 ? boardHasErrors : boardClean;
        return out;
    }

    // --- checking libraries ---------------------------------------------------------------

    /// What checking one symbol or footprint after another comes to.
    class LibraryCheck {
    public:
        /// Of `kind`, `symbols` or `footprints`.  What is found is added to `project`'s
        /// report if given, and else written.
        LibraryCheck(const CheckOptions& options, std::string kind, ProjectReport* project = nullptr)
            : asked(options), _project(project), _paint(coloured(options.colour) ? terminalDepth() : ColourDepth::None, nullptr, _stylesheet), _kind(std::move(kind)) {}

        /// Notes that something of what was asked could not be checked.
        void fail() { _failed = true; }

        void startFile(const fs::path& path) {
            _file = path;
            _encoded = qicad::Json::array();
        }

        /// Notes what was found of the symbol or footprint named `name`.
        void checked(const std::string& name, const std::vector<qicad::Error>& warnings, const std::function<qicad::Json()>& encoded) {
            ++_count;
            for (const auto& warning : warnings) {
                checkLogger.warning("{}: {}: {}", _file.string(), name, warning.message);
            }
            if (asked.json) {
                qicad::Json one{{"name", name}};
                one.update(encoded());
                _encoded.push_back(std::move(one));
            }
        }

        /// Writes a finding, whose text is `what`.  `listing` is none for information.
        void found(const std::string& name, std::optional<Listing> listing, const std::string& what) {
            (!listing ? _information : *listing == Listing::Error ? _errors : _warnings) += 1;
            if (asked.json) {
                return;
            }
            std::string line =
                std::format("{}: {}: {}: {}\n", directoryName(_file).string(), listing ? _paint.label(*listing) : "information", name, what);
            if (_project != nullptr) {
                _project->list(listing, std::move(line), /*block=*/false);
            } else {
                std::cout << line;
            }
        }

        /// For `--json`, what was found since startFile(), or since this was last asked.
        [[nodiscard]] qicad::Json encoded() { return std::exchange(_encoded, qicad::Json::array()); }

        /// Notes that all of the file has been looked at.
        void finishFile() {
            if (asked.json) {
                _files.push_back(qicad::Json{{"file", _file.string()}, {_kind, encoded()}});
            }
        }

        /// Writes the end of the list.  Returns what it all comes to.
        [[nodiscard]] Checked finish() {
            if (_project != nullptr) {
                _project->addCounts(_kind, _count, _errors, _warnings, _information);
            } else if (!asked.json) {
                std::cout << std::format("{} {}(s) checked: {} error(s), {} warning(s)", _count, _kind.substr(0, _kind.size() - 1), _errors, _warnings);
                if (_information > 0) {
                    std::cout << std::format(", {} for information", _information);
                }
                std::cout << '\n';
            }
            return {.status = _failed ? couldNotCheck : _errors > 0 ? boardHasErrors : boardClean, .reports = std::move(_files)};
        }

        const CheckOptions& asked;

    private:
        ProjectReport* _project;
        qicad::Stylesheet _stylesheet;
        Painter _paint;
        std::string _kind;
        fs::path _file;
        qicad::Json _encoded = qicad::Json::array();
        std::vector<qicad::Json> _files;
        std::size_t _count = 0;
        std::size_t _errors = 0;
        std::size_t _warnings = 0;
        std::size_t _information = 0;
        bool _failed = false;
    };

    /// Notes what the Symbol Checker found of the symbol named `name`.
    void noteSymbol(const std::string& name, const qicad::symbolChecker::Report& report, LibraryCheck& out) {
        namespace symbolChecker = qicad::symbolChecker;
        out.checked(name, report.warnings, [&] { return symbolChecker::encode(report); });
        for (const auto& finding : report.findings) {
            out.found(name, finding.level() == symbolChecker::Level::Warning ? std::optional(Listing::Warning) : std::nullopt, symbolChecker::describe(finding));
        }
    }

    /// Checks the symbols `names` of the library `library`, read from `input`:
    /// those asked for, if any are.
    template <class Library>
    void checkSymbols(const fs::path& input, const Library& library, const std::vector<std::string>& names, LibraryCheck& out) {
        const auto& wanted = out.asked.symbols;
        for (const std::string& name : wanted) {
            if (!std::ranges::contains(names, name)) {
                checkLogger.error("{}: it has no symbol named {}", input.string(), name);
                out.fail();
            }
        }
        for (const std::string& name : names) {
            if (!wanted.empty() && !std::ranges::contains(wanted, name)) {
                continue;
            }
            const auto report = qicad::symbolChecker::check(name, [&](std::string_view parent) { return library.find(parent); },
                                                            {out.asked.release, out.asked.gridSpacing});
            if (!report) {
                logError(checkLogger, input, report.error());
                out.fail();
                continue;
            }
            noteSymbol(name, *report, out);
        }
        out.finishFile();
    }

    /// Checks the symbols of the library at `input`: a file, a directory of them
    /// or one file of such a directory, whose symbols can extend its others.
    void checkSymbolLibrary(const fs::path& input, const qicad::ReadOptions& options, LibraryCheck& out) {
        out.startFile(input);
        std::error_code error;
        const auto readDirectory = [&](const fs::path& path) -> std::optional<qicad::SymbolLibraryDirectory> {
            auto library = timed("read " + path.string(), [&] { return qicad::SymbolLibraryDirectory::read(path, options); });
            if (!library) {
                logError(readLogger, path, library.error());
                out.fail();
                return std::nullopt;
            }
            logDiagnostics(path, *library);
            return std::move(library->value);
        };
        if (fs::is_directory(input, error)) {
            if (const auto library = readDirectory(input)) {
                for (const auto& failure : library->failures()) {
                    logError(readLogger, input / failure.fileName, failure.error);
                    out.fail();
                }
                checkSymbols(input, *library, library->symbolNames(), out);
            }
            return;
        }
        const fs::path directory = fs::absolute(input, error).parent_path();
        if (fs::exists(input, error) && directory.extension() == qicad::symbolLibraryDirectorySuffix) {
            const auto library = readDirectory(directory);
            if (!library) {
                return;
            }
            const auto unread = std::ranges::find(library->failures(), input.filename().string(), &qicad::symbolLibraryDirectory::MemberFailure::fileName);
            if (unread != library->failures().end()) {
                logError(readLogger, input, unread->error);
                out.fail();
                return;
            }
            std::vector<std::string> names = library->symbolNames();
            std::erase_if(names, [&](const std::string& name) {
                const auto* member = library->memberOf(name);
                return member == nullptr || member->fileName != input.filename().string();
            });
            checkSymbols(input, *library, names, out);
            return;
        }
        auto library = timed("read " + input.string(), [&] { return qicad::SymbolLibrary::read(input, options); });
        if (!library) {
            logError(readLogger, input, library.error());
            out.fail();
            return;
        }
        logDiagnostics(input, *library);
        std::vector<std::string> names;
        for (const auto& entry : library->value.symbols()) {
            if (const auto* symbol = std::get_if<qicad::Symbol>(&entry)) {
                names.push_back(symbol->libraryId());
            }
        }
        checkSymbols(input, library->value, names, out);
    }

    /// How the Footprint Checker is to check, as `asked`.
    qicad::footprintChecker::Options footprintOptions(const CheckOptions& asked) {
        qicad::footprintChecker::Options out;
        out.release = asked.release;
        out.maskExpansion = asked.maskExpansion.value_or(0.0);
        return out;
    }

    /// What is wrong with `footprint`, a line for each finding of `report`.
    std::vector<std::string> footprintFindings(const qicad::footprintChecker::Report& report, const qicad::board::FootprintContent& footprint) {
        std::vector<std::string> out;
        for (const auto& finding : report.findings) {
            out.push_back(std::format("({}, {}) {}", shownCoordinate(finding.position.x()), shownCoordinate(finding.position.y()),
                                      qicad::footprintChecker::describe(finding, footprint)));
        }
        return out;
    }

    /// Notes what the Footprint Checker found of `footprint`, named `name`.
    void noteFootprint(const std::string& name, const qicad::board::FootprintContent& footprint, const qicad::footprintChecker::Report& report,
                       LibraryCheck& out) {
        out.checked(name, report.warnings, [&] { return qicad::footprintChecker::encode(report, footprint); });
        const std::vector<std::string> findings = footprintFindings(report, footprint);
        for (std::size_t each = 0; each < findings.size(); ++each) {
            out.found(name, report.findings[each].severity == qicad::Severity::Error ? Listing::Error : Listing::Warning, findings[each]);
        }
    }

    void checkFootprint(const std::string& name, const qicad::board::FootprintContent& footprint, const qicad::Environment& environment, LibraryCheck& out) {
        noteFootprint(name, footprint, qicad::footprintChecker::check(footprint, environment, footprintOptions(out.asked)), out);
    }

    /// Checks the footprint at `input`, or those of the library there.
    void checkFootprints(const fs::path& input, const qicad::ReadOptions& options, LibraryCheck& out) {
        const qicad::Environment environment;
        out.startFile(input);
        std::error_code error;
        if (fs::is_directory(input, error)) {
            auto library = timed("read " + input.string(), [&] { return qicad::FootprintLibrary::read(input, options); });
            if (!library) {
                logError(readLogger, input, library.error());
                out.fail();
                return;
            }
            logDiagnostics(input, *library);
            for (const auto& failure : library->value.failures()) {
                logError(readLogger, failure.path, failure.error);
                out.fail();
            }
            for (const auto& item : library->value.items()) {
                checkFootprint(item.name, item.file, environment, out);
            }
        } else {
            auto footprint = timed("read " + input.string(), [&] { return qicad::Footprint::read(input, options); });
            if (!footprint) {
                logError(readLogger, input, footprint.error());
                out.fail();
                return;
            }
            logDiagnostics(input, *footprint);
            checkFootprint(input.stem().string(), footprint->value.content(), environment, out);
        }
        out.finishFile();
    }

    // --- checking projects ----------------------------------------------------------------

    /// Checks the symbols placed on the sheets of `root`'s project, as the sheets
    /// hold them, each different definition once.
    void checkUsedSymbols(const OpenSchematic& root, LibraryCheck& out, ProjectReport& project) {
        std::set<const qicad::Schematic*> seen;
        std::map<std::string, std::vector<const qicad::Symbol*>> checked;
        // The sheets read are kept by the context's cache.
        const auto checkSheet = [&](const qicad::Schematic& document, const fs::path& path) {
            if (!seen.insert(&document).second) {
                return;
            }
            out.startFile(path);
            for (const auto& item : document.items()) {
                const auto* placed = qicad::getIf<qicad::schematic::SymbolInstanceItem>(&item);
                const qicad::Symbol* symbol = placed != nullptr ? document.librarySymbol(*placed) : nullptr;
                if (symbol == nullptr) {
                    continue;
                }
                auto& alike = checked[symbol->libraryId()];
                if (std::ranges::any_of(alike, [&](const qicad::Symbol* other) { return other == symbol || *other == *symbol; })) {
                    continue;
                }
                alike.push_back(symbol);
                noteSymbol(symbol->libraryId(), qicad::symbolChecker::check(*symbol, {out.asked.release, out.asked.gridSpacing}), out);
            }
            for (auto& one : out.encoded()) {
                const std::string name = one["name"].get<std::string>();
                project.addFindings("symbol", name, path, std::move(one));
            }
        };
        const auto& schematics = root.context.schematics;
        for (std::size_t index = 0; index < schematics.size(); ++index) {
            // Sheets that cannot be read are the electrical rules check's to report.
            schematics[index].schematic->forEachSheet(
                root.context.schematicEnvironment(index),
                [&](const qicad::Schematic& document, const qicad::SchematicSheet& sheet) { checkSheet(document, sheet.filePath.value_or(schematics[index].path)); },
                [](const std::string&, const qicad::Error&) {});
        }
    }

    /// Footprints named `libraryId` in which the same was found.
    struct AlikeFootprints {
        std::string libraryId;
        std::vector<std::string> findings;
        std::vector<std::string> references;
        qicad::board::FootprintContent footprint;
        qicad::footprintChecker::Report report;
    };

    /// `Lib:R_0603 (R1, R2 and 5 more)`.
    std::string shownName(const AlikeFootprints& alike) {
        constexpr std::size_t most = 3;
        const auto& references = alike.references;
        std::string out;
        for (std::size_t each = 0; each < std::min(references.size(), most); ++each) {
            out += (each == 0 ? "" : ", ") + references[each];
        }
        if (references.size() > most) {
            out += std::format(" and {} more", references.size() - most);
        }
        const std::string name = alike.libraryId.empty() ? "footprint" : alike.libraryId;
        return out.empty() ? name : std::format("{} ({})", name, out);
    }

    /// Checks the footprints placed on the board of `context`, read from `input`,
    /// those of one library footprint in which the same is found together.
    /// Returns the library footprints they are.
    std::set<std::string> checkPlacedFootprints(const qicad::ProjectContext& context, const fs::path& input, LibraryCheck& out, ProjectReport& project) {
        const qicad::Environment environment = context.boardEnvironment();
        qicad::footprintChecker::Options options = footprintOptions(out.asked);
        options.onBoard = true;
        if (!out.asked.maskExpansion && context.board->setup()) {
            options.maskExpansion = context.board->setup()->padToMaskClearance.value_or(0.0);
        }
        // Those on the back are checked as seen on the front, as their library has them.
        qicad::Board board{*context.board};
        std::vector<qicad::board::Item> back;
        for (const auto& item : board.items()) {
            if (const auto* placed = qicad::getIf<qicad::board::FootprintInstanceItem>(&item); placed != nullptr && placed->layer() == "B.Cu") {
                back.push_back(item);
            }
        }
        if (const auto flipped = board.transaction("Flip", [&](auto& changed) { changed.flipItems(back, qicad::Axis::Y); }); !flipped) {
            logError(checkLogger, input, flipped.error());
            out.fail();
        }
        std::set<std::string> names;
        std::vector<AlikeFootprints> found;
        for (const auto& item : board.items()) {
            const auto* placed = qicad::getIf<qicad::board::FootprintInstanceItem>(&item);
            if (placed == nullptr) {
                continue;
            }
            names.insert(placed->footprint.libraryId);
            auto report = qicad::footprintChecker::check(placed->footprint, environment, options);
            auto findings = footprintFindings(report, placed->footprint);
            auto alike = std::ranges::find_if(
                found, [&](const AlikeFootprints& other) { return other.libraryId == placed->footprint.libraryId && other.findings == findings; });
            if (alike == found.end()) {
                found.push_back({placed->footprint.libraryId, std::move(findings), {}, placed->footprint, std::move(report)});
                alike = std::prev(found.end());
            }
            if (std::string reference = placed->reference(environment); !reference.empty()) {
                alike->references.push_back(std::move(reference));
            }
        }
        out.startFile(input);
        for (const AlikeFootprints& alike : found) {
            noteFootprint(shownName(alike), alike.footprint, alike.report, out);
            for (auto& one : out.encoded()) {
                project.addFindings("footprint", alike.libraryId, input, std::move(one), alike.references);
            }
        }
        return names;
    }

    /// Checks the footprints that symbols of `root`'s project name, as their
    /// libraries have them, but for those `placed`.
    void checkAssignedFootprints(const OpenSchematic& root, std::set<std::string> placed, LibraryCheck& out, ProjectReport& project) {
        const auto& context = root.context;
        const auto& libraries = context.environment.footprintLibraries;
        if (!libraries) {
            return;
        }
        for (std::size_t index = 0; index < context.schematics.size(); ++index) {
            const auto& top = context.schematics[index];
            const qicad::Environment environment = context.schematicEnvironment(index);
            for (const auto& [symbol, sheet] : top.schematic->allItems<qicad::schematic::ItemType::SymbolInstance>(environment)) {
                const std::string name = symbol.onBoard ? symbol.field("Footprint", sheet.path, environment).value_or("") : "";
                if (name.empty() || !placed.insert(name).second) {
                    continue;
                }
                const fs::path file = sheet.filePath.value_or(top.path);
                const auto footprint = libraries->find(name);
                if (!footprint) {
                    // The electrical rules check says which are not there.
                    if (footprint.error().problem == qicad::footprintLibraries::Problem::Unreadable) {
                        checkLogger.error("{}: {}: {}", file.string(), name, footprint.error().message);
                        out.fail();
                    }
                    continue;
                }
                out.startFile(file);
                checkFootprint(name, (*footprint)->content(), environment, out);
                for (auto& one : out.encoded()) {
                    project.addFindings("footprint", name, file, std::move(one));
                }
            }
        }
    }

    /// Checks the schematics and board of the project at `input`, and the symbols
    /// and footprints they use, and writes one report of all that it finds.
    Checked checkProject(const fs::path& input, const qicad::ReadOptions& options, const CheckOptions& asked) {
        // First by itself, as all the rest needs it.
        if (const auto project = qicad::Project::read(input, options); !project) {
            logError(readLogger, input, project.error());
            return {.status = couldNotCheck};
        }
        ProjectReport report(input, asked);
        int status = boardClean;
        const auto note = [&](const Checked& checked) { status = std::max(status, checked.status); };

        std::optional<OpenSchematic> root;
        qicad::ProjectContextOptions opening;
        opening.read = options;
        auto schematics = openSchematicProject(input, opening, checkLogger);
        bool found = !schematics;
        if (!schematics) {
            status = couldNotCheck;
        } else {
            for (const auto& [file, error] : schematics->warnings) {
                if (std::error_code unseen; !fs::exists(file, unseen) && file.extension() == ".kicad_sch") {
                    logError(readLogger, file, error);
                    status = couldNotCheck;
                }
            }
            if (schematics->schematics.empty()) {
                checkLogger.info("{}: no schematic was found for it", input.string());
            } else {
                fs::path path = schematics->schematics.front().path;
                qicad::Schematic schematic{*schematics->schematics.front().schematic};
                root.emplace(std::move(*schematics), std::move(path), std::move(schematic));
                if (asked.libraries) {
                    findLibraries(*root, asked);
                }
                found = true;
                note(checkSchematic(*root, input, asked, &report));
            }
        }

        std::optional<qicad::ProjectContext> context;
        const fs::path boardPath = fs::path(input).replace_extension(".kicad_pcb");
        if (std::error_code unseen; !fs::exists(boardPath, unseen)) {
            checkLogger.info("{}: no board was found for it", input.string());
        } else {
            found = true;
            context = openBoard(boardPath, boardOptions(options, input, asked.rules), /*readBefore=*/true);
            note(context ? checkBoard(*context, boardPath, asked, &report) : Checked{.status = couldNotCheck});
        }
        if (!found) {
            checkLogger.error("{}: it has no schematic and no board to check", input.string());
            return {.status = couldNotCheck};
        }

        if (root) {
            LibraryCheck symbols(asked, "symbols", &report);
            checkUsedSymbols(*root, symbols, report);
            note(symbols.finish());
        }
        LibraryCheck footprints(asked, "footprints", &report);
        std::set<std::string> placed;
        if (context) {
            placed = checkPlacedFootprints(*context, boardPath, footprints, report);
        }
        if (root) {
            checkAssignedFootprints(*root, std::move(placed), footprints, report);
        }
        note(footprints.finish());
        return report.finish(status);
    }

    // --- the command ----------------------------------------------------------------------

    /// What `check` can be given.
    enum class Checkable {
        Schematic,
        Board,
        Symbols,
        Footprints,
        Project
    };

    /// What is at `path`, by its suffix, or by what is in it for a directory with
    /// neither library's.  None if it is nothing to check.
    std::optional<Checkable> checkableAt(const fs::path& path) {
        const fs::path extension = directoryName(path).extension();
        std::error_code error;
        if (extension == ".kicad_sch") {
            return Checkable::Schematic;
        }
        if (extension == ".kicad_pcb") {
            return Checkable::Board;
        }
        if (extension == ".kicad_pro") {
            return Checkable::Project;
        }
        if (extension == ".kicad_sym" || extension == qicad::symbolLibraryDirectorySuffix) {
            return Checkable::Symbols;
        }
        if (extension == ".kicad_mod" || extension == ".pretty") {
            return Checkable::Footprints;
        }
        for (const auto& entry : fs::directory_iterator(path, error)) {
            if (entry.path().extension() == ".kicad_mod") {
                return Checkable::Footprints;
            }
            if (entry.path().extension() == ".kicad_sym") {
                return Checkable::Symbols;
            }
        }
        return std::nullopt;
    }

    /// Runs `check` with `args`.  Returns its exit status.
    int check(std::vector<std::string_view> args, qicad::ReadOptions options) {
        using enum Checkable;
        constexpr std::string_view command = "check";
        CheckOptions asked;
        std::vector<fs::path> files;
        // The options given that only some kinds of file use.
        std::vector<std::pair<std::string_view, std::set<Checkable>>> particular;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const std::string_view option = args[i];
            const bool more = i + 1 < args.size();
            const auto only = [&](std::set<Checkable> kinds) {
                particular.emplace_back(option, std::move(kinds));
            };
            if (option == "--json") {
                asked.json = true;
            } else if (option == "--rpt") {
                asked.rpt = true;
            } else if (option == "--rpt-json") {
                asked.rptJson = true;
            } else if (option == "--colour" && more) {
                namespace logging = qicad::detail::logging;
                const std::string_view when = args[++i];
                if (when != "auto" && when != "always" && when != "never") {
                    return wrongArguments(command, std::format("--colour takes auto, always or never, not {}", when));
                }
                asked.colour = when == "auto" ? logging::Colour::Automatic : when == "always" ? logging::Colour::Always : logging::Colour::Never;
            } else if (option == "--all") {
                only({Schematic, Board, Project});
                asked.all = true;
            } else if (option == "--project" && more) {
                only({Schematic, Board, Project});
                asked.project = fs::path(args[++i]);
            } else if (option == "--units" && more) {
                only({Schematic});
                const std::string_view units = args[++i];
                if (units != "mm" && units != "in" && units != "mils") {
                    return wrongArguments(command, std::format("--units takes mm, in or mils, not {}", units));
                }
                asked.units = units == "mm" ? qicad::erc::ReportUnits::Millimetres : units == "in" ? qicad::erc::ReportUnits::Inches : qicad::erc::ReportUnits::Mils;
            } else if (option == "--sym-lib-table" && more) {
                only({Schematic, Project});
                asked.symbolLibraryTable = fs::path(args[++i]);
            } else if (option == "--fp-lib-table" && more) {
                only({Schematic, Project});
                asked.footprintLibraryTable = fs::path(args[++i]);
            } else if (option == "--var" && more) {
                only({Schematic, Project});
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return wrongArguments(command, std::format("--var takes NAME=VALUE, not {}", assignment));
                }
                asked.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
            } else if (option == "--no-libraries") {
                only({Schematic, Project});
                asked.libraries = false;
            } else if (option == "--refill-zones") {
                only({Board, Project});
                asked.refill = true;
            } else if (option == "--rules" && more) {
                only({Board, Project});
                asked.rules = fs::path(args[++i]);
            } else if (option == "--kicad-quirk" && more) {
                only({Board, Project});
                const auto quirk = qicad::drc::kicadQuirk(args[++i]);
                if (!quirk) {
                    return wrongArguments(command, std::format("{} is not one of KiCad's quirks", args[i]));
                }
                asked.kicadQuirks.insert(*quirk);
            } else if (option == "--kicad-quirks") {
                only({Board, Project});
                const auto all = qicad::drc::allKiCadQuirks();
                asked.kicadQuirks.insert(all.begin(), all.end());
            } else if (option == "--kicad" && more) {
                only({Symbols, Footprints, Project});
                const std::string_view release = args[++i];
                if (release != "10" && release != "11") {
                    return wrongArguments(command, std::format("--kicad takes 10 or 11, not {}", release));
                }
                asked.release = release == "10" ? qicad::CheckerRelease::KiCad10 : qicad::CheckerRelease::KiCad11;
            } else if (option == "--symbol" && more) {
                only({Symbols});
                asked.symbols.emplace_back(args[++i]);
            } else if (option == "--grid" && more) {
                only({Symbols, Project});
                const auto spacing = decimal(args[++i]);
                if (!spacing || !(*spacing > 0.0)) {
                    return wrongArguments(command, std::format("--grid takes a spacing in millimetres, not {}", args[i]));
                }
                asked.gridSpacing = *spacing;
            } else if (option == "--mask-expansion" && more) {
                only({Footprints, Project});
                asked.maskExpansion = decimal(args[++i]);
                if (!asked.maskExpansion) {
                    return wrongArguments(command, std::format("--mask-expansion takes a length in millimetres, not {}", args[i]));
                }
            } else if (option.starts_with("--")) {
                return wrongArguments(command, unknownOption(option, !more));
            } else {
                files.emplace_back(option);
            }
        }

        if (files.empty()) {
            // A project is enough by itself, as for other commands.
            if (!asked.project) {
                return wrongArguments(command, "give a schematic, board, symbol, footprint, library or project to check");
            }
            files.push_back(*asked.project);
            if (files.front().extension() != ".kicad_pro") {
                return wrongArguments(command, std::format("{} does not end in .kicad_pro, so give what to check too", files.front().string()));
            }
        }
        std::vector<Checkable> kinds;
        for (const fs::path& file : files) {
            const auto kind = checkableAt(file);
            if (!kind) {
                return wrongArguments(command, std::format("{} is not a schematic, board, symbol, footprint, library or project", file.string()));
            }
            if (*kind == Project && asked.project && file != *asked.project) {
                return wrongArguments(command, std::format("give one project, not both {} and {}", file.string(), asked.project->string()));
            }
            kinds.push_back(*kind);
        }
        for (const auto& [option, users] : particular) {
            if (std::ranges::none_of(kinds, [&](Checkable kind) { return users.contains(kind); })) {
                return wrongArguments(command, std::format("{} does nothing for what is to be checked", option));
            }
        }
        if (int{asked.json} + int{asked.rpt} + int{asked.rptJson} > 1) {
            return wrongArguments(command, "give only one of --json, --rpt and --rpt-json");
        }
        if (asked.rpt && (kinds.size() != 1 || (kinds.front() != Schematic && kinds.front() != Board))) {
            return wrongArguments(command, "--rpt writes a report on one schematic or board");
        }
        if (asked.rptJson && (kinds.size() != 1 || kinds.front() != Schematic)) {
            return wrongArguments(command, "--rpt-json writes a report on one schematic");
        }

        qicad::detail::logging::setColour(asked.colour);
        Checked out;
        LibraryCheck symbols(asked, "symbols");
        LibraryCheck footprints(asked, "footprints");
        for (std::size_t each = 0; each < files.size(); ++each) {
            const fs::path& file = files[each];
            switch (kinds[each]) {
                case Schematic: {
                    auto root = openSchematic(file, asked.project, options, ercLogger);
                    if (root && asked.libraries) {
                        findLibraries(*root, asked);
                    }
                    out.add(root ? checkSchematic(*root, file, asked) : Checked{.status = couldNotCheck});
                    break;
                }
                case Board: {
                    auto context = openBoard(file, boardOptions(options, asked.project, asked.rules));
                    out.add(context ? checkBoard(*context, file, asked) : Checked{.status = couldNotCheck});
                    break;
                }
                case Symbols:
                    checkSymbolLibrary(file, options, symbols);
                    break;
                case Footprints:
                    checkFootprints(file, options, footprints);
                    break;
                case Project:
                    out.add(checkProject(file, options, asked));
                    break;
            }
        }
        if (std::ranges::contains(kinds, Symbols)) {
            out.add(symbols.finish());
        }
        if (std::ranges::contains(kinds, Footprints)) {
            out.add(footprints.finish());
        }
        if (asked.json && files.size() > 1) {
            std::cout << qicad::Json{{"files", std::move(out.reports)}}.dump(2) << '\n';
        } else if (asked.json && !out.reports.empty()) {
            std::cout << out.reports.front().dump(2) << '\n';
        }
        return out.status;
    }

    // --- changing the schematics of a project ----------------------------------------------

    const Logger annotateLogger("annotate");
    const Logger pagesLogger("pages");

    /// Says so if `root` has no project, whose other sheets may have what it is
    /// given, and whose name it is recorded under.
    void warnWithoutProject(const OpenSchematic& root, const Logger& logger) {
        if (!root.context.project) {
            logger.warning("{}: no project was found for it: only its own hierarchy is looked at, for a project named {} (--project names another)",
                           root.path.string(), root.projectPath().stem().string());
        }
    }

    /// A schematic to be written in place, and how.
    struct InPlaceWrite {
        fs::path path;
        const qicad::Schematic* schematic = nullptr;
        qicad::WriteOptions options;
    };

    /// The KiCad releases this library writes for, oldest first: a schematic
    /// read in the format of one of them is written in that release's newest
    /// format, and one newer than all of them in the current format.
    constexpr std::array inPlaceReleases = {qicad::KiCadRelease::V10};

    /// How a command that edits the schematic `schematic` in place writes it:
    /// in the newest format of the KiCad major version it is in, so that an
    /// edit does not take it to a newer one, which only `upgrade` does.  None,
    /// having logged why, if it is older than every format written here, or
    /// is not writable in its own.
    std::optional<qicad::WriteOptions> inPlaceOptions(const fs::path& path, const qicad::Schematic& schematic, qicad::Validation validation, bool dryRun) {
        constexpr std::int64_t current = qicad::schematic::versions::current;
        const std::int64_t version = schematic.version();
        const std::int64_t oldest = qicad::formatVersions(inPlaceReleases.front()).schematic;
        if (version < oldest) {
            writeLogger.error("{}: format version {} is older than KiCad {}'s, {}, the oldest written here: `qicad upgrade` it first", path.string(),
                              version, static_cast<int>(inPlaceReleases.front()), oldest);
            return std::nullopt;
        }
        qicad::WriteOptions options{.validation = validation};
        const auto release = std::ranges::find_if(inPlaceReleases, [&](qicad::KiCadRelease r) { return version <= qicad::formatVersions(r).schematic; });
        if (release != inPlaceReleases.end()) {
            options.release = *release;
            const std::int64_t newest = qicad::formatVersions(*release).schematic;
            if (const auto refused = qicad::refusal(schematic.compatibility(*release), *release, validation)) {
                logError(writeLogger, path, *refused);
                return std::nullopt;
            }
            writeLogger.warning("{}: {} in KiCad {}'s format, version {}, which is out of date (the latest is {}): `qicad upgrade` is recommended",
                                path.string(), dryRun ? "would be written" : "written", static_cast<int>(*release), newest, current);
        } else if (version < current) {
            writeLogger.warning("{}: {} from format version {} to {}, which older programs may not read", path.string(),
                                dryRun ? "would be converted" : "converted", version, current);
        }
        return options;
    }

    /// The schematics to be written: `root`'s if it has been changed, and
    /// `sheets`, each as inPlaceOptions() says.  None, having logged why, if
    /// any cannot be.
    std::optional<std::vector<InPlaceWrite>> changedSchematics(const OpenSchematic& root, const std::vector<qicad::schematic::ChangedSheet>& sheets,
                                                               qicad::Validation validation, bool dryRun) {
        std::vector<InPlaceWrite> out;
        if (root.schematic.canUndo()) {
            out.push_back(InPlaceWrite{root.path, &root.schematic, {}});
        }
        for (const auto& sheet : sheets) {
            out.push_back(InPlaceWrite{sheet.path, sheet.schematic.get(), {}});
        }
        bool writable = true;
        for (auto& output : out) {
            auto options = inPlaceOptions(output.path, *output.schematic, validation, dryRun);
            if (!options) {
                writable = false;
                continue;
            }
            output.options = *options;
            if (const auto text = output.schematic->serialize(output.options); !text) {
                logError(writeLogger, output.path, text.error());
                writable = false;
            }
        }
        if (!writable) {
            return std::nullopt;
        }
        return out;
    }

    /// Logs the writing of `path`, counting it in `written`, or why it failed.
    bool wroteFile(const fs::path& path, const qicad::Result<void>& outcome, std::size_t& written) {
        if (!outcome) {
            logError(writeLogger, path, outcome.error());
            return false;
        }
        writeLogger.info("wrote {}", path.string());
        ++written;
        return true;
    }

    /// Writes `schematics`, counting them in `written`, until one fails.
    bool writeSchematics(const std::vector<InPlaceWrite>& schematics, std::size_t& written) {
        return std::ranges::all_of(schematics, [&](const InPlaceWrite& output) {
            return wroteFile(output.path, timed("write " + output.path.string(), [&] { return output.schematic->write(output.path, output.options); }),
                             written);
        });
    }

    /// The end of a command's summary.
    std::string writtenSummary(bool dryRun, std::size_t written) {
        return dryRun ? std::string("dry run, nothing written") : std::format("{} file(s) written", written);
    }

    /// What `annotate` is to do.
    struct AnnotateRequest {
        bool clear = false;
        bool dryRun = false;
        /// The sheet to look at, by its path as people read it or its instance
        /// path; none for the whole hierarchy.
        std::optional<std::string> sheet;
        std::optional<fs::path> project;  ///< Else the schematic's namesake.
        /// Its scope but for the path, which `sheet` gives.
        qicad::schematic::AnnotationOptions options;
    };

    /// Annotates the project whose file, or a top-level sheet's, is at `input`,
    /// or clears its annotation, writes the files that changes, and says what
    /// changed.
    /// Returns `annotate`'s exit status (as `check`'s).
    int annotateSchematic(const fs::path& input, const qicad::ReadOptions& options, AnnotateRequest request) {
        namespace erc = qicad::erc;
        using Extent = qicad::schematic::AnnotationScope::Extent;
        auto root = openSchematic(input, request.project, options, annotateLogger);
        if (!root) {
            return couldNotCheck;
        }
        warnWithoutProject(*root, annotateLogger);
        qicad::Schematic& schematic = root->schematic;
        const auto& project = root->context.project;
        const qicad::Environment environment = root->environment();

        qicad::schematic::AnnotationScope& scope = request.options.scope;
        if (request.sheet) {
            scope.extent = Extent::Sheet;
            scope.sheetPath = *request.sheet;
        }
        auto done = timed(request.clear ? "clear annotation" : "annotate",
                          [&] { return request.clear ? schematic.clearAnnotation(environment, scope) : schematic.annotate(environment, request.options); });
        if (!done) {
            logError(annotateLogger, input, done.error());
            return couldNotCheck;
        }
        for (const auto& warning : done->warnings) {
            annotateLogger.warning("{}: {}", input.string(), warning.message);
        }

        // Every file is made ready before any is written, and before what
        // changed is said: a schematic is written in its own major version's
        // format, and the project keeps its schemas' versions.
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        const auto schematics = changedSchematics(*root, done->sheets, options.validation, request.dryRun);
        if (!schematics) {
            return couldNotCheck;
        }
        const bool history = done->usedDesignators && project;
        if (history) {
            auto settings = project->schematicSettings().value_or(qicad::project::SchematicSettings{});
            settings.usedDesignators = done->usedDesignators;
            if (auto changed =
                    project->transaction("Annotate schematic", [&](qicad::Mutable<qicad::Project>& m) { m.setSchematicSettings(std::move(settings)); });
                !changed) {
                logError(writeLogger, root->projectPath(), changed.error());
                return couldNotCheck;
            }
            if (const auto text = project->serialize(writeOptions); !text) {
                logError(writeLogger, root->projectPath(), text.error());
                return couldNotCheck;
            }
        }

        // What changed, and what is still wrong.
        const std::string file = input.filename().string();
        for (const auto& change : done->changes) {
            std::cout << std::format("{}: ({}, {}) on {}: {} -> {}\n", file, shownCoordinate(change.position.x()), shownCoordinate(change.position.y()),
                                     change.sheetName, change.shownBefore, change.shownAfter);
        }
        const Painter paint(qicad::detail::logging::wantsColour(stdout) ? terminalDepth() : ColourDepth::None, environment.project, *environment.stylesheet);
        std::size_t errors = 0;
        for (const auto& problem : done->problems) {
            errors += problem.severity == qicad::Severity::Error ? 1 : 0;
            const auto& at = problem.locations.front();
            std::cout << std::format("{}: {}: ({}, {}) on {}: {}\n", file, paint.label(listingOf(problem)), shownCoordinate(at.point.x()),
                                     shownCoordinate(at.point.y()), done->sheetNames[at.sheet], erc::describe(problem));
        }

        std::size_t written = 0;
        if (!request.dryRun) {
            if (!writeSchematics(*schematics, written) ||
                (history && !wroteFile(root->projectPath(), project->write(root->projectPath(), writeOptions), written))) {
                return couldNotCheck;
            }
        }
        std::cout << std::format("{}: {} reference(s) changed, {} problem(s); {}\n", file, done->changes.size(), done->problems.size(),
                                 writtenSummary(request.dryRun, written));
        return errors > 0 ? boardHasErrors : boardClean;
    }

    /// Gives each sheet of the project whose file, or a top-level sheet's, is at
    /// `input` its own page number, writes the files that changes unless
    /// `dryRun`, and says what changed.
    /// Returns `renumberPages`'s exit status.
    int renumberPages(const fs::path& input, const qicad::ReadOptions& options, const std::optional<fs::path>& project, bool dryRun) {
        auto root = openSchematic(input, project, options, pagesLogger);
        if (!root) {
            return couldNotCheck;
        }
        warnWithoutProject(*root, pagesLogger);
        const auto done = timed("renumber pages", [&] { return root->schematic.renumberPages(root->environment()); });
        if (!done) {
            logError(pagesLogger, input, done.error());
            return couldNotCheck;
        }
        for (const auto& warning : done->warnings) {
            pagesLogger.warning("{}: {}", input.string(), warning.message);
        }
        const auto schematics = changedSchematics(*root, done->sheets, options.validation, dryRun);
        if (!schematics) {
            return couldNotCheck;
        }
        const std::string file = input.filename().string();
        for (const auto& change : done->changes) {
            const std::string before = change.before.value_or("");
            std::cout << std::format("{}: {}: {} -> {}\n", file, change.sheetName, before.empty() ? std::string("no page") : "page " + before, change.after);
        }
        std::size_t written = 0;
        if (!dryRun && !writeSchematics(*schematics, written)) {
            return couldNotCheck;
        }
        std::cout << std::format("{}: {} page number(s) changed; {}\n", file, done->changes.size(), writtenSummary(dryRun, written));
        return boardClean;
    }

    // --- changing placed symbols' fields ------------------------------------------------

    const Logger symbolsLogger("symbols");
    const Logger itemsLogger("items");

    /// Whether `a` and `b` are one file that exists.
    bool isFile(const fs::path& a, const fs::path& b) {
        std::error_code error;
        return fs::equivalent(a, b, error);
    }

    /// Whether the schematic at `input` is a sheet of the project of `root`: one
    /// of its top-level sheets, or below one.  Sheets below them that cannot be
    /// read are passed over.
    bool holdsSheet(const OpenSchematic& root, const fs::path& input) {
        const auto& schematics = root.context.schematics;
        for (std::size_t i = 0; i < schematics.size(); ++i) {
            bool found = isFile(schematics[i].path, input);
            schematics[i].schematic->forEachSheet(root.context.schematicEnvironment(i),
                                                  [&](const qicad::Schematic& /*document*/, const qicad::SchematicSheet& sheet) {
                                                      found = found || (sheet.filePath && isFile(*sheet.filePath, input));
                                                  });
            if (found) {
                return true;
            }
        }
        return false;
    }

    /// The schematic of the project that has the schematic at `input` as a
    /// sheet, read as `modifyItems` finds it; none, having logged why, if it
    /// cannot be.
    /// `logger` says what is found and wrong, and when `warnAlone`, that no
    /// project is.
    std::optional<OpenSchematic> projectHolding(const fs::path& input, const qicad::ReadOptions& options, const Logger& logger = symbolsLogger,
                                                   bool warnAlone = true) {
        bool alone = input.extension() == ".kicad_sch" && !fs::exists(fs::path(input).replace_extension(".kicad_pro"));
        if (alone) {
            qicad::ProjectContextOptions opening;
            opening.schematics = false;
            opening.read = options;
            const auto found = openSchematicProject(input, opening, logger);
            if (!found) {
                return std::nullopt;
            }
            alone = !found->project;
        }
        if (alone) {
            // Not a top-level sheet, so perhaps below one: our convention.
            std::error_code error;
            for (fs::path directory = fs::absolute(input, error).parent_path();; directory = directory.parent_path()) {
                std::vector<fs::path> projects;
                for (const auto& entry : fs::directory_iterator(directory, error)) {
                    if (entry.path().extension() == ".kicad_pro") {
                        projects.push_back(entry.path());
                    }
                }
                if (!projects.empty()) {
                    std::ranges::sort(projects);
                    std::vector<OpenSchematic> holding;
                    for (const fs::path& project : projects) {
                        auto root = openSchematic(project, std::nullopt, options, logger);
                        if (root && holdsSheet(*root, input)) {
                            holding.push_back(std::move(*root));
                        }
                    }
                    if (holding.size() > 1) {
                        logger.error("{}: {} projects in {} have it as a sheet, so there is no telling which it is changed in", input.string(),
                                            holding.size(), directory.string());
                        return std::nullopt;
                    }
                    if (holding.size() == 1) {
                        logger.info("{}: a sheet of {}", input.string(), holding.front().projectPath().string());
                        return std::move(holding.front());
                    }
                    break;
                }
                if (directory.empty() || directory == directory.root_path()) {
                    break;
                }
            }
        }
        auto root = openSchematic(input, std::nullopt, options, logger);
        if (root && warnAlone) {
            warnWithoutProject(*root, logger);
        }
        return root;
    }

    /// Whether `transform` replaces symbols, so needs their libraries.
    bool replacesSymbols(const qicad::schematic::SymbolTransform& transform) {
        if (const auto* attribute = std::get_if<qicad::schematic::AttributeTransform>(&transform)) {
            return attribute->attribute == "symbol" || attribute->attribute == "library" || attribute->attribute == "name";
        }
        if (const auto* all = qicad::getIf<qicad::schematic::MultiTransform>(&transform)) {
            return std::ranges::any_of(all->transforms, [](const auto& each) { return replacesSymbols(each); });
        }
        return false;
    }

    /// What `modifyItems` is to do with schematics.
    struct SymbolsRequest {
        qicad::schematic::ItemScope::Extent extent = qicad::schematic::ItemScope::Extent::Files;
        bool dryRun = false;
        /// The libraries replaced symbols are found in, as for `check`.
        CheckOptions libraries;
    };

    /// What a line of `modifyItems` calls the item `change` is of: a symbol or
    /// footprint by its reference, anything else by its type and name.
    template <class Change>
    std::string changedItemName(const Change& change) {
        const bool referenced = change.type == "SymbolInstance" || change.type == "FootprintInstance";
        if (!change.name.empty()) {
            return referenced ? change.name : std::format("{} '{}'", change.type, change.name);
        }
        if (change.uuid) {
            return referenced ? change.uuid->str() : std::format("{} {}", change.type, change.uuid->str());
        }
        return std::format("(a {} without a {}UUID)", change.type, referenced ? "reference or " : "");
    }

    /// Changes the items of schematics that `predicate` chooses, from `files`
    /// as `request` says, as `transform` says, writes the files that changes
    /// unless it is a dry run, and says what changed.
    /// Returns `modifyItems`'s exit status.
    int modifySchematicItems(const std::vector<std::string_view>& files, const qicad::ReadOptions& options, const qicad::modification::Predicate& predicate,
                             const qicad::modification::Transform& transform, const SymbolsRequest& request) {
        // The files of one project are changed together, from its schematic.
        struct Project {
            OpenSchematic root;
            qicad::schematic::ItemScope scope;
        };

        std::vector<Project> projects;
        bool ready = true;
        for (const std::string_view file : files) {
            const fs::path input(file);
            auto root = projectHolding(input, options, itemsLogger);
            if (!root) {
                ready = false;
                continue;
            }
            auto same = std::ranges::find_if(projects, [&](const Project& project) { return isFile(project.root.path, root->path); });
            if (same == projects.end()) {
                projects.push_back(Project{std::move(*root), {request.extent, {}}});
                same = projects.end() - 1;
            }
            if (input.extension() == ".kicad_sch") {
                same->scope.files.push_back(input);
            }
        }

        if (!ready) {
            itemsLogger.error("nothing written, as not every file could be read");
            return couldNotCheck;
        }

        // Every project is changed, and its files made ready, before any is
        // written.  The reports hold the sheets changed.
        std::vector<qicad::schematic::ItemModificationReport> reports;
        std::vector<InPlaceWrite> writes;
        std::string lines;
        std::size_t matched = 0;
        std::size_t changed = 0;
        for (Project& project : projects) {
            qicad::Environment environment = project.root.environment();
            if (replacesSymbols(transform)) {
                environment.symbolLibraries = openLibraries<qicad::SymbolLibraries>(
                    qicad::libraryTable::Kind::Symbol, project.root.projectPath(), environment.project, request.libraries,
                    request.libraries.symbolLibraryTable);
            }
            auto done = timed("modify items of " + project.root.path.string(),
                              [&] { return project.root.schematic.modifyItems(environment, predicate, transform, project.scope); });
            if (!done) {
                logError(itemsLogger, project.root.path, done.error());
                ready = false;
                continue;
            }
            for (const auto& warning : done->warnings) {
                itemsLogger.warning("{}: {}", project.root.path.string(), warning.message);
            }
            for (const auto& change : done->changes) {
                std::error_code error;
                const fs::path file = fs::proximate(change.file ? *change.file : project.root.path, error);
                lines += std::format("{}: {} on {}: {}: {} -> {}\n", file.string(), changedItemName(change), change.sheetName, change.field,
                                     change.before ? "'" + *change.before + "'" : std::string("(none)"),
                                     change.after ? "'" + *change.after + "'" : std::string("(none)"));
            }
            matched += done->matched;
            changed += done->changed;
            const auto schematics = changedSchematics(project.root, done->sheets, options.validation, request.dryRun);
            reports.push_back(std::move(*done));
            if (!schematics) {
                ready = false;
                continue;
            }
            writes.insert(writes.end(), schematics->begin(), schematics->end());
        }
        if (!ready) {
            itemsLogger.error("nothing written, as not every file could be changed");
            return couldNotCheck;
        }
        std::cout << lines;
        std::size_t written = 0;
        if (!request.dryRun && !writeSchematics(writes, written)) {
            return couldNotCheck;
        }
        std::cout << std::format("{} item(s) matched, {} changed; {}\n", matched, changed, writtenSummary(request.dryRun, written));
        return boardClean;
    }


    /// Whether `transform` replaces footprints, setting `@footprint`,
    /// `@library` or `@name`.
    bool replacesFootprints(const qicad::modification::Transform& transform) {
        if (const auto* attribute = std::get_if<qicad::modification::AttributeTransform>(&transform)) {
            return attribute->attribute == "footprint" || attribute->attribute == "library" || attribute->attribute == "name";
        }
        if (const auto* all = qicad::getIf<qicad::modification::MultiTransform>(&transform)) {
            return std::ranges::any_of(all->transforms, [](const auto& each) { return replacesFootprints(each); });
        }
        return false;
    }

    /// What `modifyItems` is to do with boards.
    struct FootprintsRequest {
        bool dryRun = false;
        std::optional<fs::path> project;  ///< Else each board's namesake.
        /// The libraries replaced footprints are found in, as for `exportStep`.
        CheckOptions libraries;
    };

    /// How a command that edits the board `board` in place writes it, as
    /// inPlaceOptions() writes a schematic.  None, having logged why, if it
    /// is older than every format written here, or is not writable in its
    /// own.
    std::optional<qicad::WriteOptions> inPlaceBoardOptions(const fs::path& path, const qicad::Board& board, qicad::Validation validation, bool dryRun) {
        constexpr std::int64_t current = qicad::board::versions::current;
        const std::int64_t version = board.version();
        const std::int64_t oldest = qicad::formatVersions(inPlaceReleases.front()).board;
        if (version < oldest) {
            writeLogger.error("{}: format version {} is older than KiCad {}'s, {}, the oldest written here: `qicad upgrade` it first", path.string(),
                              version, static_cast<int>(inPlaceReleases.front()), oldest);
            return std::nullopt;
        }
        qicad::WriteOptions options{.validation = validation};
        const auto release = std::ranges::find_if(inPlaceReleases, [&](qicad::KiCadRelease r) { return version <= qicad::formatVersions(r).board; });
        if (release != inPlaceReleases.end() && qicad::formatVersions(*release).board < current) {
            options.release = *release;
            const std::int64_t newest = qicad::formatVersions(*release).board;
            if (const auto refused = qicad::refusal(board.compatibility(*release), *release, validation)) {
                logError(writeLogger, path, *refused);
                return std::nullopt;
            }
            writeLogger.warning("{}: {} in KiCad {}'s format, version {}, which is out of date (the latest is {}): `qicad upgrade` is recommended",
                                path.string(), dryRun ? "would be written" : "written", static_cast<int>(*release), newest, current);
        } else if (version < current) {
            writeLogger.warning("{}: {} from format version {} to {}, which older programs may not read", path.string(),
                                dryRun ? "would be converted" : "converted", version, current);
        }
        return options;
    }

    /// Changes the items that `predicate` chooses on each of `files`, as
    /// `transform` says, writes the boards that changes unless it is a dry
    /// run, and says what changed.
    /// Returns `modifyItems`'s exit status.
    int modifyBoardItems(const std::vector<std::string_view>& files, const qicad::ReadOptions& options, const qicad::modification::Predicate& predicate,
                         const qicad::modification::Transform& transform, const FootprintsRequest& request) {
        struct Changed {
            fs::path path;
            qicad::Board board;
            qicad::WriteOptions options;
        };
        const bool replaces = replacesFootprints(transform);
        std::vector<Changed> changed;
        std::string lines;
        std::size_t matched = 0;
        std::size_t modified = 0;
        bool ready = true;
        for (const std::string_view file : files) {
            const fs::path input(file);
            auto context = openProject(input, boardOptions(options, request.project));
            if (!context) {
                ready = false;
                continue;
            }
            qicad::Board& board = *context->board;
            qicad::Environment environment = context->boardEnvironment();
            if (replaces) {
                environment.footprintLibraries = openLibraries<qicad::FootprintLibraries>(
                    qicad::libraryTable::Kind::Footprint, *environment.projectPath, environment.project, request.libraries,
                    request.libraries.footprintLibraryTable);
            }
            auto done = timed("modify items of " + input.string(), [&] { return board.modifyItems(environment, predicate, transform); });
            if (!done) {
                logError(itemsLogger, input, done.error());
                ready = false;
                continue;
            }
            for (const auto& warning : done->warnings) {
                itemsLogger.warning("{}: {}", input.string(), warning.message);
            }
            for (const auto& change : done->changes) {
                lines += std::format("{}: {}: {}: {} -> {}\n", input.string(), changedItemName(change), change.field,
                                     change.before ? "'" + *change.before + "'" : std::string("(none)"),
                                     change.after ? "'" + *change.after + "'" : std::string("(none)"));
            }
            matched += done->matched;
            modified += done->changed;
            if (!board.canUndo()) {
                continue;
            }
            auto writeOptions = inPlaceBoardOptions(input, board, options.validation, request.dryRun);
            if (!writeOptions) {
                ready = false;
                continue;
            }
            changed.push_back(Changed{input, std::move(board), *writeOptions});
        }
        if (!ready) {
            itemsLogger.error("nothing written, as not every board could be read and changed");
            return couldNotCheck;
        }
        std::cout << lines;
        std::size_t written = 0;
        if (!request.dryRun) {
            for (const Changed& each : changed) {
                if (!wroteFile(each.path, timed("write " + each.path.string(), [&] { return each.board.write(each.path, each.options); }), written)) {
                    return couldNotCheck;
                }
            }
        }
        std::cout << std::format("{} item(s) matched, {} changed; {}\n", matched, modified, writtenSummary(request.dryRun, written));
        return boardClean;
    }

    // --- synchronizing the schematic and the board ------------------------------------

    const Logger syncLogger("sync");

    std::string_view actionName(qicad::board::SchematicUpdateAction action) {
        using enum qicad::board::SchematicUpdateAction;
        switch (action) {
            case Add:
                return "add";
            case Replace:
                return "replace";
            case Delete:
                return "delete";
            case Unlink:
                return "unlink";
            case Change:
                break;
        }
        return "change";
    }

    std::string_view actionName(qicad::schematic::BoardUpdateAction action) {
        using enum qicad::schematic::BoardUpdateAction;
        switch (action) {
            case AddField:
                return "add field";
            case RemoveField:
                return "remove field";
            case RenameNet:
                return "rename net";
            case AddLabel:
                return "add label";
            case SwapUnit:
                return "swap unit";
            case SwapPins:
                return "swap pins";
            case Change:
                break;
        }
        return "change";
    }

    /// `file` as `updateBoard` and `updateSchematic` show it: relative to the
    /// working directory where it can be.
    std::string shownSyncPath(const fs::path& file) {
        std::error_code error;
        const fs::path shown = fs::proximate(file, error);
        return (error ? file : shown).string();
    }

    /// A line of `updateBoard` or `updateSchematic` for `change`, of `file`.
    template <class Change>
    std::string syncLine(const fs::path& file, const Change& change) {
        return std::format("{}: {} {}: {}: {} -> {}\n", shownSyncPath(file), actionName(change.action), changedItemName(change),
                           change.field.empty() ? std::string("-") : change.field,
                           change.before ? "'" + *change.before + "'" : std::string("(none)"),
                           change.after ? "'" + *change.after + "'" : std::string("(none)"));
    }

    /// The schematic or project that goes with the board at `board`: its
    /// namesake project, else its namesake schematic.
    fs::path namesakeOf(const fs::path& board) {
        const fs::path project = fs::path(board).replace_extension(".kicad_pro");
        return fs::exists(project) ? project : fs::path(board).replace_extension(".kicad_sch");
    }

    /// A line of `updateBoard` or `updateSchematic` for `warning`, of `file`,
    /// as `check` lists what it finds: at its footprint's position on
    /// the board, when it has one.
    std::string syncWarningLine(const Painter& paint, const fs::path& file, const qicad::UpdateWarning& warning) {
        const std::string at =
            warning.position ? std::format("({}, {}) ", shownCoordinate(warning.position->x()), shownCoordinate(warning.position->y())) : std::string();
        return std::format("{}: {}: {}{}\n", shownSyncPath(file), paint.label(Listing::Warning), at, warning.message);
    }

    /// What `updateBoard` is to do.
    struct UpdateBoardRequest {
        qicad::board::SchematicUpdateOptions options;
        std::optional<std::string> variant;
        /// The libraries added footprints come from, as for `exportStep`.
        CheckOptions libraries;
    };

    /// The board of the project of `root`: its namesake, else the root
    /// schematic's with no project.
    fs::path boardOfProject(const OpenSchematic& root) {
        return fs::path(root.context.project ? root.projectPath() : root.path).replace_extension(".kicad_pcb");
    }

    /// The files `updateBoard` and `updateSchematic` are given: a project or
    /// schematic, and a board, each if given.
    struct SyncFiles {
        std::optional<fs::path> design;
        std::optional<fs::path> board;
    };

    /// The files of `operands`, or what is wrong with them.
    std::variant<SyncFiles, std::string> syncFiles(const std::vector<std::string_view>& operands) {
        SyncFiles out;
        for (const auto operand : operands) {
            const fs::path path(operand);
            if (path.extension() == ".kicad_pcb" && !out.board) {
                out.board = path;
            } else if ((path.extension() == ".kicad_pro" || path.extension() == ".kicad_sch") && !out.design) {
                out.design = path;
            } else if (path.extension() == ".kicad_pcb" || path.extension() == ".kicad_pro" || path.extension() == ".kicad_sch") {
                return std::format("give one project or schematic and one board, not {} as well", path.string());
            } else {
                return std::format("{} is not a .kicad_pro, .kicad_sch or .kicad_pcb file", path.string());
            }
        }
        if (!out.design && !out.board) {
            return std::string("give a project, schematic or board");
        }
        if (!out.design) {
            out.design = namesakeOf(*out.board);
        }
        return out;
    }

    /// Updates the board at `given`, else the project's, from the schematic of
    /// the project at `schematicPath`, writes it unless it is a dry run, and
    /// says what changed, each change only under `--verbose`.  Returns
    /// `updateBoard`'s exit status.
    int updateBoard(const std::optional<fs::path>& given, const fs::path& schematicPath, const qicad::ReadOptions& options, const UpdateBoardRequest& request) {
        auto root = projectHolding(schematicPath, options, syncLogger);
        if (!root) {
            return couldNotCheck;
        }
        const fs::path boardPath = given ? *given : boardOfProject(*root);
        auto read = timed("read " + boardPath.string(), [&] { return qicad::Board::read(boardPath, options); });
        if (!read) {
            logError(readLogger, boardPath, read.error());
            return couldNotCheck;
        }
        logDiagnostics(boardPath, *read);
        qicad::Board board = std::move(read->value);
        qicad::Environment environment = root->environment();
        environment.boardPath = boardPath;
        environment.variant = request.variant;
        environment.footprintLibraries = openLibraries<qicad::FootprintLibraries>(qicad::libraryTable::Kind::Footprint, root->projectPath(),
                                                                                  environment.project, request.libraries,
                                                                                  request.libraries.footprintLibraryTable);
        auto report = timed("update " + boardPath.string(), [&] { return board.updateFromSchematic(root->schematic, environment, request.options); });
        if (!report) {
            logError(syncLogger, boardPath, report.error());
            return couldNotCheck;
        }
        const Painter paint(qicad::detail::logging::wantsColour(stdout) ? terminalDepth() : ColourDepth::None, environment.project, *environment.stylesheet);
        std::string lines;
        if (verbose) {
            for (const auto& change : report->changes) {
                lines += syncLine(boardPath, change);
            }
        }
        for (const auto& warning : report->warnings) {
            lines += syncWarningLine(paint, boardPath, warning);
        }
        std::size_t written = 0;
        if (board.canUndo()) {
            const auto writeOptions = inPlaceBoardOptions(boardPath, board, options.validation, request.options.dryRun);
            if (!writeOptions) {
                return couldNotCheck;
            }
            std::cout << lines;
            if (!request.options.dryRun &&
                !wroteFile(boardPath, timed("write " + boardPath.string(), [&] { return board.write(boardPath, *writeOptions); }), written)) {
                return couldNotCheck;
            }
        } else {
            std::cout << lines;
        }
        std::cout << std::format("{} change(s), {} footprint(s) added, {} warning(s); {}\n", report->changes.size(), report->added.size(),
                                 report->warnings.size(), writtenSummary(request.options.dryRun, written));
        return boardClean;
    }

    /// Updates the schematic of the project at `schematicPath` from the board
    /// at `given`, else the project's, writes the sheets that change (and the
    /// board, when it is relinked) unless it is a dry run, and says what
    /// changed, each change only under `--verbose`.  Returns `updateSchematic`'s
    /// exit status.
    int updateSchematic(const fs::path& schematicPath, const std::optional<fs::path>& given, const qicad::ReadOptions& options,
                        const qicad::schematic::BoardUpdateOptions& request) {
        auto root = projectHolding(schematicPath, options, syncLogger);
        if (!root) {
            return couldNotCheck;
        }
        const fs::path boardPath = given ? *given : boardOfProject(*root);
        auto read = timed("read " + boardPath.string(), [&] { return qicad::Board::read(boardPath, options); });
        if (!read) {
            logError(readLogger, boardPath, read.error());
            return couldNotCheck;
        }
        logDiagnostics(boardPath, *read);
        qicad::Board board = std::move(read->value);
        qicad::Environment environment = root->environment();
        environment.boardPath = boardPath;
        auto report = timed("update " + root->path.string(), [&] { return root->schematic.updateFromBoard(board, environment, request); });
        if (!report) {
            logError(syncLogger, root->path, report.error());
            return couldNotCheck;
        }
        const Painter paint(qicad::detail::logging::wantsColour(stdout) ? terminalDepth() : ColourDepth::None, environment.project, *environment.stylesheet);
        std::string lines;
        if (verbose) {
            for (const auto& change : report->changes) {
                lines += syncLine(change.file ? *change.file : root->path, change);
            }
        }
        for (const auto& warning : report->warnings) {
            // At a footprint's position, the board's coordinates.
            lines += syncWarningLine(paint, warning.position ? boardPath : root->path, warning);
        }
        if (report->board) {
            if (verbose) {
                for (const auto& change : report->board->changes) {
                    lines += syncLine(boardPath, change);
                }
            }
            for (const auto& warning : report->board->warnings) {
                lines += syncWarningLine(paint, boardPath, warning);
            }
        }
        const auto schematics = changedSchematics(*root, report->sheets, options.validation, request.dryRun);
        if (!schematics) {
            return couldNotCheck;
        }
        std::optional<qicad::WriteOptions> boardOptions;
        if (board.canUndo()) {
            boardOptions = inPlaceBoardOptions(boardPath, board, options.validation, request.dryRun);
            if (!boardOptions) {
                return couldNotCheck;
            }
        }
        std::cout << lines;
        std::size_t written = 0;
        if (!request.dryRun) {
            if (!writeSchematics(*schematics, written)) {
                return couldNotCheck;
            }
            if (boardOptions &&
                !wroteFile(boardPath, timed("write " + boardPath.string(), [&] { return board.write(boardPath, *boardOptions); }), written)) {
                return couldNotCheck;
            }
        }
        const std::size_t changes = report->changes.size() + (report->board ? report->board->changes.size() : 0);
        const std::size_t warnings = report->warnings.size() + (report->board ? report->board->warnings.size() : 0);
        std::cout << std::format("{} change(s), {} warning(s); {}\n", changes, warnings, writtenSummary(request.dryRun, written));
        return boardClean;
    }

    // --- assigning footprints ---------------------------------------------------------

    const Logger assignLogger("assign");

    /// The components of the project of `root` that go on the board, as its
    /// netlist has them (a component once, however many units it has); none,
    /// having logged why, if it cannot be made.
    std::optional<qicad::tool::FootprintSource> assignableComponents(const OpenSchematic* root, const CheckOptions& libraries) {
        const qicad::Environment environment = root->environment();
        auto netlist = timed("list components of " + root->path.string(), [&] { return root->schematic.netlist(environment); });
        if (!netlist) {
            logError(assignLogger, root->path, netlist.error());
            return std::nullopt;
        }
        qicad::tool::FootprintSource out;
        out.title = (root->context.project ? root->projectPath() : root->path).filename().string();
        for (const auto& component : netlist->components) {
            const bool offBoard = std::ranges::any_of(component.properties, [](const auto& property) { return property.name == "exclude_from_board"; });
            if (offBoard) {
                continue;
            }
            qicad::tool::AssignableComponent assignable;
            assignable.reference = component.reference;
            assignable.symbol = component.library + ":" + component.part;
            if (component.value != "~") {
                assignable.fields.emplace_back("Value", component.value);
            }
            for (const auto& field : component.fields) {
                if (field.name != "Footprint" && field.name != "Datasheet" && field.name != "Description") {
                    assignable.fields.emplace_back(field.name, field.text);
                }
            }
            assignable.footprint = component.footprint;
            out.components.push_back(std::move(assignable));
        }
        // The footprint libraries, as `check` finds them; each listed when first shown.
        auto found = openLibraries<qicad::FootprintLibraries>(qicad::libraryTable::Kind::Footprint, root->projectPath(),
                                                               environment.project, libraries, libraries.footprintLibraryTable);
        if (found) {
            for (const auto& library : found->libraries().libraries) {
                if (!library.hidden && library.availability == qicad::libraryTable::Availability::Available) {
                    out.catalogue.libraries.push_back(library.nickname());
                }
            }
            out.catalogue.footprints = [found](const std::string& nickname) {
                std::vector<std::string> names;
                const auto* library = found->libraries().find(nickname);
                auto members = library ? qicad::FootprintLibrary::list(fs::path(library->uri.text)) : std::unexpected(qicad::Error{});
                if (!members) {
                    assignLogger.warning("{}: {}", nickname, members.error().message);
                    return names;
                }
                for (const auto& member : *members) {
                    names.push_back(member.name);
                }
                return names;
            };
        }
        return out;
    }

    /// `count` of `what`, plural but for one: `2 files`.
    std::string countOf(std::size_t count, std::string_view what) {
        return std::format("{} {}{}", count, what, count == 1 ? "" : "s");
    }

    /// `text` quoted as a string of the language of placed symbols.
    std::string quotedString(std::string_view text) {
        std::string out = "'";
        for (const char c : text) {
            if (c == '\\' || c == '\'') {
                out += '\\';
            }
            out += c;
        }
        return out + "'";
    }

    /// Sets the Footprint field of each of `changes`' components, on every
    /// unit, in the project of `root`, as `modifyItems` would, and writes the
    /// files that changes.  Says what was written, or why nothing was.
    qicad::Result<std::string> saveFootprints(OpenSchematic& root, const std::vector<qicad::tool::FootprintChange>& changes, qicad::Validation validation) {
        // An unannotated reference names every component not yet numbered.
        for (const auto& change : changes) {
            if (change.reference.find('?') != std::string::npos) {
                return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument,
                                                    std::format("{} is not annotated: `qicad annotate` the schematic first", change.reference)});
            }
        }
        // `contains([REFERENCES], $(Reference))`, and the footprint for each in turn.
        std::map<std::string, std::vector<std::string>> byFootprint;
        std::vector<std::string> every;
        for (const auto& change : changes) {
            byFootprint[change.footprint].push_back(quotedString(change.reference));
            every.push_back(quotedString(change.reference));
        }
        const auto among = [](const std::vector<std::string>& references) {
            std::string list;
            for (const auto& reference : references) {
                list += (list.empty() ? "" : ", ") + reference;
            }
            return "contains([" + list + "], $(Reference))";
        };
        std::string value = "''";
        for (auto each = byFootprint.rbegin(); each != byFootprint.rend(); ++each) {
            value = std::format("{} if {} else {}", quotedString(each->first), among(each->second), value);
        }
        const auto predicate = qicad::schematic::parseItemPredicate("@type == \"SymbolInstance\" && " + among(every));
        if (!predicate) {
            return std::unexpected(predicate.error());
        }
        const auto transform = qicad::schematic::parseItemTransform("Footprint = " + value);
        if (!transform) {
            return std::unexpected(transform.error());
        }
        // The sheets as they are now: they may have been saved elsewhere since.
        qicad::Environment environment = root.environment();
        environment.schematicCache = std::make_shared<qicad::SchematicCache>();
        auto done = timed("set footprints in " + root.path.string(), [&] {
            return root.schematic.modifyItems(environment, *predicate, *transform, qicad::schematic::ItemScope{qicad::schematic::ItemScope::Extent::Project, {}});
        });
        if (!done) {
            return std::unexpected(done.error());
        }
        for (const auto& warning : done->warnings) {
            assignLogger.warning("{}: {}", root.path.string(), warning.message);
        }
        const auto writes = changedSchematics(root, done->sheets, validation, false);
        std::size_t written = 0;
        if (!writes || !writeSchematics(*writes, written)) {
            return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument,
                                                std::format("{} written; the log, shown on quitting, says why the rest could not be", countOf(written, "file"))});
        }
        return std::format("Saved {} for {}: {} written", countOf(byFootprint.size(), "footprint"), countOf(changes.size(), "component"),
                           countOf(written, "file"));
    }

    /// `assignFootprints`: the footprint assigner of FootprintAssigner.hpp on
    /// the components of the project with the schematic at `input`, saving
    /// with saveFootprints().  What is logged while it is on the terminal is
    /// held, and logged when it is left.  Returns the command's exit status.
    int assignFootprints(const fs::path& input, const qicad::ReadOptions& options, const CheckOptions& libraries) {
        auto root = projectHolding(input, options, assignLogger);
        if (!root) {
            return couldNotCheck;
        }
        auto source = assignableComponents(&*root, libraries);
        if (!source) {
            return couldNotCheck;
        }
        source->save = [&](const std::vector<qicad::tool::FootprintChange>& changes) { return saveFootprints(*root, changes, options.validation); };
        if (source->components.empty()) {
            assignLogger.error("{}: there are no components to give footprints to", input.string());
            return couldNotCheck;
        }
        struct Held {
            qicad::detail::logging::Level level;
            std::string component;
            std::string message;
        };
        std::vector<Held> held;
        bool unsaved = false;
        {
            auto terminal = qicad::tool::MenuTerminal::open();
            if (!terminal) {
                assignLogger.error("{}: {}", input.string(), terminal.error().message);
                return couldNotCheck;
            }
            qicad::detail::logging::setSink([&](const qicad::detail::logging::Record& record) {
                held.push_back(Held{record.level, std::string(record.component), std::string(record.message)});
            });
            unsaved = qicad::tool::runFootprintAssigner(*source, **terminal, **terminal);
            qicad::detail::logging::setSink({});
        }
        for (const auto& each : held) {
            qicad::detail::logging::write(each.level, each.component, each.message);
        }
        if (unsaved) {
            assignLogger.warning("{}: left with footprints given that are not saved", input.string());
        }
        return boardClean;
    }

    // --- settings ----------------------------------------------------------------------

    const Logger settingsLogger("settings");

    /// What `boardSetting` or `schematicSetting` is to do.
    struct SettingRequest {
        /// What is asked of the settings.
        enum class Verb { List, Get, Set, Unset, Interact };
        Verb verb = Verb::List;
        fs::path file;
        /// The setting; for `ls`, the start of those listed.
        std::string name;
        std::string value;
        std::optional<fs::path> project;
        bool dryRun = false;
        bool described = false;  ///< `ls --long`
        bool storedOnly = false;  ///< `ls --set`
        bool recursive = false;  ///< `ls --recursive`
    };

    /// `setting`'s value as `ls` shows it, with its unit.
    std::string shownSetting(const qicad::Setting& setting) {
        const auto value = setting.effectiveValue();
        if (!value) {
            return "(unset)";
        }
        std::string text = qicad::settingText(*value);
        if (value->is_string()) {
            text = value->dump();  // quoted, so that an empty string or one with spaces shows
        } else if (const auto name = qicad::choiceName(setting.description, *value)) {
            text = std::format("{} ({})", *name, text);  // a number standing for a name
        }
        if (!setting.description.unit.empty()) {
            text += " " + setting.description.unit;
        }
        return setting.value ? text : text + " (default)";
    }

    /// How many members of `setting`'s path `level` (`a.b`, or empty for the
    /// top) is; none when the setting is not at or below it.
    std::optional<std::size_t> depthBelow(const qicad::Setting& setting, std::string_view level) {
        if (level.empty()) {
            return 0;
        }
        std::string joined;
        const auto& path = setting.description.path;
        for (std::size_t i = 0; i < path.size(); ++i) {
            joined += (i == 0 ? "" : ".") + path[i];
            if (joined == level) {
                return i + 1;
            }
            if (joined.size() >= level.size() || !level.starts_with(joined + ".")) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    /// Lists `settings` as `request` says: those at the level it names (the
    /// top, without one), by their names there, each group below as one line
    /// saying how many it holds; or with `--recursive`, every one at or below it
    /// by its whole name.
    int listSettings(const std::vector<qicad::Setting>& settings, const SettingRequest& request) {
        const std::string_view level = request.name == "/" || request.name == "." ? std::string_view() : std::string_view(request.name);
        struct Row {
            std::string name;
            const qicad::Setting* setting = nullptr;  ///< None for a group.
            std::size_t held = 0;                     ///< A group's settings.
        };
        std::vector<Row> rows;
        bool any = false;
        for (const auto& setting : settings) {
            const auto depth = depthBelow(setting, level);
            if (!depth) {
                continue;
            }
            any = true;
            if (request.storedOnly && !setting.value) {
                continue;
            }
            const auto& path = setting.description.path;
            if (*depth == path.size() || request.recursive) {
                rows.push_back(Row{setting.description.name, &setting});
                continue;
            }
            const std::string& name = path[*depth];
            auto group = std::ranges::find_if(rows, [&](const Row& row) { return !row.setting && row.name == name; });
            if (*depth + 1 == path.size()) {
                rows.push_back(Row{name, &setting});
            } else if (group == rows.end()) {
                rows.push_back(Row{name, nullptr, 1});
            } else {
                ++group->held;
            }
        }
        if (!any) {
            settingsLogger.error("{}: there is no setting or group of settings named {}", request.file.string(), request.name);
            return couldNotCheck;
        }
        std::size_t width = 0;
        for (const Row& row : rows) {
            width = std::max(width, row.name.size());
        }
        for (const Row& row : rows) {
            if (!row.setting) {
                std::cout << std::format("{:<{}}  ({} setting{})\n", row.name, width, row.held, row.held == 1 ? "" : "s");
                continue;
            }
            const qicad::Setting& setting = *row.setting;
            std::cout << std::format("{:<{}}  {}\n", row.name, width, shownSetting(setting));
            if (request.described) {
                std::cout << std::format("{:<{}}  in the {}, {}{}{}\n", "", width, to_string(setting.description.file), setting.description.typeName(),
                                         setting.description.description.empty() ? "" : ": ", setting.description.description);
            }
        }
        return boardClean;
    }

    /// Does what `request` asks with the settings of `document`, read from
    /// `request.file` with readSettings(), and of `project`, read from
    /// `projectPath`.  When a setting changes, writes the file that changed:
    /// the document as `save` does, which says whether it could be (and for a
    /// dry run only checks that it could), and unless it is a dry run the
    /// project, keeping its schemas' versions.  Returns the command's exit status.
    template <class D, class Save>
    int runSetting(D& document, const std::unique_ptr<qicad::Project>& project, const fs::path& projectPath, const SettingRequest& request,
                   qicad::Validation validation, Save save) {
        qicad::Project* projectHere = project ? &*project : nullptr;
        const fs::path& input = request.file;
        if (request.verb == SettingRequest::Verb::List) {
            if (!project) {
                settingsLogger.info("{}: no project ({} is not there): its settings have their defaults", input.string(), projectPath.string());
            }
            return listSettings(document.settings(projectHere), request);
        }
        const auto before = document.setting(request.name, projectHere);
        if (!before) {
            logError(settingsLogger, input, before.error());
            return couldNotCheck;
        }
        if (request.verb == SettingRequest::Verb::Get) {
            const auto value = before->effectiveValue();
            if (!value) {
                settingsLogger.info("{}: {} is not set, and has no default", input.string(), request.name);
                return boardHasErrors;
            }
            std::cout << qicad::settingText(*value) << "\n";
            return boardClean;
        }
        std::optional<qicad::Json> value;
        if (request.verb == SettingRequest::Verb::Set) {
            auto parsed = qicad::parseSettingValue(before->description, request.value);
            if (!parsed) {
                settingsLogger.error("{}: {}: {}", input.string(), request.name, parsed.error().message);
                return couldNotCheck;
            }
            value = std::move(*parsed);
        }
        const bool inProject = before->description.file == qicad::SettingFile::Project;
        if (auto done = document.setSetting(request.name, value, projectHere); !done) {
            logError(settingsLogger, inProject ? projectPath : input, done.error());
            if (inProject && !project) {
                settingsLogger.info("name the project with --project");
            }
            return couldNotCheck;
        }
        const auto after = document.setting(request.name, projectHere);
        const auto text = [&](const std::optional<qicad::Json>& v) {
            const auto name = v && !v->is_string() ? qicad::choiceName(before->description, *v) : std::nullopt;
            return name ? std::format("{} ({})", *name, v->dump()) : v ? v->dump() : std::string("(none)");
        };
        const fs::path& changedFile = inProject ? projectPath : input;
        const bool changed = inProject ? project->canUndo() : document.canUndo();
        std::cout << std::format("{}: {}: {} -> {}\n", changedFile.string(), request.name, text(before->value), text(after ? after->value : std::nullopt));
        std::size_t written = 0;
        if (changed && !request.dryRun) {
            if (inProject) {
                const qicad::WriteOptions options{.validation = validation};
                if (!wroteFile(projectPath, timed("write " + projectPath.string(), [&] { return project->write(projectPath, options); }), written)) {
                    return couldNotCheck;
                }
            } else if (!save(document, value, written)) {
                return couldNotCheck;
            }
        } else if (changed && !inProject && !save(document, value, written)) {
            return couldNotCheck;
        }
        std::cout << (changed ? writtenSummary(request.dryRun, written) : std::string("unchanged, nothing written")) << "\n";
        return boardClean;
    }

    /// Saves the setting `request` changed in `changed`, read with
    /// readSettings(), into its file as writeSettings() does, in the format
    /// `writeOptions` gives (none: it cannot be, as has been logged); else,
    /// when that would be another format version than the file's, reads the
    /// whole document, changes the setting there and writes it all.  (Only a
    /// schematic between KiCad 10's format and the newest is.)  For a dry
    /// run only says whether it could be.  Returns whether it was.
    template <class D, class WriteOptionsFor>
    bool saveSettings(const SettingRequest& request, const D& changed, const std::optional<qicad::Json>& value, const qicad::ReadOptions& options,
                      std::size_t& written, WriteOptionsFor writeOptionsFor) {
        const fs::path& path = request.file;
        const auto writeOptions = writeOptionsFor(changed);
        if (!writeOptions) {
            return false;
        }
        if (request.dryRun) {
            return true;
        }
        auto saved = timed("write settings of " + path.string(), [&] { return changed.writeSettings(path, *writeOptions); });
        if (saved || saved.error().code != qicad::ErrorCode::ConversionRefused) {
            return wroteFile(path, saved, written);
        }
        settingsLogger.info("{}, so it is all read and written", saved.error().message);
        auto read = timed("read " + path.string(), [&] { return D::read(path, options); });
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        D whole = std::move(read->value);
        if (auto done = whole.setSetting(request.name, value); !done) {
            logError(settingsLogger, path, done.error());
            return false;
        }
        // Of the same format version, so written as its settings would have been.
        return wroteFile(path, timed("write " + path.string(), [&] { return whole.write(path, *writeOptions); }), written);
    }

    /// `interact`: the menu of SettingsMenu.hpp on the settings of `document`,
    /// read from `request.file` with readSettings(), and of `project`, read
    /// from `projectPath`.  Saving writes the document as writeSettings() does,
    /// in the format `writeOptionsFor` gives (else, when that would be another
    /// format version than the file's, reading it whole, changing the settings
    /// changed there and writing it all), and the project, keeping its
    /// schemas' versions.  Returns the command's exit status.
    template <class D, class WriteOptionsFor>
    int interactSettings(D& document, const std::unique_ptr<qicad::Project>& project, const fs::path& projectPath, const SettingRequest& request,
                         const qicad::ReadOptions& options, WriteOptionsFor writeOptionsFor) {
        const fs::path& path = request.file;
        // Found, and what they warn of said, before the terminal is taken.
        const auto writeOptions = writeOptionsFor(document);
        if (!writeOptions) {
            return couldNotCheck;
        }
        if (!project) {
            settingsLogger.info("{}: no project ({} is not there): its settings have their defaults", path.string(), projectPath.string());
        }
        qicad::Project* projectHere = project ? &*project : nullptr;
        auto savedDocument = document.content();
        auto savedProject = project ? std::optional(project->content()) : std::nullopt;
        std::vector<std::string> changedHere;  // the document's settings changed, by name
        std::size_t written = 0;

        qicad::tool::SettingsSource source;
        source.title = std::format("{}  ·  {}", path.filename().string(), project ? "project " + projectPath.filename().string() : "no project");
        source.descriptions = D::settingDescriptions();
        source.settings = [&] { return document.settings(projectHere); };
        source.set = [&](const std::string& name, const std::optional<qicad::Json>& value) -> qicad::Result<void> {
            const auto before = document.setting(name, projectHere);
            const bool inProject = before && before->description.file == qicad::SettingFile::Project;
            auto done = document.setSetting(name, value, projectHere);
            if (!done && inProject && !project) {
                done.error().message += std::format(": there is no {}; name one with --project", projectPath.filename().string());
            }
            if (done && before && !inProject && !std::ranges::contains(changedHere, name)) {
                changedHere.push_back(name);
            }
            return done;
        };
        source.undo = [&](qicad::SettingFile file) { return file == qicad::SettingFile::Project ? project && project->undo() : document.undo(); };
        source.redo = [&](qicad::SettingFile file) { return file == qicad::SettingFile::Project ? project && project->redo() : document.redo(); };
        source.modified = [&] { return document.content() != savedDocument || (project && project->content() != *savedProject); };
        source.complete = [&](qicad::SettingDescription& description) { qicad::addProjectChoices(description, project ? &*project : nullptr); };
        source.save = [&]() -> qicad::Result<std::string> {
            std::vector<std::string> wrote;
            if (document.content() != savedDocument) {
                if (writeOptions->release) {
                    if (auto refused = qicad::refusal(document.compatibility(*writeOptions->release), *writeOptions->release, options.validation)) {
                        return std::unexpected(*refused);
                    }
                }
                auto saved = document.writeSettings(path, *writeOptions);
                if (!saved && saved.error().code == qicad::ErrorCode::ConversionRefused) {
                    auto read = D::read(path, options);
                    if (!read) {
                        return std::unexpected(read.error());
                    }
                    D whole = std::move(read->value);
                    for (const auto& name : changedHere) {
                        const auto setting = document.setting(name);
                        if (auto done = setting ? whole.setSetting(name, setting->value) : qicad::Result<void>(); !done) {
                            return std::unexpected(done.error());
                        }
                    }
                    saved = whole.write(path, *writeOptions);
                }
                if (!saved) {
                    return std::unexpected(saved.error());
                }
                savedDocument = document.content();
                wrote.push_back(path.filename().string());
            }
            if (project && project->content() != *savedProject) {
                if (auto saved = project->write(projectPath, qicad::WriteOptions{.validation = options.validation}); !saved) {
                    return std::unexpected(saved.error());
                }
                savedProject = project->content();
                wrote.push_back(projectPath.filename().string());
            }
            written += wrote.size();
            return wrote.empty() ? std::string("Nothing has changed to save")
                                 : std::format("Wrote {}{}", wrote.front(), wrote.size() > 1 ? " and " + wrote.back() : std::string());
        };

        bool unsaved = false;
        {
            auto terminal = qicad::tool::MenuTerminal::open();
            if (!terminal) {
                settingsLogger.error("{}: {}", path.string(), terminal.error().message);
                return couldNotCheck;
            }
            unsaved = qicad::tool::runSettingsMenu(source, **terminal, **terminal);
        }
        if (unsaved) {
            settingsLogger.warning("{}: left with changes not saved", path.string());
        }
        std::cout << writtenSummary(false, written) << "\n";
        return boardClean;
    }

    /// `boardSetting`.
    int boardSetting(const SettingRequest& request, const qicad::ReadOptions& options) {
        auto read = timed("read settings of " + request.file.string(), [&] { return qicad::Board::readSettings(request.file, options); });
        if (!read) {
            logError(readLogger, request.file, read.error());
            return couldNotCheck;
        }
        logDiagnostics(request.file, *read);
        qicad::Board board = std::move(read->value);
        qicad::ProjectContextOptions opening = boardOptions(options, request.project);
        opening.board = false;
        const auto context = openProject(request.file, opening);
        if (!context) {
            return couldNotCheck;
        }
        const fs::path& projectPath = *context->environment.projectPath;
        const auto writeOptionsFor = [&](const qicad::Board& b) { return inPlaceBoardOptions(request.file, b, options.validation, request.dryRun); };
        if (request.verb == SettingRequest::Verb::Interact) {
            return interactSettings(board, context->project, projectPath, request, options, writeOptionsFor);
        }
        const auto save = [&](const qicad::Board& changed, const std::optional<qicad::Json>& value, std::size_t& written) {
            return saveSettings<qicad::Board>(request, changed, value, options, written, writeOptionsFor);
        };
        return runSetting(board, context->project, projectPath, request, options.validation, save);
    }

    /// `schematicSetting`: the schematic's project is the one named, else that
    /// whose file, or a top-level sheet's, it is, else for a sheet below those
    /// the project in the nearest directory whose hierarchy has it, as for
    /// `modifyItems`.
    int schematicSetting(const SettingRequest& request, const qicad::ReadOptions& options) {
        qicad::ReadOptions sheetOptions = options;
        std::unique_ptr<qicad::Project> project;
        fs::path projectPath;
        if (request.project) {
            qicad::ProjectContextOptions opening;
            opening.schematics = false;
            opening.project = request.project;
            opening.read = options;
            auto context = openSchematicProject(request.file, opening, settingsLogger);
            if (!context) {
                return couldNotCheck;
            }
            project = std::move(context->project);
            projectPath = *context->environment.projectPath;
        } else {
            auto root = projectHolding(request.file, options, settingsLogger, false);
            if (!root) {
                return couldNotCheck;
            }
            projectPath = root->projectPath();
            project = std::move(root->context.project);
        }
        sheetOptions.projectName = projectPath.stem().string();
        auto read = timed("read settings of " + request.file.string(), [&] { return qicad::Schematic::readSettings(request.file, sheetOptions); });
        if (!read) {
            logError(readLogger, request.file, read.error());
            return couldNotCheck;
        }
        logDiagnostics(request.file, *read);
        qicad::Schematic schematic = std::move(read->value);
        const auto writeOptionsFor = [&](const qicad::Schematic& s) { return inPlaceOptions(request.file, s, options.validation, request.dryRun); };
        if (request.verb == SettingRequest::Verb::Interact) {
            return interactSettings(schematic, project, projectPath, request, sheetOptions, writeOptionsFor);
        }
        const auto save = [&](const qicad::Schematic& changed, const std::optional<qicad::Json>& value, std::size_t& written) {
            return saveSettings<qicad::Schematic>(request, changed, value, sheetOptions, written, writeOptionsFor);
        };
        return runSetting(schematic, project, projectPath, request, options.validation, save);
    }

    // --- upgrading and downgrading files ------------------------------------------------

    const Logger upgradeLogger("upgrade");
    const Logger downgradeLogger("downgrade");

    /// What `upgrade` is to do.
    struct UpgradeRequest {
        bool dryRun = false;
        std::optional<fs::path> project;  ///< Else the one found beside an older schematic.
    };

    /// A file in another format than the one it is to have.
    struct OlderFile {
        fs::path path;
        std::optional<std::int64_t> version;  ///< None if it declares none.
        std::int64_t newest = 0;              ///< The version it is to have.
        std::string_view schema{};            ///< The group of settings these are of; empty for the document's own.
    };

    /// Files read, and known to convert, and what writes them in the format
    /// they are to have.
    struct Upgrade {
        fs::path path;  ///< What is written: a file, or the directory they are all in.
        std::vector<OlderFile> files;
        std::function<qicad::Result<void>()> write;
    };

    /// What becomes of a file or directory given to `upgrade` or `downgrade`.
    struct Upgrades {
        std::vector<Upgrade> ready;
        std::size_t current = 0;  ///< How many files have the format they are to have, or an older one for `downgrade`.
        std::size_t newer = 0;    ///< How many `upgrade` leaves in a newer one than that.
    };

    /// Whether a file declaring `version` is older than `newest`; counts it if it
    /// is not.
    bool isOlder(const fs::path& path, const std::optional<std::int64_t>& version, std::int64_t newest, Upgrades& out) {
        if (!version || *version < newest) {
            return true;
        }
        if (*version > newest) {
            upgradeLogger.warning("{}: format version {} is newer than {}, the newest this library writes: left as it is", path.string(), *version, newest);
        }
        ++(*version > newest ? out.newer : out.current);
        return false;
    }

    /// Adds to `out` the upgrade of the document `read` from `path`, if it is
    /// older than `newest`.  Returns whether it could be read and converts.
    template <class Doc>
    bool prepareUpgrade(const fs::path& path, qicad::Result<qicad::ReadResult<Doc>> read, std::int64_t newest, const qicad::WriteOptions& options,
                        Upgrades& out) {
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        const std::optional<std::int64_t> version = read->value.version();
        if (!isOlder(path, version, newest, out)) {
            return true;
        }
        const auto document = std::make_shared<Doc>(std::move(read->value));
        if (const auto text = document->serialize(options); !text) {
            logError(writeLogger, path, text.error());
            return false;
        }
        out.ready.push_back(Upgrade{path, {OlderFile{path, version, newest}}, [=] { return document->write(path, options); }});
        return true;
    }

    /// The name that what an older schematic at `path` records for all of its
    /// project is to be filed under: empty without a project, none, having logged
    /// why, if there is no telling which it is.
    std::optional<std::string> projectNameOf(const fs::path& path, const qicad::ReadOptions& options, const UpgradeRequest& request) {
        if (request.project) {
            return request.project->stem().string();
        }
        std::error_code error;
        if (fs::exists(fs::path(path).replace_extension(".kicad_pro"), error)) {
            return path.stem().string();
        }
        qicad::ProjectContextOptions opening;
        opening.schematics = false;
        opening.read = options;
        const auto found = openSchematicProject(path, opening, upgradeLogger);
        if (!found) {
            return std::nullopt;
        }
        return found->project ? found->environment.projectPath->stem().string() : std::string();
    }

    /// Whether the older root schematic `document` records references or page
    /// numbers for the files below it, which are to be moved to them.
    bool recordsOtherFiles(const qicad::Schematic& document) {
        namespace versions = qicad::schematic::versions;
        return (document.version() < versions::perSymbolInstances && !document._legacy().symbolInstances().empty()) ||
               (document.version() < versions::perSheetInstances &&
                std::ranges::any_of(document.sheetInstances(), [](const auto& entry) { return entry.path != "/"; }));
    }

    /// As prepareUpgrade(), for an older root schematic at `path` whose records
    /// of its project's references and page numbers are moved to the files they
    /// are for, which are written with it.
    bool prepareRootUpgrade(const fs::path& path, const qicad::ReadOptions& options, const UpgradeRequest& request, const qicad::WriteOptions& writeOptions,
                            Upgrades& out) {
        constexpr std::int64_t newest = qicad::schematic::versions::current;
        auto root = openSchematic(path, request.project, options, upgradeLogger);
        if (!root) {
            return false;
        }
        if (!root->context.project) {
            upgradeLogger.error("{}: it records references or page numbers for the files below it under its project's name, and it has no project, so "
                                "they cannot be moved there (--project names it)",
                                path.string());
            return false;
        }
        const std::int64_t version = root->schematic.version();
        auto sheets = root->schematic.upgradeInstances(root->environment());
        if (!sheets) {
            logError(upgradeLogger, path, sheets.error());
            return false;
        }
        const auto document = std::make_shared<qicad::Schematic>(std::move(root->schematic));
        Upgrade upgrade{path, {OlderFile{path, version, newest}}, {}};
        std::vector<qicad::schematic::ChangedSheet> written;
        for (auto& sheet : *sheets) {
            if (const auto text = sheet.schematic->serialize(writeOptions); !text) {
                logError(writeLogger, sheet.path, text.error());
                return false;
            }
            upgrade.files.push_back(OlderFile{sheet.path, sheet.schematic->version(), newest});
            written.push_back(std::move(sheet));
        }
        if (const auto text = document->serialize(writeOptions); !text) {
            logError(writeLogger, path, text.error());
            return false;
        }
        // The root last, so that until it is written its records stand.
        upgrade.write = [=]() -> qicad::Result<void> {
            for (const auto& sheet : written) {
                if (auto done = sheet.schematic->write(sheet.path, writeOptions); !done) {
                    return std::unexpected(qicad::Error{done.error().code, sheet.path.string() + ": " + done.error().message});
                }
            }
            return document->write(path, writeOptions);
        };
        out.ready.push_back(std::move(upgrade));
        return true;
    }

    /// As prepareUpgrade(), for the schematic at `path`.
    bool prepareSchematicUpgrade(const fs::path& path, qicad::ReadOptions options, const UpgradeRequest& request, const qicad::WriteOptions& writeOptions,
                                 Upgrades& out) {
        namespace schematic = qicad::schematic;
        auto read = qicad::Schematic::read(path, options);
        // Older ones keep the references and pages of a whole project in the root
        // schematic, without its name, which those of each symbol and sheet need.
        if (read && read->value.version() < schematic::versions::perSheetInstances) {
            const auto project = projectNameOf(path, options, request);
            if (!project) {
                return false;
            }
            options.projectName = *project;
            read = qicad::Schematic::read(path, options);
            if (read && recordsOtherFiles(read->value)) {
                return prepareRootUpgrade(path, options, request, writeOptions, out);
            }
        }
        if (read && read->value.version() < schematic::versions::current) {
            const qicad::Schematic& document = read->value;
            const auto nameless = [](const auto* item) {
                return item && std::ranges::any_of(item->instances, [](const auto& project) { return project.name.empty(); });
            };
            if (options.projectName.empty() && std::ranges::any_of(document.items(), [&](const schematic::Item& item) {
                    return nameless(qicad::getIf<schematic::SymbolInstanceItem>(&item)) || nameless(qicad::getIf<schematic::SheetItem>(&item));
                })) {
                upgradeLogger.warning("{}: no project was found for it, so its references and page numbers are recorded without one (--project names it)",
                                      path.string());
            }
        }
        return prepareUpgrade<qicad::Schematic>(path, std::move(read), schematic::versions::current, writeOptions, out);
    }

    /// The version a JSON document, or a group of its settings, declares.
    struct SchemaVersion {
        std::string_view group;  ///< Empty for the document itself.
        std::optional<qicad::Metadata> metadata;
        std::int64_t newest = 0;
    };

    std::optional<std::int64_t> declaredVersion(const SchemaVersion& schema) {
        return schema.metadata ? schema.metadata->version : std::optional<std::int64_t>();
    }

    std::string aboutSchema(const SchemaVersion& schema) {
        return schema.group.empty() ? std::string("its schema") : std::format("the schema of its {}", schema.group);
    }

    /// The schema versions of the project `project`, its own first, with the
    /// newest of each that `release` reads, or this library writes without one.
    std::vector<SchemaVersion> projectVersions(const qicad::Project& project, const std::optional<qicad::KiCadRelease>& release) {
        namespace versions = qicad::project::versions;
        const auto metadataOf = [](const auto& group) {
            return group ? group->metadata : std::optional<qicad::Metadata>();
        };
        const qicad::FormatVersions current{.project = versions::current,
                                            .netSettings = versions::netSettings,
                                            .designSettings = versions::designSettings,
                                            .schematicSettings = versions::schematic,
                                            .ngspiceSettings = versions::ngspice,
                                            .erc = versions::erc,
                                            .tuningProfiles = versions::tuningProfiles,
                                            .componentClassSettings = versions::componentClassSettings};
        const qicad::FormatVersions& newest = release ? qicad::formatVersions(*release) : current;
        const auto& board = project.boardSettings();
        const auto& schematic = project.schematicSettings();
        return {{"", project.metadata(), newest.project},
                {"net_settings", metadataOf(project.netSettings()), newest.netSettings},
                {"board.design_settings", board ? metadataOf(board->designSettings) : std::nullopt, newest.designSettings},
                {"schematic", metadataOf(schematic), newest.schematicSettings},
                {"schematic.ngspice", schematic ? metadataOf(schematic->ngspiceSettings) : std::nullopt, newest.ngspiceSettings},
                {"erc", metadataOf(project.ercSettings()), newest.erc},
                {"tuning_profiles", metadataOf(project.tuningProfiles()), newest.tuningProfiles},
                {"component_class_settings", metadataOf(project.componentClassSettings()), newest.componentClassSettings}};
    }

    /// The first of `versions` (the document's own first) that is not the one it
    /// is to have, as the file at `path` is listed.
    OlderFile changedSchema(const fs::path& path, const std::vector<SchemaVersion>& versions) {
        for (const auto& schema : versions) {
            if (const auto version = declaredVersion(schema); version && *version != schema.newest) {
                return OlderFile{path, version, schema.newest, schema.group};
            }
        }
        return OlderFile{path, declaredVersion(versions.front()), versions.front().newest};
    }

    /// Whether the settings at `path`, whose versions are `versions` (the
    /// document's own first), are to be upgraded; counts them if they are newer
    /// or need no upgrade, and fails if they say nothing of their own version.
    std::optional<bool> settingsAreOlder(const fs::path& path, const std::vector<SchemaVersion>& versions, Upgrades& out) {
        for (const auto& schema : versions) {
            if (const auto version = declaredVersion(schema); version && *version > schema.newest) {
                upgradeLogger.warning("{}: {} has version {}, newer than {}, the newest this library writes: left as it is", path.string(),
                                      aboutSchema(schema), *version, schema.newest);
                ++out.newer;
                return false;
            }
        }
        if (!declaredVersion(versions.front())) {
            upgradeLogger.error("{}: it does not say which version its schema has, so it cannot be upgraded", path.string());
            return std::nullopt;
        }
        if (std::ranges::any_of(versions, [](const SchemaVersion& schema) {
                const auto version = declaredVersion(schema);
                return version && *version < schema.newest;
            })) {
            return true;
        }
        ++out.current;
        return false;
    }

    /// As prepareUpgrade(), for the settings document `Doc` (a project or local
    /// state) at `path`, whose versions `versionsOf` gives.  Older ones are read
    /// again with their settings converted, each versioned group from its own
    /// version (ReadOptions::upgradeSettings).
    template <class Doc, class Versions>
    bool prepareSettingsUpgrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, Versions versionsOf,
                                Upgrades& out) {
        const auto read = Doc::read(path, options);
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        const std::vector<SchemaVersion> versions = versionsOf(read->value);
        const auto older = settingsAreOlder(path, versions, out);
        if (!older || !*older) {
            return older.has_value();
        }
        qicad::ReadOptions converting = options;
        converting.upgradeSettings = true;
        auto converted = Doc::read(path, converting);
        if (!converted) {
            logError(upgradeLogger, path, converted.error());
            return false;
        }
        for (const auto& kept : converted->diagnostics) {
            upgradeLogger.warning("{}: {}", path.string(), kept.message);
        }
        const auto document = std::make_shared<Doc>(std::move(converted->value));
        if (const auto text = document->serialize(writeOptions); !text) {
            logError(writeLogger, path, text.error());
            return false;
        }
        out.ready.push_back(Upgrade{path, {changedSchema(path, versions)}, [=] { return document->write(path, writeOptions); }});
        return true;
    }

    /// As prepareUpgrade(), for the older members of the symbol library directory
    /// at `path`.  They are written together, as their symbols can derive from one
    /// another's.
    bool prepareSymbolDirectoryUpgrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, Upgrades& out) {
        auto read = qicad::SymbolLibraryDirectory::read(path, options);
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        for (const auto& failure : read->value.failures()) {
            logError(readLogger, path / failure.fileName, failure.error);
        }
        if (!read->value.failures().empty()) {
            return false;
        }
        constexpr std::int64_t newest = qicad::symbolLibrary::versions::current;
        Upgrade upgrade{path, {}, {}};
        std::vector<qicad::symbolLibraryDirectory::Member> members = read->value.members();
        for (auto& member : members) {
            const fs::path file = path / member.fileName;
            if (!isOlder(file, member.library.version, newest, out)) {
                continue;
            }
            if (const auto text = qicad::SymbolLibrary(member.library).serializeAsMember(writeOptions); !text) {
                logError(writeLogger, file, text.error());
                return false;
            }
            upgrade.files.push_back(OlderFile{file, member.library.version, newest});
            // A member from nowhere is written, though nothing in it has changed.
            member.source.reset();
        }
        if (upgrade.files.empty()) {
            return true;
        }
        qicad::symbolLibraryDirectory::Content content;
        content.members = std::move(members);
        const auto library = std::make_shared<qicad::SymbolLibraryDirectory>(std::move(content));
        upgrade.write = [=] {
            return library->write(path, writeOptions);
        };
        out.ready.push_back(std::move(upgrade));
        return true;
    }

    /// As prepareUpgrade(), for the file at `path`, whatever it is.
    bool prepareFileUpgrade(const fs::path& path, const qicad::ReadOptions& options, const UpgradeRequest& request, const qicad::WriteOptions& writeOptions,
                            Upgrades& out) {
        if (const auto kind = qicad::libraryTable::kindOf(path)) {
            return prepareUpgrade<qicad::LibraryTable>(path, qicad::LibraryTable::read(path, *kind, options), qicad::libraryTable::versions::current,
                                                       writeOptions, out);
        }
        const auto extension = path.extension();
        if (extension == ".kicad_pro") {
            return prepareSettingsUpgrade<qicad::Project>(
                path, options, writeOptions, [](const qicad::Project& project) { return projectVersions(project, std::nullopt); }, out);
        }
        if (extension == ".kicad_prl") {
            return prepareSettingsUpgrade<qicad::LocalState>(
                path, options, writeOptions,
                [](const qicad::LocalState& state) {
                    return std::vector<SchemaVersion>{{"", state.metadata(), qicad::localState::versions::current}};
                },
                out);
        }
        if (extension == ".kicad_pcb") {
            return prepareUpgrade<qicad::Board>(path, qicad::Board::read(path, options), qicad::board::versions::current, writeOptions, out);
        }
        if (extension == ".kicad_mod") {
            // What a footprint saved from a board has of its place there is kept.
            qicad::WriteOptions own = writeOptions;
            own.keepBoardInstanceData = true;
            return prepareUpgrade<qicad::Footprint>(path, qicad::Footprint::read(path, options), qicad::board::footprintVersions::current, own, out);
        }
        if (extension == ".kicad_sch") {
            return prepareSchematicUpgrade(path, options, request, writeOptions, out);
        }
        if (extension == ".kicad_sym") {
            return prepareUpgrade<qicad::SymbolLibrary>(path, qicad::SymbolLibrary::read(path, options), qicad::symbolLibrary::versions::current, writeOptions,
                                                        out);
        }
        if (extension == ".kicad_dru") {
            return prepareUpgrade<qicad::CustomRules>(path, qicad::CustomRules::read(path, options), qicad::customRules::versions::current, writeOptions, out);
        }
        if (extension == ".kicad_wks") {
            return prepareUpgrade<qicad::Worksheet>(path, qicad::Worksheet::read(path, options), qicad::worksheet::versions::current, writeOptions, out);
        }
        if (extension == ".kicad_jobset") {
            return prepareUpgrade<qicad::Jobset>(path, qicad::Jobset::read(path, options), qicad::jobset::versions::current, writeOptions, out);
        }
        if (extension == ".kicad_dbl") {
            return prepareUpgrade<qicad::DatabaseLibrary>(path, qicad::DatabaseLibrary::read(path, options), qicad::databaseLibrary::versions::current,
                                                          writeOptions, out);
        }
        upgradeLogger.error("{}: not a file that can be upgraded", path.string());
        return false;
    }

    /// The files with a version in the footprint library, design block or
    /// design-block library at `directory`; none, having logged why, if it is
    /// not one or cannot be listed.  `command` is what it is for.
    std::optional<std::vector<fs::path>> versionedFiles(const fs::path& directory, const Logger& logger, std::string_view command) {
        std::vector<fs::path> out;
        const auto addBlock = [&out](const qicad::designBlockLibrary::Member& block) {
            for (const fs::path& payload : {block.schematicPath(), block.boardPath()}) {
                if (std::error_code error; fs::is_regular_file(payload, error)) {
                    out.push_back(payload);
                }
            }
        };
        const fs::path name = directoryName(directory);
        if (name.extension() == qicad::designBlockSuffix) {
            qicad::designBlockLibrary::Member block;
            block.name = name.stem().string();
            block.path = directory;
            addBlock(block);
        } else if (name.extension() == qicad::designBlockLibrarySuffix) {
            const auto blocks = qicad::DesignBlockLibrary::list(directory);
            if (!blocks) {
                logError(readLogger, directory, blocks.error());
                return std::nullopt;
            }
            std::ranges::for_each(*blocks, addBlock);
        } else if (name.extension() == ".pretty") {
            const auto footprints = qicad::FootprintLibrary::list(directory);
            if (!footprints) {
                logError(readLogger, directory, footprints.error());
                return std::nullopt;
            }
            for (const auto& footprint : *footprints) {
                out.push_back(footprint.path);
            }
        } else {
            logger.error("{}: not a library or a design block: name the files in it to {}", directory.string(), command);
            return std::nullopt;
        }
        return out;
    }

    /// As prepareUpgrade(), for each file or member of the directory at `input`,
    /// with `prepareFile` for a file and `prepareDirectory` for a symbol library
    /// directory.
    template <class PrepareFile, class PrepareDirectory>
    bool prepareEach(const fs::path& input, const Logger& logger, std::string_view command, PrepareFile prepareFile, PrepareDirectory prepareDirectory) {
        if (std::error_code error; !fs::is_directory(input, error)) {
            return prepareFile(input);
        }
        if (directoryName(input).extension() == qicad::symbolLibraryDirectorySuffix) {
            return prepareDirectory(input);
        }
        const auto files = versionedFiles(input, logger, command);
        if (!files) {
            return false;
        }
        bool ok = true;
        for (const auto& file : *files) {
            ok = prepareFile(file) && ok;
        }
        return ok;
    }

    /// The words a conversion's output uses.
    struct ConversionWords {
        const Logger& logger;
        std::string_view verb;       ///< "upgrade"
        std::string_view unchanged;  ///< What a file that needs nothing is: "up to date".
    };

    /// Converts each of `inputs` that `prepare` makes ready, in place, unless
    /// `dryRun`.  Every file of a directory is made ready before any is written.
    /// Returns the command's exit status.
    int convertFiles(const std::vector<std::string_view>& inputs, bool dryRun, const ConversionWords& words,
                     const std::function<bool(const fs::path&, Upgrades&)>& prepare) {
        std::size_t converted = 0;
        std::size_t current = 0;
        std::size_t newer = 0;
        std::size_t failed = 0;
        for (const std::string_view given : inputs) {
            const fs::path input(given);
            Upgrades found;
            if (!timed("read " + input.string(), [&] { return prepare(input, found); })) {
                if (!found.ready.empty()) {
                    words.logger.error("{}: none of its files were {}d", input.string(), words.verb);
                }
                ++failed;
                continue;
            }
            current += found.current;
            newer += found.newer;
            if (found.ready.empty() && found.newer == 0) {
                words.logger.info("{}: already {}", input.string(), words.unchanged);
            }
            for (const auto& upgrade : found.ready) {
                if (!dryRun) {
                    if (const auto written = timed("write " + upgrade.path.string(), upgrade.write); !written) {
                        logError(writeLogger, upgrade.path, written.error());
                        ++failed;
                        break;
                    }
                }
                converted += upgrade.files.size();
                for (const auto& file : upgrade.files) {
                    std::cout << std::format("{}: {}{}{} -> {}\n", file.path.string(), file.schema, file.schema.empty() ? "" : " ",
                                             file.version ? std::to_string(*file.version) : "no version", file.newest);
                }
            }
        }
        const auto counted = [](std::size_t count, std::string_view what) {
            return count == 0 ? std::string() : std::format(", {} {}", count, what);
        };
        std::cout << std::format("{} file(s) {}{}, {} {}{}{}{}\n", converted, dryRun ? "to " : "", std::string(words.verb) + (dryRun ? "" : "d"),
                                 current, words.unchanged, counted(newer, "newer"), counted(failed, "failed"), dryRun ? "; dry run, nothing written" : "");
        return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    /// Writes each of `inputs` that is in an older format in the newest one this
    /// library writes, in place, unless `request` is only to say what would be.
    /// Returns `upgrade`'s exit status.
    int upgradeFiles(const std::vector<std::string_view>& inputs, const qicad::ReadOptions& options, const UpgradeRequest& request) {
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        return convertFiles(inputs, request.dryRun, {upgradeLogger, "upgrade", "up to date"}, [&](const fs::path& input, Upgrades& out) {
            return prepareEach(
                input, upgradeLogger, "upgrade", [&](const fs::path& file) { return prepareFileUpgrade(file, options, request, writeOptions, out); },
                [&](const fs::path& directory) { return prepareSymbolDirectoryUpgrade(directory, options, writeOptions, out); });
        });
    }

    /// What `downgrade` is to do.
    struct DowngradeRequest {
        qicad::KiCadRelease release = qicad::KiCadRelease::V10;
        bool dryRun = false;
        bool force = false;
        /// The project whose board settles the area checks, when named.
        std::optional<fs::path> project;
    };

    /// The release a KiCad major version names; none if this library cannot
    /// write for it.
    std::optional<qicad::KiCadRelease> releaseNamed(std::string_view major) {
        if (major == "10") {
            return qicad::KiCadRelease::V10;
        }
        return std::nullopt;
    }

    /// Logs what `compatibility` says of writing the document at `path` for
    /// `options.release`, each reason once, and returns whether it can be.
    bool checkCompatibility(const fs::path& path, const qicad::Compatibility& compatibility, const qicad::WriteOptions& options, bool force) {
        const auto log = [&](const std::vector<qicad::Error>& problems, auto report) {
            std::vector<std::string> reasons;
            std::map<std::string, std::size_t> counts;
            for (const auto& problem : problems) {
                if (counts[problem.message]++ == 0) {
                    reasons.push_back(problem.message);
                }
            }
            for (const auto& reason : reasons) {
                report(counts[reason] > 1 ? std::format("{} ({} times)", reason, counts[reason]) : reason);
            }
        };
        if (force) {
            // `--force` writes the file whatever the checks find, without what
            // the release cannot read; each finding is said in a warning.  The
            // run still exits on failures to read or write, not on the
            // findings.
            const auto warned = [&](const std::string& reason) {
                downgradeLogger.warning("{}: {}; --force writes the file all the same", path.string(), reason);
            };
            log(compatibility.refused, warned);
            log(compatibility.unverified, warned);
            log(compatibility.dropped, [&](const std::string& reason) { downgradeLogger.warning("{}: {}", path.string(), reason); });
            return true;
        }
        log(compatibility.refused, [&](const std::string& reason) { downgradeLogger.error("{}: {}", path.string(), reason); });
        if (options.validation == qicad::Validation::Strict) {
            log(compatibility.unverified, [&](const std::string& reason) { downgradeLogger.error("{}: {} (--lenient writes it all the same)", path.string(), reason); });
        } else {
            log(compatibility.unverified, [&](const std::string& reason) { downgradeLogger.warning("{}: {}; written all the same", path.string(), reason); });
        }
        log(compatibility.dropped, [&](const std::string& reason) { downgradeLogger.warning("{}: {}", path.string(), reason); });
        return compatibility.writable(options.validation);
    }

    /// Adds to `out` the downgrade of the document `read` from `path` for
    /// `options.release`, if it is newer than `target`, the newest revision of
    /// its format the release reads.  Returns whether it could be read and
    /// converts.
    template <class Doc>
    bool prepareDowngrade(const fs::path& path, qicad::Result<qicad::ReadResult<Doc>> read, std::int64_t target, const qicad::WriteOptions& options, bool force,
                          const qicad::Board* board, Upgrades& out) {
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        const std::optional<std::int64_t> version = read->value.version();
        if (!version || *version <= target) {
            ++out.current;
            return true;
        }
        const auto document = std::make_shared<Doc>(std::move(read->value));
        if constexpr (requires(const Doc& held, const qicad::Board& b) { held.compatibility(qicad::KiCadRelease::V10, b); }) {
            // Design rules: the board, when the run named one, settles their
            // area checks.
            const qicad::Compatibility found = board ? document->compatibility(*options.release, *board) : document->compatibility(*options.release);
            if (!checkCompatibility(path, found, options, force)) {
                return false;
            }
        } else if constexpr (requires(const Doc& held) { held.compatibility(qicad::KiCadRelease::V10); }) {
            if (!checkCompatibility(path, document->compatibility(*options.release), options, force)) {
                return false;
            }
        }
        if (const auto text = document->serialize(options); !text) {
            logError(writeLogger, path, text.error());
            return false;
        }
        out.ready.push_back(Upgrade{path, {OlderFile{path, version, target}}, [=] { return document->write(path, options); }});
        return true;
    }

    /// As prepareDowngrade(), for design rules: what is in them decides whether
    /// the release can use them, not the version they declare, so they are
    /// checked whatever it is.  A file about to be converted is checked by
    /// prepareDowngrade.
    bool prepareRulesDowngrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, bool force,
                               const qicad::Board* board, Upgrades& out) {
        auto read = qicad::CustomRules::read(path, options);
        if (read) {
            const std::optional<std::int64_t> version = read->value.version();
            if (!version || *version <= qicad::formatVersions(*writeOptions.release).customRules) {
                const qicad::Compatibility found =
                    board ? read->value.compatibility(*writeOptions.release, *board) : read->value.compatibility(*writeOptions.release);
                if (!checkCompatibility(path, found, writeOptions, force)) {
                    return false;
                }
            }
        }
        return prepareDowngrade<qicad::CustomRules>(path, std::move(read), qicad::formatVersions(*writeOptions.release).customRules, writeOptions, force, board,
                                                    out);
    }

    /// As prepareDowngrade(), for a jobset or database library, which can hold
    /// what the release does not know whatever its schema version, so it is
    /// checked even when the schema already matches.  A file about to be
    /// converted is checked by prepareDowngrade.
    template <class Doc>
    bool prepareCheckedDowngrade(const fs::path& path, const qicad::ReadOptions& options, std::int64_t target, const qicad::WriteOptions& writeOptions,
                                 bool force, Upgrades& out) {
        auto read = Doc::read(path, options);
        if (read) {
            const std::optional<std::int64_t> version = read->value.version();
            if (!version || *version <= target) {
                if (!checkCompatibility(path, read->value.compatibility(*writeOptions.release), writeOptions, force)) {
                    return false;
                }
            }
        }
        return prepareDowngrade<Doc>(path, std::move(read), target, writeOptions, force, nullptr, out);
    }

    /// As prepareDowngrade(), for the settings document `Doc` (a project or
    /// local state) at `path`, whose versions, with the release's, `versionsOf`
    /// gives: it is written if any is newer than the release's.
    template <class Doc, class Versions>
    bool prepareSettingsDowngrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, bool force,
                                  Versions versionsOf, Upgrades& out) {
        auto read = Doc::read(path, options);
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        const std::vector<SchemaVersion> versions = versionsOf(read->value);
        // Member-level checks apply whether or not a schema rewrite is needed:
        // a file already at the target's schemas can still carry settings the
        // target ignores or interprets differently, and one whose root version
        // is missing or 0 has no usable schema at all.  An exact run fails on a
        // known loss or an unverified effect; a permissive one leaves the file
        // untouched with the warning.
        const auto document = std::make_shared<Doc>(std::move(read->value));
        if (!checkCompatibility(path, document->compatibility(*writeOptions.release), writeOptions, force)) {
            return false;
        }
        if (std::ranges::none_of(versions, [](const SchemaVersion& schema) { return declaredVersion(schema) > schema.newest; })) {
            ++out.current;
            return true;
        }
        if (const auto text = document->serialize(writeOptions); !text) {
            logError(writeLogger, path, text.error());
            return false;
        }
        out.ready.push_back(Upgrade{path, {changedSchema(path, versions)}, [=] { return document->write(path, writeOptions); }});
        return true;
    }

    /// As prepareDowngrade(), for the newer members of the symbol library
    /// directory at `path`, which are written together.
    bool prepareSymbolDirectoryDowngrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, bool force,
                                         Upgrades& out) {
        auto read = qicad::SymbolLibraryDirectory::read(path, options);
        if (!read) {
            logError(readLogger, path, read.error());
            return false;
        }
        logDiagnostics(path, *read);
        for (const auto& failure : read->value.failures()) {
            logError(readLogger, path / failure.fileName, failure.error);
        }
        if (!read->value.failures().empty()) {
            return false;
        }
        const std::int64_t target = qicad::formatVersions(*writeOptions.release).symbolLibrary;
        Upgrade downgrade{path, {}, {}};
        std::vector<qicad::symbolLibraryDirectory::Member> members = read->value.members();
        bool ok = true;
        for (auto& member : members) {
            const fs::path file = path / member.fileName;
            if (member.library.version <= target) {
                ++out.current;
                continue;
            }
            const qicad::SymbolLibrary library(member.library);
            if (!checkCompatibility(file, library.compatibility(*writeOptions.release), writeOptions, force)) {
                ok = false;
                continue;
            }
            if (const auto text = library.serializeAsMember(writeOptions); !text) {
                logError(writeLogger, file, text.error());
                ok = false;
                continue;
            }
            downgrade.files.push_back(OlderFile{file, member.library.version, target});
            member.source.reset();
        }
        if (!ok || downgrade.files.empty()) {
            return ok;
        }
        qicad::symbolLibraryDirectory::Content content;
        content.members = std::move(members);
        const auto library = std::make_shared<qicad::SymbolLibraryDirectory>(std::move(content));
        downgrade.write = [=] {
            return library->write(path, writeOptions);
        };
        out.ready.push_back(std::move(downgrade));
        return true;
    }

    /// As prepareDowngrade(), for the file at `path`, whatever it is.  `board`,
    /// when the run named a project, is its board: the design the rules files'
    /// area checks settle against.
    bool prepareFileDowngrade(const fs::path& path, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions, bool force,
                              const qicad::Board* board, Upgrades& out) {
        const qicad::KiCadRelease release = *writeOptions.release;
        const qicad::FormatVersions& target = qicad::formatVersions(release);
        if (const auto kind = qicad::libraryTable::kindOf(path)) {
            return prepareDowngrade<qicad::LibraryTable>(path, qicad::LibraryTable::read(path, *kind, options), target.libraryTable, writeOptions, force, board,
                                                         out);
        }
        const auto extension = path.extension();
        if (extension == ".kicad_pro") {
            return prepareSettingsDowngrade<qicad::Project>(
                path, options, writeOptions, force, [release](const qicad::Project& project) { return projectVersions(project, release); }, out);
        }
        if (extension == ".kicad_prl") {
            return prepareSettingsDowngrade<qicad::LocalState>(
                path, options, writeOptions, force,
                [&target](const qicad::LocalState& state) { return std::vector<SchemaVersion>{{"", state.metadata(), target.localState}}; }, out);
        }
        if (extension == ".kicad_pcb") {
            return prepareDowngrade<qicad::Board>(path, qicad::Board::read(path, options), target.board, writeOptions, force, board, out);
        }
        if (extension == ".kicad_mod") {
            qicad::WriteOptions own = writeOptions;
            own.keepBoardInstanceData = true;
            return prepareDowngrade<qicad::Footprint>(path, qicad::Footprint::read(path, options), target.footprint, own, force, board, out);
        }
        if (extension == ".kicad_sch") {
            return prepareDowngrade<qicad::Schematic>(path, qicad::Schematic::read(path, options), target.schematic, writeOptions, force, board, out);
        }
        if (extension == ".kicad_sym") {
            return prepareDowngrade<qicad::SymbolLibrary>(path, qicad::SymbolLibrary::read(path, options), target.symbolLibrary, writeOptions, force, board,
                                                          out);
        }
        if (extension == ".kicad_dru") {
            return prepareRulesDowngrade(path, options, writeOptions, force, board, out);
        }
        if (extension == ".kicad_wks") {
            return prepareDowngrade<qicad::Worksheet>(path, qicad::Worksheet::read(path, options), target.worksheet, writeOptions, force, board, out);
        }
        if (extension == ".kicad_jobset") {
            return prepareCheckedDowngrade<qicad::Jobset>(path, options, target.jobset, writeOptions, force, out);
        }
        if (extension == ".kicad_dbl") {
            return prepareCheckedDowngrade<qicad::DatabaseLibrary>(path, options, target.databaseLibrary, writeOptions, force, out);
        }
        downgradeLogger.error("{}: not a file that can be downgraded", path.string());
        return false;
    }

    /// Writes each of `inputs` that is in a newer format than `request.release`
    /// reads in the newest one it does, in place, unless `request` is only to say
    /// what would be.  Returns `downgrade`'s exit status.
    int downgradeFiles(const std::vector<std::string_view>& inputs, const qicad::ReadOptions& options, const DowngradeRequest& request) {
        const qicad::WriteOptions writeOptions{.validation = options.validation, .release = request.release};
        const std::string unchanged = std::format("readable by KiCad {}", static_cast<int>(request.release));
        // The named project's board settles the area checks of the rules files:
        // read once for the run, failing it without either.
        std::optional<qicad::Board> board;
        if (request.project) {
            auto project = qicad::Project::read(*request.project, options);
            if (!project) {
                logError(readLogger, *request.project, project.error());
                return EXIT_FAILURE;
            }
            logDiagnostics(*request.project, *project);
            fs::path boardPath = *request.project;
            boardPath.replace_extension(".kicad_pcb");
            auto read = qicad::Board::read(boardPath, options);
            if (!read) {
                logError(readLogger, boardPath, read.error());
                return EXIT_FAILURE;
            }
            logDiagnostics(boardPath, *read);
            board = std::move(read->value);
        }
        const qicad::Board* boardContext = board ? &*board : nullptr;
        return convertFiles(inputs, request.dryRun, {downgradeLogger, "downgrade", unchanged}, [&](const fs::path& input, Upgrades& out) {
            return prepareEach(
                input, downgradeLogger, "downgrade",
                [&](const fs::path& file) { return prepareFileDowngrade(file, options, writeOptions, request.force, boardContext, out); },
                [&](const fs::path& directory) { return prepareSymbolDirectoryDowngrade(directory, options, writeOptions, request.force, out); });
        });
    }

    // --- installing libraries ------------------------------------------------------------

    const Logger installLogger("install");

    /// The terminal, for questions; none when there is no terminal to ask.
    class Terminal {
    public:
        Terminal() {
#if defined(_WIN32)
            _input = GetStdHandle(STD_INPUT_HANDLE);
            DWORD mode = 0;
            _open = _input != INVALID_HANDLE_VALUE && GetConsoleMode(_input, &mode);
#else
            _file = std::fopen("/dev/tty", "r+");
#endif
        }

        Terminal(const Terminal&) = delete;
        Terminal& operator=(const Terminal&) = delete;

        ~Terminal() {
#if !defined(_WIN32)
            if (_file != nullptr) {
                std::fclose(_file);
            }
#endif
        }

        [[nodiscard]] bool open() const {
#if defined(_WIN32)
            return _open;
#else
            return _file != nullptr;
#endif
        }

        /// The line typed after `question`, without echoing it when `hidden`;
        /// none at the end of input.
        std::optional<std::string> ask(std::string_view question, bool hidden = false) {
            if (!open()) {
                return std::nullopt;
            }
#if defined(_WIN32)
            std::cerr << question << std::flush;
            DWORD mode = 0;
            GetConsoleMode(_input, &mode);
            if (hidden) {
                SetConsoleMode(_input, mode & ~static_cast<DWORD>(ENABLE_ECHO_INPUT));
            }
            std::string line;
            const bool read = static_cast<bool>(std::getline(std::cin, line));
            if (hidden) {
                SetConsoleMode(_input, mode);
                std::cerr << "\n";
            }
            if (!read) {
                return std::nullopt;
            }
#else
            std::fputs(std::string(question).c_str(), _file);
            std::fflush(_file);
            const int descriptor = fileno(_file);
            termios was{};
            const bool quiet = hidden && tcgetattr(descriptor, &was) == 0;
            if (quiet) {
                termios silent = was;
                silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
                tcsetattr(descriptor, TCSAFLUSH, &silent);
            }
            std::string line;
            bool read = false;
            for (int c = std::fgetc(_file); c != EOF; c = std::fgetc(_file)) {
                read = true;
                if (c == '\n') {
                    break;
                }
                line.push_back(static_cast<char>(c));
            }
            if (quiet) {
                tcsetattr(descriptor, TCSAFLUSH, &was);
                std::fputs("\n", _file);
                std::fflush(_file);
            }
            if (!read) {
                return std::nullopt;
            }
#endif
            if (line.ends_with('\r')) {
                line.pop_back();
            }
            return line;
        }

        void tell(std::string_view text) {
#if defined(_WIN32)
            std::cerr << text << std::flush;
#else
            if (_file != nullptr) {
                std::fputs(std::string(text).c_str(), _file);
                std::fflush(_file);
            }
#endif
        }

    private:
#if defined(_WIN32)
        HANDLE _input = INVALID_HANDLE_VALUE;
        bool _open = false;
#else
        std::FILE* _file = nullptr;
#endif
    };

    /// The first of the usual SSH private keys that exists, else the first of them.
    fs::path defaultSshKey() {
        const char* home = std::getenv("HOME");
#if defined(_WIN32)
        if (home == nullptr) {
            home = std::getenv("USERPROFILE");
        }
#endif
        const fs::path directory = fs::path(home ? home : "") / ".ssh";
        for (const char* name : {"id_ed25519", "id_ecdsa", "id_rsa"}) {
            std::error_code ignored;
            if (fs::exists(directory / name, ignored)) {
                return directory / name;
            }
        }
        return directory / "id_ed25519";
    }

    /// Whether standard error is a terminal, so progress can be drawn on it.
    bool errorIsTerminal() {
#if defined(_WIN32)
        return _isatty(_fileno(stderr)) != 0;
#else
        return isatty(STDERR_FILENO) != 0;
#endif
    }

    /// Standard error's width in columns, 80 when it cannot be told.
    std::size_t errorColumns() {
#if defined(_WIN32)
        CONSOLE_SCREEN_BUFFER_INFO info;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &info)) {
            return static_cast<std::size_t>(std::max(20, info.srWindow.Right - info.srWindow.Left + 1));
        }
#else
        winsize size{};
        if (ioctl(STDERR_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col >= 20) {
            return size.ws_col;
        }
#endif
        return 80;
    }

    /// A quantity of bytes as git shows it: `123 bytes`, `12.34 KiB`, ...
    std::string gitBytes(double bytes, std::string_view per = "") {
        if (bytes < 1024) {
            return std::format("{} bytes{}", static_cast<std::uint64_t>(bytes), per);
        }
        constexpr std::array units{"KiB", "MiB", "GiB", "TiB"};
        std::size_t unit = 0;
        bytes /= 1024;
        while (bytes >= 1024 && unit + 1 < units.size()) {
            bytes /= 1024;
            ++unit;
        }
        return std::format("{:.2f} {}{}", bytes, units[unit], per);
    }

    /// Seconds since `start`.
    double secondsSince(std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }

    /// A clone's progress drawn on standard error as git draws its own: the
    /// server's text after `remote: `, then objects received, deltas resolved
    /// and (when it takes a while) files checked out, each line redrawn in
    /// place until it is done.
    class CloneDisplay {
    public:
        explicit CloneDisplay(const fs::path& into) { std::cerr << std::format("Cloning into '{}'...\n", into.string()); }

        CloneDisplay(const CloneDisplay&) = delete;
        CloneDisplay& operator=(const CloneDisplay&) = delete;
        ~CloneDisplay() { finish(); }

        /// Text the server sent.
        void remote(std::string_view text) {
            for (const char c : text) {
                if (c == '\r' || c == '\n') {
                    draw("remote: " + _remote, c == '\n');
                    _remote.clear();
                } else {
                    _remote.push_back(c);
                }
            }
        }

        void progress(const qicad::libraryManager::CloneProgress& p) {
            if (!_received && p.totalObjects > 0) {
                const bool done = p.receivedObjects >= p.totalObjects;
                const double seconds = std::max(secondsSince(_start), 0.001);
                const std::string line =
                    std::format("Receiving objects: {:3}% ({}/{}), {} | {}", percent(p.receivedObjects, p.totalObjects), p.receivedObjects, p.totalObjects,
                                gitBytes(static_cast<double>(p.receivedBytes)), gitBytes(static_cast<double>(p.receivedBytes) / seconds, "/s"));
                update(line, done, percent(p.receivedObjects, p.totalObjects));
                _received = done;
                return;
            }
            if (_received && !_resolved && p.totalDeltas > 0) {
                const bool done = p.resolvedDeltas >= p.totalDeltas;
                update(std::format("Resolving deltas: {:3}% ({}/{})", percent(p.resolvedDeltas, p.totalDeltas), p.resolvedDeltas, p.totalDeltas), done,
                       percent(p.resolvedDeltas, p.totalDeltas));
                _resolved = done;
                return;
            }
            if (p.totalFiles > 0 && !_checkedOut) {
                // Shown, as git shows it, only once checking out has taken a second.
                if (!_checkoutStart) {
                    _checkoutStart = std::chrono::steady_clock::now();
                }
                const bool done = p.checkedOutFiles >= p.totalFiles;
                if (secondsSince(*_checkoutStart) >= 1.0 || (done && _checkoutShown)) {
                    _checkoutShown = true;
                    update(std::format("Updating files: {:3}% ({}/{})", percent(p.checkedOutFiles, p.totalFiles), p.checkedOutFiles, p.totalFiles), done,
                           percent(p.checkedOutFiles, p.totalFiles));
                }
                _checkedOut = done;
            }
        }

        /// Ends a line left to be redrawn.
        void finish() {
            if (!_remote.empty()) {
                draw("remote: " + _remote, true);
                _remote.clear();
            }
            if (_open) {
                std::cerr << "\n";
                _open = false;
            }
        }

    private:
        static std::uint64_t percent(std::uint64_t done, std::uint64_t total) { return total == 0 ? 0 : std::min<std::uint64_t>(100, done * 100 / total); }

        /// Redraws the current line.  That is at most every tenth of a second unless
        /// the percentage changed, or it is done (then with `, done.`).
        void update(const std::string& line, bool done, std::uint64_t shown) {
            const auto now = std::chrono::steady_clock::now();
            if (!done && shown == _lastPercent && now - _lastDrawn < std::chrono::milliseconds(100)) {
                return;
            }
            _lastPercent = shown;
            _lastDrawn = now;
            draw(done ? line + ", done." : line, done);
        }

        /// Draws `line` over the one being redrawn, ending it when `ends`.
        void draw(const std::string& line, bool ends) {
            std::string padded = line;
            if (padded.size() < _width) {
                padded.append(_width - padded.size(), ' ');
            }
            std::cerr << "\r" << padded << (ends ? "\n" : "") << std::flush;
            _open = !ends;
            _width = ends ? 0 : line.size();
            if (ends) {
                _lastPercent = std::numeric_limits<std::uint64_t>::max();
            }
        }

        std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point _lastDrawn{};
        std::uint64_t _lastPercent = std::numeric_limits<std::uint64_t>::max();
        std::optional<std::chrono::steady_clock::time_point> _checkoutStart;
        std::string _remote;
        std::size_t _width = 0;
        bool _open = false;
        bool _received = false;
        bool _resolved = false;
        bool _checkedOut = false;
        bool _checkoutShown = false;
    };

    /// A download's progress drawn on standard error as a bar:
    /// `NAME [#####-----]  34%  1.20 MiB / 3.50 MiB  850.00 KiB/s`, or without
    /// the bar and the total when its size is not known.
    class DownloadBar {
    public:
        explicit DownloadBar(std::string name) : _name(std::move(name)) {}

        DownloadBar(const DownloadBar&) = delete;
        DownloadBar& operator=(const DownloadBar&) = delete;
        ~DownloadBar() { finish(); }

        void progress(std::uint64_t done, std::uint64_t total) {
            const auto now = std::chrono::steady_clock::now();
            const bool complete = total > 0 && done >= total;
            if (done == 0 && total == 0) {
                return;  // Nothing heard yet.
            }
            if (!complete && now - _lastDrawn < std::chrono::milliseconds(100)) {
                return;
            }
            if (complete && _completeDrawn) {
                return;
            }
            _lastDrawn = now;
            _completeDrawn = complete;
            const double seconds = std::max(secondsSince(_start), 0.001);
            const std::string rate = gitBytes(static_cast<double>(done) / seconds, "/s");
            std::string line;
            if (total > 0) {
                const std::uint64_t shown = std::min<std::uint64_t>(100, done * 100 / total);
                const std::string tail =
                    std::format(" {:3}%  {} / {}  {}", shown, gitBytes(static_cast<double>(done)), gitBytes(static_cast<double>(total)), rate);
                // One width for the whole download, leaving room for the longest figures.
                if (_bar == 0) {
                    const std::size_t columns = errorColumns() - 1;
                    const std::size_t fixed = _name.size() + 3 + 48;
                    _bar = std::clamp<std::size_t>(columns > fixed ? columns - fixed : 10, 10, 50);
                }
                const std::size_t width = _bar;
                const auto filled = static_cast<std::size_t>(static_cast<double>(width) * static_cast<double>(std::min(done, total)) / static_cast<double>(total));
                line = _name + " [" + std::string(filled, '#') + std::string(width - filled, '-') + "]" + tail;
            } else {
                line = std::format("{}  {}  {}", _name, gitBytes(static_cast<double>(done)), rate);
            }
            std::string padded = line;
            if (padded.size() < _width) {
                padded.append(_width - padded.size(), ' ');
            }
            std::cerr << "\r" << padded << std::flush;
            _width = line.size();
            _open = true;
        }

        void finish() {
            if (_open) {
                std::cerr << "\n";
                _open = false;
            }
        }

    private:
        std::string _name;
        std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point _lastDrawn{};
        std::size_t _width = 0;
        std::size_t _bar = 0;
        bool _open = false;
        bool _completeDrawn = false;
    };

    const Logger filterLogger("filter");

    /// What `filterSymbols` is asked for.
    struct FilterRequest {
        std::vector<fs::path> libraries;
        std::optional<fs::path> index;
        bool noIndex = false;
        bool json = false;
        bool paths = false;
    };

    /// Prints the library symbols `predicate` chooses, as the top of this file says.
    int filterSymbols(const qicad::modification::Predicate& predicate, const FilterRequest& request) {
        qicad::LibraryManager libraries = request.libraries.empty() ? qicad::LibraryManager() : qicad::LibraryManager(request.libraries);
        if (request.noIndex) {
            libraries.setSymbolIndexPath(std::nullopt);
        } else if (request.index) {
            libraries.setSymbolIndexPath(*request.index);
        }
        auto found = timed("filter symbols", [&] { return qicad::SymbolLibrary::filterAll(predicate, libraries); });
        if (!found) {
            filterLogger.error("{}: {}", qicad::to_string(found.error().code), found.error().message);
            return 2;
        }
        if (request.json) {
            qicad::Json out = qicad::Json::array();
            for (const auto& symbol : *found) {
                const auto path = symbol.libraryPath.u8string();
                out.push_back({{"library", symbol.library}, {"name", symbol.name}, {"path", std::string(path.begin(), path.end())}});
            }
            std::cout << out.dump(2) << '\n';
        } else {
            for (const auto& symbol : *found) {
                if (request.paths) {
                    const auto path = symbol.libraryPath.u8string();
                    std::cout << symbol.libraryId() << '\t' << std::string_view(reinterpret_cast<const char*>(path.data()), path.size()) << '\n';
                } else {
                    std::cout << symbol.libraryId() << '\n';
                }
            }
        }
        return found->empty() ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    int installLibrary(std::string_view url, std::optional<fs::path> to) {
        namespace manager = qicad::libraryManager;
        if (!to) {
            const auto storage = qicad::LibraryManager::storageDirectory(manager::Owner::LibQiCad, manager::Scope::User);
            if (!storage) {
                installLogger.error("there is no directory for the user's libraries: give one with --to");
                return EXIT_FAILURE;
            }
            to = *storage / qicad::LibraryManager::installationName(url);
        }
        Terminal terminal;
        manager::InstallOptions options;
        options.credentials = [&](const manager::CredentialRequest& request) -> std::optional<manager::Credential> {
            if (!terminal.open()) {
                return std::nullopt;
            }
            if (request.attempt > 3) {
                terminal.tell("Too many attempts.\n");
                return std::nullopt;
            }
            if (request.attempt > 1) {
                terminal.tell("Those credentials were refused.\n");
            }
            if (request.usernameOnly) {
                const auto name = terminal.ask(std::format("User name for {} [git]: ", request.url));
                if (!name) {
                    return std::nullopt;
                }
                return manager::Username{name->empty() ? std::string("git") : *name};
            }
            if (request.sshKey) {
                const std::string user = request.username.value_or("git");
                const fs::path suggested = defaultSshKey();
                const auto key = terminal.ask(std::format("SSH key for {} (as {}) [{}]: ", request.url, user, suggested.string()));
                if (!key) {
                    return std::nullopt;
                }
                const fs::path privateKey = key->empty() ? suggested : fs::path(*key);
                const auto passphrase = terminal.ask(std::format("Passphrase for {} (empty for none): ", privateKey.string()), true);
                if (!passphrase) {
                    return std::nullopt;
                }
                return manager::SshKey{user, privateKey, std::nullopt, *passphrase};
            }
            if (request.password) {
                std::string user = request.username.value_or("");
                if (user.empty() || request.attempt > 1) {
                    const auto name = terminal.ask(std::format("User name for {}: ", request.url));
                    if (!name) {
                        return std::nullopt;
                    }
                    user = *name;
                }
                const auto password = terminal.ask(std::format("Password (or token) for {}: ", user), true);
                if (!password) {
                    return std::nullopt;
                }
                return manager::UsernamePassword{user, *password};
            }
            return std::nullopt;
        };
        options.unverifiedHost = [&](const manager::UnverifiedHost& host) {
            if (!terminal.open()) {
                return false;
            }
            if (host.ssh) {
                terminal.tell(
                    std::format("The authenticity of host '{}' can't be established (it is not in ~/.ssh/known_hosts, or its key differs).\n", host.host));
                if (!host.fingerprint.empty()) {
                    terminal.tell(std::format("Its key fingerprint is {}.\n", host.fingerprint));
                }
            } else {
                terminal.tell(std::format("The certificate of '{}' is not trusted.\n", host.host));
            }
            const auto answer = terminal.ask("Are you sure you want to continue connecting (yes/no)? ");
            return answer && *answer == "yes";
        };

        installLogger.info("installing {} in {}", url, to->string());
        // Progress, when there is a terminal to see it.
        std::optional<CloneDisplay> clone;
        std::optional<DownloadBar> download;
        if (errorIsTerminal()) {
            if (qicad::detail::installSource(url) == qicad::detail::InstallSource::Repository) {
                clone.emplace(*to);
                options.remoteText = [&](std::string_view text) { clone->remote(text); };
                options.cloneProgress = [&](const manager::CloneProgress& progress) {
                    clone->progress(progress);
                    return true;
                };
            } else {
                download.emplace(qicad::detail::unpackedName(url));
                options.progress = [&](std::uint64_t done, std::uint64_t total) {
                    download->progress(done, total);
                    return true;
                };
            }
        }
        qicad::LibraryManager libraries(std::vector<fs::path>{});
        const auto installed = timed("install", [&] { return libraries.install(url, *to, options); });
        if (clone) {
            clone->finish();
        }
        if (download) {
            download->finish();
        }
        if (!installed) {
            installLogger.error("{}: {}: {}", url, qicad::to_string(installed.error().code), installed.error().message);
            return EXIT_FAILURE;
        }
        installLogger.info("installed {} symbol, {} footprint and {} 3D model librar(ies) in {}", installed->symbolLibraries.size(),
                           installed->footprintLibraries.size(), installed->modelLibraries.size(), installed->path.string());
        for (const auto& library : installed->symbolLibraries) {
            std::cout << library.string() << "\n";
        }
        for (const auto& library : installed->footprintLibraries) {
            std::cout << library.string() << "\n";
        }
        for (const auto& library : installed->modelLibraries) {
            std::cout << library.string() << "\n";
        }
        return EXIT_SUCCESS;
    }

}  // namespace

int main(int argc, char* argv[]) {
    // Reported, under `--timing`, as main returns.
    const StageTimer total("total");
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> rawArgs(argv, static_cast<std::size_t>(argc));
    std::vector<std::string_view> args(rawArgs.begin() + 1, rawArgs.end());
    qicad::ReadOptions options;
    bool dryRun = false;
    while (!args.empty() && args.front().starts_with('-')) {
        const std::string_view given = args.front();
        const bool known = !spellOut({}, args, 0);
        if (known && args.front() == "--help") {
            writeUsage(std::cout);
            return EXIT_SUCCESS;
        }
        if (known && args.front() == "--lenient") {
            options.validation = qicad::Validation::Lenient;
        } else if (known && args.front() == "--dry-run") {
            dryRun = true;
        } else if (known && args.front() == "--timing") {
            reportTimings = true;
        } else if (known && args.front() == "--verbose") {
            verbose = true;
            qicad::detail::logging::setLevel(qicad::detail::logging::Level::Debug);
        } else {
            std::cerr << "qicad: " << given << " is not an option that goes before the command\n";
            return usage();
        }
        args.erase(args.begin());
    }
    if (args.empty()) {
        return usage();
    }
    const std::string_view command = args.front();
    args.erase(args.begin());

    if (!args.empty()) {
        if (const auto wrong = spellOut(command, args, 0)) {
            return wrongArguments(command, *wrong);
        }
    }
    if (!args.empty() && args.front() == "--help" && helpOf(command) != nullptr) {
        writeUsage(std::cout, command);
        return EXIT_SUCCESS;
    }
    // Refused rather than ignored, as the command would write files all the same.
    constexpr auto withoutDryRun = std::to_array<std::string_view>({"assignFootprints", "exportBom", "exportDrill", "exportGerbers", "exportGltf", "exportPdf",
                                                                    "exportPlacement", "exportPng", "exportPs", "exportStep", "exportSvg", "filterSymbols", "installLibrary",
                                                                    "roundtrip"});
    if (dryRun && std::ranges::contains(withoutDryRun, command)) {
        return wrongArguments(command, "this command has no dry run, so does not take --dry-run");
    }

    if (command == "validate" && !args.empty()) {
        bool ok = true;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            ok = handle(fs::path(args[i]), std::nullopt, options) && ok;
        }
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "upgrade") {
        UpgradeRequest request;
        request.dryRun = dryRun;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--project" && i + 1 < args.size()) {
                request.project = fs::path(args[++i]);
                if (request.project->extension() != ".kicad_pro") {
                    return wrongArguments(command, std::format("--project takes a .kicad_pro file, not {}", args[i]));
                }
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], i + 1 == args.size()));
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.empty()) {
            return wrongArguments(command, "give the files or directories to upgrade");
        }
        return upgradeFiles(files, options, request);
    }
    if (command == "downgrade") {
        std::optional<DowngradeRequest> request;
        std::optional<fs::path> project;
        bool force = false;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--to" && i + 1 < args.size()) {
                const auto release = releaseNamed(args[++i]);
                if (!release) {
                    return wrongArguments(command, std::format("--to takes a KiCad major version this library writes for, 10, not {}", args[i]));
                }
                request = DowngradeRequest{.release = *release};
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                project = args[++i];
            } else if (args[i] == "--force") {
                force = true;
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], i + 1 == args.size()));
            } else {
                files.push_back(args[i]);
            }
        }
        if (!request) {
            return wrongArguments(command, "give the KiCad major version to write for with --to");
        }
        if (files.empty()) {
            return wrongArguments(command, "give the files or directories to downgrade");
        }
        request->dryRun = dryRun;
        request->force = force;
        request->project = std::move(project);
        return downgradeFiles(files, options, *request);
    }
    if (command == "roundtrip" && args.size() == 2) {
        const fs::path input(args[0]);
        const fs::path output(args[1]);
        if (directoryName(input).extension() != directoryName(output).extension() ||
            qicad::libraryTable::kindOf(input) != qicad::libraryTable::kindOf(output)) {
            Logger("roundtrip").error("input and output must be files of the same type");
            return EXIT_FAILURE;
        }
        return handle(input, output, options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "exportPdf" || command == "exportPs" || command == "exportSvg" || command == "exportPng") {
        using Format = DrawingOptions::Format;
        DrawingOptions colours;
        colours.format = command == "exportPs"    ? Format::PostScript
                         : command == "exportSvg" ? Format::Svg
                         : command == "exportPng" ? Format::Png
                                                  : Format::Pdf;
        const bool paged = colours.format == Format::Svg || colours.format == Format::Png;
        bool refill = false;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--refill-zones") {
                refill = true;
            } else if (args[i] == "--net-colours") {
                colours.nets = true;
            } else if (args[i] == "--no-rats-nest") {
                colours.ratsNest = false;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                colours.project = fs::path(args[++i]);
            } else if (args[i] == "--stylesheet" && i + 1 < args.size()) {
                colours.stylesheet = fs::path(args[++i]);
            } else if (colours.format == Format::Pdf && args[i] == "--kicad-quirk" && i + 1 < args.size()) {
                const auto quirk = qicad::schematic::kicadQuirk(args[++i]);
                if (!quirk) {
                    return wrongArguments(command, std::format("{} is not one of KiCad's schematic quirks", args[i]));
                }
                colours.schematicQuirks.insert(*quirk);
            } else if (colours.format == Format::Pdf && args[i] == "--kicad-quirks") {
                const auto all = qicad::schematic::allKiCadQuirks();
                colours.schematicQuirks.insert(all.begin(), all.end());
            } else if (paged && args[i] == "--page" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                const unsigned long long page = std::strtoull(value.c_str(), &end, 10);
                if (value.empty() || *end != '\0' || value.front() == '-') {
                    return usage(command);
                }
                colours.page = static_cast<std::size_t>(page);
            } else if (colours.format == Format::Png && args[i] == "--dpi" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                colours.dotsPerInch = std::strtod(value.c_str(), &end);
                if (value.empty() || *end != '\0') {
                    return usage(command);
                }
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2 && colours.format == Format::Pdf && fs::path(files[0]).extension() == ".kicad_sch") {
            if (refill || colours.nets || !colours.ratsNest) {
                return usage(command);
            }
            return exportSchematic(fs::path(files[0]), fs::path(files[1]), options, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        if (files.size() == 2 && colours.schematicQuirks.empty()) {
            return exportBoard(fs::path(files[0]), fs::path(files[1]), options, refill, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    if (command == "exportGerbers") {
        FabricationRequest request;
        qicad::board::GerberOptions& gerbers = request.gerbers.emplace();
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const bool more = i + 1 < args.size();
            if (args[i] == "--refill-zones") {
                request.refill = true;
            } else if (args[i] == "--project" && more) {
                request.project = fs::path(args[++i]);
            } else if (args[i] == "--layers" && more) {
                gerbers.layers = commaList(args[++i]);
            } else if (args[i] == "--common-layers" && more) {
                gerbers.commonLayers = commaList(args[++i]);
            } else if (args[i] == "--precision" && more) {
                const std::string_view value = args[++i];
                if (value != "5" && value != "6") {
                    return usage(command);
                }
                gerbers.precision = value == "5" ? 5 : 6;
            } else if (args[i] == "--no-protel-ext") {
                gerbers.protelExtensions = false;
            } else if (args[i] == "--no-x2") {
                gerbers.x2 = false;
            } else if (args[i] == "--no-netlist") {
                gerbers.netlistAttributes = false;
            } else if (args[i] == "--no-job-file") {
                gerbers.createJobFile = false;
            } else if (args[i] == "--subtract-soldermask") {
                gerbers.subtractMaskFromSilk = true;
            } else if (args[i] == "--use-drill-file-origin") {
                gerbers.useAuxOrigin = true;
            } else if (args[i] == "--exclude-refdes") {
                gerbers.plotReferences = false;
            } else if (args[i] == "--exclude-value") {
                gerbers.plotValues = false;
            } else if (args[i] == "--sketch-pads-on-fab-layers") {
                gerbers.sketchPadsOnFab = true;
            } else if (args[i] == "--hide-dnp-on-fab") {
                gerbers.hideDnpOnFab = true;
            } else if (args[i] == "--no-crossout-dnp-on-fab") {
                gerbers.crossoutDnpOnFab = false;
            } else if (args[i] == "--variant" && more) {
                gerbers.variant = std::string(args[++i]);
            } else if (args[i].starts_with("--")) {
                return usage(command);
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2) {
            return exportFabrication(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage(command);
    }
    if (command == "exportDrill") {
        using Drill = qicad::board::DrillOptions;
        FabricationRequest request;
        Drill& drills = request.drills.emplace();
        drills.units = Drill::Units::Millimetres;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const bool more = i + 1 < args.size();
            const auto choose = [&]<class E>(E& member, std::initializer_list<std::pair<std::string_view, E>> choices) {
                const std::string_view value = args[++i];
                for (const auto& [name, choice] : choices) {
                    if (value == name) {
                        member = choice;
                        return true;
                    }
                }
                return false;
            };
            bool ok = true;
            if (args[i] == "--project" && more) {
                request.project = fs::path(args[++i]);
            } else if (args[i] == "--format" && more) {
                ok = choose(drills.format, {{"excellon", Drill::Format::Excellon}, {"gerber", Drill::Format::Gerber}});
            } else if (args[i] == "--drill-origin" && more) {
                ok = choose(drills.origin, {{"absolute", Drill::Origin::Absolute}, {"plot", Drill::Origin::Plot}});
            } else if (args[i] == "--units" && more) {
                ok = choose(drills.units, {{"mm", Drill::Units::Millimetres}, {"in", Drill::Units::Inches}});
            } else if (args[i] == "--zeros" && more) {
                ok = choose(drills.zeros, {{"decimal", Drill::ZeroFormat::Decimal},
                                           {"suppressleading", Drill::ZeroFormat::SuppressLeading},
                                           {"suppresstrailing", Drill::ZeroFormat::SuppressTrailing},
                                           {"keep", Drill::ZeroFormat::Keep}});
            } else if (args[i] == "--oval-format" && more) {
                ok = choose(drills.ovalFormat, {{"alternate", Drill::OvalFormat::Alternate}, {"route", Drill::OvalFormat::Route}});
            } else if (args[i] == "--gerber-precision" && more) {
                ok = choose(drills.gerberPrecision, {{"5", 5}, {"6", 6}});
            } else if (args[i] == "--mirror-y") {
                drills.mirrorY = true;
            } else if (args[i] == "--minimal-header") {
                drills.minimalHeader = true;
            } else if (args[i] == "--separate-th") {
                drills.combinePlatedAndNonPlated = false;
            } else if (args[i] == "--report") {
                drills.generateReport = true;
            } else if (args[i] == "--report-path" && more) {
                drills.reportFilename = std::string(args[++i]);
            } else if (args[i].starts_with("--")) {
                ok = false;
            } else {
                files.push_back(args[i]);
            }
            if (!ok) {
                return usage(command);
            }
        }
        if (files.size() == 2) {
            return exportFabrication(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage(command);
    }
    if (command == "exportBom" || command == "exportPlacement") {
        AssemblyRequest request;
        request.bom = command == "exportBom";
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const bool more = i + 1 < args.size();
            if (args[i] == "--project" && more) {
                request.project = fs::path(args[++i]);
            } else if (args[i] == "--variant" && more) {
                request.variant = std::string(args[++i]);
            } else if (args[i] == "--profile" && more) {
                request.profile = std::string(args[++i]);
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], !more));
            } else {
                files.push_back(args[i]);
            }
        }
        if (request.profile.empty()) {
            return wrongArguments(command, "--profile is required");
        }
        if (files.size() == 2) {
            return exportAssembly(fs::path(files[0]), fs::path(files[1]), options, request) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage(command);
    }
    if (command == "exportStep" || command == "exportGltf") {
        using Step = qicad::board::StepOptions;
        StepRequest request;
        request.gltf = command == "exportGltf";
        Step& step = request.step;
        step.substituteModels = false;  // kicad-cli's default
        // This tool's defaults: all the copper, silkscreen, finish and
        // solder mask, vias cut through the board and filled.
        step.tracks = step.pads = step.zones = step.innerCopper = true;
        step.silkscreen = step.solderMask = step.copperFinish = step.solder = true;
        step.cutViasInBody = step.fillAllVias = true;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const bool more = i + 1 < args.size();
            bool ok = true;
            if (args[i] == "--project" && more) {
                request.project = fs::path(args[++i]);
            } else if (args[i] == "--stylesheet" && more) {
                request.stylesheet = fs::path(args[++i]);
            } else if (args[i] == "--refill-zones") {
                request.refill = true;
            } else if (args[i] == "--no-board-body") {
                step.boardBody = false;
            } else if (args[i] == "--no-tracks") {
                step.tracks = false;
            } else if (args[i] == "--no-pads") {
                step.pads = false;
            } else if (args[i] == "--no-zones") {
                step.zones = false;
            } else if (args[i] == "--no-inner-copper") {
                step.innerCopper = false;
            } else if (args[i] == "--no-silkscreen") {
                step.silkscreen = false;
            } else if (args[i] == "--no-soldermask") {
                step.solderMask = false;
            } else if (args[i] == "--no-finish") {
                step.copperFinish = false;
            } else if (args[i] == "--no-solder") {
                step.solder = false;
            } else if (args[i] == "--solder-through-hole") {
                step.solderThroughHole = true;
            } else if (args[i] == "--net-filter" && more) {
                for (std::string pattern : commaList(args[++i])) {
                    const auto first = pattern.find_first_not_of(" \t");
                    const auto last = pattern.find_last_not_of(" \t");
                    if (first != std::string::npos) {
                        step.netFilter.push_back(pattern.substr(first, last - first + 1));
                    }
                }
            } else if (args[i] == "--no-cut-vias-in-body") {
                step.cutViasInBody = false;
            } else if (args[i] == "--no-fill-all-vias") {
                step.fillAllVias = false;
            } else if (args[i] == "--no-extra-pad-thickness") {
                step.extraPadThickness = false;
            } else if (args[i] == "--fuse-shapes") {
                step.fuseShapes = true;
            } else if (args[i] == "--no-fuse-shapes") {
                step.fuseShapes = false;
            } else if (args[i] == "--drill-origin") {
                step.origin = Step::Origin::Auxiliary;
            } else if (args[i] == "--grid-origin") {
                step.origin = Step::Origin::Grid;
            } else if (args[i] == "--user-origin" && more) {
                const auto point = userOrigin(args[++i]);
                ok = point.has_value();
                step.userOrigin = point.value_or(qicad::Point2d());
            } else if (args[i] == "--variant" && more) {
                step.variant = std::string(args[++i]);
            } else if (args[i] == "--max-error" && more && request.gltf) {
                const auto value = decimal(args[++i]);
                ok = value && *value > 0.0;
                request.maxError = value.value_or(0.0);
            } else if (args[i] == "--estimate-materials" && request.gltf) {
                request.estimateMaterials = true;
            } else if (args[i] == "--no-melt-solder" && request.gltf) {
                request.meltSolder = false;
            } else if (args[i] == "--solder-max-error" && more && request.gltf) {
                const auto value = decimal(args[++i]);
                ok = value && *value > 0.0;
                request.solderMaxError = value.value_or(0.0);
            } else if (args[i] == "--image-cache" && more && request.gltf) {
                request.imageCache = fs::path(args[++i]);
            } else if (args[i] == "--no-components") {
                step.components = false;
            } else if (args[i] == "--board-only") {
                step.boardOnly = true;
            } else if (args[i] == "--no-unspecified") {
                step.includeUnspecified = false;
            } else if (args[i] == "--no-dnp") {
                step.includeDnp = false;
            } else if (args[i] == "--subst-models") {
                step.substituteModels = true;
            } else if (args[i] == "--component-filter" && more) {
                const std::string_view list = args[++i];
                std::size_t at = 0;
                while (at < list.size()) {
                    const std::size_t start = list.find_first_not_of(", \t", at);
                    if (start == std::string_view::npos) {
                        break;
                    }
                    const std::size_t end = std::min(list.find_first_of(", \t", start), list.size());
                    step.componentFilter.emplace_back(list.substr(start, end - start));
                    at = end;
                }
            } else if (args[i] == "--fp-lib-table" && more) {
                request.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && more) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                ok = equals != std::string_view::npos && equals != 0;
                if (ok) {
                    request.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
                }
            } else if (args[i].starts_with("--")) {
                ok = false;
            } else {
                files.push_back(args[i]);
            }
            if (!ok) {
                return usage(command);
            }
        }
        if (files.size() == 2) {
            return exportStepModel(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage(command);
    }
    if (command == "check") {
        return check(args, options);
    }
    if (command == "annotate") {
        using Numbering = qicad::schematic::AnnotationNumbering;
        using Order = qicad::schematic::AnnotationOrder;
        AnnotateRequest request;
        request.dryRun = dryRun;
        bool numbers = false;  // Whether an option that clearing does not take was given.
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            const bool more = i + 1 < args.size();
            const auto isNumbering = [&](bool is) {
                numbers = numbers || is;
                return is;
            };
            if (args[i] == "--clear") {
                request.clear = true;
            } else if (args[i] == "--project" && more) {
                request.project = fs::path(args[++i]);
            } else if (args[i] == "--sheet" && more) {
                request.sheet = std::string(args[++i]);
            } else if (args[i] == "--no-recurse") {
                request.options.scope.recursive = false;
            } else if (isNumbering(args[i] == "--reset")) {
                request.options.reset = true;
            } else if (isNumbering(args[i] == "--regroup")) {
                request.options.regroupUnits = true;
            } else if (isNumbering(args[i] == "--reuse")) {
                request.options.reuseReferences = true;
            } else if (isNumbering(args[i] == "--no-reuse")) {
                request.options.reuseReferences = false;
            } else if (isNumbering(args[i] == "--sort" && more)) {
                const std::string_view order = args[++i];
                if (order != "x" && order != "y") {
                    return wrongArguments(command, std::format("--sort takes x or y, not {}", order));
                }
                request.options.order = order == "x" ? Order::ByX : Order::ByY;
            } else if (isNumbering(args[i] == "--numbering" && more)) {
                const std::string_view numbering = args[++i];
                if (numbering != "first-free" && numbering != "sheet-x100" && numbering != "sheet-x1000") {
                    return wrongArguments(command, std::format("--numbering takes first-free, sheet-x100 or sheet-x1000, not {}", numbering));
                }
                request.options.numbering = numbering == "first-free"   ? Numbering::FirstFree
                                            : numbering == "sheet-x100" ? Numbering::SheetTimes100
                                                                        : Numbering::SheetTimes1000;
            } else if (isNumbering(args[i] == "--after" && more)) {
                const std::string_view value = args[++i];
                std::int64_t after = 0;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), after);
                if (error != std::errc{} || end != value.data() + value.size()) {
                    return wrongArguments(command, std::format("--after takes a whole number, not {}", value));
                }
                request.options.firstFreeAfter = after;
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], !more));
            } else {
                files.push_back(args[i]);
            }
        }
        if (request.options.regroupUnits && !request.options.reset) {
            return wrongArguments(command, "--regroup needs --reset");
        }
        if (request.clear && numbers) {
            return wrongArguments(command, "--clear gives no numbers, so takes no option for how to");
        }
        if (!request.options.scope.recursive && !request.sheet) {
            return wrongArguments(command, "--no-recurse needs --sheet");
        }
        const auto input = projectInput(files, request.project);
        if (!input) {
            return wrongArguments(command, input.error());
        }
        return annotateSchematic(*input, options, std::move(request));
    }
    if (command == "renumberPages") {
        std::optional<fs::path> project;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--project" && i + 1 < args.size()) {
                project = fs::path(args[++i]);
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], i + 1 == args.size()));
            } else {
                files.push_back(args[i]);
            }
        }
        const auto input = projectInput(files, project);
        if (!input) {
            return wrongArguments(command, input.error());
        }
        return renumberPages(*input, options, project, dryRun);
    }
    if (command == "assignFootprints") {
        std::vector<std::string_view> operands;
        CheckOptions libraries;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--fp-lib-table" && i + 1 < args.size()) {
                libraries.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && i + 1 < args.size()) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return wrongArguments(command, std::format("--var takes NAME=VALUE, not {}", assignment));
                }
                libraries.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], i + 1 == args.size()));
            } else {
                operands.push_back(args[i]);
            }
        }
        if (operands.size() != 1) {
            return wrongArguments(command, "give one project or schematic");
        }
        const fs::path input(operands.front());
        if (input.extension() != ".kicad_sch" && input.extension() != ".kicad_pro") {
            return wrongArguments(command, std::format("{} is not a .kicad_sch or .kicad_pro file", operands.front()));
        }
        return assignFootprints(input, options, libraries);
    }
    if (command == "updateBoard") {
        UpdateBoardRequest request;
        request.options.dryRun = dryRun;
        std::vector<std::string_view> operands;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--relink") {
                request.options.relinkByReference = true;
            } else if (args[i] == "--keep-footprints") {
                request.options.replaceFootprints = false;
            } else if (args[i] == "--delete-unused") {
                request.options.deleteUnusedFootprints = true;
            } else if (args[i] == "--override-locks") {
                request.options.overrideLocks = true;
            } else if (args[i] == "--group") {
                request.options.groupFootprints = true;
            } else if (args[i] == "--keep-fields") {
                request.options.updateFields = false;
            } else if (args[i] == "--remove-extra-fields") {
                request.options.removeExtraFields = true;
            } else if (args[i] == "--variant" && i + 1 < args.size()) {
                request.variant = std::string(args[++i]);
            } else if (args[i] == "--fp-lib-table" && i + 1 < args.size()) {
                request.libraries.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && i + 1 < args.size()) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return wrongArguments(command, std::format("--var takes NAME=VALUE, not {}", assignment));
                }
                request.libraries.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], false));
            } else {
                operands.push_back(args[i]);
            }
        }
        const auto files = syncFiles(operands);
        if (const auto* wrong = std::get_if<std::string>(&files)) {
            return wrongArguments(command, *wrong);
        }
        const auto& given = std::get<SyncFiles>(files);
        return updateBoard(given.board, *given.design, options, request);
    }
    if (command == "updateSchematic") {
        qicad::schematic::BoardUpdateOptions request;
        request.dryRun = dryRun;
        std::vector<std::string_view> operands;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--relink") {
                request.relinkByReference = true;
            } else if (args[i] == "--no-references") {
                request.references = false;
            } else if (args[i] == "--no-values") {
                request.values = false;
            } else if (args[i] == "--no-footprints") {
                request.footprints = false;
            } else if (args[i] == "--no-attributes") {
                request.attributes = false;
            } else if (args[i] == "--no-other-fields") {
                request.otherFields = false;
            } else if (args[i] == "--no-net-names") {
                request.netNames = false;
            } else if (args[i] == "--no-unit-swaps") {
                request.preferUnitSwaps = false;
            } else if (args[i] == "--no-pin-swaps") {
                request.preferPinSwaps = false;
            } else if (args[i] == "--allow-pin-swaps") {
                request.allowUnconstrainedPinSwaps = true;
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], false));
            } else {
                operands.push_back(args[i]);
            }
        }
        const auto files = syncFiles(operands);
        if (const auto* wrong = std::get_if<std::string>(&files)) {
            return wrongArguments(command, *wrong);
        }
        const auto& given = std::get<SyncFiles>(files);
        return updateSchematic(*given.design, given.board, options, request);
    }
    if (command == "modifyItems") {
        using Extent = qicad::schematic::ItemScope::Extent;
        SymbolsRequest schematics;
        FootprintsRequest boards;
        schematics.dryRun = boards.dryRun = dryRun;
        bool recursive = false;
        bool wholeProject = false;
        std::vector<std::string_view> operands;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--recursive") {
                recursive = true;
            } else if (args[i] == "--whole-project") {
                wholeProject = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                boards.project = fs::path(args[++i]);
            } else if (args[i] == "--sym-lib-table" && i + 1 < args.size()) {
                schematics.libraries.symbolLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--fp-lib-table" && i + 1 < args.size()) {
                boards.libraries.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && i + 1 < args.size()) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return wrongArguments(command, std::format("--var takes NAME=VALUE, not {}", assignment));
                }
                const std::string name(assignment.substr(0, equals));
                schematics.libraries.variables[name] = std::string(assignment.substr(equals + 1));
                boards.libraries.variables[name] = std::string(assignment.substr(equals + 1));
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], false));
            } else {
                operands.push_back(args[i]);
            }
        }
        if (recursive && wholeProject) {
            return wrongArguments(command, "give only one of --recursive and --whole-project");
        }
        schematics.extent = wholeProject ? Extent::Project : recursive ? Extent::Hierarchy : Extent::Files;
        const auto isFileName = [](std::string_view operand) {
            return operand.ends_with(".kicad_sch") || operand.ends_with(".kicad_pro") || operand.ends_with(".kicad_pcb");
        };
        if (std::ranges::any_of(operands | std::views::take(2), isFileName)) {
            return wrongArguments(command, "give the predicate and the transform first, then the files");
        }
        if (operands.size() < 3) {
            return wrongArguments(command, "give the predicate choosing items, the transform changing them, and the schematics or boards");
        }
        const std::vector<std::string_view> files(operands.begin() + 2, operands.end());
        std::size_t boardFiles = 0;
        for (const std::string_view file : files) {
            const fs::path path(file);
            if (path.extension() == ".kicad_pcb") {
                ++boardFiles;
                continue;
            }
            if (path.extension() == ".kicad_pro" && !wholeProject) {
                return wrongArguments(command, std::format("{} is a project: give --whole-project to change all of it, or name its schematics", file));
            }
            if (path.extension() != ".kicad_sch" && path.extension() != ".kicad_pro") {
                return wrongArguments(command, std::format("{} is not a .kicad_sch, .kicad_pro or .kicad_pcb file", file));
            }
        }
        if (boardFiles != 0 && boardFiles != files.size()) {
            return wrongArguments(command, "give only schematics (or projects), or only boards");
        }
        const bool onBoards = boardFiles != 0;
        if (onBoards && (recursive || wholeProject)) {
            return wrongArguments(command, std::format("{} is for schematics", recursive ? "--recursive" : "--whole-project"));
        }
        if (!onBoards && boards.project) {
            return wrongArguments(command, "--project FILE is for boards: a schematic's project is found by itself (--whole-project changes all of it)");
        }
        const auto predicate = onBoards ? qicad::board::parseItemPredicate(operands[0]) : qicad::schematic::parseItemPredicate(operands[0]);
        if (!predicate) {
            return wrongArguments(command, std::format("the predicate {}", predicate.error().message));
        }
        const auto transform = onBoards ? qicad::board::parseItemTransform(operands[1]) : qicad::schematic::parseItemTransform(operands[1]);
        if (!transform) {
            return wrongArguments(command, std::format("the transform {}", transform.error().message));
        }
        return onBoards ? modifyBoardItems(files, options, *predicate, *transform, boards) : modifySchematicItems(files, options, *predicate, *transform, schematics);
    }
    if (command == "boardSetting" || command == "schematicSetting") {
        const bool onBoard = command == "boardSetting";
        SettingRequest request;
        request.dryRun = dryRun;
        std::vector<std::string_view> operands;
        bool optionsOver = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
            // What follows `set FILE NAME` is the value, whatever it looks like.
            if (operands.size() == 3 && operands.front() == "set") {
                operands.push_back(args[i]);
                continue;
            }
            if (!optionsOver) {
                if (const auto wrong = spellOut(command, args, i)) {
                    return wrongArguments(command, *wrong);
                }
            }
            if (optionsOver || !args[i].starts_with("--")) {
                operands.push_back(args[i]);
            } else if (args[i] == "--") {
                optionsOver = true;
            } else if (args[i] == "--long") {
                request.described = true;
            } else if (args[i] == "--set") {
                request.storedOnly = true;
            } else if (args[i] == "--recursive") {
                request.recursive = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                request.project = fs::path(args[++i]);
            } else {
                return wrongArguments(command, unknownOption(args[i], args[i] == "--project"));
            }
        }
        if (operands.empty()) {
            return wrongArguments(command, "give ls, get, set, unset or interact");
        }
        const std::string_view verb = operands.front();
        const std::size_t wanted = verb == "ls" || verb == "interact" ? 2 : verb == "get" || verb == "unset" ? 3 : verb == "set" ? 4 : 0;
        if (wanted == 0) {
            return wrongArguments(command, std::format("{} is not ls, get, set, unset or interact", verb));
        }
        if (operands.size() != wanted && !(verb == "ls" && operands.size() == 3)) {
            return wrongArguments(command, std::format("{} takes {}", verb,
                                                       verb == "ls"         ? "a file, and the start of the names to list if not all"
                                                       : verb == "interact" ? "a file"
                                                       : verb == "set"      ? "a file, the setting and its value"
                                                                            : "a file and the setting"));
        }
        request.verb = verb == "ls"         ? SettingRequest::Verb::List
                       : verb == "get"      ? SettingRequest::Verb::Get
                       : verb == "set"      ? SettingRequest::Verb::Set
                       : verb == "interact" ? SettingRequest::Verb::Interact
                                            : SettingRequest::Verb::Unset;
        if ((request.described || request.storedOnly || request.recursive) && request.verb != SettingRequest::Verb::List) {
            return wrongArguments(command, "--long, --set and --recursive are options of ls");
        }
        if (request.dryRun && request.verb == SettingRequest::Verb::Interact) {
            return wrongArguments(command, "interact has no dry run, so does not take --dry-run");
        }
        request.file = fs::path(operands[1]);
        const std::string_view extension = onBoard ? ".kicad_pcb" : ".kicad_sch";
        if (request.file.extension() != extension) {
            return wrongArguments(command, std::format("{} is not a {} file", operands[1], extension));
        }
        if (operands.size() > 2) {
            request.name = std::string(operands[2]);
        }
        if (operands.size() > 3) {
            request.value = std::string(operands[3]);
        }
        return onBoard ? boardSetting(request, options) : schematicSetting(request, options);
    }
    if (command == "filterSymbols") {
        FilterRequest request;
        std::vector<std::string_view> operands;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--index" && i + 1 < args.size()) {
                request.index = fs::path(args[++i]);
            } else if (args[i] == "--no-index") {
                request.noIndex = true;
            } else if (args[i] == "--json") {
                request.json = true;
            } else if (args[i] == "--paths") {
                request.paths = true;
            } else if (args[i].starts_with("--")) {
                return wrongArguments(command, unknownOption(args[i], args[i] == "--index"));
            } else {
                operands.push_back(args[i]);
            }
        }
        if (request.index && request.noIndex) {
            return wrongArguments(command, "give only one of --index and --no-index");
        }
        if (request.json && request.paths) {
            return wrongArguments(command, "--json gives the paths already, so does not take --paths");
        }
        if (operands.empty()) {
            return wrongArguments(command, "give the predicate choosing symbols, then any libraries to search");
        }
        for (const std::string_view operand : operands | std::views::drop(1)) {
            request.libraries.emplace_back(fs::path(operand));
            std::error_code error;
            if (!fs::exists(request.libraries.back(), error)) {
                return wrongArguments(command, std::format("{} does not exist", operand));
            }
        }
        const auto predicate = qicad::symbolLibrary::parseFilter(operands.front());
        if (!predicate) {
            return wrongArguments(command, std::format("the predicate {}", predicate.error().message));
        }
        return filterSymbols(*predicate, request);
    }
    if (command == "installLibrary") {
        std::optional<fs::path> to;
        std::vector<std::string_view> urls;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (const auto wrong = spellOut(command, args, i)) {
                return wrongArguments(command, *wrong);
            }
            if (args[i] == "--to" && i + 1 < args.size()) {
                to = fs::path(args[++i]);
            } else {
                urls.push_back(args[i]);
            }
        }
        if (urls.size() == 1 && !urls.front().starts_with("--") && options.validation == qicad::Validation::Strict) {
            return installLibrary(urls.front(), to);
        }
    }
    return usage(command);
}
