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
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Jobset/Entries.hpp"
#include "KiCad/Jobset/Job.hpp"
#include "KiCad/Jobset/KeptRecord.hpp"
#include "KiCad/Jobset/Output.hpp"
#include "KiCad/Jobset/Versions.hpp"

namespace kicad {

    /// A `.kicad_jobset` document.
    class Jobset {
    public:
        /// A new, empty jobset at the current schema version.
        Jobset() = default;

        /// Copying is explicit (`Jobset copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Jobset(const Jobset&) = default;
        Jobset(Jobset&&) noexcept = default;
        Jobset& operator=(const Jobset&) = delete;
        Jobset& operator=(Jobset&&) noexcept = default;
        ~Jobset() = default;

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

        // --- reading and writing --------------------------------------------------
        //
        // The text must be plain JSON (no comments).  `meta.version`
        // must be a positive integer; a version newer than jobset::versions::current
        // fails strictly and is read with a diagnostic in lenient mode.  Strict
        // reading also refuses a missing meta, jobs or outputs member, a job without
        // an id, type or object settings, an output without a type or object
        // settings, an output of a type other than "folder" or "archive", an `only`
        // that is not an array of strings, a settings output_path or archive format
        // that is present but not a string, and a job or output id used twice
        // (DuplicateEntry).  It accepts a missing `only` (empty), output path and
        // archive format ("zip"), non-canonical and empty ids and types, and `only`
        // entries naming no job.  Job settings are never inspected.  Lenient reading
        // keeps an uninterpretable job or output record verbatim (jobset::KeptRecord),
        // with a diagnostic.  An output without an id (older development files) is
        // given a fresh one in both modes.
        //
        // Writing produces meta.version jobset::versions::current, every job and
        // output in model order with id, type, description (empty when none) and
        // settings, and each output's `only`; job settings and kept records are
        // written verbatim.  Strict writing refuses what strict reading refuses, a job
        // or output id that is not canonical (isCanonicalUuid; never re-spelled), an
        // empty job type, a missing or empty output path, a format on a folder, and a
        // job id listed twice in one output's `only`.  A jobset read from (or a file
        // declaring) a newer version is refused unless options allow the downgrade.

        [[nodiscard]] static Result<Jobset> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Jobset>> parse(std::string_view text, const ReadOptions& options);
        [[nodiscard]] static Result<ReadResult<Jobset>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_jobset".
        [[nodiscard]] static Result<Jobset> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Jobset>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_jobset".  An existing
        /// file declaring a newer schema version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this jobset.
        [[nodiscard]] std::vector<Error> validate() const;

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

    using JobsetPtr = std::shared_ptr<Jobset>;

    /// The jobs dispatched to `output`, in execution order: every interpreted job
    /// in jobs order when `only` is empty, otherwise each listed id that names a
    /// job, in `only` order and repeated as often as it is listed.  Kept records
    /// are never selected.
    [[nodiscard]] std::vector<const jobset::Job*> selectedJobs(const Jobset& jobset, const jobset::Output& output);

}  // namespace kicad
