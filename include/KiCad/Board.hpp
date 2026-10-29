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

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "KiCad/Board/BoardMetadata.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/Setup.hpp"
#include "KiCad/Board/Versions.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Document.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/FootprintPadIterator.hpp"
#include "KiCad/Geometry/Axis.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/ItemIterator.hpp"
#include "KiCad/Unrecognized.hpp"
#include "KiCad/ZoneIterator.hpp"

namespace kicad {

    class Footprint;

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
            std::optional<PageSetup> pageSetup;
            std::optional<TitleBlock> titleBlock;
            std::vector<board::LayerDefinition> layers;
            std::optional<board::Setup> setup;
            std::vector<board::Property> properties;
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
    struct Environment;

    namespace board {

        namespace detail {
            struct ZoneFillJob;
        }  // namespace detail

        /// One zone's new fill, computed from a snapshot of a board by
        /// Board::refillZones, and written to the board by Board::applyZoneFill.
        struct ZoneFillResult {
            /// The top-level item that is the zone, or the footprint holding it.
            ItemId item;
            /// The zone's index among the footprint's items; none for a top-level zone.
            std::optional<std::size_t> child;
            /// The zone's new cached fill, layer by layer.
            std::vector<FilledPolygon> filledPolygons;
            /// The refill this result belongs to.
            std::shared_ptr<detail::ZoneFillJob> job;
        };

        /// Called once for each zone refilled, in fill order, on the thread doing
        /// the fill; or once with an error, after which it is not called again.
        using ZoneFillCompletion = std::function<void(Result<ZoneFillResult>)>;

    }  // namespace board

    /// A `.kicad_pcb` document.
    class Board : public Document<Board, board::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Board(board::Content content) : Document(std::move(content)) { numberItems(&board::Content::items); }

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

