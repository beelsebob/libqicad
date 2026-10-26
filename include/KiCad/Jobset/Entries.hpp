// The job and output entries of a jobset.  The conventions of Jobset.hpp apply.
#pragma once

#include <variant>

#include "KiCad/Jobset/Job.hpp"
#include "KiCad/Jobset/KeptRecord.hpp"
#include "KiCad/Jobset/Output.hpp"

namespace kicad::jobset {

    using JobEntry = std::variant<Job, KeptRecord>;
    using OutputEntry = std::variant<Output, KeptRecord>;

}  // namespace kicad::jobset
