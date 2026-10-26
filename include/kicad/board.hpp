// Data model of the KiCad board file (`*.kicad_pcb`).
//
// Conventions:
//  * Typed members are bound for the forms the format specification gives a
//    concrete layout for.  Everything else is kept as generic S-expression
//    nodes, so a read/write cycle does not lose data:
//      - `Board::items` and `Footprint::items` keep every child in its
//        original order; children this library does not type are kept as
//        `sexpr::Node`s in place.
//      - Other objects keep unrecognised children (and comments) in `extra`,
//        in their original relative order; they are written after the typed
//        members.
//  * Lengths are millimetres, angles degrees.  Booleans are written in the
//    normalized `(name yes)` / `(name no)` form; legacy presence-only forms
//    are accepted on read where the specification allows them.
//  * Boards are always written in the current format (pcb_versions::current).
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
#include <variant>
#include <vector>

#include "kicad/board/board_metadata.hpp"
#include "kicad/board/footprint.hpp"
#include "kicad/board/footprint_text.hpp"
#include "kicad/board/footprint_variant.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/layers.hpp"
#include "kicad/board/model_3d.hpp"
#include "kicad/board/nets.hpp"
#include "kicad/board/pad.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// A top-level object: typed, or kept verbatim (board text, dimensions,
    /// tables, images, targets, constraints, generated objects, variants, net
    /// chains, embedded resources, comments, ...).
    using BoardItem = std::variant<Footprint, Graphic, Segment, TrackArc, Via, Zone, Group, ReferencePoint, sexpr::Node>;

    /// A `.kicad_pcb` document.
    struct Board {
        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// pcb_versions::current).
        std::int64_t version = pcb_versions::current;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<GeneralSettings> general;
        std::optional<Paper> paper;
        std::optional<TitleBlock> title_block;
        std::optional<std::vector<LayerDefinition>> layers;
        std::optional<sexpr::List> setup;  ///< Fabrication settings and stackup, kept verbatim.
        std::vector<BoardProperty> properties;
        std::vector<NetDefinition> nets;  ///< Codes must be unique.
        std::vector<BoardItem> items;
        /// Comments outside the `kicad_pcb` list.
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty board at the current format version.
        [[nodiscard]] static Board make_new();

        friend bool operator==(const Board&, const Board&) = default;
    };

}  // namespace kicad
