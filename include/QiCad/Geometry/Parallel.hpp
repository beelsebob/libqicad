/// @file
/// Work the geometry spreads over the library's threads.
#pragma once

#include <cstddef>
#include <functional>

namespace qicad::geo {

    /// Calls `work` with each index below `count`, in no particular order, on
    /// this thread and on whichever of the library's threads are free,
    /// returning once every call has returned.  It may be called from within
    /// `work`, or from work the library is already doing on its threads.  The
    /// first exception thrown is rethrown here, once the calls begun have
    /// returned.
    void forEachIndex(std::size_t count, const std::function<void(std::size_t)>& work);

}  // namespace qicad::geo
