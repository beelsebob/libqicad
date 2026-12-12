// qicad: validate, round-trip or upgrade KiCad files, draw a board to PDF,
// PostScript, SVG or PNG, export its Gerber and drill files, or check its
// design rules.
//
//   qicad [--timing] COMMAND ...
//
// where COMMAND is one of:
//
//   validate [--lenient] FILE|DIRECTORY...
//   roundtrip [--lenient] INPUT OUTPUT
//   upgrade [--lenient] FILE|DIRECTORY...
//   exportPdf [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf
//   exportPdf [--lenient] [--project FILE.kicad_pro] [--stylesheet FILE.json]
//             SCHEMATIC.kicad_sch OUTPUT.pdf
//   exportPs [--lenient] [--refill-zones] [--net-colours]
//            [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps
//   exportSvg [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]
//             BOARD.kicad_pcb OUTPUT.svg
//   exportPng [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]
//             BOARD.kicad_pcb OUTPUT.png
//   drc [--lenient] [--refill-zones] [--json | --rpt] [--all] [--colour auto|always|never]
//       [--kicad-quirk NAME]... [--kicad-quirks]
//       [--project FILE.kicad_pro] [--rules FILE.kicad_dru] BOARD.kicad_pcb
//   erc [--lenient] [--json | --rpt | --rpt-json] [--units mm|in|mils] [--all]
//       [--colour auto|always|never] [--project FILE.kicad_pro]
//       [--sym-lib-table FILE] [--fp-lib-table FILE] [--var NAME=VALUE]... [--no-libraries]
//       SCHEMATIC.kicad_sch
//   exportGerbers [--lenient] [--refill-zones] [--project FILE.kicad_pro]
//                 [--layers LIST] [--common-layers LIST] [--precision 5|6] [--no-protel-ext]
//                 [--no-x2] [--no-netlist] [--no-job-file] [--subtract-soldermask]
//                 [--use-drill-file-origin] [--exclude-refdes] [--exclude-value]
//                 [--sketch-pads-on-fab-layers] [--hide-dnp-on-fab] [--no-crossout-dnp-on-fab]
//                 [--variant NAME] BOARD.kicad_pcb DIRECTORY
//   exportDrill [--lenient] [--project FILE.kicad_pro] [--format excellon|gerber]
//               [--drill-origin absolute|plot] [--units mm|in]
//               [--zeros decimal|suppressleading|suppresstrailing|keep] [--mirror-y]
//               [--minimal-header] [--separate-th] [--oval-format alternate|route]
//               [--gerber-precision 5|6] [--report] [--report-path FILE]
//               BOARD.kicad_pcb DIRECTORY
//   exportStep [--lenient] [--refill-zones] [--project FILE.kicad_pro] [--stylesheet FILE.json]
//              [--no-board-body] [--no-tracks] [--no-pads] [--no-zones]
//              [--no-inner-copper] [--no-silkscreen] [--no-soldermask]
//              [--no-finish] [--no-solder] [--solder-through-hole] [--net-filter LIST] [--no-cut-vias-in-body]
//              [--no-fill-all-vias] [--no-extra-pad-thickness] [--fuse-shapes | --no-fuse-shapes]
//              [--drill-origin | --grid-origin]
//              [--user-origin XxY[mm|in]] [--variant NAME] [--no-components] [--board-only]
//              [--no-unspecified] [--no-dnp] [--subst-models] [--component-filter LIST]
//              [--fp-lib-table FILE] [--var NAME=VALUE]... BOARD.kicad_pcb OUTPUT.step|OUTPUT.stpz
//   exportGltf [the options of exportStep] [--max-error MM] [--estimate-materials]
//              [--no-melt-solder] [--solder-max-error MM] [--image-cache DIRECTORY]
//              BOARD.kicad_pcb OUTPUT.glb|OUTPUT.gltf
//   installLibrary [--to DIRECTORY] URL
//
// Progress, warnings and errors are logged on standard error, a line each
// giving the time, the level, the component (read, write, zones, export, drc or
// timing) and the message.
//
// `--timing`, an option of the tool that comes before the command, logs the
// wall-clock time each stage took as it ends (reading each file, filling zones,
// drawing and writing the drawing, checking design rules, writing each output),
// then the whole run's.
//
// FILE / INPUT / OUTPUT must end in .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch,
// .kicad_sym, .kicad_dru, .kicad_wks, .kicad_jobset or .kicad_dbl, be named fp-lib-table or sym-lib-table, or be a
// directory: a design block if its name ends in .kicad_block, a design-block library if it ends in
// .kicad_blocks, a symbol library if it ends in .kicad_symdir, a footprint library otherwise.  A
// footprint file is round-tripped with its board-instance members; a footprint library's items are
// written in library context into OUTPUT (created if missing), leaving other files there alone.  A
// symbol library is written into OUTPUT (created if missing) member by member, leaving other files
// there alone.  A design block is written as OUTPUT (named after it); a design-block library's blocks
// are written into OUTPUT (created if missing), leaving other entries there alone.  A block with
// problems (lenient mode) is reported and not written.
//
// `upgrade` reads each FILE or DIRECTORY and writes it back in place as the
// latest version of its format: legacy forms are converted as reading converts
// them, and a project's or local-state file's schema version, and a project's
// setting groups', is stamped with the current one, which an ordinary write
// would retain; every other format's writer already declares the current
// version.  A file whose version is newer than this library supports is
// reported and left alone, as an ordinary write leaves it.
//
// `exportPdf` draws the zone fills cached in the file.  With `--refill-zones` it
// first refills every zone (Board::refillZones()), so the plot shows the
// fills this library makes rather than those cached in the file (hatched
// and thieving zones, which it does not fill yet, keep theirs), under
// the project (FILE.kicad_pro, else the board's namesake beside it, if there
// is one) and the custom rules beside the board (its namesake .kicad_dru, if
// there is one).  Drawing a board with and without it compares KiCad's
// fills with this library's.  It then writes the board's copper with
// Board::exportPdf: a white page for each copper layer, in stack order, at
// one scale across the pages, each layer filled in the plain copper colour,
// vias in it too, and non-plated holes in dark grey (plated holes show the
// page).
// `exportPdf` of a schematic draws its hierarchy, it the root, with
// Schematic::exportPdf: a page for each use of a sheet, in the stylesheet's
// schematic styles (the library's defaults without `--stylesheet`), under the
// project (FILE.kicad_pro, else the schematic's namesake beside it, if there
// is one).  `--refill-zones` and `--net-colours` do not apply.
// `exportPs` draws the same as PostScript with Board::exportPostScript.
// `exportSvg` draws page `--page` (from 0, default 0) of the same as an SVG
// with Board::exportSvg.
// `exportPng` draws the same, then renders one page of it with
// Board::exportPng: page `--page` (from 0, default 0) at `--dpi` dots per
// inch (default 300).
// `exportGerbers` writes a Gerber file for each layer, and the Gerber job
// file, into DIRECTORY with Board::exportGerbers, named after the board file.
// The settings are a fresh plot job's (see board::GerberOptions); the
// switches change them, `--layers` and `--common-layers` taking comma-separated
// layer names or groups (`*.Cu`, `*.Mask`, ...).  It plots the zone fills
// stored in the file, or with `--refill-zones` refills them first as
// `exportPdf` does, under the project and custom rules.
// `exportDrill` writes the drill files into DIRECTORY with Board::exportDrill,
// named after the board file, its settings a fresh drill job's (see
// board::DrillOptions) but in millimetres unless `--units in`; `--report`
// adds the drill report, at `--report-path` when given.  Vias without a drill
// take their net class's from the project.
// `exportStep` writes the board as a STEP model with Board::exportStep, its
// settings a fresh 3D export job's (see board::StepOptions) as `kicad-cli pcb
// export step` names them, gzipped when OUTPUT ends in .stpz.  Its parts take
// their materials from the stylesheet's `3d` section (`--stylesheet`, else the
// library's defaults), where the mask, silkscreen, finish and solder
// thicknesses can also be set.  Unlike `kicad-cli`, it exports by default the
// tracks, pads, zones, inner copper, silkscreen, solder mask, exposed copper's surface
// finish and solder on the paste openings (the last two this library's
// additions), each via cut through the board and filled, as is each via in a
// pad (thermal vias in an exposed pad, plated over: this library's addition);
// `--no-tracks`, `--no-pads`, `--no-zones`, `--no-inner-copper`, `--no-silkscreen`,
// `--no-soldermask`, `--no-finish`, `--no-solder`, `--no-cut-vias-in-body`
// and `--no-fill-all-vias` leave each out.  `--solder-through-hole` adds solder on plated
// through-hole pads, on the side of the board opposite their component, where
// a wave or hand-soldered joint forms (StepOptions::solderThroughHole): on each
// such pad of a footprint with the `through_hole` attribute, and on those of a
// footprint with the `smd` attribute that share no number with its
// surface-mount pads (not thermal vias), a washer as thick as the stencil,
// marking the joint.  Each part's touching bodies are united, the copper
// one `Copper` part with a solid for each connected piece, unless
// `--no-fuse-shapes`; `--fuse-shapes`, KiCad's switch, asks for what is
// already the default here.  `--net-filter` takes comma-separated wildcard
// patterns; `--user-origin` a point such as `25x40mm` (millimetres without a
// unit).  It exports the zone fills stored in the file, or with
// `--refill-zones` refills them first as `exportPdf` does.  Footprints'
// STEP models are copied in unless `--no-components` or `--board-only`;
// `--component-filter` takes wildcard patterns of references separated by
// commas or spaces.  As with `kicad-cli`, a VRML model is replaced by the
// STEP file beside it only with `--subst-models`.  Model paths are expanded
// with KiCad's configured path variables (as `erc` finds them), the
// project's directory as `KIPRJMOD`, and each `--var`, which wins; a
// relative one is also looked for in its footprint's library, found through
// `--fp-lib-table`, else the settings directory's table, and the project's.
// Models that cannot be used are left out with a warning on standard error,
// one for each footprint, as `erc` and `drc` list what they find: the board's
// file name, `warning`, the footprint's position to 0.01 mm, its reference,
// the model and why (`board.kicad_pcb: warning: (21.00, 8.00) R1: the 3D
// model X.wrl was not found`), the label yellow on a terminal unless NO_COLOR
// is set or TERM is "dumb".  A footprint naming no model at all is listed the
// same way (`R1: the footprint L:R has no 3D model`).
// `exportGltf` writes the same model as glTF 2.0 with Board::exportGltf,
// binary for `.glb` and JSON for `.gltf`: each part a mesh, its curves
// divided to within `--max-error` millimetres (0.001 unless given), with the
// stylesheet's materials, and each footprint's STEP models meshed alike, with
// their files' colours.  It takes exportStep's options and defaults, footprint
// models' included, and warns of the models it leaves out as exportStep does,
// and of what in a model's file cannot be meshed.  `--estimate-materials`
// gives the models' surfaces the materials their colours suggest (tinned
// leads, gold contacts, moulded bodies: metals metallic, each as rough as it
// is likely to be, plastics stippled and metals grained), and takes a light
// grey or white body folded from a sheet 0.4 mm thick or less for sheet metal
// (a shield, a jack's shell), as their files name none (Board::gltfData()).
// The board's materials have the stylesheet's surfaces, by default each
// subtle.  The solder paste is shown melted (GltfOptions::meltSolder): each
// deposit the shape its molten solder takes on its pad, climbing the leads
// standing in it (the models' metal-coloured faces and sheet metal), to
// within `--solder-max-error` millimetres (0.005 unless given), as the
// stylesheet's `3d.reflow` says it melts; paste that would bridge two pieces
// of metal, or that it cannot melt, is left as printed with a warning.  With
// `--solder-through-hole` each through-hole pad's washer is melted too: the
// solder fills the barrel round the pin standing in the hole and makes a
// fillet from the pad's edge up the part of the pin that pokes through, or
// with no pin fills the barrel and domes over the pad; it holds the barrel's
// gap round the pin and a fillet as wide as the pad's ring
// (docs/SolderReflow.md, §11), and any paste on that side of the pad.  A pin
// that ends inside its hole, crosses its edge or runs off its pad, or metal
// joining another pad's, keeps its washer, with a warning.
// `--no-melt-solder` leaves all of it as printed.  The images it makes from
// the materials' numbers (surfaces' roughness and bumps) are kept for later
// runs in `--image-cache`'s directory, else in `Textures` in this library's
// user storage directory
// (LibraryManager::storageDirectory(): `~/Library/Application Support/libqicad`
// on macOS, `%LOCALAPPDATA%\libqicad` on Windows, `$XDG_DATA_HOME/libqicad`
// (else `~/.local/share/libqicad`) on Linux).
// `--stylesheet` draws in the styles of a stylesheet file (see
// Stylesheet.hpp) instead: its pages, layer groups, colours and drawing
// settings.  Zones it asks to be refilled are refilled as `--refill-zones`
// refills them, and it is read leniently under `--lenient`.
// `--net-colours` fills each part on a net, vias included, in that net's
// colour from the project's `net_colors`, else in its net class's
// `pcb_color`; a fully transparent colour counts as none (this tool's
// convention).  The project is FILE.kicad_pro, or the board's namesake
// beside it.  A net colour wins over a layer colour.
//
// `drc` checks the board's design rules and writes what it finds to standard
// output: errors first, then a summary saying how many of each there are and how
// many checks ran, as not all are implemented yet.  Violations of one check between
// the same nets are grouped, even just the one: a line with the file's name, the check
// and the nets, less the path they share, and then an indented line for each, by layer
// in the board's order and then by x and y, and a blank line after them.  Each gives its
// position to 0.01 mm, padded for
// any position on the board to line up, and its items by the last component of their
// nets, in the order of the nets above, then its layer, by the name the board's layer
// table gives it to show, F.Silkscreen for F.SilkS, say.  Text is quoted as it is
// drawn, its variables expanded, up to the end of its first line and twenty characters,
// with `...` if that leaves some out.  A clearance adds two lines
// under that, its figures, to two places or as many more as tell them apart, and what
// required it.  It
// checks under the project (FILE.kicad_pro, else the board's namesake beside it, if
// there is one) and the custom rules (FILE.kicad_dru, else the board's namesake).
// It measures the zone fills stored in the file, as KiCad's own check does, so the
// results compare with KiCad's; with `--refill-zones` it fills every zone first,
// and says so, as those results do not.  Violations at ignore severity, excluded
// ones and checks that did not run are only counted, unless `--all` lists them too.
// `--json` writes the whole report instead (see drc::encode()), with the board's
// path as `board`.  `--rpt` writes it as a report file in the form KiCad writes one
// (see drc::reportFile()), created at the local time, listing the checks the rules
// ignore; with `--all`, ignored and excluded violations too.
//
// `--kicad-quirk NAME` reproduces one of KiCad's defects that the check otherwise
// does not, so that its results compare with KiCad's (see drc::KiCadQuirk);
// `--kicad-quirks` reproduces all of them.  Their names: `courtyard-inset`.
//
// On a terminal, errors are labelled in red and warnings in yellow.  Net names are bold,
// on their colour from the project if they have one, and layer names bold, on the colour
// the default stylesheet draws them in, each as near as the terminal can show it (by
// COLORTERM and TERM), in black or white as reads better.  `--colour`
// says when: `auto`, the default, if standard output is a terminal, NO_COLOR is unset
// or empty and TERM is not "dumb"; `always`, whatever those say; or `never`.
//
// Its exit status is 0 if the board has no errors, 1 if it has, and 2 if it could not
// be checked.  Warnings, ignored and excluded violations do not make it fail.
//
// `erc` checks the electrical rules of the hierarchy with SCHEMATIC as its root,
// under the project (FILE.kicad_pro, else the schematic's namesake beside it), the
// annotation checks included, and writes what it finds to standard output: by sheet
// in page order, errors then warnings, a line each with the file's name, its label,
// its position to 0.01 mm, the sheet's path and the violation (erc::describe());
// then a summary as `drc`'s.  `--all` lists ignored and excluded violations, and
// the checks that could not run, too; `--json` writes the whole report instead (see
// erc::encode()), with the schematic's path as `schematic`.  `--rpt` writes it as a
// report file in the text form KiCad writes one (see erc::reportFile()), and
// `--rpt-json` in its JSON form (erc::reportJson()), each created at the local time,
// positioned in `--units` (millimetres unless asked), listing the checks the rules
// ignore; with `--all`, excluded violations too.  Its exit status is as `drc`'s.
//
// `erc` compares each placed symbol's embedded definition with its library's
// (lib_symbol_issues, lib_symbol_mismatch) and checks its variants' symbol
// overrides (variant_symbol_invalid, variant_symbol_incompatible), finding
// the libraries through the global symbol library table (`--sym-lib-table`,
// else `sym-lib-table` in KiCad's settings directory: KICAD_CONFIG_HOME/10.0,
// else the platform's) and the project's (`sym-lib-table` beside the
// project).  It looks footprints up likewise (footprint_link_issues,
// pin_map_bad_pad, pin_map_unmapped_pin) through `--fp-lib-table`, else the
// settings directory's `fp-lib-table`, and the project's.  Their paths expand
// KiCad's path variables (the process environment, `kicad_common.json` and the
// stock defaults, libraryPaths::pathVariables(), historical names falling back
// on current ones), then the project's text variables, then each `--var`;
// KIPRJMOD is the project's directory.
// `--no-libraries` reads no table, and so does not run those checks.
//
// `installLibrary` fetches the library, or collection of libraries (symbol,
// footprint and 3D model `.3dshapes` libraries), at URL and
// installs it with LibraryManager::install: an archive over http, https or ftp
// (zip, 7z, tar, gz, bz2, xz, lz, zst), or a `.git` repository over http, https
// or ssh.  It goes in DIRECTORY, else in libqicad's directory for the user
// (LibraryManager::storageDirectory()) under the name the URL gives it
// (LibraryManager::installationName()).  When a clone must authenticate, SSH
// tries the agent's keys, then asks on the terminal for a key file and its
// passphrase; HTTP asks for a user name and password (or token).  A server
// whose identity cannot be verified (an SSH host not in `~/.ssh/known_hosts`)
// is gone on with only if the terminal says so.  Without a terminal, nothing
// is asked.  When standard error is a terminal, a clone shows its progress as
// git does (`Cloning into`, the server's `remote:` text, `Receiving objects`,
// `Resolving deltas` and, when it takes a while, `Updating files`), and a
// download a progress bar.  The libraries installed are printed, a line each.
// `exportStep` and `exportGltf` look in installed 3D model libraries for a
// footprint's model `.../NAME.3dshapes/FILE` found nowhere else.
#include <algorithm>
#include <cctype>
#include <charconv>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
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
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/Stylesheet.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/Worksheet.hpp"

