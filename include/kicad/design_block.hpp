// Data model of KiCad design blocks (`NAME.kicad_block` directories).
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
#pragma once

#include <optional>
#include <string_view>

#include "kicad/board.hpp"
#include "kicad/design_block/metadata.hpp"
#include "kicad/design_block/reading.hpp"
#include "kicad/schematic.hpp"

namespace kicad {

    /// The suffix of a design-block directory.
    inline constexpr std::string_view design_block_suffix = ".kicad_block";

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

    /// A design block's contents.  Its name is not stored in it: it is the name of
    /// the directory it is read from or written to.
    struct DesignBlock {
        design_block::Metadata metadata;
        /// `NAME.kicad_sch`: present when the block offers a schematic.
        std::optional<Schematic> schematic;
        /// `NAME.kicad_pcb`: present when the block offers a board.
        std::optional<Board> board;

        friend bool operator==(const DesignBlock&, const DesignBlock&) = default;
    };

}  // namespace kicad
