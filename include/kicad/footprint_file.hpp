// Data model of the KiCad footprint file (`*.kicad_mod`): one footprint record.
// The conventions of board.hpp apply.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "kicad/board/footprint.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/common.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A footprint-library item file (`*.kicad_mod`): one `footprint` record.
    ///
    /// `footprint.version` holds the version the file declared, if any
    /// (informational: the content is held version-independently, and writing
    /// always declares board::footprint_versions::current).  In a board, a footprint's own
    /// version is kept as read but not written: the board version governs it.  Members that belong to a placed
    /// footprint or a particular copy (`transform`, `placed`, `path`,
    /// `sheetname`, `sheetfile`, UUIDs, a `library:` prefix on the name, and
    /// `net`, `pinfunction` and `pintype` assignments) are read and kept, but
    /// are not written unless WriteOptions::keep_board_instance_data is set.
    class FootprintFile {
    public:
        /// A new, empty footprint named `name` at the current format version.
        explicit FootprintFile(std::string name);

        [[nodiscard]] const board::Footprint& footprint() const noexcept { return footprint_; }

        [[nodiscard]] board::Footprint& footprint() noexcept { return footprint_; }

        void set_footprint(board::Footprint value) { footprint_ = std::move(value); }

        /// Comments outside the `footprint` list.
        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailing_comments() const noexcept { return trailing_comments_; }

        [[nodiscard]] std::vector<Comment>& trailing_comments() noexcept { return trailing_comments_; }

        void set_trailing_comments(std::vector<Comment> value) { trailing_comments_ = std::move(value); }

        friend bool operator==(const FootprintFile&, const FootprintFile&) = default;

    private:
        explicit FootprintFile(detail::Blank) {}

        board::Footprint footprint_;
        std::vector<Comment> leading_comments_;
        std::vector<Comment> trailing_comments_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
