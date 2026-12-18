// Dimensions on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"

namespace qicad::board {

    enum class DimensionType {
        Aligned,
        Orthogonal,
        Leader,
        Center,
        Radial,
    };

    /// `(format (prefix S) (suffix S) (units N) (units_format N) (precision N)
    /// [(override_value S)] [(suppress_zeroes B)])`: how the measured value is
    /// shown.  The numeric codes are kept as written: units 0 inches, 1 mils,
    /// 2 millimetres, 3 automatic; units_format 0 no suffix, 1 bare suffix,
    /// 2 suffix in parentheses.
    struct DimensionFormat {
        std::optional<std::string> prefix;
        std::optional<std::string> suffix;
        std::optional<std::int64_t> units;
        std::optional<std::int64_t> unitsFormat;
        std::optional<std::int64_t> precision;
        std::optional<std::string> overrideValue;
        std::optional<bool> suppressZeroes;
        Extra extra;

        friend bool operator==(const DimensionFormat&, const DimensionFormat&) = default;
    };

    enum class ArrowDirection {
        Inward,
        Outward,
    };

    /// `(style (thickness T) (arrow_length L) (text_position_mode N) ...)`: how
    /// the dimension is drawn.  text_position_mode 0 is outside, 1 inline,
    /// 2 manual; text_frame 0 none, 1 rectangle, 2 circle, 3 rounded rectangle.
    struct DimensionStyle {
        std::optional<double> thickness;
        std::optional<double> arrowLength;
        std::optional<std::int64_t> textPositionMode;
        std::optional<ArrowDirection> arrowDirection;
        std::optional<double> extensionHeight;
        std::optional<std::int64_t> textFrame;
        std::optional<double> extensionOffset;
        std::optional<bool> keepTextAligned;
        Extra extra;

        friend bool operator==(const DimensionStyle&, const DimensionStyle&) = default;
    };

    /// `(dimension (type TYPE) (layer L) (uuid U) (pts (xy X Y)...) ...)`.  A
    /// dimension in the format before typed dimensions (a measured value as its
    /// first argument) is kept as an Unrecognized form.
    struct DimensionItem : qicad::Item, ParentedItem {
        DimensionType type = DimensionType::Aligned;
        bool locked = false;
        std::string layer;
        std::optional<Uuid> uuid = std::nullopt;
        /// The measured points: start and end (aligned and orthogonal), centre
        /// and a point on the circle (radial, center), or the leader's points.
        std::vector<PathElement> points;
        std::optional<double> height;
        std::optional<std::int64_t> orientation;  ///< Orthogonal: 0 horizontal, 1 vertical.
        std::optional<double> leaderLength;       ///< Radial.
        std::optional<TextItem> text;             ///< `(gr_text ...)`
        std::optional<DimensionFormat> format;
        std::optional<DimensionStyle> style;

        /// The smallest axis-aligned box containing the measured points and,
        /// when the dimension has one, its text.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the bounding box.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        /// A copy in board coordinates with no parent(), its points
        /// moved and its text moved and scaled by the rules of
        /// Board::copperShapes().  An orthogonal dimension in an unscaled
        /// footprint keeps its direction: turned by quarter turns its
        /// `orientation` changes, and turned otherwise it becomes an aligned one
        /// between the first point and the second's place along it.  (A scaled
        /// footprint's is drawn along the board's axes, so keeps its
        /// `orientation`.)  Text placed by the construction reads upright on
        /// the board, so may lie on the other side from where a turned
        /// footprint shows it.
        [[nodiscard]] DimensionItem toBoardSpace() const;

        friend bool operator==(const DimensionItem&, const DimensionItem&) = default;
    };

}  // namespace qicad::board
