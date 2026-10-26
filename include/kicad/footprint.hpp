// A footprint, in a footprint file (`*.kicad_mod`) or on a board.  The
// conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/board/footprint.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embeddedFiles.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A footprint definition: the record of a footprint-library item file
    /// (`*.kicad_mod`), and the copy a board holds of each placed footprint
    /// (board::FootprintInstance, which adds the placement).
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
    class Footprint {
    public:
        Footprint() = default;

        /// A new, empty library footprint named `name` at the current format
        /// version.
        explicit Footprint(std::string name);

        [[nodiscard]] const std::string& libId() const noexcept { return _libId; }

        [[nodiscard]] std::string& libId() noexcept { return _libId; }

        void setLibId(std::string value) { _libId = std::move(value); }

        [[nodiscard]] const std::optional<std::int64_t>& version() const noexcept { return _version; }

        [[nodiscard]] std::optional<std::int64_t>& version() noexcept { return _version; }

        void setVersion(std::optional<std::int64_t> value) { _version = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<std::string> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generatorVersion() const noexcept { return _generatorVersion; }

        [[nodiscard]] std::optional<std::string>& generatorVersion() noexcept { return _generatorVersion; }

        void setGeneratorVersion(std::optional<std::string> value) { _generatorVersion = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& descr() const noexcept { return _descr; }

        [[nodiscard]] std::optional<std::string>& descr() noexcept { return _descr; }

        void setDescr(std::optional<std::string> value) { _descr = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& tags() const noexcept { return _tags; }

        [[nodiscard]] std::optional<std::string>& tags() noexcept { return _tags; }

        void setTags(std::optional<std::string> value) { _tags = std::move(value); }

        /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
        /// read as `exclude_from_pos_files` and `exclude_from_bom`.
        [[nodiscard]] const StringList& attributes() const noexcept { return _attributes; }

        [[nodiscard]] StringList& attributes() noexcept { return _attributes; }

        void setAttributes(StringList value) { _attributes = std::move(value); }

        [[nodiscard]] const StringList& privateLayers() const noexcept { return _privateLayers; }

        [[nodiscard]] StringList& privateLayers() noexcept { return _privateLayers; }

        void setPrivateLayers(StringList value) { _privateLayers = std::move(value); }

        [[nodiscard]] const std::optional<double>& height() const noexcept { return _height; }

        [[nodiscard]] std::optional<double>& height() noexcept { return _height; }

        void setHeight(std::optional<double> value) { _height = std::move(value); }

        [[nodiscard]] const StringList& netTiePadGroups() const noexcept { return _netTiePadGroups; }

        [[nodiscard]] StringList& netTiePadGroups() noexcept { return _netTiePadGroups; }

        void setNetTiePadGroups(StringList value) { _netTiePadGroups = std::move(value); }

        [[nodiscard]] const std::optional<bool>& duplicatePadNumbersAreJumpers() const noexcept { return _duplicatePadNumbersAreJumpers; }

        [[nodiscard]] std::optional<bool>& duplicatePadNumbersAreJumpers() noexcept { return _duplicatePadNumbersAreJumpers; }

        void setDuplicatePadNumbersAreJumpers(std::optional<bool> value) { _duplicatePadNumbersAreJumpers = std::move(value); }

        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        [[nodiscard]] const std::vector<StringList>& jumperPadGroups() const noexcept { return _jumperPadGroups; }

        [[nodiscard]] std::vector<StringList>& jumperPadGroups() noexcept { return _jumperPadGroups; }

        void setJumperPadGroups(std::vector<StringList> value) { _jumperPadGroups = std::move(value); }

        [[nodiscard]] const std::optional<double>& solderMaskMargin() const noexcept { return _solderMaskMargin; }

        [[nodiscard]] std::optional<double>& solderMaskMargin() noexcept { return _solderMaskMargin; }

        void setSolderMaskMargin(std::optional<double> value) { _solderMaskMargin = std::move(value); }

        [[nodiscard]] const std::optional<double>& solderPasteMargin() const noexcept { return _solderPasteMargin; }

        [[nodiscard]] std::optional<double>& solderPasteMargin() noexcept { return _solderPasteMargin; }

        void setSolderPasteMargin(std::optional<double> value) { _solderPasteMargin = std::move(value); }

        [[nodiscard]] const std::optional<double>& solderPasteMarginRatio() const noexcept { return _solderPasteMarginRatio; }

        [[nodiscard]] std::optional<double>& solderPasteMarginRatio() noexcept { return _solderPasteMarginRatio; }

        void setSolderPasteMarginRatio(std::optional<double> value) { _solderPasteMarginRatio = std::move(value); }

        [[nodiscard]] const std::optional<double>& clearance() const noexcept { return _clearance; }

        [[nodiscard]] std::optional<double>& clearance() noexcept { return _clearance; }

        void setClearance(std::optional<double> value) { _clearance = std::move(value); }

        /// As for board::Pad::zoneConnect.
        [[nodiscard]] const std::optional<std::int64_t>& zoneConnect() const noexcept { return _zoneConnect; }

        [[nodiscard]] std::optional<std::int64_t>& zoneConnect() noexcept { return _zoneConnect; }

        void setZoneConnect(std::optional<std::int64_t> value) { _zoneConnect = std::move(value); }

        /// `(component_classes (class NAME) ...)`
        [[nodiscard]] const StringList& componentClasses() const noexcept { return _componentClasses; }

        [[nodiscard]] StringList& componentClasses() noexcept { return _componentClasses; }

        void setComponentClasses(StringList value) { _componentClasses = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return _embeddedFiles; }

        [[nodiscard]] std::vector<EmbeddedFileEntry>& embeddedFiles() noexcept { return _embeddedFiles; }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { _embeddedFiles = std::move(value); }

        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        [[nodiscard]] const StringList& stackup() const noexcept { return _stackup; }

        [[nodiscard]] StringList& stackup() noexcept { return _stackup; }

        void setStackup(StringList value) { _stackup = std::move(value); }

        /// `(units (unit ...) ...)`
        [[nodiscard]] const std::vector<board::FootprintUnit>& units() const noexcept { return _units; }

        [[nodiscard]] std::vector<board::FootprintUnit>& units() noexcept { return _units; }

        void setUnits(std::vector<board::FootprintUnit> value) { _units = std::move(value); }

        [[nodiscard]] const CustomProperties& customProperties() const noexcept { return _customProperties; }

        [[nodiscard]] CustomProperties& customProperties() noexcept { return _customProperties; }

        void setCustomProperties(CustomProperties value) { _customProperties = std::move(value); }

        [[nodiscard]] const std::vector<board::FootprintItem>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<board::FootprintItem>& items() noexcept { return _items; }

        void setItems(std::vector<board::FootprintItem> value) { _items = std::move(value); }

        /// Comments outside the `footprint` list of a footprint file.  Not
        /// written in a board.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return _trailingComments; }

        [[nodiscard]] std::vector<Comment>& trailingComments() noexcept { return _trailingComments; }

        void setTrailingComments(std::vector<Comment> value) { _trailingComments = std::move(value); }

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

        /// Write one item atomically to `directory/name.kicad_mod`, leaving every
        /// other file in the directory alone.  The directory must exist.  The item
        /// is written in library context: its record is named `name` (whatever
        /// `file.libId()` holds) and board-instance members are omitted,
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

    private:
        explicit Footprint(detail::Blank) {}

        std::string _libId;
        std::optional<std::int64_t> _version;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        std::optional<std::string> _descr;
        std::optional<std::string> _tags;
        StringList _attributes;
        StringList _privateLayers;
        std::optional<double> _height;
        StringList _netTiePadGroups;
        std::optional<bool> _duplicatePadNumbersAreJumpers;
        std::vector<StringList> _jumperPadGroups;
        std::optional<double> _solderMaskMargin;
        std::optional<double> _solderPasteMargin;
        std::optional<double> _solderPasteMarginRatio;
        std::optional<double> _clearance;
        std::optional<std::int64_t> _zoneConnect;
        StringList _componentClasses;
        std::optional<bool> _embeddedFonts;
        std::vector<EmbeddedFileEntry> _embeddedFiles;
        StringList _stackup;
        std::vector<board::FootprintUnit> _units;
        CustomProperties _customProperties;
        std::vector<board::FootprintItem> _items;
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
