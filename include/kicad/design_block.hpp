// Data model of KiCad design blocks (`NAME.kicad_block` directories) and of
// the design-block libraries that hold them (conventionally
// `LIBRARY.kicad_blocks`).
//
// A design block is a directory, not a document.  For a block named NAME it
// holds an optional schematic payload `NAME.kicad_sch`, an optional board
// payload `NAME.kicad_pcb` and optional JSON metadata `NAME.json`.  The
// presence of a payload file is what advertises that payload: there is no
// metadata switch.  Only a regular file (or a link to one) is present; a
// dangling link is absent, and anything else at one of those names (a
// directory, say) is an error.  Payloads are ordinary schematic and board documents,
// read and written exactly as standalone files; the container never rewrites
// them.  Other entries in a block directory are not part of the block: they
// are never read, and are left alone when the block is written.
//
// A library is a directory whose immediate child directories (or links to
// them) named `NAME.kicad_block`, with exactly that suffix, are its blocks.
// Only those children are looked at: nothing is searched recursively.  The
// block name is the directory name with the final suffix removed once, and is
// compared exactly, byte for byte, with no case folding or Unicode
// normalization, so two entries never share a name.  Names that differ only
// in case or normalization are distinct blocks, with a portability warning.
// The library-table nickname is not stored anywhere in the library.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/board.hpp"
#include "kicad/common.hpp"
#include "kicad/schematic.hpp"

namespace kicad {

    /// The suffix of a design-block directory.
    inline constexpr std::string_view design_block_suffix = ".kicad_block";

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view design_block_library_suffix = ".kicad_blocks";

    /// Whether `name` is a valid design-block name: a nonempty KiCad library-item
    /// name, i.e. one containing none of `<`, `>`, `"`, backslash, colon, tab,
    /// line feed or carriage return.  This is the rule reading applies.
    [[nodiscard]] bool is_valid_design_block_name(std::string_view name) noexcept;

    /// Whether `name` may be written as a block, i.e. is a portable directory
    /// name: a valid name (is_valid_design_block_name) that is also valid UTF-8,
    /// contains no `/`, `?`, `*`, `|`, C0 control character or DEL, does not end
    /// in a dot or space, and whose part before the first dot is not a Windows
    /// reserved name (`CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`, `LPT1`-`LPT9`, in
    /// any case).  Existing blocks are read whatever their names.
    [[nodiscard]] bool is_writable_design_block_name(std::string_view name) noexcept;

    /// Whether two block names are the same, or differ only in case or Unicode
    /// normalization (full case folding and canonical equivalence, per Unicode
    /// 16.0), and so may denote one directory on some host filesystems.  Names
    /// that are not valid UTF-8 collide only with themselves.  Blocks are always
    /// identified byte for byte: this is for portability warnings.
    [[nodiscard]] bool design_block_names_collide(std::string_view a, std::string_view b);

    /// One entry of the metadata `fields` mapping.
    struct DesignBlockField {
        std::string name;
        std::string value;

        friend bool operator==(const DesignBlockField&, const DesignBlockField&) = default;
    };

    /// The contents of `NAME.json`.  A missing file reads as the defaults: empty
    /// description, keywords and fields.
    struct DesignBlockMetadata {
        /// Shown in the design-block chooser.
        std::string description;
        /// Search keywords.
        std::string keywords;
        /// The `fields` mapping, in file order (which is meaningful, and kept).
        /// Names are unique.  These are chooser and placement metadata, not
        /// schematic symbol fields or board properties.
        std::vector<DesignBlockField> fields;
        /// Members this library does not interpret, kept in file order and written
        /// back after the known members.  Lenient reading also keeps a wrongly
        /// typed known member here, verbatim; it is written in place of the typed
        /// member while that is still at its default, and strict writing refuses
        /// it, until the typed member is set or the kept one is erased.
        OrderedJson extra = OrderedJson::object();

        /// The value of the field named exactly `name`, or nullptr.
        [[nodiscard]] const std::string* field(std::string_view name) const;

