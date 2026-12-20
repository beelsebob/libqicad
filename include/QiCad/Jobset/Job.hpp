/// @file
/// Jobset jobs and the registered job types.  The conventions of Jobset.hpp
/// apply.
#pragma once

#include <span>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::jobset {

    /// The job type strings registered by the documented KiCad build, in the
    /// order the specification lists them.  The comparison and Gerber inspection
    /// jobs earlier builds registered (`pcb_diff`, `gerber_info` and the like) are
    /// not among them: their records are kept, but run nothing.
    [[nodiscard]] std::span<const std::string_view> registeredJobTypes() noexcept;

    /// Whether `type` is one of registeredJobTypes() (exact, case-sensitive).
    /// Registration identifies a job KiCad offers; it does not define the job's
    /// settings, so it is not enough to execute it.  No meaning may be inferred
    /// from a prefix such as `pcb_` or `sch_`.
    [[nodiscard]] bool isRegisteredJobType(std::string_view type) noexcept;

    /// Whether `type` is registered as deprecated (the HPGL exports), which
    /// remain compatible input.
    [[nodiscard]] bool isDeprecatedJobType(std::string_view type) noexcept;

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
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        /// Whether the type is one of registeredJobTypes().
        [[nodiscard]] bool isRegistered() const noexcept { return isRegisteredJobType(type); }

        friend bool operator==(const Job&, const Job&) = default;
    };

    /// A new job of `type` with a fresh canonical id, no description, and
    /// settings holding only an empty `description`.
    [[nodiscard]] Job makeJob(std::string type);

}  // namespace qicad::jobset
