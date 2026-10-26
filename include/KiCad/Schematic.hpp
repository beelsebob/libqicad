// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of Board.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.  `Schematic::items`, `Symbol::items` and
// `SymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (schematic::versions::current)
// and older files are converted while they are read.  A conversion that cannot
// be carried out would be recorded in `Schematic::upgradeBlockers`, making
// writing fail with ErrorCode::ConversionRefused; every conversion the
// specification currently requires is implemented, so the list stays empty.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/KiCadFile.hpp"
#include "KiCad/Schematic/Connectivity.hpp"
#include "KiCad/Schematic/FootprintAssociation.hpp"
#include "KiCad/Schematic/Graphic.hpp"
#include "KiCad/Schematic/Image.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Item.hpp"
#include "KiCad/Schematic/Legacy.hpp"
#include "KiCad/Schematic/LibraryPin.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/RuleArea.hpp"
#include "KiCad/Schematic/Sheet.hpp"
#include "KiCad/Schematic/SymbolInstance.hpp"
#include "KiCad/Schematic/Table.hpp"
#include "KiCad/Schematic/Text.hpp"
#include "KiCad/Schematic/Versions.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    /// A `.kicad_sch` document.
    class Schematic : public KiCadFile {
    public:
        /// A new, empty schematic at the current format version, with a fresh
        /// root UUID.
        Schematic();

        /// The format version the schematic was read from (informational:
        /// writing always declares schematic::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibKiCadRw).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<Generator>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<Generator> value) { _generator = std::move(value); }

        /// The root sheet's UUID, the root `(uuid U)`; required in current files.
        [[nodiscard]] const std::optional<Uuid>& rootSheetId() const noexcept { return _rootSheetId; }

        [[nodiscard]] std::optional<Uuid>& rootSheetId() noexcept { return _rootSheetId; }

        void setRootSheetId(std::optional<Uuid> value) { _rootSheetId = std::move(value); }

        [[nodiscard]] const std::optional<Paper>& paper() const noexcept { return _paper; }

        [[nodiscard]] std::optional<Paper>& paper() noexcept { return _paper; }

        void setPaper(std::optional<Paper> value) { _paper = std::move(value); }

        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return _titleBlock; }

        [[nodiscard]] std::optional<TitleBlock>& titleBlock() noexcept { return _titleBlock; }

        void setTitleBlock(std::optional<TitleBlock> value) { _titleBlock = std::move(value); }

        /// Ids must be unique.
        [[nodiscard]] const std::vector<schematic::LibraryEntry>& librarySymbols() const noexcept { return _librarySymbols; }

        [[nodiscard]] std::vector<schematic::LibraryEntry>& librarySymbols() noexcept { return _librarySymbols; }

        void setLibrarySymbols(std::vector<schematic::LibraryEntry> value) { _librarySymbols = std::move(value); }

        [[nodiscard]] const std::vector<schematic::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<schematic::Item>& items() noexcept { return _items; }

        void setItems(std::vector<schematic::Item> value) { _items = std::move(value); }

        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        [[nodiscard]] const std::vector<schematic::SheetInstance>& sheetInstances() const noexcept { return _sheetInstances; }

        [[nodiscard]] std::vector<schematic::SheetInstance>& sheetInstances() noexcept { return _sheetInstances; }

        void setSheetInstances(std::vector<schematic::SheetInstance> value) { _sheetInstances = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return _embeddedFiles; }

        [[nodiscard]] std::vector<EmbeddedFileEntry>& embeddedFiles() noexcept { return _embeddedFiles; }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { _embeddedFiles = std::move(value); }

        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the schematic cannot be written; an application that has
        /// resolved them itself may clear the list.
        [[nodiscard]] const std::vector<Error>& upgradeBlockers() const noexcept { return _upgradeBlockers; }

        [[nodiscard]] std::vector<Error>& upgradeBlockers() noexcept { return _upgradeBlockers; }

        void setUpgradeBlockers(std::vector<Error> value) { _upgradeBlockers = std::move(value); }

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const schematic::Legacy& _legacy() const noexcept { return _legacyFields; }

        [[nodiscard]] schematic::Legacy& _legacy() noexcept { return _legacyFields; }

        // --- reading and writing --------------------------------------------------
        //
        // As for boards: versions up to schematic::versions::current are read (older ones
        // converted where the specification defines a conversion), a newer version
        // fails strictly and is read with a diagnostic in lenient mode, and writing
        // always declares schematic::versions::current.

        [[nodiscard]] static Result<Schematic> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Schematic>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_sch".
        [[nodiscard]] static Result<Schematic> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Schematic>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_sch".
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this Schematic.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Schematic&, const Schematic&) = default;

    private:
        explicit Schematic(detail::Blank) {}

        std::int64_t _version = schematic::versions::current;
        std::optional<Generator> _generator;
        std::optional<Uuid> _rootSheetId;
        std::optional<Paper> _paper;
        std::optional<TitleBlock> _titleBlock;
        std::vector<schematic::LibraryEntry> _librarySymbols;
        std::vector<schematic::Item> _items;
        std::vector<schematic::SheetInstance> _sheetInstances;
        std::optional<bool> _embeddedFonts;
        std::vector<EmbeddedFileEntry> _embeddedFiles;
        std::vector<Error> _upgradeBlockers;

        schematic::Legacy _legacyFields;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
