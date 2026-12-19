/// @file
/// Image resolution through libpng and libjpeg.  Only the image header is
/// read; the libraries report errors by longjmp, so the functions that call
/// them hold only trivially destructible locals.
#include "Detail/ImageResolution.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // jpeglib.h needs FILE
#include <cstdlib>
#include <cstring>

#include <png.h>
#ifdef QICAD_WITH_JPEG
#include <jpeglib.h>
#endif

namespace qicad::detail {

    std::optional<std::vector<unsigned char>> decodeBase64(std::string_view text) {
        static constexpr std::array<std::int8_t, 256> values = [] {
            std::array<std::int8_t, 256> v{};
            v.fill(-1);
            constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for (std::size_t i = 0; i < alphabet.size(); ++i) {
                v[static_cast<unsigned char>(alphabet[i])] = static_cast<std::int8_t>(i);
            }
            return v;
        }();
        if (text.size() % 4 != 0) {
            return std::nullopt;
        }
        std::vector<unsigned char> out;
        out.reserve(text.size() / 4 * 3);
        for (std::size_t i = 0; i < text.size(); i += 4) {
            const bool last = i + 4 == text.size();
            std::uint32_t group = 0;
            int padding = 0;
            for (std::size_t j = 0; j < 4; ++j) {
                const char ch = text[i + j];
                if (ch == '=' && last && j >= 2 && (j == 3 || text[i + 3] == '=')) {
                    ++padding;
                    group <<= 6;
                    continue;
                }
                const std::int8_t v = values[static_cast<unsigned char>(ch)];
                if (v < 0 || padding > 0) {
                    return std::nullopt;
                }
                group = (group << 6) | static_cast<std::uint32_t>(v);
            }
            out.push_back(static_cast<unsigned char>(group >> 16));
            if (padding < 2) {
                out.push_back(static_cast<unsigned char>(group >> 8));
            }
            if (padding < 1) {
                out.push_back(static_cast<unsigned char>(group));
            }
        }
        return out;
    }

    std::string encodeBase64(std::span<const unsigned char> bytes) {
        constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        for (std::size_t i = 0; i < bytes.size(); i += 3) {
            const std::size_t count = std::min<std::size_t>(3, bytes.size() - i);
            std::uint32_t group = static_cast<std::uint32_t>(bytes[i]) << 16;
            if (count > 1) {
                group |= static_cast<std::uint32_t>(bytes[i + 1]) << 8;
            }
            if (count > 2) {
                group |= bytes[i + 2];
            }
            out.push_back(alphabet[(group >> 18) & 0x3F]);
            out.push_back(alphabet[(group >> 12) & 0x3F]);
            out.push_back(count > 1 ? alphabet[(group >> 6) & 0x3F] : '=');
            out.push_back(count > 2 ? alphabet[group & 0x3F] : '=');
        }
        return out;
    }

    namespace {

        // --- PNG -------------------------------------------------------------------------

        /// A PNG file in memory, and how far it has been read.
        struct PngInput {
            const unsigned char* data;
            std::size_t size;
            std::size_t offset;
        };

        void pngReadMemory(png_structp png, png_bytep out, png_size_t length) {
            auto* input = static_cast<PngInput*>(png_get_io_ptr(png));
            if (length > input->size - input->offset) {
                png_error(png, "truncated image");
            }
            std::memcpy(out, input->data + input->offset, length);
            input->offset += length;
        }

        [[noreturn]] void pngFail(png_structp png, png_const_charp) {
            png_longjmp(png, 1);
        }

        void pngIgnoreWarning(png_structp, png_const_charp) {}

