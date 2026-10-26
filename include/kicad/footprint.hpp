// A footprint, in a footprint file (`*.kicad_mod`) or on a board.  The
// conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kicad/board/footprint.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A footprint definition: the record of a footprint-library item file
    /// (`*.kicad_mod`), and the copy a board holds of each placed footprint
    /// (board::FootprintInstance, which adds the placement).
    ///
    /// `version` holds the version the file declared, if any
    /// (informational: the content is held version-independently, and writing
    /// always declares board::footprint_versions::current).  In a board, a footprint's own
    /// version is kept as read but not written: the board version governs it.
    /// Members that belong to a particular copy on a board (UUIDs of its
    /// children, a `library:` prefix on the name, and `net`, `pinfunction` and
    /// `pintype` assignments) are kept, but are not written into a footprint
    /// file unless WriteOptions::keep_board_instance_data is set.
    ///
    /// `(footprint LIB-ID MEMBER ...)`; `module` is accepted as the legacy name.
    class Footprint {
    public:
        Footprint() = default;

        /// A new, empty library footprint named `name` at the current format
        /// version.
        explicit Footprint(std::string name);

        [[nodiscard]] const std::string& lib_id() const noexcept { return lib_id_; }

        [[nodiscard]] std::string& lib_id() noexcept { return lib_id_; }

        void set_lib_id(std::string value) { lib_id_ = std::move(value); }

        [[nodiscard]] const std::optional<std::int64_t>& version() const noexcept { return version_; }

        [[nodiscard]] std::optional<std::int64_t>& version() noexcept { return version_; }

        void set_version(std::optional<std::int64_t> value) { version_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return generator_; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return generator_; }

        void set_generator(std::optional<std::string> value) { generator_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator_version() const noexcept { return generator_version_; }

        [[nodiscard]] std::optional<std::string>& generator_version() noexcept { return generator_version_; }

        void set_generator_version(std::optional<std::string> value) { generator_version_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& descr() const noexcept { return descr_; }

        [[nodiscard]] std::optional<std::string>& descr() noexcept { return descr_; }

        void set_descr(std::optional<std::string> value) { descr_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& tags() const noexcept { return tags_; }

        [[nodiscard]] std::optional<std::string>& tags() noexcept { return tags_; }

        void set_tags(std::optional<std::string> value) { tags_ = std::move(value); }

        /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
        /// read as `exclude_from_pos_files` and `exclude_from_bom`.
        [[nodiscard]] const std::optional<StringList>& attributes() const noexcept { return attributes_; }

        [[nodiscard]] std::optional<StringList>& attributes() noexcept { return attributes_; }

        void set_attributes(std::optional<StringList> value) { attributes_ = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& private_layers() const noexcept { return private_layers_; }

        [[nodiscard]] std::optional<StringList>& private_layers() noexcept { return private_layers_; }

        void set_private_layers(std::optional<StringList> value) { private_layers_ = std::move(value); }

        [[nodiscard]] const std::optional<double>& height() const noexcept { return height_; }

        [[nodiscard]] std::optional<double>& height() noexcept { return height_; }

        void set_height(std::optional<double> value) { height_ = std::move(value); }

        [[nodiscard]] const std::optional<StringList>& net_tie_pad_groups() const noexcept { return net_tie_pad_groups_; }

        [[nodiscard]] std::optional<StringList>& net_tie_pad_groups() noexcept { return net_tie_pad_groups_; }

        void set_net_tie_pad_groups(std::optional<StringList> value) { net_tie_pad_groups_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& duplicate_pad_numbers_are_jumpers() const noexcept { return duplicate_pad_numbers_are_jumpers_; }

        [[nodiscard]] std::optional<bool>& duplicate_pad_numbers_are_jumpers() noexcept { return duplicate_pad_numbers_are_jumpers_; }

        void set_duplicate_pad_numbers_are_jumpers(std::optional<bool> value) { duplicate_pad_numbers_are_jumpers_ = std::move(value); }

        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        [[nodiscard]] const std::optional<std::vector<StringList>>& jumper_pad_groups() const noexcept { return jumper_pad_groups_; }

        [[nodiscard]] std::optional<std::vector<StringList>>& jumper_pad_groups() noexcept { return jumper_pad_groups_; }

        void set_jumper_pad_groups(std::optional<std::vector<StringList>> value) { jumper_pad_groups_ = std::move(value); }

        [[nodiscard]] const std::optional<double>& solder_mask_margin() const noexcept { return solder_mask_margin_; }

        [[nodiscard]] std::optional<double>& solder_mask_margin() noexcept { return solder_mask_margin_; }

        void set_solder_mask_margin(std::optional<double> value) { solder_mask_margin_ = std::move(value); }

        [[nodiscard]] const std::optional<double>& solder_paste_margin() const noexcept { return solder_paste_margin_; }

        [[nodiscard]] std::optional<double>& solder_paste_margin() noexcept { return solder_paste_margin_; }

        void set_solder_paste_margin(std::optional<double> value) { solder_paste_margin_ = std::move(value); }

        [[nodiscard]] const std::optional<double>& solder_paste_margin_ratio() const noexcept { return solder_paste_margin_ratio_; }

        [[nodiscard]] std::optional<double>& solder_paste_margin_ratio() noexcept { return solder_paste_margin_ratio_; }

        void set_solder_paste_margin_ratio(std::optional<double> value) { solder_paste_margin_ratio_ = std::move(value); }

        [[nodiscard]] const std::optional<double>& clearance() const noexcept { return clearance_; }

        [[nodiscard]] std::optional<double>& clearance() noexcept { return clearance_; }

        void set_clearance(std::optional<double> value) { clearance_ = std::move(value); }

        /// As for board::Pad::zone_connect.
        [[nodiscard]] const std::optional<std::int64_t>& zone_connect() const noexcept { return zone_connect_; }

        [[nodiscard]] std::optional<std::int64_t>& zone_connect() noexcept { return zone_connect_; }

        void set_zone_connect(std::optional<std::int64_t> value) { zone_connect_ = std::move(value); }

        /// `(component_classes (class NAME) ...)`
        [[nodiscard]] const std::optional<StringList>& component_classes() const noexcept { return component_classes_; }

        [[nodiscard]] std::optional<StringList>& component_classes() noexcept { return component_classes_; }

        void set_component_classes(std::optional<StringList> value) { component_classes_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embedded_fonts() const noexcept { return embedded_fonts_; }

        [[nodiscard]] std::optional<bool>& embedded_fonts() noexcept { return embedded_fonts_; }

        void set_embedded_fonts(std::optional<bool> value) { embedded_fonts_ = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() const noexcept { return embedded_files_; }

        [[nodiscard]] std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() noexcept { return embedded_files_; }

        void set_embedded_files(std::optional<std::vector<EmbeddedFileEntry>> value) { embedded_files_ = std::move(value); }

        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        [[nodiscard]] const std::optional<StringList>& stackup() const noexcept { return stackup_; }

        [[nodiscard]] std::optional<StringList>& stackup() noexcept { return stackup_; }

        void set_stackup(std::optional<StringList> value) { stackup_ = std::move(value); }

        /// `(units (unit ...) ...)`
        [[nodiscard]] const std::optional<std::vector<board::FootprintUnit>>& units() const noexcept { return units_; }

        [[nodiscard]] std::optional<std::vector<board::FootprintUnit>>& units() noexcept { return units_; }

        void set_units(std::optional<std::vector<board::FootprintUnit>> value) { units_ = std::move(value); }

        [[nodiscard]] const CustomProperties& custom_properties() const noexcept { return custom_properties_; }

        [[nodiscard]] CustomProperties& custom_properties() noexcept { return custom_properties_; }

        void set_custom_properties(CustomProperties value) { custom_properties_ = std::move(value); }

        [[nodiscard]] const std::vector<board::FootprintItem>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<board::FootprintItem>& items() noexcept { return items_; }

        void set_items(std::vector<board::FootprintItem> value) { items_ = std::move(value); }

        /// Comments outside the `footprint` list of a footprint file.  Not
        /// written in a board.
        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailing_comments() const noexcept { return trailing_comments_; }

        [[nodiscard]] std::vector<Comment>& trailing_comments() noexcept { return trailing_comments_; }

        void set_trailing_comments(std::vector<Comment> value) { trailing_comments_ = std::move(value); }

        friend bool operator==(const Footprint&, const Footprint&) = default;

    private:
        explicit Footprint(detail::Blank) {}

        std::string lib_id_;
        std::optional<std::int64_t> version_;
        std::optional<std::string> generator_;
        std::optional<std::string> generator_version_;
        std::optional<std::string> descr_;
        std::optional<std::string> tags_;
        std::optional<StringList> attributes_;
        std::optional<StringList> private_layers_;
        std::optional<double> height_;
        std::optional<StringList> net_tie_pad_groups_;
        std::optional<bool> duplicate_pad_numbers_are_jumpers_;
        std::optional<std::vector<StringList>> jumper_pad_groups_;
        std::optional<double> solder_mask_margin_;
        std::optional<double> solder_paste_margin_;
        std::optional<double> solder_paste_margin_ratio_;
        std::optional<double> clearance_;
        std::optional<std::int64_t> zone_connect_;
        std::optional<StringList> component_classes_;
        std::optional<bool> embedded_fonts_;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files_;
        std::optional<StringList> stackup_;
        std::optional<std::vector<board::FootprintUnit>> units_;
        CustomProperties custom_properties_;
        std::vector<board::FootprintItem> items_;
        std::vector<Comment> leading_comments_;
        std::vector<Comment> trailing_comments_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
