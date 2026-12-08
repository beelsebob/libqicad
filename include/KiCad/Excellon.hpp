// kicad_rw: a writer of Excellon (NC drill) files.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::excellon {

    enum class Units {
        Millimetres,
        Inches
    };

    /// How coordinates are written: with a decimal point, or as fixed-point
    /// integers of the units' digits (3:3 in millimetres, 2:4 in inches) with
    /// leading or trailing zeros left off, or all kept.
    enum class ZeroFormat {
        Decimal,
        SuppressLeading,
        SuppressTrailing,
        Keep
    };

    /// How a slot is cut: the canned slot (G85), or routed from one centre to
    /// the other (G00 to the first, M15, G01 to the second, M16, G05).
    enum class SlotMode {
        Alternate,
        Route
    };

    /// A tool: its diameter in millimetres, and the attribute comments
    /// written before its definition (each as `; #@! TEXT`, for example
    /// `TA.AperFunction,Plated,PTH,ViaDrill`).
    struct Tool {
        double diameter = 0.0;
        std::vector<std::string> attributes{};
    };

    // An Excellon file, built a hole at a time and written by finish().
    //
    // Coordinates are millimetres, absolute (G90), written as they are given,
    // in `units`, rounded to their last digit: three decimals in millimetres,
    // four in inches.  Tool diameters are always written with a decimal
    // point, to the same digits.  A tool is selected before the holes that
    // use it whenever it changes.
    //
    // The header (M48 ... %) gives, unless `minimalHeader`: a comment naming
    // `generator` and `creationDate`, a comment describing the coordinates,
    // each of `headerAttributes` as `; #@! TEXT`, and FMAT,2.  Always: the
    // units with the zero mode (`METRIC` or `INCH`, then `,TZ` when leading
    // zeros are left off and `,LZ` when trailing zeros are left off or all
    // kept), and the tools.
    class Writer {
    public:
        struct Options {
            Units units = Units::Millimetres;
            ZeroFormat zeros = ZeroFormat::Decimal;
            SlotMode slots = SlotMode::Alternate;
            bool minimalHeader = false;
            std::string generator{};
            std::string creationDate{};
            std::vector<std::string> headerAttributes{};
        };

        explicit Writer(Options options);

        Writer() : Writer(Options{}) {}

        /// Adds `tool`, returning its number (from 1).
        int addTool(Tool tool);
        /// A hole drilled by `tool` at `at`.
        void hit(int tool, const Point2d& at);
        /// A slot cut by `tool` from `from` to `to`, centre to centre.
        void slot(int tool, const Point2d& from, const Point2d& to);

        /// The file, ended by M30.
        [[nodiscard]] std::string finish() const;

        /// `millimetres` as a coordinate under `units` and `zeros`.
        [[nodiscard]] static std::string number(double millimetres, Units units, ZeroFormat zeros);

    private:
        void select(int tool);
        [[nodiscard]] std::string xy(const Point2d& point) const;

        Options _options;
        std::vector<Tool> _tools;
        std::string _body;
        int _current = 0;
    };

}  // namespace kicad::excellon
