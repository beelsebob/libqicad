// The job and output entries of a jobset.  The conventions of jobset.hpp apply.
#pragma once

#include <variant>

#include "kicad/jobset/job.hpp"
#include "kicad/jobset/kept_record.hpp"
#include "kicad/jobset/output.hpp"

namespace kicad::jobset {

    using JobEntry = std::variant<Job, KeptRecord>;
    using OutputEntry = std::variant<Output, KeptRecord>;

}  // namespace kicad::jobset