        bool pngResolution(const unsigned char* data, std::size_t size, ImageResolution& out) {
            if (size < 8 || png_sig_cmp(data, 0, 8) != 0) {
                return false;
            }
            png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, pngFail, pngIgnoreWarning);
            if (png == nullptr) {
                return false;
            }
            png_infop info = png_create_info_struct(png);
            if (info == nullptr) {
                png_destroy_read_struct(&png, nullptr, nullptr);
                return false;
            }
            PngInput input{data, size, 0};
            if (setjmp(png_jmpbuf(png)) != 0) {
                png_destroy_read_struct(&png, &info, nullptr);
                return false;
            }
            png_set_read_fn(png, &input, pngReadMemory);
            png_read_info(png, info);
            out.width = png_get_image_width(png, info);
            out.height = png_get_image_height(png, info);
            png_uint_32 x = 0;
            png_uint_32 y = 0;
            int unit = PNG_RESOLUTION_UNKNOWN;
            if (png_get_pHYs(png, info, &x, &y, &unit) != 0 && unit == PNG_RESOLUTION_METER) {
                out.horizontal = static_cast<double>(x) / 100.0;  // pixels per centimetre
                out.unit = ResolutionUnit::PixelsPerCentimetre;
            }
            png_destroy_read_struct(&png, &info, nullptr);
            return true;
        }

        bool pngDecodes(const unsigned char* data, std::size_t size) {
            if (size < 8 || png_sig_cmp(data, 0, 8) != 0) {
                return false;
            }
            png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, pngFail, pngIgnoreWarning);
            if (png == nullptr) {
                return false;
            }
            png_infop info = png_create_info_struct(png);
            if (info == nullptr) {
                png_destroy_read_struct(&png, nullptr, nullptr);
                return false;
            }
            PngInput input{data, size, 0};
            if (setjmp(png_jmpbuf(png)) != 0) {
                png_destroy_read_struct(&png, &info, nullptr);
                return false;
            }
            png_set_read_fn(png, &input, pngReadMemory);
            // Every row and the chunks after the image data; libpng owns the rows.
            png_read_png(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
            png_destroy_read_struct(&png, &info, nullptr);
            return true;
        }

        // --- JPEG ------------------------------------------------------------------------

#ifdef QICAD_WITH_JPEG
        struct JpegError {
            jpeg_error_mgr manager;
            std::jmp_buf jump;
            bool warned;
        };

        [[noreturn]] void jpegFail(j_common_ptr info) {
            std::longjmp(reinterpret_cast<JpegError*>(info->err)->jump, 1);
        }

        void jpegIgnoreMessage(j_common_ptr, int) {}

        void jpegIgnoreOutput(j_common_ptr) {}

        bool jpegResolution(const unsigned char* data, std::size_t size, ImageResolution& out) {
            jpeg_decompress_struct info{};
            JpegError error{};
            info.err = jpeg_std_error(&error.manager);
            error.manager.error_exit = jpegFail;
            error.manager.emit_message = jpegIgnoreMessage;
            error.manager.output_message = jpegIgnoreOutput;
            if (setjmp(error.jump) != 0) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            jpeg_create_decompress(&info);
            jpeg_mem_src(&info, const_cast<unsigned char*>(data), static_cast<unsigned long>(size));
            if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            out.width = info.image_width;
            out.height = info.image_height;
            if (info.density_unit == 1 || info.density_unit == 2) {  // dots per inch / per centimetre
                out.horizontal = static_cast<double>(info.X_density);
                out.unit = info.density_unit == 2 ? ResolutionUnit::PixelsPerCentimetre : ResolutionUnit::PixelsPerInch;
            }
            jpeg_destroy_decompress(&info);
            return true;
        }

        /// A warning (msg_level -1) means corrupt or truncated data that libjpeg
        /// would otherwise paper over.
        void jpegNoteWarning(j_common_ptr info, int level) {
            if (level < 0) {
                reinterpret_cast<JpegError*>(info->err)->warned = true;
            }
        }

