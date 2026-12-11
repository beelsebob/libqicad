// The mean colour of an image, through libpng's simplified API and libjpeg.
// libjpeg reports errors by longjmp, so the function that calls it holds
// only trivially destructible locals across the jump.
#include "Detail/ImageMean.hpp"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // jpeglib.h needs FILE
#include <memory>
#include <string>
#include <vector>

#include <png.h>
#ifdef KICAD_RW_WITH_JPEG
#include <jpeglib.h>
#endif

#include "Detail/Files.hpp"

namespace kicad::detail {

    double srgbToLinear(double value) {
        value = std::clamp(value, 0.0, 1.0);
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    }

    double linearToSrgb(double value) {
        value = std::clamp(value, 0.0, 1.0);
        return value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
    }

    namespace {

        /// Means of `pixels` RGBA samples of `scale` full value; colours
        /// premultiplied by alpha are divided by alpha's mean.
        std::array<double, 4> means(const std::vector<std::uint16_t>& samples, double scale, bool premultiplied) {
            std::array<double, 4> sums{};
            const std::size_t pixels = samples.size() / 4;
            for (std::size_t i = 0; i < pixels; ++i) {
                for (std::size_t c = 0; c < 4; ++c) {
                    sums[c] += samples[i * 4 + c];
                }
            }
            std::array<double, 4> out{};
            if (pixels == 0) {
                return out;
            }
            for (std::size_t c = 0; c < 4; ++c) {
                out[c] = sums[c] / static_cast<double>(pixels) / scale;
            }
            if (premultiplied) {
                for (std::size_t c = 0; c < 3; ++c) {
                    out[c] = out[3] > 0.0 ? std::clamp(out[c] / out[3], 0.0, 1.0) : 0.0;
                }
            }
            return out;
        }

        std::optional<std::array<double, 4>> pngMean(const std::string& data, ImageChannels channels) {
            png_image image{};
            image.version = PNG_IMAGE_VERSION;
            if (png_image_begin_read_from_memory(&image, data.data(), data.size()) == 0) {
                png_image_free(&image);
                return std::nullopt;
            }
            // Colours made linear (16 bits, premultiplied by alpha) from the
            // file's own gamma; values as stored, 8 bits.
            const bool colour = channels == ImageChannels::Colour;
            image.format = colour ? PNG_FORMAT_LINEAR_RGB_ALPHA : PNG_FORMAT_RGBA;
            std::vector<std::uint16_t> samples(static_cast<std::size_t>(image.width) * image.height * 4);
            std::vector<std::uint8_t> bytes;
            void* buffer = samples.data();
            if (!colour) {
                bytes.resize(samples.size());
                buffer = bytes.data();
            }
            if (png_image_finish_read(&image, nullptr, buffer, 0, nullptr) == 0) {
                png_image_free(&image);
                return std::nullopt;
            }
            if (!colour) {
                std::ranges::copy(bytes, samples.begin());
                return means(samples, 255.0, false);
            }
            return means(samples, 65535.0, true);
        }

#ifdef KICAD_RW_WITH_JPEG
        struct JpegError {
            jpeg_error_mgr manager;
            std::jmp_buf jump;
        };

        [[noreturn]] void jpegFail(j_common_ptr info) { std::longjmp(reinterpret_cast<JpegError*>(info->err)->jump, 1); }

        void jpegIgnoreMessage(j_common_ptr, int) {}

        void jpegIgnoreOutput(j_common_ptr) {}

        /// Decodes the JPEG in `data` as 8-bit RGB into `pixels`, sized to fit.
        bool jpegDecode(const unsigned char* data, std::size_t size, std::vector<std::uint8_t>& pixels) {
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
            jpeg_mem_src(&info, data, static_cast<unsigned long>(size));
            jpeg_read_header(&info, TRUE);
            info.out_color_space = JCS_RGB;
            jpeg_start_decompress(&info);
            const std::size_t stride = static_cast<std::size_t>(info.output_width) * 3;
            pixels.resize(stride * info.output_height);
            while (info.output_scanline < info.output_height) {
                JSAMPROW row = pixels.data() + stride * info.output_scanline;
                jpeg_read_scanlines(&info, &row, 1);
            }
            jpeg_finish_decompress(&info);
            jpeg_destroy_decompress(&info);
            return true;
        }

        std::optional<std::array<double, 4>> jpegMean(const std::string& data, ImageChannels channels) {
            std::vector<std::uint8_t> pixels;
            if (!jpegDecode(reinterpret_cast<const unsigned char*>(data.data()), data.size(), pixels)) {
                return std::nullopt;
            }
            std::array<double, 4> out{0.0, 0.0, 0.0, 1.0};
            const std::size_t count = pixels.size() / 3;
            if (count == 0) {
                return out;
            }
            for (std::size_t i = 0; i < count; ++i) {
                for (std::size_t c = 0; c < 3; ++c) {
                    const double v = pixels[i * 3 + c] / 255.0;
                    out[c] += channels == ImageChannels::Colour ? srgbToLinear(v) : v;
                }
            }
            for (std::size_t c = 0; c < 3; ++c) {
                out[c] /= static_cast<double>(count);
            }
            return out;
        }
#endif

    }  // namespace

