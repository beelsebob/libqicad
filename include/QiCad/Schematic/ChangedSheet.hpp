/// @file
/// A sheet's file as Schematic::annotate() or Schematic::renumberPages() has
/// changed it.  The conventions of Schematic.hpp apply.
#pragma once

#include <filesystem>
#include <memory>

namespace qicad {
    class Schematic;
}

namespace qicad::schematic {

    /// The file of a sheet changed, or of another top-level sheet: where it
    /// was read from, and its document as it now is.  Nothing has been written.
    struct ChangedSheet {
        std::filesystem::path path;                  ///< The file it was read from.
        std::shared_ptr<const Schematic> schematic;  ///< Its document as it now is.
    };

}  // namespace qicad::schematic
