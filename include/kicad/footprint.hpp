// A footprint, in a footprint file (`*.kicad_mod`) or on a board.  The
// conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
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
        [[nodiscard]] const std::optional<StringList>& attributes() const noexcept { return _attributes; }

        [[nodiscard]] std::optional<StringList>& attributes() noexcept { return _attributes; }

        void setAttributes(std::optional<StringList> value) { _attributes = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& privateLayers() const noexcept { return _privateLayers; }

        [[nodiscard]] std::optional<StringList>& privateLayers() noexcept { return _privateLayers; }

        void setPrivateLayers(std::optional<StringList> value) { _privateLayers = std::move(value); }

        [[nodiscard]] const std::optional<double>& height() const noexcept { return _height; }

        [[nodiscard]] std::optional<double>& height() noexcept { return _height; }

        void setHeight(std::optional<double> value) { _height = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& netTiePadGroups() const noexcept { return _netTiePadGroups; }

        [[nodiscard]] std::optional<StringList>& netTiePadGroups() noexcept { return _netTiePadGroups; }

        void setNetTiePadGroups(std::optional<StringList> value) { _netTiePadGroups = std::move(value); }

        [[nodiscard]] const std::optional<bool>& duplicatePadNumbersAreJumpers() const noexcept { return _duplicatePadNumbersAreJumpers; }

        [[nodiscard]] std::optional<bool>& duplicatePadNumbersAreJumpers() noexcept { return _duplicatePadNumbersAreJumpers; }

        void setDuplicatePadNumbersAreJumpers(std::optional<bool> value) { _duplicatePadNumbersAreJumpers = std::move(value); }

        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        [[nodiscard]] const std::optional<std::vector<StringList>>& jumperPadGroups() const noexcept { return _jumperPadGroups; }

        [[nodiscard]] std::optional<std::vector<StringList>>& jumperPadGroups() noexcept { return _jumperPadGroups; }

        void setJumperPadGroups(std::optional<std::vector<StringList>> value) { _jumperPadGroups = std::move(value); }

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
        [[nodiscard]] const std::optional<StringList>& componentClasses() const noexcept { return _componentClasses; }

        [[nodiscard]] std::optional<StringList>& componentClasses() noexcept { return _componentClasses; }

        void setComponentClasses(std::optional<StringList> value) { _componentClasses = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<EmbeddedFileEntry>>& embeddedFiles() const noexcept { return _embeddedFiles; }

        [[nodiscard]] std::optional<std::vector<EmbeddedFileEntry>>& embeddedFiles() noexcept { return _embeddedFiles; }

        void setEmbeddedFiles(std::optional<std::vector<EmbeddedFileEntry>> value) { _embeddedFiles = std::move(value); }

        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        [[nodiscard]] const std::optional<StringList>& stackup() const noexcept { return _stackup; }

        [[nodiscard]] std::optional<StringList>& stackup() noexcept { return _stackup; }

        void setStackup(std::optional<StringList> value) { _stackup = std::move(value); }

        /// `(units (unit ...) ...)`
        [[nodiscard]] const std::optional<std::vector<board::FootprintUnit>>& units() const noexcept { return _units; }

        [[nodiscard]] std::optional<std::vector<board::FootprintUnit>>& units() noexcept { return _units; }

        void setUnits(std::optional<std::vector<board::FootprintUnit>> value) { _units = std::move(value); }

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

        friend bool operator==(const Footprint&, const Footprint&) = default;

    private:
        explicit Footprint(detail::Blank) {}

        std::string _libId;
        std::optional<std::int64_t> _version;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        std::optional<std::string> _descr;
        std::optional<std::string> _tags;
        std::optional<StringList> _attributes;
        std::optional<StringList> _privateLayers;
        std::optional<double> _height;
        std::optional<StringList> _netTiePadGroups;
        std::optional<bool> _duplicatePadNumbersAreJumpers;
        std::optional<std::vector<StringList>> _jumperPadGroups;
        std::optional<double> _solderMaskMargin;
        std::optional<double> _solderPasteMargin;
        std::optional<double> _solderPasteMarginRatio;
        std::optional<double> _clearance;
        std::optional<std::int64_t> _zoneConnect;
        std::optional<StringList> _componentClasses;
        std::optional<bool> _embeddedFonts;
        std::optional<std::vector<EmbeddedFileEntry>> _embeddedFiles;
        std::optional<StringList> _stackup;
        std::optional<std::vector<board::FootprintUnit>> _units;
        CustomProperties _customProperties;
        std::vector<board::FootprintItem> _items;
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
