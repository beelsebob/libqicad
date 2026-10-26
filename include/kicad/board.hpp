// Data model of the KiCad board file (`*.kicad_pcb`).
//
// Conventions:
//  * Typed members are bound for the forms the format specification gives a
//    concrete layout for.  Everything else is kept as Unrecognized forms, and
//    comment lines as Comments (see unrecognized.hpp), so a read/write cycle
//    does not lose data:
//      - `Board::items` and `Footprint::items` keep every child in its
//        original order; children this library does not type are kept in
//        place.
//      - Other objects keep unrecognised children (and comments) in `extra`,
//        in their original relative order; they are written after the typed
//        members.
//  * A member the file may omit is a std::optional, except a list: an absent
//    list and an empty one mean the same, so a list member is a plain vector,
//    empty when the file has none, and an empty list is not written.
//  * Lengths are millimetres, angles degrees.  Booleans are written in the
//    normalized `(name yes)` / `(name no)` form; legacy presence-only forms
//    are accepted on read where the specification allows them.
//  * Boards are always written in the current format (board::versions::current).
//    Older boards are converted while they are read, so the model holds
//    version-independent data: legacy arcs become start/mid/end arcs, legacy
//    code-only net references are resolved to names, legacy spellings
//    (`page`, `module`, group `id`) are renamed, and footprint children are
//    held in the footprint's own frame, with `at` placement read as a
//    `transform`.  The writer emits the current format's `at` placement and
//    maps children back to its frame; a footprint that cannot be mapped (a
//    non-unit scale, or contents whose legacy frame is unspecified) makes
//    writing fail with ErrorCode::ConversionRefused.  Legacy children that
//    cannot be read into the footprint's frame are kept as read, under the
//    placement recorded in board::FootprintInstance::unresolvedFrame.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/board/boardMetadata.hpp"
#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint.hpp"
#include "kicad/board/footprintInstance.hpp"
#include "kicad/board/footprintText.hpp"
#include "kicad/board/footprintVariant.hpp"
#include "kicad/board/generated.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/image.hpp"
#include "kicad/board/item.hpp"
#include "kicad/board/layers.hpp"
#include "kicad/board/model3d.hpp"
#include "kicad/board/nets.hpp"
#include "kicad/board/pad.hpp"
#include "kicad/board/referencePoint.hpp"
#include "kicad/board/setup.hpp"
#include "kicad/board/table.hpp"
#include "kicad/board/target.hpp"
#include "kicad/board/text.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embeddedFiles.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A `.kicad_pcb` document.
    class Board {
    public:
        /// A new, empty board at the current format version.
        Board();

        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// board::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<std::string> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generatorVersion() const noexcept { return _generatorVersion; }

        [[nodiscard]] std::optional<std::string>& generatorVersion() noexcept { return _generatorVersion; }

        void setGeneratorVersion(std::optional<std::string> value) { _generatorVersion = std::move(value); }

        [[nodiscard]] const std::optional<board::GeneralSettings>& general() const noexcept { return _general; }

        [[nodiscard]] std::optional<board::GeneralSettings>& general() noexcept { return _general; }

        void setGeneral(std::optional<board::GeneralSettings> value) { _general = std::move(value); }

        [[nodiscard]] const std::optional<Paper>& paper() const noexcept { return _paper; }

        [[nodiscard]] std::optional<Paper>& paper() noexcept { return _paper; }

        void setPaper(std::optional<Paper> value) { _paper = std::move(value); }

        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return _titleBlock; }

        [[nodiscard]] std::optional<TitleBlock>& titleBlock() noexcept { return _titleBlock; }

        void setTitleBlock(std::optional<TitleBlock> value) { _titleBlock = std::move(value); }

        [[nodiscard]] const std::vector<board::LayerDefinition>& layers() const noexcept { return _layers; }

        [[nodiscard]] std::vector<board::LayerDefinition>& layers() noexcept { return _layers; }

        void setLayers(std::vector<board::LayerDefinition> value) { _layers = std::move(value); }

        [[nodiscard]] const std::optional<board::Setup>& setup() const noexcept { return _setup; }

        [[nodiscard]] std::optional<board::Setup>& setup() noexcept { return _setup; }

        void setSetup(std::optional<board::Setup> value) { _setup = std::move(value); }

        [[nodiscard]] const std::vector<board::Property>& properties() const noexcept { return _properties; }

        [[nodiscard]] std::vector<board::Property>& properties() noexcept { return _properties; }

        void setProperties(std::vector<board::Property> value) { _properties = std::move(value); }

        /// Codes must be unique.
        [[nodiscard]] const std::vector<board::NetDefinition>& nets() const noexcept { return _nets; }

        [[nodiscard]] std::vector<board::NetDefinition>& nets() noexcept { return _nets; }

        void setNets(std::vector<board::NetDefinition> value) { _nets = std::move(value); }

        [[nodiscard]] const std::vector<board::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<board::Item>& items() noexcept { return _items; }

        void setItems(std::vector<board::Item> value) { _items = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return _embeddedFiles; }

        [[nodiscard]] std::vector<EmbeddedFileEntry>& embeddedFiles() noexcept { return _embeddedFiles; }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { _embeddedFiles = std::move(value); }

        /// Comments outside the `kicad_pcb` list.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return _trailingComments; }

        [[nodiscard]] std::vector<Comment>& trailingComments() noexcept { return _trailingComments; }

        void setTrailingComments(std::vector<Comment> value) { _trailingComments = std::move(value); }

        // --- reading and writing --------------------------------------------------
        //
        // Reading accepts format versions up to board::versions::newestReadable and
        // converts older boards.  A newer version fails strictly and is read with a
        // diagnostic in lenient mode.  Writing always declares board::versions::current,
        // with `at` footprint placement; a board (or footprint) read from a newer
        // version is refused unless options allow the downgrade, and a footprint
        // whose placement cannot be expressed that way (a non-unit scale, or content
        // whose frame is unspecified) makes writing fail with
        // ErrorCode::ConversionRefused.  WriteOptions::indent is the S-expression
        // indentation (-1: compact).

        /// Parse board text strictly.
        [[nodiscard]] static Result<Board> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Board>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_pcb".
        [[nodiscard]] static Result<Board> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Board>> read(const std::filesystem::path& path, const ReadOptions& options);

        /// The text of a Board (validated per options).
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_pcb".  An existing
        /// file with a newer format version is not overwritten unless options allow
        /// the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this Board.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Board&, const Board&) = default;

    private:
        explicit Board(detail::Blank) {}

        std::int64_t _version = board::versions::current;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        std::optional<board::GeneralSettings> _general;
        std::optional<Paper> _paper;
        std::optional<TitleBlock> _titleBlock;
        std::vector<board::LayerDefinition> _layers;
        std::optional<board::Setup> _setup;
        std::vector<board::Property> _properties;
        std::vector<board::NetDefinition> _nets;
        std::vector<board::Item> _items;
        std::optional<bool> _embeddedFonts;
        std::vector<EmbeddedFileEntry> _embeddedFiles;
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
