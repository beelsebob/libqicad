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
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/jobset/job.hpp"
#include "kicad/jobset/kept_record.hpp"
#include "kicad/jobset/output.hpp"
#include "kicad/jobset/versions.hpp"

namespace kicad {

    using JobsetJobEntry = std::variant<Job, KeptJobsetRecord>;
    using JobsetOutputEntry = std::variant<JobsetOutput, KeptJobsetRecord>;

    /// A `.kicad_jobset` document.
    struct Jobset {
        /// `meta.version`: the schema version read (or jobset_versions::current).
        std::int64_t version = jobset_versions::current;
        /// Unknown members of `meta`.
        Json meta_extra = Json::object();
        std::vector<JobsetJobEntry> jobs;
        std::vector<JobsetOutputEntry> outputs;
        Json extra = Json::object();

        /// A new, empty jobset at the current schema version.
        [[nodiscard]] static Jobset make_new() { return Jobset{}; }

        /// The interpreted job with this id (the first, if lenient reading kept
        /// duplicates), or nullptr.
        [[nodiscard]] const Job* find_job(const Uuid& id) const noexcept;

        friend bool operator==(const Jobset&, const Jobset&) = default;
    };

    /// The jobs dispatched to `output`, in execution order: every interpreted job
    /// in jobs order when `only` is empty, otherwise each listed id that names a
    /// job, in `only` order and repeated as often as it is listed.  Kept records
    /// are never selected.
    [[nodiscard]] std::vector<const Job*> selected_jobs(const Jobset& jobset, const JobsetOutput& output);

}  // namespace kicad
