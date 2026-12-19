/// @file
/// Internal: QR code and Micro QR code symbols (ISO/IEC 18004:2024), encoded
/// as their matrix of modules.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace qicad::detail::qr {

    /// Error correction level (Table 8).  Micro QR has no H, and its M1
    /// detects errors only, which L stands for here.
    enum class Level {
        L,
        M,
        Q,
        H,
    };

    /// How a version and level splits its codewords (Table 9): `count1`
    /// blocks of `data1` data codewords, then `count2` of `data2`, each
    /// followed by `ecPerBlock` error correction codewords.
    struct Blocks {
        int ecPerBlock = 0;
        int count1 = 0;
        int data1 = 0;
        int count2 = 0;
        int data2 = 0;

        /// How many codewords hold data.
        [[nodiscard]] int dataCodewords() const { return count1 * data1 + count2 * data2; }

        /// How many codewords there are, those of error correction included.
        [[nodiscard]] int totalCodewords() const { return dataCodewords() + (count1 + count2) * ecPerBlock; }
    };

    /// The block structure of a version (1 to 40, or 1 to 4 for Micro QR)
    /// at a level, or nothing where the version has no such level.
    [[nodiscard]] std::optional<Blocks> blocks(int version, bool micro, Level level);

    /// The modules per side of a version.
    [[nodiscard]] int symbolSize(int version, bool micro);

    /// The row and column coordinates of the alignment patterns' centres in
    /// a QR code version (Table E.1); none for version 1.
    [[nodiscard]] std::vector<int> alignmentCentres(int version);

    /// The modules of a version left for data and error correction once its
    /// function patterns and format and version information are placed.
    [[nodiscard]] int dataModules(int version, bool micro);

    /// The coefficients of the generator polynomial of `degree` (Annex A),
    /// highest power first, the leading 1 included.
    [[nodiscard]] std::vector<std::uint8_t> generatorPolynomial(int degree);

    /// The `count` Reed-Solomon error correction codewords of `data` (7.5.2).
    [[nodiscard]] std::vector<std::uint8_t> errorCorrection(std::span<const std::uint8_t> data, int count);

    /// The 15 bits of masked format information (7.9, Annex C), the most
    /// significant bit bit 14.
    [[nodiscard]] std::uint32_t formatInformation(int version, bool micro, Level level, int mask);

    /// The 18 bits of version information of a QR code version from 7 up
    /// (7.10, Annex D).
    [[nodiscard]] std::uint32_t versionInformation(int version);

    /// An encoded symbol.
    struct Symbol {
        int version = 0;
        bool micro = false;
        Level level = Level::L;
        std::vector<std::uint8_t> dataCodewords;  ///< A final 4-bit codeword is in the high nibble.
        std::vector<std::uint8_t> codewords;      ///< Data and error correction, interleaved.
        int mask = 0;                             ///< The data mask pattern reference.
        int size = 0;
        std::vector<bool> modules;  ///< Row by row; true is dark.

        /// Whether the module at `row` and `column` is dark.
        [[nodiscard]] bool dark(int row, int column) const { return modules[static_cast<std::size_t>(row * size + column)]; }
    };

    /// `data` in the smallest version that holds it at `level`, in one mode:
    /// numeric when it is all digits, else alphanumeric when every byte is
    /// in that set, else byte mode, its bytes as they are (no ECI).  A Micro
    /// QR symbol asked for at H is made at Q, its highest level, and one at
    /// L may be M1.  The data mask is the one 7.8.3 scores best (the first
    /// of equals), unless `mask` names one.  Nothing when no version holds
    /// it.
    [[nodiscard]] std::optional<Symbol> encode(std::string_view data, Level level, bool micro, std::optional<int> mask = std::nullopt);

}  // namespace qicad::detail::qr
