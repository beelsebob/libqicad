// Internal: SPICE netlists of a schematic hierarchy, as `docs/SPICE Netlist
// Export.md` describes them: the grammar of symbols' simulation fields, the
// numbers in them, the SPICE model libraries they name, the simulation model
// a component's fields select, and the netlist written from them.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic/Netlist.hpp"

namespace kicad::detail {

    class NetlistDesign;

    // --- numbers ---------------------------------------------------------------

    /// A parameter's SI-notation number in SPICE notation.  A plain unsigned
    /// string of digits and dots is kept as it is (judged as written, so
    /// `0,1,1` is not one); else, commas made dots, it is read in the numeric parameter grammar (`[sign] digits [. digits]
    /// [e|E [sign] digits] [suffix]`, the suffix one of a f p n u m k K M G
    /// T P E, nothing after it) and written with the SPICE suffix its
    /// exponents together select, f to T, in six significant digits, or as
    /// a plain magnitude beyond them (`1M` as `1Meg`, `1e-12` as `1p`,
    /// `1000a` as `1e-15`, `1P` as `1e+15`).  None when it is no such number
    /// (`4k7`, `1Meg`, `100nF`, `2.2µ`, `1E`).
    [[nodiscard]] std::optional<std::string> spiceNumber(std::string_view text);

    /// spiceNumber(text) when it is a number, else `text` as it is (an
    /// expression, a name, raw code).
    [[nodiscard]] std::string spiceValue(std::string_view text);

    /// The value of a parameter's SI-notation number (as spiceNumber reads it).
    [[nodiscard]] std::optional<double> siParameterValue(std::string_view text);

    /// An expression with its numbers in SPICE notation, the rest as it is.
    /// A number starts at a digit, or a dot and a digit, that no letter,
    /// digit or underscore precedes; it is its digits, one fraction, an
    /// exponent with digits and a suffix letter that no letter follows, and
    /// is written as spiceValue() writes it, whatever follows it
    /// (`2.5e-3*x` as `2.5m*x`, `1M` as `1Meg`; `r1`, `1Meg`, `1mil` as they are).
    [[nodiscard]] std::string spiceExpression(std::string_view text);

    /// The value of a displayed Value's SI-notation number, as the Value
    /// inference reads it (`4k7`, `2.2µ`, `100nF`).
    [[nodiscard]] std::optional<double> siNumberValue(std::string_view text);

    /// The value of a number in SPICE notation (`1.5meg`, `2m` milli, `10K`,
    /// `1e-12`; letters after the scale factor ignored, so `25mil` is 25
    /// milli and `5a` is 5).
    [[nodiscard]] std::optional<double> spiceNumberValue(std::string_view text);

    /// A displayed Value as an ideal magnitude, in SPICE notation (`3,3uF` as
    /// `3.3u`, `1,000` as `1000`, `1.500k` as `1.500k`, `10 k` as `10k`),
    /// with its separators normalised as the document says; none when it is
    /// no magnitude.
    [[nodiscard]] std::optional<std::string> valueMagnitude(std::string_view value);

    /// A SPICE-notation number as the fields store it, in SI notation: a
    /// plain unsigned string of digits and dots (as written) as it is;
    /// otherwise, commas made dots, its significand, with the prefix its
    /// explicit and suffix exponents together select (atto to exa; none
    /// beyond), in six significant digits (`1meg` as `1M`, `1M` as `1m`,
    /// `1e-12` as `1p`, `1000e-9` as `1000n`, `1,5` as `1.5`).  Text that is
    /// no number is kept as written (`0,1,1`, `0,1,1k`).
    [[nodiscard]] std::string siFromSpice(std::string_view text);

    /// An SI-notation number normalised as siFromSpice() normalises a SPICE
    /// one (its digits and dots judged as written), read in the numeric
    /// parameter grammar spiceNumber() describes (`1,5M` as `1.5M`, mega;
    /// `1500,0k` as `1500k`); text that is no such number is kept.
    [[nodiscard]] std::string siFromSi(std::string_view text);

    /// A model parameter's value as the fields store it (raw, subcircuit and
    /// PWL ones too): as written, unless it has a comma, when it is
    /// siFromSi().
    [[nodiscard]] std::string siStored(std::string_view text);