        friend bool operator==(const DesignBlockMetadata&, const DesignBlockMetadata&) = default;
    };

    /// A design block's contents.  Its name is not stored in it: it is the name of
    /// the directory it is read from or written to.
    struct DesignBlock {
        DesignBlockMetadata metadata;
        /// `NAME.kicad_sch`: present when the block offers a schematic.
        std::optional<Schematic> schematic;
        /// `NAME.kicad_pcb`: present when the block offers a board.
        std::optional<Board> board;

        friend bool operator==(const DesignBlock&, const DesignBlock&) = default;
    };

    /// The part of a design block a problem concerns.
    enum class DesignBlockPart {
        Directory,  ///< The block directory itself: it offers no payload, so it cannot be placed.
        Metadata,   ///< `NAME.json`.
        Schematic,  ///< `NAME.kicad_sch`.
        Board,      ///< `NAME.kicad_pcb`.
    };

    [[nodiscard]] std::string_view to_string(DesignBlockPart part) noexcept;

    /// Something best-effort reading could not use.  The message names the file.
    struct DesignBlockProblem {
        DesignBlockPart part{};
        Error error;

        friend bool operator==(const DesignBlockProblem&, const DesignBlockProblem&) = default;
    };

    /// Which payloads to read.  Metadata is always read, and the presence of every
    /// payload file is always reported.
    struct DesignBlockParts {
        bool schematic = true;
        bool board = true;
    };

    /// A block directory of a library, as listed (not yet read).
    struct DesignBlockMember {
        /// The block name: the directory name without its suffix.
        std::string name;
        /// The block directory.
        std::filesystem::path path;
        /// Whether `NAME.kicad_sch`, `NAME.kicad_pcb` and `NAME.json` are
        /// regular files (or links to them).
        bool has_schematic = false;
        bool has_board = false;
        bool has_metadata = false;

        [[nodiscard]] std::filesystem::path schematic_path() const;
        [[nodiscard]] std::filesystem::path board_path() const;
        [[nodiscard]] std::filesystem::path metadata_path() const;

        friend bool operator==(const DesignBlockMember&, const DesignBlockMember&) = default;
    };

    /// A block that was read.
    struct DesignBlockItem {
        std::string name;
        std::filesystem::path path;
        /// Which payload and metadata files the directory holds (as regular
        /// files), whether or not they were read (or could be).
        bool has_schematic = false;
        bool has_board = false;
        bool has_metadata = false;
        /// What was read.  A payload that was not asked for, or that could not
        /// be read, is absent; metadata that could not be read is the defaults.
        /// The block can be placed in an editor only when its payload is here.
        DesignBlock block;
        /// What best-effort reading could not use.  Always empty after a strict
        /// read, which fails instead.
        std::vector<DesignBlockProblem> problems;

        friend bool operator==(const DesignBlockItem&, const DesignBlockItem&) = default;
    };

    /// A block directory that could not be read at all (best-effort reading
    /// only): its name is not valid, or its directory cannot be listed.
    struct DesignBlockLibraryFailure {
        std::string name;
        std::filesystem::path path;
        Error error;

        friend bool operator==(const DesignBlockLibraryFailure&, const DesignBlockLibraryFailure&) = default;
    };

    /// The contents of a design-block library directory when it was read.
    struct DesignBlockLibrary {
        /// Blocks sorted by name (byte order).  The directory has no order of its
        /// own.
        std::vector<DesignBlockItem> items;
        /// Block directories that could not be read, sorted by name.  Always
        /// empty after a strict read, which fails instead.
        std::vector<DesignBlockLibraryFailure> failures;
        /// One DuplicateEntry warning for every group of block names (failures
        /// included) that differ only in case or Unicode normalization: distinct
        /// blocks that cannot coexist on some host filesystems.  Reported by
        /// strict reading too.
        std::vector<Error> portability_warnings;

        /// The block with exactly this name, or nullptr.
        [[nodiscard]] const DesignBlockItem* find(std::string_view name) const;
        [[nodiscard]] DesignBlockItem* find(std::string_view name);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;
    };

}  // namespace kicad
