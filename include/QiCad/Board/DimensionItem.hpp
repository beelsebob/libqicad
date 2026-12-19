/// @file
/// Dimensions on boards and in footprints.  The conventions of Board.hpp apply.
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

    /// How a dimension measures.
    enum class DimensionType {
        Aligned,     ///< The distance between two points, along the line between them.
        Orthogonal,  ///< The distance between two points, across or up and down.
        Leader,      ///< A note with a line to what it is about.
        Center,      ///< The mark of a centre.
        Radial,      ///< A radius.
    };

    /// `(format (prefix S) (suffix S) (units N) (units_format N) (precision N)
    /// [(override_value S)] [(suppress_zeroes B)])`: how the measured value is
    /// shown.  The numeric codes are kept as written: units 0 inches, 1 mils,
    /// 2 millimetres, 3 automatic; units_format 0 no suffix, 1 bare suffix,
    /// 2 suffix in parentheses.
    struct DimensionFormat {
        std::optional<std::string> prefix;         ///< The text before the value.
        std::optional<std::string> suffix;         ///< The text after the value.
        std::optional<std::int64_t> units;         ///< The code of the unit it is shown in.
        std::optional<std::int64_t> unitsFormat;   ///< The code of how the unit is written after it.
        std::optional<std::int64_t> precision;     ///< The code of how many decimals it has.
        std::optional<std::string> overrideValue;  ///< Text shown in place of the measured value.
        std::optional<bool> suppressZeroes;        ///< Whether zeroes that end the decimals are left out.
        Extra extra;                               ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const DimensionFormat&, const DimensionFormat&) = default;
    };

    /// Which way a dimension's arrows point.
    enum class ArrowDirection {
        Inward,   ///< Toward each other.
        Outward,  ///< Away from each other.
    };

    /// `(style (thickness T) (arrow_length L) (text_position_mode N) ...)`: how
    /// the dimension is drawn.  text_position_mode 0 is outside, 1 inline,
    /// 2 manual; text_frame 0 none, 1 rectangle, 2 circle, 3 rounded rectangle.
    struct DimensionStyle {
        std::optional<double> thickness;               ///< The width of its lines.
        std::optional<double> arrowLength;             ///< The length of its arrows.
        std::optional<std::int64_t> textPositionMode;  ///< The code of where the text is.
        std::optional<ArrowDirection> arrowDirection;  ///< Which way its arrows point.
        std::optional<double> extensionHeight;         ///< How far the extension lines go past the crossbar.
        std::optional<std::int64_t> textFrame;         ///< The code of the frame around the text.
        std::optional<double> extensionOffset;         ///< The gap between a measured point and its extension line.
        std::optional<bool> keepTextAligned;           ///< Whether the text is turned to lie along the crossbar.
        Extra extra;                                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const DimensionStyle&, const DimensionStyle&) = default;
    };

    /// `(dimension (type TYPE) (layer L) (uuid U) (pts (xy X Y)...) ...)`.  A
    /// dimension in the format before typed dimensions (a measured value as its
    /// first argument) is kept as an Unrecognized form.
    struct DimensionItem : qicad::Item, ParentedItem {
        DimensionType type = DimensionType::Aligned;  ///< How it measures.
        bool locked = false;                          ///< Whether it is locked.
        std::string layer;                            ///< The layer it is drawn on.
        std::optional<Uuid> uuid = std::nullopt;      ///< Its UUID, if it has one.
        /// The measured points: start and end (aligned and orthogonal), centre
        /// and a point on the circle (radial, center), or the leader's points.
        std::vector<PathElement> points;
        std::optional<double> height;             ///< How far the crossbar is from the measured points, for an aligned or orthogonal dimension.
        std::optional<std::int64_t> orientation;  ///< Orthogonal: 0 horizontal, 1 vertical.
        std::optional<double> leaderLength;       ///< Radial.
        std::optional<TextItem> text;             ///< `(gr_text ...)`
        std::optional<DimensionFormat> format;    ///< How the measured value is shown.
        std::optional<DimensionStyle> style;      ///< How it is drawn.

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
