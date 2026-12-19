/// @file
/// Jobset records kept verbatim by lenient reading.  The conventions of
/// Jobset.hpp apply.
#pragma once

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::jobset {

    /// A job or output record that lenient reading could not interpret (a job
    /// without an id, an output of an unknown type, ...), kept verbatim so that
    /// it can be written back unchanged.  Strict writing refuses it.
    struct KeptRecord {
        Json record;  ///< The record, as read.

        friend bool operator==(const KeptRecord&, const KeptRecord&) = default;
    };

}  // namespace qicad::jobset
