// Image resolution through libpng and libjpeg.  Only the image header is
// read; the libraries report errors by longjmp, so the functions that call
// them hold only trivially destructible locals.
#include "Detail/ImageResolution.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // jpeglib.h needs FILE
#include <cstdlib>
#include <cstring>

#include <png.h>
#ifdef KICAD_RW_WITH_JPEG
#include <jpeglib.h>
#endif

namespace kicad::detail {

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

#ifdef KICAD_RW_WITH_JPEG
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

    /// A BMP's horizontal resolution: biXPelsPerMeter of a BITMAPINFOHEADER (or
    /// later) header, reported per centimetre.
    bool bmpResolution(std::span<const unsigned char> bytes, ImageResolution& out) {
        constexpr std::size_t fileHeader = 14;
        constexpr std::size_t xPelsOffset = fileHeader + 24;
        if (bytes.size() < xPelsOffset + 4 || bytes[0] != 'B' || bytes[1] != 'M') {
            return false;
        }
        const auto u32 = [&bytes](std::size_t at) {
            return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8U | static_cast<std::uint32_t>(bytes[at + 2]) << 16U |
                   static_cast<std::uint32_t>(bytes[at + 3]) << 24U;
        };
        if (u32(fileHeader) < 40) {
            return false;  // an OS/2 core header records no resolution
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
#ifdef KICAD_RW_WITH_JPEG
        out = ImageResolution{};
        if (jpegResolution(bytes.data(), bytes.size(), out)) {
            return out;
        }
#endif
        return std::nullopt;
    }

    std::optional<DecodedImage> decodePixels(std::span<const unsigned char> bytes) {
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
#ifdef KICAD_RW_WITH_JPEG
        out = DecodedImage{};
        if (jpegPixels(bytes.data(), bytes.size(), out)) {
            return out;
        }
#endif
        return std::nullopt;
    }

    std::optional<ImageFormat> decodeImage(std::span<const unsigned char> bytes) {
        if (pngDecodes(bytes.data(), bytes.size())) {
            return ImageFormat::Png;
        }
#ifdef KICAD_RW_WITH_JPEG
        if (jpegDecodes(bytes.data(), bytes.size())) {
            return ImageFormat::Jpeg;
        }
#endif
        return std::nullopt;
    }

}  // namespace kicad::detail
