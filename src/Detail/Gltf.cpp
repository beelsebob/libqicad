#include "Detail/Gltf.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

#include "Detail/ImageMean.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/StepFusion.hpp"
#include "Detail/Triangulation.hpp"

namespace kicad::detail::gltf {

    namespace {

        using geo::BRep2d;
        using Edge = BRep2d::Edge;

        /// One part's triangles: three floats a point for positions and normals.
        struct Mesh {
            std::vector<float> positions;
            std::vector<float> normals;
            std::vector<std::uint32_t> indices;

            [[nodiscard]] std::uint32_t vertices() const { return static_cast<std::uint32_t>(positions.size() / 3); }

            void add(const Point2d& at, double z, double nx, double ny, double nz) {
                positions.push_back(static_cast<float>(at.x()));
                positions.push_back(static_cast<float>(at.y()));
                positions.push_back(static_cast<float>(z));
                normals.push_back(static_cast<float>(nx));
                normals.push_back(static_cast<float>(ny));
                normals.push_back(static_cast<float>(nz));
            }
        };

        /// Points along an edge, from its start to its end, and the way out of
        /// the solid there, at right angles to the right of the way it runs
        /// (the solid lying on its left).
        struct Samples {
            std::vector<Point2d> points;
            std::vector<Vector2d> outward;
        };

        /// `edge` divided as BRep::flattened() divides it for `maxError`, evenly
        /// along it.
        Samples sampled(const Edge& edge, double maxError) {
            std::size_t pieces = 1;
            if (!std::holds_alternative<geo::Line<2, double>>(edge)) {
                BRep2d one;
                one.loops.push_back(BRep2d::Loop{{edge}});
                pieces = std::max<std::size_t>(1, one.flattened(maxError).loops.front().edges.size());
            }
            const Point2d start = BRep2d::startPoint(edge);
            const Point2d end = BRep2d::endPoint(edge);
            const Vector2d chord = end - start;
            Samples out;
            out.points.reserve(pieces + 1);
            out.outward.reserve(pieces + 1);
            for (std::size_t k = 0; k <= pieces; ++k) {
                const double s = static_cast<double>(k) / static_cast<double>(pieces);
                out.points.push_back(k == 0 ? start : k == pieces ? end : BRep2d::pointAlong(edge, s));
                Vector2d way = BRep2d::runningAt(edge, s);
                if (!(way.magnitude() > 1e-12)) {
                    way = chord;
                }
                const double length = way.magnitude();
                out.outward.push_back(length > 0.0 ? Vector2d{way.y() / length, -way.x() / length} : Vector2d{0.0, 0.0});
            }
            return out;
        }

