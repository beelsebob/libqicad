/// @file
/// A prototype's demonstration (docs/SolderReflow.md): solder reflowed on a
/// lone pad, on a chip resistor's ends and round a through-hole pin, found by
/// SolderReflow.hpp, checked, and written as a glTF scene with the pads, board
/// and parts it stands on.
///
///     qicad_solder_reflow [out.glb]

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

#include "Detail/SolderReflow.hpp"

using qicad::Point2d;
using qicad::Vector3d;
namespace reflow = qicad::detail::reflow;

namespace {

    constexpr double degrees = std::numbers::pi / 180.0;

    // --- a scene of meshes --------------------------------------------------------

    struct Material {
        std::string name;
        std::array<double, 4> colour;  // linear
        double metallic = 0.0;
        double roughness = 0.5;
    };

    struct Mesh {
        std::string name;
        std::size_t material = 0;
        std::vector<Vector3d> positions;
        std::vector<Vector3d> normals;
        std::vector<std::uint32_t> indices;
    };

    /// A surface with smooth normals (each vertex's the area-weighted mean of
    /// its triangles').
    Mesh smoothMesh(std::string name, std::size_t material, const reflow::Surface& surface) {
        Mesh mesh{std::move(name), material, surface.points, std::vector<Vector3d>(surface.points.size(), Vector3d{0.0, 0.0, 0.0}), {}};
        for (const auto& t : surface.triangles) {
            const Vector3d n = (surface.points[t[1]] - surface.points[t[0]]).cross(surface.points[t[2]] - surface.points[t[0]]);
            for (const auto i : t) {
                mesh.normals[i] += n;
                mesh.indices.push_back(i);
            }
        }
        for (Vector3d& n : mesh.normals) {
            n.normalise();
        }
        return mesh;
    }

    /// `mesh` moved by `offset` and, with `mirror`, reflected in x = 0.
    reflow::Surface placed(reflow::Surface surface, Vector3d offset, bool mirror = false) {
        for (Vector3d& p : surface.points) {
            if (mirror) {
                p.x() = -p.x();
            }
            p += offset;
        }
        if (mirror) {
            for (auto& t : surface.triangles) {
                std::swap(t[1], t[2]);
            }
        }
        return surface;
    }

    /// A flat-shaded prism over the polygon `outline` (anticlockwise) from
    /// `bottom` to `top`.
    void addPrism(Mesh& mesh, const std::vector<Point2d>& outline, double bottom, double top) {
        const auto face = [&](std::vector<Vector3d> corners, Vector3d normal) {
            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (const Vector3d& p : corners) {
                mesh.positions.push_back(p);
                mesh.normals.push_back(normal);
            }
            for (std::uint32_t k = 1; k + 1 < corners.size(); ++k) {
                mesh.indices.insert(mesh.indices.end(), {base, base + k, base + k + 1});
            }
        };
        std::vector<Vector3d> up;
        std::vector<Vector3d> down;
        for (const Point2d& p : outline) {
            up.push_back(Vector3d{p.x(), p.y(), top});
            down.insert(down.begin(), Vector3d{p.x(), p.y(), bottom});
        }
        face(up, Vector3d{0.0, 0.0, 1.0});
        face(down, Vector3d{0.0, 0.0, -1.0});
        for (std::size_t k = 0; k < outline.size(); ++k) {
            const Point2d& a = outline[k];
            const Point2d& b = outline[(k + 1) % outline.size()];
            const Vector3d n = Vector3d{b.y() - a.y(), a.x() - b.x(), 0.0}.normalised();
            face({Vector3d{a.x(), a.y(), bottom}, Vector3d{b.x(), b.y(), bottom}, Vector3d{b.x(), b.y(), top}, Vector3d{a.x(), a.y(), top}}, n);
        }
    }