        bool jpegDecodes(const unsigned char* data, std::size_t size) {
            jpeg_decompress_struct info{};
            JpegError error{};
            info.err = jpeg_std_error(&error.manager);
            error.manager.error_exit = jpegFail;
            error.manager.emit_message = jpegNoteWarning;
            error.manager.output_message = jpegIgnoreOutput;
            if (setjmp(error.jump) != 0) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            jpeg_create_decompress(&info);
            jpeg_mem_src(&info, const_cast<unsigned char*>(data), static_cast<unsigned long>(size));
            if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            jpeg_start_decompress(&info);
            // One row at a time; libjpeg owns the buffer.
            JSAMPARRAY row = (*info.mem->alloc_sarray)(reinterpret_cast<j_common_ptr>(&info), JPOOL_IMAGE,
                                                       info.output_width * static_cast<JDIMENSION>(info.output_components), 1);
            while (info.output_scanline < info.output_height) {
                jpeg_read_scanlines(&info, row, 1);
            }
            jpeg_finish_decompress(&info);
            jpeg_destroy_decompress(&info);
            return !error.warned;
        }
        /// `bytes` decoded by libjpeg into `out`, as for decodePixels().
        bool jpegPixels(const unsigned char* data, std::size_t size, DecodedImage& out) {
            jpeg_decompress_struct info{};
            JpegError error{};
            info.err = jpeg_std_error(&error.manager);
            error.manager.error_exit = jpegFail;
            error.manager.emit_message = jpegIgnoreMessage;
            error.manager.output_message = jpegIgnoreOutput;
            if (setjmp(error.jump) != 0) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            jpeg_create_decompress(&info);
            jpeg_mem_src(&info, const_cast<unsigned char*>(data), static_cast<unsigned long>(size));
            if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK) {
                jpeg_destroy_decompress(&info);
                return false;
            }
            info.out_color_space = JCS_RGB;
            jpeg_start_decompress(&info);
            out.width = info.output_width;
            out.height = info.output_height;
            out.rgba.assign(static_cast<std::size_t>(out.width) * out.height * 4, 255);
            JSAMPARRAY row = (*info.mem->alloc_sarray)(reinterpret_cast<j_common_ptr>(&info), JPOOL_IMAGE, info.output_width * 3, 1);
            while (info.output_scanline < info.output_height) {
                const std::size_t y = info.output_scanline;
                jpeg_read_scanlines(&info, row, 1);
                for (std::size_t x = 0; x < out.width; ++x) {
                    std::memcpy(&out.rgba[(y * out.width + x) * 4], &row[0][x * 3], 3);
                }
            }
            jpeg_finish_decompress(&info);
            jpeg_destroy_decompress(&info);
            return true;
        }
