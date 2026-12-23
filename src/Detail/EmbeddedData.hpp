/// @file
/// Internal: the payload of an embedded file (`embedded_files`), as
/// `docs/Schematic File Format.md` describes it under "Embedded resources":
/// base64 chunks of Zstandard data, and a checksum of the original bytes.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/EmbeddedFiles.hpp"

namespace qicad::detail {

    /// MurmurHash3 x64 128-bit of `bytes` with `seed`: its two 64-bit digest
    /// words, in order.  With `misalignedTail`, the historical variant whose
    /// final partial block is padded with zeros to a multiple of four bytes,
    /// the padding counted in the length.
    [[nodiscard]] std::array<std::uint64_t, 2> murmurHash3(std::span<const unsigned char> bytes, std::uint64_t seed, bool misalignedTail = false);

    /// SHA-256 of `bytes`, in lowercase hexadecimal.
    [[nodiscard]] std::string sha256(std::span<const unsigned char> bytes);

    /// The current checksum of a file's original bytes: MurmurHash3 x64
    /// 128-bit with seed 0xABBA2345, each word as sixteen uppercase
    /// hexadecimal digits.
    [[nodiscard]] std::string embeddedChecksum(std::span<const unsigned char> bytes);

    /// Whether `checksum` is spelled as a checksum can be: 32 uppercase or 64
    /// lowercase hexadecimal digits.
    [[nodiscard]] bool isEmbeddedChecksum(std::string_view checksum);

    /// `bytes` as a file named `name` to embed.  They are held as they are in a Zstandard frame that
    /// compresses nothing, so the same bytes always make the same file; meant for small ones.
    [[nodiscard]] EmbeddedFile embeddedFile(std::string name, EmbeddedFileType type, std::string_view bytes);

    /// What an embedded file holds once checked.
    struct EmbeddedContents {
        std::string bytes;
        /// embeddedChecksum() of the bytes, whatever the file's checksum was.
        std::string checksum;
    };

    /// `file`'s original bytes: its chunks concatenated, decoded from base64
    /// and decompressed into the size its first Zstandard frame records (at
    /// most 1,000,000,000 bytes; later frames may add nothing), then checked
    /// against its checksum (current, the misaligned-tail MurmurHash3
    /// variant, or SHA-256).  Fails with ErrorCode::InvalidValue, saying why,
    /// for a file without data or checksum, a checksum that is not
    /// hexadecimal, data that is not such frames or decompresses to more,
    /// and bytes the checksum does not match.
    [[nodiscard]] Result<EmbeddedContents> embeddedContents(const EmbeddedFile& file);

}  // namespace qicad::detail
