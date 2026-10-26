// Value types shared by KiCad's S-expression formats (boards and
// schematics): points, placement, colours, strokes, text effects, paper and
// title blocks, and groups.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// Children of a typed form that this library does not interpret (and
    /// comments), kept verbatim in their original relative order.
    using Extra = std::vector<sexpr::Node>;

    // ---------------------------------------------------------------------------
    // Shared value types
    // ---------------------------------------------------------------------------

    struct Point {
        double x = 0.0;
        double y = 0.0;

        friend bool operator==(const Point&, const Point&) = default;
    };

    /// `(at X Y [ANGLE])`
    struct Placement {
        double x = 0.0;
        double y = 0.0;
        std::optional<double> angle;

        friend bool operator==(const Placement&, const Placement&) = default;
    };

    /// `(size WIDTH HEIGHT)`
    struct Size {
        double width = 0.0;
        double height = 0.0;

        friend bool operator==(const Size&, const Size&) = default;
    };

    /// `(color R G B A)`: integer red, green, blue and decimal alpha.
    struct Color {
        std::int64_t r = 0;
        std::int64_t g = 0;
        std::int64_t b = 0;
        double a = 0.0;

        friend bool operator==(const Color&, const Color&) = default;
    };

    /// An element of a `pts` list: an `xy` point, or another outline record (or
    /// comment) kept verbatim.
    using PathElement = std::variant<Point, sexpr::Node>;

    enum class StrokeType {
        Solid,
        Dash,
        Dot,
        DashDot,
        DashDotDot,
        Default
    };

    /// `(stroke (width W) (type STYLE) [(color R G B A)])`
    struct Stroke {
        std::optional<double> width;
        std::optional<StrokeType> type;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const Stroke&, const Stroke&) = default;
    };

    struct Font {
        std::optional<double> height;  ///< `size` first value
        std::optional<double> width;   ///< `size` second value
        std::optional<std::string> face;
        std::optional<double> line_spacing;
        std::optional<double> thickness;
        std::optional<bool> bold;
        std::optional<bool> italic;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const Font&, const Font&) = default;
    };

    enum class HorizontalJustify {
        Center,
        Left,
        Right
    };
    enum class VerticalJustify {
        Center,
        Top,
        Bottom
    };

    /// `(justify ...)`: an omitted axis is centered.
    struct Justify {
        HorizontalJustify horizontal = HorizontalJustify::Center;
        VerticalJustify vertical = VerticalJustify::Center;
        bool mirror = false;

        friend bool operator==(const Justify&, const Justify&) = default;
    };

    /// `(effects (font ...) [(justify ...)] [(hide yes|no)] [(href URL)] ...)`.
    /// Other members are kept in `extra`.
    struct Effects {
        Font font;
        std::optional<Justify> justify;
        /// `(hide yes|no)`: hides graphic text.  Typed for schematics and symbol
        /// libraries (fields use their sibling `hide`); on boards `hide` is not
        /// an effects member.
        std::optional<bool> hide;
        /// `(href URL)`: typed for schematics and symbol libraries, whose
        /// specifications give the layout (kept in `extra` on boards).
        std::optional<std::string> hyperlink;
        Extra extra;

        friend bool operator==(const Effects&, const Effects&) = default;
    };

    /// `(custom_property NAME VALUE)`: a small metadata pair.
    struct CustomProperty {
        std::string name;
        std::string value;

        friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
    };

    using CustomProperties = std::vector<CustomProperty>;

    /// `(group NAME [locked] (uuid UUID) ... (members UUID ...))`
    struct Group {
        std::string name;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<std::string> lib_id;
        UuidList members;  ///< Object UUIDs; unresolved references are allowed.
        Extra extra;       ///< Custom properties and other members.

        friend bool operator==(const Group&, const Group&) = default;
    };

    /// `(paper NAME [portrait])` or `(paper User WIDTH HEIGHT [portrait])`;
    /// `page` is accepted as the legacy name.
    struct Paper {
        std::string name;  ///< e.g. "A4", or "User" with width and height.
        std::optional<double> width;
        std::optional<double> height;
        bool portrait = false;

        friend bool operator==(const Paper&, const Paper&) = default;
    };

    struct TitleBlock {
        std::optional<std::string> title;
        std::optional<std::string> date;
        std::optional<std::string> rev;
        std::optional<std::string> company;
        std::map<std::int64_t, std::string> comments;  ///< Index 1..9 -> text.
        Extra extra;

        friend bool operator==(const TitleBlock&, const TitleBlock&) = default;
    };

}  // namespace kicad
