/// @file
/// Files embedded in a document (`embedded_files`): in boards, footprints,
/// schematics and library symbols.
#pragma once

#include <optional>
#include <string>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    /// What an embedded file is.
    enum class EmbeddedFileType {
        Datasheet,  ///< A datasheet.
        Font,       ///< A font.
        Model,      ///< A 3D model.
        Worksheet,  ///< A worksheet.
        Other       ///< Anything else.
    };

    /// `(file (name N) (type TYPE) [(data | CHUNK... |)] (checksum C))` in
    /// `embedded_files`.  `data` holds the base64 chunks between the literal `|`
    /// atoms; concatenated and decoded they are the compressed payload.  The
    /// checksum applies to the decoded file and is never recomputed.
    struct EmbeddedFile {
        std::string name;                                 ///< The file's name.
        EmbeddedFileType type = EmbeddedFileType::Other;  ///< What it is.
        std::optional<StringList> data;                   ///< Its content, compressed and encoded as base64, in chunks.
        std::optional<std::string> checksum;              ///< The checksum of the file itself.
        Extra extra;                                      ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const EmbeddedFile&, const EmbeddedFile&) = default;
    };

    /// A child of `embedded_files`: a typed file, or a record kept verbatim
    /// (one without a name or of an unknown type, and comments).
    using EmbeddedFileEntry = std::variant<EmbeddedFile, Comment, Unrecognized>;

}  // namespace qicad