    Result<std::array<double, 4>> imageMean(const std::filesystem::path& file, ImageChannels channels) {
        auto data = readFile(file);
        if (!data) {
            return std::unexpected(data.error());
        }
        const auto starts = [&](std::string_view magic) { return std::string_view(*data).starts_with(magic); };
        std::optional<std::array<double, 4>> mean;
        if (starts("\x89PNG")) {
            mean = pngMean(*data, channels);
        }
#ifdef KICAD_RW_WITH_JPEG
        else if (starts("\xFF\xD8")) {
            mean = jpegMean(*data, channels);
        }
#endif
        if (!mean) {
            return std::unexpected(Error{ErrorCode::InvalidValue, file.string() + ": not a PNG or JPEG image that can be read"});
        }
        return *mean;
    }

    std::uint8_t Rgba8::at(std::int64_t x, std::int64_t y, std::size_t c) const {
        const auto w = static_cast<std::int64_t>(width);
        const auto h = static_cast<std::int64_t>(height);
        x = ((x % w) + w) % w;
        y = ((y % h) + h) % h;
        return pixels[(static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 4 + c];
    }

    Result<ImageFile> imageFile(const std::filesystem::path& file) {
        auto data = readFile(file);
        if (!data) {
            return std::unexpected(data.error());
        }
        const std::string_view text(*data);
        if (text.starts_with("\x89PNG")) {
            return ImageFile{std::move(*data), false};
        }
#ifdef KICAD_RW_WITH_JPEG
        if (text.starts_with("\xFF\xD8")) {
            return ImageFile{std::move(*data), true};
        }
#endif
        return std::unexpected(Error{ErrorCode::InvalidValue, file.string() + ": not a PNG or JPEG image that can be read"});
    }

    Result<Rgba8> decodedImage(const std::filesystem::path& file) {
        auto data = imageFile(file);
        if (!data) {
            return std::unexpected(data.error());
        }
        const auto fail = [&] { return std::unexpected(Error{ErrorCode::InvalidValue, file.string() + ": not a PNG or JPEG image that can be read"}); };
        Rgba8 out;
        if (!data->jpeg) {
            png_image image{};
            image.version = PNG_IMAGE_VERSION;
            if (png_image_begin_read_from_memory(&image, data->bytes.data(), data->bytes.size()) == 0) {
                png_image_free(&image);
                return fail();
            }
            image.format = PNG_FORMAT_RGBA;
            out.width = image.width;
            out.height = image.height;
            out.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
            if (png_image_finish_read(&image, nullptr, out.pixels.data(), 0, nullptr) == 0) {
                png_image_free(&image);
                return fail();
            }
            return out;
        }
#ifdef KICAD_RW_WITH_JPEG
        std::vector<std::uint8_t> rgb;
        jpeg_decompress_struct info{};
        JpegError error{};
        info.err = jpeg_std_error(&error.manager);
        error.manager.error_exit = jpegFail;
        error.manager.emit_message = jpegIgnoreMessage;
        error.manager.output_message = jpegIgnoreOutput;
        if (setjmp(error.jump) != 0) {
            jpeg_destroy_decompress(&info);
            return fail();
        }
        jpeg_create_decompress(&info);
        jpeg_mem_src(&info, reinterpret_cast<const unsigned char*>(data->bytes.data()), static_cast<unsigned long>(data->bytes.size()));
        jpeg_read_header(&info, TRUE);
        info.out_color_space = JCS_RGB;
        jpeg_start_decompress(&info);
        out.width = info.output_width;
        out.height = info.output_height;
        const std::size_t stride = static_cast<std::size_t>(info.output_width) * 3;
        rgb.resize(stride * info.output_height);
        while (info.output_scanline < info.output_height) {
            JSAMPROW row = rgb.data() + stride * info.output_scanline;
            jpeg_read_scanlines(&info, &row, 1);
        }
        jpeg_finish_decompress(&info);
        jpeg_destroy_decompress(&info);
        out.pixels.resize(static_cast<std::size_t>(out.width) * out.height * 4);
        for (std::size_t i = 0; i < static_cast<std::size_t>(out.width) * out.height; ++i) {
            out.pixels[i * 4] = rgb[i * 3];
            out.pixels[i * 4 + 1] = rgb[i * 3 + 1];
            out.pixels[i * 4 + 2] = rgb[i * 3 + 2];
            out.pixels[i * 4 + 3] = 255;
        }
        return out;
#else
        return fail();
#endif
    }

    Result<std::string> pngOf(const Rgba8& image) {
        if (image.width == 0 || image.height == 0 || image.pixels.size() != static_cast<std::size_t>(image.width) * image.height * 4) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "an empty image"});
        }
        png_image png{};
        png.version = PNG_IMAGE_VERSION;
        png.width = image.width;
        png.height = image.height;
        png.format = PNG_FORMAT_RGBA;
        png_alloc_size_t size = 0;
        if (png_image_write_to_memory(&png, nullptr, &size, 0, image.pixels.data(), 0, nullptr) == 0) {
            png_image_free(&png);
            return std::unexpected(Error{ErrorCode::IoError, "the image cannot be encoded as PNG"});
        }
        std::string out(size, '\0');
        if (png_image_write_to_memory(&png, out.data(), &size, 0, image.pixels.data(), 0, nullptr) == 0) {
            png_image_free(&png);
            return std::unexpected(Error{ErrorCode::IoError, "the image cannot be encoded as PNG"});
        }
        out.resize(size);
        return out;
    }

}  // namespace kicad::detail
