// Internal: the S-expression stage of reading and writing the S-expression
// formats, between the text and the model.
#pragma once

#include <vector>

#include "detail/sexpr.hpp"
#include "kicad/board.hpp"
#include "kicad/custom_rules.hpp"
#include "kicad/footprint_file.hpp"
#include "kicad/io.hpp"
#include "kicad/schematic.hpp"
#include "kicad/symbol_library.hpp"
#include "kicad/worksheet.hpp"

namespace kicad {

    /// Interpret already-parsed top-level nodes (one `kicad_pcb` list, plus
    /// optional comments) as a Board.
    [[nodiscard]] Result<ReadResult<Board>> board_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    /// Build the S-expression document for a Board (validated per options).
    [[nodiscard]] Result<std::vector<sexpr::Node>> board_to_sexpr(const Board& board, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one `footprint` list, plus
    /// optional comments) as a footprint file.
    [[nodiscard]] Result<ReadResult<FootprintFile>> footprint_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> footprint_to_sexpr(const FootprintFile& file, const WriteOptions& options = {});

    [[nodiscard]] Result<ReadResult<Schematic>> schematic_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> schematic_to_sexpr(const Schematic& schematic, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one `kicad_symbol_lib` list,
    /// plus optional comments) as a symbol library.  Lists without a head are
    /// accepted only as the groups of `jumper_pin_groups`.
    [[nodiscard]] Result<ReadResult<SymbolLibrary>> symbol_library_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> symbol_library_to_sexpr(const SymbolLibrary& library, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (a version list, rule lists and
    /// comments), parsed with every sexpr::ParseOptions member set.  Without the
    /// source text, a value written as several tokens is rebuilt with single
    /// spaces, and ReadOptions::text_variables is not applied.
    [[nodiscard]] Result<ReadResult<CustomRules>> custom_rules_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> custom_rules_to_sexpr(const CustomRules& rules, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one root list, plus optional
    /// comments, which are ignored) as a worksheet.
    [[nodiscard]] Result<ReadResult<Worksheet>> worksheet_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> worksheet_to_sexpr(const Worksheet& worksheet, const WriteOptions& options = {});

}  // namespace kicad
