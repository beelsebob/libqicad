// Format versions and root records of the worksheet file (`*.kicad_wks`).
#pragma once

#include <cstdint>

namespace kicad {

    /// Format versions of the worksheet file.
    namespace wks_versions {
        inline constexpr std::int64_t first_versioned = 20210606;  ///< `kicad_wks`; percent substitutions before this
        inline constexpr std::int64_t font_face = 20220228;        ///< Named font faces
        inline constexpr std::int64_t base64_bitmaps = 20230607;   ///< `(data BASE64...)` bitmaps; `pngdata` before this
        inline constexpr std::int64_t current = 20231118;          ///< `generator_version`; the version written
    }  // namespace wks_versions

    /// The root record a worksheet was read from.  Writing always uses KicadWks.
    enum class WorksheetRoot {
        KicadWks,      ///< `kicad_wks`
        DrawingSheet,  ///< `drawing_sheet`: legacy versioned spelling
        PageLayout,    ///< `page_layout`: legacy unversioned worksheet (version 0)
    };

}  // namespace kicad
