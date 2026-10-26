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
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    /// The schema version written by this library.
    namespace jobset_versions {
        inline constexpr std::int64_t current = 1;
    }  // namespace jobset_versions

    /// The job type strings registered by the documented KiCad build, in the
    /// order the specification lists them.
    [[nodiscard]] std::span<const std::string_view> registered_job_types() noexcept;

    /// Whether `type` is one of registered_job_types() (exact, case-sensitive).
    /// Registration identifies a job KiCad offers; it does not define the job's
    /// settings, so it is not enough to execute it.  No meaning may be inferred
    /// from a prefix such as `pcb_` or `sch_`.
    [[nodiscard]] bool is_registered_job_type(std::string_view type) noexcept;

    /// Whether `type` is registered as deprecated (the HPGL exports), which
    /// remain compatible input.
    [[nodiscard]] bool is_deprecated_job_type(std::string_view type) noexcept;

    /// One `jobs[]` record.
    struct Job {
        Uuid id;           ///< Unique among the jobs; outputs select jobs by it.
        std::string type;  ///< Exact, case-sensitive type string; nonempty when written.
        /// Presentation text; empty means the type's default description.  Absent
        /// and empty are equivalent; the writer always writes it.
        std::string description;
        /// The type's settings object, kept verbatim (always an object).  KiCad
        /// conventionally writes `description` (normally empty) and either
        /// `output_filename` or `output_dir`; they are not required.
        Json settings = Json::object();
        Json extra = Json::object();

        /// Whether the type is one of registered_job_types().
        [[nodiscard]] bool is_registered() const noexcept { return is_registered_job_type(type); }

        friend bool operator==(const Job&, const Job&) = default;
    };

    enum class JobsetOutputType {
        Folder,   ///< "folder": copy each selected job's output tree into output_path.
        Archive,  ///< "archive": package each selected job's output tree into a ZIP archive.
    };

    [[nodiscard]] std::string_view to_string(JobsetOutputType type) noexcept;

    /// One `outputs[]` record of a known type.
    struct JobsetOutput {
        Uuid id;  ///< Unique among the outputs.
        /// The record had no id (older development files) and `id` was allocated
        /// on reading.  The allocated id is what the writer emits.
        bool id_allocated = false;
        JobsetOutputType type = JobsetOutputType::Folder;
        /// Job ids to run, in order; absent on reading means empty.  Empty selects
        /// every job in jobs order.  An id of no job is a dangling selection: kept
        /// and written, but skipped when selecting.  A repeated id repeats the job
        /// (accepted on reading, refused by strict writing).
        UuidList only;
        /// Display text; empty means the type's default label.  Absent and empty
        /// are equivalent; the writer always writes it.
        std::string description;
        /// `settings.output_path`: the destination directory or archive, with
        /// project variables unexpanded.  Strict writing refuses it absent or empty.
        std::optional<std::string> output_path;
        /// `settings.format` of an archive, as read; absent means "zip", which is
        /// the only format KiCad currently produces.  Any string is kept.  An
        /// archive member only: strict writing refuses it on a folder.
        std::optional<std::string> format;

        /// The archive format in effect: `format`, or "zip" when absent.
        [[nodiscard]] std::string archive_format() const { return format.value_or("zip"); }

        /// Unknown members of `settings`.
        Json settings_extra = Json::object();
        Json extra = Json::object();

        friend bool operator==(const JobsetOutput&, const JobsetOutput&) = default;
    };

    /// A job or output record that lenient reading could not interpret (a job
    /// without an id, an output of an unknown type, ...), kept verbatim so that
    /// it can be written back unchanged.  Strict writing refuses it.
    struct KeptJobsetRecord {
        Json record;

        friend bool operator==(const KeptJobsetRecord&, const KeptJobsetRecord&) = default;
    };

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

    /// A new job of `type` with a fresh canonical id, no description, and
    /// settings holding only an empty `description`.
    [[nodiscard]] Job make_job(std::string type);

    /// A new output of `type` with a fresh canonical id, selecting every job (an
    /// archive with format "zip").
    [[nodiscard]] JobsetOutput make_jobset_output(JobsetOutputType type, std::string output_path);

    /// The jobs dispatched to `output`, in execution order: every interpreted job
    /// in jobs order when `only` is empty, otherwise each listed id that names a
    /// job, in `only` order and repeated as often as it is listed.  Kept records
    /// are never selected.
    [[nodiscard]] std::vector<const Job*> selected_jobs(const Jobset& jobset, const JobsetOutput& output);

}  // namespace kicad
