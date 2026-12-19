/// @file
/// gerber::Writer: Gerber images with X2 attributes, regions as single
/// contours with cut-ins.
#include "QiCad/Gerber.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <utility>
#include <variant>

#include "QiCad/Geometry/Box.hpp"

namespace qicad::gerber {

    namespace {

        using geo::BRep2d;
        using Edge = BRep2d::Edge;
        using Loop = BRep2d::Loop;

        constexpr double pi = std::numbers::pi;
        /// How near points are to count as the same, far below any format's
        /// resolution.
        constexpr double epsilon = 1e-9;

        /// `value` with at most six decimals, trailing zeros dropped.
        std::string decimal(double value) {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.6f", value);
            std::string out = buffer;
            while (out.back() == '0') {
                out.pop_back();
            }
            if (out.back() == '.') {
                out.pop_back();
            }
            return out == "-0" ? "0" : out;
        }

        /// The attribute command's text, as `.N,a,b`.
        std::string attributeText(const Attribute& attribute) {
            std::string out = attribute.name;
            for (const auto& value : attribute.values) {
                out += ',';
                out += Writer::escaped(value);
            }
            return out;
        }

        Point2d startOf(const Edge& edge) {
            return BRep2d::startPoint(edge);
        }

        Point2d endOf(const Edge& edge) {
            return BRep2d::endPoint(edge);
        }

        /// `angle` less `from`, taken the way `sweep` turns, in [0, 2π).
        double turnedFrom(double from, double angle, double sweep) {
            double turn = sweep >= 0.0 ? angle - from : from - angle;
            turn = std::fmod(turn, 2.0 * pi);
            if (turn < 0.0) {
                turn += 2.0 * pi;
            }
            return turn;
        }

        /// Whether the direction `angle` from its centre lies on `arc`, its
        /// ends included, and how far along (in radians) if so.
        std::optional<double> alongArc(const geo::Arc2d& arc, double angle) {
            const double sweep = arc.sweep.radians();
            const double turn = turnedFrom(arc.start.radians(), angle, sweep);
            const double length = std::abs(sweep);
            if (turn <= length + 1e-12) {
                return turn;
            }
            // Just short of the start, the other way round.
            if (2.0 * pi - turn < 1e-12) {
                return 0.0;
            }
            return std::nullopt;
        }

        /// `arc` from its start to `turn` radians along it, and from there on.
        std::pair<geo::Arc2d, geo::Arc2d> splitArc(const geo::Arc2d& arc, double turn) {
            const double sign = arc.sweep.radians() >= 0.0 ? 1.0 : -1.0;
            const geo::Arc2d first{arc.center, arc.radius, arc.start, geo::Angled::radians(sign * turn)};
            const geo::Arc2d second{
                arc.center, arc.radius, arc.start + geo::Angled::radians(sign * turn), geo::Angled::radians(arc.sweep.radians() - sign * turn)};
            return {first, second};
        }

