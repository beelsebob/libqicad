// Data model of the KiCad footprint file (`*.kicad_mod`): one footprint record.
// The conventions of board.hpp apply.
#pragma once

#include <string>
#include <vector>

#include "kicad/board/footprint.hpp"
#include "kicad/board/versions.hpp"
#include "kicad/sexpr.hpp"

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
    struct FootprintFile {
        board::Footprint footprint;
        /// Comments outside the `footprint` list.
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty footprint named `name` at the current format version.
        [[nodiscard]] static FootprintFile make_new(std::string name);

        friend bool operator==(const FootprintFile&, const FootprintFile&) = default;
    };

}  // namespace kicad
