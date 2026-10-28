// Internal: the S-expression stage of reading and writing the S-expression
// formats, between the text and the model.
#pragma once

#include <vector>

#include "Detail/SExpression.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/Worksheet.hpp"

namespace kicad {

    /// Interpret already-parsed top-level nodes (one `kicad_pcb` list, plus
    /// optional comments) as a Board.
    [[nodiscard]] Result<ReadResult<Board>> boardFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    /// Build the S-expression document for a Board (validated per options).
    [[nodiscard]] Result<std::vector<sexpr::Node>> boardToSexpr(const Board& board, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one `footprint` list, plus
    /// optional comments) as a footprint file.
    [[nodiscard]] Result<ReadResult<Footprint>> footprintFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> footprintToSexpr(const Footprint& file, const WriteOptions& options = {});

    [[nodiscard]] Result<ReadResult<Schematic>> schematicFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> schematicToSexpr(const Schematic& schematic, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one `kicad_symbol_lib` list,
    /// plus optional comments) as a symbol library.  Lists without a head are
    /// accepted only as the groups of `jumper_pin_groups`.
    [[nodiscard]] Result<ReadResult<SymbolLibrary>> symbolLibraryFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> symbolLibraryToSexpr(const SymbolLibrary& library, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (a version list, rule lists and
    /// comments), parsed with every sexpr::ParseOptions member set.  Without the
    /// source text, a value written as several tokens is rebuilt with single
    /// spaces, and ReadOptions::textVariables is not applied.
    [[nodiscard]] Result<ReadResult<CustomRules>> customRulesFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> customRulesToSexpr(const CustomRules& rules, const WriteOptions& options = {});

    /// Interpret already-parsed top-level nodes (one root list, plus optional
    /// comments, which are ignored) as a worksheet.
    [[nodiscard]] Result<ReadResult<Worksheet>> worksheetFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options = {});

    [[nodiscard]] Result<std::vector<sexpr::Node>> worksheetToSexpr(const Worksheet& worksheet, const WriteOptions& options = {});

}  // namespace kicad
