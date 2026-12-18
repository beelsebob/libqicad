// A footprint, in a footprint file (`*.kicad_mod`) or on a board.  The
// conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/Versions.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Unrecognized.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad {

    namespace board {

        /// The content of a Footprint: a plain value, which readers fill and other
        /// documents embed.  A board holds one for each placed footprint
        /// (board::FootprintInstance, which adds the placement).
        struct FootprintContent {
            std::string libraryId;
            std::optional<std::int64_t> version;
            /// The program that wrote the document, as read; a new document names
            /// this library (Generator::currentLibQiCad).
            std::optional<Generator> generator;
            std::optional<std::string> description;
            std::optional<std::string> tags;
            /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
            /// read as `exclude_from_pos_files` and `exclude_from_bom`.
            StringList attributes;
            StringList privateLayers;
            std::optional<double> height;
            StringList netTiePadGroups;
            std::optional<bool> duplicatePadNumbersAreJumpers;
            /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
            std::vector<StringList> jumperPadGroups;
            std::optional<double> solderMaskMargin;
            std::optional<double> solderPasteMargin;
            std::optional<double> solderPasteMarginRatio;
            std::optional<double> clearance;
            /// As for board::PadItem::zoneConnect.
            std::optional<std::int64_t> zoneConnect;
            /// `(component_classes (class NAME) ...)`
            StringList componentClasses;
            std::optional<bool> embeddedFonts;
            std::vector<EmbeddedFileEntry> embeddedFiles;
            /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
            StringList stackup;
            /// `(units (unit ...) ...)`
            std::vector<board::FootprintUnit> units;
            CustomProperties customProperties;
            std::vector<board::FootprintItem> items;
            /// The fills of the zones among `items`, as a footprint file holds
            /// them, in order of `item`.  A placed footprint's are moved to its
            /// Board's zoneFills().
            std::vector<board::StoredZoneFill> zoneFills;
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const FootprintContent&, const FootprintContent&) = default;
        };

    }  // namespace board

    /// A footprint definition: the record of a footprint-library item file
    /// (`*.kicad_mod`).  A board holds the content of one for each placed
    /// footprint (board::FootprintContent, in board::FootprintInstance).
    ///
    /// `version` holds the version the file declared, if any
    /// (informational: the content is held version-independently, and writing
    /// always declares board::footprintVersions::current).  In a board, a footprint's own
    /// version is kept as read but not written: the board version governs it.
    /// Members that belong to a particular copy on a board (UUIDs of its
    /// children, a `library:` prefix on the name, and `net`, `pinfunction` and
    /// `pintype` assignments) are kept, but are not written into a footprint
    /// file unless WriteOptions::keepBoardInstanceData is set.
    ///
    /// `(footprint LIB-ID MEMBER ...)`; `module` is accepted as the legacy name.
    /// From board::versions::footprintLibraryHeader a file has it in a
    /// `(kicad_footprint_lib (version N) ... (footprint ...))` record, which is taken
    /// off when read.  Of several footprints in one the first by name is read.
    ///
    /// The comments outside the record (leadingComments(), trailingComments())
    /// belong to a footprint file; they are not written in a board.
    class Footprint : public Document<Footprint, board::FootprintContent> {
    public:
        /// A document holding `content`, with no undo history and no file.
        /// Its items have no parent(), whatever footprint they came from.
        explicit Footprint(board::FootprintContent content);

        Footprint() = default;

        /// Copying is explicit (`Footprint copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Footprint(const Footprint&) = default;
        Footprint(Footprint&&) noexcept = default;
        Footprint& operator=(const Footprint&) = delete;
        Footprint& operator=(Footprint&&) noexcept = default;
        ~Footprint() = default;

        /// A new, empty library footprint named `name` at the current format
        /// version.
        explicit Footprint(std::string name);

        [[nodiscard]] const std::string& libraryId() const noexcept { return content().libraryId; }

        [[nodiscard]] const std::optional<std::int64_t>& version() const noexcept { return content().version; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibQiCad).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        [[nodiscard]] const std::optional<std::string>& description() const noexcept { return content().description; }

        [[nodiscard]] const std::optional<std::string>& tags() const noexcept { return content().tags; }

        /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
        /// read as `exclude_from_pos_files` and `exclude_from_bom`.
        [[nodiscard]] const StringList& attributes() const noexcept { return content().attributes; }

        [[nodiscard]] const StringList& privateLayers() const noexcept { return content().privateLayers; }

        [[nodiscard]] const std::optional<double>& height() const noexcept { return content().height; }

        [[nodiscard]] const StringList& netTiePadGroups() const noexcept { return content().netTiePadGroups; }

        [[nodiscard]] const std::optional<bool>& duplicatePadNumbersAreJumpers() const noexcept { return content().duplicatePadNumbersAreJumpers; }

        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        [[nodiscard]] const std::vector<StringList>& jumperPadGroups() const noexcept { return content().jumperPadGroups; }

        [[nodiscard]] const std::optional<double>& solderMaskMargin() const noexcept { return content().solderMaskMargin; }

        [[nodiscard]] const std::optional<double>& solderPasteMargin() const noexcept { return content().solderPasteMargin; }

        [[nodiscard]] const std::optional<double>& solderPasteMarginRatio() const noexcept { return content().solderPasteMarginRatio; }

        [[nodiscard]] const std::optional<double>& clearance() const noexcept { return content().clearance; }

        /// As for board::PadItem::zoneConnect.
        [[nodiscard]] const std::optional<std::int64_t>& zoneConnect() const noexcept { return content().zoneConnect; }

        /// `(component_classes (class NAME) ...)`
        [[nodiscard]] const StringList& componentClasses() const noexcept { return content().componentClasses; }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return content().embeddedFiles; }

        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        [[nodiscard]] const StringList& stackup() const noexcept { return content().stackup; }

        /// `(units (unit ...) ...)`
        [[nodiscard]] const std::vector<board::FootprintUnit>& units() const noexcept { return content().units; }

        [[nodiscard]] const CustomProperties& customProperties() const noexcept { return content().customProperties; }

        [[nodiscard]] const std::vector<board::FootprintItem>& items() const noexcept { return content().items; }

        /// The pads among `items`, in order.
        [[nodiscard]] FootprintPadIterator pads() const;

        /// The zones among `items`, in order.
        [[nodiscard]] ZoneIterator zones() const;

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        /// The identifier of each element of `attributes`, by index.
        [[nodiscard]] const std::vector<ItemId>& attributeIds() const { return idsOf(&board::FootprintContent::attributes); }

        [[nodiscard]] std::optional<std::size_t> indexOfAttribute(ItemId id) const { return indexIn(&board::FootprintContent::attributes, id); }

        [[nodiscard]] const std::string* findAttribute(ItemId id) const { return findIn(&board::FootprintContent::attributes, id); }

        /// The identifier of each element of `privateLayers`, by index.
        [[nodiscard]] const std::vector<ItemId>& privateLayerIds() const { return idsOf(&board::FootprintContent::privateLayers); }

        [[nodiscard]] std::optional<std::size_t> indexOfPrivateLayer(ItemId id) const { return indexIn(&board::FootprintContent::privateLayers, id); }

        [[nodiscard]] const std::string* findPrivateLayer(ItemId id) const { return findIn(&board::FootprintContent::privateLayers, id); }

        /// The identifier of each element of `netTiePadGroups`, by index.
        [[nodiscard]] const std::vector<ItemId>& netTiePadGroupIds() const { return idsOf(&board::FootprintContent::netTiePadGroups); }

        [[nodiscard]] std::optional<std::size_t> indexOfNetTiePadGroup(ItemId id) const { return indexIn(&board::FootprintContent::netTiePadGroups, id); }

        [[nodiscard]] const std::string* findNetTiePadGroup(ItemId id) const { return findIn(&board::FootprintContent::netTiePadGroups, id); }

        /// The identifier of each element of `jumperPadGroups`, by index.
        [[nodiscard]] const std::vector<ItemId>& jumperPadGroupIds() const { return idsOf(&board::FootprintContent::jumperPadGroups); }

        [[nodiscard]] std::optional<std::size_t> indexOfJumperPadGroup(ItemId id) const { return indexIn(&board::FootprintContent::jumperPadGroups, id); }

        [[nodiscard]] const StringList* findJumperPadGroup(ItemId id) const { return findIn(&board::FootprintContent::jumperPadGroups, id); }

        /// The identifier of each element of `componentClasses`, by index.
        [[nodiscard]] const std::vector<ItemId>& componentClassIds() const { return idsOf(&board::FootprintContent::componentClasses); }

        [[nodiscard]] std::optional<std::size_t> indexOfComponentClass(ItemId id) const { return indexIn(&board::FootprintContent::componentClasses, id); }

        [[nodiscard]] const std::string* findComponentClass(ItemId id) const { return findIn(&board::FootprintContent::componentClasses, id); }

        /// The identifier of each element of `embeddedFiles`, by index.
        [[nodiscard]] const std::vector<ItemId>& embeddedFileIds() const { return idsOf(&board::FootprintContent::embeddedFiles); }

        [[nodiscard]] std::optional<std::size_t> indexOfEmbeddedFile(ItemId id) const { return indexIn(&board::FootprintContent::embeddedFiles, id); }

        [[nodiscard]] const EmbeddedFileEntry* findEmbeddedFile(ItemId id) const { return findIn(&board::FootprintContent::embeddedFiles, id); }

        /// The identifier of each element of `stackup`, by index.
        [[nodiscard]] const std::vector<ItemId>& stackupLayerIds() const { return idsOf(&board::FootprintContent::stackup); }

        [[nodiscard]] std::optional<std::size_t> indexOfStackupLayer(ItemId id) const { return indexIn(&board::FootprintContent::stackup, id); }

        [[nodiscard]] const std::string* findStackupLayer(ItemId id) const { return findIn(&board::FootprintContent::stackup, id); }

        /// The identifier of each element of `units`, by index.
        [[nodiscard]] const std::vector<ItemId>& unitIds() const { return idsOf(&board::FootprintContent::units); }

        [[nodiscard]] std::optional<std::size_t> indexOfUnit(ItemId id) const { return indexIn(&board::FootprintContent::units, id); }

        [[nodiscard]] const board::FootprintUnit* findUnit(ItemId id) const { return findIn(&board::FootprintContent::units, id); }

        /// The identifier of each element of `customProperties`, by index.
        [[nodiscard]] const std::vector<ItemId>& customPropertyIds() const { return idsOf(&board::FootprintContent::customProperties); }

        [[nodiscard]] std::optional<std::size_t> indexOfCustomProperty(ItemId id) const { return indexIn(&board::FootprintContent::customProperties, id); }

        [[nodiscard]] const CustomProperty* findCustomProperty(ItemId id) const { return findIn(&board::FootprintContent::customProperties, id); }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&board::FootprintContent::items); }

        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&board::FootprintContent::items, id); }

        [[nodiscard]] const board::FootprintItem* find(ItemId id) const { return findIn(&board::FootprintContent::items, id); }

        /// The item whose own `uuid` is this one (see Document::findByUuidIn).
        [[nodiscard]] Result<ItemId> findByUuid(const Uuid& uuid) const { return findByUuidIn(&board::FootprintContent::items, uuid); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&board::FootprintContent::leadingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&board::FootprintContent::leadingComments, id); }

        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&board::FootprintContent::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&board::FootprintContent::trailingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&board::FootprintContent::trailingComments, id); }

        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&board::FootprintContent::trailingComments, id); }

        // --- reading and writing --------------------------------------------------
        //
        // One footprint-library item.  Reading accepts versions up to
        // board::footprintVersions::newestReadable (a newer one fails strictly and is read with a
        // diagnostic in lenient mode); a missing version is the unversioned legacy
        // baseline.  Content is converted as in a board, selected by the declared
        // version; the legacy `module` root is accepted at any version.  Writing
        // always declares board::footprintVersions::current and, unless
        // WriteOptions::keepBoardInstanceData is set, omits the members that
        // belong to a particular copy on a board (see Footprint).  The members that
        // place a footprint on a board are dropped on read: a footprint file has no
        // placement (see board::FootprintInstance).

        /// Parse footprint text strictly.
        [[nodiscard]] static Result<Footprint> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Footprint>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_mod".
        [[nodiscard]] static Result<Footprint> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Footprint>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_mod".  An existing
        /// file declaring a newer format version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing (with these options' board-instance
        /// setting) would report for this footprint file.
        [[nodiscard]] std::vector<Error> validate(const WriteOptions& options = {}) const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        /// Write one item atomically to `directory/name.kicad_mod`, leaving every
        /// other file in the directory alone.  The directory must exist.  The item
        /// is written in library context: its record is named `name` (whatever
        /// `file.libraryId()` holds) and board-instance members are omitted,
        /// so WriteOptions::keepBoardInstanceData must not be set.  `name` must be
        /// portable (isPortableFootprintItemName; ErrorCode::InvalidFileName
        /// otherwise).  When the host filesystem resolves `name.kicad_mod` to the file
        /// of a member with another name (as a case-insensitive one does for a name
        /// differing only by case), writing fails with ErrorCode::DuplicateEntry
        /// rather than replace that member.  As for Footprint::write, an existing member declaring a
        /// newer format version is not overwritten unless options allow the
        /// downgrade.
        [[nodiscard]] Result<void> writeToLibrary(const std::filesystem::path& directory, std::string_view name, const WriteOptions& options = {}) const;

        friend bool operator==(const Footprint&, const Footprint&) = default;
    };

    /// Changes a Footprint within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Footprint> : public detail::MutableBase<Footprint> {
    public:
        using MutableBase::MutableBase;

        void setLibraryId(std::string value) { set(&board::FootprintContent::libraryId, std::move(value)); }

        void setVersion(std::optional<std::int64_t> value) { set(&board::FootprintContent::version, std::move(value)); }

        void setGenerator(std::optional<Generator> value) { set(&board::FootprintContent::generator, std::move(value)); }

        void setDescription(std::optional<std::string> value) { set(&board::FootprintContent::description, std::move(value)); }

        void setTags(std::optional<std::string> value) { set(&board::FootprintContent::tags, std::move(value)); }

        void setAttributes(StringList value) { set(&board::FootprintContent::attributes, std::move(value)); }

        void setPrivateLayers(StringList value) { set(&board::FootprintContent::privateLayers, std::move(value)); }

        void setHeight(std::optional<double> value) { set(&board::FootprintContent::height, std::move(value)); }

        void setNetTiePadGroups(StringList value) { set(&board::FootprintContent::netTiePadGroups, std::move(value)); }

        void setDuplicatePadNumbersAreJumpers(std::optional<bool> value) { set(&board::FootprintContent::duplicatePadNumbersAreJumpers, std::move(value)); }

        void setJumperPadGroups(std::vector<StringList> value) { set(&board::FootprintContent::jumperPadGroups, std::move(value)); }

        void setSolderMaskMargin(std::optional<double> value) { set(&board::FootprintContent::solderMaskMargin, std::move(value)); }

        void setSolderPasteMargin(std::optional<double> value) { set(&board::FootprintContent::solderPasteMargin, std::move(value)); }

        void setSolderPasteMarginRatio(std::optional<double> value) { set(&board::FootprintContent::solderPasteMarginRatio, std::move(value)); }

        void setClearance(std::optional<double> value) { set(&board::FootprintContent::clearance, std::move(value)); }

        void setZoneConnect(std::optional<std::int64_t> value) { set(&board::FootprintContent::zoneConnect, std::move(value)); }

        void setComponentClasses(StringList value) { set(&board::FootprintContent::componentClasses, std::move(value)); }

        void setEmbeddedFonts(std::optional<bool> value) { set(&board::FootprintContent::embeddedFonts, std::move(value)); }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&board::FootprintContent::embeddedFiles, std::move(value)); }

        void setStackup(StringList value) { set(&board::FootprintContent::stackup, std::move(value)); }

        void setUnits(std::vector<board::FootprintUnit> value) { set(&board::FootprintContent::units, std::move(value)); }

        void setCustomProperties(CustomProperties value) { set(&board::FootprintContent::customProperties, std::move(value)); }

        /// Zones' fills are forgotten, as they are by inserting or removing items:
        /// they go by position, and are out of date with what they were cut around.
        void setItems(std::vector<board::FootprintItem> value) {
            set(&board::FootprintContent::zoneFills, std::vector<board::StoredZoneFill>{});
            set(&board::FootprintContent::items, std::move(value));
        }

        void setLeadingComments(std::vector<Comment> value) { set(&board::FootprintContent::leadingComments, std::move(value)); }

        void setTrailingComments(std::vector<Comment> value) { set(&board::FootprintContent::trailingComments, std::move(value)); }

        /// Append to `attributes`, returning the new element's identifier.
        ItemId addAttribute(std::string value) { return add(&board::FootprintContent::attributes, std::move(value)); }

        /// Insert into `attributes` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertAttribute(std::size_t index, std::string value) {
            return insert(&board::FootprintContent::attributes, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeAttribute(ItemId id) { return remove(&board::FootprintContent::attributes, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceAttribute(ItemId id, std::string value) {
            return replace(&board::FootprintContent::attributes, id, std::move(value));
        }

        /// Append to `privateLayers`, returning the new element's identifier.
        ItemId addPrivateLayer(std::string value) { return add(&board::FootprintContent::privateLayers, std::move(value)); }

        /// Insert into `privateLayers` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertPrivateLayer(std::size_t index, std::string value) {
            return insert(&board::FootprintContent::privateLayers, index, std::move(value));
        }

        [[nodiscard]] Result<void> removePrivateLayer(ItemId id) { return remove(&board::FootprintContent::privateLayers, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replacePrivateLayer(ItemId id, std::string value) {
            return replace(&board::FootprintContent::privateLayers, id, std::move(value));
        }

        /// Append to `netTiePadGroups`, returning the new element's identifier.
        ItemId addNetTiePadGroup(std::string value) { return add(&board::FootprintContent::netTiePadGroups, std::move(value)); }

        /// Insert into `netTiePadGroups` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertNetTiePadGroup(std::size_t index, std::string value) {
            return insert(&board::FootprintContent::netTiePadGroups, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeNetTiePadGroup(ItemId id) { return remove(&board::FootprintContent::netTiePadGroups, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceNetTiePadGroup(ItemId id, std::string value) {
            return replace(&board::FootprintContent::netTiePadGroups, id, std::move(value));
        }

        /// Append to `jumperPadGroups`, returning the new element's identifier.
        ItemId addJumperPadGroup(StringList value) { return add(&board::FootprintContent::jumperPadGroups, std::move(value)); }

        /// Insert into `jumperPadGroups` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertJumperPadGroup(std::size_t index, StringList value) {
            return insert(&board::FootprintContent::jumperPadGroups, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeJumperPadGroup(ItemId id) { return remove(&board::FootprintContent::jumperPadGroups, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceJumperPadGroup(ItemId id, StringList value) {
            return replace(&board::FootprintContent::jumperPadGroups, id, std::move(value));
        }

        /// Append to `componentClasses`, returning the new element's identifier.
        ItemId addComponentClass(std::string value) { return add(&board::FootprintContent::componentClasses, std::move(value)); }

        /// Insert into `componentClasses` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertComponentClass(std::size_t index, std::string value) {
            return insert(&board::FootprintContent::componentClasses, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeComponentClass(ItemId id) { return remove(&board::FootprintContent::componentClasses, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceComponentClass(ItemId id, std::string value) {
            return replace(&board::FootprintContent::componentClasses, id, std::move(value));
        }

        /// Append to `embeddedFiles`, returning the new element's identifier.
        ItemId addEmbeddedFile(EmbeddedFileEntry value) { return add(&board::FootprintContent::embeddedFiles, std::move(value)); }

        /// Insert into `embeddedFiles` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertEmbeddedFile(std::size_t index, EmbeddedFileEntry value) {
            return insert(&board::FootprintContent::embeddedFiles, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeEmbeddedFile(ItemId id) { return remove(&board::FootprintContent::embeddedFiles, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceEmbeddedFile(ItemId id, EmbeddedFileEntry value) {
            return replace(&board::FootprintContent::embeddedFiles, id, std::move(value));
        }

        /// Append to `stackup`, returning the new element's identifier.
        ItemId addStackupLayer(std::string value) { return add(&board::FootprintContent::stackup, std::move(value)); }

        /// Insert into `stackup` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertStackupLayer(std::size_t index, std::string value) {
            return insert(&board::FootprintContent::stackup, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeStackupLayer(ItemId id) { return remove(&board::FootprintContent::stackup, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceStackupLayer(ItemId id, std::string value) {
            return replace(&board::FootprintContent::stackup, id, std::move(value));
        }

        /// Append to `units`, returning the new element's identifier.
        ItemId addUnit(board::FootprintUnit value) { return add(&board::FootprintContent::units, std::move(value)); }

        /// Insert into `units` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertUnit(std::size_t index, board::FootprintUnit value) {
            return insert(&board::FootprintContent::units, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeUnit(ItemId id) { return remove(&board::FootprintContent::units, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceUnit(ItemId id, board::FootprintUnit value) { return replace(&board::FootprintContent::units, id, std::move(value)); }

        /// Append to `customProperties`, returning the new element's identifier.
        ItemId addCustomProperty(CustomProperty value) { return add(&board::FootprintContent::customProperties, std::move(value)); }

        /// Insert into `customProperties` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertCustomProperty(std::size_t index, CustomProperty value) {
            return insert(&board::FootprintContent::customProperties, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeCustomProperty(ItemId id) { return remove(&board::FootprintContent::customProperties, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceCustomProperty(ItemId id, CustomProperty value) {
            return replace(&board::FootprintContent::customProperties, id, std::move(value));
        }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(board::FootprintItem value) { return add(&board::FootprintContent::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, board::FootprintItem value) {
            set(&board::FootprintContent::zoneFills, std::vector<board::StoredZoneFill>{});
            return insert(&board::FootprintContent::items, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeItem(ItemId id) {
            set(&board::FootprintContent::zoneFills, std::vector<board::StoredZoneFill>{});
            return remove(&board::FootprintContent::items, id);
        }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, board::FootprintItem value) { return replace(&board::FootprintContent::items, id, std::move(value)); }

        /// As removeItem(ItemId), finding the element by its own UUID.
        [[nodiscard]] Result<void> removeItem(const Uuid& uuid) {
            set(&board::FootprintContent::zoneFills, std::vector<board::StoredZoneFill>{});
            return remove(&board::FootprintContent::items, uuid);
        }

        /// As replaceItem(ItemId, ...), finding the element by its own UUID.
        [[nodiscard]] Result<void> replaceItem(const Uuid& uuid, board::FootprintItem value) {
            return replace(&board::FootprintContent::items, uuid, std::move(value));
        }

        /// Append to `leadingComments`, returning the new element's identifier.
        ItemId addLeadingComment(Comment value) { return add(&board::FootprintContent::leadingComments, std::move(value)); }

        /// Insert into `leadingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLeadingComment(std::size_t index, Comment value) {
            return insert(&board::FootprintContent::leadingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&board::FootprintContent::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) {
            return replace(&board::FootprintContent::leadingComments, id, std::move(value));
        }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&board::FootprintContent::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&board::FootprintContent::trailingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&board::FootprintContent::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&board::FootprintContent::trailingComments, id, std::move(value));
        }
    };

    using FootprintPtr = std::shared_ptr<Footprint>;

}  // namespace qicad
