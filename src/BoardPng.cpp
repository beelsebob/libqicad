/// @file
/// Board::pngData and Board::exportPng: one page of the board's drawing
/// painted into pixels by this library (see detail::drawingPixels) and
/// written as a PNG.
#include <csetjmp>
#include <cstdint>
#include <string>
#include <vector>

#include <png.h>

#include "Detail/BoardDrawing.hpp"
#include "Detail/Drawing.hpp"
#include "Detail/Files.hpp"
#include "Detail/Shapes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Geometry/Transform.hpp"

namespace qicad {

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

        /// Page `page` of `drawing` with its title painted over it as the PDF
        /// shows it (see Board::pdfData): 12 points high in Helvetica, its
        /// baseline 18 points in from the page's left and 24 down from its top,
        /// in the title's colour.  The face is found as `environment` finds
        /// fonts, and where it has no Helvetica, the default font stands in.
        Result<void> addTitle(detail::Drawing& drawing, std::size_t page, const Environment& environment) {
            if (page >= drawing.pages.size() || drawing.pages[page].title.empty()) {
                return {};
            }
            detail::DrawnPage& drawn = drawing.pages[page];
            const detail::PageMapping& mapping = drawn.mapping;
            if (!(mapping.scale > 0.0)) {
                return {};
            }
            Text text;
            text.text = drawn.title;
            text.markup = false;
            // An outline face's em is 1.4 times the text's size, and the
            // default face's the size (see Font::measureText).
            const double em = 12.0 / mapping.scale;
            text.font.face = "Helvetica";
            text.font.height = text.font.width = em / 1.4;
            text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, false};
            auto shape = text.brep(environment.fontPaths, environment.useSystemFonts);
            if (!shape && shape.error().code == ErrorCode::FontNotFound) {
                text.font.face.reset();
                text.font.height = text.font.width = em;
                shape = text.brep(environment.fontPaths, environment.useSystemFonts);
            }
            if (!shape) {
                return std::unexpected(shape.error());
            }
            const auto lines = detail::textLines(text, environment.fontPaths, environment.useSystemFonts);
            if (!lines) {
                return std::unexpected(lines.error());
            }
            if (lines->empty()) {
                return {};
            }
            // The baseline lies 0.8 of the way down each line's box.
            const Vector2d baseline = geo::transformPoint(lines->front().matrix, Vector2d(0.0, 0.8));
            const Vector2d target(mapping.origin.x() + 18.0 / mapping.scale, mapping.origin.y() + (mapping.pageHeight - (drawn.height - 24.0)) / mapping.scale);
            drawn.operations.emplace_back(detail::DrawnPage::SetColour{drawn.titleColour});
            drawn.operations.emplace_back(detail::DrawnPage::Fill{shape->transformed(geo::translationMatrix(target - baseline))});
            return {};
        }

        /// `image` (8-bit RGBA, rows top first) as a PNG.
        Result<std::vector<std::uint8_t>> pngFile(const detail::DecodedImage& image) {
            const auto width = static_cast<png_uint_32>(image.width);
            const auto height = static_cast<png_uint_32>(image.height);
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
                png_write_row(png, &image.rgba[static_cast<std::size_t>(y) * width * 4]);
            }
            png_write_end(png, info);
            png_destroy_write_struct(&png, &info);
            return out;
        }

    }  // namespace

    Result<std::vector<std::uint8_t>> Board::pngData(const Environment& environment, const CustomRules* rules, std::size_t page, double dotsPerInch) const {
        if (!(dotsPerInch > 0) || dotsPerInch > 10000) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the resolution must be above 0 and at most 10000 dots per inch"});
        }
        auto drawing = detail::drawBoard(*this, environment, rules, FootprintPopupStyleNone);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        if (auto titled = addTitle(*drawing, page, environment); !titled) {
            return std::unexpected(titled.error());
        }
        auto pixels = detail::drawingPixels(*drawing, page, dotsPerInch);
        if (!pixels) {
            return std::unexpected(pixels.error());
        }
        return pngFile(*pixels);
    }

    Result<void> Board::exportPng(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules, std::size_t page,
                                  double dotsPerInch) const {
        auto data = pngData(environment, rules, page, dotsPerInch);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace qicad
