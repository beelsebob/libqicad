/// @file
/// Internal: the jobs of a Schematic, and what they make.  Another job is added
/// by an enumerator in schematic::JobKind, a result, and a JobTraits here.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Detail/Continuations.hpp"
#include "Detail/Jobs.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Connectivity.hpp"

namespace qicad::detail {

    /// What every schematic job reads: the hierarchy as it stood, and the
    /// inputs at the time.  Nothing in it changes once it is made.
    struct SchematicSnapshot {
        /// A copy of the root, and the documents of the other sheets (which
        /// a SchematicCache never changes once read).
        std::shared_ptr<const Schematic> root;
        std::vector<std::shared_ptr<const Schematic>> sheets;
        /// The pages of the hierarchy, their documents those above.
        std::vector<SchematicPage> pages;
        /// The project, copied, which `environment` points to.
        std::shared_ptr<const Project> project;
        /// The standard inputs, showing `root` (Environment::forSchematic),
        /// with a cache of their own, so that nothing is read through the
        /// owner's.
        Environment environment;
    };

    /// The copy of the hierarchy that the other jobs read.
    template <>
    struct JobTraits<schematic::JobKind::Snapshot> {
        using Output = SchematicSnapshot;
        static constexpr std::array<schematic::JobKind, 0> needs{};
        /// Walking the hierarchy reads through the owner's cache, so it is
        /// made on the schematic's own thread.
        static constexpr bool fromOwner = true;
    };

    /// A snapshot of the project `schematic` is a top-level sheet of, whose
    /// pages are `pages` (walked through `inputs`' cache), under `inputs` and
    /// `project` (which `inputs.project` is taken to be a copy of).
    [[nodiscard]] std::shared_ptr<SchematicSnapshot> schematicSnapshot(const Schematic& schematic, const std::vector<SchematicPage>& pages,
                                                                       const Environment& inputs, std::shared_ptr<const Project> project);

    /// The connection graph, whose `connectivity` is Schematic::connectivity().
    template <>
    struct JobTraits<schematic::JobKind::Connectivity> {
        using Output = SchematicGraph;
        static constexpr std::array needs{schematic::JobKind::Snapshot};
        /// The nets of the hierarchy.
        static Result<Output> run(const JobRun<Output>& job, const SchematicSnapshot& snapshot);
    };

    /// The electrical rule check under the rules the files specify
    /// (Schematic::electricalRules()).
    template <>
    struct JobTraits<schematic::JobKind::ElectricalRules> {
        using Output = erc::Report;
        static constexpr std::array needs{schematic::JobKind::Snapshot, schematic::JobKind::Connectivity};
        /// What the checks found.
        static Result<Output> run(const JobRun<Output>& job, const SchematicSnapshot& snapshot, const SchematicGraph& graph);
    };

    /// The connectivity of the hierarchy whose pages are `pages`, as
    /// `docs/Schematic Connectivity.md` derives it, its net classes from
    /// `environment.project`.  `environment` must show the root
    /// (Environment::forSchematic).  `stop`, when given, is polled, and when
    /// it is set the result is abandoned (ErrorCode::DocumentChanged).
    ///
    /// Our conventions, where the documents leave a choice open:
    ///
    ///  * An unannotated reference (ending in `?`) is told apart by the
    ///    FNV-1a hash of the symbol's UUID text, as eight lower-case hex
    ///    digits (the documents allow a stable UUID-derived value in place
    ///    of the native build's hash).
    ///  * A rule area's outline is its boundary's vertices, joined straight.
    [[nodiscard]] Result<schematic::Connectivity> schematicConnectivity(const std::vector<SchematicPage>& pages, const Environment& environment,
                                                                        const std::atomic<bool>* stop = nullptr);

    /// A Schematic's jobs, their results, and what they are made under.
    class SchematicJobs {
    public:
        /// Takes `other`'s results and inputs, but none of its running jobs or continuations.
        void copyFrom(const SchematicJobs& other);

        /// Moves finished results into their slots, makes a snapshot if one
        /// is needed (walking the hierarchy of `schematic`, at `revision`),
        /// and starts what is asked for and can start.
        void pump(const Schematic& schematic, std::uint64_t revision);

        /// See Schematic::setStandardInputs().
        void setInputs(const Environment& environment);

        /// Whether results made under these inputs are made under `environment`.
        [[nodiscard]] bool madeUnder(const Environment& environment) const;

        /// What results for the schematic at `revision` are tagged with.
        [[nodiscard]] JobTag tagOf(std::uint64_t revision) const noexcept { return {revision, _generation}; }

        JobEngine<schematic::JobKind> engine;
        /// The continuations given to Schematic::startJob() that are yet to be called.
        std::vector<Waiting<Schematic>> waiting;

    private:
        /// The inputs as given, with the owner's cache, for walking the hierarchy.
        std::shared_ptr<const Environment> _inputs;
        std::shared_ptr<const Project> _project;
        /// The documents of the hierarchy when last walked, by page.
        std::vector<const Schematic*> _documents;
        std::vector<std::string> _paths;
        /// Advanced whenever the inputs or the hierarchy's documents change.
        std::uint64_t _generation = 0;
    };

}  // namespace qicad::detail
