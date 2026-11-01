// Board::pngData and Board::exportPng: one page of pdfData() rendered to a PNG
// by Poppler.
#include <csetjmp>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <png.h>

#if KICAD_RW_WITH_POPPLER
#include <poppler-document.h>
#include <poppler-image.h>
#include <poppler-page-renderer.h>
#include <poppler-page.h>
#endif

#include "Detail/Files.hpp"
#include "KiCad/Board.hpp"

namespace kicad {

    namespace {

        void pngWriteMemory(png_structp png, png_bytep data, png_size_t length) {
            auto* out = static_cast<std::vector<std::uint8_t>*>(png_get_io_ptr(png));
            out->insert(out->end(), data, data + length);
        }

        void pngFlushMemory(png_structp) {}

        [[noreturn]] void pngFail(png_structp png, png_const_charp) {
            png_longjmp(png, 1);
        }

        void pngIgnoreWarning(png_structp, png_const_charp) {}

#if KICAD_RW_WITH_POPPLER
        /// `image` (ARGB32, native byte order) as an 8-bit RGBA PNG.
        Result<std::vector<std::uint8_t>> encodePng(const poppler::image& image) {
            const auto width = static_cast<png_uint_32>(image.width());
            const auto height = static_cast<png_uint_32>(image.height());
            std::vector<png_byte> rgba(static_cast<std::size_t>(width) * height * 4);
            for (png_uint_32 y = 0; y < height; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(image.const_data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(image.bytes_per_row()));
                for (png_uint_32 x = 0; x < width; ++x) {
                    const std::uint32_t pixel = row[x];
                    auto* out = &rgba[(static_cast<std::size_t>(y) * width + x) * 4];
                    out[0] = static_cast<png_byte>(pixel >> 16);
                    out[1] = static_cast<png_byte>(pixel >> 8);
                    out[2] = static_cast<png_byte>(pixel);
                    out[3] = static_cast<png_byte>(pixel >> 24);
                }
            }

            std::vector<std::uint8_t> out;
            png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, pngFail, pngIgnoreWarning);
            if (png == nullptr) {
                return std::unexpected(Error{ErrorCode::RenderingFailed, "could not start a PNG"});
            }
            png_infop info = png_create_info_struct(png);
            if (info == nullptr || setjmp(png_jmpbuf(png))) {
                png_destroy_write_struct(&png, &info);
                return std::unexpected(Error{ErrorCode::RenderingFailed, "could not encode the PNG"});
            }
            png_set_write_fn(png, &out, pngWriteMemory, pngFlushMemory);
            png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGB_ALPHA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                         PNG_FILTER_TYPE_DEFAULT);
            png_write_info(png, info);
            for (png_uint_32 y = 0; y < height; ++y) {
                png_write_row(png, &rgba[static_cast<std::size_t>(y) * width * 4]);
            }
            png_write_end(png, info);
            png_destroy_write_struct(&png, &info);
            return out;
        }
#endif

    }  // namespace

    Result<std::vector<std::uint8_t>> Board::pngData(const Environment& environment, std::size_t page, double dotsPerInch) const {
#if KICAD_RW_WITH_POPPLER
        if (!(dotsPerInch > 0) || dotsPerInch > 10000) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the resolution must be above 0 and at most 10000 dots per inch"});
        }
        auto pdf = pdfData(environment);
        if (!pdf) {
            return std::unexpected(pdf.error());
        }
        const std::unique_ptr<poppler::document> document{
            poppler::document::load_from_raw_data(reinterpret_cast<const char*>(pdf->data()), static_cast<int>(pdf->size()))};
        if (!document) {
            return std::unexpected(Error{ErrorCode::RenderingFailed, "Poppler could not read the drawn PDF"});
        }
        if (page >= static_cast<std::size_t>(document->pages())) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "page " + std::to_string(page) + " is past the drawing's " +
                                                                         std::to_string(document->pages()) + " page(s)"});
        }
        const std::unique_ptr<poppler::page> drawn{document->create_page(static_cast<int>(page))};
        if (!drawn) {
            return std::unexpected(Error{ErrorCode::RenderingFailed, "Poppler could not open page " + std::to_string(page)});
        }
        poppler::page_renderer renderer;
        renderer.set_render_hints(poppler::page_renderer::antialiasing | poppler::page_renderer::text_antialiasing);
        renderer.set_image_format(poppler::image::format_argb32);
        renderer.set_paper_color(0x00000000);
        const poppler::image image = renderer.render_page(drawn.get(), dotsPerInch, dotsPerInch);
        if (!image.is_valid()) {
            return std::unexpected(Error{ErrorCode::RenderingFailed, "Poppler could not render page " + std::to_string(page)});
        }
        return encodePng(image);
#else
        (void)environment;
        (void)page;
        (void)dotsPerInch;
        return std::unexpected(Error{ErrorCode::RenderingFailed, "kicad_rw was built without Poppler, so cannot draw PNGs"});
#endif
    }

    Result<void> Board::exportPng(const std::filesystem::path& outPath, const Environment& environment, std::size_t page,
                                  double dotsPerInch) const {
        auto data = pngData(environment, page, dotsPerInch);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace kicad
