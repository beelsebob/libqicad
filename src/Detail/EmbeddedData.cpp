/// @file
/// Internal: embedded files' payloads; see EmbeddedData.hpp.
#include "Detail/EmbeddedData.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <format>
#include <optional>
#include <vector>

#include <archive.h>
#include <archive_entry.h>

#include "Detail/ImageResolution.hpp"

namespace qicad::detail {

    std::array<std::uint64_t, 2> murmurHash3(std::span<const unsigned char> bytes, std::uint64_t seed, bool misalignedTail) {
        constexpr std::uint64_t c1 = 0x87c37b91114253d5ULL;
        constexpr std::uint64_t c2 = 0x4cf5ad432745937fULL;
        const auto word = [](const unsigned char* p, std::size_t count) {
            std::uint64_t out = 0;
            for (std::size_t i = 0; i < count; ++i) {
                out |= static_cast<std::uint64_t>(p[i]) << (8 * i);
            }
            return out;
        };
        const auto mix1 = [&](std::uint64_t k) { return std::rotl(k * c1, 31) * c2; };
        const auto mix2 = [&](std::uint64_t k) { return std::rotl(k * c2, 33) * c1; };
        const auto finish = [](std::uint64_t k) {
            k ^= k >> 33;
            k *= 0xff51afd7ed558ccdULL;
            k ^= k >> 33;
            k *= 0xc4ceb9fe1a85ec53ULL;
            k ^= k >> 33;
            return k;
        };

        std::uint64_t h1 = seed;
        std::uint64_t h2 = seed;
        const std::size_t blocks = bytes.size() / 16;
        for (std::size_t i = 0; i < blocks; ++i) {
            const unsigned char* block = bytes.data() + 16 * i;
            h1 ^= mix1(word(block, 8));
            h1 = std::rotl(h1, 27) + h2;
            h1 = h1 * 5 + 0x52dce729;
            h2 ^= mix2(word(block + 8, 8));
            h2 = std::rotl(h2, 31) + h1;
            h2 = h2 * 5 + 0x38495ab5;
        }

        // The tail; the historical variant pads it to whole 32-bit words.
        std::array<unsigned char, 16> tail{};
        std::size_t tailSize = bytes.size() % 16;
        std::copy_n(bytes.data() + 16 * blocks, tailSize, tail.begin());
        std::uint64_t length = bytes.size();
        if (misalignedTail && tailSize != 0) {
            const std::size_t padding = 4 - tailSize % 4;
            tailSize += padding;
            length += padding;
        }
        if (tailSize > 8) {
            h2 ^= mix2(word(tail.data() + 8, tailSize - 8));
        }
        if (tailSize > 0) {
            h1 ^= mix1(word(tail.data(), std::min<std::size_t>(tailSize, 8)));
        }

        h1 ^= length;
        h2 ^= length;
        h1 += h2;
        h2 += h1;
        h1 = finish(h1);
        h2 = finish(h2);
        h1 += h2;
        h2 += h1;
        return {h1, h2};
    }

