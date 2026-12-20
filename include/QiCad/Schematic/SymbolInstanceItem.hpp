/// @file
/// Placed symbols.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/ComponentProperties.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Property.hpp"

namespace qicad::schematic {

    /// `(mirror x)`, `(mirror y)` or `(mirror x y)`.
    struct Mirror {
        bool x = false;  ///< Whether it is mirrored in the x axis, top to bottom.
        bool y = false;  ///< Whether it is mirrored in the y axis, left to right.

        friend bool operator==(const Mirror&, const Mirror&) = default;
    };

    /// A placed pin: exactly `(pin NUMBER (uuid U) [(custom_property "KEY" "VALUE")
    /// ...] [(alternate NAME)])`.  The UUID is the placed pin's own identity
    /// (library pins have none), and the properties belong to this placed pin,
    /// not to the library pin it came from.
    struct SymbolInstancePin {
        std::string number;                    ///< The pin's number.
        std::optional<Uuid> uuid;              ///< Its UUID, if it has one.
        std::optional<std::string> alternate;  ///< The name of the alternate function it is given.
        CustomProperties customProperties;     ///< Its `custom_property` records.

        friend bool operator==(const SymbolInstancePin&, const SymbolInstancePin&) = default;
    };

    /// A symbol placed on a schematic sheet, referring to its definition
    /// (qicad::Symbol) by `lib_id`.  In current files `unit`, `body_style`, the five
    /// assembly flags and `uuid` are required, so the flags are always
    /// written; the angle must be cardinal.
    struct SymbolInstanceItem : public PositionedItem {
    public:
        /// A symbol of no definition, at `position`.
        explicit SymbolInstanceItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<std::string> libraryName;  ///< The name its definition is cached under, when that is not its library ID.
        std::string libraryId;                   ///< The library ID of its definition, `NICKNAME:NAME`.
        /// 0 selects common artwork.  A symbol read from an older format without
        /// one has 1.
        std::optional<std::int64_t> unit;
        /// 1 is normal, 2 the De Morgan alternative when present.  A symbol read
        /// from an older format without one (`convert`, before format 20250827)
        /// has 1.
        std::optional<std::int64_t> bodyStyle;
        std::optional<Mirror> mirror;         ///< Whether it is mirrored, and how.
        bool excludeFromSimulation = false;   ///< Whether it is left out of simulation.
        bool inBom = true;                    ///< Whether it is in the bill of materials.
        bool onBoard = true;                  ///< Whether it is on the board.
        bool inPositionFiles = true;          ///< Whether it is in position files.
        bool doNotPopulate = false;           ///< Whether it is left unpopulated.
        bool fieldsAutoplaced = false;        ///< Whether its fields were placed automatically.
        std::vector<Property> properties;     ///< Its fields.
        std::vector<SymbolInstancePin> pins;  ///< Its pins.
        /// The base `pin_map_override`; absent means library default.
        std::optional<PinMapOverride> pinMapOverride;
        /// Its reference and unit on each use of its sheet, for each project.
        std::vector<InstanceProject<SymbolSheetInstance>> instances;
        CustomProperties customProperties;  ///< Its `custom_property` records.

        /// The value of the field called exactly `name` on the use of its sheet
        /// whose instance path is `sheetPath` (SchematicSheet::path, which
        /// Schematic::allItems() gives with each symbol), with the overrides of
        /// `environment.variant`, as the hierarchy of `environment.schematic`
        /// shows it (Environment::forSchematic()).  Its text variables are as
        /// stored when that is not set or has no such sheet; expanding them
        /// walks the hierarchy.  None when it has no such field.
        [[nodiscard]] std::optional<std::string> field(std::string_view name, std::string_view sheetPath, const Environment& environment) const;

        /// Its reference on that use, as its footprint has it: without a unit's
        /// letter.  It is the one recorded for the use, by the project
        /// `environment.projectPath` names if it has one, else its `Reference`
        /// field; empty without either.
        [[nodiscard]] std::string reference(std::string_view sheetPath, const Environment& environment) const;

        /// What its fields, as field() gives them, say of the component: its
        /// capacitance, rated voltage, part number and so on.
        [[nodiscard]] ComponentProperties componentProperties(std::string_view sheetPath, const Environment& environment) const;

        friend bool operator==(const SymbolInstanceItem&, const SymbolInstanceItem&) = default;

    private:
        /// Fails with ErrorCode::InvalidArgument: the symbol's artwork is in its
        /// definition, which the item does not hold.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// False: the definition is required.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
