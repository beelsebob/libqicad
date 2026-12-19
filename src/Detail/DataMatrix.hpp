/// @file
/// Internal: Data Matrix ECC 200 symbols (ISO/IEC 16022:2006), encoded as
/// their matrix of modules.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace qicad::detail::datamatrix {

    /// The attributes of an ECC 200 symbol size (Table 7).
    struct SymbolSize {
        int rows = 0;        ///< Modules, finder pattern included.
        int columns = 0;
        int regionRows = 0;  ///< Data modules per data region.
        int regionColumns = 0;
        int dataCodewords = 0;
        int errorCodewords = 0;  ///< In all, over every block.
        int blocks = 0;          ///< Interleaved Reed-Solomon blocks.

        /// How many rows of modules hold data, without the finder patterns.
        [[nodiscard]] int mappingRows() const { return rows / (regionRows + 2) * regionRows; }

        /// How many columns of modules hold data, without the finder patterns.
        [[nodiscard]] int mappingColumns() const { return columns / (regionColumns + 2) * regionColumns; }
    };

    /// The 24 square symbol sizes and then the 6 rectangular ones, smallest
    /// first.
    [[nodiscard]] std::span<const SymbolSize> symbolSizes();

    /// The ASCII encodation of `data` (5.2.3): digit pairs as one codeword,
    /// other bytes below 128 as one, and bytes from 128 as an Upper Shift and
    /// one, before any padding.
    [[nodiscard]] std::vector<std::uint8_t> asciiCodewords(std::string_view data);

    /// `codewords` padded to `capacity` (5.2.4.3, Annex B.1).
    [[nodiscard]] std::vector<std::uint8_t> padded(std::vector<std::uint8_t> codewords, int capacity);

    /// The `count` Reed-Solomon error correction codewords of `data` (5.7,
    /// Annex E), in the field of prime modulus 301.
    [[nodiscard]] std::vector<std::uint8_t> errorCorrection(std::span<const std::uint8_t> data, int count);

    /// The mapping matrix of a size (Annex F.1): each module's codeword
    /// (from 1) times 10 plus its bit (1 the most significant), or 1 for a
    /// fixed dark module and 0 for a fixed light one.
    [[nodiscard]] std::vector<int> placement(int rows, int columns);

    /// An encoded symbol.
    struct Symbol {
        SymbolSize size;
        std::vector<std::uint8_t> codewords;  ///< Data, then interleaved error correction.
        std::vector<bool> modules;            ///< Row by row; true is dark.

        /// Whether the module at `row` and `column` is dark.
        [[nodiscard]] bool dark(int row, int column) const { return modules[static_cast<std::size_t>(row * size.columns + column)]; }
    };

    /// `data` in ASCII encodation in the smallest square symbol that holds
    /// it, or nothing when none does.
    [[nodiscard]] std::optional<Symbol> encode(std::string_view data);

}  // namespace qicad::detail::datamatrix