    /// A number in SI notation, in six significant digits, its prefix
    /// selected by its logarithm: each prefix from its own power up to the
    /// next's, atto from -18 to -15 and exa from 18 to 21 inclusive (`568m`
    /// for `0.568`, `2f` for `2e-15`, `4.7k`).
    [[nodiscard]] std::string siText(double value);

    /// Whether an assigned model parameter keeps a library's value: the
    /// assigned text as stored (siStored()) equals the base's siFromSpice(),
    /// or siText() of the base's value (`568m` for `0.568`).  Not a numeric
    /// comparison.
    [[nodiscard]] bool keepsLibraryValue(std::string_view base, std::string_view assigned);

    // --- fields ------------------------------------------------------------------

    /// One assignment of `Sim.Params` (or of a library's `.model` or
    /// `.subckt` line): its name as written, and its value (`1` for a
    /// standalone flag of Sim.Params; empty for a bare word in a library).
    struct SimParameter {
        std::string name;
        std::string value;

        friend bool operator==(const SimParameter&, const SimParameter&) = default;
    };

    /// The assignments of a `Sim.Params` value, in order.  Fails with
    /// ErrorCode::InvalidValue at the first thing that is no assignment.
    [[nodiscard]] Result<std::vector<SimParameter>> parseSimParameters(std::string_view text);

    /// One assignment of `Sim.Pins`: `SYMBOL-PIN=MODEL-PIN`.
    struct SimPinAssignment {
        std::string symbolPin;
        std::string modelPin;

        friend bool operator==(const SimPinAssignment&, const SimPinAssignment&) = default;
    };

    /// The assignments of a `Sim.Pins` value, in order.  Fails with
    /// ErrorCode::InvalidValue at a word that is no assignment.
    [[nodiscard]] Result<std::vector<SimPinAssignment>> parseSimPins(std::string_view text);

    /// Whether a `Sim.Enable` (or legacy `Spice_Netlist_Enabled`) value
    /// disables simulation: it starts with `n`, `f` (in either case) or `0`.
    [[nodiscard]] bool simulationDisabled(std::string_view enable);

    // --- names -------------------------------------------------------------------

    /// `text` as SPICE spells a net: shared escapes decoded, superscript and
    /// subscript markup reduced to their contents, an overbar to `~` and its
    /// contents, and `%`, parentheses, commas, square and angle brackets,
    /// tildes and spaces replaced with `_`.
    [[nodiscard]] std::string spiceText(std::string_view text);

    /// A full schematic net name as a SPICE net: spiceText(), with a local
    /// `0` or `GND` (in any case) losing its sheet path, and a name starting
    /// `//` starting `/root/` instead.
    [[nodiscard]] std::string spiceNetName(std::string_view fullName);

    /// Whether a line of a text item is a SPICE directive: a dot and one of
    /// the directive words (in any case), then the line's end or a space; or a
    /// `K` statement coupling two `L` elements.
    [[nodiscard]] bool spiceDirectiveLine(std::string_view line);

    /// Whether a line is an analysis command (`.ac`, `.dc`, `.tran`, `.op`,
    /// `.disto`, `.noise`, `.pz`, `.sens`, `.tf`), tested as spiceDirectiveLine.
    [[nodiscard]] bool spiceAnalysisLine(std::string_view line);

    // --- model libraries -----------------------------------------------------------

    /// A model or subcircuit a SPICE library defines.
    struct SpiceLibraryModel {
        std::string name;
        bool subcircuit = false;
        /// A `.model`'s type, as written (`D`, `NPN`, `d_and`, ...), a
        /// VDMOS's polarity word with it (`VDMOS pchan`).
        std::string type;
        /// A `.model`'s parameters, or a `.subckt`'s declared parameters
        /// with their defaults, in order, values as written.
        std::vector<SimParameter> parameters;
        /// A `.subckt`'s terminals, in order.
        std::vector<std::string> pins;
    };

    /// A SPICE model library: its `.model` and top-level `.subckt`
    /// definitions, those of the libraries it includes in their places.
    struct SpiceLibrary {
        std::filesystem::path path;
        std::vector<SpiceLibraryModel> models;
        /// The libraries it includes that could not be found or read (or
        /// that include themselves), each named by its includer: its models
        /// are the rest's.
        std::vector<Error> problems;

