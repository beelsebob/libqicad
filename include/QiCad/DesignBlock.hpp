/// @file
/// Data model of KiCad design blocks (`NAME.kicad_block` directories).
///
/// A design block is a directory, not a document.  For a block named NAME it
/// holds an optional schematic payload `NAME.kicad_sch`, an optional board
/// payload `NAME.kicad_pcb` and optional JSON metadata `NAME.json`.  The
/// presence of a payload file is what advertises that payload: there is no
/// metadata switch.  Only a regular file (or a link to one) is present; a
/// dangling link is absent, and anything else at one of those names (a
/// directory, say) is an error.  Payloads are ordinary schematic and board documents,
/// read and written exactly as standalone files; the container never rewrites
/// them.  Other entries in a block directory are not part of the block: they
/// are never read, and are left alone when the block is written.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DesignBlock/Metadata.hpp"
#include "QiCad/DesignBlock/Reading.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Schematic.hpp"

namespace qicad {

    namespace designBlockLibrary {
        struct Item;
    }  // namespace designBlockLibrary

    /// The suffix of a design-block directory.
    inline constexpr std::string_view designBlockSuffix = ".kicad_block";

    /// Whether `name` is a valid design-block name: a nonempty KiCad library-item
    /// name, i.e. one containing none of `<`, `>`, `"`, backslash, colon, tab,
    /// line feed or carriage return.  This is the rule reading applies.
    [[nodiscard]] bool isValidDesignBlockName(std::string_view name) noexcept;

    /// Whether `name` may be written as a block, i.e. is a portable directory
    /// name: a valid name (isValidDesignBlockName) that is also valid UTF-8,
    /// contains no `/`, `?`, `*`, `|`, C0 control character or DEL, does not end
    /// in a dot or space, and whose part before the first dot is not a Windows
    /// reserved name (`CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`, `LPT1`-`LPT9`, in
    /// any case).  Existing blocks are read whatever their names.
    [[nodiscard]] bool isWritableDesignBlockName(std::string_view name) noexcept;

    /// Whether two block names are the same, or differ only in case or Unicode
    /// normalization (full case folding and canonical equivalence, per Unicode
    /// 16.0), and so may denote one directory on some host filesystems.  Names
    /// that are not valid UTF-8 collide only with themselves.  Blocks are always
    /// identified byte for byte: this is for portability warnings.
    [[nodiscard]] bool designBlockNamesCollide(std::string_view a, std::string_view b);

    namespace designBlock {

        /// The content of a DesignBlock: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            designBlock::Metadata metadata;  ///< What its metadata file says of it.
            /// `NAME.kicad_sch`: present when the block offers a schematic.
            std::optional<schematic::Content> schematic;
            /// `NAME.kicad_pcb`: present when the block offers a board.
            std::optional<board::Content> board;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace designBlock

    /// A design block's contents.  Its name is not stored in it: it is the name of
    /// the directory it is read from or written to.
    class DesignBlock : public Document<DesignBlock, designBlock::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit DesignBlock(designBlock::Content content) : Document(std::move(content)) {}

        DesignBlock() = default;

        /// Copying is explicit (`DesignBlock copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit DesignBlock(const DesignBlock&) = default;
        DesignBlock(DesignBlock&&) noexcept = default;
        DesignBlock& operator=(const DesignBlock&) = delete;
        DesignBlock& operator=(DesignBlock&&) noexcept = default;
        ~DesignBlock() = default;

        /// See designBlock::Content::metadata.
        [[nodiscard]] const designBlock::Metadata& metadata() const noexcept { return content().metadata; }

        /// `NAME.kicad_sch`: present when the block offers a schematic.
        [[nodiscard]] const std::optional<schematic::Content>& schematic() const noexcept { return content().schematic; }

        /// `NAME.kicad_pcb`: present when the block offers a board.
        [[nodiscard]] const std::optional<board::Content>& board() const noexcept { return content().board; }

