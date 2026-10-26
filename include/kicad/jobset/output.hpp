// Jobset outputs: the destinations jobs write to.  The conventions of
// jobset.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "kicad/common.hpp"

namespace kicad {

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

    /// A new output of `type` with a fresh canonical id, selecting every job (an
    /// archive with format "zip").
    [[nodiscard]] JobsetOutput make_jobset_output(JobsetOutputType type, std::string output_path);

}  // namespace kicad
