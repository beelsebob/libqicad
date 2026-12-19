/// @file
/// The job and output entries of a jobset.  The conventions of Jobset.hpp apply.
#pragma once

#include <variant>

#include "QiCad/Jobset/Job.hpp"
#include "QiCad/Jobset/KeptRecord.hpp"
#include "QiCad/Jobset/Output.hpp"

namespace qicad::jobset {

    /// A job, or a record kept as it was read.
    using JobEntry = std::variant<Job, KeptRecord>;
    /// An output, or a record kept as it was read.
    using OutputEntry = std::variant<Output, KeptRecord>;

}  // namespace qicad::jobset