        /// The first definition whose name is `name` without regard to case
        /// (as SPICE matches).
        [[nodiscard]] const SpiceLibraryModel* find(std::string_view name) const;
    };

    /// The embedded files a component's `kicad_embed://` names are looked
    /// for in, in order.
    using EmbeddedFileSources = std::vector<const std::vector<EmbeddedFileEntry>*>;

    /// Finds and reads the SPICE libraries a design's fields name, each once.
    class SpiceLibraries {
    public:
        /// Embedded libraries are written into `embeddedDirectory` (by
        /// default the system's temporary directory).
        explicit SpiceLibraries(const Environment& environment, std::optional<std::filesystem::path> embeddedDirectory = std::nullopt);

        /// `text` with its text and environment variables expanded (with
        /// `KIPRJMOD` the project's directory).
        [[nodiscard]] std::string expanded(std::string_view text) const;

        /// The file `text` names: expanded, then looked for relative to `from`
        /// (an including library's directory) when given, as an absolute
        /// path, relative to the project's directory, and in `SPICE_LIB_DIR`;
        /// the first existing file wins.  A `kicad_embed://NAME` is the file
        /// of that name in `embedded`, decompressed into the embedded
        /// directory as `kicad_embedded_CHECKSUM.EXT`.  Fails with
        /// ErrorCode::IoError.
        [[nodiscard]] Result<std::filesystem::path> resolve(std::string_view text, const std::optional<std::filesystem::path>& from = std::nullopt,
                                                            const EmbeddedFileSources& embedded = {}) const;

        /// The library at `path` (as resolve() gives it), with what it
        /// includes, read the first time it is asked for.  Fails when it
        /// cannot be read or does not parse (parseSpiceLibrary()).  Its
        /// problems are reported (problems()) once it is asked for with
        /// `report`, as a legacy migration's lookup does not ask.
        [[nodiscard]] const Result<SpiceLibrary>& library(const std::filesystem::path& path, bool report = true);

        /// The problems of every library read so far and asked for with
        /// `report` (SpiceLibrary::problems), by path: each fails an
        /// export, once.
        [[nodiscard]] std::vector<Error> problems() const;

    private:
        /// `text`, the library at `path`, read into `into`, its includes
        /// followed (those of `reading` a cycle).  Fails, adding nothing,
        /// when it does not parse.
        Result<void> read(const std::filesystem::path& path, const std::string& text, SpiceLibrary& into, std::set<std::filesystem::path>& reading);

        Result<std::filesystem::path> materialised(std::string_view name, const EmbeddedFileSources& embedded) const;

        Environment _environment;
        std::filesystem::path _embeddedDirectory;
        std::optional<std::filesystem::path> _projectDirectory;
        std::optional<std::filesystem::path> _spiceLibraryDirectory;
        std::map<std::filesystem::path, Result<SpiceLibrary>> _libraries;
        std::set<std::filesystem::path> _reported;
    };

