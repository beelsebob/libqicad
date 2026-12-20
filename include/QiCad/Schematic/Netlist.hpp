/// @file
/// Netlists: the components of a schematic hierarchy and how their pins
/// connect, as `docs/Netlist Export.md` describes them, and the formats they
/// are written in.  Schematic::netlist() makes the version-E tree, and
/// Schematic::netlistFiles() and Schematic::exportNetlist() write any format.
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
        /// Whether the project's simulator options (NgspiceSettings::options) are written as
        /// a `.options` line, as KiCad 11 gives its own simulator: after the models, before
        /// what is saved and the schematic's directives, whose options so win.  Its
        /// exported netlists have none, and nor does a subcircuit in any case.
        bool projectOptions = false;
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
        Format format = Format::KiCad;  ///< The format of the netlist.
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
        std::string name;  ///< The field's name.
        std::string text;  ///< The field's text.

        friend bool operator==(const Field&, const Field&) = default;
    };

    /// `(property (name NAME) [(value VALUE)])`: a value, or presence alone.
    struct Property {
        std::string name;                  ///< The property's name.
        std::optional<std::string> value;  ///< The property's value; none for one that is only there or not.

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
        std::string tstamps;  ///< Its path in UUIDs.
        /// The title block, expanded in the sheet's text-variable context.
        std::string title;
        std::string company;   ///< Its title block's company.
        std::string revision;  ///< Its title block's revision.
        std::string date;      ///< Its title block's date.
        /// The basename of the sheet's file.
        std::string source;
        /// Comments 1 to 9.
        std::vector<std::string> comments = std::vector<std::string>(9);

        friend bool operator==(const Sheet&, const Sheet&) = default;
    };

    /// `(design ...)`.
    struct Design {
        std::string source;  ///< The schematic's file.
        std::string date;    ///< When the netlist was made.
        std::string tool;    ///< The program that made it.
        /// The project's text variables, stored values, in name order.
        StringMap textVariables;
        std::vector<Sheet> sheets;  ///< The uses of its sheets, in page order.

        friend bool operator==(const Design&, const Design&) = default;
    };

    /// A component's difference from base in one variant (native only).
    struct ComponentVariant {
        std::string name;  ///< The variant's name.
        /// Changed flags (`dnp`, `exclude_from_bom`, `exclude_from_sim`,
        /// `exclude_from_pos_files`, valued `1` or `0`), then `symbol_override`.
        std::vector<Property> properties;
        std::vector<Field> fields;  ///< The fields with other values.

        friend bool operator==(const ComponentVariant&, const ComponentVariant&) = default;
    };

    /// A logical unit slot of a component, placed or not.
    struct Unit {
        std::string name;  ///< The unit's name.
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
        std::string datasheet;    ///< Its datasheet.
        std::string description;  ///< Its description.
        /// User fields, then Footprint, Datasheet and Description.
        std::vector<Field> fields;
        /// `libsource`: library nickname, item and shown description.
        std::string library;
        std::string part;                ///< The symbol's name in that library.
        std::string libraryDescription;  ///< The description shown for it.
        /// The representative's fields, its sheet's fields and its flags.
        std::vector<Property> properties;
        /// Native only: the variants in which it differs from base.
        std::vector<ComponentVariant> variants;
        /// `ki_keywords` and `ki_fp_filters`, when its definition has them.
        std::vector<Property> libraryProperties;
        bool duplicatePinNumbersAreJumpers = false;  ///< Whether pins of one number are joined by the part itself.
        std::vector<StringList> jumperPinGroups;     ///< The groups of pins the part itself joins.
        /// `sheetpath`: the human-readable path and UUID prefix of its sheet.
        std::string sheetNames;
        std::string sheetPath;  ///< The UUID prefix of its sheet.
        /// Sorted, unique.
        StringList componentClasses;
        /// Its other units' placements on its sheet, then its own.
        StringList uuids;
        std::vector<Unit> units;  ///< Its units.

        friend bool operator==(const Component&, const Component&) = default;
    };

    /// `(group ...)` (native only).
    struct Group {
        std::string name;  ///< The group's name.
        /// Full placement identities: the UUID prefix and the UUID.
        std::string uuid;
        std::string libraryId;  ///< The library ID of the design block it was placed from; empty when none.
        StringList members;     ///< The identities of its members.

        friend bool operator==(const Group&, const Group&) = default;
    };

    /// A declared variant (native only).
    struct Variant {
        std::string name;  ///< The variant's name.
        /// Empty when none (then not written).
        std::string description;

        friend bool operator==(const Variant&, const Variant&) = default;
    };

    /// A pin of a library definition.
    struct LibraryPartPin {
        std::string number;  ///< The pin's number.
        std::string name;    ///< The pin's name.
        /// `input`, `output`, `bidirectional`, `tri_state`, `passive`, `free`,
        /// `unspecified`, `power_in`, `power_out`, `open_collector`,
        /// `open_emitter` or `no_connect`.
        std::string type;

        friend bool operator==(const LibraryPartPin&, const LibraryPartPin&) = default;
    };

    /// `(libpart ...)`: a cached library definition a component uses.
    struct LibraryPart {
        std::string library;  ///< The library's nickname.
        std::string part;     ///< The symbol's name.
        /// Empty when none (then not written).
        std::string description;
        std::string docs;                  ///< The definition's datasheet.
        StringList footprints;             ///< Its footprint filters.
        std::vector<Field> fields;         ///< Its fields.
        std::vector<LibraryPartPin> pins;  ///< Its pins.

        friend bool operator==(const LibraryPart&, const LibraryPart&) = default;
    };

    /// `(library (logical NICKNAME) (uri URI))`.
    struct Library {
        std::string logical;  ///< The library's nickname.
        std::string uri;      ///< Where it is.

        friend bool operator==(const Library&, const Library&) = default;
    };

    /// `(node ...)`: one pad of a component on a net.
    struct Node {
        std::string reference;                   ///< The component's reference.
        std::string pin;                         ///< The pad's number.
        std::optional<std::string> pinFunction;  ///< The pin's name, if it has one.
        std::string pinType;                     ///< The pin's electrical type.

        friend bool operator==(const Node&, const Node&) = default;
    };

    /// `(net ...)`.
    struct Net {
        /// Its index, from 1, among all named nets sorted by name, the empty
        /// ones left out included.
        std::int64_t code = 1;
        std::string name;         ///< Its name.
        std::string netClass;     ///< Its net class.
        std::vector<Node> nodes;  ///< The pads on it.

        friend bool operator==(const Net&, const Net&) = default;
    };

    /// An end of a net chain.
    struct NetChainTerminal {
        std::string reference;  ///< The component's reference.
        std::string pin;        ///< The pin's number.

        friend bool operator==(const NetChainTerminal&, const NetChainTerminal&) = default;
    };

    /// `(net_chain ...)` (native only).
    struct NetChain {
        std::string name;  ///< The chain's name.
        /// Empty when none (then not written).
        std::string netClass;
        std::string chainClass;  ///< The chain's own class.
        /// `#RRGGBBAA`, when it has a colour.
        std::optional<std::string> color;
        StringList members;                       ///< The names of its nets.
        std::vector<NetChainTerminal> terminals;  ///< The pins it runs between.

        friend bool operator==(const NetChain&, const NetChain&) = default;
    };

    /// A version-E netlist: the native board-transfer tree, or the generic
    /// XML one (without groups, variants and net chains).
    struct Netlist {
        /// The native board-transfer netlist (Format::KiCad), rather than the
        /// generic one (Format::Xml).
        bool boardTransfer = true;
        Design design;                          ///< What the netlist was made from.
        std::vector<Component> components;      ///< The components.
        std::vector<Group> groups;              ///< The groups (native only).
        std::vector<Variant> variants;          ///< The variants (native only).
        std::vector<LibraryPart> libraryParts;  ///< The library definitions the components use.
        std::vector<Library> libraries;         ///< The libraries those are from.
        std::vector<Net> nets;                  ///< The nets.
        std::vector<NetChain> netChains;        ///< The net chains (native only).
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
        std::string text;  ///< The main file's text.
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
