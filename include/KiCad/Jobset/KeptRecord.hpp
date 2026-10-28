// Jobset records kept verbatim by lenient reading.  The conventions of
// Jobset.hpp apply.
#pragma once

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"

namespace kicad::jobset {

    /// A job or output record that lenient reading could not interpret (a job
    /// without an id, an output of an unknown type, ...), kept verbatim so that
    /// it can be written back unchanged.  Strict writing refuses it.
    struct KeptRecord {
        Json record;

        friend bool operator==(const KeptRecord&, const KeptRecord&) = default;
    };

}  // namespace kicad::jobset