#include "Detail/Copper.hpp"
#include "Detail/LibraryManager.hpp"
#include "Detail/Logger.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");
    const Logger zonesLogger("zones");
    const Logger exportLogger("export");
    const Logger drcLogger("drc");
    const Logger ercLogger("erc");
    const Logger timingLogger("timing");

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

    /// Reports a completed write: `input -> output`, or, writing in place, that
    /// the file was upgraded.
    void logWritten(const fs::path& input, const fs::path& output) {
        if (input == output) {
            writeLogger.info("{}: upgraded", input.string());
        } else {
            writeLogger.info("{} -> {}", input.string(), output.string());
        }
    }

    int usage() {
        std::cerr << "usage: qicad [--timing] COMMAND ...\n"
                     "commands:\n"
                     "  validate [--lenient] FILE|DIRECTORY...\n"
                     "  roundtrip [--lenient] INPUT OUTPUT\n"
                     "  upgrade [--lenient] FILE|DIRECTORY...\n"
                     "  exportPdf [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf\n"
                     "  exportPdf [--lenient] [--project FILE.kicad_pro] [--stylesheet FILE.json]\n"
                     "            SCHEMATIC.kicad_sch OUTPUT.pdf\n"
                     "  exportPs [--lenient] [--refill-zones] [--net-colours]\n"
                     "           [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps\n"
                     "  exportSvg [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]\n"
                     "            BOARD.kicad_pcb OUTPUT.svg\n"
                     "  exportPng [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]\n"
                     "            BOARD.kicad_pcb OUTPUT.png\n"
                     "  drc [--lenient] [--refill-zones] [--json | --rpt] [--all] [--colour auto|always|never]\n"
                     "      [--kicad-quirk NAME]... [--kicad-quirks]\n"
                     "      [--project FILE.kicad_pro] [--rules FILE.kicad_dru] BOARD.kicad_pcb\n"
                     "  erc [--lenient] [--json | --rpt | --rpt-json] [--units mm|in|mils] [--all]\n"
                     "      [--colour auto|always|never] [--project FILE.kicad_pro]\n"
                     "      [--sym-lib-table FILE] [--fp-lib-table FILE] [--var NAME=VALUE]... [--no-libraries]\n"
                     "      SCHEMATIC.kicad_sch\n"
                     "  exportGerbers [--lenient] [--refill-zones] [--project FILE.kicad_pro]\n"
                     "                [--layers LIST] [--common-layers LIST] [--precision 5|6] [--no-protel-ext]\n"
                     "                [--no-x2] [--no-netlist] [--no-job-file] [--subtract-soldermask]\n"
                     "                [--use-drill-file-origin] [--exclude-refdes] [--exclude-value]\n"
                     "                [--sketch-pads-on-fab-layers] [--hide-dnp-on-fab] [--no-crossout-dnp-on-fab]\n"
                     "                [--variant NAME] BOARD.kicad_pcb DIRECTORY\n"
                     "  exportDrill [--lenient] [--project FILE.kicad_pro] [--format excellon|gerber]\n"
                     "              [--drill-origin absolute|plot] [--units mm|in]\n"
                     "              [--zeros decimal|suppressleading|suppresstrailing|keep] [--mirror-y]\n"
                     "              [--minimal-header] [--separate-th] [--oval-format alternate|route]\n"
                     "              [--gerber-precision 5|6] [--report] [--report-path FILE]\n"
                     "              BOARD.kicad_pcb DIRECTORY\n"
                     "  exportStep [--lenient] [--refill-zones] [--project FILE.kicad_pro] [--stylesheet FILE.json]\n"
                     "             [--no-board-body] [--no-tracks] [--no-pads] [--no-zones]\n"
                     "             [--no-inner-copper] [--no-silkscreen] [--no-soldermask]\n"
                     "             [--no-finish] [--no-solder] [--solder-through-hole] [--net-filter LIST] [--no-cut-vias-in-body]\n"
                     "             [--no-fill-all-vias] [--no-extra-pad-thickness] [--fuse-shapes | --no-fuse-shapes]\n"
                     "             [--drill-origin | --grid-origin]\n"
                     "             [--user-origin XxY[mm|in]] [--variant NAME] [--no-components] [--board-only]\n"
                     "             [--no-unspecified] [--no-dnp] [--subst-models] [--component-filter LIST]\n"
                     "             [--fp-lib-table FILE] [--var NAME=VALUE]... BOARD.kicad_pcb OUTPUT.step|OUTPUT.stpz\n"
                     "  exportGltf [the options of exportStep] [--max-error MM] [--estimate-materials]\n"
                     "             [--no-melt-solder] [--solder-max-error MM] [--image-cache DIRECTORY]\n"
                     "             BOARD.kicad_pcb OUTPUT.glb|OUTPUT.gltf\n"
                     "  installLibrary [--to DIRECTORY] URL\n";
        return 2;
    }

    template <class T>
    void logDiagnostics(const fs::path& file, const qicad::ReadResult<T>& result) {
        for (const auto& diagnostic : result.diagnostics) {
            readLogger.warning("{}: {}: {}", file.string(), qicad::to_string(diagnostic.code), diagnostic.message);
        }
    }

    /// Reads `input`; writes it to `output` when given.  Returns success.
    template <class Doc, class Reader, class Writer>
    bool processFile(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions,
                     Reader read, Writer write) {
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
        if (auto written = timed("write " + output->string(), [&] { return write(*output, result->value, writeOptions); }); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        logWritten(input, *output);
        return true;
    }

    /// Reads the library at `input`; writes its items into `output` when given.
    /// Returns success: members that could not be read (lenient mode) are failures.
    bool processLibrary(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options,
                        const qicad::WriteOptions& writeOptions) {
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
        for (const auto& item : result->value.items()) {
            if (auto written = qicad::Footprint(item.file).writeToLibrary(*output, item.name, writeOptions); !written) {
                logError(writeLogger, *output, written.error());
                ok = false;
            }
        }
        writing.stop();
        if (ok) {
            logWritten(input, *output);
        }
        return ok;
    }

    /// Reads the symbol library directory at `input`; writes it to `output` when
    /// given.  Returns success: members that could not be read (lenient mode) are
    /// failures.
    bool processSymbolDirectory(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options,
                                const qicad::WriteOptions& writeOptions) {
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
        // Writing to the very directory the members were read from (an in-place
        // upgrade) rewrites every member: SymbolLibraryDirectory::write leaves a
        // member whose content still equals what it read from the file it would
        // be written to alone, and those files are the members' sources.  A copy
        // with each member's source cleared is written instead, so every member
        // is converted.
        qicad::SymbolLibraryDirectory directory = std::move(result->value);
        if (*output == input) {
            auto content = directory.content();
            for (auto& member : content.members) {
                member.source.reset();
            }
            directory = qicad::SymbolLibraryDirectory(std::move(content));
        }
        if (auto written = directory.write(*output, writeOptions); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writing.stop();
        if (ok) {
            logWritten(input, *output);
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
    bool processDesignBlock(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options,
                            const qicad::WriteOptions& writeOptions) {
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
        if (auto written = timed("write " + output->string(),
                                 [&] { return qicad::DesignBlock(result->value.block).writeToLibrary(library.empty() ? fs::path(".") : library, name, writeOptions); });
            !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        logWritten(input, *output);
        return true;
    }

    /// Reads the design-block library at `input`; writes its blocks into `output`
    /// when given.  Returns success: blocks that could not be read, or only in
    /// part (lenient mode), are failures and are not written.
    bool processDesignBlockLibrary(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options,
                                   const qicad::WriteOptions& writeOptions) {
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
            logWritten(input, *output);
        }
        return ok;
    }

    bool handle(const fs::path& input, const std::optional<fs::path>& output, const qicad::ReadOptions& options, const qicad::WriteOptions& writeOptions) {
        if (std::error_code ec; fs::is_directory(input, ec)) {
            if (directoryName(input).extension() == qicad::designBlockSuffix) {
                return processDesignBlock(input, output, options, writeOptions);
            }
            if (directoryName(input).extension() == qicad::designBlockLibrarySuffix) {
                return processDesignBlockLibrary(input, output, options, writeOptions);
            }
            if (input.extension() == qicad::symbolLibraryDirectorySuffix ||
                (!input.has_filename() && input.parent_path().extension() == qicad::symbolLibraryDirectorySuffix)) {
                return processSymbolDirectory(input, output, options, writeOptions);
            }
            return processLibrary(input, output, options, writeOptions);
        }
        if (const auto kind = qicad::libraryTable::kindOf(input)) {
            return processFile<qicad::LibraryTable>(
                input, output, options, writeOptions, [kind](const fs::path& p, const qicad::ReadOptions& o) { return qicad::LibraryTable::read(p, *kind, o); },
                [](const fs::path& p, const qicad::LibraryTable& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        const auto extension = input.extension();
        if (extension == ".kicad_pro") {
            return processFile<qicad::Project>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Project::read(p, o); },
                [](const fs::path& p, const qicad::Project& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_prl") {
            return processFile<qicad::LocalState>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::LocalState::read(p, o); },
                [](const fs::path& p, const qicad::LocalState& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_pcb") {
            return processFile<qicad::Board>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Board::read(p, o); },
                [](const fs::path& p, const qicad::Board& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_mod") {
            return processFile<qicad::Footprint>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Footprint::read(p, o); },
                [](const fs::path& p, const qicad::Footprint& v, qicad::WriteOptions o) {
                    o.keepBoardInstanceData = true;
                    return v.write(p, o);
                });
        }
        if (extension == ".kicad_sch") {
            return processFile<qicad::Schematic>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Schematic::read(p, o); },
                [](const fs::path& p, const qicad::Schematic& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_sym") {
            return processFile<qicad::SymbolLibrary>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::SymbolLibrary::read(p, o); },
                [](const fs::path& p, const qicad::SymbolLibrary& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dru") {
            return processFile<qicad::CustomRules>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::CustomRules::read(p, o); },
                [](const fs::path& p, const qicad::CustomRules& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_wks") {
            return processFile<qicad::Worksheet>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Worksheet::read(p, o); },
                [](const fs::path& p, const qicad::Worksheet& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_jobset") {
            return processFile<qicad::Jobset>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::Jobset::read(p, o); },
                [](const fs::path& p, const qicad::Jobset& v, const qicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dbl") {
            return processFile<qicad::DatabaseLibrary>(
                input, output, options, writeOptions, [](const fs::path& p, const qicad::ReadOptions& o) { return qicad::DatabaseLibrary::read(p, o); },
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
        enum class Format { Pdf, PostScript, Svg, Png };
        Format format = Format::Pdf;
        bool nets = false;
        std::optional<fs::path> project;  ///< Else the board's namesake.
        std::optional<fs::path> stylesheet;  ///< Else this tool's own styles.
        std::size_t page = 0;  ///< For SVG and PNG: the page drawn.
        double dotsPerInch = 300;  ///< For PNG: its resolution.
    };

    /// The plain copper colour.
    const qicad::Color4f copperColour(184, 115, 51, 1.0f);

    /// The colour non-plated holes are filled in.
    const qicad::Color4f holeColour(64, 64, 64, 1.0f);

    /// Refills every zone of `board` under `environment` and `rules`, and
    /// writes the new fills back.  Returns success.
    bool refillZones(qicad::Board& board, const qicad::Environment& environment, const qicad::CustomRules* rules, const fs::path& input) {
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
        board.refillZones(environment, rules, [collected](qicad::Result<qicad::board::ZoneFillResult> result) {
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

    /// What a board is drawn or checked under.
    struct BoardFiles {
        std::optional<qicad::Project> project;
        fs::path projectPath;
        std::optional<qicad::CustomRules> rules;
    };

    /// Reads the project and custom rules of the board at `input`: those named, else
    /// its namesakes beside it, if there are any, or as to the project, if
    /// `needsProject`, failing without one.  None on failure, which has been logged.
    std::optional<BoardFiles> readBoardFiles(const fs::path& input, const qicad::ReadOptions& options, const std::optional<fs::path>& namedProject,
                                             const std::optional<fs::path>& namedRules, bool needsProject) {
        BoardFiles out;
        out.projectPath = namedProject.value_or(fs::path(input).replace_extension(".kicad_pro"));
        if (namedProject || needsProject || fs::exists(out.projectPath)) {
            auto read = timed("read " + out.projectPath.string(), [&] { return qicad::Project::read(out.projectPath, options); });
            if (!read) {
                logError(readLogger, out.projectPath, read.error());
                return std::nullopt;
            }
            logDiagnostics(out.projectPath, *read);
            out.project = std::move(read->value);
        }
        const fs::path rulesPath = namedRules.value_or(fs::path(input).replace_extension(".kicad_dru"));
        if (namedRules || fs::exists(rulesPath)) {
            auto read = timed("read " + rulesPath.string(), [&] { return qicad::CustomRules::read(rulesPath, options); });
            if (!read) {
                logError(readLogger, rulesPath, read.error());
                return std::nullopt;
            }
            logDiagnostics(rulesPath, *read);
            out.rules = std::move(read->value);
        }
        return out;
    }

    /// Reads the board at `input`, refills its zones if `refill`, and writes
    /// it, a layer group a page, to `output` as `colours` asks: as a PDF, or
    /// one page as a PNG.  Returns success.
    bool exportBoard(const fs::path& input, const fs::path& output, const qicad::ReadOptions& options, bool refill,
                     const DrawingOptions& colours) {
        auto result = timed("read " + input.string(), [&] { return qicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        qicad::Board board = std::move(result->value);

        // The project, which net colours need and zone fills use when there is one,
        // and the custom rules beside the board.
        auto files = readBoardFiles(input, options, colours.project, std::nullopt, colours.nets);
        if (!files) {
            return false;
        }
        std::optional<qicad::Project>& project = files->project;
        const fs::path& projectPath = files->projectPath;
        std::optional<qicad::CustomRules>& rules = files->rules;

        qicad::Environment environment;
        environment.board = &board;
        environment.boardPath = input;
        if (project) {
            environment.project = &*project;
            environment.projectPath = projectPath;
        }

        // The stylesheet: the one named, else white pages with each copper
        // layer in the plain copper colour.
        qicad::Stylesheet& stylesheet = environment.stylesheet;
        const auto solid = [](const qicad::Color4f& colour) { return qicad::ItemStyle{colour, 0.0, qicad::board::FillType::Solid}; };
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return qicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            stylesheet = std::move(read->value);
        } else {
            stylesheet.pcb.background = solid(qicad::Color4f(255, 255, 255, 1.0f));
            stylesheet.pcb.via = solid(copperColour);
            stylesheet.pcb.nonPlatedHole = solid(holeColour);
        }
        // Zones are refilled here, under the custom rules, rather than by
        // the export, which has none.
        if ((refill || stylesheet.pcb.drawing.refillZones) && !refillZones(board, environment, rules ? &*rules : nullptr, input)) {
            return false;
        }
        stylesheet.pcb.drawing.refillZones = false;
        stylesheet.pcb.drawing.netColours = stylesheet.pcb.drawing.netColours || colours.nets;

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
                                 [&] { return board.exportPng(output, environment, colours.page, colours.dotsPerInch); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {} at {} dpi)", input.string(), output.string(), colours.page, pages, colours.dotsPerInch);
            return true;
        }
        if (colours.format == Format::Svg) {
            auto written = timed("draw and write " + output.string(), [&] { return board.exportSvg(output, environment, colours.page); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {})", input.string(), output.string(), colours.page, pages);
            return true;
        }
        auto written = timed("draw and write " + output.string(), [&] {
            return colours.format == Format::PostScript ? board.exportPostScript(output, environment) : board.exportPdf(output, environment);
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
        auto result = timed("read " + input.string(), [&] { return qicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        qicad::Board board = std::move(result->value);
        auto files = readBoardFiles(input, options, request.project, std::nullopt, false);
        if (!files) {
            return false;
        }
        qicad::Environment environment;
        environment.board = &board;
        environment.boardPath = input;
        if (files->project) {
            environment.project = &*files->project;
            environment.projectPath = files->projectPath;
        }
        if (request.refill && !refillZones(board, environment, files->rules ? &*files->rules : nullptr, input)) {
            return false;
        }
        const std::string baseName = input.stem().string();
        auto written = timed("write " + directory.string(), [&]() -> qicad::Result<std::vector<fs::path>> {
            if (request.gerbers) {
                request.gerbers->baseName = baseName;
                return board.exportGerbers(directory, environment, *request.gerbers);
            }
            request.drills->baseName = baseName;
            return board.exportDrill(directory, environment, *request.drills);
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

    /// Reads the schematic at `input` and writes its hierarchy to `output` as a
    /// PDF, a page for each use of a sheet.  Returns success.
    bool exportSchematic(const fs::path& input, const fs::path& output, const qicad::ReadOptions& options, const DrawingOptions& colours) {
        auto files = readBoardFiles(input, options, colours.project, std::nullopt, false);
        if (!files) {
            return false;
        }
        // Sheet files are found from the project's directory, and instances looked
        // up under its name, so the namesake stands in when there is no project file.
        qicad::ReadOptions schematicOptions = options;
        schematicOptions.projectName = files->projectPath.stem().string();
        auto result = timed("read " + input.string(), [&] { return qicad::Schematic::read(input, schematicOptions); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        const qicad::Schematic schematic = std::move(result->value);

        qicad::Environment environment;
        environment.projectPath = files->projectPath;
        if (files->project) {
            environment.project = &*files->project;
        }
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return qicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            environment.stylesheet = std::move(read->value);
        }
        environment.schematic = &schematic;
        environment.schematicPath = input;

        auto written = timed("draw and write " + output.string(), [&] { return schematic.exportPdf(output, environment); });
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output.string());
        return true;
    }

    /// How `drc` and `erc` check and report.
    struct CheckOptions {
        bool refill = false;
        bool json = false;
        bool rpt = false;
        bool rptJson = false;  ///< `erc`'s only.
        qicad::erc::ReportUnits units = qicad::erc::ReportUnits::Millimetres;
        bool all = false;
        qicad::detail::logging::Colour colour = qicad::detail::logging::Colour::Automatic;
        std::optional<fs::path> project;  ///< Else the board's namesake.
        std::optional<fs::path> rules;    ///< Else the board's namesake.
        /// KiCad's defects to reproduce.
        std::set<qicad::drc::KiCadQuirk> kicadQuirks;
        /// `erc`'s: whether to find symbols' libraries, the global symbol
        /// library table (else the settings directory's) and the path
        /// variables that win over all others.
        bool libraries = true;
        std::optional<fs::path> symbolLibraryTable;
        std::optional<fs::path> footprintLibraryTable;
        qicad::StringMap variables;
    };

    /// The libraries of `kind` (SymbolLibraries or FootprintLibraries) `erc`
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
        auto result = timed("read " + input.string(), [&] { return qicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        qicad::Board board = std::move(result->value);
        auto files = readBoardFiles(input, options, request.project, std::nullopt, false);
        if (!files) {
            return false;
        }
        qicad::Environment environment;
        environment.board = &board;
        environment.boardPath = input;
        if (files->project) {
            environment.project = &*files->project;
            environment.projectPath = files->projectPath;
        }
        if (request.stylesheet) {
            auto read = timed("read " + request.stylesheet->string(), [&] { return qicad::Stylesheet::read(*request.stylesheet, options); });
            if (!read) {
                logError(readLogger, *request.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*request.stylesheet, *read);
            environment.stylesheet = std::move(read->value);
        }
        if (request.refill && !refillZones(board, environment, files->rules ? &*files->rules : nullptr, input)) {
            return false;
        }
        if (request.step.components && !request.step.boardOnly) {
            // Where models are found: KiCad's path variables, then each --var.
            std::vector<qicad::Error> warnings;
            environment.environmentVariables = qicad::libraryPaths::pathVariables({}, &warnings);
            for (const auto& warning : warnings) {
                readLogger.warning("{}: {}", qicad::to_string(warning.code), warning.message);
            }
            for (const auto& [name, value] : request.variables) {
                environment.environmentVariables[name] = value;
            }
            CheckOptions asked;
            asked.variables = request.variables;
            environment.footprintLibraries = openLibraries<qicad::FootprintLibraries>(qicad::libraryTable::Kind::Footprint, files->projectPath,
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
                return board.exportGltf(output, environment, gltf, &warnings);
            }
            return board.exportStep(output, environment, request.step, &warnings);
        });
        // As `erc` and `drc` list what they find: the file, the label, the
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

    /// `drc`'s exit statuses.
    constexpr int boardClean = 0;
    constexpr int boardHasErrors = 1;
    constexpr int couldNotCheck = 2;

    /// The local time now, to the second, as `2026-11-04T02:58:57`.
    std::string localTimeNow() {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        localtime_r(&now, &local);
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

    /// Writes `group`: its nets in full, on a line that names `file`, then each of its
    /// violations by where it is, its items in the order of those nets, by their short names.
    void printGroup(const qicad::drc::ViolationGroup& group, const Painter& paint, const qicad::Board& board, const std::string& file,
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

        std::cout << file << ": " << paint.label(lead) << ": " << drc::groupTitle(group);
        if (!group.nets.empty()) {
            std::cout << " in " << drc::describeNets(group.nets, [&](const std::string& net, const std::string& name) { return paint.net(net, name); });
        }
        std::cout << ":\n";
        for (const auto& violation : group.violations) {
            // What is of the project, not the board, has no place on it.
            const std::string place = violation.locations.empty()
                                          ? std::string(4, ' ')
                                          : std::format("    ({:>{}}, {:>{}}) ", shownCoordinate(violation.locations.front().point.x()), widths.x,
                                                        shownCoordinate(violation.locations.front().point.y()), widths.y);
            if (const auto* missing = std::get_if<drc::MissingProfile>(&violation.detail)) {
                std::cout << place << "net class " << missing->netClass << " names tuning profile " << missing->profile << ", which the project has not got";
            } else {
                std::cout << place << itemsOf(violation);
            }
            const std::vector<std::string> layers = drc::layersOf(violation);
            for (std::size_t i = 0; i < layers.size(); ++i) {
                std::cout << (i == 0 ? " on " : i + 1 == layers.size() ? " and " : ", ") << paint.layer(layers[i], drc::layerName(layers[i], board));
            }
            std::cout << noteOf(violation) << '\n';
            if (const auto* problem = std::get_if<drc::PadProblem>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << drc::to_string(problem->condition) << ")\n";
            }
            if (const auto* assertion = std::get_if<drc::FailedAssertion>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << assertion->expression << ")\n";
            }
            if (const auto* fault = std::get_if<drc::NetTieFault>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << "(net tie " << drc::describe(*fault) << ")\n";
            }
            if (const auto* outline = std::get_if<drc::OutlineProblem>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << drc::to_string(outline->condition) << ")\n";
            }
            if (const auto* disallowed = std::get_if<drc::DisallowedKind>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << qicad::customRules::to_string(disallowed->kind) << " not allowed)\n";
            }
            if (violation.measurement) {
                const drc::MeasurementText text = drc::measurementText(*violation.measurement);
                const std::string margin(place.size(), ' ');
                std::cout << margin
                          << std::format("({}: {}, {}: {})\n", separates(violation.check) ? "clearance" : "measured", text.measured,
                                         violation.measurement->maximum ? "at most" : "required", text.required)
                          << margin << "Required by " << text.source << '\n';
            }
        }
        std::cout << '\n';
    }

    /// Writes `report` for people: errors first, then warnings, and in each group by
    /// layer, in the board's order, then by x and then y as they are shown.
    void printReport(const qicad::drc::Report& report, const qicad::Board& board, const fs::path& input, bool all, const Painter& paint) {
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
        for (const auto& group : groups) {
            printGroup(group, paint, board, file, widths);
        }
        if (all) {
            for (const auto& skipped : report.skipped) {
                std::cout << "not run: " << drc::to_string(skipped.check) << " (" << drc::to_string(skipped.reason) << ")\n";
            }
        }
        const drc::Totals counted = drc::totals(report);
        const std::size_t checks = drc::allChecks().size();
        std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run; {}\n", file, counted.errors,
                                 counted.warnings, counted.ignored, counted.excluded, checks - report.skipped.size(), checks,
                                 report.measured == drc::MeasuredFills::Latest ? "measured the zone fills stored in the board" : "filled the zones first");
    }

    /// Checks the design rules of the board at `input`, and writes what it finds.
    /// Returns `drc`'s exit status.
    int checkBoard(const fs::path& input, const qicad::ReadOptions& options, const CheckOptions& asked) {
        namespace drc = qicad::drc;
        qicad::detail::logging::setColour(asked.colour);
        auto result = timed("read " + input.string(), [&] { return qicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return couldNotCheck;
        }
        logDiagnostics(input, *result);
        qicad::Board board = std::move(result->value);
        auto files = readBoardFiles(input, options, asked.project, asked.rules, false);
        if (!files) {
            return couldNotCheck;
        }
        const qicad::CustomRules* rules = files->rules ? &*files->rules : nullptr;

        qicad::Environment environment;
        environment.boardPath = input;
        if (files->project) {
            environment.project = &*files->project;
            environment.projectPath = files->projectPath;
        }

        // Filling first is the job's, whose report says that it did.
        std::optional<drc::Report> own;
        std::shared_ptr<const drc::Report> report;
        if (asked.refill) {
            const StageTimer checking("fill zones and check design rules");
            board.setStandardInputs(environment, rules, asked.kicadQuirks);
            board.ensureJob(qicad::board::JobKind::DesignRules);
            board.waitForJobs();
            if (const auto failure = board.jobError(qicad::board::JobKind::DesignRules)) {
                logError(drcLogger, input, *failure);
                return couldNotCheck;
            }
            report = board.designRuleReport();
        } else {
            drc::RuleSet ruleSet = board.designRules(environment, rules);
            ruleSet.kicadQuirks = asked.kicadQuirks;
            auto checked = timed("check design rules", [&] { return board.checkDesignRulesAndWait(std::move(ruleSet), environment); });
            if (!checked) {
                logError(drcLogger, input, checked.error());
                return couldNotCheck;
            }
            report = std::make_shared<const drc::Report>(std::move(*checked));
        }
        for (const auto& warning : report->warnings) {
            drcLogger.warning("{}: {}", input.string(), warning.message);
        }
        if (asked.json) {
            qicad::Json out = qicad::Json::object();
            out["board"] = input.string();
            out.update(drc::encode(*report, board));
            std::cout << out.dump(2) << '\n';
        } else if (asked.rpt) {
            drc::ReportFileOptions about;
            about.boardName = input.filename().string();
            about.created = localTimeNow();
            about.checks = board.designRules(environment, rules).checks;
            about.all = asked.all;
            std::cout << drc::reportFile(*report, board, about);
        } else {
            namespace logging = qicad::detail::logging;
            const bool coloured = asked.colour == logging::Colour::Always || (asked.colour == logging::Colour::Automatic && logging::wantsColour(stdout));
            printReport(*report, board, input, asked.all, Painter(coloured ? terminalDepth() : ColourDepth::None, environment.project, environment.stylesheet));
        }
        return drc::totals(*report).errors > 0 ? boardHasErrors : boardClean;
    }

    Listing listingOf(const qicad::erc::Violation& violation) {
        if (violation.exclusion) {
            return Listing::Excluded;
        }
        return violation.severity == qicad::Severity::Error     ? Listing::Error
               : violation.severity == qicad::Severity::Warning ? Listing::Warning
                                                                : Listing::Ignored;
    }

    /// Checks the electrical rules of the hierarchy whose root is at `input`, and
    /// writes what it finds.  Returns `erc`'s exit status (as `drc`'s).
    int checkSchematic(const fs::path& input, const qicad::ReadOptions& options, const CheckOptions& asked) {
        namespace erc = qicad::erc;
        qicad::detail::logging::setColour(asked.colour);
        auto files = readBoardFiles(input, options, asked.project, std::nullopt, false);
        if (!files) {
            return couldNotCheck;
        }
        qicad::ReadOptions schematicOptions = options;
        schematicOptions.projectName = files->projectPath.stem().string();
        auto result = timed("read " + input.string(), [&] { return qicad::Schematic::read(input, schematicOptions); });
        if (!result) {
            logError(readLogger, input, result.error());
            return couldNotCheck;
        }
        logDiagnostics(input, *result);
        const qicad::Schematic schematic = std::move(result->value);
        qicad::Environment environment;
        environment.projectPath = files->projectPath;
        if (files->project) {
            environment.project = &*files->project;
        }
        environment.schematic = &schematic;
        environment.schematicPath = input;
        if (asked.libraries) {
            environment.symbolLibraries = openLibraries<qicad::SymbolLibraries>(qicad::libraryTable::Kind::Symbol, files->projectPath, environment.project,
                                                                                asked, asked.symbolLibraryTable);
            environment.footprintLibraries = openLibraries<qicad::FootprintLibraries>(qicad::libraryTable::Kind::Footprint, files->projectPath,
                                                                                      environment.project, asked, asked.footprintLibraryTable);
        }

        auto checked = timed("check electrical rules", [&] { return schematic.checkElectricalRulesAndWait(environment); });
        if (!checked) {
            logError(ercLogger, input, checked.error());
            return couldNotCheck;
        }
        const erc::Report& report = *checked;
        for (const auto& warning : report.warnings) {
            ercLogger.warning("{}: {}", input.string(), warning.message);
        }
        if (asked.json) {
            qicad::Json out = qicad::Json::object();
            out["schematic"] = input.string();
            out.update(erc::encode(report));
            std::cout << out.dump(2) << '\n';
        } else if (asked.rpt || asked.rptJson) {
            erc::ReportFileOptions about;
            about.schematicName = input.filename().string();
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
            namespace logging = qicad::detail::logging;
            const bool coloured = asked.colour == logging::Colour::Always || (asked.colour == logging::Colour::Automatic && logging::wantsColour(stdout));
            const Painter paint(coloured ? terminalDepth() : ColourDepth::None, environment.project, environment.stylesheet);
            const std::string file = input.filename().string();
            for (const auto& group : erc::bySheet(report)) {
                for (const std::size_t index : group.violations) {
                    const erc::Violation& violation = report.violations[index];
                    const Listing listing = listingOf(violation);
                    if (!asked.all && listing > Listing::Warning) {
                        continue;
                    }
                    const qicad::Point2d at = violation.locations.empty() ? qicad::Point2d{} : violation.locations.front().point;
                    std::cout << file << ": " << paint.label(listing) << ": (" << shownCoordinate(at.x()) << ", " << shownCoordinate(at.y()) << ") on "
                              << report.sheets[group.sheet].name << ": " << erc::describe(violation) << '\n';
                }
            }
            if (asked.all) {
                for (const auto& skipped : report.skipped) {
                    std::cout << "not run: " << erc::to_string(skipped.check) << " (" << erc::to_string(skipped.reason) << ")\n";
                }
            }
            const erc::Totals counted = erc::totals(report);
            const std::size_t checks = erc::allChecks().size();
            std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run\n", file, counted.errors, counted.warnings,
                                     counted.ignored, counted.excluded, checks - report.skipped.size(), checks);
        }
        return erc::totals(report).errors > 0 ? boardHasErrors : boardClean;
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

        /// Redraws the current line, at most every tenth of a second unless the
        /// percentage changed, or it is done (then with `, done.`).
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
    while (!args.empty() && args.front() == "--timing") {
        reportTimings = true;
        args.erase(args.begin());
    }
    if (args.empty()) {
        return usage();
    }
    const std::string_view command = args.front();
    args.erase(args.begin());

    qicad::ReadOptions options;
    while (!args.empty() && args.front() == "--lenient") {
        options.validation = qicad::Validation::Lenient;
        args.erase(args.begin());
    }

    if (command == "validate" && !args.empty()) {
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        bool ok = true;
        for (const auto arg : args) {
            ok = handle(fs::path(arg), std::nullopt, options, writeOptions) && ok;
        }
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "roundtrip" && args.size() == 2) {
        const fs::path input(args[0]);
        const fs::path output(args[1]);
        if (directoryName(input).extension() != directoryName(output).extension() ||
            qicad::libraryTable::kindOf(input) != qicad::libraryTable::kindOf(output)) {
            Logger("roundtrip").error("input and output must be files of the same type");
            return EXIT_FAILURE;
        }
        const qicad::WriteOptions writeOptions{.validation = options.validation};
        return handle(input, output, options, writeOptions) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "upgrade" && !args.empty()) {
        // Every format is written as the current version: the project and
        // local-state writers stamp their schema versions with it, and every
        // other writer already declares the current version.  A file of a
        // newer version is refused by the write, as an ordinary save refuses
        // it: upgrading it would be a downgrade.
        const qicad::WriteOptions writeOptions{.validation = options.validation, .upgradeVersions = true};
        bool ok = true;
        for (const auto arg : args) {
            ok = handle(fs::path(arg), fs::path(arg), options, writeOptions) && ok;
        }
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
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
            if (args[i] == "--refill-zones") {
                refill = true;
            } else if (args[i] == "--net-colours") {
                colours.nets = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                colours.project = fs::path(args[++i]);
            } else if (args[i] == "--stylesheet" && i + 1 < args.size()) {
                colours.stylesheet = fs::path(args[++i]);
            } else if (paged && args[i] == "--page" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                const unsigned long long page = std::strtoull(value.c_str(), &end, 10);
                if (value.empty() || *end != '\0' || value.front() == '-') {
                    return usage();
                }
                colours.page = static_cast<std::size_t>(page);
            } else if (colours.format == Format::Png && args[i] == "--dpi" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                colours.dotsPerInch = std::strtod(value.c_str(), &end);
                if (value.empty() || *end != '\0') {
                    return usage();
                }
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2 && colours.format == Format::Pdf && fs::path(files[0]).extension() == ".kicad_sch") {
            if (refill || colours.nets) {
                return usage();
            }
            return exportSchematic(fs::path(files[0]), fs::path(files[1]), options, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        if (files.size() == 2) {
            return exportBoard(fs::path(files[0]), fs::path(files[1]), options, refill, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    if (command == "exportGerbers") {
        FabricationRequest request;
        qicad::board::GerberOptions& gerbers = request.gerbers.emplace();
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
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
                    return usage();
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
                return usage();
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2) {
            return exportFabrication(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage();
    }
    if (command == "exportDrill") {
        using Drill = qicad::board::DrillOptions;
        FabricationRequest request;
        Drill& drills = request.drills.emplace();
        drills.units = Drill::Units::Millimetres;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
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
                return usage();
            }
        }
        if (files.size() == 2) {
            return exportFabrication(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage();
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
                return usage();
            }
        }
        if (files.size() == 2) {
            return exportStepModel(fs::path(files[0]), fs::path(files[1]), options, std::move(request)) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        return usage();
    }
    if (command == "drc") {
        CheckOptions asked;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--refill-zones") {
                asked.refill = true;
            } else if (args[i] == "--json") {
                asked.json = true;
            } else if (args[i] == "--rpt") {
                asked.rpt = true;
            } else if (args[i] == "--all") {
                asked.all = true;
            } else if (args[i] == "--kicad-quirk" && i + 1 < args.size()) {
                const auto quirk = qicad::drc::kicadQuirk(args[++i]);
                if (!quirk) {
                    return usage();
                }
                asked.kicadQuirks.insert(*quirk);
            } else if (args[i] == "--kicad-quirks") {
                const auto all = qicad::drc::allKiCadQuirks();
                asked.kicadQuirks.insert(all.begin(), all.end());
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                asked.project = fs::path(args[++i]);
            } else if (args[i] == "--rules" && i + 1 < args.size()) {
                asked.rules = fs::path(args[++i]);
            } else if (args[i] == "--colour" && i + 1 < args.size()) {
                namespace logging = qicad::detail::logging;
                const std::string_view when = args[++i];
                if (when != "auto" && when != "always" && when != "never") {
                    return usage();
                }
                asked.colour = when == "auto" ? logging::Colour::Automatic : when == "always" ? logging::Colour::Always : logging::Colour::Never;
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 1 && !files.front().starts_with("--") && !(asked.json && asked.rpt)) {
            return checkBoard(fs::path(files.front()), options, asked);
        }
    }
    if (command == "erc") {
        CheckOptions asked;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--json") {
                asked.json = true;
            } else if (args[i] == "--rpt") {
                asked.rpt = true;
            } else if (args[i] == "--rpt-json") {
                asked.rptJson = true;
            } else if (args[i] == "--units" && i + 1 < args.size()) {
                const std::string_view units = args[++i];
                if (units != "mm" && units != "in" && units != "mils") {
                    return usage();
                }
                asked.units = units == "mm" ? qicad::erc::ReportUnits::Millimetres : units == "in" ? qicad::erc::ReportUnits::Inches : qicad::erc::ReportUnits::Mils;
            } else if (args[i] == "--all") {
                asked.all = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                asked.project = fs::path(args[++i]);
            } else if (args[i] == "--sym-lib-table" && i + 1 < args.size()) {
                asked.symbolLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--fp-lib-table" && i + 1 < args.size()) {
                asked.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && i + 1 < args.size()) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return usage();
                }
                asked.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
            } else if (args[i] == "--no-libraries") {
                asked.libraries = false;
            } else if (args[i] == "--colour" && i + 1 < args.size()) {
                namespace logging = qicad::detail::logging;
                const std::string_view when = args[++i];
                if (when != "auto" && when != "always" && when != "never") {
                    return usage();
                }
                asked.colour = when == "auto" ? logging::Colour::Automatic : when == "always" ? logging::Colour::Always : logging::Colour::Never;
            } else {
                files.push_back(args[i]);
            }
        }
        const int formats = int{asked.json} + int{asked.rpt} + int{asked.rptJson};
        if (files.size() == 1 && !files.front().starts_with("--") && formats <= 1) {
            return checkSchematic(fs::path(files.front()), options, asked);
        }
    }
    if (command == "installLibrary") {
        std::optional<fs::path> to;
        std::vector<std::string_view> urls;
        for (std::size_t i = 0; i < args.size(); ++i) {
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
    return usage();
}
