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
#include "KiCad/Board/DimensionItem.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Board/GeneratedItem.hpp"
#include "KiCad/Board/GraphicItem.hpp"
#include "KiCad/Board/ImageItem.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Nets.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePointItem.hpp"
#include "KiCad/Board/Setup.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TargetItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/Versions.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Document.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    namespace board {

        /// The content of a Board: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The format version the board was read from (informational: the
            /// content is held version-independently, and writing always declares
            /// board::versions::current).
            std::int64_t version = board::versions::current;
            /// The program that wrote the document, as read; a new document names
            /// this library (Generator::currentLibKiCadRw).
            std::optional<Generator> generator;
            std::optional<board::GeneralSettings> generalSettings;
            std::optional<Paper> paper;
            std::optional<TitleBlock> titleBlock;
            std::vector<board::LayerDefinition> layers;
            std::optional<board::Setup> setup;
            std::vector<board::Property> properties;
            /// Codes must be unique.
            std::vector<board::NetDefinition> nets;
            std::vector<board::Item> items;
            std::optional<bool> embeddedFonts;
            std::vector<EmbeddedFileEntry> embeddedFiles;
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace board

    class Project;

    /// A `.kicad_pcb` document.
    class Board : public Document<Board, board::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Board(board::Content content) : Document(std::move(content)) {}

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
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibKiCadRw).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        [[nodiscard]] const std::optional<board::GeneralSettings>& generalSettings() const noexcept { return content().generalSettings; }

        [[nodiscard]] const std::optional<Paper>& paper() const noexcept { return content().paper; }

        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return content().titleBlock; }

        [[nodiscard]] const std::vector<board::LayerDefinition>& layers() const noexcept { return content().layers; }

        /// The layer with this canonical name; ErrorCode::InvalidArgument when
        /// the board defines none.
        [[nodiscard]] Result<board::LayerDefinition> layer(const std::string& name) const;

        /// `footprint` moved to the other side of the board, turned over about
        /// its own y axis through its position, as seen from the front: its
        /// side (`layer`) changes between F.Cu and B.Cu, its rotation is
        /// negated, and its children are mirrored in its own frame (x becomes
        /// -x and their angles are negated) and moved to the layers on the
        /// other side (`F.X` and `B.X` swap, and inner copper layers swap in
        /// this board's stack, `In1.Cu` with the last).  Pads keep their shapes
        /// mirrored too: a trapezoid's taper, chamfered corners, offsets,
        /// custom primitives and padstack layers, and their front and back
        /// post-machining swap.  Text is mirrored, so it reads from the back.
        /// Flipping twice gives the footprint back.  Fails with
        /// ErrorCode::ConversionRefused for a footprint with children kept in
        /// a legacy frame (FootprintInstanceItem::unresolvedFrame).
        [[nodiscard]] Result<board::FootprintInstanceItem> flipped(const board::FootprintInstanceItem& footprint) const;

        /// `item` moved to the other side of the board, mirrored across the
        /// vertical line x = `axis` and moved to the layers on the other side
        /// as flipped(const board::FootprintInstanceItem&) does.  Graphics, text
        /// (mirrored, so it reads from the back), text boxes, tables,
        /// dimensions, zones, images, reference points, targets, tracks, track
        /// arcs and vias flip; a via's layer span swaps its ends so it still
        /// runs from the front.  A footprint's position is mirrored across the
        /// line and the footprint is then turned over as that overload turns
        /// it.  Generated items only change layer, as their members are items
        /// of their own; groups and comments are returned as they are.  Fails
        /// with ErrorCode::InvalidArgument for an item kept as read
        /// (kicad::Unrecognized), whose geometry is not known, and as the
        /// footprint overload fails.  Flipping twice across the same line gives
        /// the item back.
        [[nodiscard]] Result<board::Item> flipped(const board::Item& item, double axis) const;

        [[nodiscard]] const std::optional<board::Setup>& setup() const noexcept { return content().setup; }

        /// The drill and place file origin (`setup`'s `aux_axis_origin`); (0, 0)
        /// when the board sets none.
        [[nodiscard]] Point2d origin() const {
            const auto& s = content().setup;
            return s && s->auxiliaryAxisOrigin ? *s->auxiliaryAxisOrigin : Point2d{};
        }

        [[nodiscard]] const std::vector<board::Property>& properties() const noexcept { return content().properties; }

        /// Codes must be unique.
        [[nodiscard]] const std::vector<board::NetDefinition>& nets() const noexcept { return content().nets; }

        [[nodiscard]] const std::vector<board::Item>& items() const noexcept { return content().items; }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return content().embeddedFiles; }

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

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
        /// The nets of the net table (other than the unconnected net) that are in a
        /// net class under the project's net settings, in net-table order.
        [[nodiscard]] std::vector<board::NetReference> nets(const board::NetClassReference& netClass, const Project& project) const;
        [[nodiscard]] std::vector<board::Item> items(std::span<const board::NetClassReference> netClasses, const Project& project) const;
        /// Identifiers of no item are skipped.
        [[nodiscard]] std::vector<board::Item> items(std::span<const ItemId> ids) const;
        [[nodiscard]] std::vector<board::Item> items(std::span<const Uuid> uuids) const;
        [[nodiscard]] std::optional<board::Item> item(const ItemId& id) const;
        /// The top-level item with this UUID (an item inside a footprint is not
        /// matched).
        [[nodiscard]] std::optional<board::Item> item(const Uuid& uuid) const;

        /// The identifier of each element of `layers`, by index.
        [[nodiscard]] const std::vector<ItemId>& layerIds() const { return idsOf(&board::Content::layers); }

        [[nodiscard]] std::optional<std::size_t> indexOfLayer(ItemId id) const { return indexIn(&board::Content::layers, id); }

        [[nodiscard]] const board::LayerDefinition* findLayer(ItemId id) const { return findIn(&board::Content::layers, id); }

        /// The identifier of each element of `properties`, by index.
        [[nodiscard]] const std::vector<ItemId>& propertyIds() const { return idsOf(&board::Content::properties); }

        [[nodiscard]] std::optional<std::size_t> indexOfProperty(ItemId id) const { return indexIn(&board::Content::properties, id); }

        [[nodiscard]] const board::Property* findProperty(ItemId id) const { return findIn(&board::Content::properties, id); }

        /// The identifier of each element of `nets`, by index.
        [[nodiscard]] const std::vector<ItemId>& netIds() const { return idsOf(&board::Content::nets); }

        [[nodiscard]] std::optional<std::size_t> indexOfNet(ItemId id) const { return indexIn(&board::Content::nets, id); }

        [[nodiscard]] const board::NetDefinition* findNet(ItemId id) const { return findIn(&board::Content::nets, id); }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&board::Content::items); }

        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&board::Content::items, id); }

        [[nodiscard]] const board::Item* find(ItemId id) const { return findIn(&board::Content::items, id); }

        /// The item whose own `uuid` is this one (see Document::findByUuidIn).
        [[nodiscard]] Result<const board::Item*> find(const Uuid& uuid) const {
            return findByUuidIn(&board::Content::items, uuid).transform([this](ItemId id) { return find(id); });
        }

        /// The identifier of each element of `embeddedFiles`, by index.
        [[nodiscard]] const std::vector<ItemId>& embeddedFileIds() const { return idsOf(&board::Content::embeddedFiles); }

        [[nodiscard]] std::optional<std::size_t> indexOfEmbeddedFile(ItemId id) const { return indexIn(&board::Content::embeddedFiles, id); }

        [[nodiscard]] const EmbeddedFileEntry* findEmbeddedFile(ItemId id) const { return findIn(&board::Content::embeddedFiles, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&board::Content::leadingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&board::Content::leadingComments, id); }

        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&board::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&board::Content::trailingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&board::Content::trailingComments, id); }

        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&board::Content::trailingComments, id); }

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
    };

    /// Changes a Board within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Board> : public detail::MutableBase<Board> {
    public:
        using MutableBase::MutableBase;

        void setVersion(std::int64_t value) { set(&board::Content::version, std::move(value)); }

        void setGenerator(std::optional<Generator> value) { set(&board::Content::generator, std::move(value)); }

        void setGeneralSettings(std::optional<board::GeneralSettings> value) { set(&board::Content::generalSettings, std::move(value)); }

        void setPaper(std::optional<Paper> value) { set(&board::Content::paper, std::move(value)); }

        void setTitleBlock(std::optional<TitleBlock> value) { set(&board::Content::titleBlock, std::move(value)); }

        void setLayers(std::vector<board::LayerDefinition> value) { set(&board::Content::layers, std::move(value)); }

        void setSetup(std::optional<board::Setup> value) { set(&board::Content::setup, std::move(value)); }

        /// Sets the drill and place file origin, adding a `setup` when the board
        /// has none.
        void setOrigin(Point2d value) {
            auto s = document().setup().value_or(board::Setup{});
            s.auxiliaryAxisOrigin = value;
            setSetup(std::move(s));
        }

        void setProperties(std::vector<board::Property> value) { set(&board::Content::properties, std::move(value)); }

        void setNets(std::vector<board::NetDefinition> value) { set(&board::Content::nets, std::move(value)); }

        void setItems(std::vector<board::Item> value) { set(&board::Content::items, std::move(value)); }

        void setEmbeddedFonts(std::optional<bool> value) { set(&board::Content::embeddedFonts, std::move(value)); }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&board::Content::embeddedFiles, std::move(value)); }

        void setLeadingComments(std::vector<Comment> value) { set(&board::Content::leadingComments, std::move(value)); }

        void setTrailingComments(std::vector<Comment> value) { set(&board::Content::trailingComments, std::move(value)); }

        /// Append to `layers`, returning the new element's identifier.
        ItemId addLayer(board::LayerDefinition value) { return add(&board::Content::layers, std::move(value)); }

        /// Insert into `layers` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLayer(std::size_t index, board::LayerDefinition value) {
            return insert(&board::Content::layers, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLayer(ItemId id) { return remove(&board::Content::layers, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLayer(ItemId id, board::LayerDefinition value) { return replace(&board::Content::layers, id, std::move(value)); }

        /// Append to `properties`, returning the new element's identifier.
        ItemId addProperty(board::Property value) { return add(&board::Content::properties, std::move(value)); }

        /// Insert into `properties` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertProperty(std::size_t index, board::Property value) {
            return insert(&board::Content::properties, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeProperty(ItemId id) { return remove(&board::Content::properties, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceProperty(ItemId id, board::Property value) { return replace(&board::Content::properties, id, std::move(value)); }

        /// Append to `nets`, returning the new element's identifier.
        ItemId addNet(board::NetDefinition value) { return add(&board::Content::nets, std::move(value)); }

        /// Insert into `nets` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertNet(std::size_t index, board::NetDefinition value) { return insert(&board::Content::nets, index, std::move(value)); }

        [[nodiscard]] Result<void> removeNet(ItemId id) { return remove(&board::Content::nets, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceNet(ItemId id, board::NetDefinition value) { return replace(&board::Content::nets, id, std::move(value)); }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(board::Item value) { return add(&board::Content::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, board::Item value) { return insert(&board::Content::items, index, std::move(value)); }

        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&board::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, board::Item value) { return replace(&board::Content::items, id, std::move(value)); }

        /// As removeItem(ItemId), finding the element by its own UUID.
        [[nodiscard]] Result<void> removeItem(const Uuid& uuid) { return remove(&board::Content::items, uuid); }

        /// As replaceItem(ItemId, ...), finding the element by its own UUID.
        [[nodiscard]] Result<void> replaceItem(const Uuid& uuid, board::Item value) { return replace(&board::Content::items, uuid, std::move(value)); }

        /// Replace a footprint of `items` with Board::flipped() of it, which see.
        /// Fails with ErrorCode::InvalidArgument when the element is not a
        /// footprint.
        [[nodiscard]] Result<void> flip(ItemId id);
        /// As flip(ItemId), finding the footprint by its own UUID.
        [[nodiscard]] Result<void> flip(const Uuid& uuid);
        /// Replace an element of `items` with Board::flipped(item, axis), which see.
        [[nodiscard]] Result<void> flip(ItemId id, double axis);
        /// As flip(ItemId, double), finding the element by its own UUID.
        [[nodiscard]] Result<void> flip(const Uuid& uuid, double axis);
        /// Flips each element across the same line, so a selection keeps its
        /// layout; stops at the first that fails (the transaction then rolls back).
        [[nodiscard]] Result<void> flip(std::span<const ItemId> ids, double axis);

        /// Append to `embeddedFiles`, returning the new element's identifier.
        ItemId addEmbeddedFile(EmbeddedFileEntry value) { return add(&board::Content::embeddedFiles, std::move(value)); }

        /// Insert into `embeddedFiles` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertEmbeddedFile(std::size_t index, EmbeddedFileEntry value) {
            return insert(&board::Content::embeddedFiles, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeEmbeddedFile(ItemId id) { return remove(&board::Content::embeddedFiles, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceEmbeddedFile(ItemId id, EmbeddedFileEntry value) {
            return replace(&board::Content::embeddedFiles, id, std::move(value));
        }

        /// Append to `leadingComments`, returning the new element's identifier.
        ItemId addLeadingComment(Comment value) { return add(&board::Content::leadingComments, std::move(value)); }

        /// Insert into `leadingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLeadingComment(std::size_t index, Comment value) {
            return insert(&board::Content::leadingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&board::Content::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) { return replace(&board::Content::leadingComments, id, std::move(value)); }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&board::Content::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&board::Content::trailingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&board::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) { return replace(&board::Content::trailingComments, id, std::move(value)); }
    };

    using BoardPtr = std::shared_ptr<Board>;

}  // namespace kicad
