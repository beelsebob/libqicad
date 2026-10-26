// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of board.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.  `Schematic::items`, `Symbol::items` and
// `SymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (schematic::versions::current)
// and older files are converted while they are read.  A conversion that cannot
// be carried out would be recorded in `Schematic::upgrade_blockers`, making
// writing fail with ErrorCode::ConversionRefused; every conversion the
// specification currently requires is implemented, so the list stays empty.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/schematic/connectivity.hpp"
#include "kicad/schematic/footprint_association.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/image.hpp"
#include "kicad/schematic/instances.hpp"
#include "kicad/schematic/item.hpp"
#include "kicad/schematic/lib_pin.hpp"
#include "kicad/schematic/property.hpp"
#include "kicad/schematic/rule_area.hpp"
#include "kicad/schematic/sheet.hpp"
#include "kicad/schematic/symbol_instance.hpp"
#include "kicad/schematic/table.hpp"
#include "kicad/schematic/text.hpp"
#include "kicad/schematic/versions.hpp"
#include "kicad/symbol.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A `.kicad_sch` document.
    class Schematic {
    public:
        /// A new, empty schematic at the current format version, with a fresh
        /// root UUID.
        Schematic();

        /// The format version the schematic was read from (informational:
        /// writing always declares schematic::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return generator_; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return generator_; }

        void set_generator(std::optional<std::string> value) { generator_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator_version() const noexcept { return generator_version_; }

        [[nodiscard]] std::optional<std::string>& generator_version() noexcept { return generator_version_; }

        void set_generator_version(std::optional<std::string> value) { generator_version_ = std::move(value); }

        /// Root sheet UUID; required in current files.
        [[nodiscard]] const std::optional<Uuid>& uuid() const noexcept { return uuid_; }

        [[nodiscard]] std::optional<Uuid>& uuid() noexcept { return uuid_; }

        void set_uuid(std::optional<Uuid> value) { uuid_ = std::move(value); }

        [[nodiscard]] const std::optional<Paper>& paper() const noexcept { return paper_; }

        [[nodiscard]] std::optional<Paper>& paper() noexcept { return paper_; }

        void set_paper(std::optional<Paper> value) { paper_ = std::move(value); }

        [[nodiscard]] const std::optional<TitleBlock>& title_block() const noexcept { return title_block_; }

        [[nodiscard]] std::optional<TitleBlock>& title_block() noexcept { return title_block_; }

        void set_title_block(std::optional<TitleBlock> value) { title_block_ = std::move(value); }

        /// Ids must be unique.
        [[nodiscard]] const std::optional<std::vector<schematic::LibraryEntry>>& lib_symbols() const noexcept { return lib_symbols_; }

        [[nodiscard]] std::optional<std::vector<schematic::LibraryEntry>>& lib_symbols() noexcept { return lib_symbols_; }

        void set_lib_symbols(std::optional<std::vector<schematic::LibraryEntry>> value) { lib_symbols_ = std::move(value); }

        [[nodiscard]] const std::vector<schematic::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<schematic::Item>& items() noexcept { return items_; }

        void set_items(std::vector<schematic::Item> value) { items_ = std::move(value); }

        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        [[nodiscard]] const std::optional<std::vector<schematic::SheetInstance>>& sheet_instances() const noexcept { return sheet_instances_; }

        [[nodiscard]] std::optional<std::vector<schematic::SheetInstance>>& sheet_instances() noexcept { return sheet_instances_; }

        void set_sheet_instances(std::optional<std::vector<schematic::SheetInstance>> value) { sheet_instances_ = std::move(value); }

        /// Legacy root annotation store.  In files older than the current format
        /// each entry naming a placed symbol in this file is moved to that
        /// symbol's `instances` on read (under ReadOptions::project_name), with
        /// its value and footprint moved to the symbol's fields; entries naming
        /// symbols in other files remain here.
        [[nodiscard]] const std::optional<std::vector<schematic::LegacySymbolSheetInstance>>& symbol_instances() const noexcept { return symbol_instances_; }

        [[nodiscard]] std::optional<std::vector<schematic::LegacySymbolSheetInstance>>& symbol_instances() noexcept { return symbol_instances_; }

        void set_symbol_instances(std::optional<std::vector<schematic::LegacySymbolSheetInstance>> value) { symbol_instances_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embedded_fonts() const noexcept { return embedded_fonts_; }

        [[nodiscard]] std::optional<bool>& embedded_fonts() noexcept { return embedded_fonts_; }

        void set_embedded_fonts(std::optional<bool> value) { embedded_fonts_ = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() const noexcept { return embedded_files_; }

        [[nodiscard]] std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() noexcept { return embedded_files_; }

        void set_embedded_files(std::optional<std::vector<EmbeddedFileEntry>> value) { embedded_files_ = std::move(value); }

        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the schematic cannot be written; an application that has
        /// resolved them itself may clear the list.
        [[nodiscard]] const std::vector<Error>& upgrade_blockers() const noexcept { return upgrade_blockers_; }

        [[nodiscard]] std::vector<Error>& upgrade_blockers() noexcept { return upgrade_blockers_; }

        void set_upgrade_blockers(std::vector<Error> value) { upgrade_blockers_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailing_comments() const noexcept { return trailing_comments_; }

        [[nodiscard]] std::vector<Comment>& trailing_comments() noexcept { return trailing_comments_; }

        void set_trailing_comments(std::vector<Comment> value) { trailing_comments_ = std::move(value); }

        friend bool operator==(const Schematic&, const Schematic&) = default;

    private:
        explicit Schematic(detail::Blank) {}

        std::int64_t version_ = schematic::versions::current;
        std::optional<std::string> generator_;
        std::optional<std::string> generator_version_;
        std::optional<Uuid> uuid_;
        std::optional<Paper> paper_;
        std::optional<TitleBlock> title_block_;
        std::optional<std::vector<schematic::LibraryEntry>> lib_symbols_;
        std::vector<schematic::Item> items_;
        std::optional<std::vector<schematic::SheetInstance>> sheet_instances_;
        std::optional<std::vector<schematic::LegacySymbolSheetInstance>> symbol_instances_;
        std::optional<bool> embedded_fonts_;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files_;
        std::vector<Error> upgrade_blockers_;
        std::vector<Comment> leading_comments_;
        std::vector<Comment> trailing_comments_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
