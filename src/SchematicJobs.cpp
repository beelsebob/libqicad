/// @file
/// A Schematic's jobs: a snapshot of its hierarchy, and what is derived from it.
#include "Detail/SchematicJobs.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Continuations.hpp"
#include "Detail/EventLoop.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"

namespace qicad {

    namespace detail {

        namespace {

            /// Whether text would show the same under both, as far as can be
            /// told.  Resolvers cannot be compared, so they count as differing.
            bool sameEnvironment(const Environment& a, const Environment& b) {
                return a.textResolvers.empty() && b.textResolvers.empty() && a.fontPaths == b.fontPaths && a.useSystemFonts == b.useSystemFonts &&
                       a.stylesheet == b.stylesheet && a.textVariables == b.textVariables && a.projectPath == b.projectPath &&
                       a.schematicPath == b.schematicPath && a.variant == b.variant && a.textVariableDepth == b.textVariableDepth &&
                       a.expandEnvironmentVariables == b.expandEnvironmentVariables && a.environmentVariables == b.environmentVariables &&
                       a.useProcessEnvironment == b.useProcessEnvironment && a.schematicCache == b.schematicCache &&
                       a.symbolLibraries == b.symbolLibraries;
            }

            bool sameProject(const Project* a, const Project* b) { return a == b || (a && b && *a == *b); }

        }  // namespace

        void SchematicJobs::copyFrom(const SchematicJobs& other) {
            engine.copyResults(other.engine);
            _inputs = other._inputs;
            _project = other._project;
            _documents = other._documents;
            _paths = other._paths;
            _generation = other._generation;
        }

        void SchematicJobs::setInputs(const Environment& environment) {
            if (_inputs && sameEnvironment(*_inputs, environment) && sameProject(_project.get(), environment.project)) {
                return;
            }
            auto inputs = std::make_shared<Environment>(environment);
            _project = environment.project ? std::make_shared<const Project>(*environment.project) : nullptr;
            inputs->project = _project.get();
            _inputs = std::move(inputs);
            ++_generation;
        }

        bool SchematicJobs::madeUnder(const Environment& environment) const {
            return _inputs && sameEnvironment(*_inputs, environment) && sameProject(_project.get(), environment.project);
        }

        void SchematicJobs::pump(const Schematic& schematic, std::uint64_t revision) {
            if (!_inputs) {
                setInputs(Environment{});
            }
            // While something is asked for, the hierarchy is walked again, so
            // that a sheet read afresh makes the results stale.
            std::vector<SchematicPage> pages;
            const bool walking = engine.pending();
            Environment shown = *_inputs;
            shown.schematic = &schematic;
            if (walking) {
                pages = byPageNumber(schematicPages(schematic, shown));
                std::vector<const Schematic*> documents;
                std::vector<std::string> paths;
                for (const auto& page : pages) {
                    documents.push_back(page.sheet.schematic.get());
                    paths.push_back(page.sheet.path);
                }
                if (documents != _documents || paths != _paths) {
                    _documents = std::move(documents);
                    _paths = std::move(paths);
                    ++_generation;
                }
            }
            const JobTag now = tagOf(revision);
            engine.commit(now);
            if (engine.wantsFresh<schematic::JobKind::Snapshot>()) {
                engine.store<schematic::JobKind::Snapshot>(now, schematicSnapshot(schematic, pages, *_inputs, _project));
            }
            engine.startReady();
        }

        std::shared_ptr<SchematicSnapshot> schematicSnapshot(const Schematic& schematic, const std::vector<SchematicPage>& pages, const Environment& inputs,
                                                             std::shared_ptr<const Project> project) {
            auto snapshot = std::make_shared<SchematicSnapshot>();
            snapshot->root = std::make_shared<const Schematic>(schematic::Content(schematic.content()));
            snapshot->project = std::move(project);
            Environment environment = inputs;
            environment.project = snapshot->project.get();
            environment.schematicCache = SchematicCache::emptyLike(inputs.schematicCache);
            environment.schematic = snapshot->root.get();
            snapshot->environment = std::move(environment);
            // The pages again, this schematic this copy (and the sheet symbols
            // placed on it its own); the other documents are the inputs' cache's,
            // which never change, so the copy's cache starts with them.
            snapshot->pages = pages;
            const auto& ownItems = schematic.items();
            const auto& copiedItems = snapshot->root->items();
            for (auto& page : snapshot->pages) {
                if (page.sheet.schematic) {
                    snapshot->sheets.push_back(page.sheet.schematic);
                    if (page.sheet.filePath) {
                        snapshot->environment.schematicCache->set(*page.sheet.filePath, page.sheet.schematic);
                    }
                } else {
                    page.document = snapshot->root.get();
                }
                if (page.parent && !pages[*page.parent].sheet.schematic) {
                    for (std::size_t i = 0; i < ownItems.size(); ++i) {
                        if (qicad::getIf<schematic::SheetItem>(&ownItems[i]) == page.placing) {
                            page.placing = qicad::getIf<schematic::SheetItem>(&copiedItems[i]);
                            break;
                        }
                    }
                }
            }
            return snapshot;
        }

