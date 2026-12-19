/// @file
/// Conversions between the point forms files draw shapes with and the geometry
/// types the document holds them as.
#pragma once

#include <cmath>
#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    /// The outline of each glyph `text` draws in an outline face, in its own frame as brep() places them,
    /// one shape apiece in the order they are laid out; none for the strokes of a stroke font.
    [[nodiscard]] Result<std::vector<geo::BRep2d>> textGlyphs(const Text& text, const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts);

    /// One line of text as it is shown: its text without markup, and the
    /// matrix that places the unit square (x along the line, y down) over
    /// its box, from its ascender to as far below its baseline as a quarter
    /// of that, so that the baseline lies at y = 0.8.
    struct TextLine {
        std::string text;
        Matrix3x3d matrix;
        /// Each character's share of the width, in order, as its glyphs are
        /// set; empty when they could not be told apart.
        std::vector<double> advances;
    };

    /// The lines `text` shows, in its own frame as brep() places them, a
    /// piece for each run of a line set alike (see Text::markup), each over
    /// its stretch of the line but all on its baseline, its characters as
    /// written, so that a script copies and is found as plain text.  None
    /// for lines that show nothing.  Fails as Text::measure() fails.
    [[nodiscard]] Result<std::vector<TextLine>> textLines(const Text& text, const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts);

    /// Text::brep(), simplified when `simplify` as BRep::simplified() would
    /// leave it: only its outline glyphs are, since its stroked glyphs come
    /// already united.
    [[nodiscard]] Result<geo::BRep2d> textBRep(const Text& text, const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts,
                                               bool simplify);

    /// The circular arc from `start` through `mid` to `end`, or nothing when
    /// the three are on a line (or coincide) and so define no circle.
    inline std::optional<geo::Arc2d> arcThrough(const Point2d& start, const Point2d& mid, const Point2d& end) {
        const Vector2d b = mid - start;
        const Vector2d c = end - start;
        const double d = 2.0 * (b.x() * c.y() - b.y() * c.x());
        if (d == 0.0) {
            return std::nullopt;
        }
        const double bb = b.x() * b.x() + b.y() * b.y();
        const double cc = c.x() * c.x() + c.y() * c.y();
        const Point2d center = start + Vector2d{(c.y() * bb - b.y() * cc) / d, (b.x() * cc - c.x() * bb) / d};
        const auto angleOf = [&](const Point2d& p) {
            return std::atan2(p.y() - center.y(), p.x() - center.x());
        };
        constexpr double turn = 2.0 * std::numbers::pi;
        const auto positive = [&](double angle) {
            angle = std::fmod(angle, turn);
            return angle < 0.0 ? angle + turn : angle;
        };
        const double from = angleOf(start);
        double sweep = positive(angleOf(end) - from);
        if (positive(angleOf(mid) - from) > sweep) {
            sweep -= turn;  // mid lies the other way round
        }
        return geo::Arc2d{center, (start - center).magnitude(), geo::Angled::radians(from), geo::Angled::radians(sweep)};
    }

    /// The start, middle and end of `arc`, rounded to 1e-6 mm (a file's internal
    /// unit) to drop the noise of computing them, so that an arc read from
    /// points in that unit is written with the same points.
    inline PathArc arcPoints(const geo::Arc2d& arc) {
        const auto rounded = [](const Point2d& p) {
            return Point2d{std::round(p.x() * 1e6) / 1e6, std::round(p.y() * 1e6) / 1e6};
        };
        return {rounded(arc.startPoint()), rounded(arc.midPoint()), rounded(arc.endPoint())};
    }

    /// The edges of a `pts` list: a line between each point and the next, and
    /// each `arc` record joined by a line from the point before it when that
    /// is not where it starts.  An arc record whose points are on a line is
    /// taken as the line from its start to its end.  Comments and other kept
    /// records are dropped.
    inline geo::BRep2d::Loop pathLoop(const std::vector<PathElement>& path) {
        geo::BRep2d::Loop loop;
        std::optional<Point2d> last;
        const auto lineTo = [&](const Point2d& next) {
            if (last) {
                loop.edges.emplace_back(geo::Line2d{*last, next});
            }
            last = next;
        };
        for (const auto& element : path) {
            if (const auto* point = qicad::getIf<Point2d>(&element)) {
                lineTo(*point);
            } else if (const auto* arc = qicad::getIf<PathArc>(&element)) {
                if (last && *last != arc->start) {
                    lineTo(arc->start);
                }
                if (const auto edge = arcThrough(arc->start, arc->mid, arc->end)) {
                    loop.edges.emplace_back(*edge);
                } else {
                    loop.edges.emplace_back(geo::Line2d{arc->start, arc->end});
                }
                last = arc->end;
            }
        }
        return loop;
    }

    /// The `pts` list drawing `loop`: lines as points and circular arcs as
    /// `arc` records (see arcPoints()), with a point wherever an edge does not start where the
    /// one before it ends.  Elliptical arcs and curves, which a `pts` list
    /// cannot draw, are drawn as the line between their ends.
    inline std::vector<PathElement> loopPath(const geo::BRep2d::Loop& loop) {
        std::vector<PathElement> out;
        std::optional<Point2d> last;
        for (const auto& edge : loop.edges) {
            if (const auto* arc = qicad::getIf<geo::Arc2d>(&edge)) {
                const PathArc points = arcPoints(*arc);
                out.emplace_back(points);
                last = points.end;
                continue;
            }
            const Point2d start = geo::BRep2d::startPoint(edge);
            if (!last || *last != start) {
                out.emplace_back(start);
            }
            last = geo::BRep2d::endPoint(edge);
            out.emplace_back(*last);
        }
        return out;
    }

    /// The `pts` list drawing every loop of `shape` in turn (see loopPath()).
    inline std::vector<PathElement> shapePath(const geo::BRep2d& shape) {
        std::vector<PathElement> out;
        for (const auto& loop : shape.loops) {
            const auto drawn = loopPath(loop);
            out.insert(out.end(), drawn.begin(), drawn.end());
        }
        return out;
    }

}  // namespace qicad::detail
