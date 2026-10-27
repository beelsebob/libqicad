// Data model of the KiCad board file (`*.kicad_pcb`).
//
// Conventions:
//  * Typed members are bound for the forms the format specification gives a
//    concrete layout for.  Everything else is kept as Unrecognized forms, and
//    comment lines as Comments (see Unrecognized.hpp), so a read/write cycle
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
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Board/BoardMetadata.hpp"
#include "KiCad/Board/Dimension.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/FootprintInstance.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Board/Generated.hpp"
#include "KiCad/Board/Graphic.hpp"
#include "KiCad/Board/Image.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Nets.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePoint.hpp"
#include "KiCad/Board/Setup.hpp"
#include "KiCad/Board/Table.hpp"
#include "KiCad/Board/Target.hpp"
#include "KiCad/Board/Text.hpp"
#include "KiCad/Board/Tracks.hpp"
#include "KiCad/Board/Versions.hpp"
#include "KiCad/Board/Zone.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/KiCadFile.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    class Project;

    /// A `.kicad_pcb` document.
    class Board : public KiCadFile {
    public:
        /// A new, empty board at the current format version.
        Board();

        /// Copying is explicit (`Board copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Board(const Board&) = default;
        Board(Board&&) noexcept = default;
        Board& operator=(const Board&) = delete;
        Board& operator=(Board&&) noexcept = default;
        ~Board() = default;

        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// board::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibKiCadRw).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<Generator>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<Generator> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<board::GeneralSettings>& generalSettings() const noexcept { return _generalSettings; }

        [[nodiscard]] std::optional<board::GeneralSettings>& generalSettings() noexcept { return _generalSettings; }

        void setGeneralSettings(std::optional<board::GeneralSettings> value) { _generalSettings = std::move(value); }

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

        // --- finding items --------------------------------------------------------
        //
        // Each lookup returns copies of top-level items, in board order and without
        // duplicates.  An item is on a net when it, or (for a footprint) any of its
        // pads or zones, references that net by name.  Net classes come from the
        // project's `net_settings`: a net is in a class assigned to it explicitly
        // or through a matching pattern (a `*`/`?` wildcard, or a regular
        // expression matching the whole name), and in "Default" when it has no
        // other class.

        [[nodiscard]] std::vector<board::Item> items(const board::NetReference& net) const;
        [[nodiscard]] std::vector<board::Item> items(std::span<const board::NetReference> nets) const;
        [[nodiscard]] std::vector<board::Item> items(const board::NetClassReference& netClass, const Project& project) const;
        [[nodiscard]] std::vector<board::Item> items(std::span<const board::NetClassReference> netClasses, const Project& project) const;
        /// Ids outside the board are skipped.
        [[nodiscard]] std::vector<board::Item> items(std::span<const board::ItemId> ids) const;
        [[nodiscard]] std::vector<board::Item> items(std::span<const Uuid> uuids) const;
        [[nodiscard]] std::optional<board::Item> item(const board::ItemId& id) const;
        /// The top-level item with this UUID (an item inside a footprint is not
        /// matched).
        [[nodiscard]] std::optional<board::Item> item(const Uuid& uuid) const;

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return _embeddedFiles; }

        [[nodiscard]] std::vector<EmbeddedFileEntry>& embeddedFiles() noexcept { return _embeddedFiles; }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { _embeddedFiles = std::move(value); }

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
        std::optional<Generator> _generator;
        std::optional<board::GeneralSettings> _generalSettings;
        std::optional<Paper> _paper;
        std::optional<TitleBlock> _titleBlock;
        std::vector<board::LayerDefinition> _layers;
        std::optional<board::Setup> _setup;
        std::vector<board::Property> _properties;
        std::vector<board::NetDefinition> _nets;
        std::vector<board::Item> _items;
        std::optional<bool> _embeddedFonts;
        std::vector<EmbeddedFileEntry> _embeddedFiles;

        friend struct detail::DocumentAccess;
    };

    using BoardPtr = std::shared_ptr<Board>;

}  // namespace kicad
