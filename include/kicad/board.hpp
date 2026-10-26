// Data model of the KiCad board file (`*.kicad_pcb`).
//
// Conventions:
//  * Typed members are bound for the forms the format specification gives a
//    concrete layout for.  Everything else is kept as Unrecognized forms, and
//    comment lines as Comments (see unrecognized.hpp), so a read/write cycle
//    does not lose data:
//      - `Board::items` and `Footprint::items` keep every child in its
//        original order; children this library does not type are kept in
//        place.
//      - Other objects keep unrecognised children (and comments) in `extra`,
//        in their original relative order; they are written after the typed
//        members.
//  * Lengths are millimetres, angles degrees.  Booleans are written in the
//    normalized `(name yes)` / `(name no)` form; legacy presence-only forms
//    are accepted on read where the specification allows them.
//  * Boards are always written in the current format (board::versions::current).
//    Older boards are converted while they are read, so the model holds
//    version-independent data: legacy arcs become start/mid/end arcs, legacy
//    code-only net references are resolved to names, legacy spellings
//    (`page`, `module`, group `id`) are renamed, and footprint children are
//    held in the footprint's own frame, with `at` placement read as a
//    `transform`.  The writer emits the current format's `at` placement and
//    maps children back to its frame; a footprint that cannot be mapped (a
//    non-unit scale, or contents whose legacy frame is unspecified) makes
//    writing fail with ErrorCode::ConversionRefused.  Legacy children that
//    cannot be read into the footprint's frame are kept as read, under the
//    placement recorded in Footprint::unresolved_frame.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/board/board_metadata.hpp"
#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint.hpp"
#include "kicad/board/footprint_text.hpp"
#include "kicad/board/footprint_variant.hpp"
#include "kicad/board/generated.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/image.hpp"
#include "kicad/board/item.hpp"
#include "kicad/board/layers.hpp"
#include "kicad/board/model_3d.hpp"
#include "kicad/board/nets.hpp"
#include "kicad/board/pad.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/setup.hpp"
#include "kicad/board/table.hpp"
#include "kicad/board/target.hpp"
#include "kicad/board/text.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A `.kicad_pcb` document.
    struct Board {
        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// board::versions::current).
        std::int64_t version = board::versions::current;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<board::GeneralSettings> general;
        std::optional<Paper> paper;
        std::optional<TitleBlock> title_block;
        std::optional<std::vector<board::LayerDefinition>> layers;
        std::optional<board::Setup> setup;
        std::vector<board::Property> properties;
        std::vector<board::NetDefinition> nets;  ///< Codes must be unique.
        std::vector<board::Item> items;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;
        /// Comments outside the `kicad_pcb` list.
        std::vector<Comment> leading_comments;
        std::vector<Comment> trailing_comments;

        /// A new, empty board at the current format version.
        [[nodiscard]] static Board make_new();

        friend bool operator==(const Board&, const Board&) = default;
    };

}  // namespace kicad
