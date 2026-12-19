/// @file
/// qicad: a writer of Gerber (RS-274X) images, with X2 attributes, as the
/// Ucamco Gerber Layer Format Specification defines them.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::gerber {

    /// An attribute: its name (with its leading full stop for a standard
    /// one, as `.FileFunction`) and its values.
    struct Attribute {
        std::string name;                   ///< The attribute's name, such as `.AperFunction`.
        std::vector<std::string> values{};  ///< Its values, in order.

        friend auto operator<=>(const Attribute&, const Attribute&) = default;
    };

    /// Any number of attributes, in order.
    using Attributes = std::vector<Attribute>;

    /// A standard aperture: a circle (`size.x()` its diameter), a rectangle
    /// or an obround (a rectangle with round ends on its shorter sides), each
    /// with its sides along the axes and no hole.
    struct Aperture {
        /// The standard shapes.
        enum class Shape {
            Circle,     ///< A circle (C).
            Rectangle,  ///< A rectangle (R).
            Obround     ///< A rectangle with round ends (O).
        };

        Shape shape = Shape::Circle;  ///< Which shape it is.
        Vector2d size{};              ///< Its width and height, in mm.
        /// The aperture attributes (TA) it is defined with.
        Attributes attributes{};

        friend bool operator==(const Aperture&, const Aperture&) = default;
    };

    /// Whether objects darken the image or clear it (LPD, LPC).
    enum class Polarity {
        Dark,  ///< Objects darken the image (LPD).
        Clear  ///< Objects clear it (LPC).
    };

    /// A Gerber image, built an object at a time and written by finish().
    ///
    /// Coordinates are millimetres in the Gerber plane, y upward; arcs turning
    /// from the x axis toward the y axis (a positive sweep) are drawn
    /// counterclockwise (G03).  Every coordinate is absolute and written in
    /// the format `integerDigits`.`decimals`, leading zeros omitted (FSLA),
    /// rounded to the nearest unit of the last decimal.
    ///
    /// Attributes follow the specification's dictionaries: a file attribute
    /// (TF) is written when given, before the first object; an aperture's
    /// attributes are set (TA) before its definition and a region's before its
    /// G36, and object attributes (TO) before each object, each written only
    /// when it changes, deleted (TD) when it no longer holds.  With `x2` off,
    /// each attribute command is instead written as the comment the
    /// specification sets aside for it (`G04 #@! TF...*`).
    ///
    /// Regions are written as single contours: each outer loop with the holes
    /// it encloses joined to it by cut-ins, horizontal lines from each hole's
    /// leftmost point to the nearest edge left of it, travelled once each way,
    /// holes in order of their leftmost points.  Loops wind outer loops
    /// counterclockwise and holes clockwise, whichever way they were given.
    /// Elliptical arcs and Béziers, which Gerber cannot draw, are first
    /// flattened to within `curveTolerance` (see geo::BRep::flattened()).
    class Writer {
    public:
        /// How the file is written.
        struct Options {
            int integerDigits = 4;  ///< How many digits coordinates have before the point.
            /// 5 or 6 is usual: 10 nm or 1 nm.
            int decimals = 6;
            bool x2 = true;                 ///< Whether attributes are written as commands, rather than as comments.
            double curveTolerance = 0.005;  ///< How far a curve Gerber cannot draw may be from the lines that stand for it, in mm.
        };

        /// A writer of an empty image, written as `options` says.
        explicit Writer(Options options);

        Writer() : Writer(Options{}) {}

        /// A comment (G04).  `*` and `%`, which cannot appear in one, are
        /// written as spaces.
        void comment(std::string_view text);
        /// A file attribute (TF).
        void fileAttribute(const Attribute& attribute);

        /// The D code of `aperture`, defining it if it is new (from D10).
        int aperture(const Aperture& aperture);

        /// The object attributes (TO) of the objects that follow.
        void setObjectAttributes(Attributes attributes);
        /// The polarity of the objects that follow; dark at first.
        void setPolarity(Polarity polarity);

        /// A flash (D03) of the aperture `dcode` at `at`.
        void flash(int dcode, const Point2d& at);
        /// A line drawn (D01) by the circular aperture `dcode`.
        void line(int dcode, const geo::Line2d& line);
        /// An arc drawn by the circular aperture `dcode`; a full turn, or
        /// more, is drawn as two halves.
        void arc(int dcode, const geo::Arc2d& arc);
        /// Each edge of `path` drawn by the circular aperture `dcode`, a
        /// move between edges whose ends do not meet.
        void stroke(int dcode, const std::vector<geo::BRep2d::Edge>& path);
        /// The region `shape` (G36/G37), with the aperture attributes
        /// `attributes`.  A shape without area writes nothing.
        void region(const geo::BRep2d& shape, const Attributes& attributes = {});

        /// The image, ended by M02.  The writer is left as it was.
        [[nodiscard]] std::string finish() const;

        /// `value` as an attribute value: `%`, `*`, `,` and `\`, which
        /// cannot appear in one, escaped as `\uXXXX`.
        [[nodiscard]] static std::string escaped(std::string_view value);

    private:
        void syncApertureAttributes(const Attributes& attributes);
        void syncObjectAttributes();
        void select(int dcode);
        void moveTo(const Point2d& point);
        void drawTo(const Point2d& point);
        void arcTo(const geo::Arc2d& arc);
        void attributeCommand(std::string_view command);
        [[nodiscard]] std::string coordinate(double value) const;
        [[nodiscard]] std::string xy(const Point2d& point) const;

        Options _options;
        std::string _header;
        std::string _body;
        std::vector<std::pair<Aperture, int>> _apertures;
        int _nextDcode = 10;
        int _current = -1;
        /// The interpolation mode in force: 1, 2 or 3 (G01, G02, G03), 0 for none yet.
        int _mode = 0;
        std::optional<Point2d> _at;
        Polarity _polarity = Polarity::Dark;
        Attributes _apertureAttributes;
        Attributes _wantedObjectAttributes;
        Attributes _objectAttributes;
        bool _started = false;
    };

}  // namespace qicad::gerber
