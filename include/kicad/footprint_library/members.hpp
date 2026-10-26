// The members of a footprint library directory.  The conventions of
// footprint_library.hpp apply.
#pragma once

#include <filesystem>
#include <string>

#include "kicad/common.hpp"
#include "kicad/footprint_file.hpp"

namespace kicad {

    /// A member file of a footprint library, as listed (not yet read).
    struct FootprintLibraryMember {
        /// The item name: the file-name stem.
        std::string name;
        std::filesystem::path path;

        friend bool operator==(const FootprintLibraryMember&, const FootprintLibraryMember&) = default;
    };

    /// A member that was read.
    struct FootprintLibraryItem {
        /// The item name: the file-name stem.  `file.footprint.lib_id` keeps the
        /// name written in the record, which may differ; this one is the item's
        /// identity, and the one written when the item is saved.
        std::string name;
        std::filesystem::path path;
        FootprintFile file;

        friend bool operator==(const FootprintLibraryItem&, const FootprintLibraryItem&) = default;
    };

    /// A member that could not be read (best-effort reading only).  It provides
    /// no item: no other footprint stands in for it.
    struct FootprintLibraryFailure {
        std::string name;
        std::filesystem::path path;
        Error error;

        friend bool operator==(const FootprintLibraryFailure&, const FootprintLibraryFailure&) = default;
    };

}  // namespace kicad
