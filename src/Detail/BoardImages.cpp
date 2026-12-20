/// @file
/// Rearranging the pixels of reference images: see BoardImages.hpp.
#include "Detail/BoardImages.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "Detail/ImageResolution.hpp"
#include "QiCad/Board/Versions.hpp"

namespace qicad::detail {

    namespace {

        constexpr std::size_t pixelSize = 4;
        /// The length of a chunk of base64 text.
        constexpr std::size_t chunkLength = 76;

        DecodedImage changed(const DecodedImage& image, PixelChange change) {
            const std::size_t width = image.width;
            const std::size_t height = image.height;
            const bool sideways = change == PixelChange::QuarterTurn || change == PixelChange::ThreeQuarterTurn;
            DecodedImage out{sideways ? image.height : image.width, sideways ? image.width : image.height, std::vector<unsigned char>(image.rgba.size())};
            auto to = out.rgba.begin();
            for (std::size_t y = 0; y < out.height; ++y) {
                for (std::size_t x = 0; x < out.width; ++x) {
                    // The pixel that comes here: its column and row.
                    std::pair<std::size_t, std::size_t> from;
                    switch (change) {
                        case PixelChange::ReverseRows:
                            from = {x, height - 1 - y};
                            break;
                        case PixelChange::ReverseColumns:
                            from = {width - 1 - x, y};
                            break;
                        case PixelChange::QuarterTurn:
                            from = {width - 1 - y, x};
                            break;
                        case PixelChange::HalfTurn:
                            from = {width - 1 - x, height - 1 - y};
                            break;
                        case PixelChange::ThreeQuarterTurn:
                            from = {y, height - 1 - x};
                            break;
                    }
                    to = std::copy_n(image.rgba.begin() + static_cast<std::ptrdiff_t>((from.second * width + from.first) * pixelSize), pixelSize, to);
                }
            }
            return out;
        }

        void append(std::vector<unsigned char>& out, std::uint32_t value) {
            for (const int shift : {24, 16, 8, 0}) {
                out.push_back(static_cast<unsigned char>(value >> shift));
            }
        }

        std::uint32_t crc(const std::vector<unsigned char>& bytes) {
            std::uint32_t out = 0xffffffffU;
            for (const unsigned char byte : bytes) {
                out ^= byte;
                for (int bit = 0; bit < 8; ++bit) {
                    out = (out >> 1) ^ ((out & 1U) != 0 ? 0xedb88320U : 0U);
                }
            }
            return ~out;
        }

        /// Adds the resolution, in pixels per metre, to a PNG, after its header chunk.
        void setResolution(std::vector<unsigned char>& png, std::uint32_t perMetre) {
            constexpr std::ptrdiff_t afterHeader = 8 + 25;
            std::vector<unsigned char> body{'p', 'H', 'Y', 's'};
            append(body, perMetre);
            append(body, perMetre);
            body.push_back(1);  // the unit: metres
            std::vector<unsigned char> chunk;
            append(chunk, static_cast<std::uint32_t>(body.size() - 4));
            chunk.insert(chunk.end(), body.begin(), body.end());
            append(chunk, crc(body));
            png.insert(png.begin() + afterHeader, chunk.begin(), chunk.end());
        }

    }  // namespace

    int pictureTurn(const Angled& change) {
        constexpr double tolerance = 1e-6;  // degrees, for rounding
        return static_cast<int>(std::ceil((change.normalised().degrees() - 45.0 - tolerance) / 90.0) + 4.0) % 4;
    }

    bool turnsByQuarters(std::int64_t boardVersion, const std::optional<std::int64_t>& footprintVersion) {
        return std::max(boardVersion, footprintVersion.value_or(0)) < board::versions::imageRotation;
    }

    bool changePixels(StringList& data, std::optional<double>& scale, PixelChange change) {
        std::string text;
        for (const auto& chunk : data) {
            text += chunk;
        }
        const auto bytes = decodeBase64(text);
        const auto pixels = bytes ? decodePixels(*bytes, /*bmp=*/true) : std::nullopt;
        if (!pixels) {
            return false;
        }
        auto png = encodePng(changed(*pixels, change));
        if (!png) {
            return false;
        }
        const auto resolution = imageResolution(*bytes, /*bmp=*/true);
        if (resolution && resolution->horizontal && resolution->unit == ResolutionUnit::PixelsPerCentimetre) {
            setResolution(*png, static_cast<std::uint32_t>(std::lround(*resolution->horizontal * 100.0)));
        } else if (const long ppi = imagePpi(resolution).corrected, unstated = ImagePpi{}.corrected; ppi != unstated) {
            scale = scale.value_or(1.0) * static_cast<double>(unstated) / static_cast<double>(ppi);
        }
        const std::string encoded = encodeBase64(*png);
        data.clear();
        for (std::size_t at = 0; at < encoded.size(); at += chunkLength) {
            data.push_back(encoded.substr(at, chunkLength));
        }
        return true;
    }

    bool changePixels(board::ImageItem& image, PixelChange change) {
        return changePixels(image.data, image.scale, change);
    }

}  // namespace qicad::detail
