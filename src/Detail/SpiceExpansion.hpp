/// @file
/// Internal: SPICE text evaluated and expanded: the definitions a source
/// makes, the values of parameter expressions, and a netlist's element lines
/// expanded through the subcircuits they call into primitive elements.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Schematic/Simulation.hpp"

namespace qicad::detail {

    struct SpiceSubcircuit;

    /// What a file, or a subcircuit's body, declares.  Names are lowercase.
    struct SpiceScope {
        /// A function that `.func` defines.
        struct Function {
            std::vector<std::string> parameters;
            std::string body;
        };
        /// A model that `.model` defines.
        struct Model {
            std::string type;
            std::map<std::string, std::string> parameters;
        };
        /// `.param`, and a subcircuit's header's, the last of a name.
        std::map<std::string, std::string> parameters;
        std::map<std::string, Function> functions;
        std::map<std::string, Model> models;
        std::map<std::string, std::unique_ptr<SpiceSubcircuit>> subcircuits;
        std::set<std::string> globals;

        // Only movable, and said to be: std::vector asks, and a std::map of
        // std::unique_ptr claims to be copyable.
        SpiceScope() = default;
        SpiceScope(SpiceScope&&) = default;
        SpiceScope& operator=(SpiceScope&&) = default;
    };

    /// A `.subckt` definition.
    struct SpiceSubcircuit {
        std::string name;
        std::vector<std::string> ports;
        SpiceScope scope;
        /// Its element statements' words.
        std::vector<std::vector<std::string>> elements;
        /// The definition it is nested in, if any.
        const SpiceSubcircuit* enclosing = nullptr;
        /// A directive of its body that is not followed (`.if`, `.include`,
        /// `.lib`), so that what it holds is not known.
        std::string unsupported;
    };

    /// The definitions of `text`, a library or a netlist, as ngspice reads
    /// it: of two with a name, the first.  Includes are not followed, and
    /// what is no definition is passed over.
    [[nodiscard]] SpiceScope spiceDefinitions(std::string_view text);

    /// The paths the `.include`s of `text` name, outside its subcircuits or in
    /// them, without their quotes.
    [[nodiscard]] std::vector<std::string> spiceIncludes(std::string_view text);

    /// Evaluates expressions and expands elements against definitions.
    ///
    /// Numbers and expressions are ngspice's: scale factors in any case, `M`
    /// milli and `Meg` mega, a bare number's `mil` 25.4 micro (in an
    /// expression it is milli), units ignored; `**` and `^` left
    /// associative, of the base's magnitude; `log` natural.  A call's
    /// parameters prevail over the subcircuit's `.param`s, and those over its
    /// header's; a name a subcircuit does not declare is its caller's.
    ///
    /// Our conventions, where ngspice (46) does otherwise or fails:
    ///
    ///  * A call's parameter is evaluated in its caller, as other simulators
    ///    do: `X1 a b s r={c}` passes the caller's `c`, though `s` declares
    ///    one too (ngspice then passes the value of that of `s`).
    ///  * The multiplicities of nested calls and of the element multiply
    ///    (ngspice has the outermost replace the others).
    ///  * A port named `0` or `GND` is the port, not ground, so what is on it
    ///    is traced to the pin it connects to.
    ///  * A number with anything but letters after its digits (`4k7`, `1µ`)
    ///    has no value, where ngspice reads only its start (4k).
    ///  * `pi` is the constant when no parameter has that name.
    class SpiceExpander {
    public:
        /// `sources` are searched in order, and must outlive it.
        explicit SpiceExpander(std::vector<const SpiceScope*> sources);

        /// The value of `text`, a number or an expression of the sources'
        /// parameters, braced, quoted or bare; none when it is not constant.
        [[nodiscard]] std::optional<double> value(std::string_view text) const;

        /// An element line: its path and name, its nodes' names and what they
        /// are, and what follows them.
        struct Line {
            std::string path;
            std::string name;
            std::vector<std::string> nets;
            std::vector<simulation::Node> nodes;
            std::string rest;
        };

        /// `line` as elements appended to `out`: itself, or for a call those
        /// of the subcircuit.  Fails with ErrorCode::InvalidValue when a call
        /// cannot be expanded.
        [[nodiscard]] Result<void> expand(const Line& line, std::vector<simulation::Element>& out) const;

        /// The value of each of the parameters of subcircuit `name`, called
        /// with those `assigned` (names in any case, values in SPICE).
        [[nodiscard]] std::map<std::string, std::optional<double>> callParameters(
            std::string_view name, const std::vector<std::pair<std::string, std::string>>& assigned) const;

    private:
        std::vector<const SpiceScope*> _sources;
    };

}  // namespace qicad::detail