        Result<SchematicGraph> JobTraits<schematic::JobKind::Connectivity>::run(const JobRun<SchematicGraph>& job, const SchematicSnapshot& snapshot) {
            return schematicGraph(snapshot.pages, snapshot.environment, job.stop);
        }

        SchematicJobsHolder::SchematicJobsHolder() noexcept = default;

        SchematicJobsHolder::SchematicJobsHolder(const SchematicJobsHolder& other) {
            if (other._jobs) {
                _jobs = std::make_unique<SchematicJobs>();
                _jobs->copyFrom(*other._jobs);
            }
        }

        SchematicJobsHolder::SchematicJobsHolder(SchematicJobsHolder&& other) noexcept = default;
        SchematicJobsHolder& SchematicJobsHolder::operator=(SchematicJobsHolder&& other) noexcept = default;
        SchematicJobsHolder::~SchematicJobsHolder() = default;

        SchematicJobs& SchematicJobsHolder::ensure() {
            if (!_jobs) {
                _jobs = std::make_unique<SchematicJobs>();
            }
            return *_jobs;
        }

    }  // namespace detail

    void Schematic::setStandardInputs(const Environment& environment) { _jobs.ensure().setInputs(environment); }

    std::uint64_t Schematic::startJobOf(schematic::JobKind kind) {
        auto& jobs = _jobs.ensure();
        jobs.engine.want(kind);
        jobs.pump(*this, revision());
        return jobs.engine.id();
    }

    Result<bool> Schematic::jobFinished(schematic::JobKind kind, std::uint64_t jobs, bool wait) {
        auto* own = _jobs.get();
        if (!own || own->engine.id() != jobs) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the job is not one of this schematic's"});
        }
        for (;;) {
            own->engine.want(kind);
            own->pump(*this, revision());
            if (own->engine.isCurrent(kind)) {
                return true;
            }
            if (!wait) {
                return false;
            }
            own->engine.waitForFinished();
        }
    }

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
    void Schematic::whenFinished(std::function<std::function<void()>(Schematic&)> waiting) {
        auto& jobs = _jobs.ensure();
        jobs.waiting.push_back(std::move(waiting));
        const auto ask = [loop = detail::EventLoop::ofThisThread(), where = location()] {
            loop->post([where] {
                detail::callFinished(where, [](Schematic& document) -> auto& { return document._jobs.get()->waiting; });
            });
        };
        jobs.engine.setWakeHandler(ask);
        // The job may have finished already.
        ask();
    }
#endif

    template <schematic::JobKind Kind>
    schematic::JobOutcome<Kind> Schematic::jobOutcome() const {
        const auto& held = _jobs.get()->engine.slot<Kind>();
        if (held.error) {
            return std::unexpected(*held.error);
        }
        if constexpr (std::is_void_v<schematic::JobResult_t<Kind>>) {
            return {};
        } else if constexpr (Kind == schematic::JobKind::Connectivity) {
            // Shared with what holds it, and points into.
            return std::shared_ptr<const schematic::JobResult_t<Kind>>(held.value, &held.value->connectivity);
        } else {
            return held.value;
        }
    }

    template schematic::JobOutcome<schematic::JobKind::Snapshot> Schematic::jobOutcome<schematic::JobKind::Snapshot>() const;
    template schematic::JobOutcome<schematic::JobKind::Connectivity> Schematic::jobOutcome<schematic::JobKind::Connectivity>() const;
    template schematic::JobOutcome<schematic::JobKind::ElectricalRules> Schematic::jobOutcome<schematic::JobKind::ElectricalRules>() const;

    void Schematic::commitJobs() {
        if (auto* jobs = _jobs.get()) {
            jobs->pump(*this, revision());
        }
    }

    bool Schematic::jobsPending() const noexcept {
        const auto* jobs = _jobs.get();
        return jobs && jobs->engine.pending();
    }

    void Schematic::waitForJobs() {
        auto* jobs = _jobs.get();
        if (!jobs) {
            return;
        }
        for (;;) {
            jobs->pump(*this, revision());
            if (!jobs->engine.pending()) {
                return;
            }
            jobs->engine.waitForFinished();
        }
    }

    void Schematic::setJobsReadyHandler(std::function<void()> handler) { _jobs.ensure().engine.setReadyHandler(std::move(handler)); }

    bool Schematic::jobCurrent(schematic::JobKind kind) const noexcept {
        const auto* jobs = _jobs.get();
        return jobs && jobs->engine.tagOf(kind) == jobs->tagOf(revision());
    }

    std::optional<Error> Schematic::jobError(schematic::JobKind kind) const { return jobCurrent(kind) ? _jobs.get()->engine.errorOf(kind) : std::nullopt; }

    std::shared_ptr<const schematic::Connectivity> Schematic::connectivity() const noexcept {
        if (!jobCurrent(schematic::JobKind::Connectivity)) {
            return nullptr;
        }
        auto graph = _jobs.get()->engine.slot<schematic::JobKind::Connectivity>().value;
        if (!graph) {
            return nullptr;
        }
        const schematic::Connectivity* connectivity = &graph->connectivity;
        return std::shared_ptr<const schematic::Connectivity>(std::move(graph), connectivity);
    }

}  // namespace qicad