        [[nodiscard]] const std::optional<PageSetup>& pageSetup() const noexcept { return content().pageSetup; }

        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return content().titleBlock; }

        [[nodiscard]] const std::vector<board::LayerDefinition>& layers() const noexcept { return content().layers; }

        /// The layer with this canonical name; ErrorCode::InvalidArgument when
        /// the board defines none.
        [[nodiscard]] Result<board::LayerDefinition> layer(const std::string& name) const;

        [[nodiscard]] const std::optional<board::Setup>& setup() const noexcept { return content().setup; }

        /// The drill and place file origin (`setup`'s `aux_axis_origin`); (0, 0)
        /// when the board sets none.
        [[nodiscard]] Point2d origin() const {
            const auto& s = content().setup;
            return s && s->auxiliaryAxisOrigin ? *s->auxiliaryAxisOrigin : Point2d{};
        }

        [[nodiscard]] const std::vector<board::Property>& properties() const noexcept { return content().properties; }

        [[nodiscard]] const std::vector<board::Item>& items() const noexcept { return content().items; }

        /// The pads of every footprint among `items`, footprint by footprint.
        [[nodiscard]] FootprintPadIterator pads() const;

        /// The zones among `items` and of every footprint among them, in item
        /// order (see ZoneIterator).
        [[nodiscard]] ZoneIterator zones() const;

        /// The items whose type is one of `types`, in document order.
        [[nodiscard]] ItemIterator<board::Item, board::Item, itemFilter::OfTypes<board::Item>> items(const std::vector<board::ItemType>& types) const {
            return itemsOfTypes(content().items, types);
        }

        /// The items for which `predicate` returns true, in document order.
        template <typename UnaryPredicate>
        [[nodiscard]] ItemIterator<board::Item, board::Item, itemFilter::If<board::Item, UnaryPredicate>> itemsIf(UnaryPredicate predicate) const {
            return {content().items, {std::move(predicate)}};
        }

        /// The items of type `type`, in document order.
        template <board::ItemType type>
        [[nodiscard]] ItemIterator<board::Item, board::ItemOfType<type>, itemFilter::OfType<board::Item, static_cast<std::size_t>(type)>> items() const {
            return {content().items, {}};
        }

        /// The nets the items are on (tracks, vias, zones, graphics, and the pads
        /// and zones of footprints), in order of first use, without the
        /// unconnected net "".  Found by searching the items, and cached until the
        /// content next changes.
        [[nodiscard]] const std::vector<NetName>& nets() const;

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return content().embeddedFiles; }

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        // --- finding items --------------------------------------------------------
        //
        // Each lookup returns an iterator over top-level items, in board order and
        // without duplicates; the board (and, for net classes, the project) must
        // outlive it, and changing the board invalidates it.  An item is on a net when it, or (for a footprint) any of its
        // pads or zones, references that net by name.  Net classes come from the
        // project's `net_settings`: a net is in a class assigned to it explicitly
        // or through a matching pattern (a `*`/`?` wildcard, or a regular
        // expression matching the whole name), and in "Default" when it has no
        // other class.

        /// The iterator the lookups below return.
        using QueryIterator = ItemIterator<board::Item, board::Item, itemFilter::If<board::Item, std::function<bool(const board::Item&)>>>;

        [[nodiscard]] QueryIterator items(const NetName& net) const;
        [[nodiscard]] QueryIterator items(std::span<const NetName> nets) const;
        [[nodiscard]] QueryIterator items(const NetClass& netClass, const Project& project) const;
        /// The nets the items are on (as nets() gives them) that are in a net
        /// class under the project's net settings, in the order nets() gives.
        [[nodiscard]] std::vector<NetName> nets(const NetClass& netClass, const Project& project) const;
        [[nodiscard]] QueryIterator items(std::span<const NetClass> netClasses, const Project& project) const;
        /// Identifiers of no item are skipped.
        [[nodiscard]] QueryIterator items(std::span<const ItemId> ids) const;
        [[nodiscard]] QueryIterator items(std::span<const Uuid> uuids) const;
        [[nodiscard]] std::optional<board::Item> item(const ItemId& id) const;
        /// The top-level item with this UUID (an item inside a footprint is not
        /// matched).
        [[nodiscard]] std::optional<board::Item> item(const Uuid& uuid) const;

        // A layer index is a layer's `id` in the layer table.  Only copper
        // layers (named `*.Cu`) carry pads; their stack order is their order
        // in the table.  A footprint has a pad on a layer when one of its
        // plated pads lists the layer, `*.Cu`, or (for an outer layer)
        // `F&B.Cu`; a via spans its start and end layers inclusive, or every
        // copper layer without a `layers` pair.  Approximation:
        // `remove_unused_layers` is not evaluated (it depends on
        // connectivity), so such pads and vias count on every layer they span.

        /// The number of copper layers in the layer table.
        [[nodiscard]] std::size_t copperLayerCount() const;
        /// Whether the item has at least one pad, or via connection, on the layer.
        [[nodiscard]] bool hasPadOnLayer(const board::Item& item, std::uint16_t layerIndex) const;
        /// hasPadOnLayer for each of the layers.
        [[nodiscard]] std::unordered_map<std::uint16_t, bool> hasPadOnLayers(const board::Item& item, const std::vector<std::uint16_t>& layerIndices) const;

        // A drill map draws a mark on each hole it selects, and the board's
        // outline (its own and its footprints' Edge.Cuts shapes), all moved by
        // its offset and stroked at the width of the setup's
        // drill_symbol_profile (0.15 mm without one).  Pad holes, plated or
        // not, are on the span F.Cu to B.Cu without flags, vias on their own
        // layers, and via backdrills on theirs with the backdrill flag; `all`
        // selects every one, and a specific span those with the same layers
        // and flags.  Each hole's mark is its group's under the profile:
        // frozen assignments first, then the remaining groups in order by the
        // profile's default marks.  Shape marks are drawn exactly; guide
        // crosses run `size` either side of the hole; outlined slots are
        // stroked ovals of the hole's size.  Approximations: letter and size
        // text marks are taken as the square of side `size` (the stroke font
        // is not laid out).  Both fail with ErrorCode::InvalidArgument when
        // `id` is no drill map on this board.

        /// The smallest axis-aligned box containing the drill map's marks and
        /// outline; the empty box at its offset when it has neither.
        [[nodiscard]] Result<geometry::Box2d> drillMapBoundingBox(ItemId id, const Environment& environment) const;
        /// Whether `point` lies on one of the drill map's marks or its outline.
        [[nodiscard]] Result<bool> drillMapHitTest(ItemId id, const Environment& environment, const Point2d& point) const;

        // --- filling zones ---------------------------------------------------------
        //
        // Refilling copies the board and the project, then fills on another
        // thread, so the board may be read, edited or destroyed meanwhile.
        // Zones are filled one at a time, highest priority first (no priority
        // counting as 0, ties in item order), each against the fills already
        // made, and the completion is called with each one's result.  The
        // results are written back by passing each to applyZoneFill, on the
        // thread that owns the board, in the order they arrive.  When the board
        // has changed since the refill began (by anything but applyZoneFill
        // writing this refill's earlier results) the result is refused, and
        // the rest of the refill abandoned, with ErrorCode::DocumentChanged.
        // With `refillLowerPriority`, every zone of lower priority than the
        // highest named is refilled too, as their fills depend on it.  A zone
        // that is not this board's fails the call at once, through the
        // completion, with ErrorCode::InvalidArgument.

        void refillZone(const board::ZoneItem& zone, const Project& project, board::ZoneFillCompletion completion, bool refillLowerPriority = true) const;
        void refillZones(ZoneIterator zones, const Project& project, board::ZoneFillCompletion completion, bool refillLowerPriority = true) const;
        /// Refill every zone of the board.
        void refillZones(const Project& project, board::ZoneFillCompletion completion) const;

        /// Write one zone's new fill to the board, as one transaction, returning
        /// the zone as it now stands.
        [[nodiscard]] Result<const board::ZoneItem*> applyZoneFill(const board::ZoneFillResult& result);

        /// `text` with its text variables (`${NAME}`) expanded, and then, when
        /// `environment.expandEnvironmentVariables` is set, its environment
        /// variables (`${NAME}`, `$(NAME)`, `$NAME`, and `%NAME%` on Windows).
        /// Text variables are looked up in
        /// `environment.textVariables`, the title block, the `text_variables`
        /// of `environment.project`, then the legacy board properties.  Unresolved references are kept verbatim; `\${` and `\@{`
        /// give a literal `${` and `@{`; `@{...}` arithmetic is not evaluated,
        /// though references inside it are expanded.
        [[nodiscard]] std::string expandTextVariables(std::string_view text, const Environment& environment) const;

        /// The identifier of each element of `layers`, by index.
        [[nodiscard]] const std::vector<ItemId>& layerIds() const { return idsOf(&board::Content::layers); }

        [[nodiscard]] std::optional<std::size_t> indexOfLayer(ItemId id) const { return indexIn(&board::Content::layers, id); }

        [[nodiscard]] const board::LayerDefinition* findLayer(ItemId id) const { return findIn(&board::Content::layers, id); }

        /// The identifier of each element of `properties`, by index.
        [[nodiscard]] const std::vector<ItemId>& propertyIds() const { return idsOf(&board::Content::properties); }

        [[nodiscard]] std::optional<std::size_t> indexOfProperty(ItemId id) const { return indexIn(&board::Content::properties, id); }

        [[nodiscard]] const board::Property* findProperty(ItemId id) const { return findIn(&board::Content::properties, id); }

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

    private:
        detail::Cache<std::vector<NetName>> _nets;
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

        void setPageSetup(std::optional<PageSetup> value) { set(&board::Content::pageSetup, std::move(value)); }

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

        void setItems(std::vector<board::Item> value) { set(&board::Content::items, std::move(value)); }

        void setEmbeddedFonts(std::optional<bool> value) { set(&board::Content::embeddedFonts, std::move(value)); }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&board::Content::embeddedFiles, std::move(value)); }

        void setLeadingComments(std::vector<Comment> value) { set(&board::Content::leadingComments, std::move(value)); }

        void setTrailingComments(std::vector<Comment> value) { set(&board::Content::trailingComments, std::move(value)); }

        /// Flip `items` to the other side of the board, mirroring them across
        /// `axis`, and replace the board's items with the same identifiers
        /// (Item::id) by the flipped values (items with none, or none on the
        /// board, are only flipped in `items`).  Points are reflected and angles turned to
        /// match; front and back layers swap (`F.` and `B.` names), and inner
        /// copper layers are taken in the reverse order of the board's stack.
        /// Text is mirrored, by toggling its justification's `mirror`.
        /// Conventions chosen by this library, where the format specification
        /// gives none:
        ///  * A footprint's placement keeps a unit scale: its children are
        ///    mirrored across its own y axis (as turning it over about that axis
        ///    does), and it is turned to match.  3D models are not changed.
        ///  * A pad keeps its shape and is mirrored across its own x axis: its
        ///    offsets and rectangle delta are reflected as vectors, its chamfered
        ///    corners swap top for bottom, and custom primitives are mirrored.
        ///  * An aligned dimension's height changes sign.
        ///  * Across an axis that is not parallel to x or y, a rectangle without
        ///    rounded corners becomes a polygon, and a text box or table cell
        ///    without corner points is given them.
        void flipItems(std::span<board::Item> items, Axis axis);
        /// As flipItems(items, axis), across the vertical line through the
        /// centre of the box around the items (each bounded as Item::boundingBox
        /// gives, with a default Environment; those it cannot bound are left
        /// out of the box; the y axis when none can be bounded).
        void flipItems(std::span<board::Item> items);

        /// Place `footprint` on the front of this board at `position`, returning
        /// the placed footprint.  It takes a copy of the definition (its
        /// `libraryId` should be the full `LIBRARY:NAME`), on `F.Cu`, with a
        /// fresh UUID and the translation and rotation of `position` (a missing
        /// angle placing it unrotated).  Its children keep their own UUIDs, as
        /// groups refer to their members by them.
        const board::FootprintInstanceItem& placeFootprint(const Footprint& footprint, geometry::RigidTransform position);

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
