// The job and output entries of a jobset.  The conventions of Jobset.hpp apply.
#pragma once

#include <variant>

#include "kicad/jobset/Job.hpp"
#include "kicad/jobset/KeptRecord.hpp"
#include "kicad/jobset/Output.hpp"

namespace kicad::jobset {

    using JobEntry = std::variant<Job, KeptRecord>;
    using OutputEntry = std::variant<Output, KeptRecord>;

}  // namespace kicad::jobset
