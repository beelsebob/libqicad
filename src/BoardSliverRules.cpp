/// @file
/// Scanning each copper layer for slivers: very acute points of its copper, all of it made one
/// shape whatever its nets.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail {

    namespace {

        using drc::Check;
        using geo::BRep2d;

        /// The application's settings, which no board or rule file holds: how wide a sliver's
        /// mouth must be, how sharp its point, and how short a piece of outline is passed over.
        constexpr double widthTolerance = 0.08;
        constexpr double angleTolerance = 20.0;
        constexpr double shortestPiece = 0.0008;

        /// How long `edge` is.  A line's and an arc's exactly; a curve's of another kind by the
        /// chords of it in 64 pieces.
        double lengthOf(const BRep2d::Edge& edge) {
            if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                return line->length();
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                return arc->length();
            }
            double out = 0.0;
            Point2d last = BRep2d::pointAlong(edge, 0.0);
            for (int k = 1; k <= 64; ++k) {
                const Point2d next = BRep2d::pointAlong(edge, k / 64.0);
                out += (next - last).magnitude();
                last = next;
            }
            return out;
        }

        double cross(const Vector2d& a, const Vector2d& b) noexcept { return a.x() * b.y() - a.y() * b.x(); }

        /// The way `edge` runs at `s`, of unit length; nothing where it does not run there.
        std::optional<Vector2d> headingAt(const BRep2d::Edge& edge, double s) {
            const Vector2d running = BRep2d::runningAt(edge, s);
            const double length = running.magnitude();
            if (!(length > 0.0)) {
                return std::nullopt;
            }
            return running * (1.0 / length);
        }

        /// How `edge` bends at `s`: its curvature, towards the centre of its turning, which does
        /// not depend on the way it runs.  Exact for lines and circular arcs; otherwise the change
        /// in its heading over a millionth of it, by the distance between.
        Vector2d bendAt(const BRep2d::Edge& edge, double s) {
            if (std::holds_alternative<geo::Line2d>(edge)) {
                return Vector2d{0.0, 0.0};
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                return (arc->center - BRep2d::pointAlong(edge, s)) * (1.0 / (arc->radius * arc->radius));
            }
            const double h = 1e-6;
            const double s0 = std::max(0.0, s - h);
            const double s1 = std::min(1.0, s0 + 2.0 * h);
            const auto first = headingAt(edge, s0);
            const auto second = headingAt(edge, s1);
            const double between = (BRep2d::pointAlong(edge, s1) - BRep2d::pointAlong(edge, s0)).magnitude();
            if (!first || !second || !(between > 0.0)) {
                return Vector2d{0.0, 0.0};
            }
            return (*second - *first) * (1.0 / between);
        }

    }  // namespace

    /// What the checks hold while they run.
    struct SliverChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        bool runs = false;
        /// Whether each layer of the stack has copper to scan.
        std::vector<bool> hasCopper;

        /// The sharp points of `loop`, an outline of copper turning as `turning` does (the sign
        /// of an outline's area).  *This library keeps curves, so the native test of a polygon's
        /// vertex is made of the exact outline at the point where two of its pieces meet, passing
        /// over any shorter than shortestPiece: it is a sliver if the copper lies between the two
        /// pieces, the tangents along them away from the point are under angleTolerance apart, and
        /// their far ends are more than widthTolerance apart, as the native test asks of a
        /// vertex's arms and the chord opposite it.  So a curve meeting a line or another curve
        /// with their tangents nearly one is a sliver however the copper widens beyond, as the
        /// copper there is narrower than any angle.  Where the tangents are one, the copper is
        /// between the pieces if they bend apart away from the point, so that two rounds just
        /// touching make no sliver where they meet.
        [[nodiscard]] static std::vector<Point2d> sharpPoints(const BRep2d::Loop& loop, double turning) {
            std::vector<Point2d> out;
            const std::size_t count = loop.edges.size();
            std::vector<double> lengths(count);
            std::size_t usable = 0;
            for (std::size_t i = 0; i < count; ++i) {
                lengths[i] = lengthOf(loop.edges[i]);
                usable += lengths[i] >= shortestPiece ? 1U : 0U;
            }
            if (usable < 2) {
                return out;
            }
            const double cosine = std::cos(angleTolerance * std::numbers::pi / 180.0);
            for (std::size_t i = 0; i < count; ++i) {
                // A point between two pieces long enough, those short between them passed over.
                if (lengths[i] < shortestPiece) {
                    continue;
                }
                std::size_t arriving = (i + count - 1) % count;
                while (lengths[arriving] < shortestPiece) {
                    arriving = (arriving + count - 1) % count;
                }
                const BRep2d::Edge& in = loop.edges[arriving];
                const BRep2d::Edge& on = loop.edges[i];
                const auto inHeading = headingAt(in, 1.0);
                const auto onHeading = headingAt(on, 0.0);
                if (!inHeading || !onHeading) {
                    continue;
                }
                // The arms, away from the point: back along the piece arriving, on along the other.
                const Vector2d back = *inHeading * -1.0;
                if (back.x() * onHeading->x() + back.y() * onHeading->y() <= cosine) {
                    continue;
                }
                const Point2d point = BRep2d::startPoint(on);
                if ((BRep2d::startPoint(in) - BRep2d::endPoint(on)).magnitude() <= widthTolerance) {
                    continue;
                }
                // The copper between the arms: the outline turns its own way from one to the
                // other, by how far apart the arms are shortestPiece from the point, to the second
                // order, so that where they leave as one, or as near as rounding leaves them, how
                // they bend decides.
                const double side = cross(*inHeading, *onHeading) + shortestPiece / 2.0 * (cross(*onHeading, bendAt(in, 1.0)) - cross(*onHeading, bendAt(on, 0.0)));
                if (side * turning > 0.0) {
                    out.push_back(point);
                }
            }
            return out;
        }
    };

    bool SliverChecks::covers(Check check) noexcept {
        return check == Check::CopperSliver;
    }

    SliverChecks::SliverChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        _data->runs = inputs.rules.checks.contains(Check::CopperSliver);
        _data->hasCopper.assign(stack.size(), false);
        if (_data->runs) {
            for (std::size_t l = 0; l < stack.size(); ++l) {
                _data->hasCopper[l] = !inputs.index.entries(stack[l]).empty();
            }
        }
    }

    SliverChecks::~SliverChecks() = default;

    std::size_t SliverChecks::total() const noexcept {
        return static_cast<std::size_t>(std::ranges::count(_data->hasCopper, true));
    }

    std::vector<std::size_t> SliverChecks::itemsOn(std::size_t layer) const {
        std::vector<std::size_t> out;
        if (!_data->runs) {
            return out;
        }
        for (const auto& entry : _data->inputs.index.entries(_data->stack[layer])) {
            out.push_back(entry.reference.item);
        }
        return out;
    }

    bool SliverChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        if (!data.runs || !data.hasCopper[layer]) {
            return true;
        }
        if (stopped(data.inputs)) {
            return false;
        }
        // All the copper on the layer, whatever its net: but rule areas, which have none.
        std::vector<BRep2d> shapes;
        shapes.reserve(copper.size());
        for (const auto& [reference, item] : copper) {
            // A land whole across its hole, as a pad or via is drawn; anything else as it is.
            if (item.kind == CopperKind::Land) {
                shapes.push_back(solidLand(item.shape));
            } else if (item.kind != CopperKind::None) {
                shapes.push_back(item.shape);
            }
        }
        // Joined as fills are, at half the file's grid: copper drawn against copper merges with
        // it, but a gap of a nanometre between is kept, and the point of copper beside one can
        // be a sliver, as it is to KiCad.
        const BRep2d merged = BRep2d::united(std::span<const BRep2d>(shapes), fillTolerance);
        const std::string& name = data.stack[layer];
        std::vector<drc::Violation> found;
        for (const BRep2d::Loop& loop : merged.loops) {
            const double area = loop.signedArea();
            // Outlines of copper, not of the holes in it, and only those that close, as all should.
            if (area <= 0.0 || !loop.closed(2 * fillTolerance)) {
                continue;
            }
            for (const Point2d& point : Data::sharpPoints(loop, area)) {
                const Reporting reporting = reportingOf(data.inputs, Check::CopperSliver, std::nullopt);
                drc::Violation violation;
                violation.check = Check::CopperSliver;
                violation.severity = reporting.severity;
                violation.locations = {drc::Location{std::nullopt, point, name, std::nullopt}};
                violation.marker = markerOf(Check::CopperSliver, point, {});
                if (const auto marked = drc::markerLayer(name)) {
                    violation.marker->layer = std::string(*marked);
                }
                finish(data.inputs, std::move(violation), reporting.excluded, found);
            }
        }
        report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        advanced(1);
        return true;
    }

}  // namespace qicad::detail
