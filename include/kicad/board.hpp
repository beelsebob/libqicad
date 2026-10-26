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
//    placement recorded in board::FootprintInstance::unresolved_frame.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kicad/board/board_metadata.hpp"
#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint.hpp"
#include "kicad/board/footprint_instance.hpp"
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
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A `.kicad_pcb` document.
    class Board {
    public:
        /// A new, empty board at the current format version.
        Board();

        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// board::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return generator_; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return generator_; }

        void set_generator(std::optional<std::string> value) { generator_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator_version() const noexcept { return generator_version_; }

        [[nodiscard]] std::optional<std::string>& generator_version() noexcept { return generator_version_; }

        void set_generator_version(std::optional<std::string> value) { generator_version_ = std::move(value); }

        [[nodiscard]] const std::optional<board::GeneralSettings>& general() const noexcept { return general_; }

        [[nodiscard]] std::optional<board::GeneralSettings>& general() noexcept { return general_; }

        void set_general(std::optional<board::GeneralSettings> value) { general_ = std::move(value); }

        [[nodiscard]] const std::optional<Paper>& paper() const noexcept { return paper_; }

        [[nodiscard]] std::optional<Paper>& paper() noexcept { return paper_; }

        void set_paper(std::optional<Paper> value) { paper_ = std::move(value); }

        [[nodiscard]] const std::optional<TitleBlock>& title_block() const noexcept { return title_block_; }

        [[nodiscard]] std::optional<TitleBlock>& title_block() noexcept { return title_block_; }

        void set_title_block(std::optional<TitleBlock> value) { title_block_ = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<board::LayerDefinition>>& layers() const noexcept { return layers_; }

        [[nodiscard]] std::optional<std::vector<board::LayerDefinition>>& layers() noexcept { return layers_; }

        void set_layers(std::optional<std::vector<board::LayerDefinition>> value) { layers_ = std::move(value); }

        [[nodiscard]] const std::optional<board::Setup>& setup() const noexcept { return setup_; }

        [[nodiscard]] std::optional<board::Setup>& setup() noexcept { return setup_; }

        void set_setup(std::optional<board::Setup> value) { setup_ = std::move(value); }

        [[nodiscard]] const std::vector<board::Property>& properties() const noexcept { return properties_; }

        [[nodiscard]] std::vector<board::Property>& properties() noexcept { return properties_; }

        void set_properties(std::vector<board::Property> value) { properties_ = std::move(value); }

        /// Codes must be unique.
        [[nodiscard]] const std::vector<board::NetDefinition>& nets() const noexcept { return nets_; }

        [[nodiscard]] std::vector<board::NetDefinition>& nets() noexcept { return nets_; }

        void set_nets(std::vector<board::NetDefinition> value) { nets_ = std::move(value); }

        [[nodiscard]] const std::vector<board::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<board::Item>& items() noexcept { return items_; }

        void set_items(std::vector<board::Item> value) { items_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embedded_fonts() const noexcept { return embedded_fonts_; }

        [[nodiscard]] std::optional<bool>& embedded_fonts() noexcept { return embedded_fonts_; }

        void set_embedded_fonts(std::optional<bool> value) { embedded_fonts_ = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() const noexcept { return embedded_files_; }

        [[nodiscard]] std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() noexcept { return embedded_files_; }

        void set_embedded_files(std::optional<std::vector<EmbeddedFileEntry>> value) { embedded_files_ = std::move(value); }

        /// Comments outside the `kicad_pcb` list.
        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailing_comments() const noexcept { return trailing_comments_; }

        [[nodiscard]] std::vector<Comment>& trailing_comments() noexcept { return trailing_comments_; }

        void set_trailing_comments(std::vector<Comment> value) { trailing_comments_ = std::move(value); }

        friend bool operator==(const Board&, const Board&) = default;

    private:
        explicit Board(detail::Blank) {}

        std::int64_t version_ = board::versions::current;
        std::optional<std::string> generator_;
        std::optional<std::string> generator_version_;
        std::optional<board::GeneralSettings> general_;
        std::optional<Paper> paper_;
        std::optional<TitleBlock> title_block_;
        std::optional<std::vector<board::LayerDefinition>> layers_;
        std::optional<board::Setup> setup_;
        std::vector<board::Property> properties_;
        std::vector<board::NetDefinition> nets_;
        std::vector<board::Item> items_;
        std::optional<bool> embedded_fonts_;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files_;
        std::vector<Comment> leading_comments_;
        std::vector<Comment> trailing_comments_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