    /// `text` read as a SPICE library (for tests and for library()): its
    /// top-level models, the top-level includes it names passed to
    /// `include` in their places.  A comment runs from a `;`, `$` or `//`
    /// starting a word or a model's parameter's name (after a `(` or `,`),
    /// or a `;` inside a word but a name (`.model`'s first two, a `.subckt`
    /// header's until an `=` with a name), to the line's end; a `$` or
    /// `//` starting a value is the value's (`is $x`, `r= $x`).  A value
    /// starting `{` runs to the first `}` after it, the lines between its
    /// own as written; with none it is ordinary (`{a`).  Other braces, and
    /// quotes, are ordinary characters.  A `.subckt` header's parameters
    /// start at an `=` after an identifier (`{x}=1` is a terminal); one
    /// with none whose last line ends in white space takes a `.param` (any
    /// suffix: `.paramx=2`) starting the very next line, unindented, as its
    /// parameters, with its `+` lines, when its first word (perhaps on a `+`
    /// line) assigns; the rest must then parse.  A blank line, or one of a
    /// `;`, `$` or `//` comment alone, ends a statement (a `+` after it
    /// passed over); a `*` line, indented or not, does not.  A header's
    /// dangling `=` reads on past blank lines (and `*` lines before a `+`)
    /// to whatever comes next as its value: `*note`, `$note` its spelling,
    /// `;` none and a comment.  `.ends` and any suffix ends a subcircuit.  An include is `.inc`, any
    /// suffix, then a separator and its path: quoted, to the closing quote
    /// (perhaps on a later line, whose lines it then is), then nothing but a
    /// comment, else it is no include; or else the rest of the line as
    /// written (spaces, an unclosed quote, a continuation's newline and `+`
    /// and all) to a `;`, `$` or `//` anywhere, perhaps empty.  Lines it does not know (`.lib` and `.endl`, so a
    /// section's models are the file's; a `.ends` outside a subcircuit, or
    /// its name; a `+` with nothing to continue; a bare `.include`) are
    /// passed over.  A `.model`'s parentheses need not balance, white space
    /// (or a continuation) alone may separate a name and its value, with no
    /// look ahead (a word takes the next as its value), and its values may
    /// be empty; a VDMOS's first word, `nchan` or `pchan`, is its type's.
    /// A `.subckt` header's dangling `=` runs on to the next line unless a
    /// comment ends it; a next line starting `=` names the word before it
    /// across blank lines, but no comment line or comment ending the
    /// header, and no `+` line's (in a `.param` it takes too), that line and
    /// its `+` lines the header's; nor the subcircuit's name, nor a complete
    /// assignment.  An `=` where a value would be, or with no name, only
    /// separates, marking no value (`= $x` a comment).  Words are separated
    /// by spaces, tabs and line feeds alone; lines end at LF, CR LF or CR CR
    /// LF.  A form feed, vertical tab or lone CR among a header's terminals
    /// fails.  `.model` and `.subckt` are matched by prefix (any case,
    /// indented), a separator (white space, `(`, `)`, `,`, `=`) after them,
    /// else the line fails; a model's or subcircuit's name, and a model's
    /// type, run to a separator, any separators between a model's name and
    /// type, separators before a subcircuit's name passed over.  A form
    /// feed, vertical tab or lone CR beside a header's `=` is white space,
    /// and a `,`, `(` or `)` ends a header's unbraced value.  A subcircuit's body is
    /// checked as the file is, its declarations its own.  The whole is
    /// parsed before an include is followed.  Fails with
    /// ErrorCode::InvalidSyntax, naming the line, for a `.subckt` with no
    /// name, no `.ends` or a bare word after its parameters, or a `.model`
    /// with no name, no type, a value with no name, a parameter's name (in
    /// a model or a header) not `[A-Za-z_][A-Za-z0-9_]*`, or a bare
    /// last word with nothing after it in the statement.
    [[nodiscard]] Result<std::vector<SpiceLibraryModel>> parseSpiceLibrary(
        std::string_view text, const std::function<void(const std::string& path, std::vector<SpiceLibraryModel>& into)>& include = {});

    // --- simulation models ---------------------------------------------------------

    /// How a model is written.
    enum class SimulationKind {
        Passive,            ///< Ideal R, C, L: a positional value.
        BehavioralPassive,  ///< R, C, L with an expression for its value.
        Potentiometer,      ///< An XSPICE potentiometer.
        MutualInductance,   ///< A K statement.
        TransmissionLine,   ///< An LTRA line.
        Switch,             ///< A voltage- or current-controlled switch.
        Semiconductor,      ///< A model-based primitive (D, Q, J, Z, M).
        Source,             ///< An independent voltage or current source.
        BehavioralSource,   ///< A B source.
        Dependent,          ///< E, F, G, H.
        Subcircuit,         ///< An external subcircuit, called by X.
        CodeModel,          ///< An external XSPICE code model, called by A.
        Raw,                ///< Raw SPICE.
        Fallback,           ///< A library model as the library defines it: of a type, level or version with no built-in element, a switch or line, or one assigning what its type does not know.
        Ibis,               ///< An IBIS model (not supported).
    };

