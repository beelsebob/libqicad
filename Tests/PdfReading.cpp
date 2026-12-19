/// @file
/// PDFs read back with PDFium: see PdfReading.hpp.
#include "PdfReading.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <type_traits>

#include <fpdf_text.h>
#include <fpdfview.h>

namespace test {

    namespace {

        /// PDFium, set up once for the whole run and left so.
        void ready() {
            static const bool once = [] {
                FPDF_InitLibrary();
                return true;
            }();
            (void)once;
        }

        struct DocumentCloser {
            void operator()(FPDF_DOCUMENT document) const { FPDF_CloseDocument(document); }
        };
        struct PageCloser {
            void operator()(FPDF_PAGE page) const { FPDF_ClosePage(page); }
        };
        struct TextPageCloser {
            void operator()(FPDF_TEXTPAGE text) const { FPDFText_ClosePage(text); }
        };
        struct BitmapDestroyer {
            void operator()(FPDF_BITMAP bitmap) const { FPDFBitmap_Destroy(bitmap); }
        };
        using Document = std::unique_ptr<std::remove_pointer_t<FPDF_DOCUMENT>, DocumentCloser>;
        using Page = std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, PageCloser>;
        using TextPage = std::unique_ptr<std::remove_pointer_t<FPDF_TEXTPAGE>, TextPageCloser>;
        using Bitmap = std::unique_ptr<std::remove_pointer_t<FPDF_BITMAP>, BitmapDestroyer>;

        Document open(std::span<const std::uint8_t> pdf) {
            ready();
            return Document(FPDF_LoadMemDocument64(pdf.data(), pdf.size(), nullptr));
        }

        /// UTF-16 code units as UTF-8; a lone surrogate is U+FFFD.
        std::string utf8(std::span<const unsigned short> units) {
            std::string out;
            for (std::size_t i = 0; i < units.size(); ++i) {
                char32_t c = units[i];
                if (c >= 0xD800 && c < 0xDC00 && i + 1 < units.size() && units[i + 1] >= 0xDC00 && units[i + 1] < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10U) + (units[i + 1] - 0xDC00U);
                    ++i;
                } else if (c >= 0xD800 && c < 0xE000) {
                    c = 0xFFFD;
                }
                if (c < 0x80) {
                    out += static_cast<char>(c);
                } else if (c < 0x800) {
                    out += static_cast<char>(0xC0 | (c >> 6U));
                    out += static_cast<char>(0x80 | (c & 0x3FU));
                } else if (c < 0x10000) {
                    out += static_cast<char>(0xE0 | (c >> 12U));
                    out += static_cast<char>(0x80 | ((c >> 6U) & 0x3FU));
                    out += static_cast<char>(0x80 | (c & 0x3FU));
                } else {
                    out += static_cast<char>(0xF0 | (c >> 18U));
                    out += static_cast<char>(0x80 | ((c >> 12U) & 0x3FU));
                    out += static_cast<char>(0x80 | ((c >> 6U) & 0x3FU));
                    out += static_cast<char>(0x80 | (c & 0x3FU));
                }
            }
            return out;
        }

    }  // namespace

    std::vector<std::string> pdfPageTexts(std::span<const std::uint8_t> pdf) {
        const Document document = open(pdf);
        std::vector<std::string> out;
        if (!document) {
            return out;
        }
        const int pages = FPDF_GetPageCount(document.get());
        for (int i = 0; i < pages; ++i) {
            const Page page(FPDF_LoadPage(document.get(), i));
            const TextPage text(page ? FPDFText_LoadPage(page.get()) : nullptr);
            if (!text) {
                out.emplace_back();
                continue;
            }
            const int count = FPDFText_CountChars(text.get());
            std::vector<unsigned short> units(static_cast<std::size_t>(std::max(count, 0)) + 1);
            const int written = FPDFText_GetText(text.get(), 0, count, units.data());
            // The count written includes the terminator.
            units.resize(static_cast<std::size_t>(std::max(written - 1, 0)));
            out.push_back(utf8(units));
        }
        return out;
    }

    std::optional<qicad::detail::DecodedImage> pdfPagePixels(std::span<const std::uint8_t> pdf, std::size_t page, double dotsPerInch) {
        const Document document = open(pdf);
        if (!document || page >= static_cast<std::size_t>(FPDF_GetPageCount(document.get()))) {
            return std::nullopt;
        }
        const Page drawn(FPDF_LoadPage(document.get(), static_cast<int>(page)));
        if (!drawn) {
            return std::nullopt;
        }
        const int width = static_cast<int>(std::ceil(FPDF_GetPageWidthF(drawn.get()) * dotsPerInch / 72.0));
        const int height = static_cast<int>(std::ceil(FPDF_GetPageHeightF(drawn.get()) * dotsPerInch / 72.0));
        const Bitmap bitmap(FPDFBitmap_CreateEx(width, height, FPDFBitmap_BGRA, nullptr, 0));
        if (!bitmap) {
            return std::nullopt;
        }
        FPDFBitmap_FillRect(bitmap.get(), 0, 0, width, height, 0x00000000);
        FPDF_RenderPageBitmap(bitmap.get(), drawn.get(), 0, 0, width, height, 0, 0);
        // Blue, green, red and alpha, the colours not multiplied by alpha.
        qicad::detail::DecodedImage out{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), {}};
        out.rgba.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        const auto* buffer = static_cast<const unsigned char*>(FPDFBitmap_GetBuffer(bitmap.get()));
        const auto stride = static_cast<std::size_t>(FPDFBitmap_GetStride(bitmap.get()));
        for (std::size_t y = 0; y < static_cast<std::size_t>(height); ++y) {
            const unsigned char* row = buffer + y * stride;
            for (std::size_t x = 0; x < static_cast<std::size_t>(width); ++x) {
                const unsigned char* pixel = row + x * 4;
                out.rgba.insert(out.rgba.end(), {pixel[2], pixel[1], pixel[0], pixel[3]});
            }
        }
        return out;
    }

}  // namespace test
