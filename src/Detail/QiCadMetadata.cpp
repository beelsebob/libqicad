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
#include <utility>
#include <variant>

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
        if (curves.empty() && settings.empty() && polygons.empty()) {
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
        if (!root || (!root->contains(zoneCurves) && !root->contains(zoneSettings) && !root->contains(polygonCurves))) {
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
        if (root->empty()) {
            files.erase(held);
        } else {
            *held = fileOf(*root);
        }
        return out;
    }

}  // namespace qicad::detail
