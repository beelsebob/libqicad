// Jobset records kept verbatim by lenient reading.  The conventions of
// jobset.hpp apply.
#pragma once

#include "kicad/common.hpp"

namespace kicad {

    /// A job or output record that lenient reading could not interpret (a job
    /// without an id, an output of an unknown type, ...), kept verbatim so that
    /// it can be written back unchanged.  Strict writing refuses it.
    struct KeptJobsetRecord {
        Json record;

        friend bool operator==(const KeptJobsetRecord&, const KeptJobsetRecord&) = default;
    };

}  // namespace kicad
