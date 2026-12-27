/// @file
/// Internal: the metadata file embedded in boards; see QiCadMetadata.hpp.
#include "Detail/QiCadMetadata.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/EmbeddedData.hpp"

namespace qicad::detail {

    namespace {

        using Json = nlohmann::ordered_json;

        constexpr const char* zoneCurves = "zone_curves";
        constexpr const char* polygonCurves = "polygon_curves";
        constexpr const char* sideIndex = "side_index";
        constexpr const char* zoneSettings = "zone_settings";
        constexpr const char* spokeCount = "thermal_spoke_count";
        constexpr const char* hatchGaps = "further_hatch_gaps";
        constexpr const char* viaArrays = "via_arrays";
        constexpr const char* traces = "traces";
        constexpr const char* buses = "buses";
        constexpr const char* busMeanders = "bus_meanders";
        constexpr const char* traceGroups = "trace_groups";
        constexpr const char* traceLengths = "trace_lengths";

        /// What the sides, styles and modes of meanders are called, in the order of their enums.
        constexpr std::array<const char*, 4> sideNames = {"left", "right", "either", "both"};
        constexpr std::array<const char*, 4> styleNames = {"slanted", "slanted_round", "square", "square_round"};
        constexpr std::array<const char*, 5> modeNames = {"at_error", "from_start", "from_end", "centred", "interleaved"};

        /// What the patterns and types of an array of vias are called, in the order of their enums.
        constexpr std::array<const char*, 2> patternNames = {"rectangular", "hexagonal"};
        constexpr std::array<const char*, 4> viaTypeNames = {"through", "blind", "buried", "micro"};

        /// A curve's four points, in order.
        constexpr std::array<Point2d geo::Bezier2d::*, 4> curvePoints = {&geo::Bezier2d::start, &geo::Bezier2d::control1, &geo::Bezier2d::control2,
                                                                       &geo::Bezier2d::end};

        std::string pointKey(std::size_t point, char axis) { return "point_" + std::to_string(point) + "_" + axis; }

        auto metadataFile(std::vector<EmbeddedFileEntry>& files) {
            return std::ranges::find_if(files, [](const EmbeddedFileEntry& entry) {
                const auto* file = std::get_if<EmbeddedFile>(&entry);
                return file && file->name == metadataFileName;
            });
        }

        /// The object `file` holds, if it holds one.
        std::optional<Json> objectIn(const EmbeddedFile& file) {
            const auto contents = embeddedContents(file);
            if (!contents) {
                return std::nullopt;
            }
            Json root = Json::parse(contents->bytes, nullptr, /*allow_exceptions=*/false);
            return root.is_object() ? std::optional(std::move(root)) : std::nullopt;
        }

        /// Spaces make it a whole number of the checksum's 16-byte blocks: KiCad 10 hashes a last block
        /// that is not whole its own way, and drops a file whose checksum is not what it makes it.
        EmbeddedFile fileOf(const Json& root) {
            std::string text = root.dump(-1, ' ', false, Json::error_handler_t::replace);
            text.append((16 - text.size() % 16) % 16, ' ');
            return embeddedFile(std::string(metadataFileName), EmbeddedFileType::Other, text);
        }

        /// The side and curve `entry` holds; none unless it has every member.
        std::optional<std::pair<std::size_t, geo::Bezier2d>> curveIn(const Json& entry) {
            if (!entry.is_object()) {
                return std::nullopt;
            }
            const auto side = entry.find(sideIndex);
            if (side == entry.end() || !side->is_number_unsigned()) {
                return std::nullopt;
            }
            geo::Bezier2d curve;
            for (std::size_t i = 0; i < curvePoints.size(); ++i) {
                const auto x = entry.find(pointKey(i, 'x'));
                const auto y = entry.find(pointKey(i, 'y'));
                if (x == entry.end() || y == entry.end() || !x->is_number() || !y->is_number()) {
                    return std::nullopt;
                }
                const Point2d point{x->get<double>(), y->get<double>()};
                if (!std::isfinite(point.x()) || !std::isfinite(point.y())) {
                    return std::nullopt;
                }
                curve.*curvePoints[i] = point;
            }
            return std::pair(side->get<std::size_t>(), curve);
        }

