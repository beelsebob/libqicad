// Placed symbols.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Property.hpp"

namespace qicad::schematic {

    /// `(mirror x)`, `(mirror y)` or `(mirror x y)`.
    struct Mirror {
        bool x = false;
        bool y = false;

        friend bool operator==(const Mirror&, const Mirror&) = default;
    };

    /// A placed pin: exactly `(pin NUMBER (uuid U) [(alternate NAME)])`.  The
    /// UUID is the placed pin's own identity (library pins have none).
    struct SymbolInstancePin {
        std::string number;
        std::optional<Uuid> uuid;
        std::optional<std::string> alternate;

        friend bool operator==(const SymbolInstancePin&, const SymbolInstancePin&) = default;
    };

    /// A symbol placed on a schematic sheet, referring to its definition
    /// (qicad::Symbol) by `lib_id`.  In current files `unit`, `body_style`, the five
    /// assembly flags and `uuid` are required, so the flags are always
    /// written; the angle must be cardinal.
    struct SymbolInstanceItem : public PositionedItem {
    public:
        explicit SymbolInstanceItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<std::string> libraryName;
        std::string libraryId;
        /// 0 selects common artwork.  A symbol read from an older format without
        /// one has 1.
        std::optional<std::int64_t> unit;
        /// 1 is normal, 2 the De Morgan alternative when present.  A symbol read
        /// from an older format without one (`convert`, before format 20250827)
        /// has 1.
        std::optional<std::int64_t> bodyStyle;
        std::optional<Mirror> mirror;
        bool excludeFromSimulation = false;
        bool inBom = true;
        bool onBoard = true;
        bool inPositionFiles = true;
        bool doNotPopulate = false;
        bool fieldsAutoplaced = false;
        std::vector<Property> properties;
        std::vector<SymbolInstancePin> pins;
        /// The base `pin_map_override`; absent means library default.
        std::optional<PinMapOverride> pinMapOverride;
        std::vector<InstanceProject<SymbolSheetInstance>> instances;
        CustomProperties customProperties;

        friend bool operator==(const SymbolInstanceItem&, const SymbolInstanceItem&) = default;

    private:
        /// Fails with ErrorCode::InvalidArgument: the symbol's artwork is in its
        /// definition, which the item does not hold.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// False: the definition is required.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
