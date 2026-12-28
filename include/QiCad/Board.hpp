/// @file
/// Data model of the KiCad board file (`*.kicad_pcb`).
///
/// Conventions:
///  * Typed members are bound for the forms the format specification gives a
///    concrete layout for.  Everything else is kept as Unrecognized forms, and
///    comment lines as Comments (see Unrecognized.hpp), so a read/write cycle
///    does not lose data:
///      - `Board::items` and `Footprint::items` keep every child in its
///        original order; children this library does not type are kept in
///        place.
///      - Other objects keep unrecognised children (and comments) in `extra`,
///        in their original relative order; they are written after the typed
///        members.
///  * A member the file may omit is a std::optional, except a list: an absent
///    list and an empty one mean the same, so a list member is a plain vector,
///    empty when the file has none, and an empty list is not written.
///  * Lengths are millimetres, angles degrees.  Booleans are written in the
///    normalized `(name yes)` / `(name no)` form; legacy presence-only forms
///    are accepted on read where the specification allows them.
///  * Boards are always written in the current format (board::versions::current).
///    Older boards are converted while they are read, so the model holds
///    version-independent data: legacy arcs become start/mid/end arcs, legacy
///    code-only net references are resolved to names, legacy spellings
///    (`page`, `module`, group `id`) are renamed, and footprint children are
///    held in the footprint's own frame, with `at` placement read as a
///    `transform`.  The writer emits the current format's `at` placement and
///    maps children back to its frame; a footprint that cannot be mapped (a
///    non-unit scale, or contents whose legacy frame is unspecified) makes
///    writing fail with ErrorCode::ConversionRefused.  Legacy children that
///    cannot be read into the footprint's frame are kept as read, under the
///    placement recorded in board::FootprintInstance::unresolvedFrame.
#pragma once

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "QiCad/Board/AllItems.hpp"
#include "QiCad/Board/Assembly.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/BoardMetadata.hpp"
#include "QiCad/Board/Fabrication.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintModification.hpp"
#include "QiCad/Board/ItemModification.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Jobs.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/Outline.hpp"
#include "QiCad/Board/Scene3d.hpp"
#include "QiCad/Board/SchematicUpdate.hpp"
#include "QiCad/Board/Traces.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/Versions.hpp"
#include "QiCad/Board/ZoneFills.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Schematic/Netlist.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/EventLoop.hpp"
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Geometry/Axis.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/ItemIterator.hpp"
#include "QiCad/Located.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Settings.hpp"
#include "QiCad/Unrecognized.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad {

    class Footprint;

    namespace board {
        class SpatialIndex;
    }  // namespace board

    namespace drc {
        struct Progress;
        struct Report;
        struct RuleSet;
        enum class KiCadQuirk;

        /// See DesignRules.hpp.
        using ProgressCallback = std::function<void(const Progress&)>;
        using Completion = std::function<void(Result<Report>)>;
    }  // namespace drc

    namespace detail {
        struct BoardAccess;
        struct TextLine;
        class BoardJobs;
        struct CopperIndex;
        struct ZoneFillJob;

        /// A Board's jobs and their results, made when first needed.  A copy
        /// takes the results, but no running job.
        class BoardJobsHolder {
        public:
            BoardJobsHolder() noexcept;
            BoardJobsHolder(const BoardJobsHolder& other);
            BoardJobsHolder(BoardJobsHolder&& other) noexcept;
            BoardJobsHolder& operator=(const BoardJobsHolder& other) = delete;
            BoardJobsHolder& operator=(BoardJobsHolder&& other) noexcept;
            ~BoardJobsHolder();

            [[nodiscard]] BoardJobs* get() const noexcept { return _jobs.get(); }

            /// The jobs, made if there are none yet.
            [[nodiscard]] BoardJobs& ensure();

        private:
            std::unique_ptr<BoardJobs> _jobs;
        };
    }  // namespace detail

    namespace board {

        /// The content of a Board: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The format version the board was read from (informational: the
            /// content is held version-independently, and writing always declares
            /// board::versions::current).
            std::int64_t version = board::versions::current;
            /// The program that wrote the document, as read; a new document names
            /// this library (Generator::currentLibQiCad).
            std::optional<Generator> generator;
            std::optional<board::GeneralSettings> generalSettings;  ///< The board's `general` record: its thickness and the like.
            std::optional<PageSetup> pageSetup;                     ///< The sheet it is drawn on.
            std::optional<TitleBlock> titleBlock;                   ///< Its title block.
            std::vector<board::LayerDefinition> layers;             ///< Its layers, in the order of its `layers` record.
            std::optional<board::Setup> setup;                      ///< Its `setup` record: the stackup, mask and paste defaults, and origins.
            std::vector<board::Property> properties;                ///< Its own properties, which its text variables name.
            std::vector<board::Item> items;                         ///< Its items: footprints, tracks, zones, graphics and the rest, in file order.
            /// The fills of the top-level zones among `items`, as a file holds
            /// them, in order of `item`: a footprint's own are in its content.
            /// A Board moves them to its zoneFills(), so the content of a Board
            /// has none (see Board::contentWithFills()).
            std::vector<board::StoredZoneFill> zoneFills;
            std::optional<bool> embeddedFonts;             ///< Whether it embeds the fonts it uses.
            std::vector<EmbeddedFileEntry> embeddedFiles;  ///< The files embedded in it.
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const Content&, const Content&) = default;
        };

        /// One part of an item's copper on a layer (see Board::copperShapes()).
        struct CopperShape {
            /// The footprint child the part is, as an index into its
            /// footprint's `items`; none for the item itself.
            std::optional<std::size_t> child;
            /// The part's net; none for a part without one (text, say).
            std::optional<NetName> net;
            /// The copper, in board coordinates.
            geo::BRep2d shape;

            friend bool operator==(const CopperShape&, const CopperShape&) = default;
        };

        /// Whether pads' and vias' lands have their own holes taken out (see
        /// Board::copperShapes()).
        enum class LandHoles {
            Drilled,    ///< Each land has its own hole taken out.
            Undrilled,  ///< Lands are left whole.
        };

        /// An item left out of a layer's shapes because it could not be drawn
        /// (see Board::layerShape()).
        struct UndrawnItem {
            /// The item itself, or the footprint's child.  An item given to the
            /// call is found on the board by its Item::id; for one the board has
            /// no such item for, `item` is how many items the board has.
            ItemReference item;
            /// The layer whose shapes it is missing from.
            std::string layer;
            /// Why: ErrorCode::FontNotFound, say.
            Error error;

            friend bool operator==(const UndrawnItem&, const UndrawnItem&) = default;
        };

        /// One zone's new fill, computed from a snapshot of a board by
        /// Board::refillZones, and written to the board by Board::applyZoneFill.
        struct ZoneFillResult {
            /// The top-level item that is the zone, or the footprint holding it.
            ItemId item;
            /// The zone's index among the footprint's items; none for a top-level zone.
            std::optional<std::size_t> child;
            /// The zone's new cached fill, a part at a time, in the zone's frame.
            std::vector<FilledPolygon> filledPolygons;
            /// The refill this result belongs to.
            std::shared_ptr<qicad::detail::ZoneFillJob> job;
            /// Whether the fill was made anew, rather than kept as cached
            /// (see Board::refillZones); applyZoneFill marks a new one as
            /// filled (`fill yes`).
            bool regenerated = true;
        };

        /// Called once for each zone refilled, in fill order, on the thread doing
        /// the fill; or once with an error, after which it is not called again.
        using ZoneFillCompletion = std::function<void(Result<ZoneFillResult>)>;

    }  // namespace board

    class CustomRules;
    struct ProjectContext;
    class Project;
    class Schematic;
    struct Environment;
    struct ItemQuery;
    struct ItemText;
    struct ItemValue;

    namespace board {
        struct TextMatch;
    }

    /// A set of board sides, each BoardSide's bit set for that side.
    using FootprintPopupStyle = std::bitset<2>;

    inline constexpr FootprintPopupStyle FootprintPopupStyleNone;  ///< Neither side.
    /// The front alone.
    inline constexpr FootprintPopupStyle FootprintPopupStyleFront(1ULL << static_cast<unsigned>(BoardSide::Front));
    /// The back alone.
    inline constexpr FootprintPopupStyle FootprintPopupStyleBack(1ULL << static_cast<unsigned>(BoardSide::Back));
    /// Both sides.
    inline constexpr FootprintPopupStyle FootprintPopupStyleFrontAndBack = FootprintPopupStyleFront | FootprintPopupStyleBack;

    /// A `.kicad_pcb` document.
    class Board : public Document<Board, board::Content>, private detail::Located<Board> {
    public:
        /// A document holding `content`, with no undo history and no file.  Its
        /// zones' fills become zoneFills().
        explicit Board(board::Content content);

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

        /// A copy with nothing to undo, and no saved point: far quicker to make
        /// than one with the steps of a long history, each of which holds what
        /// it changed.
        [[nodiscard]] Board copyWithoutHistory() const { return Board(*this, WithoutHistory{}); }

        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// board::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibQiCad).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        /// See board::Content::generalSettings.
        [[nodiscard]] const std::optional<board::GeneralSettings>& generalSettings() const noexcept { return content().generalSettings; }

        /// See board::Content::pageSetup.
        [[nodiscard]] const std::optional<PageSetup>& pageSetup() const noexcept { return content().pageSetup; }

        /// See board::Content::titleBlock.
        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return content().titleBlock; }

        /// See board::Content::layers.
        [[nodiscard]] const std::vector<board::LayerDefinition>& layers() const noexcept { return content().layers; }

        /// The layer with this canonical name; ErrorCode::InvalidArgument when
        /// the board defines none.
        [[nodiscard]] Result<board::LayerDefinition> layer(const std::string& name) const;

        /// The layer with this canonical name, or else this display name; none
        /// when the board has neither.  A display name that is also some
        /// layer's canonical name so refers only to that layer.
        [[nodiscard]] std::optional<board::LayerDefinition> findLayer(std::string_view name) const;

        /// The board's layers that `names`, as an item's `layers` lists them,
        /// refer to: canonical names, and the wildcards `*.Cu` (every copper
        /// layer) and `F&B.Cu` (the two outer ones), or the same with another
        /// ending (`*.Mask`).  Each layer is given once, copper first in stack
        /// order, then the rest in table order.  Names the board does not
        /// define are skipped.
        [[nodiscard]] std::vector<board::LayerDefinition> layers(const StringList& names) const;

        /// The copper layers, front to back.
        [[nodiscard]] std::vector<board::LayerDefinition> copperLayers() const;

        /// All the board's layers in an order to list them in: by what they
        /// hold, in KnownLayerContent's order, copper front to back, the front
        /// of other pairs before the back, and user layers by number.  Layers
        /// of content Other come last, in table order.
        [[nodiscard]] std::vector<board::LayerDefinition> layersInDisplayOrder() const;

        /// See board::Content::setup.
        [[nodiscard]] const std::optional<board::Setup>& setup() const noexcept { return content().setup; }

        /// The drill and place file origin (`setup`'s `aux_axis_origin`); (0, 0)
        /// when the board sets none.
        [[nodiscard]] Point2d origin() const {
            const auto& s = content().setup;
            return s && s->auxiliaryAxisOrigin ? *s->auxiliaryAxisOrigin : Point2d{};
        }

        /// See board::Content::properties.
        [[nodiscard]] const std::vector<board::Property>& properties() const noexcept { return content().properties; }

        /// See board::Content::items.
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

        /// The items of type `type`, those inside footprints included, in board
        /// order: a footprint's follow the footprint.  An item's parent() is the
        /// footprint it is in, and its toBoardSpace() a copy of it placed on the
        /// board.  Items inside other items are not items of their own: a
        /// table's cells, a dimension's text, a pad's primitives.  Nor are
        /// footprint text records and properties, so ItemType::Text finds only
        /// the board's own text; and pads, which have no ItemType, come from
        /// pads().
        template <board::ItemType type>
        [[nodiscard]] board::AllItemsOfTypeIterator<type> allItems() const {
            return board::AllItemsOfTypeIterator<type>(content().items);
        }

        /// The items whose type is one of `types`, those inside footprints
        /// included, in the same order, each as a board::ItemView.
        [[nodiscard]] board::AllItemsIterator allItems(const std::vector<board::ItemType>& types) const;

        /// The items with text that `filter` passes, in board order.  Each is
        /// offered to the filter a text at a time, as people read it (ItemText),
        /// until one passes: a footprint's reference, its value, its other
        /// fields, its library ID, then the text drawn in it; what a text, a text
        /// box, a table's cells, a dimension or a barcode says; and the names of
        /// zones, groups and generated items.  A footprint's pads are matches of
        /// their own, after it, by the name of the pin each stands for.
        /// TextFilter.hpp has what this takes and gives.
        [[nodiscard]] std::vector<board::TextMatch> filterItems(const Environment& environment, const std::function<bool(const ItemText&)>& filter) const;

        /// The items that pass `query`, of texts and expressions
        /// (ItemQuery.hpp), in the same order.  Its expressions are as
        /// modifyItems() has its predicate, in board::itemLanguage(), and an
        /// item one cannot be worked out for does not pass it.  A match's text
        /// is the first that a text part looks for, or else the item's first,
        /// if it has any.  With `fields`, each field and text of a footprint is
        /// looked at as the item it is in that language
        /// (`@type == 'FootprintField'`), the footprint's texts counting as its
        /// own, and one that passes finds its footprint.  A pad is found when
        /// some text part looks for its pin's name, and its footprint passes the
        /// rest.  Fails when an expression does not compile.
        [[nodiscard]] Result<std::vector<board::TextMatch>> filterItems(const Environment& environment, const ItemQuery& query, bool fields = false) const;

        /// The values that `expression`, in board::itemLanguage(), has on the
        /// items (and with `fields`, on footprints' fields and text as items),
        /// and how many have each, in order of their text: what `@net` or
        /// `$(Value)` might be looked for as.  Null and empty text are left out,
        /// and so are items it cannot be worked out for.
        [[nodiscard]] Result<std::vector<ItemValue>> itemValues(const Environment& environment, const modification::Expression& expression,
                                                                bool fields = false) const;

        /// The names of the fields footprints have, and how many have each, in order of the name.
        [[nodiscard]] std::vector<ItemValue> itemFieldNames() const;

        /// The nets the items are on (tracks, vias, zones, graphics, and the pads
        /// and zones of footprints), in order of first use, without the
        /// unconnected net "".  Found by searching the items, and cached until the
        /// content next changes.
        [[nodiscard]] const std::vector<NetName>& nets() const;

        /// See board::Content::embeddedFonts.
        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        /// See board::Content::embeddedFiles.
        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return content().embeddedFiles; }

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        /// @name Finding items
        ///
        /// Each lookup returns an iterator over top-level items, in board order and
        /// without duplicates; the board (and, for net classes, the project) must
        /// outlive it, and changing the board invalidates it.  An item is on a net when it, or (for a footprint) any of its
        /// pads or zones, references that net by name.  Net classes come from the
        /// project's `net_settings`: a net is in a class assigned to it explicitly
        /// or through a matching pattern (a `*`/`?` wildcard, or a regular
        /// expression matching the whole name), and in "Default" when it has no
        /// other class.
        /// @{

        /// The iterator the lookups below return.
        using QueryIterator = ItemIterator<board::Item, board::Item, itemFilter::If<board::Item, std::function<bool(const board::Item&)>>>;

        /// The items on `net`.
        [[nodiscard]] QueryIterator items(const NetName& net) const;
        /// The items on any of `nets`.
        [[nodiscard]] QueryIterator items(std::span<const NetName> nets) const;
        /// The items on a net of `netClass`, under the net settings of `project`.
        [[nodiscard]] QueryIterator items(const NetClass& netClass, const Project& project) const;
        /// The nets the items are on (as nets() gives them) that are in a net
        /// class under the project's net settings, in the order nets() gives.
        [[nodiscard]] std::vector<NetName> nets(const NetClass& netClass, const Project& project) const;
        /// The items on a net of any of `netClasses`, under the net settings of `project`.
        [[nodiscard]] QueryIterator items(std::span<const NetClass> netClasses, const Project& project) const;
        /// Identifiers of no item are skipped.
        [[nodiscard]] QueryIterator items(std::span<const ItemId> ids) const;
        /// The items with any of these UUIDs.  UUIDs of no item are skipped.
        [[nodiscard]] QueryIterator items(std::span<const Uuid> uuids) const;
        /// A copy of the item with this identifier, if there is one.
        [[nodiscard]] std::optional<board::Item> item(const ItemId& id) const;
        /// The top-level item with this UUID (an item inside a footprint is not
        /// matched).
        [[nodiscard]] std::optional<board::Item> item(const Uuid& uuid) const;
        /// The footprints whose reference is exactly `reference`, in board order:
        /// all of them, as several may share one, and none for an empty string.
        /// References are as FootprintInstanceItem::reference(environment) gives
        /// them, so variants apply, and text variables when
        /// `environment.board` is set (Environment::forBoard()).  Each call
        /// works out every footprint's, so to look up many, make a map.  The
        /// pointers are good until the board changes.
        [[nodiscard]] std::vector<const board::FootprintInstanceItem*> footprints(std::string_view reference, const Environment& environment) const;
        /// @}

        /// @name Copper layers
        ///
        /// A layer index is a layer's `id` in the layer table.  Only copper
        /// layers (named `*.Cu`) carry pads; their stack order is their order
        /// in the table.  A footprint has a pad on a layer when one of its
        /// plated pads lists the layer, `*.Cu`, or (for an outer layer)
        /// `F&B.Cu`; a via spans its start and end layers inclusive, or every
        /// copper layer without a `layers` pair.  This is membership of the
        /// padstack: `remove_unused_layers` does not change it (see
        /// copperShapes() for the lands it leaves).
        /// @{

        /// The number of copper layers in the layer table.
        [[nodiscard]] std::size_t copperLayerCount() const;
        /// Whether the item has at least one pad, or via connection, on the layer.
        [[nodiscard]] bool hasPadOnLayer(const board::Item& item, std::uint16_t layerIndex) const;
        /// hasPadOnLayer for each of the layers.
        [[nodiscard]] std::unordered_map<std::uint16_t, bool> hasPadOnLayers(const board::Item& item, const std::vector<std::uint16_t>& layerIndices) const;
        /// @}

        /// @name Copper shapes
        ///
        /// An item's copper on a copper layer is the region its metal covers
        /// there, in board coordinates: closed loops that cross neither
        /// themselves nor each other, outer loops turning from the x axis
        /// toward the y axis and holes the other way, ready for
        /// geo::BRep::united() and the rest.  Curves stay curves: arcs stay
        /// circular unless a footprint's uneven scale stretches them.  A pad's
        /// or via's own drilled hole (see holeShape()) is cut out of its land,
        /// after layer removal has tested the land whole; other items' copper
        /// is not cut by holes they cross.
        ///
        ///  * Segments and arcs are their stroke, round-ended, at their width.
        ///  * Vias are the disc of their size on each layer they span (see
        ///    hasPadOnLayer()), less layer removal (below).
        ///  * Pads, plated or not, are on each copper layer they list, by name,
        ///    as `*.Cu`, or (an outer layer) as `F&B.Cu`.  On each, the pad is
        ///    its padstack's
        ///    record for the layer (`F.Cu`, `B.Cu`, `Inner` or the layer's
        ///    own name, by the padstack's mode), its members defaulting to the
        ///    pad's own, or else the pad's own shape, as hit testing reads them
        ///    (see PadItem): a custom pad is its anchor and its primitives,
        ///    turned and moved with the pad.
        ///    A non-plated pad has no copper on a layer where its drill
        ///    covers its land: a centred circle with a round drill at least
        ///    its size, or a centred oval with an oval drill at least its
        ///    size each way.
        ///  * Graphics are their stroke at its width, round-ended and
        ///    round-cornered, with what they enclose when filled (a filled arc
        ///    or elliptical arc enclosing what its chord cuts off).  An
        ///    outline that crosses itself encloses where it winds.  A dashed
        ///    stroke is its round-ended marks (as Gerber output draws them),
        ///    by the plot settings' dash and gap ratios
        ///    (`dashed_line_dash_ratio`, `dashed_line_gap_ratio`; 12 and 3
        ///    when absent), the pattern starting afresh on each edge and
        ///    running unbroken along one curve, circle or ellipse.  A
        ///    rectangle's edges run from its stored start through (end.x,
        ///    start.y); a rounded rectangle's from the top side, after its
        ///    upper-left corner, round clockwise, each side and corner its own
        ///    edge; a polygon's include its closing edge, each arc record its
        ///    own edge; a circle's starts at its end point and an ellipse's at
        ///    parametric 0°, both running by increasing angle.  Marks and gaps
        ///    are measured along a curve exactly, not along lines through it,
        ///    so `rules.max_error` says nothing of where they fall.  A solid
        ///    fill stays whole inside a dashed outline.  A
        ///    footprint's graphics are drawn on the board, their stroke width
        ///    times the mean of its two scales (to the nanometre), so an
        ///    uneven scale moves their geometry but leaves their strokes,
        ///    dashes and hatches round and even.  A
        ///    hatched rectangle, circle, ellipse or polygon adds round-ended
        ///    marks the stroke's width wide along the lines y = -x + k
        ///    (`hatch`), y = x + k (`reverse_hatch`) or both
        ///    (`cross_hatch`), k a multiple of ten widths in board
        ///    coordinates, each cut to where it is inside the outline by the
        ///    non-zero winding rule; other hatched graphics hatch nothing.  A
        ///    custom pad's primitives are copper geometry, not drawings: their
        ///    strokes are whole and their hatched fills solid.  Line
        ///    endings (`start_shape`, `end_shape`) on a line, an unfilled arc
        ///    or elliptical arc, or a curve cut it back along its centreline
        ///    (a filled arrow by its length, a circle or square by half its
        ///    length, less half the ending's own stroke) before it is dashed,
        ///    and add their copper, never dashed: a filled arrow, ellipse or
        ///    rectangle turned along the line, with no outline (as Gerber
        ///    output draws them), or an open arrow's two sides.  An ending's
        ///    size defaults to five widths of the line, so a zero-width
        ///    line's endings have none unless given one; a footprint's scale
        ///    does not change it.  Arcs' endings face along the arc at its
        ///    ends, curves' along what is left of the curve, and a line of no
        ///    length's along x.  A custom pad's primitives take their endings
        ///    too.
        ///  * In a scaled footprint (its `transform`'s `scale`; a scale that
        ///    is not finite and positive stands as 1), each item keeps its own
        ///    metrics.  Graphics are as above.  A pad is scaled in its own
        ///    axes, by X cos²θ + Y sin²θ across and X sin²θ + Y cos²θ along
        ///    (θ its turn in the footprint), its sizes and offset with it, and
        ///    placed unstretched; a circular pad by the mean scale.  Its
        ///    corner radius and trapezoid deltas keep their stored lengths.
        ///    Its drill scales the same way (an oval in its axes, a circle by
        ///    the mean), which matters only to the hole a removable layer's
        ///    land offers others.  A custom pad's primitives are scaled with
        ///    it in its axes, but their strokes and endings keep their
        ///    stored, round widths.  Text, a text box's or
        ///    table cell's text, and barcode and dimension text are scaled
        ///    across by the x scale and up by the y scale, an explicit
        ///    `thickness` by their mean (to the nanometre); without one the
        ///    pen stays automatic, from the scaled width.  A rectangular text
        ///    box or table cell stays a rectangle: its centre moves, its own
        ///    extents scale by the x and y scales, and it is turned by both
        ///    angles; its text is laid out in it, its margins unscaled, and a
        ///    text box's border is the mean scale times as wide.  A table's
        ///    columns and rows scale by the x and y scales, its border and
        ///    separators keeping their widths.  A dimension's measured points move, its lines, arrows,
        ///    offsets and height keeping their lengths.  A barcode is moved
        ///    and turned only, its symbol and margins keeping their sizes.
        ///  * Text is its glyphs; knocked-out text is its glyphs' box, square
        ///    to the text, grown by the larger of half its pen and a ninth of
        ///    its height (each to the nanometre), less its glyphs.  A text box adds
        ///    its border's stroke, or, knocked out, is its frame grown by
        ///    half that stroke, less its glyphs.  Hidden footprint text has
        ///    none.  Text variables are not expanded.
        ///  * Zones are their fill on the layer (see zoneFills()): a zone that
        ///    has not been filled has none.
        ///  * Footprints are each child's copper, placed by the footprint's
        ///    transform.
        ///  * Code 39 and Code 128 barcodes are their bars, and QR, Micro QR
        ///    and Data Matrix barcodes their dark modules, with their visible
        ///    text's glyphs in the default font, centred 1 mm below the symbol
        ///    (see BarcodeItem); a knockout is its widened box less the bars or
        ///    modules and the glyphs.  Text a symbology cannot hold is taken as the
        ///    symbol rectangle and text band, or the widened box, so its
        ///    copper covers more than a true symbol's would.
        ///  * Dimensions are their construction, as the PCB format describes
        ///    it: extension lines, crossbar (broken around inline text), open
        ///    arrowheads and any inward shafts; leaders and their text frame;
        ///    radial leaders and centre crosses; and centre marks; every line
        ///    round-ended at the style's thickness, with the style's defaults
        ///    for members it lacks.  Their text is the embedded `gr_text`,
        ///    showing the measured value by the format (aligned, orthogonal and
        ///    radial) or a leader's override (by default "Leader"), and, for
        ///    linear dimensions not placed by hand, anchored and turned by the
        ///    construction.
        ///  * Tables are their grid's external border (square-cornered), header
        ///    rule and separators, at their strokes (0.1 when absent, 1 nm when
        ///    zero),
        ///    left out where a merged cell spans them, and each visible cell's
        ///    text wrapped and set in its grid rectangle; a cell's knockout is
        ///    its text's
        ///    box less its glyphs.  The grid is anchored at the first cell's
        ///    centre, turned with it, its sizes from the column widths and row
        ///    heights.
        ///  * Other items (targets, images, reference points, groups, ...) have
        ///    none.
        ///
        /// Conventions chosen by this library, where the format gives none:
        /// Code 39 symbols (ISO/IEC 16388) fill their
        /// symbol rectangle edge to edge, with no quiet zones and with the
        /// optional modulo 43 symbol check character, wide elements three times narrow ones and gaps one
        /// narrow element wide, the bars running its full height; text
        /// outside the basic character set is encoded whole in the optional
        /// full ASCII mode of its Annex A, and text beyond ASCII not at all.  Code 128 symbols (ISO/IEC 15417)
        /// fill theirs the same way, their start, code set and shift
        /// characters chosen by the rules of its Annex E, and each byte from
        /// 128 an FNC4 and the byte less 128.  QR and Micro QR symbols
        /// (ISO/IEC 18004) fill their symbol rectangle edge to edge, a module
        /// its width and height over the modules per side, with no quiet
        /// zone; their data is one segment in the densest mode that holds it
        /// (numeric, alphanumeric, or byte mode with the text's UTF-8 bytes
        /// and no ECI), in the smallest version that holds it at the
        /// barcode's level (a Micro QR symbol's H made at Q, and its L
        /// allowing M1); M1's and M3's final 4-bit data codeword enters the
        /// error correction in its high nibble; and the finder-like-pattern
        /// penalty looks for its light modules within the symbol.  Data
        /// Matrix symbols (ISO/IEC 16022, ECC 200) fill their symbol
        /// rectangle the same way, in the smallest square size that holds
        /// the text in ASCII encodation alone (its bytes as they are, digit
        /// pairs packed, bytes from 128 after an Upper Shift).
        /// Layer removal: under `remove_unused_layers`, a via's land, or a
        /// plated through-hole pad's, is left off a layer unless a track,
        /// routed arc, other via or pad on its net shares some area with it
        /// there (the unconnected net counting as a net, and copper touching
        /// only at a point or along an edge not connecting).
        /// Another via or pad offers only its drilled hole on a layer where
        /// its land is conditional: every layer under `remove_unused_layers`,
        /// and all but its span's ends under `keep_end_layers` or
        /// `start_end_only` (a land kept by `zone_layer_connections` is still
        /// conditional).  A via keeps its span's ends with
        /// `keep_end_layers` (its `start_end_only` decides alone); a pad its
        /// F.Cu and B.Cu lands.  Both keep the layers in
        /// `zone_layer_connections`; a zone alone connects nothing.  A
        /// removable via's hole is a disc of its drill; a pad's its drill's
        /// disc or slot, turned with it but not moved by the drill's offset.
        /// The setting does nothing on SMD, connector and non-plated pads.
        /// Each land is tested only against the copper near it, found through
        /// an index of the board's tracks, vias and pads that is built when
        /// first needed and kept until the content next changes.
        /// Approximations: with no application
        /// context, dimension values use a full stop as the decimal separator
        /// and millimetres for automatic units, as the format advises.
        /// Text variables: text, text boxes, table cells (before wrapping),
        /// footprint text and fields, barcodes (before encoding) and
        /// dimension text are drawn with their variables expanded as the PCB
        /// format resolves them: local values first (`LAYER`, the layer drawn
        /// on, and in table cells `ROW`, `COL` and `ADDR`), then a
        /// footprint's (its fields, with the overrides of
        /// Environment::variant, `REFERENCE`, `VALUE`, `LAYER`,
        /// `FOOTPRINT_LIBRARY`, `FOOTPRINT_NAME`, the `EXCLUDE_FROM_*` and
        /// `DNP` strings, the pad lookups `NET_NAME`, `SHORT_NET_NAME`,
        /// `NET_CLASS` (with a project) and `PIN_NAME`, and its display
        /// properties as `PROPERTY.NAME`), then as expandTextVariables() does.
        /// The stored text keeps its variables, so the copper follows them
        /// when they change.  `PROPERTY.Component_Class` is componentClasses()
        /// joined by commas, unresolved when those are undecided.  Both
        /// fail with ErrorCode::InvalidArgument when
        /// `layer` is no copper layer of the board, and with text's errors (see
        /// qicad::Text::brep).
        /// @{

        /// The copper of `item` on `layer`, a part at a time: one for the item
        /// itself, or one for each child of a footprint with copper there.
        /// An item with none there gives none.
        ///
        /// Without `undrawn`, the first part that cannot be drawn (its text in
        /// a font that is not found, say) fails the call.  With it, each such
        /// part is left out and added to `undrawn`, which is not cleared, and
        /// the rest are given as ever: a footprint's child alone, but the whole
        /// of a table or dimension whose text fails.
        [[nodiscard]] Result<std::vector<board::CopperShape>> copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                           std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As copperShapes(item, layer, environment), zones taking their fills
        /// from `fills` rather than from zoneFills().
        [[nodiscard]] Result<std::vector<board::CopperShape>> copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                           const board::ZoneFills& fills,
                                                                           std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As copperShapes(item, layer, environment), but with `holes` saying
        /// whether each land has its own hole taken out.  Undrilled, lands are
        /// as Gerber export plots them, with no notch where a drill reaches
        /// their edge, as on a castellated pad.  Nothing else changes: lands
        /// are removed from layers as ever, openings in a custom pad's own
        /// shape stay, and a non-plated pad whose drill covers its land still
        /// has none.
        [[nodiscard]] Result<std::vector<board::CopperShape>> copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                           board::LandHoles holes,
                                                                           std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As copperShapes(item, layer, environment, holes), zones taking their
        /// fills from `fills` rather than from zoneFills().
        [[nodiscard]] Result<std::vector<board::CopperShape>> copperShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                           const board::ZoneFills& fills, board::LandHoles holes,
                                                                           std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// What `item` makes on any layer of the board, `layer`, a part at a
        /// time as copperShapes() gives them: on a copper layer exactly
        /// copperShapes().  On another layer, each item drawn there as the
        /// rules above draw it on copper (graphics, text, zones' fills,
        /// barcodes, tables and dimensions on that layer), with no layer
        /// removal and no holes drilled; and pads listing the layer by name,
        /// or a mask layer as `*.Mask`, at their land on their side's outer
        /// copper (`F.Cu` for a layer named `F.*`, `B.Cu` otherwise), a
        /// non-plated pad's land there even where its drill covers it.
        ///
        /// On a mask layer these are the openings in the mask:
        ///  * each pad's land is grown by its margin: what the
        ///    `solder_mask_expansion` rules of `rules` give it, when they give
        ///    the constraint at all (the `opt` of the one selecting it, else
        ///    0), else the pad's, its footprint's or the board's
        ///    `pad_to_mask_clearance` (0 for a pad on technical layers alone);
        ///  * each via reaching the side's outer copper and not tented there
        ///    (see protection()) opens its land grown by the board's margin;
        ///  * tracks, routed arcs and graphics naming the mask besides their
        ///    outer copper open that copper grown by theirs: the rules', else
        ///    their own, else the board's.
        /// On a paste layer these are the stencil's apertures, each pad's land
        /// grown by its paste margins along its own axes, mx = A + W r and
        /// my = A + H r (each ratio term to the nanometre; A the
        /// `solder_paste_abs_margin` rule or the pad's, footprint's or board's
        /// absolute margin, r the `solder_paste_rel_margin` rule or their
        /// ratio, W × H the pad's size), each at least minus half its side but
        /// on a custom pad.  Equal margins, a trapezoid or a custom pad: the
        /// land offset by mx.  Else the land resized, a rectangle rounded by a
        /// positive mx, a rounded rectangle keeping its radius ratio, an oval
        /// its round ends (a chamfered rectangle loses its chamfers).
        ///
        /// Rules select only items on this board.  With margin rules each call
        /// goes over the whole board to apply them, so for a whole layer use
        /// layerShape().  Fails with ErrorCode::InvalidArgument when `layer`
        /// is no layer of the board, and with text's errors, unless `undrawn`
        /// is given to take them as copperShapes() does.
        [[nodiscard]] Result<std::vector<board::CopperShape>> layerShapes(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                          const CustomRules* rules,
                                                                          std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As layerShapes(item, layer, context.boardEnvironment(*this), the
        /// context's rules), which is quicker for many items when given one
        /// environment for them all.
        [[nodiscard]] Result<std::vector<board::CopperShape>> layerShapes(const board::Item& item, const std::string& layer, const ProjectContext& context,
                                                                          std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// Everything on `layer` as manufactured, in board coordinates: every
        /// item's layerShapes() united.  On a mask layer, its openings, with any
        /// web of mask between them narrower than `solder_mask_min_width`
        /// taken out as Gerber export takes it out (see exportGerbers()).
        /// On a copper layer each land has its own hole drilled,
        /// but copper of other items crossing a hole still covers it: take away
        /// holeShape() for what drilling leaves.  Fails as layerShapes() does.
        ///
        /// With `undrawn`, what cannot be drawn is left out and added to it in
        /// board order, and the shape is what the board without it gives, webs
        /// taken out included: empty when nothing there can be drawn.  It is not
        /// cleared, so one list can serve several layers.  That is for showing a
        /// board: made from, it would lack what the list says, so the exports
        /// and design rule checks never leave anything out this way.
        [[nodiscard]] Result<geo::BRep2d> layerShape(const std::string& layer, const Environment& environment, const CustomRules* rules,
                                                     std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As layerShape(layer, context.boardEnvironment(*this), the context's rules).
        [[nodiscard]] Result<geo::BRep2d> layerShape(const std::string& layer, const ProjectContext& context,
                                                     std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// The copper of `item` on `layer`, its parts (copperShapes()) joined into one shape.
        [[nodiscard]] Result<geo::BRep2d> copperShape(const board::Item& item, const std::string& layer, const Environment& environment,
                                                      std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// As copperShape(item, layer, environment), with `holes` as
        /// copperShapes() has it.  Where an item's parts overlap, as two pads
        /// of a footprint may, drilled lands let another's copper cover a hole.
        [[nodiscard]] Result<geo::BRep2d> copperShape(const board::Item& item, const std::string& layer, const Environment& environment,
                                                      board::LandHoles holes, std::vector<board::UndrawnItem>* undrawn = nullptr) const;
        /// The holes drilled through `item` on the copper layer `layer`, in
        /// board coordinates: a via's drill on each layer it spans, and each
        /// pad's drill, plated or not, on every layer, a disc or a slot
        /// turned with the pad and centred on it whatever the drill's offset
        /// (scaled as copperShapes() scales it).  Backdrills do not widen
        /// them.  Fails with ErrorCode::InvalidArgument when `layer` is no
        /// copper layer of the board.
        [[nodiscard]] Result<geo::BRep2d> holeShape(const board::Item& item, const std::string& layer) const;

        /// Every hole drilled through the board, in board order, as holeShape()
        /// draws them: a via's on the layers it spans, and a pad's, plated or
        /// not, through the whole board, centred on the pad whatever the
        /// drill's offset and scaled as copperShapes() scales it.  Left out, as
        /// there, are vias naming a layer the board does not have, and drills
        /// of no size (exportDrill() gives such a via its net class's).
        /// Backdrills, tertiary drills and post-machining are not among them:
        /// they are the via's or pad's own members.
        [[nodiscard]] std::vector<board::DrilledHole> drilledHoles() const;
        /// @}

        /// @name The board as made
        /// @{

        /// The region Edge.Cuts encloses, in board coordinates: the shapes
        /// there, footprints' included, by their centre lines, closed shapes as
        /// they are and the rest joined end to end into loops where their ends
        /// meet within `joinTolerance`, in mm.  A loop inside another cuts it
        /// out, and one inside that adds back.  A fault for each run that does
        /// not close, each loop that crosses itself, each two that cross or are
        /// the same, or for there being no shapes at all; what is at fault is
        /// left out, and the region is what the other loops enclose.  Where
        /// several lines meet the order of the items does not matter: a line
        /// that leads nowhere is left out, and of several ways round the one
        /// enclosing most is the loop.
        ///
        /// Zone fills and design rule checks take an outline with any fault as
        /// none, as KiCad does; the exports take the region.
        [[nodiscard]] board::Outline outline(double joinTolerance = 0.01) const;
        /// The stored stackup, or with no layers stored the default for this
        /// board: from the front, its mask layers 0.01 mm thick, its copper
        /// 0.035 mm, and dielectrics sharing the rest of its thickness (1.6 mm
        /// if it gives none) equally, core, prepreg and so on alternately.  A
        /// default gives no materials, permittivities or loss tangents, as the
        /// format gives none.
        [[nodiscard]] board::Stackup effectiveStackup() const;
        /// How `via` is protected: by its own settings, else the board's
        /// defaults, else not at all, so open.  In a board read from before
        /// board::versions::viaProtectionDefaults only tenting is inherited.
        [[nodiscard]] board::ResolvedViaProtection protection(const board::ViaItem& via) const;
        /// @}

        /// @name Changing items
        ///
        /// modifyItems() takes the expressions of Board/ItemModification.hpp, as
        /// a predicate and in a transform, which read each item of any type,
        /// placed footprints with the text variables they show:
        ///
        ///     Result<board::ItemModificationReport> report = board.modifyItems(environment,
        ///         *board::parseItemPredicate("@footprint ~~ 'Resistor_SMD:R_0603.*'"),
        ///         *board::parseItemTransform("[@footprint = 'Resistor_SMD:R_0402_1005Metric', @locked = true]"));
        ///     board.write("board.kicad_pcb");
        ///
        /// Moving a group or generated item (setting `@startX`, `@startY`,
        /// `@centreX` or `@centreY`) moves its members, after every item has
        /// been changed.
        ///
        /// A footprint replaced (by `@footprint`, `@library` or `@name`, even to
        /// the library ID it has) takes its new content from
        /// `environment.footprintLibraries`, and keeps what belongs to it on the
        /// board, as `docs/Footprint File Format.md` allows (our convention
        /// where it leaves the choice to the tool):
        ///
        ///  * Its UUID, placement, side, scale, lock, `placed`, schematic link
        ///    (`path`, `sheetname`, `sheetfile`), component classes, variants,
        ///    and its `attr` flags `board_only`, `exclude_from_pos_files`,
        ///    `exclude_from_bom`, `exclude_from_sim` and `dnp`.
        ///  * Every field, with its text and UUID.  One the new footprint has
        ///    too takes its position, layer, effects and visibility from there,
        ///    on the footprint's side; one it has not keeps its own.  The new
        ///    footprint's other fields are added.
        ///  * Its pads' nets, pin functions and pin types, and their UUIDs:
        ///    each new pad with a number takes those of the old pad of its
        ///    number, pads of one number matched in document order; a pad with
        ///    no copper takes no net.  Other new pads have none, and old pads
        ///    with no counterpart are gone (a warning for each that had a net).
        ///
        /// Everything else comes from the library: graphics, pads, zones, the
        /// other `attr` flags, description, keywords, height, overrides, net
        /// ties, models, embedded files and the rest.  The library's own
        /// board-instance members are ignored, and copper children other than
        /// pads are on no net.  Every new child is given a new UUID, which its
        /// groups and constraints are remapped to; a design rule exclusion of
        /// `environment.project` naming an old child that is gone is warned of.
        ///
        /// The board is changed in one transaction named "Modify items".
        /// @{

        /// Changes every item `predicate` passes, or replaces a footprint, as
        /// `transform` says, each expression read against the item as it was:
        /// see Board/ItemModification.hpp.  `environment` supplies the fonts,
        /// the footprint libraries and the project (for `netClass` and
        /// `@netClass`, the text variables and the exclusions); its `board` is
        /// this board.  Fails with ErrorCode::InvalidArgument, naming the
        /// item, as modification::compile() and modification::assignments()
        /// do, for a value an attribute cannot take (as the attribute's
        /// description says: a footprint's side not `F.Cu` or `B.Cu`, a scale
        /// of 0, an unknown zone connection, an embedded model with no file,
        /// ...), and for a replacement with no libraries or that cannot be
        /// found.  When it fails nothing has changed.
        [[nodiscard]] Result<board::ItemModificationReport> modifyItems(const Environment& environment, const modification::Predicate& predicate,
                                                                        const modification::Transform& transform);
        /// @}

        /// @name Updating from the schematic
        ///
        /// Forward annotation, as `docs/Schematic and Board Synchronization.md`
        /// describes it, from the native board-transfer netlist of the
        /// schematic (Schematic::netlist(), netlist::Format::KiCad):
        ///
        ///     Result<board::SchematicUpdateReport> report = board.updateFromSchematic(schematic, environment);
        ///     board.write("board.kicad_pcb");
        ///
        /// A footprint matches the component one of whose units its `path`
        /// names (the component's sheet path, then the unit's UUID), or with
        /// SchematicUpdateOptions::relinkByReference the one whose reference is
        /// its `Reference`, ignoring case (a reference two components or two
        /// footprints share relinks nothing: our convention).  A component's
        /// footprints are those of its library IDs: the base assignment, then
        /// each variant's different `Footprint` field (the variants'
        /// alternatives).  A linked footprint of one of those IDs is kept.  A
        /// missing base assignment takes another linked footprint: replaced,
        /// as modifyItems() replaces one, when the options allow, else kept
        /// with its own ID.  A missing alternative is added from
        /// `environment.footprintLibraries`, every child with a new UUID, as
        /// is a missing base assignment with none to take; it goes in the
        /// middle of the page of an empty board (one with no items but
        /// groups), else 10 mm below the middle of the bottom of the board's
        /// edges, else below the origin.  Those added are laid out by our own
        /// convention (KiCad's interactive update packs them by sheet, and a
        /// file-only one chooses its own way): each other part joins the IC
        /// or connector it has the cheapest route to through the schematic
        /// (wires, components passed, labels by their reach, and distance; by
        /// nets alone from updateFromNetlist()), and is placed round it in
        /// rounds (each the parts joined to those placed, whatever their nets
        /// carry, a side's from its middle out),
        /// its pad as near the pin it joins as room allows, courtyards
        /// touching; the groups keep their ICs' places on their pages (a
        /// multi-unit IC where its units but auxiliary and power ones are on
        /// average), each page's spread by a factor of its own until none
        /// overlap, and the pages' layouts one above another (in rows from
        /// updateFromNetlist()).  The whole, by all it draws, is
        /// centred on that point of an empty board, else hung below it,
        /// centred across.  Footprints
        /// left over are deleted when the options replace or delete footprints,
        /// but not `board_only` ones.
        ///
        /// Each footprint kept, replaced or added then takes its component's
        /// reference, value (`~` too), path (the component's first unit's),
        /// `sheetname` (the human sheet path, else the `Sheetname` property)
        /// and `sheetfile` (the `Sheetfile` property), its footprint filters
        /// (a bare `ki_fp_filters` property), its `dnp` and `exclude_from_bom`
        /// flags, its component classes and its units; and with updateFields
        /// its `exclude_from_pos_files` flag, its jumper settings and its fields
        /// (an empty one too; a new one hidden on its side's Fab layer, at
        /// the anchor and the footprint's angle, with the project's Fab text
        /// size, thickness, italic and keep-upright: 1.0 mm, 0.15 mm, not
        /// italic and upright by default, but not upright with no project).  An alternative is DNP, takes its fields and
        /// flags from the first variant selecting it, and holds those
        /// variants' overrides (but `Footprint`); the base holds the others';
        /// each of a set of alternatives is DNP in the variants not selecting
        /// it.  A pad whose number has a node takes its pin type, and with
        /// copper its net and pin function; any other has none.
        ///
        /// Copper follows its pads: tracks and vias joined, with pads, where
        /// their copper touches on a layer, take the one net the pads among
        /// them now have, pads with no net, and free ones (pin type `free`, on
        /// a net whose short name begins `unconnected-(`), having no say;
        /// joined to pads of several, they are left (and warned of if one
        /// changed); joined to none with a say, they all take the first net
        /// (in the board's order) one of them or their pads has.  A free via
        /// keeps its net.  A copper zone on a net the netlist lacks, unless
        /// the netlist has a net its name begins with, takes the new net of
        /// the first pad (in the board's order) now on another net whose land
        /// its stored fill touches or holds the anchor of on a layer they
        /// share; if that pad now has none, or there is none, the net that
        /// net's pads last went to; a via left on such a net takes that.  What cannot be given a net is
        /// warned of.
        ///
        /// Groups (SchematicUpdateOptions::groupFootprints) are matched by
        /// UUID: a bare one as it is, a path (sheet path, then the group's
        /// UUID) the version 5 UUID (nameBasedUuid()) of its canonical form in
        /// the namespace 8b8b58e2-3d21-4a24-9dcf-42e0f14001a2, so each use of
        /// a sheet has its own.  A new one takes it, with the group's name and
        /// library link.  Every footprint of a component joins its group and
        /// leaves any other; a nested group is a member by the UUID of its
        /// path, one of a single element taken as a bare UUID (so a nested
        /// group of the root sheet is not linked, as in KiCad).  A group left
        /// with fewer than two members is removed.  The board's list of variants is made the
        /// netlist's, the first item when new, and is removed when empty.
        ///
        /// The board is changed in one transaction named "Update PCB from
        /// schematic", unless nothing differs or it is a dry run.
        /// @{

        /// Updates this board from the native netlist of `schematic` under
        /// `environment` (its variant and footprint libraries): see above.
        /// Fails as Schematic::netlist() does, and as updateFromNetlist().
        [[nodiscard]] Result<board::SchematicUpdateReport> updateFromSchematic(const Schematic& schematic, const Environment& environment,
                                                                               const board::SchematicUpdateOptions& options = {});

        /// Updates this board from `netlist`, a native board-transfer one,
        /// as above.  `environment` supplies the footprint libraries, the
        /// fonts and the project.  Fails with ErrorCode::InvalidArgument for a
        /// generic (XML) netlist, and when replacing a footprint fails (one on
        /// the back holding children read in a legacy frame); a footprint the
        /// libraries lack is a warning.  When it fails nothing has changed.
        [[nodiscard]] Result<board::SchematicUpdateReport> updateFromNetlist(const netlist::Netlist& netlist, const Environment& environment,
                                                                             const board::SchematicUpdateOptions& options = {});
        /// @}

        /// @name Drawing
        ///
        /// A PDF of A4 landscape pages, drawn in the styles of
        /// `environment.stylesheet` (`stylesheet` below): one for each of
        /// `stylesheet.drawing`'s layer groups in order (each copper layer
        /// alone, in board order, when it has none), titled with the group's
        /// primary layer in its colour.  The primary layer only annotates the
        /// page: it is drawn in its place among the others.  Each page is
        /// filled with the background style's colour, then the board area (the
        /// Edge.Cuts region, see outline(), when the board has one)
        /// in the board area style's colour, then the group's layers are drawn
        /// in reverse, its last layer first, so its first is on top; a layer
        /// the board lacks is left out.  Each copper layer's copper
        /// (copperShapes()) is filled in the layer's style colour, vias in the
        /// via style (either in its net's colour when the drawing settings
        /// colour by net), then its holes (holeShape()) in the non-plated hole
        /// style for footprints whose drilled pads are all non-plated and in
        /// the background style otherwise.  Each other layer's shapes
        /// (layerShapes(), but before any margins, and with no vias or exposed
        /// copper on a mask layer) are filled in the layer's style colour, a
        /// footprint's reference and value on F.SilkS or B.SilkS in the
        /// stylesheet's silkscreen override when it has one; when the drawing
        /// settings trim silkscreen, each silkscreen layer's shapes are first
        /// cut by its side's mask shapes.  A style with any fill is filled
        /// (hatches are filled solid), and one without is stroked at its
        /// width; only vias follow this, other shapes being areas already.
        /// Over each layer's shapes, every zone listing the layer (by name,
        /// `*.` suffix or `F&B.` pair) has its outline (its polygons as drawn,
        /// not its fill) stroked 0.05 mm wide in the layer's style colour
        /// (in its net's colour when the drawing settings colour by net).
        /// A band 0.75 mm wide just inside the outline is hatched in the same
        /// strokes along slope -1, with 0.4 mm clear between neighbours,
        /// clipped to the band.
        /// Over the layers of each page that has a copper layer, and under its
        /// labels, is the rats nest, unless the drawing settings leave it out:
        /// a line in the rats nest style for each `unconnected_items` link
        /// checkDesignRules() finds in the copper and fills drawn, whichever
        /// layers its ends are on and whether or not the project excludes it.  A
        /// link between two places one above the other, which a via would make,
        /// is a ring 0.5 mm across.
        /// Everything is mapped by the drawing transform, then scaled to fit
        /// everything drawn on every page, and the board area, inside a
        /// half-inch margin at one scale.
        ///
        /// When the drawing settings ask for the worksheet, each page is
        /// instead the board's paper (its `paper`, A4 landscape without one;
        /// see detail::paperSize for the named sizes) at full size, the
        /// drawing transform's millimetres the paper's from its top-left
        /// corner, and the worksheet is drawn first, under the board area and
        /// everything else: the project's drawing sheet
        /// (`pcbnew.page_layout_descr_file`) when it names one that can be
        /// read, none when it names `empty.kicad_wks`, and the stylesheet's
        /// when it names none or one that cannot be found.  It is drawn in
        /// the worksheet-lines style as detail::WorksheetPainter describes,
        /// its text expanded as expandTextVariables() expands it with these
        /// first: `#` the page's number and `##` the page count, `LAYER` the
        /// page's primary layer, `PAPER` the paper's name, `SHEETNAME` empty
        /// and `SHEETPATH` `/` (a board has no sheets: this library's
        /// convention), and `KICAD_VERSION` this library's name and version.
        /// Zones are first refilled, on a copy of the board, when the drawing
        /// settings ask, under `environment` (its board replaced by the copy)
        /// and the custom `rules` (null: none), which change nothing else drawn.
        /// `environment` gives the fonts, text variables
        /// and project; its board is replaced by this one (or the copy), and
        /// its variant by the drawing settings' when they name one.
        ///
        /// Each footprint on a side `footprintPopups` sets gets, on every
        /// page, a borderless annotation over its bounding box showing its
        /// reference and value as stored.
        ///
        /// Not drawn yet: mask and paste margins (pads are drawn on those
        /// layers at their land); the grid;
        /// courtyard overlaps, DRC markers, locked-item boxes, DNP markers, pad
        /// names and track net names.
        ///
        /// Fails with ErrorCode::InvalidArgument when a layer group's primary
        /// layer is outside the group, or there are no pages to draw; with the
        /// errors of refilling, copperShapes() and layerShapes(); and, writing,
        /// ErrorCode::IoError.
        /// @{

        /// The PDF file itself, under `rules` (none: no custom rules).
        [[nodiscard]] Result<std::vector<std::uint8_t>> pdfData(const Environment& environment, const CustomRules* rules,
                                                                FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// As pdfData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> pdfData(const ProjectContext& context,
                                                                FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// Write pdfData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportPdf(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules,
                                             FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// As exportPdf() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportPdf(const std::filesystem::path& outPath, const ProjectContext& context,
                                             FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;

        /// The pages of pdfData() as a DSC-conforming PostScript (Level 2)
        /// document, drawn the same but for these differences: circular arcs
        /// are drawn exactly with `arc` and `arcn`; PostScript has no opacity,
        /// so see-through shapes (zone fills) are drawn opaque; and there are
        /// no footprint popups.
        ///
        /// Fails with pdfData()'s errors.
        [[nodiscard]] Result<std::vector<std::uint8_t>> postScriptData(const Environment& environment, const CustomRules* rules) const;
        /// As postScriptData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> postScriptData(const ProjectContext& context) const;
        /// Write postScriptData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportPostScript(const std::filesystem::path& outPath, const Environment& environment,
                                                    const CustomRules* rules) const;
        /// As exportPostScript() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportPostScript(const std::filesystem::path& outPath, const ProjectContext& context) const;

        /// Page `page` (from 0) of pdfData() as an SVG of the page's size in
        /// points, drawn the same but for these differences: arcs, circular
        /// and elliptical, are drawn exactly; each label glyph is a path in
        /// `<defs>` placed by `<use>`; and each footprint popup is a `<title>` of a
        /// transparent box over the footprint, shown on hover.
        ///
        /// Fails with pdfData()'s errors, and with ErrorCode::InvalidArgument
        /// when `page` is past the last page.
        [[nodiscard]] Result<std::vector<std::uint8_t>> svgData(const Environment& environment, const CustomRules* rules, std::size_t page = 0,
                                                                FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// As svgData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> svgData(const ProjectContext& context, std::size_t page = 0,
                                                                FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// Write svgData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportSvg(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules,
                                             std::size_t page = 0, FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;
        /// As exportSvg() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportSvg(const std::filesystem::path& outPath, const ProjectContext& context, std::size_t page = 0,
                                             FootprintPopupStyle footprintPopups = FootprintPopupStyleNone) const;

        /// Page `page` (from 0) of the drawing pdfData() makes, painted into
        /// pixels by this library at `dotsPerInch` as a PDF viewer paints it,
        /// and written as an 8-bit RGBA PNG the page's size at that
        /// resolution, rounded up.  The page is clear where nothing is drawn.
        /// Shapes are filled by the non-zero winding rule and antialiased:
        /// each pixel takes the share of it covered, found exactly across the
        /// row along sixteen lines down it.  Strokes thinner than a pixel are a
        /// pixel wide, as viewers draw them.  The page's title, which the PDF
        /// leaves to the viewer's Helvetica, is set in the Helvetica
        /// `environment` finds, or the default font where it finds none.
        ///
        /// Fails with pdfData()'s errors; with ErrorCode::InvalidArgument when
        /// `page` is past the last page or `dotsPerInch` is not above 0 and at
        /// most 10000; with ErrorCode::RenderingFailed when the page would have
        /// more than 2^28 pixels; and, writing, ErrorCode::IoError.
        [[nodiscard]] Result<std::vector<std::uint8_t>> pngData(const Environment& environment, const CustomRules* rules, std::size_t page = 0,
                                                                double dotsPerInch = 300) const;
        /// As pngData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> pngData(const ProjectContext& context, std::size_t page = 0, double dotsPerInch = 300) const;
        /// Write pngData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportPng(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules,
                                             std::size_t page = 0, double dotsPerInch = 300) const;
        /// As exportPng() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportPng(const std::filesystem::path& outPath, const ProjectContext& context, std::size_t page = 0,
                                             double dotsPerInch = 300) const;
        /// @}

        /// @name Drill maps
        ///
        /// A drill map draws a mark on each hole it selects, and the board's
        /// outline (its own and its footprints' Edge.Cuts shapes), all moved by
        /// its offset and stroked at the width of the setup's
        /// drill_symbol_profile (0.15 mm without one).  Pad holes, plated or
        /// not, are on the span F.Cu to B.Cu without flags, vias on their own
        /// layers, and via backdrills on theirs with the backdrill flag; `all`
        /// selects every one, and a specific span those with the same layers
        /// and flags.  Each hole's mark is its group's under the profile:
        /// frozen assignments first, then the remaining groups in order by the
        /// profile's default marks.  Shape marks are drawn exactly; guide
        /// crosses run `size` either side of the hole; outlined slots are
        /// stroked ovals of the hole's size.  Approximations: letter and size
        /// text marks are taken as the square of side `size` (the stroke font
        /// is not laid out).  Both fail with ErrorCode::InvalidArgument when
        /// `id` is no drill map on this board.
        /// @{

        /// The smallest axis-aligned box containing the drill map's marks and
        /// outline; the empty box at its offset when it has neither.
        [[nodiscard]] Result<geo::Box2d> drillMapBoundingBox(ItemId id, const Environment& environment) const;
        /// Whether `point` lies on one of the drill map's marks or its outline.
        [[nodiscard]] Result<bool> drillMapHitTest(ItemId id, const Environment& environment, const Point2d& point) const;
        /// @}

        /// @name Manufacturing exports
        ///
        /// Gerber plots, as docs/Gerber Export.md describes them, written by
        /// gerber::Writer.  Each file is one base layer's image in board
        /// millimetres, y turned upward, from board (0, 0) or with
        /// `useAuxOrigin` the setup's auxiliary origin, with its common layers'
        /// images after it (those already in it left out), at `precision`.
        /// Its X2 header gives the generation software, the creation date,
        /// `.SameCoordinates`, `.FileFunction` (`Copper,Ln,Top|Inr|Bot`,
        /// `Soldermask,Top|Bot`, `Legend`, `Paste`, `Glue`, `Profile,NP`,
        /// `AssemblyDrawing` for F.Fab and B.Fab, else `Other,User`) and
        /// `.FilePolarity` (negative for solder mask, else positive).
        ///
        /// A layer's image is what layerShapes() gives each item on it, but:
        ///  * on copper, pads and vias keep their lands whole, undrilled (layer
        ///    removal still applies), and tracks and routed arcs are drawn by a
        ///    round aperture of their width;
        ///  * a land that is a circle, or a rectangle or obround square to the
        ///    axes, is flashed with that standard aperture; every other part is
        ///    a region (G36), its curves exact (circular arcs as G02/G03);
        ///  * on a mask layer with a nonzero `solder_mask_min_width`, the
        ///    openings are healed, which makes them layerShape(): each grown by
        ///    half the web less 1 nm (a zone's fill with chamfered joins) and
        ///    made polygons to within `rules.max_error`, united, shrunk by as
        ///    much with chamfered joins and united with the openings;
        ///  * with `subtractMaskFromSilk`, silkscreen less its side's mask
        ///    image as above;
        ///  * footprint references and values (their fields, and text showing
        ///    `${REFERENCE}` or `${VALUE}`) only as `plotReferences` and
        ///    `plotValues` allow;
        ///  * on F.Fab and B.Fab, a DNP footprint (under the variant) on that
        ///    side has nothing with `hideDnpOnFab`, else with
        ///    `crossoutDnpOnFab` the two diagonals of the box round its
        ///    courtyard (else round its pads and graphics) added, and with
        ///    `sketchPadsOnFab` each footprint's pads on that side's outer
        ///    copper add their outlines, 0.1 mm wide.  The cross is the two
        ///    diagonals of the rectangle, square to the footprint, round its
        ///    courtyard (else its pads and graphics), as wide as the project's
        ///    `fab_line_width` (0.1 mm without one).
        /// With `netlistAttributes`, flashes and regions on copper carry their
        /// `.AperFunction` (ViaPad, ComponentPad, SMDPad,CuDef, ConnectorPad,
        /// HeatsinkPad, CastellatedPad, WasherPad for non-plated, Conductor,
        /// NonConductor) and objects their `.N` net, `.P` pad (reference and
        /// number) and `.C` component.
        ///
        /// Not supported yet: the worksheet (`plot_drawing_sheet`), pad
        /// numbers, sketched DNP artwork and the job's text-variable overrides.
        ///
        /// Both fail with ErrorCode::InvalidArgument when `baseName` is empty
        /// (exportGerbers()), `precision` is not 5 or 6, or the selection
        /// leaves no layer (exportGerber()); with the errors of refilling and
        /// layerShapes(); and, writing, ErrorCode::IoError.
        /// @{

        /// One file of `layer`'s image and its common layers', as exportGerbers()
        /// writes it.
        [[nodiscard]] Result<std::string> gerberData(const std::string& layer, const Environment& environment, const CustomRules* rules,
                                                     const board::GerberOptions& options = {}) const;
        /// As gerberData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::string> gerberData(const std::string& layer, const ProjectContext& context,
                                                     const board::GerberOptions& options = {}) const;
        /// A file for each selected layer of the board.  The layers are
        /// `options.layers`, every layer when none, in the fixed order F.Cu, inner copper by number,
        /// B.Cu, F/B.Adhes, F/B.Paste, F/B.SilkS, F/B.Mask, Dwgs.User,
        /// Cmts.User, Eco1.User, Eco2.User, Edge.Cuts, Margin, F/B.CrtYd,
        /// F/B.Fab, then User.N by number, in `directory` (made if missing),
        /// named `BASENAME-LAYER.EXT` (LAYER its display name, characters a
        /// file name cannot hold, `%` and `.` made `_`; EXT `gbr`, or with
        /// `protelExtensions` `gtl`, `gbl`, `gN` and the rest), and with
        /// `createJobFile` the Gerber job file `BASENAME-job.gbrjob`.
        /// Returns the files written, in that order.
        [[nodiscard]] Result<std::vector<std::filesystem::path>> exportGerbers(const std::filesystem::path& directory, const Environment& environment,
                                                                               const CustomRules* rules, const board::GerberOptions& options) const;
        /// As exportGerbers() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::filesystem::path>> exportGerbers(const std::filesystem::path& directory, const ProjectContext& context,
                                                                               const board::GerberOptions& options) const;
        /// One file at `path` of every layer `options.layers` selects
        /// together, the first the primary layer (`pcb export gerber`).
        [[nodiscard]] Result<void> exportGerber(const std::filesystem::path& path, const Environment& environment, const CustomRules* rules,
                                                const board::GerberOptions& options) const;
        /// As exportGerber() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportGerber(const std::filesystem::path& path, const ProjectContext& context,
                                                const board::GerberOptions& options) const;

        /// Drill files, as docs/Drill Export.md describes them, written by
        /// excellon::Writer (or gerber::Writer with `Format::Gerber`).  Each
        /// via's drill (with none positive, its effective net class's
        /// `via_drill` or `microvia_drill` under `environment.project`, else
        /// the Default class's, else 0.3 or 0.1 mm) and each drilled pad's
        /// (plated unless `np_thru_hole`)
        /// is a hit, and each via's backdrill and tertiary drill one of its
        /// own, non-plated, from its start layer to its end; a pad's are not
        /// exported.  Through holes go to `BASENAME.drl` (or `-PTH.drl` and
        /// `-NPTH.drl` when not combined, both always written), each other
        /// plated span to `BASENAME-TOP-BOTTOM.drl` (front, in1, ..., back)
        /// when it has holes, and each backdrill span to
        /// `BASENAME_Backdrills_Drill_START_END.drl` (one-based positions) and
        /// its compatibility copy `BASENAME-TOP-BOTTOM-backdrill.drl`.  Tools
        /// and hits are ordered by plating, cutter diameter, purpose (through
        /// via, partial via, backdrill, plated pad, castellated, press-fit,
        /// non-plated) and position, round hits before slots; each tool
        /// carries its purpose as a `TA.AperFunction` comment.  In Gerber
        /// format the files are `-drl.gbr`, plated and non-plated always
        /// apart, empty ones left out; slots are drawn by a round aperture.
        ///
        /// Not supported yet: drill maps, and the Gerber via-protection
        /// (IPC-4761) files.
        ///
        /// Fails with ErrorCode::InvalidArgument when `baseName` is empty or
        /// `gerberPrecision` is not 5 or 6; and, writing, ErrorCode::IoError.
        /// Returns the files written.
        [[nodiscard]] Result<std::vector<std::filesystem::path>> exportDrill(const std::filesystem::path& directory, const Environment& environment,
                                                                             const board::DrillOptions& options) const;
        /// @}

        /// @name Assembly files
        ///
        /// Assembly files, the bill of materials and the placement
        /// (pick-and-place) file, laid out as a vendor's assembly profile
        /// says (docs/Assembly Profile Format.md), for the footprints it
        /// includes, their text and attributes under `environment.variant`.
        ///
        /// All fail with ErrorCode::InvalidArgument when the profile has no
        /// such section (or `baseName` is empty, exporting), with
        /// ErrorCode::InvalidValue when a footprint's rotation correction is
        /// not a number, and, writing, ErrorCode::IoError.
        /// @{

        /// The BoM's text.
        [[nodiscard]] Result<std::string> bomData(const Environment& environment, const board::AssemblyProfile& profile) const;
        /// The placement file's text: every included footprint's, or with
        /// `bottom` set only those of that side (true the bottom).
        [[nodiscard]] Result<std::string> placementData(const Environment& environment, const board::AssemblyProfile& profile,
                                                        std::optional<bool> bottom = std::nullopt) const;
        /// Writes the BoM into `directory` (made if missing), named as the
        /// profile says with `baseName` for `${BASENAME}`.  Returns the file
        /// written.
        [[nodiscard]] Result<std::filesystem::path> exportBom(const std::filesystem::path& directory, const Environment& environment,
                                                              const board::AssemblyProfile& profile, const std::string& baseName) const;
        /// Writes the placement file, or the top's and the bottom's when the
        /// profile parts them, into `directory` (made if missing).  Returns
        /// the files written.
        [[nodiscard]] Result<std::vector<std::filesystem::path>> exportPlacement(const std::filesystem::path& directory, const Environment& environment,
                                                                                 const board::AssemblyProfile& profile,
                                                                                 const std::string& baseName) const;
        /// @}

        /// @name STEP export
        ///
        /// A mechanical model of the board, as docs/STEP Export.md describes
        /// it, as an ISO 10303-21 file of the AP242 schema (ISO 10303-242), in
        /// millimetres: board (x, y) at (x - ox, oy - y) for the chosen origin
        /// (ox, oy), the front toward +z, z = 0 the dielectrics' back face.
        ///
        /// It is an assembly named `options.name` holding `PCB`, a folder (a
        /// sub-assembly) of a body (a product of one solid) for each solid
        /// there is, and of folders:
        ///  - each dielectric of the stackup (the stored one, or its default),
        ///    `Dielectric <copper layer above> – <copper layer below>`;
        ///  - `F.Mask` and `B.Mask`, folders of that side's mask bodies, each
        ///    so named;
        ///  - `Nets`, a folder for each net named for it holding its copper,
        ///    its foils on every layer and the barrels of its plated holes,
        ///    `Copper` (`Copper 1`, `Copper 2`... when there is more than one
        ///    solid); its filled vias' bores, `Via Fill` (numbered so too);
        ///    and the surface finish and solder paste on its copper but on no
        ///    pad, `Finish` and `Paste`.  Copper on no net is `Copper` in
        ///    `PCB`, its finish `Finish` and paste `Paste`;
        ///  - `Components`, a folder for each footprint named for its
        ///    reference, holding `Finish` and `Paste`, folders of each pad's
        ///    finish and paste, `Pin <pad number>`; `Silkscreen`, a folder of
        ///    its silkscreen, its graphics' merged, each piece named for the
        ///    graphic it comes from (`Line`, `Arc`, `Circle`, `Rectangle`,
        ///    `Polygon`, `Curve`, `Text - "C1"`...) or `Geometry` where it
        ///    comes from several; and its 3D models, each named for its file;
        ///  - `Silkscreen`, the board's own graphics' silkscreen, so named,
        ///    and `Graphic`, any the plot draws that no graphic does.
        /// A paste piece is a pad's when it touches its land, else a net's
        /// when it touches its copper.  Each body is a manifold solid, an exact
        /// boundary representation of regions of the plane extruded between
        /// heights: their outlines and holes as they are in memory (lines,
        /// circular and elliptical arcs, Béziers and offsets of the last two,
        /// as LINE, CIRCLE, ELLIPSE, cubic B_SPLINE_CURVE_WITH_KNOTS and
        /// OFFSET_CURVE_3D over the stretch of its curve each runs along),
        /// their sides PLANE, CYLINDRICAL_SURFACE and
        /// SURFACE_OF_LINEAR_EXTRUSION faces.  Nothing is made polygons that
        /// is not so already (zone fills as the file stores them).  The one
        /// stand-in: where a Bézier stops at its end (a control point on the
        /// end), its offset's first or last 10 nm is a line, since no reader
        /// can take an offset's normal from a vanishing tangent; it parts
        /// from the true offset by under a nanometre.
        ///
        /// With `fuseShapes`, as by default, each connected piece of a part is
        /// one solid: its bodies are united where they share area one above
        /// another or overlap in height side by side, by plane booleans alone,
        /// so the curves stay exact.  So each piece of copper, its foils on
        /// every layer, raised pads, barrels (a slot's too), stacked vias'
        /// solid lands and what backdrills leave of barrels, joined across
        /// layers through the barrels, is one solid of its net's (copper of
        /// different nets, apart in a sound design, is never united); as is
        /// each dielectric with its pockets, and the mask over copper and
        /// beside it.  Bodies that only touch, along an edge or at a point,
        /// are one solid only where they are joined elsewhere too, the
        /// solid's shell then meeting itself there; otherwise they stay
        /// apart, as a manifold solid cannot hang together by an edge alone.
        /// Copper within a nanometre or so of copper (points within 1.5 nm
        /// are one vertex) touches it: the slits, spikes and knots narrower
        /// than that, which the booleans leave where outlines nearly meet,
        /// are left out of the solid.  Fusing is our choice: KiCad's
        /// `fuse_shapes` is off unless asked for.  Without it, each body is a
        /// solid of its own, touching those beside it: each foil, raised pad
        /// and barrel of a net is a numbered body of its copper.
        ///
        /// Each body takes its material from `environment.stylesheet.materials`:
        /// a core `substrate`, a prepreg `prepreg`, copper and plating
        /// `copper`, and so on.  Its appearance is written as ISO 10303-46
        /// presentation, a STYLED_ITEM of each solid: a PBR appearance as
        /// the Blinn-Phong one nearest it (diffuse colour albedo × (1 −
        /// metallic), specular colour 0.04 mixed toward albedo by metallic,
        /// exponent 2 / roughness⁴ − 2), each image taken as its mean colour
        /// or value; the colour's alpha as transparency; the stackup's colour
        /// in place of the appearance's where the material says so and the
        /// stackup gives one (`#RRGGBB[AA]`, or a name, with this library's
        /// own values for the common ones).  Normal and height maps have no
        /// counterpart in STEP and are left out.  The material's name and
        /// density (g/cm³) are written as a MATERIAL_DESIGNATION and
        /// `material property` PROPERTY_DEFINITIONs of the part's
        /// PRODUCT_DEFINITION, where Open CASCADE looks for them.
        ///
        /// The heights: the back copper below z = 0 by its foil's thickness,
        /// the front copper above the dielectrics' total; each inner foil
        /// sunk into the prepreg below it when that is prepreg, else into the
        /// dielectric above, which is cut away where the foil's copper is.
        /// Solder mask, thicker than KiCad's surfaces, lies over outer copper
        /// and fills down to the dielectric between it.  Its thickness is its
        /// material's `thickness` when the stylesheet gives one, else that of
        /// the board's own stored stackup's F.Mask or B.Mask layer when given
        /// and positive, else 0.02 mm.  Silkscreen, `thickness` thick, lies on
        /// the mask; the finish on exposed outer copper; solder, `thickness`
        /// thick, on the finish (or copper).  These follow the outer copper
        /// whether or not it is exported.
        ///
        /// The finish is the layers the stackup's `copper_finish` names, each
        /// a body of its own material, `<name> (<layer>)`, stacked from the
        /// copper out, by this library's own figures (the formats give none):
        /// ENIG (or Immersion gold) 5 µm of nickel under 0.08 µm of gold;
        /// ENEPIG 5 µm of nickel, 0.2 µm of palladium and 0.05 µm of gold;
        /// Hard gold 5 µm of nickel under 1 µm of gold; Immersion nickel 5 µm
        /// of nickel; HAL SnPb 10 µm of tin-lead solder; HAL lead-free (or
        /// HASL) 10 µm of lead-free solder; Immersion silver 0.2 µm of silver;
        /// Immersion tin 1 µm of tin; OSP (or HT_OSP) 0.3 µm of OSP; None, no
        /// finish at all.  Names match ignoring case, spaces and punctuation.
        /// A name it does not know, none, or a stylesheet whose
        /// `copperSurface` is not the default gives the stylesheet's one
        /// layer, `thickness` thick, its material named for the finish (else
        /// `Surface finish`) unless the stylesheet names it.
        ///
        /// The shapes: each region is clipped to the board's outline (its
        /// Edge.Cuts region, see outline(), or with that empty the box round its
        /// Edge.Cuts shapes, else round its copper, grown 1 mm each way if that
        /// box has no area).
        /// Copper is each selected item's copperShapes() on its layer, by
        /// `options`, united; pads on outer layers `extraPadThickness` higher.
        /// Mask, silkscreen and solder are the layers' Gerber images
        /// (gerberData()) under a fresh plot job: the mask where its image
        /// leaves it, healed as the Gerber mask is (KiCad's STEP mask is not,
        /// nor opened for pads not exported: we model the board as made);
        /// silkscreen where it lies on the board.  Holes go through: each
        /// drilled pad's hole through every body, a plated one widened by
        /// the plating, whose barrel (plating outward of the drill, so the
        /// drill is the finished hole) is copper when pads are exported;
        /// with `cutViasInBody`, each via's through the bodies it spans (and
        /// through the depth of a foil it ends at sunk into a body it does not
        /// span, unless capped there), its barrel copper and, when filled (its own `filling`, else the
        /// board's, or `fillAllVias`), its bore in its net's `Via Fill`, when tracks
        /// are exported.  A filled via is plated over where it reaches F.Cu
        /// or B.Cu (as filled vias are capped), unless a backdrill opens that
        /// side: its barrel and fill stop under the foil, and the foil, its
        /// finish and the paste on it run on over the hole.  Otherwise a
        /// via's hole opens the copper unless `fillAllVias`, the finish and
        /// paste, and the silkscreen unless capped or tented.  Vias stacked, one ending on a foil where
        /// another of its net starts with drilled holes that meet, both stop
        /// their barrels and fill at that foil, whose land there is solid,
        /// hole and all: stacked vias are made filled and capped where they
        /// meet, as they must be to be stacked (this library's convention),
        /// so the stack is copper through its lands.  This library's
        /// convention too: a via in a pad (a plated through-hole pad of a
        /// footprint not marked through-hole, numbered as one of its
        /// surface-mount pads is, as thermal vias in an exposed pad are) is
        /// filled and plated over as a via is, by `fillAllVias` or the
        /// board's `filling` (a pad has no setting of its own), its fill in
        /// its net's `Via Fill` when pads are exported.
        ///
        /// Footprints' 3D models join the assembly when `components` is set
        /// and `boardOnly` is not: each visible `model` (not `hide`, its path
        /// not empty) of each footprint the options select (`componentFilter`
        /// on its stored Reference, `includeUnspecified`, and `includeDnp`
        /// with `dnp` as `variant` overrides it).  A model is a STEP file
        /// (gzipped or not, `.stpz` and `.gz`): `kicad-embed://NAME`, the
        /// footprint's embedded file NAME, else the board's; otherwise its
        /// path, text and environment variables expanded (`KIPRJMOD` the
        /// project's directory, and a historical name such as
        /// `KICAD9_3DMODEL_DIR` falling back on `KICAD10_3DMODEL_DIR`), and
        /// when relative found from the working directory, the project's,
        /// the directory of the footprint's library in
        /// `environment.footprintLibraries`, and `KICAD10_3DMODEL_DIR`, in
        /// that order; failing those, when the path ends in
        /// `NAME.3dshapes/FILE`, FILE in the first 3D model library named NAME
        /// in `environment.installedLibraries` that holds it.  With `substituteModels`, a VRML model (`.wrl` or
        /// `.wrz`) found there gives way to the first STEP file beside it
        /// with its basename (as docs/STEP Export.md lists the extensions;
        /// for an embedded one, to the embedded file of its basename).
        ///
        /// Each STEP file is copied into the file once for each scale it is
        /// used at, its entities renumbered, with its own units, styles,
        /// product names and assembly; it is a component of the board's
        /// assembly at each footprint using it, named by the footprint's
        /// Reference (as NEXT_ASSEMBLY_USAGE_OCCURRENCE name and reference
        /// designator), placed by an ITEM_DEFINED_TRANSFORMATION.  The
        /// placement is docs/STEP Export.md's: the model's rotations (x,
        /// then y, then z, each by the negative of its angle), its offset and
        /// 0.05 mm up from the outer face of the copper foil of the
        /// footprint's side (turned over about x on the back), the
        /// footprint's rotation and position.  A uniform scale is written
        /// exactly, as a scaled length unit in the copy's representation
        /// contexts; a substituted model has unit scale.
        ///
        /// A model that cannot be used is left out, and the export goes on:
        /// one not found, unreadable, not an ISO 10303-21 file or without a
        /// product with a shape, of another format (IGES and VRML among
        /// them), or scaled unevenly or not positively.  Each footprint whose
        /// model is left out says why in `warnings` when given: its reference
        /// and position, the model and the reason (board::StepWarning).  So
        /// does each footprint the options select that names no model at all
        /// (`R1: the footprint Resistor_SMD:R_0603 has no 3D model`); one whose
        /// models are all hidden is left out without a word.
        ///
        /// A pad's or via's `backdrill` and `tertiary_drill` are cylinders, as
        /// docs/STEP Export.md says: their stored `size` across (a footprint's
        /// scale moves a pad, not its size), on the placed pad or via, through
        /// both of their `layers`' foils and all between, in either order, and
        /// 0.001 mm beyond, 0.5 mm more past an outer foil.  Whatever the
        /// options, each takes away the dielectric, barrels, fill and pad
        /// copper it meets; and other copper on the layers of its span that its
        /// pad or via has; and, on a side whose outer layer its span takes in,
        /// the mask and silkscreen (and the finish and solder), tented, capped,
        /// filled or not.  A `counterbore` (`front_post_machining` or
        /// `back_post_machining`) with a depth is cut the same way: a cylinder
        /// of its stored `size` on the placed pad or via, flat-bottomed `depth`
        /// in from its side's outer copper face, and 0.501 mm out past that
        /// face.  It takes all the copper of the layers it reaches, those
        /// nearer its face than its depth as the DRC measures it, and opens its
        /// side's surfaces.  One with no depth cuts nothing.  So too a
        /// `countersink` with no angle (this library's choice).  One with an
        /// angle (the cone's whole angle) under a half
        /// turn is cut as an exact cone (CONICAL_SURFACE): its stored `size`
        /// across at its side's outer copper face, narrowing by the tangent of
        /// half its angle for each unit in, to its `depth`, flat there, or to
        /// its point with no depth.  It reaches the copper layers nearer its
        /// face than its depth, as a counterbore does, and stops short of the
        /// foil of the next and goes through all of the foil of the last (this
        /// library's choice, so that the copper it takes is that of the layers
        /// the DRC says it reaches); on each, it takes the copper within it, its
        /// opening tapered through the foil.  Past its face it is a cylinder,
        /// as a counterbore is, and opens its side's surfaces.  Where it meets a
        /// straight side it runs along a hyperbola; a side round its axis, a
        /// circle; any other, a cubic B-spline within 1e-7 mm of it, as no STEP
        /// curve holds such a meeting exactly.  A countersink this library
        /// cannot cut from a solid, one meeting where another was cut from it
        /// among them, is left uncut in that solid and said so in `warnings`
        /// when given (board::StepWarning).  One whose angle is a half turn or
        /// more cuts nothing.
        ///
        /// Not supported yet: generated (extruded) bodies, and a model's
        /// `opacity`.
        ///
        /// Fails with ErrorCode::InvalidArgument when `platingThickness` is
        /// negative, or a material's thickness is not positive; with the
        /// errors of copperShapes() and gerberData(); and, writing,
        /// ErrorCode::IoError.
        /// @{

        /// The model as the text of a STEP file (gzipped when `compressed`).
        [[nodiscard]] Result<std::vector<std::uint8_t>> stepData(const Environment& environment, const CustomRules* rules, const board::StepOptions& options = {},
                                                                 std::vector<board::StepWarning>* warnings = nullptr) const;
        /// As stepData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> stepData(const ProjectContext& context, const board::StepOptions& options = {},
                                                                 std::vector<board::StepWarning>* warnings = nullptr) const;
        /// Write stepData() atomically to `outPath`, its product named after
        /// the file's basename unless `options.name` gives one.
        [[nodiscard]] Result<void> exportStep(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules,
                                              const board::StepOptions& options = {}, std::vector<board::StepWarning>* warnings = nullptr) const;
        /// As exportStep() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportStep(const std::filesystem::path& outPath, const ProjectContext& context,
                                              const board::StepOptions& options = {}, std::vector<board::StepWarning>* warnings = nullptr) const;
        /// @}

        /// @name glTF
        ///
        /// The board as a glTF 2.0 model: the parts and footprints' models of
        /// the STEP model `options.model` describes (see stepData()), as
        /// triangle meshes for viewers and renderers that take nothing else.
        /// Each part is a node named as its STEP body is,
        /// in a tree of nodes for its folders (`PCB`, `Nets/<net>`,
        /// `Components/<reference>`…), under a node for the board that turns its
        /// millimetres, z up, into glTF's metres, y up.  Its mesh is one set of
        /// triangles, the part's solids united where `fuseShapes` unites them,
        /// each curve divided so that no triangle strays more than
        /// `options.maxError` from the surface it stands for, curved sides
        /// shaded with the surface's own normals.  Countersinks are cut as the
        /// STEP file cuts them, their cones divided the same way and shaded
        /// with the cones' normals; one left uncut in some solid is listed in
        /// `warnings` as for STEP.
        ///
        /// Footprints' models are chosen, found, substituted and placed as for
        /// STEP (the same options, and the same warnings for a model left out).
        /// Each STEP file is read for its geometry once: its products'
        /// assembly, the solids and surfaces of each, their faces' planes,
        /// cylinders, cones, spheres, tori, B-spline (and rational) surfaces,
        /// surfaces of revolution and extrusion, trimmed by lines, conics,
        /// B-spline curves and polylines.  Each face is meshed to
        /// `options.maxError` (once scaled), each edge divided once so that the
        /// faces of a closed solid close up, the triangles facing out of it; a
        /// face on a sphere from an icosphere, so that its triangles are of
        /// about one size everywhere.
        /// Every model is meshed once and placed at each of its footprints: a
        /// node in `Components/<reference>`, named for the file, with a node
        /// beneath it for each product the file places, so that viewers share
        /// the meshes.  A face takes the colour the file styles it with (else
        /// its solid's, else a neutral grey), as a material named for the colour
        /// (`#RRGGBB`), not metallic and half rough, blended when it lets light
        /// through, seen from both sides when its body is not closed.  With
        /// `options.estimateMaterials`, a styled face's material is instead the
        /// one its colour suggests, as the library's scripted models use their
        /// colours (tinned leads' light grey, plated contacts' gold, moulded
        /// bodies' near black): metals metallic, each as rough as it is likely
        /// to be, named for it and the colour (`tin (#D2D1C7)`); a colour that
        /// suggests nothing is plastic, clear when it lets light through, but
        /// for a grey from the library's darkest moulding (21/255) to a mid grey
        /// (111/255), which is moulding shown in the library's near black, like
        /// a maker's MOSFET drawn mid grey; the library's greys for TO packages'
        /// and round crystals' cans are steel.  A few makers' colours are known
        /// too, and where a maker tints a metal (a grey-blue steel shell, an
        /// orange gold), it is shown in the metal's own colour, though named for
        /// the file's.  A light grey or white the table does not know is sheet
        /// metal (`sheet metal (#FFFFFF)`: metallic, in the file's colour) where
        /// a closed body of it is folded sheet, its walls 0.4 mm thick or less
        /// on average and its box more than three walls deep each way (a
        /// module's shield, a jack's shell), and so are the file's other faces
        /// of that colour.  Each such material but clear plastic, ceramic and
        /// ink has a surface of this library's own, mapped as the board's are
        /// (below), 1.6 mm to a copy: moulded bodies (0.75 rough) and other
        /// plastic (0.7) a fine moulded stipple, metals a subtle grain.  What a
        /// file holds that cannot be meshed (a face whose surface or loops this
        /// library cannot follow) is left out, listed in `warnings` once for the
        /// first footprint using the file.
        ///
        /// Materials of the board's parts are the stylesheet's (Stylesheet::materials), as metallic,
        /// rough glTF materials: the albedo (the stackup's colour in its place
        /// where the material takes that), its alpha (blended when less than
        /// 1), roughness and metallic.  A Phong appearance is its diffuse
        /// colour, not metallic, as rough as its highlight is broad.  Images
        /// the material gives are in the file (embedded), mapped onto the part
        /// with texture coordinates (TEXCOORD_0) and tiled, one copy reaching
        /// the material's `textureSize` (else 10 mm) each way: on a flat face
        /// as seen from above, x across and y up the image; on a side along its
        /// length as seen from outside, and up its height; on a countersink's
        /// cone, molten solder or a model's face, each triangle as seen along
        /// whichever axis its face lies nearest, so that none has an image
        /// stretched across it.  An albedo or diffuse image is the base colour's texture
        /// (a JPEG as it is, a PNG as sRGB PNG); roughness and metallic images
        /// make glTF's one image of both (green and blue, from each image's
        /// first channel); a normal map is the normal texture (+x across, +y
        /// up the image, as glTF has it), with a height image's slopes worked
        /// into it (its first channel, from 0 to 1, millimetres high), or those
        /// slopes alone; a Phong specular image is the specular colour of
        /// KHR_materials_specular.  A material's `surface` (SurfaceTexture, by
        /// default subtle on every board material) makes what its images do
        /// not give: roughness strayed about its own as that image's green,
        /// where it gives no roughness image, and its bumps' slopes as the
        /// normal image, where it gives no normal map or height image.  Each
        /// texture's factor is then 1.  An image
        /// that cannot be read is left out, its mean kept as for STEP, and
        /// listed in `warnings`.  Phong's ambient colour is not used.
        /// Parts that look the same share a material, named for the physical
        /// material (else the part); each node's `extras` give its physical
        /// `material` and `density` (g/cm³) where the stylesheet does.
        ///
        /// Fails as stepData() does, and with ErrorCode::InvalidArgument when
        /// `options.maxError` is not positive.
        /// @{

        /// The model as a glTF file: binary (`.glb`) unless `options.binary`
        /// is off, then JSON (`.gltf`) with its buffer in it as base64.
        [[nodiscard]] Result<std::vector<std::uint8_t>> gltfData(const Environment& environment, const CustomRules* rules, const board::GltfOptions& options = {},
                                                                 std::vector<board::StepWarning>* warnings = nullptr) const;
        /// As gltfData() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<std::vector<std::uint8_t>> gltfData(const ProjectContext& context, const board::GltfOptions& options = {},
                                                                 std::vector<board::StepWarning>* warnings = nullptr) const;
        /// Write gltfData() atomically to `outPath`, its root node named after
        /// the file's basename unless `options.model.name` gives one, binary
        /// unless the file name ends in `.gltf` (and JSON for that whatever
        /// `options.binary` says, binary for `.glb`).
        [[nodiscard]] Result<void> exportGltf(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules,
                                              const board::GltfOptions& options = {}, std::vector<board::StepWarning>* warnings = nullptr) const;
        /// As exportGltf() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<void> exportGltf(const std::filesystem::path& outPath, const ProjectContext& context, const board::GltfOptions& options = {},
                                              std::vector<board::StepWarning>* warnings = nullptr) const;
        /// @}

        /// @name 3D scene
        ///
        /// The glTF export's scene in memory (board::Scene3d), before it is
        /// written: the same meshes, materials, images and placements, so the
        /// two cannot disagree, in the STEP model's millimetres with z up
        /// (no glTF metres or y up).  Each part of the board is a BoardPart
        /// (its folder and net, its physical material), each footprint's
        /// model a ComponentModel (its footprint's identifier and side, the
        /// file found for it, its placement, and each of the file's bodies
        /// placed in the scene), each file meshed once and its meshes shared.
        /// The frame says where the origin is and where the outer copper
        /// faces and the models' mounting planes lie, so that no consumer has
        /// to work them out from the stackup.  Materials are sRGB, as
        /// Color4f has colours.  A model left out is missing from
        /// `components`, and said so in `warnings` as for gltfData().  Nothing
        /// is written, and the working directory is not changed.
        ///
        /// Fails as gltfData() does.
        /// @{

        /// The model as triangles in memory.
        [[nodiscard]] Result<board::Scene3d> scene3d(const Environment& environment, const CustomRules* rules, const board::MeshOptions& options = {},
                                                     std::vector<board::StepWarning>* warnings = nullptr) const;
        /// As scene3d() with context.boardEnvironment(*this) and the context's rules.
        [[nodiscard]] Result<board::Scene3d> scene3d(const ProjectContext& context, const board::MeshOptions& options = {},
                                                     std::vector<board::StepWarning>* warnings = nullptr) const;
        /// @}

        /// @name Zone fills
        ///
        /// A zone's fill is derived from the board, so it is no part of the zone:
        /// the board holds its zones' fills beside its items, reads them from its
        /// file and writes them there.  Changing them is no edit: it adds nothing
        /// to undo, leaves the revision alone, and undoing an edit does not bring
        /// back the fills it had.  Fills go out of date by the edits they are not
        /// refilled after, as they always could; they stay as they are until
        /// replaced.  A board counts as modified (documentModificationState())
        /// when its fills differ from those last read or saved.
        /// @{

        /// The zones' latest fills.
        [[nodiscard]] const board::ZoneFills& zoneFills() const noexcept;
        /// The latest fill of `zone`, one of this board's zones (a reference to
        /// another's is taken to have none); empty when it has none.
        [[nodiscard]] const std::vector<board::FilledPolygon>& filledPolygons(const board::ZoneItem& zone) const;
        /// Whether `zone`, as for filledPolygons(), counts as filled (`fill yes`).
        [[nodiscard]] bool zoneFilled(const board::ZoneItem& zone) const;
        /// Replaces the fill of `zone`, one of this board's zones;
        /// ErrorCode::InvalidArgument when it is not.
        [[nodiscard]] Result<void> setZoneFill(const board::ZoneItem& zone, std::vector<board::FilledPolygon> polygons, bool filled = true);
        /// The content with its zones' fills in it, as a file holds them: a
        /// value that makes an equal Board, for embedding in another document.
        [[nodiscard]] board::Content contentWithFills() const;
        /// @}

        /// @name Jobs
        ///
        /// Jobs derive results from the board in the background.  Each runs on its
        /// own copy of the board, as it stood when the job began, so the board may
        /// be read, edited or destroyed meanwhile.  Jobs never change the board,
        /// and a result only reaches it on the board's own thread, in commitJobs() or
        /// a call that waits or checks for one:
        ///
        ///     board.setStandardInputs(environment, rules);
        ///     auto fills = board.runJob<board::JobKind::ZoneFill>();  // and waits for it
        ///
        ///     // or, with other work to do meanwhile:
        ///     auto token = board.startJob<board::JobKind::ZoneFill>();
        ///     ...
        ///     auto fills = board.waitForJob(token);  // or checkForJob(token), now and then
        ///
        /// A job runs once what it needs has been made for the board as it now
        /// stands, and only when asked for, not on every edit.  An edit tells any
        /// job running to stop at the next commitJobs(); a job still asked for
        /// then runs again, reusing what it can of its last result.  A failed job
        /// fails those needing it the same way, and is tried again once the board
        /// or the standard inputs have changed.
        ///
        /// The ZoneFill job makes the authoritative fills: every copper zone
        /// filled, in rank order, under the standard inputs.  refillZones() is
        /// the flexible way to fill: some zones or all, under any rules, for the
        /// caller to apply or not.  What it applies is the latest fill, but not
        /// authoritative, so the job fills again when next asked for.
        ///
        /// After its first run the job fills only what an edit could change, the
        /// rest standing exactly as filling the whole board would have made it.
        /// On each layer, that is a zone edited, a zone within reach of an item
        /// edited on the layer (or of a hole through it, or of a land layer removal
        /// may have taken or kept), and then each zone ranked below one of those
        /// that its fill could touch.  An item is edited, here, if it is drawn
        /// differently, so text counts when what it shows has changed, whatever
        /// changed it.  A zone is refilled on all its layers if an Edge.Cuts shape
        /// edited comes within its clearance of the zone, or if the board's region
        /// differs over the zone, as it can far from any edge; if the board's default
        /// hatch positions change and the zone is hatched or thieving.  Whether parts
        /// are islands is found again for every zone of the net joined to one of
        /// those by zones that touch.
        ///
        /// The whole board is filled again after a change to the standard inputs, or
        /// to the order or ends of the copper stack, or, if any hole has post-machining,
        /// to how deep the stackup puts the layers; and, when there are custom rules, after an edit to a group, or to nets' order, or to a footprint when
        /// component classes come from sheets.  Adding or removing another copper
        /// layer takes in only the zones on it.  Nothing else that is not an item
        /// affects a fill but through text.
        ///
        /// The DesignRules job likewise checks only what an edit could change, and
        /// takes over the rest, so its report is exactly what checking the whole
        /// board would make.  An item, or a pair of items, is checked again if either
        /// was edited, or if a fill it is measured against was refilled differently
        /// near the other; what is near the edge, if the edge was edited; a track end,
        /// a thermal relief or a via's connections, if anything there was; and the
        /// slivers of a layer, if anything on it was.  What joins a net, and the
        /// lengths of routes, are worked out from the whole board every time.
        ///
        /// The whole board is checked again after a change to the standard inputs or
        /// to anything of the board but its items, after an edit to more than half of
        /// them, and where the report has warnings of items it could not measure;
        /// and, when there are custom rules, after an edit to a group, to nets or
        /// their order, or to a footprint when component classes come from sheets.
        ///
        /// The TextSubstitution job expands text the same way, only where an input
        /// has changed: its own item, or what its expansion was seen to read, such
        /// as the footprint a `${R1:VALUE}` names, the title block or the drill
        /// totals.  A text whose expansion comes out the same changes nothing after it.
        /// @{

        /// What jobs make their results under: copies of `environment` (its board
        /// ignored: a job shows text as stored) and its project, and `rules`.
        /// Until set, a default environment with no project and no custom rules.
        /// A file edited later must be set again, or results stay as they are.
        /// Setting what is already set changes nothing, unless the environment
        /// has `textResolvers`, which cannot be compared.  *`kicadQuirks` are the
        /// defects of KiCad's the DesignRules job reproduces (drc::RuleSet::kicadQuirks).
        void setStandardInputs(const Environment& environment, const CustomRules* rules, const std::set<drc::KiCadQuirk>& kicadQuirks = {});
        /// As setStandardInputs(context.environment, the context's rules, kicadQuirks).
        void setStandardInputs(const ProjectContext& context, const std::set<drc::KiCadQuirk>& kicadQuirks = {});

        /// Starts job `Kind` in the background, unless its result is already
        /// current (jobCurrent()).  Jobs it depends on run first if theirs are
        /// not, each starting the next, so nothing more need be called for it to
        /// finish.  Returns what to ask for its result by, which waitForJobs()
        /// makes it unnecessary to keep.
        template <board::JobKind Kind>
        board::JobToken<Kind> startJob() {
            return board::JobToken<Kind>(startJobOf(Kind));
        }

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
        /// As startJob(), then has the event loop of the thread calling this, which
        /// must be the board's, call `continuation` with what the job gives:
        ///
        ///     board.startJob<board::JobKind::DesignRules>([](Result<std::shared_ptr<const drc::Report>> report) { ... });
        ///
        /// It is called once, and never before this returns, with the result for
        /// the board as it then stands: an edit meanwhile has the job run again
        /// first.  It may do anything to the board, even destroy it, but must not
        /// throw.  It is not called if the board is destroyed first, nor by
        /// waitForJobs(), nor if the thread runs no event loop.  A copy of the board
        /// does not take it; moving the board does.
        template <board::JobKind Kind>
        board::JobToken<Kind> startJob(std::function<void(board::JobOutcome<Kind>)> continuation) {
            const auto token = startJob<Kind>();
            if (continuation) {
                whenFinished([token, continuation = std::move(continuation)](Board& document) mutable -> std::function<void()> {
                    auto outcome = document.checkForJob(token);
                    if (!outcome) {
                        return nullptr;
                    }
                    return [continuation = std::move(continuation), outcome = std::move(*outcome)] { continuation(outcome); };
                });
            }
            return token;
        }
