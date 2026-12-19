/// @file
/// The members of a design-block library directory.  The conventions of
/// DesignBlockLibrary.hpp apply.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlock/Reading.hpp"

namespace qicad::designBlockLibrary {

    /// A block directory of a library, as listed (not yet read).
    struct Member {
        /// The block name: the directory name without its suffix.
        std::string name;
        /// The block directory.
        std::filesystem::path path;
        /// Whether `NAME.kicad_sch`, `NAME.kicad_pcb` and `NAME.json` are
        /// regular files (or links to them).
        bool hasSchematic = false;
        bool hasBoard = false;     ///< Whether it has a board.
        bool hasMetadata = false;  ///< Whether it has a metadata file.

        /// Where its schematic is.
        [[nodiscard]] std::filesystem::path schematicPath() const;
        /// Where its board is.
        [[nodiscard]] std::filesystem::path boardPath() const;
        /// Where its metadata file is.
        [[nodiscard]] std::filesystem::path metadataPath() const;

        friend bool operator==(const Member&, const Member&) = default;
    };

    /// A block that was read.
    struct Item {
        std::string name;            ///< The design block's name.
        std::filesystem::path path;  ///< Its directory.
        /// Which payload and metadata files the directory holds (as regular
        /// files), whether or not they were read (or could be).
        bool hasSchematic = false;
        bool hasBoard = false;     ///< Whether it has a board.
        bool hasMetadata = false;  ///< Whether it has a metadata file.
        /// What was read.  A payload that was not asked for, or that could not
        /// be read, is absent; metadata that could not be read is the defaults.
        /// The block can be placed in an editor only when its payload is here.
        designBlock::Content block;
        /// What best-effort reading could not use.  Always empty after a strict
        /// read, which fails instead.
        std::vector<designBlock::Problem> problems;

        friend bool operator==(const Item&, const Item&) = default;
    };

    /// A block directory that could not be read at all (best-effort reading
    /// only): its name is not valid, or its directory cannot be listed.
    struct Failure {
        std::string name;            ///< The design block's name.
        std::filesystem::path path;  ///< Its directory.
        Error error;                 ///< Why it could not be read.

        friend bool operator==(const Failure&, const Failure&) = default;
    };

}  // namespace qicad::designBlockLibrary