    std::vector<Point2d> rectangle(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

    /// A rectangle with rounded corners, as a polygon whose arcs stray no
    /// more than `error`.
    std::vector<Point2d> roundRectangle(Point2d centre, double width, double height, double radius, double error) {
        std::vector<Point2d> out;
        const int steps = std::max(2, static_cast<int>(std::ceil((std::numbers::pi / 2.0) / (2.0 * std::acos(1.0 - error / radius)))));
        const std::array<Point2d, 4> corners{Point2d{width / 2 - radius, -height / 2 + radius}, Point2d{width / 2 - radius, height / 2 - radius},
                                             Point2d{-width / 2 + radius, height / 2 - radius}, Point2d{-width / 2 + radius, -height / 2 + radius}};
        for (int c = 0; c < 4; ++c) {
            const double start = -std::numbers::pi / 2.0 + c * std::numbers::pi / 2.0;
            for (int k = 0; k <= steps; ++k) {
                const double a = start + (std::numbers::pi / 2.0) * k / steps;
                out.push_back(centre + corners[static_cast<std::size_t>(c)] + Point2d{radius * std::cos(a), radius * std::sin(a)});
            }
        }
        return out;
    }

    std::vector<Point2d> circle(Point2d centre, double radius, double error) {
        const int steps = std::max(8, static_cast<int>(std::ceil(std::numbers::pi / std::acos(1.0 - error / radius))));
        std::vector<Point2d> out;
        for (int k = 0; k < steps; ++k) {
            const double a = 2.0 * std::numbers::pi * k / steps;
            out.push_back(centre + Point2d{radius * std::cos(a), radius * std::sin(a)});
        }
        return out;
    }

    std::vector<Point2d> shifted(std::vector<Point2d> points, Point2d by) {
        for (Point2d& p : points) {
            p += by;
        }
        return points;
    }

    void appendLittle(std::vector<std::uint8_t>& out, std::uint32_t value) {
        for (int k = 0; k < 4; ++k) {
            out.push_back(static_cast<std::uint8_t>(value >> (8 * k)));
        }
    }

    /// The scene as a binary glTF file: millimetres, z up, turned into glTF's
    /// metres, y up, by the root node.
    std::vector<std::uint8_t> glb(const std::vector<Mesh>& meshes, const std::vector<Material>& materials) {
        std::vector<std::uint8_t> buffer;
        std::string accessors;
        std::string views;
        std::string meshText;
        std::string nodes = "{\"name\":\"SolderReflow\",\"matrix\":[0.001,0,0,0,0,0,-0.001,0,0,0.001,0,0,0,0,0,1],\"children\":[";
        std::size_t accessor = 0;
        const auto put = [&](const void* data, std::size_t bytes, int target) {
            const std::size_t offset = buffer.size();
            buffer.insert(buffer.end(), static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + bytes);
            while (buffer.size() % 4 != 0) {
                buffer.push_back(0);
            }
            views += std::format("{}{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{},\"target\":{}}}", views.empty() ? "" : ",", offset, bytes, target);
        };
        for (std::size_t m = 0; m < meshes.size(); ++m) {
            const Mesh& mesh = meshes[m];
            std::vector<float> positions;
            std::vector<float> normals;
            std::array<float, 3> low{1e30f, 1e30f, 1e30f};
            std::array<float, 3> high{-1e30f, -1e30f, -1e30f};
            for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
                for (int k = 0; k < 3; ++k) {
                    const auto v = static_cast<float>(mesh.positions[i][static_cast<std::size_t>(k)]);
                    positions.push_back(v);
                    low[static_cast<std::size_t>(k)] = std::min(low[static_cast<std::size_t>(k)], v);
                    high[static_cast<std::size_t>(k)] = std::max(high[static_cast<std::size_t>(k)], v);
                    normals.push_back(static_cast<float>(mesh.normals[i][static_cast<std::size_t>(k)]));
                }
            }
            const std::size_t view = accessor;  // three views and accessors a mesh
            put(positions.data(), positions.size() * 4, 34962);
            put(normals.data(), normals.size() * 4, 34962);
            put(mesh.indices.data(), mesh.indices.size() * 4, 34963);
            accessors += std::format("{}{{\"bufferView\":{},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\",\"min\":[{},{},{}],\"max\":[{},{},{}]}},"
                                     "{{\"bufferView\":{},\"componentType\":5126,\"count\":{},\"type\":\"VEC3\"}},"
                                     "{{\"bufferView\":{},\"componentType\":5125,\"count\":{},\"type\":\"SCALAR\"}}",
                                     accessors.empty() ? "" : ",", view, mesh.positions.size(), low[0], low[1], low[2], high[0], high[1], high[2], view + 1,
                                     mesh.positions.size(), view + 2, mesh.indices.size());
            meshText += std::format("{}{{\"name\":\"{}\",\"primitives\":[{{\"attributes\":{{\"POSITION\":{},\"NORMAL\":{}}},\"indices\":{},\"material\":{}}}]}}",
                                    meshText.empty() ? "" : ",", mesh.name, view, view + 1, view + 2, mesh.material);
            accessor += 3;
            nodes += std::format("{}{}", m ? "," : "", m + 1);
        }
        nodes += "]}";
        for (std::size_t m = 0; m < meshes.size(); ++m) {
            nodes += std::format(",{{\"name\":\"{}\",\"mesh\":{}}}", meshes[m].name, m);
        }
        std::string materialText;
        for (const Material& material : materials) {
            materialText += std::format("{}{{\"name\":\"{}\",\"pbrMetallicRoughness\":{{\"baseColorFactor\":[{},{},{},{}],\"metallicFactor\":{},\"roughnessFactor\":{}}}}}",
                                        materialText.empty() ? "" : ",", material.name, material.colour[0], material.colour[1], material.colour[2],
                                        material.colour[3], material.metallic, material.roughness);
        }
        std::string json = std::format("{{\"asset\":{{\"version\":\"2.0\",\"generator\":\"qicad_solder_reflow\"}},\"scene\":0,\"scenes\":[{{\"nodes\":[0]}}],"
                                       "\"nodes\":[{}],\"meshes\":[{}],\"materials\":[{}],\"accessors\":[{}],\"bufferViews\":[{}],\"buffers\":[{{\"byteLength\":{}}}]}}",
                                       nodes, meshText, materialText, accessors, views, buffer.size());
        while (json.size() % 4 != 0) {
            json.push_back(' ');
        }
        std::vector<std::uint8_t> out;
        appendLittle(out, 0x46546C67u);
        appendLittle(out, 2);
        appendLittle(out, static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + buffer.size()));
        appendLittle(out, static_cast<std::uint32_t>(json.size()));
        appendLittle(out, 0x4E4F534Au);
        out.insert(out.end(), json.begin(), json.end());
        appendLittle(out, static_cast<std::uint32_t>(buffer.size()));
        appendLittle(out, 0x004E4942u);
        out.insert(out.end(), buffer.begin(), buffer.end());
        return out;
    }

    void show(const std::string& name, const reflow::Joint& joint, double seconds) {
        const reflow::Report& r = joint.report;
        std::cout << std::format("{}: {} triangles, {} levels, {} steps, {:.3f} s\n", name, joint.surface.triangles.size(), r.levels, r.steps, seconds);
        std::cout << std::format("  volume {:.6f} mm³ (target {:.6f}, error {:.2e})\n", r.volume, r.target, (r.volume - r.target) / r.target);
        std::cout << std::format("  height {:.4f} mm, pressure 2H = {:.4f} /mm, residual {:.1e}, sagitta {:.2e} mm\n", r.height, r.pressure, r.residual,
                                 r.sagitta);
        std::cout << std::format("  pad angle {:.2f}° to {:.2f}°, mean {:.2f}°\n", r.padAngleLow / degrees, r.padAngleHigh / degrees, r.padAngleMean / degrees);
        if (r.wallHigh > 0.0) {
            std::cout << std::format("  wall: climbs {:.4f} to {:.4f} mm, angle mean {:.2f}° (worst error {:.2f}°), wetted {:.4f} mm²\n", r.wallLow, r.wallHigh,
                                     r.wallAngleMean / degrees, r.wallAngleError / degrees, r.wetted);
        }
    }

    template <typename F>
    reflow::Joint timed(const std::string& name, F&& run) {
        const auto start = std::chrono::steady_clock::now();
        reflow::Joint joint = run();
        show(name, joint, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return joint;
    }

}  // namespace

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : "solderReflow.glb";
    // SAC305 under flux at about 250 °C: γ ≈ 0.45 N/m, ρ ≈ 7.0 g/cm³.
    reflow::Settings settings;
    settings.capillaryLength = 2.56;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.001;
    settings.maxLevels = 4;
    const double stencil = 0.12;
    const double metal = 0.5;
    const double copper = 0.035;

    std::vector<Material> materials{
        {"Laminate", {0.10, 0.22, 0.08, 1.0}, 0.0, 0.6},     {"Copper", {0.75, 0.42, 0.25, 1.0}, 1.0, 0.3},
        {"SAC305", {0.62, 0.62, 0.64, 1.0}, 1.0, 0.18},      {"Tin", {0.70, 0.70, 0.72, 1.0}, 1.0, 0.35},
        {"Ceramic body", {0.02, 0.02, 0.02, 1.0}, 0.0, 0.5}, {"Steel pin", {0.55, 0.55, 0.57, 1.0}, 1.0, 0.3},
    };
    std::vector<Mesh> meshes;
    Mesh laminate{"Laminate", 0, {}, {}, {}};
    Mesh pads{"Pads", 1, {}, {}, {}};

    // 1. A lone pad, an 0603's (0.75 × 0.95 mm, corners rounded by a
    // quarter of the narrower side), paste printed to its outline, and a
    // round test point (1.0 mm) beside it.
    const Point2d loneAt{-2.6, 0.0};
    const std::vector<Point2d> lone = roundRectangle({0.0, 0.0}, 0.75, 0.95, 0.75 * 0.25, 1e-4);
    double loneArea = 0.0;
    for (std::size_t i = 0; i < lone.size(); ++i) {
        loneArea += (lone[i].x() * lone[(i + 1) % lone.size()].y() - lone[(i + 1) % lone.size()].x() * lone[i].y()) / 2.0;
    }
    const reflow::Joint loneJoint = timed("lone 0603 pad", [&] { return reflow::dome(lone, loneArea * stencil * metal, settings); });
    meshes.push_back(smoothMesh("Solder lone pad", 2, placed(loneJoint.surface, Vector3d{loneAt.x(), loneAt.y(), 0.0})));
    addPrism(pads, shifted(lone, loneAt), -copper, 0.0);

    const Point2d roundAt{-2.6, 1.6};
    const double radius = 0.5;
    reflow::Settings noGravity = settings;
    noGravity.capillaryLength = 0.0;
    const double roundVolume = std::numbers::pi * radius * radius * stencil * metal;
    const reflow::Joint roundJoint = timed("round test point", [&] { return reflow::dome(circle({0.0, 0.0}, radius, 1e-5), roundVolume, noGravity); });
    {
        const double h = reflow::capHeight(radius, roundVolume);
        const double sphere = (radius * radius + h * h) / (2.0 * h);
        std::cout << std::format("  spherical cap: height {:.4f} mm, angle {:.2f}°, 2H = {:.4f} /mm\n", h, 2.0 * std::atan(h / radius) / degrees, 2.0 / sphere);
    }
    meshes.push_back(smoothMesh("Solder test point", 2, placed(roundJoint.surface, Vector3d{roundAt.x(), roundAt.y(), 0.0})));
    addPrism(pads, circle(roundAt, radius, 1e-3), -copper, 0.0);

    // 2. An 0603 (1608 metric) chip resistor: 1.6 × 0.8 × 0.45 mm, its
    // terminations 0.3 mm bands at each end, standing 0.05 mm off the pads
    // (KiCad's model stand-off).  Pads 0.75 × 0.95 mm from x = 0.5 (the
    // terminations' inner edges) to 1.25.  Its solder is the paste less what
    // fills the gap under the termination.
    const double standoff = 0.05;
    const double bodyHeight = 0.45;
    const std::vector<Point2d> padEdge{{0.5, -0.475}, {1.25, -0.475}, {1.25, 0.475}, {0.5, 0.475}};
    reflow::Wall termination;
    termination.profile = {{0.5, -0.4}, {0.8, -0.4}, {0.8, 0.4}, {0.5, 0.4}};
    termination.bottom = standoff;
    termination.top = standoff + bodyHeight;
    const double paste = 0.75 * 0.95 * stencil * metal;
    const double gap = 0.3 * 0.8 * standoff;
    std::cout << std::format("0603 paste {:.5f} mm³ reflowed, gap {:.5f}, fillet {:.5f}\n", paste, gap, paste - gap);
    const reflow::Joint chip = timed("0603 end fillet", [&] { return reflow::fillet(padEdge, termination, paste - gap, settings); });
    const Point2d chipAt{0.0, 0.0};
    meshes.push_back(smoothMesh("Solder R1 pad 2", 2, placed(chip.surface, Vector3d{chipAt.x(), chipAt.y(), 0.0})));
    meshes.push_back(smoothMesh("Solder R1 pad 1", 2, placed(chip.surface, Vector3d{chipAt.x(), chipAt.y(), 0.0}, true)));
    addPrism(pads, shifted(rectangle(0.5, -0.475, 1.25, 0.475), chipAt), -copper, 0.0);
    addPrism(pads, shifted(rectangle(-1.25, -0.475, -0.5, 0.475), chipAt), -copper, 0.0);
    Mesh terminations{"R1 terminations", 3, {}, {}, {}};
    addPrism(terminations, shifted(rectangle(0.5, -0.4, 0.8, 0.4), chipAt), standoff, standoff + bodyHeight);
    addPrism(terminations, shifted(rectangle(-0.8, -0.4, -0.5, 0.4), chipAt), standoff, standoff + bodyHeight);
    // The solder in the gap under each termination.
    Mesh gapSolder{"Solder R1 gaps", 2, {}, {}, {}};
    addPrism(gapSolder, shifted(rectangle(0.5, -0.4, 0.8, 0.4), chipAt), 0.0, standoff);
    addPrism(gapSolder, shifted(rectangle(-0.8, -0.4, -0.5, 0.4), chipAt), 0.0, standoff);
    Mesh body{"R1 body", 4, {}, {}, {}};
    addPrism(body, shifted(rectangle(-0.5, -0.38, 0.5, 0.38), chipAt), standoff + 0.01, standoff + bodyHeight - 0.01);

    // 3. A through-hole pin: 0.6 mm round, in a 1.0 mm hole with a 1.7 mm
    // ring, standing 1.5 mm proud; 0.12 mm³ of solder above the ring.
    const Point2d pinAt{2.8, 0.0};
    reflow::Wall pin;
    pin.radius = 0.3;
    pin.bottom = 0.0;
    pin.top = 1.5;
    const double thtVolume = 0.12;
    const reflow::Joint tht = timed("THT pin fillet", [&] { return reflow::fillet(circle({0.0, 0.0}, 0.85, 1e-5), pin, thtVolume, noGravity); });
    if (const auto meridian = reflow::axisymmetricFillet(0.3, 0.85, thtVolume, 30.0 * degrees)) {
        std::cout << std::format("  Young–Laplace meridian: climbs {:.4f} mm, ring angle {:.2f}°, 2H = {:.4f} /mm\n", meridian->climb,
                                 meridian->ringAngle / degrees, meridian->pressure);
    }
    meshes.push_back(smoothMesh("Solder J1 pin", 2, placed(tht.surface, Vector3d{pinAt.x(), pinAt.y(), 0.0})));
    {
        std::vector<Point2d> ring = circle(pinAt, 0.85, 1e-3);
        addPrism(pads, ring, -copper, 0.0);
    }
    Mesh pinMesh{"J1 pin", 5, {}, {}, {}};
    addPrism(pinMesh, circle(pinAt, 0.3, 1e-4), -1.0, 1.5);

    addPrism(laminate, rectangle(-3.6, -1.4, 4.0, 2.6), -1.0, -copper);
    meshes.push_back(std::move(laminate));
    meshes.push_back(std::move(pads));
    meshes.push_back(std::move(terminations));
    meshes.push_back(std::move(gapSolder));
    meshes.push_back(std::move(body));
    meshes.push_back(std::move(pinMesh));

    const std::vector<std::uint8_t> data = glb(meshes, materials);
    std::ofstream file(out, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    std::cout << "wrote " << out << '\n';
    return 0;
}