#endif

        /// On the board's thread: waits for the job `token` is for, and those it
        /// needs, but no others, and gives its result, or why it failed.  The
        /// result is for the board as it now stands: if that has changed since
        /// the job ran, it runs again.  ErrorCode::InvalidArgument if `token` did
        /// not come from this board.
        template <board::JobKind Kind>
        [[nodiscard]] board::JobOutcome<Kind> waitForJob(const board::JobToken<Kind>& token) {
            if (auto finished = jobFinished(Kind, token._jobs, true); !finished) {
                return std::unexpected(std::move(finished.error()));
            }
            return jobOutcome<Kind>();
        }

        /// As waitForJob(), but without waiting: none if the job has yet to
        /// finish.  It need not be called for the job to go on; but a job that an
        /// edit has overtaken only runs again, on a new copy of the board, from
        /// this or another call to do with jobs.
        template <board::JobKind Kind>
        [[nodiscard]] std::optional<board::JobOutcome<Kind>> checkForJob(const board::JobToken<Kind>& token) {
            const auto finished = jobFinished(Kind, token._jobs, false);
            if (!finished) {
                return std::unexpected(finished.error());
            }
            return *finished ? std::optional(jobOutcome<Kind>()) : std::nullopt;
        }

        /// Starts job `Kind` and waits for it: waitForJob(startJob<Kind>()).
        template <board::JobKind Kind>
        [[nodiscard]] board::JobOutcome<Kind> runJob() {
            return waitForJob(startJob<Kind>());
        }

        /// On the board's thread: moves the results of the jobs that have finished
        /// into the board, then starts what is asked for and can now start.
        void commitJobs();

        /// Whether a job asked for has yet to make its result, or any is running.
        [[nodiscard]] bool jobsPending() const noexcept;

        /// On the board's thread: commits results until no job is pending.
        void waitForJobs();

        /// Sets what is called, on the thread of a job that has finished, whenever
        /// commitJobs() has something to do.  It must not touch the board, and is
        /// not called once this returns or the board is destroyed.
        void setJobsReadyHandler(std::function<void()> handler);

        /// Whether job `kind` has a result, or has failed, for the board as it now
        /// stands under the standard inputs.
        [[nodiscard]] bool jobCurrent(board::JobKind kind) const noexcept;

        /// Why job `kind` has no result for the board as it now stands, if it failed.
        [[nodiscard]] std::optional<Error> jobError(board::JobKind kind) const;

        /// The index of the board as it now stands, which keeps what it needs
        /// alive however the board changes; null until the job has been asked
        /// for and committed since the board last changed.
        [[nodiscard]] std::shared_ptr<const board::SpatialIndex> spatialIndex() const noexcept;
        /// @}

        /// @name Checking design rules
        ///
        /// A check looks at what the board is as it stands, under a drc::RuleSet (see
        /// DesignRules.hpp), and says what breaks it.  There are two ways to ask:
        ///
        ///     // The authoritative list, made for the board's standard inputs, its
        ///     // zones filled first by the ZoneFill job:
        ///     board.setStandardInputs(environment, rules);
        ///     Result<std::shared_ptr<const drc::Report>> report = board.runJob<board::JobKind::DesignRules>();
        ///
        ///     // Under any rules, comparable with KiCad's own check, its report
        ///     // arriving on another thread:
        ///     board.checkDesignRules(environment, rules, [](Result<drc::Report> report) { ... });
        ///
        /// A request copies the board, `rules` and `environment` (with a copy of its
        /// project), then checks on another thread, so the board may be read, edited
        /// or destroyed meanwhile; the environment's text resolvers are called from
        /// that thread.  Zones are measured by the board's latest fills (zoneFills()),
        /// whatever made them, stale or empty, as KiCad's own check does: to check new
        /// fills, refill first, or ask for the job, whose report says so
        /// (Report::measured).  Checks that need what is not given, or that are not
        /// implemented yet, are listed in Report::skipped, never guessed.  Like
        /// refillZones(), there is no cancel: drop the result that is not wanted.
        ///
        /// Copper clearance and shorts compare the copper of two items on each copper
        /// layer both are on, unless they are on one net or neither has a net.
        /// (Conventions of this library where the specification is silent are marked *.)
        ///
        ///  * Their copper is copperShapes()': tracks, routed arcs, flashed vias, flashed
        ///    pads, zones' stored fills (even under `fill no`), and copper graphics and
        ///    barcodes, on the board or in a footprint, with a net or without.  Text, text
        ///    boxes, dimensions and tables are compared with fills alone, and reference
        ///    images with nothing.
        ///  * The clearance is ClearanceResolver's, for an item with a net and one without
        ///    from the net class of the one with.  That holds of a graphic or text against
        ///    a fill, though a fill keeps clear of those only by a rule (see `filling
        ///    zones`), so a fresh fill over a copper logo can break it.  A negative
        ///    clearance permits any overlap, whatever its size.
        ///  * The measured distance is how close their copper comes, 0 when it meets.  A
        ///    positive clearance passes when that is at least the requirement less
        ///    drc::RuleSet::clearanceEpsilon.
        ///  * Contact, whether touching or overlapping, between two items of defined nets
        ///    is a short (`shorting_items`), or `tracks_crossing` when both are tracks or
        ///    routed arcs whose centre lines meet, and not a clearance violation as well.
        ///    *If neither check is being run, it is a clearance violation at distance 0.
        ///    Between an item with a net and one without, contact is only ever that.
        ///  * A net tie permits two pads of one of its groups to meet, or such a pad and a
        ///    copper shape of its footprint.  A track, routed arc or via on a net of the
        ///    group may reach those only within the land of a pad of the group on its own
        ///    net: entering the other tied pad is not exempt, and no other copper is
        ///    waived.  A footprint's graphic may overlap a fill within the land of a pad of
        ///    its footprint on the fill's net, or of a pad tied to one.  What overlaps
        ///    outside such a land is reported, as is a near miss measured outside one.
        ///
        /// Each pair breaking a rule on a layer is one violation there, its Location
        /// naming the layer.  Its marker holds the two UUIDs ascending, those it has, and
        /// no layer, so one marker and one exclusion can cover the same two items on
        /// several layers.  A clearance violation's point is on the first item, nearest
        /// the second; an overlap's the least point of it on the nanometre grid; and a
        /// crossing's where the centre lines first meet in the order of x then y.
        ///
        /// A hole is a pad's or via's primary drill (holeShape()): a disc or a round-ended
        /// slot, which the drill's offset does not move, going through a via's span or, for
        /// a pad, every layer.  The specification's "Holes, lands, and stacks" says what
        /// each check does; these are the choices it leaves, marked * as above.
        ///
        ///  * A hole's *effective* shape on a layer is that drill and, if larger, a disc for a
        ///    backdrill or tertiary drill whose `layers` take it, or post-machining reaching
        ///    it: a layer nearer that face than the depth, by the stored stackup or else the
        ///    specification's default.  The layer at its own face is at 0, and any other past
        ///    all of that foil, every dielectric on the way, and half of each inner foil passed
        ///    or reached; the one at the other face past all of its foil too.  A stored stackup
        ///    missing a thickness cannot say how far down it goes: it is applied at its own
        ///    face if it has depth, and Report::warnings says how many.
        ///    A counterbore is its `size` all the way, and has no depth unless it states one.
        ///    A countersink narrows from its `size` by the whole angle of its cone, which gives
        ///    its depth if it states none.  `hole_clearance`, `physical_hole_clearance` and
        ///    filling take this shape; `hole_to_hole` the largest made at the hole, whatever
        ///    the layer; hole sizes, aspect ratios and lands the primary drill.  A connected
        ///    fill on the hole's own net keeps its primary drill's copper, but clears what
        ///    opens it up.
        ///  * `hole_size`, `hole_aspect_ratio` and `hole_to_hole` are tested without a layer,
        ///    so a rule with a `layer` holds of every hole if the board has that layer.
        ///  * Where no rule is selected the limit is the project's `rules.min_*`, if any, as
        ///    the specification lists them; a selected rule replaces it whichever of `min`,
        ///    `opt` and `max` it states.  Net classes' routing values require nothing.
        ///  * `hole_clearance` compares a hole with tracks, routed arcs, vias, pads, stored
        ///    fills, graphics and barcodes on another net, on each layer it goes through,
        ///    whether or not it has a land there, but not text, text boxes, dimensions or
        ///    tables.  A net excuses only the pairs the specification lists: a via and a track,
        ///    routed arc or via of its net, or of no net like it; a zone on a net and anything
        ///    on that net; and a pad and anything on its net, if it has one, touching or not.
        ///    Pads of one footprint with one number are one pad, so are not compared either.  Two of one net tie's group are not compared, and a track, routed arc or via on a tied net may reach a
        ///    tie pad's hole only within the land of a pad of the group on its own net.
        ///  * `physical_hole_clearance` holds only under a rule, whatever the nets, against
        ///    all copper but the hole's own item's, text and the like too.  On silkscreen,
        ///    mask, paste and adhesive layers, of a side a hole reaches, it compares graphics,
        ///    barcodes, text and the like placed there, not pads or zones.  Only it is tested
        ///    at its stated distance: `hole_clearance` and `hole_to_hole` allow clearanceEpsilon.
        ///  * Each pair breaking one of those on a layer is one violation there, as for
        ///    clearance, and a hole touching or overlapping what it is compared with
        ///    measures 0.
        ///  * `hole_to_hole` compares two holes of any nets or plating that have a copper
        ///    layer in common, other than two microvias.  Those with centres nearer than
        ///    clearanceEpsilon are `holes_co_located`, and not too close as well unless that
        ///    report is off, which is to say not being run or at Ignore.
        ///  * `via_diameter` and `annular_width` are measured once for each record of a
        ///    padstack, as it is stored: neither connectivity, nor `start_end_only`, nor what
        ///    opens a hole up, changes them.  A via with no padstack, or a pad with a normal
        ///    one, has one record for all its layers; `front_inner_back` has `F.Cu`, `Inner` and
        ///    `B.Cu`, but for a via's ghosts; and `custom` the front its `size` gives and each
        ///    stored layer the board has, in the via's span or not.  A pad has those it gives a
        ///    land to.  Each failure is a violation of its own, on that record's name, or on no
        ///    layer for the one for all; one marker, having no layer, covers them.  A rule holds
        ///    of a named layer's record as of that layer, and of the others if it selects
        ///    any layer the board has.  An annular ring is that of vias and plated through-hole
        ///    pads.  A via's is half its diameter less its hole's, and a pad's the narrowest
        ///    between its hole and its land's edge, a `max` testing the same; a hole reaching
        ///    that edge, or off the land, leaves 0.
        ///  * A hole breaking both a `min` and a `max` of `hole_size` reports the `min`.
        ///  * `hole_aspect_ratio` is a plated hole's depth over its narrowest across: for a
        ///    via, from the outer face of the uppermost foil it reaches to the near face of
        ///    the other, or through that too for a through via; for a pad, all the copper and
        ///    dielectric.  With no stored stackup, the specification's default one.  A stored
        ///    one missing a thickness gives no depth, which is not guessed at:
        ///    Report::warnings says how many, or if no hole had one Report::skipped says
        ///    NeedsStackup.  Sizes, rings and ratios compare on the nanometre grid, with no
        ///    epsilon.
        ///  * A stack is microvias whose holes touch or overlap where one's lower end is the
        ///    next's upper end.  `microvia_stack_depth` reports the top microvia, under the
        ///    rules for it on its first layer.  At a fork, it goes down the way the
        ///    specification's traversal finds first: over a grid from the board's origin, as
        ///    wide as the widest of their drills, by column, then row, then as on the board.
        ///    `microvia_stack_not_filled` reports each member not
        ///    filled, by its own flag or the board's default, and `microvia_crosses_core` a
        ///    microvia whose span holds a stackup layer of type `core`, the default's if none
        ///    is stored.
        ///  * `malformed_microvia_stack_span` reports a generated `via_stack` whose microvias
        ///    do not tile its declared span with adjacent hops, each once, or that declares a
        ///    layer the board does not have or the same layer twice, at its `origin`; with no
        ///    microvias, nothing.
        ///  * `through_hole_pad_without_hole` reports a plated or non-plated pad with no drill,
        ///    or one of no size either way.
        ///  * `padstack_invalid` and `padstack` report what the specification lists of how a
        ///    pad is made, each as a violation of its own (drc::PadProblem).
        ///  * A violation of one item has its marker at that item's position.
        ///
        /// The specification's "Outline, edge, courtyard, silk, and mask" says what the checks of
        /// the board's edge and of physical clearance do.  What native KiCad finds first and
        /// cannot be told from a file is replaced by the fallback it gives, so reports do not
        /// depend on the file's order, and their markers are not KiCad's.  These are the choices
        /// it leaves.
        ///
        ///  * `invalid_outline` reports each fault, its shapes ascending, its locations a run's two
        ///    loose ends, or the first place two shapes meet, by x and then y.  A fault of one
        ///    shape has its marker at the least of its locations.
        ///  * `copper_edge_clearance` looks at each item on each copper layer it is on.  A via or
        ///    plated through-hole pad with no land on a layer has its drill as its body there.
        ///    `Location` names the layer of what was kept, as the specification's fallback has it.
        ///  * A table's own body is the whole of its outer rectangle and its border and separators'
        ///    strokes, and each cell's the text in it and any frame the `stroke` it holds draws,
        ///    though KiCad's own writer writes none.  Of a table on a layer, these are what
        ///    `copper_edge_clearance`,
        ///    `copper_outside_board`, `physical_clearance` and `physical_hole_clearance` measure,
        ///    each cell an item of its own (ItemReference::cell) and `Table Cell` to a rule,
        ///    though no copper item to ClearanceResolver.
        ///  * `physical_clearance` and `physical_hole_clearance` compare what is measured with a
        ///    requirement on the board's grid, the only allowance being for arithmetic alone.
        ///  * Within one zone's fill on a layer, under the rule for the zone alone, each outer
        ///    outline is compared with the later ones, and each hole across itself, as the
        ///    specification has it, testing the requirement less clearanceEpsilon.  This departs
        ///    from the specification on purpose, which has a fill with curves made into the polygons
        ///    it would be written as first: curves are measured as they are, whatever
        ///    `rules.max_error` says.  A fill read from a file is the lines it was read as, so may
        ///    say a little differently of the same copper.  A place on a hole's boundary has as its
        ///    neighbours all it runs on into either way while running within
        ///    180 - drc::RuleSet::sliverAngleTolerance degrees of how it runs there, and two places
        ///    are compared unless each is the other's neighbour.  Along a curve that changes from
        ///    place to place, and is what a polygon's sides would come to as they got shorter: so a
        ///    round hole measures its diameter times sin(80 degrees), by default, across to where its
        ///    neighbours end.  A straight side finding a place reports the narrowest it finds, and a
        ///    curve each it comes nearest at, a stretch staying as near being one.  Then going round,
        ///    one whose middle is less than twice the requirement from the last is one with it.
        ///  * `physical_hole_clearance` also compares a hole with the courtyard of each footprint
        ///    on a side it reaches, its own or another's: the area enclosed by the first closed
        ///    loop of its graphics on that layer, joined as an outline's are.  So a hole inside one
        ///    measures 0.  A footprint with no such loop has no courtyard to compare with.  The
        ///    violation names the footprint, which is what `Footprint` means to a rule.  With
        ///    several closed loops KiCad's order is not to be had from a file: this takes the one
        ///    with the earliest graphic, which may not be the one KiCad's cache has first.
        ///
        /// The specification's "Unary geometry, text, and connection-width checks" and "Zones,
        /// keepouts, exclusions, and skips" say what the checks of one item at a time do, but for
        /// what `drc-items-final-request.md` asks.  What native KiCad finds first and cannot be told
        /// from a file is replaced by the fallback it gives, so reports do not depend on the file's
        /// order, and their markers are not KiCad's.  These are the choices they leave.
        ///
        ///  * `track_angle` compares on the nanometre grid, exactly.  "Inside a pad" is within the
        ///    land of any pad on the layer, whatever its net, its edge and hole too, whether or not
        ///    the land was taken off.  A marker is the two UUIDs ascending, at where they meet.
        ///  * An assertion or rule's `disallow` calling or selected by what cannot be evaluated is not
        ///    tested: Report::warnings names it and the function, and if no assertion can be,
        ///    Report::skipped says NeedsGeneratedData.
        ///  * A keepout reports each item it meets once for each layer, at the least grid point of
        ///    where they overlap or the point they touch, its marker the item alone.  It reports no
        ///    hole of its own, as its list has none, and a footprint once, on the first of the layers
        ///    it lists that it meets it on.  A track or routed arc meets it by touching its outline;
        ///    anything else (pads, vias, fills, teardrops, footprints) must meet the outline drawn in
        ///    by the DRC epsilon, so what only shares its edge is not in it.
        ///    Violation::items also names the keepout, for a person to read.
        ///  * `connection_width` looks at a net's joined copper exactly as the BRep holds it.  This
        ///    departs from the specification on purpose, which has it make polygons first, as curves
        ///    are kept exact throughout this library: besides concave corners, an edge curving away
        ///    from copper is a place a span can start, where the span leaves it square, so a web
        ///    between two round clearances measures what it is.  Nor is there any bridging of holes,
        ///    as no file says where KiCad's go: a span's sides are each way round its loop, or between
        ///    two loops, each of them whole.  Nor is anything held back from a minimum for
        ///    approximated fills, as the specification would: a span is compared with it on the
        ///    nanometre grid, so exactly the minimum passes.  A fill read from a file is the polygons
        ///    it was stored as, so may report a little narrower than its true curves.  Each loop's
        ///    features are taken as the boundary reaches them, from the least by x and then y, and
        ///    the loops by those, as where a loop happens to start is nothing to do with the board.
        ///    Of what is around a span's middle, rules take the first two by UUID.
        ///
        /// The specification's "Native connectivity, dangling copper, islands, and thermal spokes"
        /// says what connects and what `unconnected_items`, `track_dangling`, `isolated_copper` and
        /// `starved_thermal` report.  Where it allows a choice, this library's is marked (ours).
        ///
        ///  * What connects, layer by layer, are tracks, routed arcs, vias, pads, copper graphics and the
        ///    parts of stored fills (each `filled_polygon`, closed and its bridges taken out), of one
        ///    net, or netless with netless but for fills, as a netless zone connects nothing.  Copper
        ///    connects where it touches, an edge or a point being enough; a land is whole across its
        ///    hole, as ordinary copper connectivity takes it.  A land taken off a layer connects nothing
        ///    there.  A via or pad is one item through all its layers.  The pads of one of a footprint's
        ///    jumper groups, or of one number where duplicates are jumpers, are joined in it, whatever
        ///    their nets.  A thieving zone's fill is no conductor.  Graphics take part in every check
        ///    here, in `via_dangling` and in filling's own island analysis, a netless one joining other
        ///    netless copper but never a netless zone.
        ///  * Anchors decide only what takes part, an item with none taking none, and where
        ///    `unconnected_items` links run; they do not limit what joins.
        ///  * `unconnected_items` joins each named net's connected components that have anchors, by the
        ///    specification's clean-room fallback, which is not KiCad's graph: the tree of least length
        ///    between their anchors, squared nanometre lengths compared exactly.  A track's or routed
        ///    arc's anchors are its start then end; a via's its position; a pad's its declared lands'
        ///    distinct centres, one for each copper layer it lists (its padstack record's offset taken
        ///    in, though the land is taken off or a drill covers it), by x and then y, and none for a
        ///    pad on no copper layer; a part of a fill's the first vertex of its outline in the fill
        ///    measured; a graphic's as detail::graphicAnchors() says, only a solid fill making it
        ///    filled.  Equally long links go by their ends' keys, (UUID, x, y,
        ///    ordinal), the lower first, and the lower is the source.  Each link is a violation of the
        ///    source's item then the target's, a location at each anchor, the marker at the source's,
        ///    all on no layer.
        ///  * `track_dangling`: a track or routed arc whose end's disc of its width touches nothing that
        ///    connects to it, one violation for the track at its first free end, start before end,
        ///    marked there as drc::TrackEnd, the location on its layer.  One item touching both ends'
        ///    discs joins one end alone: of another track or routed arc, the end nearer either of its
        ///    ends; of a graphic, the end nearer its stored position; the track's end where they are as
        ///    near, on the nanometre grid.  A fill, pad or via touching both joins both, however far
        ///    the track's round ends reach beyond it.  So a short track lying wholly along another
        ///    dangles.
        ///  * For `track_dangling` and `via_dangling`, a short connects too: copper of another named
        ///    net that touches, where either item could take another net (a track, routed arc, board
        ///    graphic or via not free).  A track's end is joined by anything named it touches; a via
        ///    not free by anything named, and a free via by tracks, routed arcs, graphics and vias not
        ///    free.  `unconnected_items` still joins only copper of one net.
        ///  * `isolated_copper`: on each layer, a part of a fill that reaches no track, routed arc, via,
        ///    pad or graphic of its net there, alone or through the fills of its net it meets, a pour
        ///    none of whose parts reach anything included; but a teardrop is part of what it joins, and
        ///    a thieving zone or rule area has none.  A netless zone's parts are all islands, nothing
        ///    connecting them.  A violation of the zone alone, at the first vertex of the part's
        ///    outline in the fill measured, on its layer.
        ///  * `starved_thermal`: a pad on a zone's net within the box of the zone's outline, on a layer
        ///    it has a stored fill on, connecting to it by thermal reliefs (as filling decides) with a
        ///    positive gap.  Its spokes are each stretch of a part of the fill crossing the land, whole,
        ///    grown by half the gap, curves and all; but those to a part joined to exactly one other
        ///    thing there count only where there are no others.  A pad with none is not judged, nor one
        ///    covered all round.  Each track or routed arc of its net touching the land, one end strictly
        ///    inside that grown land and the other in or on the zone's fill, is one spoke more, as is a
        ///    graphic two of whose anchors do so.  A custom pad's thermal template needs as many spokes as it
        ///    has vectors there, usable or not, else a `min_resolved_spokes` rule's count, else the
        ///    project's `rules.min_resolved_spokes`, else 2; a rule selected gives the severity.  Fewer
        ///    is a violation of the zone and the pad, at the pad (ours, never at an ignored spoke, which
        ///    the specification allows), on the layer.
        ///  * `copper_sliver`: all the copper on each copper layer made one shape, whatever its nets
        ///    (pads and vias whole across their holes, fills as stored, rule areas none), joined at
        ///    5 nm as fills are, so that copper drawn against copper merges with it, and each
        ///    closed outline of copper scanned for sharp points, with the application's tolerances of
        ///    0.08 mm, 20 degrees and pieces under 0.0008 mm passed over.  Departing from the
        ///    specification on purpose, which tests the vertices of polygons flattened to 0.02 mm, as
        ///    curves are kept exact throughout this library: the specification's test of a vertex is
        ///    made where two pieces of an outline meet, of the exact outline (ours).  It is a sliver if
        ///    the copper lies between the two pieces, their tangents leaving the point are under 20
        ///    degrees apart, and their far ends are more than 0.08 mm apart, as the specification
        ///    asks of a vertex's arms and the chord opposite it.  So a curve meeting a line or another
        ///    curve with their tangents nearly one is a sliver however the copper widens beyond it.
        ///    Which side the copper is on is decided by how far apart the two pieces are 0.0008 mm
        ///    from the point, to the second order, so that where the tangents are one, as near as
        ///    rounding leaves them, how the pieces bend decides it: two rounds just touching are no
        ///    sliver where they meet.  The specification's skipping of outlines of five or fewer
        ///    vertices is not followed, as an exact outline's pieces are not a polygon's.  Every such
        ///    point is a sliver.  A violation names no item and is at the point, its marker
        ///    carrying the layer.
        ///
        /// The specification's "Outline, edge, courtyard, silk, and mask" says what the checks of
        /// courtyards and the silkscreen do.  These are the choices it leaves, marked *.
        ///
        ///  * A footprint's courtyard on `F.CrtYd` or `B.CrtYd` is its graphics there, whatever their
        ///    stroke or fill, joined as the board's outline is but with ends within 0.02 mm, its loops nested
        ///    alike, holes and all; what is drawn there outside any footprint is no one's.  What would
        ///    make an outline invalid makes it `malformed_courtyard`, one violation for each fault, of the
        ///    footprint alone, at the fault as `invalid_outline` places one, on the courtyard layer.
        ///  * `missing_courtyard`: a footprint whose courtyard graphics close nothing on either side,
        ///    unless it has `allow_missing_courtyard`, of the footprint alone at its position.  What is
        ///    malformed is reported as that alone, closing anything or not.
        ///  * `courtyards_overlap` compares two footprints' courtyards on a side, each the region all its
        ///    loops enclose, a malformed one taking no part.  With nothing required, they must share area,
        ///    a touch passing; a `courtyard_clearance` rule, with the footprints as `A` and `B` on the
        ///    courtyard layer, reports a gap less than its `min`, exactly on the nanometre grid, touching
        ///    included.  A negative one, or one of `(severity ignore)`, compares nothing.  The footprints
        ///    ascending, *at the least grid point of the overlap or the nearest point on the first;
        ///    measured only where more than nothing is required.
        ///  * `pth_inside_courtyard` and `npth_inside_courtyard`: a `thru_hole` or `np_thru_hole` pad's
        ///    primary drill touching or overlapping another footprint's courtyard, what its closed loops
        ///    enclose even if the rest is malformed; never its own footprint's, nor vias.  Once for a pad
        ///    and footprint, the front's if both: the pad, then the footprint, at the pad, on the courtyard
        ///    layer.  `physical_hole_clearance` takes the same courtyard, and never the hole's own
        ///    footprint's either.
        ///  * Silkscreen is the graphics, barcodes and text-like items on `F.SilkS` or `B.SilkS`, a table
        ///    and each cell apart, hidden fields skipped, as `physical_clearance` draws them; not pads or
        ///    zones.  Its requirement is a `silk_clearance` rule's `min`, with the two items as `A` and `B`
        ///    on the layer of what silk is compared with (the silkscreen, the mask, Edge.Cuts or another).
        ///    With no rule, against other silk the project's `rules.min_silk_clearance`, else 0; against the
        ///    mask 0, which is the least a rule asks there too; and against anything else, no comparison at
        ///    all, so silk over copper, under the mask or not, reports only by a rule.  It is compared
        ///    exactly on the nanometre grid: more than nothing reports anything nearer, touching included,
        ///    and is measured; nothing, any contact, a touch too; less, nothing.  *The two items ascending,
        ///    at the least grid point of their overlap or the nearest point on the first, on the silk
        ///    layer.  Two graphic shapes of
        ///    one parent, one footprint or both the board's, are never compared, on one layer or two, but
        ///    for `silk_edge_clearance`; a barcode is compared with anything.
        ///  * `silk_overlap` compares silk with silk, but not a cell with its own table; and, under a rule,
        ///    with what is drawn on its side's copper, adhesive, paste, courtyard and fabrication layers and
        ///    on Edge.Cuts and Margin: all of it, under the mask or not, a zone by its stored fill, a pad on
        ///    paste or adhesive as its land there, so that silk crossing the board's edge can be that and
        ///    `silk_edge_clearance` both.
        ///  * `silk_over_copper` ("Silkscreen clipped by solder mask") compares silk with the openings in
        ///    its side's mask, as the solder mask's check makes them (below), at no less than nothing.
        ///    With no rule selecting a clearance, its rule line is `Local override`.
        ///  * `silk_edge_clearance`: silk against the board's Edge.Cuts shapes, by their centre lines or,
        ///    filled and closed, what they fill.  Touching or crossing one reports even with nothing
        ///    required.  One violation for a silk item, *of the shape it comes nearest: that shape, then the
        ///    silk, at the edge.  Silk wholly outside the board, touching nothing, is not reported.
        ///  * A project's legacy `legacy_no_courtyard_defined` and `legacy_courtyards_overlap` Booleans
        ///    become `missing_courtyard` and `courtyards_overlap` as it is read, `true` an error and `false`
        ///    ignored, written over the check's own key if it has one too.
        ///
        /// The specification's "Solder-mask openings, webs, and bridges" says what the solder mask's
        /// check, `solder_mask_bridge`, does, of which `solder_mask_sliver` is another name.  These are
        /// the choices it leaves, marked *.
        ///
        ///  * Departing from the specification on purpose: it flattens the mask at `rules.max_error`,
        ///    but this library keeps curves exact, so openings are exact BReps, an item's copper offset by
        ///    its margin keeping its arcs, and what is measured between them is exact.
        ///  * The openings in a side's mask, which `silk_over_copper` compares with too: a pad's land
        ///    offset by its margin; a track, routed arc or graphic on outer copper whose `layers` name the
        ///    side's mask, its copper offset by its margin; a graphic, text or a zone's stored fill on the
        ///    mask as it is drawn there, an unfilled shape its stroke alone; and a via not tented, by its
        ///    own `tenting` or else the board's, its land grown by the board's `pad_to_mask_clearance`.  A
        ///    rule area or a drill opens nothing.  A pad's or outer copper's margin, where the
        ///    rules give `solder_mask_expansion` at all, is the `opt` of one selecting it, else 0, for every
        ///    such item; only with no such rule is it its own `solder_mask_margin`, for a pad else its
        ///    footprint's, else the board's, else 0.  A via's is the board's alone, and a pad on technical
        ///    layers alone is not grown.  *The margin is the same on both sides, as the
        ///    padstack's per-side records are undocumented.  A legacy project's `rules` were the board's to
        ///    take on import, so are no fallback here.
        ///  * Two openings of copper, a pad's, via's or outer copper's, are compared only where the
        ///    board's `solder_mask_min_width` is more than 0: meeting, or nearer than it, is a bridge of
        ///    their two items, exactly the width passing, unless both are on one net; an item with no net
        ///    shares none.  Other openings do not change what two are compared by.  A simple aperture is
        ///    not compared with other openings, but found through what it collects.
        ///  * A pad's, via's or outer copper's opening reaching another item's copper is a bridge of the
        ///    two, unless both are on one net, whatever the width: reaching is sharing area, or coming
        ///    nearer than the board's `solder_mask_to_copper_clearance` (that far is not).  Each two items
        ///    once, however found.
        ///  * A simple aperture, an opening of the mask alone (a graphic, text, a zone's fill, *or a pad with
        ///    no copper on the side's outer layer), collects the copper it reaches and the pads, *vias and
        ///    outer copper whose openings it meets, touching included, and joins each two of them on two
        ///    named nets, not exempt: it, then the two ascending.  Reporting all of a track's errors is not
        ///    offered, so it keeps no more than one track or routed arc, the first by UUID.
        ///  * Not reported: two pads of a net tie's group, or of one footprint and number; two items of one
        ///    footprint where the board has `allow_soldermask_bridges_in_footprints`; what is found through
        ///    an opening of a footprint's with `allow_soldermask_bridges`, *of two openings compared the
        ///    first by UUID, the other's footprint allowing nothing (KiCad's direction follows its own
        ///    traversal, which no file gives, so this may differ from it); and a simple aperture's candidates if a
        ///    `bridged_mask` rule of `(severity ignore)` selects it on the mask, or two items' if one selects
        ///    each, an opening's item tested on the mask and copper it reaches on the outer layer.
        ///    `bridged_mask` sets no severity otherwise.  A short is no waiver.
        ///  * Every bridge is marked at the middle of where its two items come nearest, by their copper on
        ///    the outer layer; shown on the mask, which the marker keeps no part of.  A bridge measures
        ///    nothing.  Bridges are grouped by their nets.  A run reports no more than 199, with nothing
        ///    said of the rest: the first by side, the back's before the front's, then by three of their
        ///    items' UUIDs sorted by their bytes, a pair's third nil, then by X and then Y.  What `bridged_mask` ignores takes no place; exclusions choose nothing.
        ///
        /// The specification's "Standalone footprint and text checks" says what the checks of footprints,
        /// text and layers an item at a time do.  Each reports the item alone at its position, its
        /// location on the item's layer, but for `item_on_disabled_layer`'s, which is on the layer it lacks.
        /// These are the choices it leaves, marked *.
        ///
        ///  * `footprint`: a net-tie group naming a pad number the footprint has no pad of, or one number
        ///    again, each such number of each group a violation of its own (drc::NetTieFault).
        ///  * `footprint_type_mismatch`: a footprint with `smd` or `through_hole`, but not both, whose pads
        ///    say otherwise: through-hole if any is plated through-hole, else surface-mount if any is a
        ///    surface pad on copper, else nothing to disagree with.  Connector pads, holes with no plating,
        ///    and fiducial, heatsink, castellated and mechanical pads say nothing.
        ///  * `footprint_scaled_with_pads`: a footprint with a pad, its scale other than 1 either way.
        ///  * `mirrored_text_on_front_layer` and `nonmirrored_text_on_back_layer`: text, text boxes, fields,
        ///    table cells and dimensions that show, on F.Cu, F.SilkS, F.Mask or F.Fab mirrored, or on their
        ///    back counterparts not, by their justification's `mirror`; not on a layer the board has not
        ///    got, nor on one its layer table marks `hide`.
        ///  * `item_on_disabled_layer`: what is on a copper layer the board has not got: a track, routed
        ///    arc, graphic, barcode, text, text box, dimension, table or table cell, a cell on its own layer
        ///    or its table's; a surface or connector pad by its principal layer; a via by its top or bottom.
        ///    Never a through-hole pad or a zone.  A pad's principal layer is the first of all it resolves
        ///    to, a wildcard to the board's layers it matches, by KiCad's canonical numeric layer IDs, copper
        ///    and technical layers interleaved (`F.Cu`, `F.Mask`, `B.Cu`, `B.Mask`, `In1.Cu`, `F.SilkS`...);
        ///    *a name with no canonical ID comes after all that have one.
        ///
        /// The specification's "Length, pairs, chains, and unsupported context" says what the checks of
        /// routes, net chains and tuning profiles do.  These are the choices it leaves, marked *.
        ///
        ///  * `length`, `via_count` and `skew` measure the route a rule selects: each track, routed arc, via
        ///    and pad of a named net on the board's copper layers goes to the last rule giving the constraint
        ///    that selects it on its representative layer (a track's or arc's own, a via's declared drill
        ///    start, a pad's principal layer), and each rule's items are taken a net at a time.
        ///  * A route's length is its tracks' and arcs' centre lines less what lies in the lands of its pads
        ///    and vias, whole across their holes, plus its pads' `die_length`, plus, unless the project's
        ///    `rules.use_height_for_length_calcs` says no, its vias' heights.  Arcs are measured along their
        ///    curves, and the part in a land found where the centre line crosses the land's edge, exactly,
        ///    where the specification would let curves be flattened.  Duplicated or disconnected track counts.
        ///  * A via's height is between the outermost layers where an end of a track or arc it holds lies in
        ///    its land, or a pad of it holds its centre, an outer layer at its outer face and an inner one at
        ///    the middle of its foil.  Fewer than two such layers make it a stub adding nothing.  A stackup
        ///    that leaves out a thickness gives no height, and the route is then not measured, which
        ///    Report::warnings says.  With heights off, a via adds nothing and is not counted.
        ///  * A rule giving `ps` or `fs` measures in time: each track's or arc's length out of lands times the
        ///    picoseconds a millimetre of its layer's entry in the tuning profile its net class names, none
        ///    without one; a pad's `die_delay`; and, with heights on and the profile's
        ///    `enable_time_domain_tuning`, a via's `via_overrides` entry matching its joined layers then its
        ///    declared ones, each front first, else `via_prop_delay` times its height.  A constraint giving
        ///    both lengths and times is skipped, with a warning.
        ///  * `length_out_of_range` and `too_many_vias` test the `min` and then the `max`, on the board's grid,
        ///    equality passing.  `skew_out_of_range` groups the routes of each rule, each pair apart under
        ///    `(within_diff_pairs)`, and tests how far each is from the longest, those as long the first by
        ///    net name, which is not tested itself.
        ///  * Each of those is one violation of the route's items by UUID, *its marker the first four at the
        ///    first one's position, by the specification's fallback, as the native order is unstable.
        ///  * A differential pair is two nets the board has whose names are the same but that, past any digits
        ///    and underscores they end with, one has `+` or `P` where the other has `-` or `N`; its base name
        ///    is what comes before.  So conditions' `inDiffPair()` and `isCoupledDiffPair()` are evaluated.
        ///  * Two pieces of a pair, not of a tuning pattern, face each other on a layer they share: straight
        ///    tracks that do not cross, the negative projected onto the positive's line and both clipped to
        ///    where they overlap there; or routed arcs whose centres are nearer than the positive one's width,
        ///    no further apart than half the larger radius nor their radii, over the angles both sweep about
        ///    their own centres.  There is no limit to the angle or the distance.  A stretch's length is the
        ///    clipped negative piece's, its gap the nearest its centre lines come less half of each width, both
        ///    exact, arcs as arcs.  *Where they are as near all along, the line joining them is from the first
        ///    of the ends of the positive's stretch, a choice of this library's that KiCad's need not match.
        ///  * Other copper crossing that line parts them, but *route of either net touching its piece, and a pad
        ///    holding an end of either.  The specification calls KiCad's own exceptions working-set behaviour,
        ///    so the stretches found here may not be KiCad's.
        ///  * Each track and arc of a pair goes to a working set by the `diff_pair_gap` and
        ///    `diff_pair_uncoupled` rules selecting it alone on its layer; stretches count only within one.  A
        ///    stretch's gap bounds are the rules' for its two pieces on its layer, else the `min`, `opt` and
        ///    `max` of the layer's entry in its tuning profile, the `min` no less than the board's
        ///    `min_clearance` (0 when the project gives none), else that least clearance alone; and the `min`
        ///    is raised to the clearance the two keep.  Outside them, allowing drc::RuleSet::clearanceEpsilon, is
        ///    `diff_pair_gap_out_of_range`, of the positive piece then the negative, at the positive one's
        ///    focus position (a track's middle, an arc's stored middle), on the layer, the `min` first, put down
        ///    to the working set's gap rule if it has one.
        ///  * `diff_pair_uncoupled_length_too_long`: of a working set, the longer of its two nets' whole tracks
        ///    and arcs less the stretches within their gap bounds, each counted however many it faces; only a
        ///    `max` is tested.  One violation of the set, the first piece of each net by UUID, then the rest of
        ///    each; the marker as for a route's.  A set whose rule passes, or gives no `max`, hides its
        ///    stretches' gap violations.
        ///  * Net chains are read from the board's kept `net_chains` form, the last record naming a net deciding
        ///    its chain; a member given by a legacy net code, which the board no longer numbers, is left out
        ///    with a warning.  `net_chain_length` (reported as `length_out_of_range`), `stub_length` and
        ///    `return_path` take a chain's members' items as routes are taken, a set for each rule and chain,
        ///    which decides what chains are tested and what a length result names.
        ///  * A chain's topology is made of all its items, whatever a rule selects: its tracks' and arcs' ends,
        ///    a straight track split where another's end meets its middle within a nanometre; its pads, at their
        ///    centres on each of their copper layers, joined; its vias, from layer to layer between those they
        ///    join, what each adds as a whole shared among those steps by height; and a bridge between each two
        ///    pads of a footprint on different member nets, as long as the distance between their centres, or
        ///    that times the bridge delay of the first member net with route whose net class names a profile.
        ///    What meets at one place on one layer, on the board's grid, joins; nothing joins a land elsewhere.
        ///    Contributions are those of route length, the lands being all the chain's.
        ///  * With both terminal pads joined through a part of it with no loop, the trunk is the path between
        ///    them, and each component off it touching it at one node a stub, named by its tracks, arcs and vias
        ///    though its pads' die lengths count, at that node and its layer.  Otherwise the chain is measured as a whole, the selected items of its member
        ///    nets and its bridges together, each member net with no terminal pad a stub, and Report::warnings
        ///    says how many were, as KiCad's markers may not match them.
        ///  * `net_chain_return_path`: each selected track's or arc's copper, less the stored fills on the
        ///    rule's layer of the board's own zones whose nets match its pattern, an unfilled zone standing for
        ///    its outline; what is left of all of them, places meeting being one, a violation of the tracks and
        ///    arcs there, at the middle of its box, *on the first's layer by UUID, its region the place.
        ///  * `missing_tuning_profile`: each net class naming a tuning profile the project has not got, a
        ///    violation of the project with no item, location or marker, so no exclusion can name it.
        ///  * `net_chain_tuning_profiles` and `creepage` need generated objects no file holds, so Report::skipped
        ///    says NeedsGeneratedData of them.
        /// @{

        /// The rule set the files specify: every check at its `rule_severities`
        /// severity (else its default), `rules` as given, the fallbacks and exclusions
        /// of `environment.project` (none: built-in values only).  Exclusions that
        /// cannot be decoded are reported in its warnings.
        [[nodiscard]] drc::RuleSet designRules(const Environment& environment, const CustomRules* rules) const;
        /// As designRules(context.boardEnvironment(*this), the context's rules).
        [[nodiscard]] drc::RuleSet designRules(const ProjectContext& context) const;

        /// Checks the board under `rules`.  Without an environment, a default one
        /// draws what text needs drawing, and checks needing a schematic or libraries
        /// are skipped.  `progress` and `completion` are called on the checking thread.
        void checkDesignRules(drc::RuleSet rules, std::optional<Environment> environment, drc::Completion completion,
                              drc::ProgressCallback progress = {}) const;
        /// As checkDesignRules(designRules(environment, rules), environment, ...).
        void checkDesignRules(const Environment& environment, const CustomRules* rules, drc::Completion completion, drc::ProgressCallback progress = {}) const;
        /// As checkDesignRules(designRules(context), context.boardEnvironment(*this), ...).
        /// What it needs of the context is copied too, so that need not outlive the call.
        void checkDesignRules(const ProjectContext& context, drc::Completion completion, drc::ProgressCallback progress = {}) const;

        /// As checkDesignRules(rules, environment, ...), but on this thread, the
        /// library's other threads helping, returning the report once it is made.
        /// `progress` is called on this thread.
        [[nodiscard]] Result<drc::Report> checkDesignRulesAndWait(drc::RuleSet rules, std::optional<Environment> environment,
                                                                  drc::ProgressCallback progress = {}) const;
        /// As checkDesignRulesAndWait(designRules(environment, rules), environment, ...).
        [[nodiscard]] Result<drc::Report> checkDesignRulesAndWait(const Environment& environment, const CustomRules* rules,
                                                                  drc::ProgressCallback progress = {}) const;
        /// As checkDesignRulesAndWait(designRules(context), context.boardEnvironment(*this), ...).
        [[nodiscard]] Result<drc::Report> checkDesignRulesAndWait(const ProjectContext& context, drc::ProgressCallback progress = {}) const;

        /// Whether `report` describes this board as it now is: false once an edit, or
        /// a change to the fills it measured, has come since the check began.  Item
        /// references in a stale report may name other items.
        [[nodiscard]] bool isCurrent(const drc::Report& report) const;

        /// The DesignRules job's report on the board as it now stands under the
        /// standard inputs; null until the job has been asked for and committed since
        /// the board last changed, or if it failed (see jobError()).
        [[nodiscard]] std::shared_ptr<const drc::Report> designRuleReport() const noexcept;
        /// @}

        /// @name Filling zones
        ///
        /// Refilling copies the board, `environment` (with a copy of its
        /// project) and `rules`, then fills on another thread, so the board
        /// may be read, edited or destroyed meanwhile; the environment's text
        /// resolvers are called from that thread.  Copper zones are filled one
        /// at a time, highest rank first: a teardrop area above any other
        /// zone, then the higher `priority` (none counting as 0), then the
        /// later UUID.  Each is filled against the fills of the zones ranked
        /// above it, new or cached; then, once every zone is filled, each
        /// one's islands are found among all the fills, and the completion is
        /// called with each zone's result in fill order.  Rule areas are not
        /// filled.  The results are
        /// written back by passing each to applyZoneFill, on the thread that
        /// owns the board, in the order they arrive.  When the board has
        /// changed since the refill began the result is refused, and
        /// the rest of the refill abandoned, with ErrorCode::DocumentChanged.
        /// Writing a result back replaces the zone's fill (see zoneFills()).
        /// With `refillLowerPriority`, every zone ranked below the highest
        /// named is refilled too, as their fills depend on it.  A zone that
        /// is not this board's fails the call at once, through the
        /// completion, with ErrorCode::InvalidArgument.
        ///
        /// A zone's fill is found layer by layer, in board coordinates, its
        /// curves kept exact (conventions of this library where the
        /// specification is silent are marked *).  "A rule" below is the
        /// custom rules' constraint for the zone and the item named, as
        /// ClearanceResolver::ruleValue() finds it.
        ///
        ///  1. Its outline: its first `polygon` less the later ones (its
        ///     cutouts), with every corner of both chamfered or filleted by
        ///     `smoothing` (not a teardrop's): a chamfer reaches along each
        ///     side the lesser of the radius and half the side, and a fillet
        ///     no more than half of either side.  A corner next to a curve is
        ///     smoothed against the chord the board's `rules.max_error` would
        ///     flatten the curve's end to.  The outline is clipped to the
        ///     board's Edge.Cuts region (below) when that is valid.
        ///  2. Taken away:
        ///     - Edge.Cuts shapes' centre lines, grown by an `edge_clearance`
        ///       rule, else the project's `rules.min_copper_edge_clearance`
        ///       (0.5 mm without it; for the legacy -0.01, half the widest
        ///       Edge.Cuts stroke).  A negative clearance clears none.
        ///     - Other nets' pads, vias, tracks and routed arcs (their copper
        ///       from copperShapes()), grown by the larger of the clearance
        ///       ClearanceResolver gives the pair and a `physical_clearance`
        ///       rule.
        ///     - Other copper (graphics, text, dimensions and so on): of other
        ///       nets, grown by the larger of a `clearance` and a
        ///       `physical_clearance` rule, where one matches; of the zone's
        ///       net, by a `physical_clearance` rule, which also clears the
        ///       zone's own net's vias, tracks and routed arcs that connect to
        ///       it (but not its pads that do).  A barcode's symbol and
        ///       text boxes, turned with it, are grown by 1 mm, or by such a
        ///       rule.
        ///     - Holes, grown by the larger of a `hole_clearance` rule (else
        ///       the project's `rules.min_hole_clearance`, 0.25 mm without
        ///       it) and a `physical_hole_clearance` rule; but not the drills
        ///       of the zone's net's pads that connect to it (thermal ones
        ///       even with no spokes left), nor of its vias that do unless a
        ///       `physical_hole_clearance` rule matches.  A pad or via with no
        ///       land on the layer does not connect.
        ///     - Keepouts forbidding copper pours on the layer, exactly.
        ///     - The fills of zones ranked above: their own net's as they
        ///       are, other nets' grown by the pair's clearance.
        ///     A custom pad whose options ask for its convex hull takes the
        ///     hull of its land grown by the gap.  A negative gap takes
        ///     nothing away, rather than letting the fill overlap.
        ///  3. Its own net's pads, by their connection: solid; none (the land
        ///     grown by the larger of the zone's `connect_pads` clearance and
        ///     a `physical_clearance` rule taken away); or thermal reliefs
        ///     (the land grown by the thermal gap taken away).  Its vias
        ///     connect solidly unless a `zone_connection` rule says none.
        ///  4. Thermal spokes proposed: square-ended spokes from the
        ///     middle of the land's box in the pad's frame, four or the zone's
        ///     `thermalSpokeCount`, at the spoke angle and evenly turned from
        ///     it, reaching that box grown by the gap
        ///     and half `min_thickness`.  One is kept where its far end, on the
        ///     nanometre grid, lies strictly inside (not on the boundary of)
        ///     the fill as step 5 would leave it, every pad's gap taken away;
        ///     it is clipped to what step 2 leaves and kept out of other pads'
        ///     gaps.
        ///  5. The fill and its spokes filtered for `min_thickness`: shrunk
        ///     by half of it less a micrometre with square joins (see
        ///     geo::BRep::Join), blobs whose board-aligned box is then less
        ///     than it on its longer side dropped, the rest grown back with
        ///     round joins, and clipped to the fill as it was.
        ///  6. Once every zone is filled: its separate parts connect to its
        ///     net where they meet its pads, vias, tracks, routed arcs or copper
        ///     graphics, or a connected part of a fill of its net, new or kept (sharing area,
        ///     an edge or a point; see geo::BRep::meets()).
        ///     The rest are islands, removed or kept (and marked) by
        ///     `island_removal_mode`; when none of the zone's parts on the
        ///     layer connects, or the zone is a teardrop area, every part is
        ///     kept, none marked.  A zone with no net shares it with nothing.
        ///     A hatched zone's fill is hatched in step 5, after it is shrunk
        ///     and before it is grown back, between bars `hatch_thickness`
        ///     wide (at least `min_thickness` and 1 µm).  Each hole is built
        ///     square, `hatch_gap` and `min_thickness` across, with its corner
        ///     of least x and y on a multiple of the pitch (bar and gap) from
        ///     the board's origin.  With `furtherHatchGaps` the gaps come in
        ///     turn, both ways, and the pitch is a bar and gap of each.  It is smoothed by `hatch_smoothing_level`
        ///     and `hatch_smoothing_value` (S rounded to the nanometre; levels
        ///     above two as two, the arcs being exact), turned about the
        ///     origin by `hatch_orientation`, moved by the layer's
        ///     `hatch_position` (the zone's, else the board's `setup`
        ///     `zone_defaults`, else none) modulo the pitch, then clipped to
        ///     the shrunk fill shrunk further by the bar width less
        ///     `min_thickness` (at least twice `rules.max_error`) and to its
        ///     stored outline on the board (unsmoothed, unclipped, flattened
        ///     within `rules.max_error`) shrunk by `min_thickness`, both with
        ///     square joins.  `hatch_border_algorithm` changes nothing.
        ///     A clipped hole under `hatch_min_hole_area` × (gap +
        ///     `min_thickness`)², or whose interior wholly holds a solidly
        ///     connected via's land on the layer, within the outline clipped
        ///     to the board edge, is dropped; a hole may cut other pads and
        ///     spokes.  (A thermal relief's ring, beyond its gap, would spare
        ///     a hole that wholly held it, but none can: holes are clipped
        ///     inside the fill, whose edge the ring begins at.)  Growing the
        ///     fill back narrows each hole by half `min_thickness` less a
        ///     micrometre, round where it is concave, so that an unclipped
        ///     one is about `hatch_gap` across; no blobs are dropped after the
        ///     holes are cut.
        ///     Its vias connect by a `zone_connection` rule, else
        ///     by the zone's connection (thermal reliefs for through-hole pads
        ///     only counting as solid): thermal reliefs (a
        ///     `thermal_relief_gap` rule's gap, else the zone's, and a
        ///     `thermal_spoke_width` rule's width, else the zone's, spokes on
        ///     the board's axes) when the gap is positive, else solidly; or
        ///     none.
        ///
        /// Settings a zone or pad leaves out come from the project's
        /// `defaults.zones`, else the built-in ones: 0.5 mm clearance, 0.25 mm
        /// minimum thickness, thermal reliefs with a 0.5 mm gap and 0.5 mm
        /// spokes, and removing every island (or, by area, those under
        /// 10 mm²); and for hatching, 1 mm bars, 1.5 mm gaps, 0°, no
        /// smoothing (a smoothing value of 0.1) and a minimum hole ratio of
        /// 0.15 (which has no project default).  A pad's connection is its padstack layer's, else its
        /// own, else a `zone_connection` rule's, else its footprint's, else
        /// the zone's; its thermal gap and spoke width are its padstack
        /// layer's, else its own (a width no narrower than `min_thickness`),
        /// else a `thermal_relief_gap` or `thermal_spoke_width` rule's, else
        /// the zone's; its spoke angle is its padstack layer's, else its own,
        /// else 45° for a circle or a custom pad on a circular anchor and 90°
        /// otherwise.  A teardrop area connects pads solidly.  Not yet taken
        /// into account: custom pads' thermal templates.  A thieving zone,
        /// having no net, is filled on the first of its copper layers,
        /// cleared from all copper and its islands kept, then stamped with
        /// its pattern (a missing one the new zone's), turned by its
        /// orientation and phased by the layer's hatch_position: dots or
        /// squares wherever one fits strictly inside, or a cross-hatch inside
        /// a border `width` wide.  Every zone's new fill marks it filled
        /// (`fill yes`).
        ///
        /// The board's Edge.Cuts region: its own and its footprints'
        /// Edge.Cuts shapes, closed ones as they are and the rest joined end
        /// to end where they meet within 0.01 mm, nested even-odd (a loop
        /// inside another cuts it out, a loop inside that adds back).  It is
        /// valid only when every run closes and no loop crosses itself or
        /// another; a board without a valid one is not clipped.
        /// @{

        /// Refill `zone` and, with `refillLowerPriority`, the zones its fill bears on, calling
        /// `completion` when done.
        void refillZone(const board::ZoneItem& zone, const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion,
                        bool refillLowerPriority = true) const;
        /// Refill each of `zones` and, with `refillLowerPriority`, the zones their fills bear on,
        /// calling `completion` when done.
        void refillZones(ZoneIterator zones, const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion,
                         bool refillLowerPriority = true) const;
        /// Refill every zone of the board.
        void refillZones(const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion) const;

        /// As the same calls with context.boardEnvironment(*this) and the
        /// context's rules.  What they need of the context is copied too, so
        /// that need not outlive the call.
        void refillZone(const board::ZoneItem& zone, const ProjectContext& context, board::ZoneFillCompletion completion, bool refillLowerPriority = true) const;
        /// As refillZones() of those zones, under `context`.
        void refillZones(ZoneIterator zones, const ProjectContext& context, board::ZoneFillCompletion completion, bool refillLowerPriority = true) const;
        /// As refillZones() of every zone of the board, under `context`.
        void refillZones(const ProjectContext& context, board::ZoneFillCompletion completion) const;

        /// Replace one zone's fill with its new fill, returning the zone.
        [[nodiscard]] Result<const board::ZoneItem*> applyZoneFill(const board::ZoneFillResult& result);

        /// `text` with its text variables (`${NAME}`) expanded, and then, when
        /// `environment.expandEnvironmentVariables` is set, its environment
        /// variables (`${NAME}`, `$(NAME)`, `$NAME`, and `%NAME%` on Windows).
        /// Text variables are looked up in `environment.textResolvers` and
        /// `environment.textVariables`, the title block, footprint
        /// cross-references, the board's built-in names, the `text_variables`
        /// of `environment.project`, then the legacy board properties.
        ///
        /// A cross-reference `${TARGET:MEMBER}` is MEMBER of the footprint
        /// whose UUID is TARGET, else of the first in board order whose
        /// reference is TARGET without regard to case; MEMBER is any token or
        /// `PROPERTY.NAME` of that footprint, its fields shown in its own
        /// context.  The built-in names are `FILENAME` and `FILEPATH` (of
        /// `environment.boardPath`), `PROJECTNAME` (the stem of
        /// `environment.projectPath`), `VARIANT`, `VARIANT_DESC` (empty with
        /// no variant), `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`,
        /// `CURRENT_TIME_LOCALE` (local time), and `VCSHASH` and
        /// `VCSSHORTHASH` (the head commit of the Git working tree holding
        /// the project, else the board; `no hash` without one).
        ///
        /// `VARIANT_DESC` is read from the board's `variants`, the variant
        /// matched without regard to case; `DRILL_OPERATIONS`,
        /// `DRILL_SITES` and `DRILL_GROUPS` count the holes a drill map can
        /// mark, their distinct locations and their drill-symbol groups.  A cross-reference naming no footprint, or no member of
        /// it, shows `<Unresolved: TARGET:MEMBER>`.
        ///
        /// `@{...}` is calculated after the references in it are expanded;
        /// one that fails is kept, its references expanded.  Unresolved
        /// references are kept verbatim; `\${` and `\@{` give a literal `${`
        /// and `@{`.  `upper` and `lower` use ICU's full root-locale case
        /// mapping.  The version-control functions read, with libgit2, the
        /// Git repository holding the project (else the board, else the
        /// working directory), and give `<unknown>` without one; a
        /// `vcsfile...` file is relative to that directory unless
        /// absolute.
        [[nodiscard]] std::string expandTextVariables(std::string_view text, const Environment& environment) const;

        /// The effective component classes of `footprint`, one of this
        /// board's, in lexical order: its stored `component_classes`, those of
        /// the assignments of `environment.project` it matches (its fields
        /// with the overrides of `environment.variant`), and, when the project
        /// enables sheet classes, the sheet path of each footprint of the
        /// board whose path matches its own.  None when an assignment's match
        /// turns on a valid `CUSTOM` expression, which is not evaluated.  A
        /// `ROTATION` condition compares the footprint's stored angle.
        [[nodiscard]] std::optional<StringList> componentClasses(const board::FootprintInstanceItem& footprint, const Environment& environment) const;

        /// The identifier of each element of `layers`, by index.
        [[nodiscard]] const std::vector<ItemId>& layerIds() const { return idsOf(&board::Content::layers); }

        /// The index in `layers` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLayer(ItemId id) const { return indexIn(&board::Content::layers, id); }

        /// The element of `layers` with this identifier, or nullptr.
        [[nodiscard]] const board::LayerDefinition* findLayer(ItemId id) const { return findIn(&board::Content::layers, id); }

        /// The identifier of each element of `properties`, by index.
        [[nodiscard]] const std::vector<ItemId>& propertyIds() const { return idsOf(&board::Content::properties); }

        /// The index in `properties` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfProperty(ItemId id) const { return indexIn(&board::Content::properties, id); }

        /// The element of `properties` with this identifier, or nullptr.
        [[nodiscard]] const board::Property* findProperty(ItemId id) const { return findIn(&board::Content::properties, id); }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&board::Content::items); }

        /// The index in `items` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&board::Content::items, id); }

        /// The element of `items` with this identifier, or nullptr.
        [[nodiscard]] const board::Item* find(ItemId id) const { return findIn(&board::Content::items, id); }

        /// The item whose own `uuid` is this one (see Document::findByUuidIn).
        [[nodiscard]] Result<const board::Item*> find(const Uuid& uuid) const {
            return findByUuidIn(&board::Content::items, uuid).transform([this](ItemId id) { return find(id); });
        }

        /// The identifier of each element of `embeddedFiles`, by index.
        [[nodiscard]] const std::vector<ItemId>& embeddedFileIds() const { return idsOf(&board::Content::embeddedFiles); }

        /// The index in `embeddedFiles` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfEmbeddedFile(ItemId id) const { return indexIn(&board::Content::embeddedFiles, id); }

        /// The element of `embeddedFiles` with this identifier, or nullptr.
        [[nodiscard]] const EmbeddedFileEntry* findEmbeddedFile(ItemId id) const { return findIn(&board::Content::embeddedFiles, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&board::Content::leadingComments); }

        /// The index in `leadingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&board::Content::leadingComments, id); }

        /// The element of `leadingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&board::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&board::Content::trailingComments); }

        /// The index in `trailingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&board::Content::trailingComments, id); }

        /// The element of `trailingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&board::Content::trailingComments, id); }
        /// @}

        /// @name Settings
        ///
        /// The board's settings by name, as QiCad/Settings.hpp describes them: those
        /// its own file holds (`general.thickness`, `paper`, `title_block.*` and `setup.*`) and those of its project it
        /// reads (`board.*`, `net_settings.*`, `text_variables.*`, `pcbnew.*`,
        /// `component_class_settings.*` and `tuning_profiles.*`).  A project setting is read from the project
        /// given, and without one has no value, so its default is in effect:
        ///
        ///     Result<Setting> clearance = board.setting("board.design_settings.rules.min_clearance", &project);
        ///     board.setSetting("setup.pad_to_mask_clearance", Json(0.05));
        ///
        /// Setting a value the board's file holds changes the board by one
        /// transaction; setting one of the project's changes the project, by one
        /// of its own.  Neither is written.
        /// @{

        /// Reads from a board file only the forms that hold its settings,
        /// `version`, `generator`, `general`, `paper`, `title_block`,
        /// `layers` and `setup`, passing over the rest unread: quick, however large the
        /// board, for its settings and its project's.  The board read has nothing else.
        [[nodiscard]] static Result<ReadResult<Board>> readSettings(const std::filesystem::path& path, const ReadOptions& options = {});

        /// Writes the board's settings into the board file at `path`: of
        /// `general`, `paper`, `title_block` and `setup`, each that differs from the file's is put in place of
        /// it, added or removed, written as `options` says, and every other byte
        /// of the file is left as it is (nothing is written when none differs).
        /// So a board readSettings() read is saved.  Fails with
        /// ErrorCode::ConversionRefused, writing nothing, when they would be
        /// written in another format version than the file's: write() the whole
        /// board then.
        [[nodiscard]] Result<void> writeSettings(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// The settings a board has.  They are every one its file holds and every
        /// one of its project's groups known, maps (`text_variables.*`) included.
        [[nodiscard]] static std::vector<SettingDescription> settingDescriptions();

        /// The board's settings: those its file holds, then those of `project`
        /// known (whether set or not), each entry of their maps, and anything
        /// else they hold.
        [[nodiscard]] std::vector<Setting> settings(const Project* project = nullptr) const;

        /// The setting `name`.  Besides those settings() lists, a member of a
        /// value the project holds can be named, `board.ipc2581.mpn` say.
        /// Fails with ErrorCode::InvalidArgument when there is no such setting.
        [[nodiscard]] Result<Setting> setting(std::string_view name, const Project* project = nullptr) const;

        /// Sets the setting `name` to `value`, or without one removes it, so that
        /// its default is in effect; making the groups it is in, in the
        /// project, as needed.  Nothing changes when it already has that value.
        /// Fails, with nothing changed, as setting() does, with
        /// ErrorCode::TypeMismatch for a value that is not of its type, with
        /// ErrorCode::InvalidArgument for a project setting without a project,
        /// and as reading the board or project strictly would with it.
        Result<void> setSetting(std::string_view name, const std::optional<Json>& value = std::nullopt, Project* project = nullptr);
        /// @}

        /// @name Reading and writing
        ///
        /// Reading accepts format versions up to board::versions::newestReadable and
        /// converts older boards.  A newer version fails strictly and is read with a
        /// diagnostic in lenient mode.  Writing always declares board::versions::current,
        /// with `at` footprint placement; a board (or footprint) read from a newer
        /// version is refused unless options allow the downgrade, and a footprint
        /// whose placement cannot be expressed that way (a non-unit scale, or content
        /// whose frame is unspecified) makes writing fail with
        /// ErrorCode::ConversionRefused.  WriteOptions::indent is the S-expression
        /// indentation (-1: compact).
        /// @{

        /// Parse board text strictly.
        [[nodiscard]] static Result<Board> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Board>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_pcb".
        [[nodiscard]] static Result<Board> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Board>> read(const std::filesystem::path& path, const ReadOptions& options);

        /// The text of a Board (validated per options).
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_pcb".  An existing
        /// file with a newer format version is not overwritten unless options allow
        /// the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this Board.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        /// Whether the document has changes since it was last read or saved, in
        /// its content (see Document::documentModificationState()) or its zones' fills.
        [[nodiscard]] bool documentModificationState() const;

        /// Boards are equal when their content and zones' fills are.
        friend bool operator==(const Board& a, const Board& b);
        /// @}

    private:
        friend struct detail::BoardAccess;
        friend class detail::Located<Board>;

        /// Selects the constructor making a job's copy of a board.
        struct ForJob {
            explicit ForJob() = default;
        };

        /// See copyWithoutHistory().
        Board(const Board& other, WithoutHistory tag) : Document(other, tag), _nets(other._nets), _copperIndex(other._copperIndex), _jobs(other._jobs) {}

        /// A copy of `other` with its content, identifiers and revision, every
        /// list numbered, for threads to read; no history, and no fills.
        Board(const Board& other, ForJob /*tag*/);

        void markSaved() const;

        /// What `item` draws on `layer`, as layerShapes() but before any mask or
        /// paste margins, and without the openings vias and exposed copper make
        /// in a mask; `fills` null means
        /// a job's copy, whose zones' fills must be passed to it.  `wholeLandsOnly`
        /// gives only pads and vias, their own holes left undrilled; `holes`
        /// is as copperShapes() has it.  `lines`,
        /// when given, gathers the lines of the text drawn, on the board.
        /// `undrawn` is as copperShapes() has it.
        [[nodiscard]] Result<std::vector<board::CopperShape>> shapesOn(const board::Item& item, const std::string& layer, const Environment& environment,
                                                                       const board::ZoneFills* fills, bool wholeLandsOnly = false,
                                                                       std::vector<detail::TextLine>* lines = nullptr,
                                                                       board::LandHoles holes = board::LandHoles::Drilled,
                                                                       std::vector<board::UndrawnItem>* undrawn = nullptr) const;

        /// The zones' fills to draw with, or null for a job's copy, which has
        /// none of its own.
        [[nodiscard]] const board::ZoneFills* ownFills() const noexcept { return _forJob ? nullptr : &zoneFills(); }

        /// The top-level item and child index of `zone`, if it is on this board.
        [[nodiscard]] std::optional<std::pair<ItemId, std::optional<std::size_t>>> whereIs(const board::ZoneItem& zone) const;

        /// Starts job `kind`, returning which document's jobs it is one of.
        std::uint64_t startJobOf(board::JobKind kind);

        /// Whether job `kind` has a result, or has failed, for this as it now
        /// stands, starting it if not; and then waiting for it, if `wait`.
        /// ErrorCode::InvalidArgument unless `jobs` is which jobs this one's are.
        [[nodiscard]] Result<bool> jobFinished(board::JobKind kind, std::uint64_t jobs, bool wait);

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
        /// Has this thread's event loop ask `waiting` whether what it waits for
        /// has finished, now and as each job does, and call what it returns.
        void whenFinished(std::function<std::function<void()>(Board&)> waiting);
#endif

        /// What job `Kind`, which has finished, gives.
        template <board::JobKind Kind>
        [[nodiscard]] board::JobOutcome<Kind> jobOutcome() const;

        detail::Cache<std::vector<NetName>> _nets;
        /// The tracks, vias and pads near each land, for layer removal.
        detail::Cache<std::shared_ptr<const detail::CopperIndex>> _copperIndex;
        detail::BoardJobsHolder _jobs;
        bool _forJob = false;
    };

    /// @cond
    extern template board::JobOutcome<board::JobKind::Snapshot> Board::jobOutcome<board::JobKind::Snapshot>() const;
    extern template board::JobOutcome<board::JobKind::TextSubstitution> Board::jobOutcome<board::JobKind::TextSubstitution>() const;
    extern template board::JobOutcome<board::JobKind::SpatialIndex> Board::jobOutcome<board::JobKind::SpatialIndex>() const;
    extern template board::JobOutcome<board::JobKind::Clearances> Board::jobOutcome<board::JobKind::Clearances>() const;
    extern template board::JobOutcome<board::JobKind::ZoneFill> Board::jobOutcome<board::JobKind::ZoneFill>() const;
    extern template board::JobOutcome<board::JobKind::DesignRules> Board::jobOutcome<board::JobKind::DesignRules>() const;
    /// @endcond

    namespace detail {
        /// `item` without the zones' fills a footprint's content may hold.
        [[nodiscard]] board::Item withoutZoneFills(board::Item item);
    }  // namespace detail

    /// Changes a Board within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Board> : public detail::MutableBase<Board> {
    public:
        using MutableBase::MutableBase;

        /// Set board::Content::version.
        void setVersion(std::int64_t value) { set(&board::Content::version, std::move(value)); }

        /// Set board::Content::generator.
        void setGenerator(std::optional<Generator> value) { set(&board::Content::generator, std::move(value)); }

        /// Set board::Content::generalSettings.
        void setGeneralSettings(std::optional<board::GeneralSettings> value) { set(&board::Content::generalSettings, std::move(value)); }

        /// Set board::Content::pageSetup.
        void setPageSetup(std::optional<PageSetup> value) { set(&board::Content::pageSetup, std::move(value)); }

        /// Set board::Content::titleBlock.
        void setTitleBlock(std::optional<TitleBlock> value) { set(&board::Content::titleBlock, std::move(value)); }

        /// Replace all of `layers`; every element gets a new identifier.
        void setLayers(std::vector<board::LayerDefinition> value) { set(&board::Content::layers, std::move(value)); }

        /// Set board::Content::setup.
        void setSetup(std::optional<board::Setup> value) { set(&board::Content::setup, std::move(value)); }

        /// Sets the drill and place file origin, adding a `setup` when the board
        /// has none.
        void setOrigin(Point2d value) {
            auto s = document().setup().value_or(board::Setup{});
            s.auxiliaryAxisOrigin = value;
            setSetup(std::move(s));
        }

        /// Replace all of `properties`; every element gets a new identifier.
        void setProperties(std::vector<board::Property> value) { set(&board::Content::properties, std::move(value)); }

        /// Replace all of `items`; every element gets a new identifier, and zones lose any fill they
        /// carry.
        void setItems(std::vector<board::Item> value) {
            for (auto& item : value) {
                item = detail::withoutZoneFills(std::move(item));
            }
            set(&board::Content::items, std::move(value));
        }

        /// Set board::Content::embeddedFonts.
        void setEmbeddedFonts(std::optional<bool> value) { set(&board::Content::embeddedFonts, std::move(value)); }

        /// Replace all of `embeddedFiles`; every element gets a new identifier.
        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&board::Content::embeddedFiles, std::move(value)); }

        /// Replace all of `leadingComments`; every element gets a new identifier.
        void setLeadingComments(std::vector<Comment> value) { set(&board::Content::leadingComments, std::move(value)); }

        /// Replace all of `trailingComments`; every element gets a new identifier.
        void setTrailingComments(std::vector<Comment> value) { set(&board::Content::trailingComments, std::move(value)); }

        /// Flip `items` to the other side of the board, mirroring them across
        /// `axis`, and replace the board's items with the same identifiers
        /// (Item::id) by the flipped values (items with none, or none on the
        /// board, are only flipped in `items`).  Points are reflected and angles turned to
        /// match; front and back layers swap (`F.` and `B.` names), and inner
        /// copper layers are taken in the reverse order of the board's stack.
        /// Text is mirrored, by toggling its justification's `mirror`, and the
        /// picture of an image by its pixels, as a PNG from then on; one that
        /// cannot be decoded is moved and turned but not mirrored.
        /// Conventions chosen by this library, where the format specification
        /// gives none:
        ///  * A footprint's angle stays the one seen from the front, as
        ///    `docs/Footprint File Format.md` gives it: across a vertical line it
        ///    becomes 180° less it, across a horizontal one its negative.  Its
        ///    children are mirrored across its own x axis to match, and its
        ///    scale, private layers, stackup and 3D models are not changed.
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
        const board::FootprintInstanceItem& placeFootprint(const Footprint& footprint, geo::RigidTransform position);

        /// Append to `layers`, returning the new element's identifier.
        ItemId addLayer(board::LayerDefinition value) { return add(&board::Content::layers, std::move(value)); }

        /// Insert into `layers` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLayer(std::size_t index, board::LayerDefinition value) {
            return insert(&board::Content::layers, index, std::move(value));
        }

        /// Remove the element of `layers` with this identifier.
        [[nodiscard]] Result<void> removeLayer(ItemId id) { return remove(&board::Content::layers, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLayer(ItemId id, board::LayerDefinition value) { return replace(&board::Content::layers, id, std::move(value)); }

        /// Append to `properties`, returning the new element's identifier.
        ItemId addProperty(board::Property value) { return add(&board::Content::properties, std::move(value)); }

        /// Insert into `properties` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertProperty(std::size_t index, board::Property value) {
            return insert(&board::Content::properties, index, std::move(value));
        }

        /// Remove the element of `properties` with this identifier.
        [[nodiscard]] Result<void> removeProperty(ItemId id) { return remove(&board::Content::properties, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceProperty(ItemId id, board::Property value) { return replace(&board::Content::properties, id, std::move(value)); }

        /// Append to `items`, returning the new element's identifier.  An item
        /// brings no zone fills to a board: see Board::setZoneFill().
        ItemId addItem(board::Item value) { return add(&board::Content::items, detail::withoutZoneFills(std::move(value))); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, board::Item value) {
            return insert(&board::Content::items, index, detail::withoutZoneFills(std::move(value)));
        }

        /// Remove the element of `items` with this identifier.
        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&board::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, board::Item value) { return replace(&board::Content::items, id, detail::withoutZoneFills(std::move(value))); }

        /// As removeItem(ItemId), finding the element by its own UUID.
        [[nodiscard]] Result<void> removeItem(const Uuid& uuid) { return remove(&board::Content::items, uuid); }

        /// As replaceItem(ItemId, ...), finding the element by its own UUID.
        [[nodiscard]] Result<void> replaceItem(const Uuid& uuid, board::Item value) {
            return replace(&board::Content::items, uuid, detail::withoutZoneFills(std::move(value)));
        }

        /// Append to `embeddedFiles`, returning the new element's identifier.
        ItemId addEmbeddedFile(EmbeddedFileEntry value) { return add(&board::Content::embeddedFiles, std::move(value)); }

        /// Insert into `embeddedFiles` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertEmbeddedFile(std::size_t index, EmbeddedFileEntry value) {
            return insert(&board::Content::embeddedFiles, index, std::move(value));
        }

        /// Remove the element of `embeddedFiles` with this identifier.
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

        /// Remove the element of `leadingComments` with this identifier.
        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&board::Content::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) { return replace(&board::Content::leadingComments, id, std::move(value)); }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&board::Content::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&board::Content::trailingComments, index, std::move(value));
        }

        /// Remove the element of `trailingComments` with this identifier.
        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&board::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) { return replace(&board::Content::trailingComments, id, std::move(value)); }
    };

    /// A shared Board.
    using BoardPtr = std::shared_ptr<Board>;

}  // namespace qicad