#endif

    }  // namespace

    namespace {

        /// A BMP's pixels, read as Microsoft's BMP documentation lays them
        /// out: an OS/2 core header or a BITMAPINFOHEADER (or a later, longer
        /// one); 1, 4 and 8 bit palettes, uncompressed or (8 and 4 bit) run-
        /// length encoded; 16 and 32 bit pixels, their channels at 5-5-5 and
        /// 8-8-8 or where bit masks put them; and 24 bit pixels.  Rows run
        /// bottom up unless the height is negative.  Alpha is taken only from
        /// an alpha mask; without one every pixel is opaque.
        bool bmpPixels(std::span<const unsigned char> bytes, DecodedImage& out) {
            constexpr std::size_t fileHeader = 14;
            if (bytes.size() < fileHeader + 12 || bytes[0] != 'B' || bytes[1] != 'M') {
                return false;
            }
            const auto u16 = [&](std::size_t at) { return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8U; };
            const auto u32 = [&](std::size_t at) { return u16(at) | u16(at + 2) << 16U; };
            const std::uint32_t headerSize = u32(fileHeader);
            const bool core = headerSize == 12;
            if (!core && (headerSize < 40 || bytes.size() < fileHeader + headerSize)) {
                return false;
            }
            const std::uint32_t pixelsAt = u32(10);
            std::int64_t width = 0;
            std::int64_t height = 0;
            std::uint32_t bits = 0;
            std::uint32_t compression = 0;
            std::uint32_t colours = 0;
            if (core) {
                width = u16(fileHeader + 4);
                height = u16(fileHeader + 6);
                bits = u16(fileHeader + 10);
            } else {
                width = static_cast<std::int32_t>(u32(fileHeader + 4));
                height = static_cast<std::int32_t>(u32(fileHeader + 8));
                bits = u16(fileHeader + 14);
                compression = u32(fileHeader + 16);
                colours = u32(fileHeader + 32);
            }
            const bool topDown = height < 0;
            height = std::abs(height);
            if (width <= 0 || height == 0 || width > 1 << 16 || height > 1 << 16) {
                return false;
            }
            // Channel masks: red, green, blue, alpha.
            std::array<std::uint32_t, 4> masks{};
            if (compression == 3 || compression == 6) {
                if (bits != 16 && bits != 32) {
                    return false;
                }
                const std::size_t at = fileHeader + 40;
                const std::size_t count = headerSize >= 56 || compression == 6 ? 4 : 3;
                if (bytes.size() < at + 4 * count) {
                    return false;
                }
                for (std::size_t i = 0; i < count; ++i) {
                    masks[i] = u32(at + 4 * i);
                }
            } else if (compression == 0 && bits == 16) {
                masks = {0x7C00U, 0x03E0U, 0x001FU, 0};
            } else if (compression == 0 && bits == 32) {
                masks = {0x00FF0000U, 0x0000FF00U, 0x000000FFU, 0};
            } else if (!(compression == 0 && (bits == 1 || bits == 4 || bits == 8 || bits == 24)) && !(compression == 1 && bits == 8) &&
                       !(compression == 2 && bits == 4)) {
                return false;
            }
            // The palette, blue, green, red (and a reserved byte but in a core header).
            std::vector<std::array<unsigned char, 4>> palette;
            if (bits <= 8) {
                const std::size_t entry = core ? 3 : 4;
                const std::size_t count = colours != 0 && colours <= (1U << bits) ? colours : 1U << bits;
                const std::size_t at = fileHeader + headerSize;
                for (std::size_t i = 0; i < count && at + entry * (i + 1) <= pixelsAt && at + entry * (i + 1) <= bytes.size(); ++i) {
                    const std::size_t e = at + entry * i;
                    palette.push_back({bytes[e + 2], bytes[e + 1], bytes[e], 255});
                }
                if (palette.empty()) {
                    return false;
                }
            }
            out.width = static_cast<std::uint32_t>(width);
            out.height = static_cast<std::uint32_t>(height);
            out.rgba.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0);
            const auto put = [&](std::int64_t x, std::int64_t row, const std::array<unsigned char, 4>& pixel) {
                if (x < 0 || x >= width || row < 0 || row >= height) {
                    return;
                }
                const std::int64_t y = topDown ? row : height - 1 - row;
                std::copy(pixel.begin(), pixel.end(), out.rgba.begin() + static_cast<std::ptrdiff_t>((y * width + x) * 4));
            };
            const auto entry = [&](std::uint32_t index) { return index < palette.size() ? palette[index] : std::array<unsigned char, 4>{0, 0, 0, 255}; };
            if (pixelsAt >= bytes.size()) {
                return false;
            }
            const std::span<const unsigned char> data = bytes.subspan(pixelsAt);
            if (compression == 1 || compression == 2) {
                // Runs: a count and a value, or an escape (0) then end of
                // line (0), end of image (1), a move (2, dx, dy) or that many
                // literal values, padded to a whole number of 16-bit words.
                // Pixels a run never reaches are left see-through.
                const bool four = compression == 2;
                std::int64_t x = 0;
                std::int64_t row = 0;
                std::size_t at = 0;
                while (at + 1 < data.size() && row < height) {
                    const unsigned count = data[at];
                    const unsigned value = data[at + 1];
                    at += 2;
                    if (count > 0) {
                        for (unsigned i = 0; i < count; ++i) {
                            put(x++, row, entry(four ? (i % 2 == 0 ? value >> 4U : value & 0xFU) : value));
                        }
                    } else if (value == 0) {
                        x = 0;
                        ++row;
                    } else if (value == 1) {
                        break;
                    } else if (value == 2) {
                        if (at + 1 >= data.size()) {
                            return false;
                        }
                        x += data[at];
                        row += data[at + 1];
                        at += 2;
                    } else {
                        const std::size_t length = four ? (value + 1) / 2 : value;
                        if (at + length > data.size()) {
                            return false;
                        }
                        for (unsigned i = 0; i < value; ++i) {
                            const unsigned byte = data[at + (four ? i / 2 : i)];
                            put(x++, row, entry(four ? (i % 2 == 0 ? byte >> 4U : byte & 0xFU) : byte));
                        }
                        at += length + length % 2;
                    }
                }
                return true;
            }
            const std::size_t stride = (static_cast<std::size_t>(width) * bits + 31) / 32 * 4;
            if (data.size() < stride * static_cast<std::size_t>(height)) {
                return false;
            }
            // A channel under `mask`, scaled to 8 bits.
            const auto channel = [](std::uint32_t value, std::uint32_t mask) -> unsigned char {
                if (mask == 0) {
                    return 0;
                }
                const auto shift = static_cast<unsigned>(std::countr_zero(mask));
                const std::uint32_t top = mask >> shift;
                return static_cast<unsigned char>(((value & mask) >> shift) * 255U / top);
            };
            for (std::int64_t row = 0; row < height; ++row) {
                const unsigned char* line = data.data() + stride * static_cast<std::size_t>(row);
                for (std::int64_t x = 0; x < width; ++x) {
                    const auto i = static_cast<std::size_t>(x);
                    if (bits <= 8) {
                        const std::size_t bit = i * bits;
                        const unsigned shift = 8 - bits - static_cast<unsigned>(bit % 8);
                        put(x, row, entry((line[bit / 8] >> shift) & ((1U << bits) - 1U)));
                    } else if (bits == 24) {
                        put(x, row, {line[i * 3 + 2], line[i * 3 + 1], line[i * 3], 255});
                    } else {
                        const std::uint32_t value =
                            bits == 16 ? static_cast<std::uint32_t>(line[i * 2]) | static_cast<std::uint32_t>(line[i * 2 + 1]) << 8U
                                       : static_cast<std::uint32_t>(line[i * 4]) | static_cast<std::uint32_t>(line[i * 4 + 1]) << 8U |
                                             static_cast<std::uint32_t>(line[i * 4 + 2]) << 16U | static_cast<std::uint32_t>(line[i * 4 + 3]) << 24U;
                        put(x, row, {channel(value, masks[0]), channel(value, masks[1]), channel(value, masks[2]),
                                     masks[3] == 0 ? static_cast<unsigned char>(255) : channel(value, masks[3])});
                    }
                }
            }
            return true;
        }

    }  // namespace

    /// A BMP's size and horizontal resolution: biXPelsPerMeter of a
    /// BITMAPINFOHEADER (or later) header, reported per centimetre.  An OS/2
    /// core header records a size but no resolution.
    bool bmpResolution(std::span<const unsigned char> bytes, ImageResolution& out) {
        constexpr std::size_t fileHeader = 14;
        constexpr std::size_t xPelsOffset = fileHeader + 24;
        if (bytes.size() < fileHeader + 12 || bytes[0] != 'B' || bytes[1] != 'M') {
            return false;
        }
        const auto u32 = [&bytes](std::size_t at) {
            return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8U | static_cast<std::uint32_t>(bytes[at + 2]) << 16U |
                   static_cast<std::uint32_t>(bytes[at + 3]) << 24U;
        };
        if (u32(fileHeader) == 12) {
            out.width = static_cast<std::uint32_t>(bytes[fileHeader + 4]) | static_cast<std::uint32_t>(bytes[fileHeader + 5]) << 8U;
            out.height = static_cast<std::uint32_t>(bytes[fileHeader + 6]) | static_cast<std::uint32_t>(bytes[fileHeader + 7]) << 8U;
            return true;
        }
        if (u32(fileHeader) < 40 || bytes.size() < xPelsOffset + 4) {
            return false;
        }
        const auto width = static_cast<std::int32_t>(u32(fileHeader + 4));
        const auto height = static_cast<std::int32_t>(u32(fileHeader + 8));  // negative for a top-down image
        out.width = static_cast<std::uint32_t>(std::abs(width));
        out.height = static_cast<std::uint32_t>(std::abs(height));
        const auto perMetre = static_cast<std::int32_t>(u32(xPelsOffset));
        if (perMetre > 0) {
            out.horizontal = static_cast<double>(perMetre) / 100.0;
            out.unit = ResolutionUnit::PixelsPerCentimetre;
        }
        return true;
    }

    ImagePpi imagePpi(const std::optional<ImageResolution>& resolution) {
        ImagePpi ppi;
        if (resolution && resolution->horizontal && *resolution->horizontal > 1.0) {
            const double r = *resolution->horizontal;
            if (resolution->unit == ResolutionUnit::PixelsPerCentimetre) {
                ppi.corrected = std::lround(r * 2.54);
                ppi.legacy = std::lround(std::trunc(r) * 2.54);
            } else {
                ppi.corrected = std::lround(r);
                ppi.legacy = static_cast<long>(std::trunc(r));
            }
        }
        return ppi;
    }

    std::optional<ImageResolution> imageResolution(std::span<const unsigned char> bytes, bool bmp) {
        ImageResolution out;
        if (pngResolution(bytes.data(), bytes.size(), out)) {
            return out;
        }
        if (bmp && bmpResolution(bytes, out)) {
            return out;
        }
#ifdef QICAD_WITH_JPEG
        out = ImageResolution{};
        if (jpegResolution(bytes.data(), bytes.size(), out)) {
            return out;
        }
#endif
        return std::nullopt;
    }

    std::optional<DecodedImage> decodePixels(std::span<const unsigned char> bytes, bool bmp) {
        DecodedImage out;
        png_image image{};
        image.version = PNG_IMAGE_VERSION;
        if (png_image_begin_read_from_memory(&image, bytes.data(), bytes.size()) != 0) {
            image.format = PNG_FORMAT_RGBA;
            out.width = image.width;
            out.height = image.height;
            out.rgba.resize(PNG_IMAGE_SIZE(image));
            if (png_image_finish_read(&image, nullptr, out.rgba.data(), 0, nullptr) != 0) {
                return out;
            }
            png_image_free(&image);
            return std::nullopt;
        }
        png_image_free(&image);
#ifdef QICAD_WITH_JPEG
        out = DecodedImage{};
        if (jpegPixels(bytes.data(), bytes.size(), out)) {
            return out;
        }
#endif
        out = DecodedImage{};
        if (bmp && bmpPixels(bytes, out)) {
            return out;
        }
        return std::nullopt;
    }

    std::optional<std::vector<unsigned char>> encodePng(const DecodedImage& image) {
        png_image png{};
        png.version = PNG_IMAGE_VERSION;
        png.width = image.width;
        png.height = image.height;
        png.format = PNG_FORMAT_RGBA;
        png_alloc_size_t size = 0;
        if (png_image_write_to_memory(&png, nullptr, &size, 0, image.rgba.data(), 0, nullptr) == 0) {
            png_image_free(&png);
            return std::nullopt;
        }
        std::vector<unsigned char> out(size);
        if (png_image_write_to_memory(&png, out.data(), &size, 0, image.rgba.data(), 0, nullptr) == 0) {
            png_image_free(&png);
            return std::nullopt;
        }
        out.resize(size);
        return out;
    }

    std::optional<ImageFormat> decodeImage(std::span<const unsigned char> bytes) {
        if (pngDecodes(bytes.data(), bytes.size())) {
            return ImageFormat::Png;
        }
#ifdef QICAD_WITH_JPEG
        if (jpegDecodes(bytes.data(), bytes.size())) {
            return ImageFormat::Jpeg;
        }
#endif
        return std::nullopt;
    }

}  // namespace qicad::detail
