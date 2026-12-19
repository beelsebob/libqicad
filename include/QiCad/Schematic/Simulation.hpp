/// @file
/// The simulation models of a schematic's components, as its symbols' fields
/// select them and the SPICE netlist writes them (`docs/SPICE Netlist
/// Export.md`): Schematic::simulationModels().
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::simulation {

    /// What Schematic::simulationModels() is made with, beyond the
    /// Environment.
    struct Options {
        /// The components listed, by reference (apart from case); none lists
        /// every one.  It does not change what each resolves to.
        std::optional<StringList> references;
        /// The variant whose fields are read (the current selection); none
        /// keeps the environment's.
        std::optional<std::string> variant;
        /// Where libraries embedded in the schematic are extracted to be
        /// read, as netlist::SpiceOptions::embeddedFileDirectory.
        std::optional<std::filesystem::path> embeddedFileDirectory;

        friend bool operator==(const Options&, const Options&) = default;
    };

    /// Whether a component has a simulation model.
    enum class Status {
        Resolved,  ///< It has a model.
        Excluded,  ///< Excluded from simulation (its sheet perhaps), or disabled by `Sim.Enable` or its legacy field.
        NoModel,   ///< No simulation fields, and nothing can be inferred.
        Error,     ///< Its model, or its element, cannot be made: `error` says why.
    };

    /// A parameter of a model or an element.
    struct Parameter {
        std::string name;  ///< The parameter's name.
        /// As the field (in SI notation, where `10M` is mega) or the library
        /// (in SPICE notation, where it is milli) has it.  One inferred from
        /// the symbol's Value is normalised (`4k7` as `4.7k`, `10M` as
        /// `10Meg`).
        std::string text;
        /// Its value in SI base units, when it is a number or an expression
        /// of constants and parameters.
        std::optional<double> value;

        friend bool operator==(const Parameter&, const Parameter&) = default;
    };

    /// What one of a model's terminals connects to.
    struct Terminal {
        /// The model's name for it (`+`, `A`, `C`); its ordinal for raw SPICE.
        std::string name;
        /// The pad numbers of the symbol pin it is assigned: the pin's own
        /// number, or several for a stacked pin or one mapped to several
        /// pads.  Empty when it is assigned no pin the symbol has.
        StringList pins;
        /// The pin's net, as the board spells it.
        std::optional<NetName> net;
        /// For a model repeated for several units (`Sim.Decomposition`):
        /// which copy's terminal it is, from 1.  Else 0.
        std::size_t copy = 0;

        friend bool operator==(const Terminal&, const Terminal&) = default;
    };

    /// The library a model is from.
    struct Library {
        /// The library as the field names it.
        std::string text;
        /// The file it was found as; empty when it was not.
        std::filesystem::path path;
        /// The file holding the model's definition: `path`, or one it
        /// includes.  Empty when the definition was not looked for or found.
        std::filesystem::path definedIn;

        friend bool operator==(const Library&, const Library&) = default;
    };

    /// A node of an element.
    struct Node {
        /// What a node is.
        enum class Kind {
            Terminal,  ///< One of the component's terminals.
            Ground,    ///< SPICE's global ground.
            Internal,  ///< A node of the model's own.
        };
        Kind kind = Kind::Internal;  ///< What it is.
        /// For Kind::Terminal, the index in ComponentModel::terminals.
        std::size_t terminal = 0;
        /// How Element::text names it.  Internal: unique within the
        /// component (`C1.XESR.n1`, lowercase after the path).  Terminal:
        /// the terminal's name, after its copy's number and a dot when the
        /// model is repeated (`2.IN`).  Ground: `0`.
        std::string name;

        friend bool operator==(const Node&, const Node&) = default;
    };

    /// A primitive element, its enclosing subcircuits expanded.
    struct Element {
        /// The element's letter, a capital (`R`, `L`, `C`, `D`, `K`, `B`, ...).
        char letter = 0;
        /// Where it is: the component's reference, then the name of each call
        /// and the element's own (`RN1.R1`, `C1.XESR.R2`); after the
        /// reference, a repeated model's copy (`U1.2.R1`).
        std::string path;
        /// In the element's order.  Of a voltage-controlled source
        /// (E, G), the controlling nodes too, except where an expression or
        /// a polynomial names them.
        std::vector<Node> nodes;
        /// What follows the nodes: parameters replaced by their values, and
        /// nodes and controlling elements named as Node::name and
        /// Element::path have them.  For a code model (A) the nodes' layout
        /// comes first, a `?` for each.
        std::string text;
        /// R, L, C: its ohms, henries or farads, with `scale` and the
        /// multiplicity `m` (of the calls it is in too) applied.  K: its
        /// coupling.  None when it is not constant, as one depending on a
        /// voltage, time or temperature is not.
        std::optional<double> value;
        /// The `.model` it names, if any.
        std::string modelName;
        /// Its `name=value` assignments, as written.  Except of an R, L or
        /// C, `m` is the product with the calls' it is in.
        std::vector<Parameter> parameters;
        /// The elements it refers to, by path: those a K couples, and the
        /// source controlling an F, H or W.
        StringList references;

        friend bool operator==(const Element&, const Element&) = default;
    };

    /// A component's simulation model.
    struct ComponentModel {
        std::string reference;  ///< Its reference.
        /// Each of its placed units, by unit, as a footprint's `path` spells
        /// it: `/SHEET-UUID/.../SYMBOL-UUID`.
        StringList symbolPaths;
        Status status = Status::NoModel;  ///< Whether it has a model.
        /// For Status::Error.
        std::optional<Error> error;

        /// Its `Sim.Device`, after inference.  It and `type` are `R` and empty,
        /// `NPN` and `GUMMELPOON`, `SUBCKT`, or `SPICE` for raw SPICE.  For a
        /// library model no built-in type fits, there is no device, and the type
        /// is the one its `.model` declares.
        std::string device;
        std::string type;  ///< Its `Sim.Type`, after inference.
        /// The library model or the subcircuit it names; empty for a
        /// built-in model and raw SPICE.
        std::string modelName;
        /// Whether its value is taken from the symbol's Value.  No `Sim.*` field
        /// then gives it.
        bool inferred = false;
        std::optional<Library> library;  ///< The library the model is from, if it is from one.
        /// In the model's order; of a repeated model, every copy's in turn.
        std::vector<Terminal> terminals;
        /// For a library model, those its definition gives, the fields'
        /// values over its own, then the others the fields assign; else
        /// those the fields assign.
        std::vector<Parameter> parameters;

        /// The elements it is made of, as the netlist has them, subcircuits
        /// expanded.  Empty when they cannot be, and `expansionError` then
        /// says why: the rest stands all the same.
        std::vector<Element> elements;
        std::optional<Error> expansionError;  ///< Why `elements` is empty, when the model could not be expanded.

        friend bool operator==(const ComponentModel&, const ComponentModel&) = default;
    };

}  // namespace qicad::simulation
