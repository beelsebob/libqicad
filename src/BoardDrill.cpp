// Board::exportDrill: a board's holes as Excellon (or Gerber) drill files,
// and the drill report.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/Fabrication.hpp"
#include "Detail/Files.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Excellon.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Gerber.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Project.hpp"

namespace kicad {

    namespace {

        using Options = board::DrillOptions;

        /// What a hole is for, in the order tools are sorted by.
        enum class Purpose {
            ThroughVia,
            PartialVia,
            Backdrill,
            PlatedPad,
            CastellatedPad,
            PressFitPad,
            NonPlatedPad
        };

        /// One drilling operation, in board coordinates.
        struct Hole {
            bool plated = true;
            /// The cutter's diameter.
            double tool = 0.0;
            Purpose purpose = Purpose::PlatedPad;
            Point2d at{};
            /// A slot's two centres; none for a round hole.
            std::optional<std::pair<Point2d, Point2d>> slot{};
            /// The copper span, by stack position: `from` the start, `to` the end, as
            /// drilled (from may be after to for a backdrill from the back).
            std::size_t from = 0;
            std::size_t to = 0;
        };

        /// A file's worth of holes.
        struct Group {
            /// The file's name without its extension, after the base name.
            std::string suffix;
            std::vector<Hole> holes{};
            /// `.FileFunction`'s values.
            std::vector<std::string> function{};
            /// Written even when empty (Excellon).
            bool always = false;
            /// The report's heading.
            std::string heading{};
        };

        /// `n` in a file name: front, back, or inN.
        std::string positionName(std::size_t position, std::size_t layers) {
            if (position == 0) {
                return "front";
            }
            if (position + 1 == layers) {
                return "back";
            }
            return "in" + std::to_string(position);
        }

        /// Every drilling operation of `board`.
        /// The drill of a via whose own is not positive: its effective net
        /// class's `microvia_drill` or `via_drill` (the first of its classes
        /// giving it), else the Default class's, else 0.1 or 0.3 mm.
        double fallbackDrill(const board::ViaItem& via, const Project* project) {
            const bool micro = via.type == board::ViaType::Micro;
            const auto of = [&](const project::NetClass& netClass) {
                return micro ? netClass.microviaDrill : netClass.viaDrill;
            };
            if (project) {
                const auto named = [&](const std::string& name) -> std::optional<double> {
                    for (const auto& netClass : project->netClasses()) {
                        if (netClass.name == name) {
                            return of(netClass);
                        }
                    }
                    return std::nullopt;
                };
                // An effective class of several is named by them, comma-separated: the
                // first giving the drill decides.
                const std::string effective = project->netclass(via.net.value_or(NetName{})).name;
                for (std::size_t start = 0; start <= effective.size();) {
                    const std::size_t comma = std::min(effective.find(',', start), effective.size());
                    if (const auto own = named(effective.substr(start, comma - start))) {
                        return *own;
                    }
                    start = comma + 1;
                }
                if (const auto fallback = named("Default")) {
                    return *fallback;
                }
            }
            return micro ? 0.1 : 0.3;
        }

