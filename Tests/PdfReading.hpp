/// @file
/// Reading PDFs back as a viewer does, with PDFium (ThirdParty/PdfiumBuild),
/// for the tests built with it (QICAD_WITH_PDFIUM).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Detail/ImageResolution.hpp"

namespace test {

    /// The text PDFium finds on each page of `pdf`, in UTF-8, its lines
    /// ending "\r\n"; empty when PDFium cannot open it.
    [[nodiscard]] std::vector<std::string> pdfPageTexts(std::span<const std::uint8_t> pdf);

    /// Page `page` of `pdf` as PDFium paints it at `dotsPerInch` over clear
    /// pixels: a pixel for each 72 / `dotsPerInch` points of the page, rounded
    /// up, straight RGBA.  std::nullopt when PDFium cannot open the page.
    [[nodiscard]] std::optional<qicad::detail::DecodedImage> pdfPagePixels(std::span<const std::uint8_t> pdf, std::size_t page,
                                                                           double dotsPerInch);

}  // namespace test
