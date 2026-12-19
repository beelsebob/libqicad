/// @file
/// A board as a scene of meshes: see Board/Scene3d.hpp.
#include "QiCad/Board/Scene3d.hpp"

namespace qicad::board {

    namespace {

        /// Each triangle of `instance`'s mesh, placed by its transform.
        void placedTriangles(const Scene3d& scene, const MeshInstance& instance, const std::function<void(const PlacedTriangle&)>& visit) {
            if (instance.mesh >= scene.meshes.size()) {
                return;
            }
            const SceneMesh& mesh = scene.meshes[instance.mesh];
            const Matrix4x4d& m = instance.transform;
            const auto placed = [&](std::uint32_t index) {
                const Point3f& p = mesh.positions[index];
                Point3f out;
                for (std::size_t r = 0; r < 3; ++r) {
                    out[r] = static_cast<float>(m[0, r] * p[0] + m[1, r] * p[1] + m[2, r] * p[2] + m[3, r]);
                }
                return out;
            };
            for (const SceneMesh::Primitive& primitive : mesh.primitives) {
                for (std::size_t t = primitive.firstTriangle; t < std::size_t{primitive.firstTriangle} + primitive.triangleCount; ++t) {
                    if (3 * t + 2 >= mesh.indices.size()) {
                        break;
                    }
                    visit(PlacedTriangle{placed(mesh.indices[3 * t]), placed(mesh.indices[3 * t + 1]), placed(mesh.indices[3 * t + 2]), primitive.material});
                }
            }
        }

    }  // namespace

    void forEachTriangle(const Scene3d& scene, const ComponentModel& component, const std::function<void(const PlacedTriangle&)>& visit) {
        for (const MeshInstance& instance : component.parts) {
            placedTriangles(scene, instance, visit);
        }
    }

    void forEachTriangle(const Scene3d& scene, const BoardPart& part, const std::function<void(const PlacedTriangle&)>& visit) {
        for (const MeshInstance& instance : part.meshes) {
            placedTriangles(scene, instance, visit);
        }
    }

    void forEachTriangle(const Scene3d& scene, const std::function<void(const PlacedTriangle&)>& visit) {
        for (const BoardPart& part : scene.boardParts) {
            forEachTriangle(scene, part, visit);
        }
        for (const ComponentModel& component : scene.components) {
            forEachTriangle(scene, component, visit);
        }
    }

}  // namespace qicad::board
