// Files embedded in a document (`embedded_files`): in boards, footprints,
// schematics and library symbols.
#pragma once

#include <optional>
#include <string>
#include <variant>

#include "kicad/Unrecognized.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad {

    enum class EmbeddedFileType {
        Datasheet,
        Font,
        Model,
        Worksheet,
        Other
    };

    /// `(file (name N) (type TYPE) [(data | CHUNK... |)] (checksum C))` in
    /// `embedded_files`.  `data` holds the base64 chunks between the literal `|`
    /// atoms; concatenated and decoded they are the compressed payload.  The
    /// checksum applies to the decoded file and is never recomputed.
    struct EmbeddedFile {
        std::string name;
        EmbeddedFileType type = EmbeddedFileType::Other;
        std::optional<StringList> data;
        std::optional<std::string> checksum;
        Extra extra;

        friend bool operator==(const EmbeddedFile&, const EmbeddedFile&) = default;
    };

    /// A child of `embedded_files`: a typed file, or a record kept verbatim
    /// (one without a name or of an unknown type, and comments).
    using EmbeddedFileEntry = std::variant<EmbeddedFile, Comment, Unrecognized>;

}  // namespace kicad