    /// A parameter a model type knows.
    struct SimulationParameter {
        enum class Role { Positional, Instance, Model };
        /// Its field name, lowercase.
        std::string name;
        Role role = Role::Model;
        /// Its SPICE spelling, when other than its name.
        std::string spiceName;
        /// A semiconductor's: its ngspice identifier's value, which an alias
        /// shares with the parameter it stands for.
        int id = 0;
        /// Whether it is superfluous (an alias, or a polarity flag): one
        /// `Sim.Params` can assign under its own name, but a library card
        /// sets only through the parameter of the same identifier.
        bool superfluous = false;
        /// Whether it is a flag, written bare when set (unless superfluous:
        /// a polarity flag is written as an ordinary assignment).
        bool flag = false;
        /// A source parameter's default, as its setter fills earlier empty
        /// parameters with: empty when it has none or one that is not a number.
        std::string defaultValue;
    };

    /// A built-in model type: a `Sim.Device` and `Sim.Type` pair.
    struct SimulationType {
        std::string device;
        std::string subtype;
        SimulationKind kind = SimulationKind::Raw;
        /// The element-name prefix.
        std::string prefix;
        /// The `.model` type, when it declares one.
        std::string spiceType;
        /// Its level (0 for none), and whether it is the family's default
        /// (not written).
        int level = 0;
        bool defaultLevel = true;
        std::string version;
        /// Its terminals in order; those from `optionalFrom` on are optional.
        std::vector<std::string> terminals;
        std::size_t optionalFrom = 0;
        /// Its vocabulary, in declared order: any other name is unknown.
        std::vector<SimulationParameter> parameters;
    };

    /// The built-in model types, in the document's table order.
    [[nodiscard]] const std::vector<SimulationType>& simulationTypes();

    /// How many of `type`'s terminals a model makes for a symbol of
    /// `libraryPins` pins: the required ones, and each optional one whose
    /// ordinal those pins reach (whatever its mapping).
    [[nodiscard]] std::size_t madeTerminals(const SimulationType& type, std::size_t libraryPins);

    /// The terminal among `names` that a `Sim.Pins` model pin names: the one
    /// of that exact name, else of that one-based ordinal; none for another.
    [[nodiscard]] std::optional<std::size_t> namedTerminal(const std::vector<std::string>& names, std::string_view modelPin);

    /// The built-in type `device` and `subtype` select, the tokens matched
    /// exactly; null when there is none.
    [[nodiscard]] const SimulationType* simulationType(std::string_view device, std::string_view subtype);

    /// The parameter of `type` that `name` assigns in `Sim.Params`: the
    /// first named `name` apart from case (an alias among them), else the
    /// first named `name` with an underscore appended.  Null for none.
    [[nodiscard]] const SimulationParameter* findParameter(const SimulationType& type, std::string_view name);

    /// The parameter of semiconductor `type` that `name` sets on a library's
    /// `.model` card: of the model parameters that are not superfluous, the
    /// one named `name` apart from case, else `name` with an underscore
    /// appended; else, for a superfluous model parameter so named, the
    /// first parameter that is not superfluous with its identifier (an
    /// instance parameter among them, before the model's).  Null for none.
    [[nodiscard]] const SimulationParameter* libraryCardParameter(const SimulationType& type, std::string_view name);

    /// Whether a library card's assignment `name` selects its type (`level`
    /// or `version`, in any case), so is passed over as a parameter.
    [[nodiscard]] bool libraryCardSelector(std::string_view name);

    /// A placed unit's simulation fields present (`Sim.*` and the older
    /// names) and its Value, as shown.
    struct SimulationUnit {
        std::string value;
        std::map<std::string, std::string> fields;
    };

    /// What a component's simulation model is made from.
    struct SimulationInputs {
        /// Its base reference, and its displayed Value.
        std::string reference;
        std::string value;
        /// The representative's simulation fields present (`Sim.*` and the
        /// older names), as shown.
        std::map<std::string, std::string> fields;
        /// Whether its library symbol has more than one unit (placed or
        /// not): its `Sim.Pins` are then merged with those of its other
        /// units, in unit order, each schematic pin's first assignment kept.
        bool multiUnit = false;
        /// Its other placed units (anywhere in the hierarchy), in unit order:
        /// their pins are migrated (migratedPins()) and merged with its own
        /// when `multiUnit`.
        std::vector<SimulationUnit> otherUnits;
        /// Those migrated pins: simulationModel() sets them (from
        /// `otherUnits`).
        std::vector<std::string> otherUnitPins;
        /// Its active pin numbers, each once.
        std::vector<std::string> activePins;
        /// Its library symbol's pin numbers, each once, in natural order.
        std::vector<std::string> libraryPins;
        /// Where its `kicad_embed://` libraries are looked for.
        EmbeddedFileSources embeddedFiles;
    };