        Json jsonOf(const ZoneCurves& curves) {
            Json list = Json::array();
            for (std::size_t i = 0; i < curves.curves.size(); ++i) {
                Json entry = {{sideIndex, curves.sides[i]}};
                for (std::size_t k = 0; k < curvePoints.size(); ++k) {
                    const Point2d& point = curves.curves[i].*curvePoints[k];
                    entry[pointKey(k, 'x')] = point.x();
                    entry[pointKey(k, 'y')] = point.y();
                }
                list.push_back(std::move(entry));
            }
            return list;
        }

        /// The curves `list` holds, without what is none.
        ZoneCurves curvesIn(const Json& list) {
            ZoneCurves out;
            if (list.is_array()) {
                for (const Json& entry : list) {
                    if (const auto curve = curveIn(entry)) {
                        out.sides.push_back(curve->first);
                        out.curves.push_back(curve->second);
                    }
                }
            }
            return out;
        }

        /// Gives `zone` the settings `held` has that can be ones.
        void readSettings(const Json& held, ZoneMetadata& zone) {
            if (!held.is_object()) {
                return;
            }
            if (const auto count = held.find(spokeCount); count != held.end() && count->is_number_unsigned()) {
                const auto value = count->get<std::uint64_t>();
                if (value >= 1 && value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                    zone.thermalSpokeCount = static_cast<std::int64_t>(value);
                }
            }
            const auto valid = [](const Json& gap) { return gap.is_number() && std::isfinite(gap.get<double>()) && gap.get<double>() >= 0.0; };
            if (const auto gaps = held.find(hatchGaps); gaps != held.end() && gaps->is_array() && std::ranges::all_of(*gaps, valid)) {
                zone.furtherHatchGaps = gaps->get<std::vector<double>>();
            }
        }

