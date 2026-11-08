// Scanning each copper layer for slivers: very acute points of its copper, all of it made one
// shape whatever its nets.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
#include "KiCad/Board.hpp"
#include "KiCad/Board/SpatialIndex.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Geometry/BRep.hpp"

namespace kicad::detail {

    namespace {

        using drc::Check;
        using geo::BRep2d;

        /// The application's settings, which no board or rule file holds: how wide a sliver's
        /// mouth must be, how sharp its point, and how short a piece of outline is passed over.
        constexpr double widthTolerance = 0.08;
        constexpr double angleTolerance = 20.0;
        constexpr double shortestPiece = 0.0008;

        /// *How far along the outline either side of a point its arms reach: the shortest arms
        /// of a wedge angleTolerance wide whose mouth is widthTolerance across.
        const double reach = widthTolerance / (2.0 * std::sin(angleTolerance / 2.0 * std::numbers::pi / 180.0));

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

    }  // namespace

    struct SliverChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        bool runs = false;
        /// Whether each layer of the stack has copper to scan.
        std::vector<bool> hasCopper;

        /// The sharp points of `loop`, an outline of copper turning as `turning` does (the sign
        /// of an outline's area).  *This library keeps curves, so a point is a sliver as the copper
        /// there is, not as flattening it would leave it: where two of the outline's pieces meet,
        /// passing over any shorter than shortestPiece, its arms are the outline either side out to
        /// `reach` along it, and it is a sliver if both sides run so far, the copper lies between
        /// them, and the straight lines from the point to their ends are under angleTolerance
        /// apart.  So it is a spike at least `reach` long still narrower than widthTolerance there,
        /// as a straight-sided one is for the native test at its least.  Of points that close
        /// together on one outline, the first is the sliver.
        [[nodiscard]] static std::vector<Point2d> sharpPoints(const BRep2d::Loop& loop, double turning) {
            std::vector<Point2d> out;
            const std::size_t count = loop.edges.size();
            std::vector<double> lengths(count);
            double around = 0.0;
            for (std::size_t i = 0; i < count; ++i) {
                lengths[i] = lengthOf(loop.edges[i]);
                around += lengths[i];
            }
            if (around <= 2.0 * reach) {
                return out;
            }
            // The point `reach` along the outline from the start of edge `i`, onward or back.
            const auto reached = [&](std::size_t i, bool onward) {
                double gone = 0.0;
                for (std::size_t k = 0; k < count; ++k) {
                    const std::size_t j = onward ? (i + k) % count : (i + count - 1 - k) % count;
                    if (gone + lengths[j] >= reach) {
                        const double s = (reach - gone) / lengths[j];
                        return BRep2d::pointAlong(loop.edges[j], onward ? s : 1.0 - s);
                    }
                    gone += lengths[j];
                }
                return BRep2d::startPoint(loop.edges[i]);
            };
            const double cosine = std::cos(angleTolerance * std::numbers::pi / 180.0);
            for (std::size_t i = 0; i < count; ++i) {
                if (lengths[(i + count - 1) % count] < shortestPiece) {
                    continue;
                }
                const Point2d point = BRep2d::startPoint(loop.edges[i]);
                if (std::ranges::any_of(out, [&](const Point2d& found) { return (found - point).magnitude() < reach; })) {
                    continue;
                }
                const Point2d back = reached(i, false);
                const Point2d on = reached(i, true);
                const Vector2d first = back - point;
                const Vector2d second = on - point;
                const double a = first.magnitude();
                const double b = second.magnitude();
                if (a < shortestPiece || b < shortestPiece) {
                    continue;
                }
                // The copper between the arms: the outline turns its own way from one to the other.
                const Vector2d arriving = point - back;
                const double cross = arriving.x() * second.y() - arriving.y() * second.x();
                if (cross * turning <= 0.0) {
                    continue;
                }
                if ((first.x() * second.x() + first.y() * second.y()) / (a * b) > cosine) {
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
        if (const char* dump = std::getenv("SLIVER_DUMP")) {
            char layerName[32]; double dx = 0, dy = 0, dr = 0; char path[512];
            if (std::sscanf(dump, "%31s %lf %lf %lf %511s", layerName, &dx, &dy, &dr, path) == 5 && data.stack[layer] == layerName) {
                std::FILE* f = std::fopen(path, "w");
                std::fprintf(f, "R 1 0 %.17g\n", fillTolerance);
                std::fprintf(f, "S\n");
                for (const BRep2d& shape : shapes) {
                    const auto box = shape.boundingBox();
                    if (box.min().x() > dx + dr || box.max().x() < dx - dr || box.min().y() > dy + dr || box.max().y() < dy - dr) continue;
                    const bool backward = shape.signedArea() < 0;
                    for (const auto& loop0 : shape.loops) {
                        const auto loop = backward ? loop0.reversed() : loop0;
                        std::fprintf(f, "O\n");
                        for (const auto& edge : loop.edges) {
                            if (const auto* ln = std::get_if<geo::Line2d>(&edge)) std::fprintf(f, "L %.17g %.17g %.17g %.17g\n", ln->start.x(), ln->start.y(), ln->end.x(), ln->end.y());
                            else if (const auto* ar = std::get_if<geo::Arc2d>(&edge)) std::fprintf(f, "A %.17g %.17g %.17g %.17g %.17g\n", ar->center.x(), ar->center.y(), ar->radius, ar->start.radians(), ar->sweep.radians());
                            else std::fprintf(f, "X\n");
                        }
                    }
                }
                std::fclose(f);
            }
        }
        // Joined as fills are, at a few times the file's grid, so that copper drawn against
        // copper merges with it rather than leaving a sliver of no width between.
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

}  // namespace kicad::detail
