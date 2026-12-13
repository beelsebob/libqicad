// Netlists: the components of a schematic hierarchy and how their pins
// connect, as `docs/Netlist Export.md` describes them, and the formats they
// are written in.  Schematic::netlist() makes the version-E tree, and
// Schematic::netlistFiles() and Schematic::exportNetlist() write any format.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::netlist {

    /// A netlist format, by the name the `sch_export_netlist` job gives it.
    enum class Format {
        KiCad,       ///< `kicad`: native version-E S-expression, with board-transfer metadata.
        Xml,         ///< `xml`: generic version-E XML intermediate netlist.
        OrcadPcb2,   ///< `orcadpcb2`: legacy component-oriented OrCAD PCB II text.
        Cadstar,     ///< `cadstar`: CADSTAR full netlist.
        Pads,        ///< `pads`: PADS-PCB ASCII netlist.
        Allegro,     ///< `allegro`: Allegro/Telesis netlist and its device files.
        Spice,       ///< `spice`: ngspice circuit (see SpiceOptions).
        SpiceModel,  ///< `spicemodel`: ngspice subcircuit of the design, its ports its hierarchical labels.
    };

    /// The job's name for `format` (`kicad`, `xml`, `orcadpcb2`, ...).
    [[nodiscard]] std::string_view to_string(Format format) noexcept;

    /// The format the job names `name`, if any.
    [[nodiscard]] std::optional<Format> formatNamed(std::string_view name) noexcept;

    /// The file extension of `format`, with its dot (`.net`, `.xml`, `.frp`,
    /// `.asc`, `.txt`, `.cir`).
    [[nodiscard]] std::string_view extension(Format format) noexcept;

    /// Where the job writes a netlist of the schematic `schematicPath` by
    /// default: its basename with `format`'s extension.
    [[nodiscard]] std::filesystem::path defaultOutputPath(const std::filesystem::path& schematicPath, Format format);

    /// The variant the job exports, from its `variant_names` and the current
    /// selection: the first name, unless there is none or it is the sentinel
    /// `all`, which keeps `current`.
    [[nodiscard]] std::optional<std::string> jobVariant(const StringList& variantNames, std::optional<std::string> current);

    /// What a SPICE export (Format::Spice and Format::SpiceModel) is made with.
    struct SpiceOptions {
        /// Whether directive blocks starting with an analysis command (`.ac`,
        /// `.dc`, `.tran`, `.op`, ...) are written, as the job's command-line
        /// export writes them.
        bool simulationCommands = true;
        /// `.save all` (the job's `spice.save_all_voltages`).
        bool saveAllVoltages = false;
        /// `.probe alli` (`spice.save_all_currents`).
        bool saveAllCurrents = false;
        /// `spice.save_all_events`: it adds nothing to the file.
        bool saveAllEvents = false;
        /// `.probe p(NAME)` for each element of two terminals or more that is
        /// not a code model (`spice.save_all_dissipations`).
        bool saveAllDissipations = false;
        /// Whether each `.include` names the file its library was found as
        /// (else the path as its field gives it, variables expanded); one that
        /// cannot be found is written as given, with a warning.
        bool adjustIncludePaths = true;
        /// The instance path (SchematicSheet::path) of the sheet whose subtree
        /// is exported; none exports the whole hierarchy.
        std::optional<std::string> currentSheet;
        /// Where libraries embedded in the schematic (`kicad_embed://NAME`)
        /// are extracted to be included, each as `kicad_embedded_CHECKSUM.EXT`
        /// once verified.  None is KiCad's own cache,
        /// libraryPaths::userCacheDirectory() / `embed`, when the
        /// environment uses the process environment; the system's temporary
        /// directory otherwise, or when the directory cannot be made.
        std::optional<std::filesystem::path> embeddedFileDirectory;

        friend bool operator==(const SpiceOptions&, const SpiceOptions&) = default;
    };

    /// What a netlist is made with, beyond the Environment.
    struct Options {
        Format format = Format::KiCad;
        /// The variant exported (the current selection); none keeps the
        /// environment's.
        std::optional<std::string> variant;
        /// The job's text-variable overrides, set over the project's
        /// `text_variables` (a project is made for them when there is none).
        StringMap textVariables;
        /// For Format::Xml: a BOM-oriented export, which leaves out components
        /// and nodes excluded from the BOM (enclosing sheets included) in the
        /// active variant.
        bool bom = false;
        /// The export date written; none writes the current local date and
        /// time, ISO-8601 (`2026-12-06T15:14:46`).
        std::optional<std::string> date;
        /// The tool named in the design and the CADSTAR header; none names
        /// this library (`qicad VERSION`).
        std::optional<std::string> tool;
        /// For the SPICE formats.
        SpiceOptions spice;

        friend bool operator==(const Options&, const Options&) = default;
    };

    /// `(field (name NAME) [TEXT])`: a named text, empty text omitted.
    struct Field {
        std::string name;
        std::string text;

        friend bool operator==(const Field&, const Field&) = default;
    };

    /// `(property (name NAME) [(value VALUE)])`: a value, or presence alone.
    struct Property {
        std::string name;
        std::optional<std::string> value;

        friend bool operator==(const Property&, const Property&) = default;
    };

    /// A `sheet` of the design: one use of a sheet, with its file's title block.
    struct Sheet {
        /// Counted from 1 in page order (Schematic::netlist()), whatever page
        /// numbers the sheets have.
        std::int64_t number = 1;
        /// The human-readable path (`/`, `/A/`, ...) and the UUID prefix (`/`,
        /// `/SHEET-UUID/`, ...).
        std::string names;
        std::string tstamps;
        /// The title block, expanded in the sheet's text-variable context.
        std::string title;
        std::string company;
        std::string revision;
        std::string date;
        /// The basename of the sheet's file.
        std::string source;
        /// Comments 1 to 9.
        std::vector<std::string> comments = std::vector<std::string>(9);

        friend bool operator==(const Sheet&, const Sheet&) = default;
    };

    /// `(design ...)`.
    struct Design {
        std::string source;
        std::string date;
        std::string tool;
        /// The project's text variables, stored values, in name order.
        StringMap textVariables;
        std::vector<Sheet> sheets;

        friend bool operator==(const Design&, const Design&) = default;
    };

    /// A component's difference from base in one variant (native only).
    struct ComponentVariant {
        std::string name;
        /// Changed flags (`dnp`, `exclude_from_bom`, `exclude_from_sim`,
        /// `exclude_from_pos_files`, valued `1` or `0`), then `symbol_override`.
        std::vector<Property> properties;
        std::vector<Field> fields;

        friend bool operator==(const ComponentVariant&, const ComponentVariant&) = default;
    };

    /// A logical unit slot of a component, placed or not.
    struct Unit {
        std::string name;
        /// Its logical pin numbers (not mapped pads), stacked numbers expanded.
        StringList pins;

        friend bool operator==(const Unit&, const Unit&) = default;
    };

    /// `(comp ...)`: a component, gathered from its units.
    struct Component {
        /// The base reference, without a unit suffix.
        std::string reference;
        /// `~` when empty.
        std::string value = "~";
        /// Empty when absent (then not written).
        std::string footprint;
        std::string datasheet;
        std::string description;
        /// User fields, then Footprint, Datasheet and Description.
        std::vector<Field> fields;
        /// `libsource`: library nickname, item and shown description.
        std::string library;
        std::string part;
        std::string libraryDescription;
        /// The representative's fields, its sheet's fields and its flags.
        std::vector<Property> properties;
        /// Native only: the variants in which it differs from base.
        std::vector<ComponentVariant> variants;
        /// `ki_keywords` and `ki_fp_filters`, when its definition has them.
        std::vector<Property> libraryProperties;
        bool duplicatePinNumbersAreJumpers = false;
        std::vector<StringList> jumperPinGroups;
        /// `sheetpath`: the human-readable path and UUID prefix of its sheet.
        std::string sheetNames;
        std::string sheetPath;
        /// Sorted, unique.
        StringList componentClasses;
        /// Its other units' placements on its sheet, then its own.
        StringList uuids;
        std::vector<Unit> units;

        friend bool operator==(const Component&, const Component&) = default;
    };

    /// `(group ...)` (native only).
    struct Group {
        std::string name;
        /// Full placement identities: the UUID prefix and the UUID.
        std::string uuid;
        std::string libraryId;
        StringList members;

        friend bool operator==(const Group&, const Group&) = default;
    };

    /// A declared variant (native only).
    struct Variant {
        std::string name;
        /// Empty when none (then not written).
        std::string description;

        friend bool operator==(const Variant&, const Variant&) = default;
    };

    struct LibraryPartPin {
        std::string number;
        std::string name;
        /// `input`, `output`, `bidirectional`, `tri_state`, `passive`, `free`,
        /// `unspecified`, `power_in`, `power_out`, `open_collector`,
        /// `open_emitter` or `no_connect`.
        std::string type;

        friend bool operator==(const LibraryPartPin&, const LibraryPartPin&) = default;
    };

    /// `(libpart ...)`: a cached library definition a component uses.
    struct LibraryPart {
        std::string library;
        std::string part;
        /// Empty when none (then not written).
        std::string description;
        std::string docs;
        StringList footprints;
        std::vector<Field> fields;
        std::vector<LibraryPartPin> pins;

        friend bool operator==(const LibraryPart&, const LibraryPart&) = default;
    };

    /// `(library (logical NICKNAME) (uri URI))`.
    struct Library {
        std::string logical;
        std::string uri;

        friend bool operator==(const Library&, const Library&) = default;
    };

    /// `(node ...)`: one pad of a component on a net.
    struct Node {
        std::string reference;
        std::string pin;
        std::optional<std::string> pinFunction;
        std::string pinType;

        friend bool operator==(const Node&, const Node&) = default;
    };

    /// `(net ...)`.
    struct Net {
        /// Its index, from 1, among all named nets sorted by name, the empty
        /// ones left out included.
        std::int64_t code = 1;
        std::string name;
        std::string netClass;
        std::vector<Node> nodes;

        friend bool operator==(const Net&, const Net&) = default;
    };

    struct NetChainTerminal {
        std::string reference;
        std::string pin;

        friend bool operator==(const NetChainTerminal&, const NetChainTerminal&) = default;
    };

    /// `(net_chain ...)` (native only).
    struct NetChain {
        std::string name;
        /// Empty when none (then not written).
        std::string netClass;
        std::string chainClass;
        /// `#RRGGBBAA`, when it has a colour.
        std::optional<std::string> color;
        StringList members;
        std::vector<NetChainTerminal> terminals;

        friend bool operator==(const NetChain&, const NetChain&) = default;
    };

    /// A version-E netlist: the native board-transfer tree, or the generic
    /// XML one (without groups, variants and net chains).
    struct Netlist {
        /// The native board-transfer netlist (Format::KiCad), rather than the
        /// generic one (Format::Xml).
        bool boardTransfer = true;
        Design design;
        std::vector<Component> components;
        std::vector<Group> groups;
        std::vector<Variant> variants;
        std::vector<LibraryPart> libraryParts;
        std::vector<Library> libraries;
        std::vector<Net> nets;
        std::vector<NetChain> netChains;
        /// What the preflight found (annotation, duplicate sheet names): an
        /// export goes on regardless.
        std::vector<Error> warnings;

        friend bool operator==(const Netlist&, const Netlist&) = default;
    };

    /// `netlist` as a native S-expression file (`.net`): indented, UTF-8,
    /// ending in a newline.
    [[nodiscard]] Result<std::string> kicadText(const Netlist& netlist);

    /// `netlist` as an XML document (`.xml`).
    [[nodiscard]] std::string xmlText(const Netlist& netlist);

    /// The files of a netlist: its main file and, for Allegro, its device
    /// files.
    struct Files {
        std::string text;
        /// Allegro's device files, each by its name in the `devices`
        /// directory beside the main file (`DEVICE.txt`), in device order.
        /// A name two packages share holds the later package's file, as
        /// writing each in turn would leave it.
        std::vector<std::pair<std::string, std::string>> devices;
        /// What the preflight found (see Netlist::warnings).
        std::vector<Error> warnings;

        friend bool operator==(const Files&, const Files&) = default;
    };

}  // namespace qicad::netlist