        /// The edges of `loop`, as lines and circular arcs only: other
        /// curves flattened to within `tolerance`, lines of no length left
        /// out.
        std::vector<Edge> drawableEdges(const Loop& loop, double tolerance) {
            std::vector<Edge> out;
            for (const Edge& edge : loop.edges) {
                if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                    if ((line->end - line->start).magnitude() > epsilon) {
                        out.push_back(edge);
                    }
                } else if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                    if (arc->radius > epsilon && std::abs(arc->sweep.radians()) > 0.0) {
                        out.push_back(edge);
                    }
                } else {
                    BRep2d one;
                    one.loops.push_back(Loop{{edge}});
                    for (const Edge& flat : one.flattened(tolerance).loops.front().edges) {
                        if (const auto* piece = std::get_if<geo::Line2d>(&flat); !piece || (piece->end - piece->start).magnitude() > epsilon) {
                            out.push_back(flat);
                        }
                    }
                }
            }
            return out;
        }

        /// A polyline through `edges`, near enough to test points against.
        std::vector<Point2d> polylineOf(const std::vector<Edge>& edges, double tolerance) {
            BRep2d one;
            one.loops.push_back(Loop{edges});
            std::vector<Point2d> out;
            for (const Edge& edge : one.flattened(tolerance).loops.front().edges) {
                out.push_back(startOf(edge));
            }
            return out;
        }

        /// Whether `point` is inside the closed polyline `polygon`, by the
        /// even-odd rule.
        bool inside(const std::vector<Point2d>& polygon, const Point2d& point) {
            bool in = false;
            for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                const Point2d& a = polygon[i];
                const Point2d& b = polygon[j];
                if ((a.y() > point.y()) != (b.y() > point.y())) {
                    const double x = a.x() + (point.y() - a.y()) * (b.x() - a.x()) / (b.y() - a.y());
                    if (point.x() < x) {
                        in = !in;
                    }
                }
            }
            return in;
        }

        double signedArea(const std::vector<Edge>& edges) {
            return Loop{edges}.signedArea();
        }

        std::vector<Edge> reversedEdges(const std::vector<Edge>& edges) {
            std::vector<Edge> out;
            out.reserve(edges.size());
            for (auto it = edges.rbegin(); it != edges.rend(); ++it) {
                out.push_back(BRep2d::reversed(*it));
            }
            return out;
        }

        /// `hole` with its arcs split where they pass through their leftmost
        /// point, and turned to start at its leftmost point (the lowest of
        /// those equally far left).
        std::vector<Edge> fromLeftmost(const std::vector<Edge>& hole) {
            std::vector<Edge> split;
            for (const Edge& edge : hole) {
                if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                    if (const auto turn = alongArc(*arc, pi); turn && *turn > 1e-9 && *turn < std::abs(arc->sweep.radians()) - 1e-9) {
                        const auto [first, second] = splitArc(*arc, *turn);
                        split.emplace_back(first);
                        split.emplace_back(second);
                        continue;
                    }
                }
                split.push_back(edge);
            }
            std::size_t best = 0;
            for (std::size_t i = 1; i < split.size(); ++i) {
                const Point2d a = startOf(split[i]);
                const Point2d b = startOf(split[best]);
                if (a.x() < b.x() || (a.x() == b.x() && a.y() < b.y())) {
                    best = i;
                }
            }
            std::rotate(split.begin(), split.begin() + static_cast<std::ptrdiff_t>(best), split.end());
            return split;
        }

        /// Where a ray from `from` toward −x first meets `edges`: the edge's
        /// index and the point.
        std::optional<std::pair<std::size_t, Point2d>> leftHit(const std::vector<Edge>& edges, const Point2d& from) {
            std::optional<std::pair<std::size_t, Point2d>> best;
            const auto consider = [&](std::size_t index, const Point2d& point) {
                if (point.x() < from.x() - epsilon && (!best || point.x() > best->second.x())) {
                    best = std::pair{index, point};
                }
            };
            for (std::size_t i = 0; i < edges.size(); ++i) {
                if (const auto* line = std::get_if<geo::Line2d>(&edges[i])) {
                    const Point2d a = line->start;
                    const Point2d b = line->end;
                    if (a.y() == b.y()) {
                        if (std::abs(a.y() - from.y()) <= epsilon) {
                            consider(i, a.x() > b.x() ? a : b);
                        }
                    } else if (from.y() >= std::min(a.y(), b.y()) && from.y() <= std::max(a.y(), b.y())) {
                        const double x = a.x() + (from.y() - a.y()) * (b.x() - a.x()) / (b.y() - a.y());
                        consider(i, Point2d{x, from.y()});
                    }
                } else if (const auto* arc = std::get_if<geo::Arc2d>(&edges[i])) {
                    const double dy = from.y() - arc->center.y();
                    if (std::abs(dy) > arc->radius) {
                        continue;
                    }
                    const double dx = std::sqrt(std::max(0.0, arc->radius * arc->radius - dy * dy));
                    for (const double x : {arc->center.x() - dx, arc->center.x() + dx}) {
                        if (alongArc(*arc, std::atan2(dy, x - arc->center.x()))) {
                            consider(i, Point2d{x, from.y()});
                        }
                    }
                }
            }
            return best;
        }

        /// `contour` with `hole` joined to it by a cut-in from the hole's
        /// first point leftward.
        void cutIn(std::vector<Edge>& contour, const std::vector<Edge>& hole) {
            const Point2d p = startOf(hole.front());
            const auto hit = leftHit(contour, p);
            if (!hit) {
                // Nothing to its left: not inside after all.  Kept apart.
                return;
            }
            const auto [index, q] = *hit;
            const Edge edge = contour[index];
            std::vector<Edge> before;
            std::vector<Edge> after;
            std::size_t at = index;
            if ((startOf(edge) - q).magnitude() <= epsilon) {
                at = index;
            } else if ((endOf(edge) - q).magnitude() <= epsilon) {
                at = index + 1;
            } else if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                before.emplace_back(geo::Line2d{line->start, q});
                after.emplace_back(geo::Line2d{q, line->end});
            } else if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                const double turn = alongArc(*arc, std::atan2(q.y() - arc->center.y(), q.x() - arc->center.x())).value_or(0.0);
                const auto [first, second] = splitArc(*arc, turn);
                before.emplace_back(first);
                after.emplace_back(second);
            }
            std::vector<Edge> joined;
            joined.reserve(contour.size() + hole.size() + 4);
            const bool split = !before.empty();
            for (std::size_t i = 0; i < (split ? index : at); ++i) {
                joined.push_back(contour[i]);
            }
            joined.insert(joined.end(), before.begin(), before.end());
            joined.emplace_back(geo::Line2d{q, p});
            joined.insert(joined.end(), hole.begin(), hole.end());
            joined.emplace_back(geo::Line2d{p, q});
            joined.insert(joined.end(), after.begin(), after.end());
            for (std::size_t i = split ? index + 1 : at; i < contour.size(); ++i) {
                joined.push_back(contour[i]);
            }
            contour = std::move(joined);
        }

        /// `shape` as single contours, each an outer loop with its holes cut
        /// in, outer loops counterclockwise.
        std::vector<std::vector<Edge>> contoursOf(const BRep2d& shape, double tolerance) {
            struct Info {
                std::vector<Edge> edges;
                std::vector<Point2d> polygon;
                geo::Box2d box;
                Point2d sample;
                std::size_t depth = 0;
                double area = 0.0;
            };

            std::vector<Info> loops;
            for (const Loop& loop : shape.loops) {
                std::vector<Edge> edges = drawableEdges(loop, tolerance);
                if (edges.empty()) {
                    continue;
                }
                const double area = signedArea(edges);
                if (std::abs(area) <= epsilon * epsilon) {
                    continue;
                }
                Info info;
                info.polygon = polylineOf(edges, std::max(tolerance / 10.0, 1e-5));
                info.box = Loop{edges}.boundingBox();
                info.sample = BRep2d::pointAlong(edges.front(), 0.5);
                info.area = std::abs(area);
                info.edges = std::move(edges);
                loops.push_back(std::move(info));
            }
            const auto contains = [](const Info& outer, const Info& inner) {
                return outer.area > inner.area && inner.box.start.x() >= outer.box.start.x() - epsilon && inner.box.end.x() <= outer.box.end.x() + epsilon &&
                       inner.box.start.y() >= outer.box.start.y() - epsilon && inner.box.end.y() <= outer.box.end.y() + epsilon &&
                       inside(outer.polygon, inner.sample);
            };
            for (std::size_t i = 0; i < loops.size(); ++i) {
                for (std::size_t j = 0; j < loops.size(); ++j) {
                    if (i != j && contains(loops[j], loops[i])) {
                        ++loops[i].depth;
                    }
                }
            }
            for (Info& info : loops) {
                const bool outer = info.depth % 2 == 0;
                if ((signedArea(info.edges) > 0.0) != outer) {
                    info.edges = reversedEdges(info.edges);
                }
            }
            std::vector<std::vector<Edge>> out;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                if (loops[i].depth % 2 != 0) {
                    continue;
                }
                std::vector<std::vector<Edge>> holes;
                for (std::size_t j = 0; j < loops.size(); ++j) {
                    if (loops[j].depth == loops[i].depth + 1 && contains(loops[i], loops[j])) {
                        holes.push_back(fromLeftmost(loops[j].edges));
                    }
                }
                std::ranges::sort(holes, [](const auto& a, const auto& b) {
                    const Point2d pa = startOf(a.front());
                    const Point2d pb = startOf(b.front());
                    return pa.x() < pb.x() || (pa.x() == pb.x() && pa.y() < pb.y());
                });
                std::vector<Edge> contour = loops[i].edges;
                for (const auto& hole : holes) {
                    cutIn(contour, hole);
                }
                out.push_back(std::move(contour));
            }
            return out;
        }

    }  // namespace

    Writer::Writer(Options options) : _options(options) {}

    std::string Writer::escaped(std::string_view value) {
        std::string out;
        for (const char c : value) {
            if (c == '%' || c == '*' || c == ',' || c == '\\') {
                char buffer[8];
                std::snprintf(buffer, sizeof buffer, "\\u%04X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                out += buffer;
            } else if (c == '\n' || c == '\r') {
                out += ' ';
            } else {
                out += c;
            }
        }
        return out;
    }

    void Writer::attributeCommand(std::string_view command) {
        std::string& to = _started ? _body : _header;
        if (_options.x2) {
            to += "%";
            to += command;
            to += "*%\n";
        } else {
            to += "G04 #@! ";
            to += command;
            to += "*\n";
        }
    }

    void Writer::comment(std::string_view text) {
        std::string clean(text);
        std::ranges::replace(clean, '*', ' ');
        std::ranges::replace(clean, '%', ' ');
        std::ranges::replace(clean, '\n', ' ');
        (_started ? _body : _header) += "G04 " + clean + "*\n";
    }

    void Writer::fileAttribute(const Attribute& attribute) {
        attributeCommand("TF" + attributeText(attribute));
    }

    void Writer::syncApertureAttributes(const Attributes& attributes) {
        _started = true;
        if (attributes == _apertureAttributes) {
            return;
        }
        for (const auto& old : _apertureAttributes) {
            if (std::ranges::find(attributes, old) == attributes.end()) {
                attributeCommand("TD" + old.name);
            }
        }
        for (const auto& attribute : attributes) {
            if (std::ranges::find(_apertureAttributes, attribute) == _apertureAttributes.end()) {
                attributeCommand("TA" + attributeText(attribute));
            }
        }
        _apertureAttributes = attributes;
    }

    void Writer::syncObjectAttributes() {
        _started = true;
        if (_wantedObjectAttributes == _objectAttributes) {
            return;
        }
        for (const auto& old : _objectAttributes) {
            if (std::ranges::find(_wantedObjectAttributes, old) == _wantedObjectAttributes.end()) {
                attributeCommand("TD" + old.name);
            }
        }
        for (const auto& attribute : _wantedObjectAttributes) {
            if (std::ranges::find(_objectAttributes, attribute) == _objectAttributes.end()) {
                attributeCommand("TO" + attributeText(attribute));
            }
        }
        _objectAttributes = _wantedObjectAttributes;
    }

    int Writer::aperture(const Aperture& aperture) {
        for (const auto& [defined, dcode] : _apertures) {
            if (defined == aperture) {
                return dcode;
            }
        }
        syncApertureAttributes(aperture.attributes);
        const int dcode = _nextDcode++;
        _apertures.emplace_back(aperture, dcode);
        std::string definition = "%ADD" + std::to_string(dcode);
        switch (aperture.shape) {
            case Aperture::Shape::Circle:
                definition += "C," + decimal(aperture.size.x());
                break;
            case Aperture::Shape::Rectangle:
                definition += "R," + decimal(aperture.size.x()) + "X" + decimal(aperture.size.y());
                break;
            case Aperture::Shape::Obround:
                definition += "O," + decimal(aperture.size.x()) + "X" + decimal(aperture.size.y());
                break;
        }
        _body += definition + "*%\n";
        return dcode;
    }

    void Writer::setObjectAttributes(Attributes attributes) {
        _wantedObjectAttributes = std::move(attributes);
    }

    void Writer::setPolarity(Polarity polarity) {
        _started = true;
        if (polarity != _polarity) {
            _polarity = polarity;
            _body += polarity == Polarity::Dark ? "%LPD*%\n" : "%LPC*%\n";
        }
    }

    std::string Writer::coordinate(double value) const {
        double scale = 1.0;
        for (int i = 0; i < _options.decimals; ++i) {
            scale *= 10.0;
        }
        return std::to_string(std::llround(value * scale));
    }

    std::string Writer::xy(const Point2d& point) const {
        return "X" + coordinate(point.x()) + "Y" + coordinate(point.y());
    }

    void Writer::select(int dcode) {
        if (dcode != _current) {
            _current = dcode;
            _body += "D" + std::to_string(dcode) + "*\n";
        }
    }

    void Writer::moveTo(const Point2d& point) {
        _body += xy(point) + "D02*\n";
        _at = point;
    }

    void Writer::drawTo(const Point2d& point) {
        if (_mode != 1) {
            _mode = 1;
            _body += "G01*\n";
        }
        _body += xy(point) + "D01*\n";
        _at = point;
    }

    void Writer::arcTo(const geo::Arc2d& arc) {
        const double sweep = arc.sweep.radians();
        if (std::abs(sweep) >= 2.0 * pi - 1e-12) {
            const auto [first, second] = splitArc(arc, std::abs(sweep) / 2.0);
            arcTo(first);
            arcTo(second);
            return;
        }
        const Point2d start = arc.startPoint();
        const Point2d end = arc.pointAt(arc.end());
        // A short arc whose ends round to one point would be read as a full turn.
        if (xy(start) == xy(end)) {
            drawTo(end);
            return;
        }
        const Vector2d offset = arc.center - start;
        if (const int mode = sweep > 0.0 ? 3 : 2; mode != _mode) {
            _mode = mode;
            _body += mode == 3 ? "G03*\n" : "G02*\n";
        }
        _body += xy(end) + "I" + coordinate(offset.x()) + "J" + coordinate(offset.y()) + "D01*\n";
        _at = end;
    }

    void Writer::flash(int dcode, const Point2d& at) {
        syncObjectAttributes();
        select(dcode);
        _body += xy(at) + "D03*\n";
        _at = at;
    }

    void Writer::line(int dcode, const geo::Line2d& line) {
        stroke(dcode, {Edge{line}});
    }

    void Writer::arc(int dcode, const geo::Arc2d& arc) {
        stroke(dcode, {Edge{arc}});
    }

    void Writer::stroke(int dcode, const std::vector<Edge>& path) {
        syncObjectAttributes();
        select(dcode);
        for (const Edge& given : path) {
            std::vector<Edge> edges;
            if (std::holds_alternative<geo::Line2d>(given) || std::holds_alternative<geo::Arc2d>(given)) {
                edges.push_back(given);
            } else {
                edges = drawableEdges(Loop{{given}}, _options.curveTolerance);
            }
            for (const Edge& edge : edges) {
                const Point2d start = startOf(edge);
                if (!_at || xy(*_at) != xy(start)) {
                    moveTo(start);
                }
                if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                    drawTo(line->end);
                } else {
                    arcTo(std::get<geo::Arc2d>(edge));
                }
            }
        }
    }

    void Writer::region(const geo::BRep2d& shape, const Attributes& attributes) {
        const auto contours = contoursOf(shape, _options.curveTolerance);
        if (contours.empty()) {
            return;
        }
        syncApertureAttributes(attributes);
        syncObjectAttributes();
        for (const auto& contour : contours) {
            _body += "G36*\n";
            const Point2d start = startOf(contour.front());
            moveTo(start);
            for (std::size_t i = 0; i < contour.size(); ++i) {
                if (const auto* line = std::get_if<geo::Line2d>(&contour[i])) {
                    // A contour must close exactly: end the last line on the start as written.
                    drawTo(i + 1 == contour.size() ? start : line->end);
                } else {
                    arcTo(std::get<geo::Arc2d>(contour[i]));
                }
            }
            // An arc's end, rounded on its own, can miss the start by a digit: close it.
            if (!_at || xy(*_at) != xy(start)) {
                drawTo(start);
            }
            _body += "G37*\n";
        }
    }

    std::string Writer::finish() const {
        const std::string digits = std::to_string(_options.integerDigits) + std::to_string(_options.decimals);
        std::string out = _header;
        out += "G04 Gerber Fmt " + std::to_string(_options.integerDigits) + "." + std::to_string(_options.decimals) +
               ", Leading zero omitted, Abs format (unit mm)*\n";
        out += "%FSLAX" + digits + "Y" + digits + "*%\n";
        out += "%MOMM*%\n";
        out += "%LPD*%\n";
        out += "G75*\n";
        out += _body;
        if (!_objectAttributes.empty() || !_apertureAttributes.empty()) {
            out += _options.x2 ? "%TD*%\n" : "G04 #@! TD*\n";
        }
        out += "M02*\n";
        return out;
    }

}  // namespace qicad::gerber