        /// @name Reading and writing
        ///
        /// Payloads are read and written exactly as standalone
        /// .kicad_sch and .kicad_pcb files (ReadOptions and WriteOptions apply to them
        /// as there).
        ///
        /// Metadata (`NAME.json`) is a UTF-8 JSON object, without comments.  Strict
        /// reading refuses text that is not JSON, a root that is not an object,
        /// duplicate member names, a `description` or `keywords` that is not a
        /// string, and a `fields` that is not an object of strings.  Lenient reading
        /// reports each of those it can read past: for a duplicate member name the
        /// last value is used, a wrongly typed `description`, `keywords` or `fields`
        /// is kept verbatim in `extra`, and a field whose value is not a string is
        /// dropped.  Writing
        /// always produces `description`, `keywords` and `fields` (in order), then the
        /// kept members; strict writing refuses what strict reading refuses, and both
        /// modes refuse two fields with the same name (DuplicateEntry).
        ///
        /// Reading a block strictly fails on an invalid name, anything other than a
        /// regular file at a payload or metadata name, a block with neither payload,
        /// unreadable metadata, and any payload it is asked to read that cannot be
        /// read.  Best-effort (lenient) reading records each of those in
        /// designBlockLibrary::Item::problems instead and keeps what could be read; the
        /// diagnostics hold those of the parts that were read, each naming its file.
        /// @{

        /// Every problem strict writing would report for this block: its metadata,
        /// its payloads, and a block with neither payload.
        [[nodiscard]] std::vector<Error> validate() const;

        /// Read the block directory `blockDirectory`, whose name must end in
        /// ".kicad_block" (ErrorCode::InvalidFileName otherwise).  The block name
        /// comes from the directory name.
        [[nodiscard]] static Result<designBlockLibrary::Item> read(const std::filesystem::path& blockDirectory);
        /// As read(), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<designBlockLibrary::Item>> read(const std::filesystem::path& blockDirectory, const ReadOptions& options,
                                                                               designBlock::Parts parts = {});

        /// Write a block as `directory/name.kicad_block`, canonically: each present
        /// payload as `name.kicad_sch` / `name.kicad_pcb` and always `name.json`.  The
        /// library directory must exist, and `name` must be writable
        /// (isWritableDesignBlockName; ErrorCode::InvalidFileName otherwise).
        /// Strict writing refuses a block with neither payload, and everything is
        /// validated before anything is written.
        ///
        /// A new block is written into a staging directory beside it and renamed
        /// into place, so it appears complete or not at all.  An existing block is
        /// updated file by file, each file replaced atomically, and a payload file
        /// the new block does not have is removed; any other entry in the block
        /// directory is left alone.  As for Schematic::write and Board::write, an
        /// existing payload declaring a newer format version is not overwritten (or
        /// removed) unless options allow the downgrade; that is checked before
        /// anything is changed.  When the host filesystem resolves the new directory
        /// name to another block's directory (a case-insensitive one and a name
        /// differing only by case), writing fails with ErrorCode::DuplicateEntry.
        [[nodiscard]] Result<void> writeToLibrary(const std::filesystem::path& directory, std::string_view name, const WriteOptions& options = {}) const;

        friend bool operator==(const DesignBlock&, const DesignBlock&) = default;
        /// @}
    };

    /// Changes a DesignBlock within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<DesignBlock> : public detail::MutableBase<DesignBlock> {
    public:
        using MutableBase::MutableBase;

        /// Set designBlock::Content::metadata.
        void setMetadata(designBlock::Metadata value) { set(&designBlock::Content::metadata, std::move(value)); }

        /// Set designBlock::Content::schematic.
        void setSchematic(std::optional<schematic::Content> value) { set(&designBlock::Content::schematic, std::move(value)); }

        /// Set designBlock::Content::board.
        void setBoard(std::optional<board::Content> value) { set(&designBlock::Content::board, std::move(value)); }
    };

    /// A shared DesignBlock.
    using DesignBlockPtr = std::shared_ptr<DesignBlock>;

}  // namespace qicad
