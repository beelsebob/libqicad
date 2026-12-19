/// @file
/// Which KiCad's checks of symbols and footprints to apply (see
/// SymbolChecker.hpp and FootprintChecker.hpp).
#pragma once

namespace qicad {

    /// The KiCad whose Symbol or Footprint Checker to check as, where the two
    /// differ.  (KiCadRelease names only the releases this library writes files
    /// for, which do not include 11.)
    enum class CheckerRelease {
        KiCad10,  ///< KiCad 10's.
        KiCad11,  ///< KiCad 11's.
    };

}  // namespace qicad
