// qicad: assembly profiles, the per-vendor layouts of the bill of materials
// and placement file a board's assembly is ordered with (Board::exportBom,
// Board::exportPlacement), as docs/Assembly Profile Format.md defines them.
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
        std::string header;
        /// A value the export computes: `designator`, `x`, `y`, `rotation`,
        /// `side` and `mountType` in a placement file; `designators`,
        /// `quantity`, `lineNumber` and `mountType` in a BoM.
        std::optional<std::string> field{};
        /// Footprint text, the first candidate that expands to something with
        /// every variable resolved.
        std::vector<std::string> text{};
        /// What `text` gives when no candidate does.
        std::string fallback{};
        std::optional<std::string> literal{};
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
        std::optional<std::string> bottomName{};
        char delimiter = ',';
        bool header = true;

        friend bool operator==(const AssemblyFile&, const AssemblyFile&) = default;
    };

    /// Which footprints an assembly file lists, by mount type and fitting.
    struct AssemblyInclude {
        bool smd = true;
        bool tht = false;
        bool other = false;
        bool dnp = false;

        friend bool operator==(const AssemblyInclude&, const AssemblyInclude&) = default;
    };

    /// How a vendor wants the placement (pick-and-place) file.
    struct PlacementProfile {
        enum class Unit {
            Millimetres,
            Mils,
            Inches
        };
        enum class Origin {
            Absolute,
            Drill,
            Grid,
            BoardLowerLeft
        };
        enum class BottomRotation {
            AsTop,
            Negated
        };

        AssemblyFile file;
        Unit unit = Unit::Millimetres;
        int decimals = 4;
        bool unitSuffix = false;
        Origin origin = Origin::Drill;
        AssemblyInclude include{};
        std::string top = "Top";
        std::string bottom = "Bottom";
        double rotationMin = 0.0;
        int rotationDecimals = 2;
        BottomRotation bottomRotation = BottomRotation::AsTop;
        /// The footprint fields that may hold the vendor's rotation
        /// correction, in degrees anticlockwise in the footprint's own frame.
        std::vector<std::string> offsetFields{};
        std::vector<AssemblyColumn> columns;

        friend bool operator==(const PlacementProfile&, const PlacementProfile&) = default;
    };

    /// How a vendor wants the bill of materials.
    struct BomProfile {
        AssemblyFile file;
        AssemblyInclude include{.smd = true, .tht = true};
        std::string separator = ",";
        /// The most references one row lists; none for no limit.
        std::optional<std::size_t> maxPerRow{};
        std::vector<AssemblyColumn> columns;

        friend bool operator==(const BomProfile&, const BomProfile&) = default;
    };

    /// A vendor's assembly profile (docs/Assembly Profile Format.md).
    struct AssemblyProfile {
        std::string vendor;
        std::vector<std::string> notes{};
        std::vector<std::string> sources{};
        /// None when the vendor takes no such file.
        std::optional<PlacementProfile> placement{};
        std::optional<BomProfile> bom{};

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