        /// Each loop of `outline`, as a list of its edges.  One that is no line, arc or Bézier is followed by lines.
        Json jsonOf(const geo::BRep2d& outline) {
            Json loops = Json::array();
            for (const auto& loop : outline.loops) {
                Json edges = Json::array();
                const auto add = [&](const geo::BRep2d::Edge& edge) {
                    if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                        edges.push_back({{"line", {line->start.x(), line->start.y(), line->end.x(), line->end.y()}}});
                    } else if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                        edges.push_back({{"arc", {arc->center.x(), arc->center.y(), arc->radius, arc->start.degrees(), arc->sweep.degrees()}}});
                    } else if (const auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                        Json points = Json::array();
                        for (const auto point : curvePoints) {
                            points.push_back((curve->*point).x());
                            points.push_back((curve->*point).y());
                        }
                        edges.push_back({{"bezier", std::move(points)}});
                    } else {
                        return false;
                    }
                    return true;
                };
                for (const auto& edge : loop.edges) {
                    if (!add(edge)) {
                        geo::BRep2d single;
                        single.loops.emplace_back().edges.push_back(edge);
                        for (const auto& flat : single.flattened(0.001).loops) {
                            for (const auto& piece : flat.edges) {
                                add(piece);
                            }
                        }
                    }
                }
                loops.push_back(std::move(edges));
            }
            return loops;
        }

        /// `list` as `count` finite numbers, if it is that.
        std::optional<std::vector<double>> numbersIn(const Json& list, std::size_t count) {
            const auto finite = [](const Json& number) { return number.is_number() && std::isfinite(number.get<double>()); };
            if (!list.is_array() || list.size() != count || !std::ranges::all_of(list, finite)) {
                return std::nullopt;
            }
            return list.get<std::vector<double>>();
        }

        /// The edge `held` holds, if it holds one.
        std::optional<geo::BRep2d::Edge> edgeIn(const Json& held) {
            if (!held.is_object() || held.size() != 1) {
                return std::nullopt;
            }
            const std::string& kind = held.begin().key();
            const Json& value = held.begin().value();
            if (kind == "line") {
                if (const auto n = numbersIn(value, 4)) {
                    return geo::Line2d{{(*n)[0], (*n)[1]}, {(*n)[2], (*n)[3]}};
                }
            } else if (kind == "arc") {
                if (const auto n = numbersIn(value, 5); n && (*n)[2] > 0.0) {
                    return geo::Arc2d{{(*n)[0], (*n)[1]}, (*n)[2], geo::Angled::degrees((*n)[3]), geo::Angled::degrees((*n)[4])};
                }
            } else if (kind == "bezier") {
                if (const auto n = numbersIn(value, 8)) {
                    return geo::Bezier2d{{(*n)[0], (*n)[1]}, {(*n)[2], (*n)[3]}, {(*n)[4], (*n)[5]}, {(*n)[6], (*n)[7]}};
                }
            }
            return std::nullopt;
        }

        /// The outline `held` holds; none unless every edge is one, and every loop is closed.
        std::optional<geo::BRep2d> outlineIn(const Json& held) {
            if (!held.is_array() || held.empty()) {
                return std::nullopt;
            }
            geo::BRep2d out;
            for (const Json& loop : held) {
                if (!loop.is_array() || loop.empty()) {
                    return std::nullopt;
                }
                auto& edges = out.loops.emplace_back().edges;
                for (const Json& each : loop) {
                    auto edge = edgeIn(each);
                    if (!edge) {
                        return std::nullopt;
                    }
                    edges.push_back(std::move(*edge));
                }
            }
            return out.closed(1e-3) ? std::optional(std::move(out)) : std::nullopt;
        }

        Json jsonOf(const ViaArrayMetadata& held) {
            const board::ViaArray& array = *held.array;
            Json out = {
                {"pattern", patternNames.at(static_cast<std::size_t>(array.pattern))},
                {"first", {array.first.x(), array.first.y()}},
                {"offset", {array.offset.x(), array.offset.y()}},
                {"rotation", array.rotation},
                {"type", viaTypeNames.at(static_cast<std::size_t>(array.type))},
                {"size", array.size},
                {"drill", array.drill},
            };
            if (array.layers) {
                out["layers"] = {array.layers->start, array.layers->end};
            }
            out["net"] = array.net;
            out["outline"] = jsonOf(array.outline);
            Json vias = Json::object();
            for (const auto& [uuid, at] : held.vias) {
                // To the nanometre the board's own file has them to.
                vias[uuid] = {std::round(at.x() * 1e6) / 1e6, std::round(at.y() * 1e6) / 1e6};
            }
            out["vias"] = std::move(vias);
            return out;
        }

        /// Gives `out` what `held` holds of an array, if it is all there.
        void readViaArray(const Json& held, ViaArrayMetadata& out) {
            if (!held.is_object()) {
                return;
            }
            const auto member = [&](const char* name) {
                const auto found = held.find(name);
                return found == held.end() ? Json() : *found;
            };
            const auto named = [&]<typename Enum, std::size_t count>(const char* name, const std::array<const char*, count>& names, Enum& to) {
                const Json value = member(name);
                const auto at = std::ranges::find_if(names, [&](const char* each) { return value == each; });
                to = static_cast<Enum>(at - names.begin());
                return at != names.end();
            };
            board::ViaArray array;
            const auto first = numbersIn(member("first"), 2);
            const auto offset = numbersIn(member("offset"), 2);
            const auto numbers = numbersIn(Json::array({member("rotation"), member("size"), member("drill")}), 3);
            auto outline = outlineIn(member("outline"));
            const Json net = member("net");
            const Json vias = member("vias");
            if (!named("pattern", patternNames, array.pattern) || !named("type", viaTypeNames, array.type) || !first || !offset || !numbers ||
                !outline || !net.is_string() || !vias.is_object() || (*numbers)[1] <= 0.0 || (*numbers)[2] <= 0.0) {
                return;
            }
            // One that is nothing would lay out vias without end.
            const bool hexagonal = array.pattern == board::ViaArrayPattern::Hexagonal;
            if ((*offset)[0] <= 0.0 || (!hexagonal && (*offset)[1] <= 0.0)) {
                return;
            }
            array.first = {(*first)[0], (*first)[1]};
            array.offset = {(*offset)[0], (*offset)[1]};
            array.rotation = (*numbers)[0];
            array.size = (*numbers)[1];
            array.drill = (*numbers)[2];
            array.outline = std::move(*outline);
            array.net = net.get<std::string>();
            if (const Json layers = member("layers"); layers.is_array() && layers.size() == 2 && layers[0].is_string() && layers[1].is_string()) {
                array.layers = board::ViaLayers{layers[0].get<std::string>(), layers[1].get<std::string>()};
            }
            for (const auto& [uuid, at] : vias.items()) {
                const auto place = numbersIn(at, 2);
                if (!place) {
                    return;
                }
                out.vias.emplace_back(uuid, Point2d{(*place)[0], (*place)[1]});
            }
            out.array = std::move(array);
        }

        Json jsonOf(const board::BusMeanders& meanders) {
            return {{"furthest", meanders.furthest},
                    {"longest", meanders.longest},
                    {"shortest", meanders.shortest},
                    {"sides", sideNames.at(static_cast<std::size_t>(meanders.sides))},
                    {"style", styleNames.at(static_cast<std::size_t>(meanders.style))},
                    {"mode", modeNames.at(static_cast<std::size_t>(meanders.mode))}};
        }

        /// What `held`, an object, has of meanders, the rest as usual.
        board::BusMeanders meandersIn(const Json& held) {
            board::BusMeanders meanders;
            const auto number = [&](const char* name, double& into) {
                if (const auto found = held.find(name); found != held.end() && found->is_number()) {
                    if (const double given = found->get<double>(); std::isfinite(given) && given > 0) {
                        into = given;
                    }
                }
            };
            const auto named = [&](const char* name, const auto& names, auto& into) {
                if (const auto found = held.find(name); found != held.end() && found->is_string()) {
                    if (const auto at = std::ranges::find(names, found->get<std::string>()); at != names.end()) {
                        into = static_cast<std::remove_reference_t<decltype(into)>>(at - names.begin());
                    }
                }
            };
            number("furthest", meanders.furthest);
            number("longest", meanders.longest);
            number("shortest", meanders.shortest);
            named("sides", sideNames, meanders.sides);
            named("style", styleNames, meanders.style);
            named("mode", modeNames, meanders.mode);
            return meanders;
        }

        /// The numbers of how traces are matched that may be missing, by what each is called.
        constexpr std::array<std::pair<const char*, std::optional<double> board::LengthMatching::*>, 4> matchingNumbers = {{
            {"length", &board::LengthMatching::length},
            {"within", &board::LengthMatching::within},
            {"least_separation", &board::LengthMatching::leastSeparation},
            {"most_separation", &board::LengthMatching::mostSeparation},
        }};

        Json jsonOf(const board::LengthMatching& matching) {
            Json out = Json::object();
            for (const auto& [name, number] : matchingNumbers) {
                if (matching.*number) {
                    out[name] = *(matching.*number);
                }
            }
            if (matching.meanders != board::BusMeanders{}) {
                out["meanders"] = jsonOf(matching.meanders);
            }
            return out;
        }

        board::LengthMatching matchingIn(const Json& held) {
            board::LengthMatching matching;
            for (const auto& [name, number] : matchingNumbers) {
                if (const auto found = held.find(name); found != held.end() && found->is_number()) {
                    if (const double given = found->get<double>(); std::isfinite(given) && given >= 0) {
                        matching.*number = given;
                    }
                }
            }
            if (const auto meanders = held.find("meanders"); meanders != held.end() && meanders->is_object()) {
                matching.meanders = meandersIn(*meanders);
            }
            return matching;
        }

    }  // namespace

    std::vector<EmbeddedFileEntry> withMetadata(std::vector<EmbeddedFileEntry> files, const BoardFileMetadata& metadata) {
        Json curves = Json::object();
        Json settings = Json::object();
        for (const ZoneMetadata& zone : metadata.zones) {
            if (!zone.curves.curves.empty()) {
                curves[zone.uuid] = jsonOf(zone.curves);
            }
            Json own = Json::object();
            if (zone.thermalSpokeCount) {
                own[spokeCount] = *zone.thermalSpokeCount;
            }
            if (!zone.furtherHatchGaps.empty()) {
                own[hatchGaps] = zone.furtherHatchGaps;
            }
            if (!own.empty()) {
                settings[zone.uuid] = std::move(own);
            }
        }
        Json polygons = Json::object();
        for (const PolygonMetadata& polygon : metadata.polygons) {
            if (!polygon.curves.curves.empty()) {
                polygons[polygon.uuid] = jsonOf(polygon.curves);
            }
        }
        Json arrays = Json::object();
        for (const ViaArrayMetadata& array : metadata.viaArrays) {
            if (array.array) {
                arrays[array.uuid] = jsonOf(array);
            }
        }
        if (curves.empty() && settings.empty() && polygons.empty() && arrays.empty() && metadata.traces.empty() && metadata.groups.empty() &&
            metadata.lengths.empty()) {
            return files;
        }
        const auto held = metadataFile(files);
        Json root = Json::object();
        if (held != files.end()) {
            root = objectIn(std::get<EmbeddedFile>(*held)).value_or(Json::object());
        }
        if (!curves.empty()) {
            root[zoneCurves] = std::move(curves);
        }
        if (!settings.empty()) {
            root[zoneSettings] = std::move(settings);
        }
        if (!polygons.empty()) {
            root[polygonCurves] = std::move(polygons);
        }
        if (!arrays.empty()) {
            root[viaArrays] = std::move(arrays);
        }
        if (!metadata.traces.empty()) {
            root[traces] = metadata.traces;
        }
        for (const auto& [name, all] : {std::pair(traceGroups, &metadata.groups), std::pair(traceLengths, &metadata.lengths)}) {
            for (const auto& [uuid, matching] : *all) {
                root[name][uuid] = jsonOf(matching);
            }
        }
        if (held != files.end()) {
            *held = fileOf(root);
        } else {
            files.emplace_back(fileOf(root));
        }
        return files;
    }

    BoardFileMetadata takeMetadata(std::vector<EmbeddedFileEntry>& files) {
        BoardFileMetadata out;
        const auto held = metadataFile(files);
        if (held == files.end()) {
            return out;
        }
        auto root = objectIn(std::get<EmbeddedFile>(*held));
        if (!root || std::ranges::none_of(std::array{zoneCurves, zoneSettings, polygonCurves, viaArrays, traces, buses, busMeanders, traceGroups, traceLengths},
                                         [&](const char* name) { return root->contains(name); })) {
            return out;
        }
        // Each member of the object named `name`, with what it is for, of those in `all`; then without the object.
        const auto take = [&](const char* name, auto& all, const auto& read) {
            const auto members = root->find(name);
            if (members == root->end()) {
                return;
            }
            if (members->is_object()) {
                for (const auto& [uuid, value] : members->items()) {
                    auto own = std::ranges::find_if(all, [&](const auto& each) { return each.uuid == uuid; });
                    if (own == all.end()) {
                        own = all.emplace(all.end());
                        own->uuid = uuid;
                    }
                    read(value, *own);
                }
            }
            root->erase(members);
        };
        take(zoneCurves, out.zones, [](const Json& value, ZoneMetadata& zone) { zone.curves = curvesIn(value); });
        take(zoneSettings, out.zones, readSettings);
        take(polygonCurves, out.polygons, [](const Json& value, PolygonMetadata& polygon) { polygon.curves = curvesIn(value); });
        take(viaArrays, out.viaArrays, readViaArray);
        const auto takeLists = [&](const char* name, std::vector<std::vector<std::string>>& into) {
            const auto lists = root->find(name);
            if (lists == root->end()) {
                return;
            }
            if (lists->is_array()) {
                for (const Json& list : *lists) {
                    if (list.is_array() && std::ranges::all_of(list, [](const Json& uuid) { return uuid.is_string(); })) {
                        into.push_back(list.get<std::vector<std::string>>());
                    }
                }
            }
            root->erase(lists);
        };
        takeLists(traces, out.traces);
        takeLists(buses, out.buses);
        const auto takeEach = [&](const char* name, auto& into, const auto& read) {
            const auto all = root->find(name);
            if (all == root->end()) {
                return;
            }
            if (all->is_object()) {
                for (const auto& [uuid, value] : all->items()) {
                    if (value.is_object()) {
                        into[uuid] = read(value);
                    }
                }
            }
            root->erase(all);
        };
        takeEach(busMeanders, out.busMeanders, meandersIn);
        takeEach(traceGroups, out.groups, matchingIn);
        takeEach(traceLengths, out.lengths, matchingIn);
        if (root->empty()) {
            files.erase(held);
        } else {
            *held = fileOf(*root);
        }
        return out;
    }

}  // namespace qicad::detail