    /// A component's simulation model, as its fields select it.
    struct SimulationModel {
        /// The built-in type; for a library model, the type its definition
        /// selects (null for a fallback model).
        const SimulationType* type = nullptr;
        /// For a fallback model of a type that is built in (a switch or line,
        /// or a semiconductor whose library card assigns what the type does
        /// not know): that type, whose element prefix and terminals it keeps.
        const SimulationType* fallbackType = nullptr;
        SimulationKind kind = SimulationKind::Raw;
        /// For a library model: the file and its definition (which the
        /// libraries passed to simulationModel() keep).
        std::optional<std::filesystem::path> library;
        std::string libraryText;
        const SpiceLibraryModel* definition = nullptr;
        /// The parameters assigned, in order, after inference and migration.
        std::vector<SimParameter> parameters;
        /// The terminal assignments; empty for the default mapping.
        std::vector<SimPinAssignment> pins;
        std::string nodesFormat;
        std::string decomposition;
        /// For raw SPICE: the element prefix (none: the reference is the
        /// element's name), its payload, and the library it names (as
        /// written).
        std::string rawType;
        std::string rawModel;
        std::string rawLibrary;
        /// Why parsing the model's data failed, when raw SPICE stands in.
        std::optional<std::string> fallback;
        /// The model the element names: for a library model, `Sim.Name` as
        /// spelled (the library's spelling may differ in case); for a
        /// subcircuit without a library, `Sim.Name` or `__REF`.
        std::string modelName;
        /// Whether `Sim.Enable` (or `Spice_Netlist_Enabled`) disables it.
        bool disabled = false;
    };

    /// The model `inputs` describe, its libraries read through `libraries`:
    /// none when there is none.  A disabled model is still made, and says
    /// so, and its problems are still errors.  Fails with ErrorCode::InvalidValue (or IoError for a library)
    /// when it cannot be made.
    [[nodiscard]] Result<std::optional<SimulationModel>> simulationModel(const SimulationInputs& inputs, SpiceLibraries& libraries);

    /// A placed unit's `Sim.Pins` once its fields are migrated: as current
    /// fields have them; else from the intermediate `Sim_Pins` indices; else
    /// as its legacy fields migrate (from its node sequence, or without one
    /// the default mapping its migrated model generates: a library model's
    /// by its terminals' names, a source's `+` and `-`, raw SPICE's by
    /// ordinals; none for one left to Value inference).  Of the component
    /// `inputs` describe (its reference and library pins).
    [[nodiscard]] std::string migratedPins(const SimulationUnit& unit, const SimulationInputs& inputs, SpiceLibraries& libraries);

    // --- the netlist -----------------------------------------------------------------

    /// A SPICE netlist, and the model problems that make it incomplete.
    struct SpiceFiles {
        netlist::Files files;
        std::vector<Error> errors;
    };

    /// The SPICE circuit (netlist::Format::Spice) or subcircuit
    /// (netlist::Format::SpiceModel) of `design`, and the components whose
    /// models or elements could not be made (the export then fails, its
    /// partial netlist written).  Fails with ErrorCode::InvalidArgument when
    /// the current sheet chosen is not in the hierarchy.
    [[nodiscard]] Result<SpiceFiles> spiceNetlist(const NetlistDesign& design, const netlist::Options& options);

    /// The name of the wrapper calling subcircuit `base` once for each of
    /// `units` (each its nodes in the base's terminal order), its `header`
    /// nodes listed: `kicad_mu_BASE_Nu_HASH`.
    [[nodiscard]] std::string repeatWrapperName(std::string_view base, const std::vector<std::string>& header,
                                                const std::vector<std::vector<std::string>>& units);

    /// A wrapper's node for schematic pin `pin`: `n` and its encoded number.
    [[nodiscard]] std::string repeatNode(std::string_view pin);

}  // namespace kicad::detail
