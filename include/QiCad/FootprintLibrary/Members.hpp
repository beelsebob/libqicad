// The members of a footprint library directory.  The conventions of
// FootprintLibrary.hpp apply.
#pragma once

#include <filesystem>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"

namespace qicad::footprintLibrary {

    /// A member file of a footprint library, as listed (not yet read).
    struct Member {
        /// The item name: the file-name stem.
        std::string name;
        std::filesystem::path path;

        friend bool operator==(const Member&, const Member&) = default;
    };

    /// A member that was read.
    struct Item {
        /// The item name: the file-name stem.  `file.libraryId()` keeps the
        /// name written in the record, which may differ; this one is the item's
        /// identity, and the one written when the item is saved.
        std::string name;
        std::filesystem::path path;
        board::FootprintContent file;

        friend bool operator==(const Item&, const Item&) = default;
    };

    /// A member that could not be read (best-effort reading only).  It provides
    /// no item: no other footprint stands in for it.
    struct Failure {
        std::string name;
        std::filesystem::path path;
        Error error;

        friend bool operator==(const Failure&, const Failure&) = default;
    };

}  // namespace qicad::footprintLibrary
