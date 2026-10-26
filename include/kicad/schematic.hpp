// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of board.hpp apply: forms with a specified layout are
// typed, and everything else is kept as `sexpr::Node`s in place, so a
// read/write cycle loses nothing.  `Schematic::items`, `LibSymbol::items` and
// `LibSymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (sch_versions::current)
// and older files are converted while they are read.  A conversion that cannot
// be carried out would be recorded in `Schematic::upgrade_blockers`, making
// writing fail with ErrorCode::ConversionRefused; every conversion the
// specification currently requires is implemented, so the list stays empty.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/connectivity.hpp"
#include "kicad/schematic/embedded_files.hpp"
#include "kicad/schematic/footprint_association.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/image.hpp"
#include "kicad/schematic/instances.hpp"
#include "kicad/schematic/lib_pin.hpp"
#include "kicad/schematic/lib_symbol.hpp"
#include "kicad/schematic/property.hpp"
#include "kicad/schematic/rule_area.hpp"
#include "kicad/schematic/sheet.hpp"
#include "kicad/schematic/symbol.hpp"
#include "kicad/schematic/table.hpp"
#include "kicad/schematic/text.hpp"
#include "kicad/schematic/versions.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using SchItem = std::variant<SchSymbol, SchWire, SchGraphic, SchJunction, SchNoConnect, SchBusEntry, SchText, SchTextBox, SchTable, SchImage, SchRuleArea,
                                 SchSheet, Group, BusAlias, NetChain, sexpr::Node>;

    /// A `.kicad_sch` document.
    struct Schematic {
        /// The format version the schematic was read from (informational:
        /// writing always declares sch_versions::current).
        std::int64_t version = sch_versions::current;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<Uuid> uuid;  ///< Root sheet UUID; required in current files.
        std::optional<Paper> paper;
        std::optional<TitleBlock> title_block;
        std::optional<std::vector<LibraryEntry>> lib_symbols;  ///< Ids must be unique.
        std::vector<SchItem> items;
        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        std::optional<std::vector<SheetInstance>> sheet_instances;
        /// Legacy root annotation store.  In files older than the current format
        /// each entry naming a placed symbol in this file is moved to that
        /// symbol's `instances` on read (under ReadOptions::project_name), with
        /// its value and footprint moved to the symbol's fields; entries naming
        /// symbols in other files remain here.
        std::optional<std::vector<LegacySymbolInstance>> symbol_instances;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;
        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the schematic cannot be written; an application that has
        /// resolved them itself may clear the list.
        std::vector<Error> upgrade_blockers;
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty schematic at the current format version, with a fresh
        /// root UUID.
        [[nodiscard]] static Schematic make_new();

        friend bool operator==(const Schematic&, const Schematic&) = default;
    };

}  // namespace kicad
