// Data model of KiCad jobsets (`*.kicad_jobset`).
//
// A jobset is JSON configuration: an ordered list of jobs (checks, exports,
// comparisons and special operations) and an ordered list of destinations
// ("outputs") to which selected jobs write their results.  It holds no design
// data; a job runner supplies the project and design files at execution time.
//
// Job settings are opaque: schema version 1 defines the job envelope but no
// job type's settings, so this library keeps every settings object verbatim
// (never decoding, defaulting or type-checking it) and a jobset made by a
// newer KiCad build round-trips unchanged.  Nothing here executes jobs: a
// registered type name alone does not make a job runnable.  Unknown members
// of every other object, `meta` included, are kept in its `extra`, as in the
// project model.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/jobset/entries.hpp"
#include "kicad/jobset/job.hpp"
#include "kicad/jobset/keptRecord.hpp"
#include "kicad/jobset/output.hpp"
#include "kicad/jobset/versions.hpp"

namespace kicad {

    /// A `.kicad_jobset` document.
    class Jobset {
    public:
        /// A new, empty jobset at the current schema version.
        Jobset() = default;

        /// `meta.version`: the schema version read (or jobset::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// Unknown members of `meta`.
        [[nodiscard]] const Json& metadataExtra() const noexcept { return _metadataExtra; }

        [[nodiscard]] Json& metadataExtra() noexcept { return _metadataExtra; }

        void setMetadataExtra(Json value) { _metadataExtra = std::move(value); }

        [[nodiscard]] const std::vector<jobset::JobEntry>& jobs() const noexcept { return _jobs; }

        [[nodiscard]] std::vector<jobset::JobEntry>& jobs() noexcept { return _jobs; }

        void setJobs(std::vector<jobset::JobEntry> value) { _jobs = std::move(value); }

        [[nodiscard]] const std::vector<jobset::OutputEntry>& outputs() const noexcept { return _outputs; }

        [[nodiscard]] std::vector<jobset::OutputEntry>& outputs() noexcept { return _outputs; }

        void setOutputs(std::vector<jobset::OutputEntry> value) { _outputs = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        /// The interpreted job with this id (the first, if lenient reading kept
        /// duplicates), or nullptr.
        [[nodiscard]] const jobset::Job* findJob(const Uuid& id) const noexcept;

        friend bool operator==(const Jobset&, const Jobset&) = default;

    private:
        explicit Jobset(detail::Blank) {}

        std::int64_t _version = jobset::versions::current;
        Json _metadataExtra = Json::object();
        std::vector<jobset::JobEntry> _jobs;
        std::vector<jobset::OutputEntry> _outputs;
        Json _extra = Json::object();

        friend struct detail::DocumentAccess;
    };

    /// The jobs dispatched to `output`, in execution order: every interpreted job
    /// in jobs order when `only` is empty, otherwise each listed id that names a
    /// job, in `only` order and repeated as often as it is listed.  Kept records
    /// are never selected.
    [[nodiscard]] std::vector<const jobset::Job*> selectedJobs(const Jobset& jobset, const jobset::Output& output);

}  // namespace kicad
