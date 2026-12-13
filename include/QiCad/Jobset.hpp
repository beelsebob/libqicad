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

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Jobset/Entries.hpp"
#include "QiCad/Jobset/Job.hpp"
#include "QiCad/Jobset/KeptRecord.hpp"
#include "QiCad/Jobset/Output.hpp"
#include "QiCad/Jobset/Versions.hpp"
#include "QiCad/Json.hpp"

namespace qicad {

    namespace jobset {

        /// The content of a Jobset: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// `meta.version`: the schema version read (or jobset::versions::current).
            std::int64_t version = jobset::versions::current;
            /// Unknown members of `meta`.
            Json metadataExtra = Json::object();
            std::vector<jobset::JobEntry> jobs;
            std::vector<jobset::OutputEntry> outputs;
            Json extra = Json::object();

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace jobset

    /// A `.kicad_jobset` document.
    class Jobset : public Document<Jobset, jobset::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Jobset(jobset::Content content) : Document(std::move(content)) {}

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
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// Unknown members of `meta`.
        [[nodiscard]] const Json& metadataExtra() const noexcept { return content().metadataExtra; }

        [[nodiscard]] const std::vector<jobset::JobEntry>& jobs() const noexcept { return content().jobs; }

        [[nodiscard]] const std::vector<jobset::OutputEntry>& outputs() const noexcept { return content().outputs; }

        [[nodiscard]] const Json& extra() const noexcept { return content().extra; }

        /// The interpreted job with this id (the first, if lenient reading kept
        /// duplicates), or nullptr.
        [[nodiscard]] const jobset::Job* findJob(const Uuid& id) const noexcept;

        /// The identifier of each element of `jobs`, by index.
        [[nodiscard]] const std::vector<ItemId>& jobIds() const { return idsOf(&jobset::Content::jobs); }

        [[nodiscard]] std::optional<std::size_t> indexOfJob(ItemId id) const { return indexIn(&jobset::Content::jobs, id); }

        [[nodiscard]] const jobset::JobEntry* findJob(ItemId id) const { return findIn(&jobset::Content::jobs, id); }

        /// The identifier of each element of `outputs`, by index.
        [[nodiscard]] const std::vector<ItemId>& outputIds() const { return idsOf(&jobset::Content::outputs); }

        [[nodiscard]] std::optional<std::size_t> indexOfOutput(ItemId id) const { return indexIn(&jobset::Content::outputs, id); }

        [[nodiscard]] const jobset::OutputEntry* findOutput(ItemId id) const { return findIn(&jobset::Content::outputs, id); }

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

        /// What becomes of the jobset written for `release`: the saved options
        /// of its jobs, checked even at the release's schema version, as a
        /// saved job option can be later than the baseline independently of it.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        friend bool operator==(const Jobset&, const Jobset&) = default;
    };

    /// Changes a Jobset within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Jobset> : public detail::MutableBase<Jobset> {
    public:
        using MutableBase::MutableBase;

        void setVersion(std::int64_t value) { set(&jobset::Content::version, std::move(value)); }

        void setMetadataExtra(Json value) { set(&jobset::Content::metadataExtra, std::move(value)); }

        void setJobs(std::vector<jobset::JobEntry> value) { set(&jobset::Content::jobs, std::move(value)); }

        void setOutputs(std::vector<jobset::OutputEntry> value) { set(&jobset::Content::outputs, std::move(value)); }

        void setExtra(Json value) { set(&jobset::Content::extra, std::move(value)); }

        /// Append to `jobs`, returning the new element's identifier.
        ItemId addJob(jobset::JobEntry value) { return add(&jobset::Content::jobs, std::move(value)); }

        /// Insert into `jobs` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertJob(std::size_t index, jobset::JobEntry value) { return insert(&jobset::Content::jobs, index, std::move(value)); }

        [[nodiscard]] Result<void> removeJob(ItemId id) { return remove(&jobset::Content::jobs, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceJob(ItemId id, jobset::JobEntry value) { return replace(&jobset::Content::jobs, id, std::move(value)); }

        /// Append to `outputs`, returning the new element's identifier.
        ItemId addOutput(jobset::OutputEntry value) { return add(&jobset::Content::outputs, std::move(value)); }

        /// Insert into `outputs` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertOutput(std::size_t index, jobset::OutputEntry value) {
            return insert(&jobset::Content::outputs, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeOutput(ItemId id) { return remove(&jobset::Content::outputs, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceOutput(ItemId id, jobset::OutputEntry value) { return replace(&jobset::Content::outputs, id, std::move(value)); }
    };

    using JobsetPtr = std::shared_ptr<Jobset>;

    /// The jobs dispatched to `output`, in execution order: every interpreted job
    /// in jobs order when `only` is empty, otherwise each listed id that names a
    /// job, in `only` order and repeated as often as it is listed.  Kept records
    /// are never selected.
    [[nodiscard]] std::vector<const jobset::Job*> selectedJobs(const Jobset& jobset, const jobset::Output& output);

}  // namespace qicad