        std::vector<Hole> holesOf(const Board& board, const std::vector<std::string>& stack, const Project* project) {
            std::vector<Hole> out;
            const auto position = [&](const std::optional<std::string>& layer) -> std::optional<std::size_t> {
                if (!layer) {
                    return std::nullopt;
                }
                const auto found = std::ranges::find(stack, *layer);
                return found == stack.end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - stack.begin()));
            };
            const std::size_t last = stack.empty() ? 0 : stack.size() - 1;
            const auto backdrill = [&](const std::optional<board::LayerSpanDrill>& drill, const Point2d& at) {
                if (!drill || !(drill->size.value_or(0.0) > 0.0)) {
                    return;
                }
                const auto from = position(drill->startLayer);
                const auto to = position(drill->endLayer);
                if (!from || !to) {
                    return;
                }
                out.push_back({false, *drill->size, Purpose::Backdrill, at, std::nullopt, *from, *to});
            };
            for (const board::Item& item : board.items()) {
                if (const auto* via = kicad::getIf<board::ViaItem>(&item)) {
                    const double stored = via->drill.value_or(0.0);
                    const double drill = stored > 0.0 ? stored : fallbackDrill(*via, project);
                    const Point2d at = via->position().position;
                    std::size_t from = 0;
                    std::size_t to = last;
                    if (via->layers) {
                        from = position(via->layers->start).value_or(0);
                        to = position(via->layers->end).value_or(last);
                        if (from > to) {
                            std::swap(from, to);
                        }
                    }
                    if (drill > 0.0) {
                        const Purpose purpose = from == 0 && to == last ? Purpose::ThroughVia : Purpose::PartialVia;
                        out.push_back({true, drill, purpose, at, std::nullopt, from, to});
                    }
                    backdrill(via->backdrill, at);
                    backdrill(via->tertiaryDrill, at);
                    continue;
                }
                const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                if (!footprint) {
                    continue;
                }
                const Matrix3x3d frame = detail::footprintFrame(*footprint);
                for (const auto& child : footprint->footprint.items) {
                    const auto* pad = kicad::getIf<board::PadItem>(&child);
                    if (!pad || !pad->drill) {
                        continue;
                    }
                    const Vector2d size = detail::drillSize(*pad, *footprint);
                    if (!(size.x() > 0.0) && !(size.y() > 0.0)) {
                        continue;
                    }
                    const Matrix3x3d placed = frame * pad->position().matrix();
                    Hole hole;
                    hole.from = 0;
                    hole.to = last;
                    hole.at = geo::transformPoint(placed, Point2d{});
                    hole.plated = pad->type != board::PadType::NonPlatedThroughHole;
                    hole.purpose = !hole.plated                                                      ? Purpose::NonPlatedPad
                                   : pad->property == std::optional(board::PadProperty::Castellated) ? Purpose::CastellatedPad
                                   : pad->property == std::optional(board::PadProperty::Pressfit)    ? Purpose::PressFitPad
                                                                                                     : Purpose::PlatedPad;
                    if (pad->drill->oval && size.x() != size.y()) {
                        hole.tool = std::min(size.x(), size.y());
                        const double half = std::abs(size.x() - size.y()) / 2.0;
                        const Vector2d axis = size.x() > size.y() ? Vector2d{half, 0.0} : Vector2d{0.0, half};
                        const Vector2d along = geo::transformDirection(placed, axis);
                        // The direction keeps the pad's turn; its length is the travel's half.
                        const double length = along.magnitude();
                        const Vector2d step = length > 0.0 ? along * (half / length) : Vector2d{};
                        hole.slot = std::pair{hole.at - step, hole.at + step};
                    } else {
                        hole.tool = size.x();
                    }
                    if (hole.tool > 0.0 || hole.slot) {
                        out.push_back(hole);
                    }
                }
            }
            return out;
        }

        bool before(const Hole& a, const Hole& b) {
            return std::tuple(!a.plated, a.tool, a.purpose, a.at.x(), a.at.y()) < std::tuple(!b.plated, b.tool, b.purpose, b.at.x(), b.at.y());
        }

        /// The tool comment's function values (Excellon), as `Plated,PTH,ViaDrill`.
        std::vector<std::string> toolFunction(const Hole& hole, std::size_t layers) {
            const std::string kind = hole.from == 0 && hole.to + 1 == layers                                                ? "PTH"
                                     : (hole.from == 0 || hole.to + 1 == layers || hole.from + 1 == layers || hole.to == 0) ? "Blind"
                                                                                                                            : "Buried";
            switch (hole.purpose) {
                case Purpose::ThroughVia:
                case Purpose::PartialVia:
                    return {"Plated", kind, "ViaDrill"};
                case Purpose::Backdrill:
                    return {"NonPlated", "Blind", "BackDrill"};
                case Purpose::PlatedPad:
                    return {"Plated", "PTH", "ComponentDrill"};
                case Purpose::CastellatedPad:
                    return {"Plated", "PTH", "CastellatedDrill"};
                case Purpose::PressFitPad:
                    return {"Plated", "PTH", "ComponentDrill", "PressFit"};
                case Purpose::NonPlatedPad:
                    return {"NonPlated", "NPTH", "ComponentDrill"};
            }
            return {};
        }

        std::string joined(const std::vector<std::string>& values) {
            std::string out;
            for (const auto& value : values) {
                out += (out.empty() ? "" : ",") + value;
            }
            return out;
        }

        std::string isoTime(std::chrono::system_clock::time_point when) {
            const std::time_t t = std::chrono::system_clock::to_time_t(when);
            std::tm utc{};
#if defined(_WIN32)
            gmtime_s(&utc, &t);
#else
            gmtime_r(&t, &utc);
#endif
            char buffer[32];
            std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S+00:00", &utc);
            return buffer;
        }

        /// The board's holes grouped into files as `options` asks.
        std::vector<Group> groupsOf(std::vector<Hole> holes, std::size_t layers, bool separate) {
            const std::string all = std::to_string(layers);
            std::vector<Group> out;
            if (separate) {
                out.push_back({"-PTH", {}, {"Plated", "1", all, "PTH"}, true, "Plated through holes"});
                out.push_back({"-NPTH", {}, {"NonPlated", "1", all, "NPTH"}, true, "Non-plated through holes"});
            } else {
                out.push_back({"", {}, {"MixedPlating", "1", all}, true, "Plated and non-plated through holes"});
            }
            std::map<std::pair<std::size_t, std::size_t>, Group> partial;
            std::map<std::pair<std::size_t, std::size_t>, Group> backdrills;
            for (Hole& hole : holes) {
                const bool through = hole.from == 0 && hole.to + 1 == layers;
                if (hole.purpose == Purpose::Backdrill) {
                    auto& group = backdrills[{hole.from, hole.to}];
                    if (group.suffix.empty()) {
                        group.suffix = "_Backdrills_Drill_" + std::to_string(hole.from + 1) + "_" + std::to_string(hole.to + 1);
                        group.function = {
                            "NonPlated", std::to_string(std::min(hole.from, hole.to) + 1), std::to_string(std::max(hole.from, hole.to) + 1), "Blind"};
                        group.heading = "Backdrill from " + std::to_string(hole.from + 1) + " to " + std::to_string(hole.to + 1);
                    }
                    group.holes.push_back(hole);
                } else if (through) {
                    (separate && !hole.plated ? out[1] : out[0]).holes.push_back(hole);
                } else {
                    auto& group = partial[{hole.from, hole.to}];
                    if (group.suffix.empty()) {
                        group.suffix = "-" + positionName(hole.from, layers) + "-" + positionName(hole.to, layers);
                        const bool outer = hole.from == 0 || hole.to + 1 == layers;
                        group.function = {"Plated", std::to_string(hole.from + 1), std::to_string(hole.to + 1), outer ? "Blind" : "Buried"};
                        group.heading = "Plated holes from " + positionName(hole.from, layers) + " to " + positionName(hole.to, layers);
                    }
                    group.holes.push_back(hole);
                }
            }
            for (auto& [span, group] : partial) {
                out.push_back(std::move(group));
            }
            for (auto& [span, group] : backdrills) {
                out.push_back(std::move(group));
            }
            for (Group& group : out) {
                std::ranges::stable_sort(group.holes, before);
            }
            return out;
        }

        /// The tool of each of `holes` (sorted), from 1, and each tool's first hole.
        std::pair<std::vector<int>, std::vector<const Hole*>> toolsOf(const std::vector<Hole>& holes) {
            std::vector<int> tools;
            std::vector<const Hole*> first;
            for (const Hole& hole : holes) {
                if (first.empty() || first.back()->plated != hole.plated || first.back()->tool != hole.tool || first.back()->purpose != hole.purpose) {
                    first.push_back(&hole);
                }
                tools.push_back(static_cast<int>(first.size()));
            }
            return {tools, first};
        }

        std::string excellonFile(const Group& group, std::size_t layers, const Options& options, const Point2d& origin, const std::string& date) {
            const Generator& generator = Generator::currentLibKiCadRw;
            excellon::Writer::Options settings;
            settings.units = options.units == Options::Units::Millimetres ? excellon::Units::Millimetres : excellon::Units::Inches;
            settings.zeros = static_cast<excellon::ZeroFormat>(options.zeros);
            settings.slots = options.ovalFormat == Options::OvalFormat::Alternate ? excellon::SlotMode::Alternate : excellon::SlotMode::Route;
            settings.minimalHeader = options.minimalHeader;
            settings.generator = generator.name + (generator.version ? " " + *generator.version : "");
            settings.creationDate = date;
            settings.headerAttributes = {
                "TF.CreationDate," + date, "TF.GenerationSoftware," + generator.name + "," + generator.name + "," + generator.version.value_or(""),
                "TF.FileFunction," + joined(group.function)};
            excellon::Writer writer(settings);
            const auto [tools, first] = toolsOf(group.holes);
            for (const Hole* hole : first) {
                writer.addTool({hole->tool, {"TA.AperFunction," + joined(toolFunction(*hole, layers))}});
            }
            const auto point = [&](const Point2d& p) {
                const Point2d relative = p - origin;
                return options.mirrorY ? relative : Point2d{relative.x(), -relative.y()};
            };
            for (std::size_t i = 0; i < group.holes.size(); ++i) {
                if (!group.holes[i].slot) {
                    writer.hit(tools[i], point(group.holes[i].at));
                }
            }
            for (std::size_t i = 0; i < group.holes.size(); ++i) {
                if (const auto& slot = group.holes[i].slot; slot && group.holes[i].tool > 0.0) {
                    writer.slot(tools[i], point(slot->first), point(slot->second));
                }
            }
            return writer.finish();
        }

        std::string gerberFile(const Group& group, std::size_t layers, const Options& options, const Point2d& origin, const std::string& date) {
            const Generator& generator = Generator::currentLibKiCadRw;
            gerber::Writer writer({.integerDigits = 4, .decimals = options.gerberPrecision == 6 ? 6 : 5, .x2 = true});
            writer.fileAttribute({".GenerationSoftware", {generator.name, generator.name, generator.version.value_or("")}});
            writer.fileAttribute({".CreationDate", {date}});
            writer.fileAttribute({".SameCoordinates", {"Original"}});
            writer.fileAttribute({".FileFunction", group.function});
            writer.fileAttribute({".FilePolarity", {"Positive"}});
            const auto point = [&](const Point2d& p) {
                return Point2d{p.x() - origin.x(), -(p.y() - origin.y())};
            };
            for (const Hole& hole : group.holes) {
                std::vector<std::string> function = toolFunction(hole, layers);
                function.erase(function.begin(), function.begin() + 2);
                if (hole.purpose == Purpose::NonPlatedPad) {
                    function = {"MechanicalDrill"};
                }
                const int dcode = writer.aperture({gerber::Aperture::Shape::Circle, {hole.tool, hole.tool}, {{".AperFunction", function}}});
                if (hole.slot) {
                    if (hole.tool > 0.0) {
                        writer.line(dcode, geo::Line2d{point(hole.slot->first), point(hole.slot->second)});
                    }
                } else {
                    writer.flash(dcode, point(hole.at));
                }
            }
            return writer.finish();
        }

        std::string reportOf(const std::vector<Group>& groups, const std::vector<std::string>& stack, const Board& board, const Options& options,
                             const std::string& date, const std::vector<std::string>& files) {
            std::string out = "Drill report: " + options.baseName + "\nDate: " + date + "\n\nCopper layers, front to back:\n";
            for (std::size_t i = 0; i < stack.size(); ++i) {
                std::string name = stack[i];
                for (const auto& definition : board.layers()) {
                    if (definition.name == stack[i] && definition.displayName) {
                        name = *definition.displayName;
                    }
                }
                out += "  " + std::to_string(i + 1) + "  " + name + "\n";
            }
            char line[160];
            for (std::size_t g = 0; g < groups.size(); ++g) {
                const Group& group = groups[g];
                if (group.holes.empty() && !group.always) {
                    continue;
                }
                out += "\nFile " + files[g] + ":\n";
                // Plated and non-plated counted apart even in one file, by the
                // file's own tool numbers.
                const auto [tools, first] = toolsOf(group.holes);
                for (const bool plated : {true, false}) {
                    if (std::ranges::none_of(group.holes, [&](const Hole& h) { return h.plated == plated; })) {
                        continue;
                    }
                    out += "  " + (plated ? group.heading : std::string("Non-plated through holes")) + ":\n";
                    std::size_t total = 0;
                    for (std::size_t t = 0; t < first.size(); ++t) {
                        if (first[t]->plated != plated) {
                            continue;
                        }
                        std::size_t count = 0;
                        std::size_t slots = 0;
                        for (std::size_t i = 0; i < group.holes.size(); ++i) {
                            if (tools[i] == static_cast<int>(t + 1)) {
                                ++count;
                                slots += group.holes[i].slot ? 1 : 0;
                            }
                        }
                        total += count;
                        std::snprintf(line, sizeof line, "    tool %zu: %.3f mm (%.4f in), %zu hole%s", t + 1, first[t]->tool, first[t]->tool / 25.4, count,
                                      count == 1 ? "" : "s");
                        out += line;
                        if (slots) {
                            std::snprintf(line, sizeof line, ", %zu of them slot%s", slots, slots == 1 ? "" : "s");
                            out += line;
                        }
                        if (first[t]->purpose == Purpose::CastellatedPad) {
                            out += " (castellated)";
                        } else if (first[t]->purpose == Purpose::PressFitPad) {
                            out += " (press-fit)";
                        }
                        out += "\n";
                    }
                    out += "    total: " + std::to_string(total) + "\n";
                }
            }
            return out;
        }

    }  // namespace

    Result<std::vector<std::filesystem::path>> Board::exportDrill(const std::filesystem::path& directory, const Environment& environment,
                                                                  const board::DrillOptions& options) const {
        if (options.baseName.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "drill export needs the board's base name"});
        }
        if (options.format == Options::Format::Gerber && options.gerberPrecision != 5 && options.gerberPrecision != 6) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Gerber precision must be 5 or 6"});
        }
        const std::vector<std::string> stack = detail::copperStack(*this);
        const bool gerber = options.format == Options::Format::Gerber;
        const std::vector<Group> groups = groupsOf(holesOf(*this, stack, environment.project), stack.size(), gerber || !options.combinePlatedAndNonPlated);
        const Point2d origin = options.origin == Options::Origin::Plot && setup() ? setup()->auxiliaryAxisOrigin.value_or(Point2d{}) : Point2d{};
        const std::string date = isoTime(options.creationDate.value_or(std::chrono::system_clock::now()));
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) {
            return std::unexpected(Error{ErrorCode::IoError, "cannot create " + directory.string() + ": " + error.message()});
        }
        std::vector<std::filesystem::path> written;
        std::vector<std::string> names(groups.size());
        const auto write = [&](const std::string& name, const std::string& text) -> Result<void> {
            const std::filesystem::path path = directory / name;
            if (auto wrote = detail::writeFileAtomically(path, text); !wrote) {
                return std::unexpected(wrote.error());
            }
            written.push_back(path);
            return {};
        };
        for (std::size_t g = 0; g < groups.size(); ++g) {
            const Group& group = groups[g];
            names[g] = options.baseName + group.suffix + (gerber ? "-drl.gbr" : ".drl");
            if (group.holes.empty() && (gerber || !group.always)) {
                continue;
            }
            const std::string text = gerber ? gerberFile(group, stack.size(), options, origin, date) : excellonFile(group, stack.size(), options, origin, date);
            if (auto wrote = write(names[g], text); !wrote) {
                return std::unexpected(wrote.error());
            }
            // A backdrill's compatibility copy, under its pair's name.
            if (!gerber && !group.holes.empty() && group.holes.front().purpose == Purpose::Backdrill) {
                const Hole& hole = group.holes.front();
                const std::string pair =
                    positionName(std::min(hole.from, hole.to), stack.size()) + "-" + positionName(std::max(hole.from, hole.to), stack.size());
                if (auto wrote = write(options.baseName + "-" + pair + "-backdrill.drl", text); !wrote) {
                    return std::unexpected(wrote.error());
                }
            }
        }
        if (options.generateReport) {
            const std::filesystem::path path =
                options.reportFilename ? std::filesystem::path(*options.reportFilename) : directory / (options.baseName + "-drill.rpt");
            if (auto wrote = detail::writeFileAtomically(path, reportOf(groups, stack, *this, options, date, names)); !wrote) {
                return std::unexpected(wrote.error());
            }
            written.push_back(path);
        }
        return written;
    }

}  // namespace kicad
