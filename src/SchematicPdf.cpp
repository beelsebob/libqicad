// Schematic::pdfData and Schematic::exportPdf: a schematic hierarchy drawn as
// a PDF, a page for each use of a sheet.
#include <string>

#include "Detail/Drawing.hpp"
#include "Detail/Files.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic.hpp"

namespace kicad {

    Result<std::vector<std::uint8_t>> Schematic::pdfData(const Environment& environment) const {
        Environment shown = environment;
        shown.schematic = this;
        auto drawing = detail::drawSchematic(*this, shown);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        return detail::drawingPdf(*drawing);
    }

    Result<void> Schematic::exportPdf(const std::filesystem::path& outPath, const Environment& environment) const {
        auto data = pdfData(environment);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace kicad