        /// The surface `samples` sweep from `bottom` up to `top`, facing out.
        void addSide(const Samples& samples, double bottom, double top, Mesh& mesh) {
            if (samples.points.size() < 2 || !(top > bottom)) {
                return;
            }
            for (std::size_t k = 0; k + 1 < samples.points.size(); ++k) {
                if (samples.points[k] == samples.points[k + 1]) {
                    continue;
                }
                const std::uint32_t base = mesh.vertices();
                for (const std::size_t i : {k, k + 1}) {
                    const Vector2d& n = samples.outward[i];
                    mesh.add(samples.points[i], bottom, n.x(), n.y(), 0.0);
                    mesh.add(samples.points[i], top, n.x(), n.y(), 0.0);
                }
                // Bottom then top at k, then at k + 1.
                mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 3, base, base + 3, base + 1});
            }
        }

        double signedArea(const std::vector<Point2d>& loop) {
            double twice = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2d& a = loop[i];
                const Point2d& b = loop[(i + 1) % loop.size()];
                twice += a.x() * b.y() - b.x() * a.y();
            }
            return twice / 2.0;
        }

        /// The flat face `loops` bound at height `z`, facing up or down: the
        /// largest loop its outline, the rest its holes, whichever way each
        /// turns.
        void addFlat(std::vector<std::vector<Point2d>> loops, double z, bool up, Mesh& mesh) {
            std::erase_if(loops, [](const std::vector<Point2d>& loop) { return loop.size() < 3; });
            if (loops.empty()) {
                return;
            }
            std::size_t outer = 0;
            std::vector<double> areas;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                areas.push_back(signedArea(loops[i]));
                if (std::abs(areas[i]) > std::abs(areas[outer])) {
                    outer = i;
                }
            }
            for (std::size_t i = 0; i < loops.size(); ++i) {
                if ((i == outer) != (areas[i] > 0.0)) {
                    std::ranges::reverse(loops[i]);
                }
            }
            const auto triangles = triangulated(loops);
            const std::uint32_t base = mesh.vertices();
            for (const auto& loop : loops) {
                for (const Point2d& point : loop) {
                    mesh.add(point, z, 0.0, 0.0, up ? 1.0 : -1.0);
                }
            }
            for (const auto& [a, b, c] : triangles) {
                if (up) {
                    mesh.indices.insert(mesh.indices.end(), {base + a, base + b, base + c});
                } else {
                    mesh.indices.insert(mesh.indices.end(), {base + a, base + c, base + b});
                }
            }
        }

        /// `prism`: its region at the bottom and top, each loop's edges swept between.
        void addPrism(const step::Prism& prism, double maxError, Mesh& mesh) {
            std::vector<std::vector<Point2d>> loops;
            for (const auto& loop : prism.region.loops) {
                std::vector<Point2d>& points = loops.emplace_back();
                for (const Edge& edge : loop.edges) {
                    const Samples samples = sampled(edge, maxError);
                    points.insert(points.end(), samples.points.begin(), samples.points.end() - 1);
                    addSide(samples, prism.bottom, prism.top, mesh);
                }
            }
            addFlat(loops, prism.top, true, mesh);
            addFlat(std::move(loops), prism.bottom, false, mesh);
        }

        /// `shell`'s faces: each flat one from its edges, each side the curve it sweeps.
        void addShell(const step::Shell& shell, double maxError, Mesh& mesh) {
            std::vector<std::optional<Samples>> edges(shell.edges.size());
            const auto edgeSamples = [&](std::size_t e) -> const Samples* {
                if (!shell.edges[e].curve) {
                    return nullptr;
                }
                if (!edges[e]) {
                    edges[e] = sampled(*shell.edges[e].curve, maxError);
                }
                return &*edges[e];
            };
            for (const step::Shell::Face& face : shell.faces) {
                if (face.side) {
                    addSide(sampled(*face.side, maxError), face.bottom, face.top, mesh);
                    continue;
                }
                std::vector<std::vector<Point2d>> loops;
                for (const auto& loop : face.loops) {
                    std::vector<Point2d>& points = loops.emplace_back();
                    for (const step::Shell::Use& use : loop) {
                        const Samples* samples = edgeSamples(use.edge);
                        if (!samples) {
                            continue;
                        }
                        if (use.forward) {
                            points.insert(points.end(), samples->points.begin(), samples->points.end() - 1);
                        } else {
                            points.insert(points.end(), samples->points.rbegin(), samples->points.rend() - 1);
                        }
                    }
                }
                addFlat(std::move(loops), face.bottom, face.up, mesh);
            }
        }

        Mesh meshOf(const step::Part& part, double maxError) {
            Mesh mesh;
            if (part.fused) {
                const step::Fused fused = step::fused(part.solids);
                for (const step::Shell& shell : fused.shells) {
                    addShell(shell, maxError, mesh);
                }
                for (const step::Prism& prism : fused.prisms) {
                    addPrism(prism, maxError, mesh);
                }
            } else {
                for (const step::Prism& prism : part.solids) {
                    addPrism(prism, maxError, mesh);
                }
            }
            return mesh;
        }

        // --- JSON -------------------------------------------------------------------

        std::string jsonString(std::string_view text) {
            std::string out = "\"";
            for (const char c : text) {
                switch (c) {
                case '"':
                    out += "\\\"";
                    break;
                case '\\':
                    out += "\\\\";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    } else {
                        out += c;
                    }
                }
            }
            return out + "\"";
        }

        std::string number(double value) {
            if (!std::isfinite(value)) {
                return "0";
            }
            return std::format("{}", value);
        }

        void appendLittle(std::vector<std::uint8_t>& out, std::uint32_t value) {
            for (int shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<std::uint8_t>(value >> shift));
            }
        }

        template <typename T>
        void appendValues(std::vector<std::uint8_t>& out, const std::vector<T>& values) {
            static_assert(sizeof(T) == 4);
            out.reserve(out.size() + values.size() * 4);
            for (const T value : values) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, &value, 4);
                appendLittle(out, bits);
            }
        }

        /// A material's look, as materials are told apart.
        using Look = std::tuple<std::string, double, double, double, double, double, double>;

        step::Pbr pbrOf(const step::Part& part) {
            if (part.pbr) {
                return *part.pbr;
            }
            step::Pbr out;
            out.albedo = part.appearance.colour;
            out.alpha = 1.0 - part.appearance.transparency;
            return out;
        }

    }  // namespace

    std::vector<std::uint8_t> write(const step::Model& model, double maxError, bool binary) {
        std::vector<std::uint8_t> buffer;
        std::vector<std::string> nodes;
        std::vector<std::vector<std::size_t>> children;
        std::vector<std::string> meshes;
        std::vector<std::string> accessors;
        std::vector<std::string> views;
        std::vector<std::string> materials;
        std::map<Look, std::size_t> materialOf;
        std::map<std::vector<std::string>, std::size_t> folders;

        // The model's node: millimetres to metres, z up to y up.
        nodes.push_back(std::format("{{\"name\":{},\"matrix\":[0.001,0,0,0,0,0,-0.001,0,0,0.001,0,0,0,0,0,1]", jsonString(model.name)));
        children.emplace_back();
        const auto newNode = [&](std::string text, std::size_t parent) {
            nodes.push_back(std::move(text));
            children.emplace_back();
            children[parent].push_back(nodes.size() - 1);
            return nodes.size() - 1;
        };
        // The node of folder `path`, made with those it lies in as needed.
        const auto folderNode = [&](this const auto& self, const std::vector<std::string>& path) -> std::size_t {
            if (path.empty()) {
                return 0;
            }
            if (const auto found = folders.find(path); found != folders.end()) {
                return found->second;
            }
            const std::size_t parent = self(std::vector<std::string>(path.begin(), path.end() - 1));
            const std::size_t made = newNode(std::format("{{\"name\":{}", jsonString(path.back())), parent);
            folders.emplace(path, made);
            return made;
        };
        const auto view = [&](std::size_t offset, std::size_t length, int target) {
            views.push_back(std::format("{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{},\"target\":{}}}", offset, length, target));
            return views.size() - 1;
        };

        for (const step::Part& part : model.parts) {
            if (part.solids.empty()) {
                continue;
            }
            const Mesh mesh = meshOf(part, maxError);
            if (mesh.indices.empty()) {
                continue;
            }
            // Its material.
            const step::Pbr pbr = pbrOf(part);
            const std::string materialName = part.material.value_or(part.name);
            const Look look{materialName, pbr.albedo.red, pbr.albedo.green, pbr.albedo.blue, pbr.alpha, pbr.roughness, pbr.metallic};
            auto [found, added] = materialOf.try_emplace(look, materials.size());
            if (added) {
                const bool blend = pbr.alpha < 1.0;
                materials.push_back(std::format("{{\"name\":{},\"pbrMetallicRoughness\":{{\"baseColorFactor\":[{},{},{},{}],\"metallicFactor\":{},"
                                                "\"roughnessFactor\":{}}}{}}}",
                                                jsonString(materialName), number(srgbToLinear(std::clamp(pbr.albedo.red, 0.0, 1.0))),
                                                number(srgbToLinear(std::clamp(pbr.albedo.green, 0.0, 1.0))),
                                                number(srgbToLinear(std::clamp(pbr.albedo.blue, 0.0, 1.0))), number(std::clamp(pbr.alpha, 0.0, 1.0)),
                                                number(std::clamp(pbr.metallic, 0.0, 1.0)), number(std::clamp(pbr.roughness, 0.0, 1.0)),
                                                blend ? ",\"alphaMode\":\"BLEND\"" : ""));
            }
            // Its buffers: positions, normals and indices, each 4-byte aligned.
            std::array<float, 3> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
            std::array<float, 3> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
            for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
                low[i % 3] = std::min(low[i % 3], mesh.positions[i]);
                high[i % 3] = std::max(high[i % 3], mesh.positions[i]);
            }
            const std::size_t count = mesh.vertices();
            std::size_t offset = buffer.size();
            appendValues(buffer, mesh.positions);
            const std::size_t positions = view(offset, buffer.size() - offset, 34962);
            accessors.push_back(std::format("{{\"bufferView\":{},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\",\"min\":[{},{},{}],\"max\":[{},{},{}]}}",
                                            positions, count, number(low[0]), number(low[1]), number(low[2]), number(high[0]), number(high[1]),
                                            number(high[2])));
            const std::size_t positionAccessor = accessors.size() - 1;
            offset = buffer.size();
            appendValues(buffer, mesh.normals);
            const std::size_t normals = view(offset, buffer.size() - offset, 34962);
            accessors.push_back(std::format("{{\"bufferView\":{},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\"}}", normals, count));
            const std::size_t normalAccessor = accessors.size() - 1;
            offset = buffer.size();
            appendValues(buffer, mesh.indices);
            const std::size_t indices = view(offset, buffer.size() - offset, 34963);
            accessors.push_back(std::format("{{\"bufferView\":{},\"componentType\":5125,\"count\":{},\"type\":\"SCALAR\"}}", indices, mesh.indices.size()));
            const std::size_t indexAccessor = accessors.size() - 1;
            meshes.push_back(std::format("{{\"name\":{},\"primitives\":[{{\"attributes\":{{\"POSITION\":{},\"NORMAL\":{}}},\"indices\":{},\"material\":{},\"mode\":4}}]}}",
                                         jsonString(part.name), positionAccessor, normalAccessor, indexAccessor, found->second));
            // Its node.
            std::string node = std::format("{{\"name\":{},\"mesh\":{}", jsonString(part.name), meshes.size() - 1);
            std::vector<std::string> extras;
            if (part.material) {
                extras.push_back(std::format("\"material\":{}", jsonString(*part.material)));
            }
            if (part.density) {
                extras.push_back(std::format("\"density\":{}", number(*part.density)));
            }
            if (!extras.empty()) {
                node += ",\"extras\":{";
                for (std::size_t i = 0; i < extras.size(); ++i) {
                    node += (i ? "," : "") + extras[i];
                }
                node += "}";
            }
            newNode(std::move(node), folderNode(part.folder));
        }

        // The JSON.
        const auto list = [](const std::vector<std::string>& items) {
            std::string out = "[";
            for (std::size_t i = 0; i < items.size(); ++i) {
                out += (i ? "," : "") + items[i];
            }
            return out + "]";
        };
        std::vector<std::string> closedNodes;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            std::string node = nodes[i];
            if (!children[i].empty()) {
                node += ",\"children\":[";
                for (std::size_t k = 0; k < children[i].size(); ++k) {
                    node += std::format("{}{}", k ? "," : "", children[i][k]);
                }
                node += "]";
            }
            closedNodes.push_back(node + "}");
        }
        std::string json = std::format("{{\"asset\":{{\"version\":\"2.0\",\"generator\":\"libkicad_rw\"}},\"scene\":0,\"scenes\":[{{\"name\":{},\"nodes\":[0]}}],\"nodes\":{}",
                                       jsonString(model.name), list(closedNodes));
        if (!meshes.empty()) {
            json += std::format(",\"meshes\":{},\"materials\":{},\"accessors\":{},\"bufferViews\":{}", list(meshes), list(materials), list(accessors), list(views));
            if (binary) {
                json += std::format(",\"buffers\":[{{\"byteLength\":{}}}]", buffer.size());
            } else {
                json += std::format(",\"buffers\":[{{\"byteLength\":{},\"uri\":\"data:application/octet-stream;base64,{}\"}}]", buffer.size(),
                                    encodeBase64(std::span<const unsigned char>(buffer.data(), buffer.size())));
            }
        }
        json += "}";

        if (!binary) {
            return std::vector<std::uint8_t>(json.begin(), json.end());
        }
        // A binary file: its header, then the JSON chunk padded with spaces and
        // the buffer's padded with zeros, each to four bytes.
        while (json.size() % 4 != 0) {
            json += ' ';
        }
        while (buffer.size() % 4 != 0) {
            buffer.push_back(0);
        }
        const std::size_t total = 12 + 8 + json.size() + (buffer.empty() ? 0 : 8 + buffer.size());
        std::vector<std::uint8_t> out;
        out.reserve(total);
        appendLittle(out, 0x46546C67u);  // "glTF"
        appendLittle(out, 2);
        appendLittle(out, static_cast<std::uint32_t>(total));
        appendLittle(out, static_cast<std::uint32_t>(json.size()));
        appendLittle(out, 0x4E4F534Au);  // "JSON"
        out.insert(out.end(), json.begin(), json.end());
        if (!buffer.empty()) {
            appendLittle(out, static_cast<std::uint32_t>(buffer.size()));
            appendLittle(out, 0x004E4942u);  // "BIN"
            out.insert(out.end(), buffer.begin(), buffer.end());
        }
        return out;
    }

}  // namespace kicad::detail::gltf
