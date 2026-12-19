/// @file
/// qicad: assembly profiles, the per-vendor layouts of the bill of materials
/// and placement file a board's assembly is ordered with (Board::exportBom,
/// Board::exportPlacement), as docs/Assembly Profile Format.md defines them.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::board {

    /// One column of an assembly file: its header and where its values come
    /// from (exactly one of `field`, `text` and `literal`).
    struct AssemblyColumn {
        std::string header;  ///< The text at its head.
        /// A value the export computes: `designator`, `x`, `y`, `rotation`,
        /// `side` and `mountType` in a placement file; `designators`,
        /// `quantity`, `lineNumber` and `mountType` in a BoM.
        std::optional<std::string> field{};
        /// Footprint text, the first candidate that expands to something with
        /// every variable resolved.
        std::vector<std::string> text{};
        /// What `text` gives when no candidate does.
        std::string fallback{};
        std::optional<std::string> literal{};  ///< The same text on every row.
        /// Values written as others.
        std::map<std::string, std::string> map{};

        friend bool operator==(const AssemblyColumn&, const AssemblyColumn&) = default;
    };

    /// What an assembly file is called and how its lines are laid out.
    struct AssemblyFile {
        /// The file name, `${BASENAME}` the export's base name.  In a
        /// placement file, `bottomName` set puts the bottom's parts in a file
        /// of their own, `name` then being the top's.
        std::string name;
        std::optional<std::string> bottomName{};  ///< The file for the bottom's parts, when they have one of their own.
        char delimiter = ',';                     ///< What separates the columns.
        bool header = true;                       ///< Whether the first line names the columns.

        friend bool operator==(const AssemblyFile&, const AssemblyFile&) = default;
    };

    /// Which footprints an assembly file lists, by mount type and fitting.
    struct AssemblyInclude {
        bool smd = true;     ///< Whether surface-mount footprints are listed.
        bool tht = false;    ///< Whether through-hole footprints are listed.
        bool other = false;  ///< Whether footprints of neither kind are listed.
        bool dnp = false;    ///< Whether footprints marked do not populate are listed.

        friend bool operator==(const AssemblyInclude&, const AssemblyInclude&) = default;
    };

    /// How a vendor wants the placement (pick-and-place) file.
    struct PlacementProfile {
        /// The unit positions are in.
        enum class Unit {
            Millimetres,  ///< Millimetres.
            Mils,         ///< Thousandths of an inch.
            Inches        ///< Inches.
        };
        /// Where positions are measured from.
        enum class Origin {
            Absolute,       ///< From the board file's own origin.
            Drill,          ///< From the drill/place origin.
            Grid,           ///< From the grid origin.
            BoardLowerLeft  ///< From the lower left corner of the board.
        };
        /// How the rotation of a part on the bottom is given.
        enum class BottomRotation {
            AsTop,   ///< As the board has it, the same way as on the top.
            Negated  ///< The other way round.
        };

        AssemblyFile file;                                      ///< Its file's name and layout.
        Unit unit = Unit::Millimetres;                          ///< The unit of its positions.
        int decimals = 4;                                       ///< How many decimals a position has.
        bool unitSuffix = false;                                ///< Whether the unit is written after each position.
        Origin origin = Origin::Drill;                          ///< Where its positions are measured from.
        AssemblyInclude include{};                              ///< The footprints it lists.
        std::string top = "Top";                                ///< What its `side` column calls the top.
        std::string bottom = "Bottom";                          ///< What its `side` column calls the bottom.
        double rotationMin = 0.0;                               ///< Where the range of rotations starts, in degrees: each is given from this up to a turn more.
        int rotationDecimals = 2;                               ///< How many decimals a rotation has.
        BottomRotation bottomRotation = BottomRotation::AsTop;  ///< How rotations on the bottom are given.
        /// The footprint fields that may hold the vendor's rotation
        /// correction, in degrees anticlockwise in the footprint's own frame.
        std::vector<std::string> offsetFields{};
        std::vector<AssemblyColumn> columns;  ///< Its columns, from left to right.

        friend bool operator==(const PlacementProfile&, const PlacementProfile&) = default;
    };

    /// How a vendor wants the bill of materials.
    struct BomProfile {
        AssemblyFile file;                                  ///< Its file's name and layout.
        AssemblyInclude include{.smd = true, .tht = true};  ///< The footprints it lists.
        std::string separator = ",";                        ///< What separates the references in a row.
        /// The most references one row lists; none for no limit.
        std::optional<std::size_t> maxPerRow{};
        std::vector<AssemblyColumn> columns;  ///< Its columns, from left to right.

        friend bool operator==(const BomProfile&, const BomProfile&) = default;
    };

    /// A vendor's assembly profile (docs/Assembly Profile Format.md).
    struct AssemblyProfile {
        std::string vendor;                  ///< The vendor's name.
        std::vector<std::string> notes{};    ///< Remarks for whoever uses it.
        std::vector<std::string> sources{};  ///< Where the vendor's requirements were taken from.
        /// None when the vendor takes no such file.
        std::optional<PlacementProfile> placement{};
        std::optional<BomProfile> bom{};  ///< The bill of materials.  None when the vendor takes no such file.

        friend bool operator==(const AssemblyProfile&, const AssemblyProfile&) = default;

        /// The profile `text` holds.  Fails with ErrorCode::InvalidJson when
        /// it is not JSON, ErrorCode::UnsupportedVersion for a
        /// `formatVersion` other than 1, and ErrorCode::TypeMismatch,
        /// MissingRequiredField, OutOfRange or InvalidValue (naming the
        /// member) when it is not a profile.
        [[nodiscard]] static Result<AssemblyProfile> parse(std::string_view text);
        /// The profile in the file at `path`; as parse(), and
        /// ErrorCode::IoError when it cannot be read.
        [[nodiscard]] static Result<AssemblyProfile> read(const std::filesystem::path& path);
        /// The profile called `name` (its file name less `.json`), looked for
        /// in each directory of `QICAD_ASSEMBLY_PROFILES` and then the
        /// installed directory (see directories()); as read(), and
        /// ErrorCode::IoError when none has it.
        [[nodiscard]] static Result<AssemblyProfile> named(std::string_view name);
        /// The directories named profiles are looked for in, in order.
        [[nodiscard]] static std::vector<std::filesystem::path> directories();
        /// The names of the profiles there, sorted, each once.
        [[nodiscard]] static std::vector<std::string> names();
    };

}  // namespace qicad::board