    std::string sha256(std::span<const unsigned char> bytes) {
        constexpr std::array<std::uint32_t, 64> k{
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

        // The message padded: a one bit, zeros, and its length in bits.
        std::vector<unsigned char> message(bytes.begin(), bytes.end());
        message.push_back(0x80);
        while (message.size() % 64 != 56) {
            message.push_back(0);
        }
        const std::uint64_t bits = static_cast<std::uint64_t>(bytes.size()) * 8;
        for (int shift = 56; shift >= 0; shift -= 8) {
            message.push_back(static_cast<unsigned char>(bits >> shift));
        }

        for (std::size_t chunk = 0; chunk < message.size(); chunk += 64) {
            std::array<std::uint32_t, 64> w{};
            for (std::size_t i = 0; i < 16; ++i) {
                const unsigned char* p = message.data() + chunk + 4 * i;
                w[i] = static_cast<std::uint32_t>(p[0]) << 24 | static_cast<std::uint32_t>(p[1]) << 16 | static_cast<std::uint32_t>(p[2]) << 8 | p[3];
            }
            for (std::size_t i = 16; i < 64; ++i) {
                const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }
            auto [a, b, c, d, e, f, g, hh] = h;
            for (std::size_t i = 0; i < 64; ++i) {
                const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
                const std::uint32_t choice = (e & f) ^ (~e & g);
                const std::uint32_t t1 = hh + s1 + choice + k[i] + w[i];
                const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
                const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
                const std::uint32_t t2 = s0 + majority;
                hh = g;
                g = f;
                f = e;
                e = d + t1;
                d = c;
                c = b;
                b = a;
                a = t1 + t2;
            }
            const std::array<std::uint32_t, 8> added{a, b, c, d, e, f, g, hh};
            for (std::size_t i = 0; i < 8; ++i) {
                h[i] += added[i];
            }
        }
        std::string out;
        for (const std::uint32_t value : h) {
            out += std::format("{:08x}", value);
        }
        return out;
    }

    std::string embeddedChecksum(std::span<const unsigned char> bytes) {
        const auto [first, second] = murmurHash3(bytes, 0xABBA2345);
        return std::format("{:016X}{:016X}", first, second);
    }

    bool isEmbeddedChecksum(std::string_view checksum) {
        if (checksum.size() == 32) {
            return std::ranges::all_of(checksum, [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
        }
        if (checksum.size() == 64) {
            return std::ranges::all_of(checksum, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        }
        return false;
    }

    namespace {

        constexpr std::uint64_t largestContents = 1'000'000'000;

        Error invalid(const std::string& why) { return Error{ErrorCode::InvalidValue, why}; }

        /// The size a Zstandard frame's header (RFC 8878) records for its
        /// contents: none when it records none; an error when `data` does
        /// not begin with a frame header.
        Result<std::optional<std::uint64_t>> frameContentSize(const std::vector<unsigned char>& data) {
            const auto little = [&](std::size_t at, std::size_t count) {
                std::uint64_t out = 0;
                for (std::size_t i = 0; i < count; ++i) {
                    out |= static_cast<std::uint64_t>(data[at + i]) << (8 * i);
                }
                return out;
            };
            if (data.size() < 5 || little(0, 4) != 0xFD2FB528) {
                return std::unexpected(invalid("its data is not Zstandard-compressed"));
            }
            const unsigned descriptor = data[4];
            const unsigned sizeFlag = descriptor >> 6;
            const bool singleSegment = (descriptor & 0x20) != 0;
            const std::size_t dictionaryBytes = std::array<std::size_t, 4>{0, 1, 2, 4}[descriptor & 3];
            const std::size_t sizeBytes = std::array<std::size_t, 4>{singleSegment ? 1u : 0u, 2, 4, 8}[sizeFlag];
            const std::size_t at = 5 + (singleSegment ? 0 : 1) + dictionaryBytes;
            if ((descriptor & 0x08) != 0 || data.size() < at + sizeBytes) {
                return std::unexpected(invalid("its data is not a valid Zstandard frame"));
            }
            if (sizeBytes == 0) {
                return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{little(at, sizeBytes) + (sizeBytes == 2 ? 256 : 0)};
        }

        /// `data`, Zstandard frames, decompressed by libarchive into at most
        /// `size` bytes.
        Result<std::string> decompressed(const std::vector<unsigned char>& data, std::uint64_t size) {
            struct Reader {
                ::archive* a = archive_read_new();
                Reader() = default;
                Reader(const Reader&) = delete;
                Reader& operator=(const Reader&) = delete;
                ~Reader() { archive_read_free(a); }
            } reader;
            if (archive_read_support_filter_zstd(reader.a) != ARCHIVE_OK) {
                return std::unexpected(Error{ErrorCode::InvalidArchive, "Zstandard decompression is not available"});
            }
            archive_read_support_format_raw(reader.a);
            archive_entry* entry = nullptr;
            if (archive_read_open_memory(reader.a, data.data(), data.size()) != ARCHIVE_OK || archive_read_next_header(reader.a, &entry) != ARCHIVE_OK ||
                archive_filter_code(reader.a, 0) != ARCHIVE_FILTER_ZSTD) {
                return std::unexpected(invalid("its data cannot be decompressed"));
            }
            std::string out;
            out.reserve(static_cast<std::size_t>(size));
            std::vector<char> buffer(64 * 1024);
            la_ssize_t count = 0;
            while ((count = archive_read_data(reader.a, buffer.data(), buffer.size())) > 0) {
                out.append(buffer.data(), static_cast<std::size_t>(count));
                if (out.size() > size) {
                    break;
                }
            }
            // The first frame's size is the capacity: later frames may add
            // nothing (empty or skippable ones), but no more data.
            if (count < 0) {
                return std::unexpected(invalid("its data cannot be decompressed"));
            }
            if (out.size() > size) {
                return std::unexpected(invalid("its data decompresses to more than the size its first frame records"));
            }
            return out;
        }

    }  // namespace

    EmbeddedFile embeddedFile(std::string name, EmbeddedFileType type, std::string_view bytes) {
        // RFC 8878: a frame of one segment that records its size in four bytes, then raw blocks.
        std::vector<unsigned char> frame{0x28, 0xB5, 0x2F, 0xFD, 0xA0};
        const auto little = [&](std::size_t value, int count) {
            for (int i = 0; i < count; ++i) {
                frame.push_back(static_cast<unsigned char>(value >> (8 * i)));
            }
        };
        little(bytes.size(), 4);
        constexpr std::size_t largestBlock = 128 * 1024;
        std::size_t at = 0;
        do {
            const std::string_view block = bytes.substr(at, largestBlock);
            at += block.size();
            little((block.size() << 3) | (at == bytes.size() ? 1U : 0U), 3);
            frame.insert(frame.end(), block.begin(), block.end());
        } while (at < bytes.size());
        const std::string text = encodeBase64(frame);
        constexpr std::size_t chunk = 76;
        StringList data;
        for (std::size_t i = 0; i < text.size(); i += chunk) {
            data.push_back(text.substr(i, chunk));
        }
        EmbeddedFile out;
        out.name = std::move(name);
        out.type = type;
        out.data = std::move(data);
        out.checksum = embeddedChecksum(std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
        return out;
    }

    Result<EmbeddedContents> embeddedContents(const EmbeddedFile& file) {
        if (!file.data || !file.checksum) {
            return std::unexpected(invalid("it has no data or checksum"));
        }
        if (!isEmbeddedChecksum(*file.checksum)) {
            return std::unexpected(invalid("its checksum is not 32 uppercase or 64 lowercase hexadecimal digits"));
        }
        std::string text;
        for (const auto& chunk : *file.data) {
            text += chunk;
        }
        const auto compressed = decodeBase64(text);
        if (!compressed) {
            return std::unexpected(invalid("its data is not base64"));
        }
        const auto size = frameContentSize(*compressed);
        if (!size) {
            return std::unexpected(size.error());
        }
        if (!*size) {
            return std::unexpected(invalid("its Zstandard frame does not record its size"));
        }
        if (**size > largestContents) {
            return std::unexpected(invalid("its contents are larger than 1,000,000,000 bytes"));
        }
        auto bytes = decompressed(*compressed, **size);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const std::span<const unsigned char> original(reinterpret_cast<const unsigned char*>(bytes->data()), bytes->size());
        EmbeddedContents out;
        out.checksum = embeddedChecksum(original);
        const std::string& stored = *file.checksum;
        const bool matches = stored.size() == 64 ? sha256(original) == stored
                                                 : stored == out.checksum || stored == [&] {
                                                       const auto [first, second] = murmurHash3(original, 0xABBA2345, true);
                                                       return std::format("{:016X}{:016X}", first, second);
                                                   }();
        if (!matches) {
            return std::unexpected(invalid("its checksum does not match its contents"));
        }
        out.bytes = std::move(*bytes);
        return out;
    }

}  // namespace qicad::detail
