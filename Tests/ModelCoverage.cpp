/// @file
/// Meshes every STEP file of an installed KiCad 3D model library as the glTF
/// export meshes footprints' models (StepGeometry.hpp, StepMeshing.hpp), and
/// reports how many files read, how many mesh into closed solids of positive
/// volume with nothing left out, and how long it took.  Fails when too few do
/// or it takes too long; exits with 77 (skipped) when no library is found.
///
///   qicad_model_coverage [LIBRARY_DIRECTORY]
///
/// The library is the argument, else QICAD_MODEL_LIBRARY, else where KiCad
/// installs it on macOS, Linux and Windows.
///
/// Then exports Tests/Data/Step/components.kicad_pcb, a board of footprints
/// whose models are the library's, to glTF, and fails unless every footprint's
/// model is placed, with no warning.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/StepGeometry.hpp"
#include "Detail/StepMeshing.hpp"
#include "Detail/StepSource.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"

namespace fs = std::filesystem;
namespace step = qicad::detail::step;

namespace {

    /// How far a triangle may stray from its face, in millimetres.
    constexpr double maxError = 0.01;
    /// The share of files that must mesh cleanly.
    constexpr double leastClean = 0.99;
    /// The longest the whole library may take, in seconds of wall time.
    constexpr double longest = 900.0;

    struct Outcome {
        fs::path path;
        bool read = false;
        std::string why;
        std::size_t bodies = 0;
        std::size_t triangles = 0;
        /// Sides of closed bodies' triangles with no matching side the other way.
        std::size_t open = 0;
        /// Closed bodies enclosing no positive volume.
        std::size_t inverted = 0;
        std::vector<std::string> problems;
        double seconds = 0.0;

        [[nodiscard]] bool clean() const { return read && open == 0 && inverted == 0 && problems.empty(); }
    };

    std::optional<fs::path> library(int argc, char** argv) {
        std::vector<fs::path> candidates;
        if (argc > 1) {
            candidates.emplace_back(argv[1]);
        } else {
            if (const char* given = std::getenv("QICAD_MODEL_LIBRARY"); given && *given) {
                candidates.emplace_back(given);
            }
            candidates.emplace_back("/Applications/KiCad/KiCad.app/Contents/SharedSupport/3dmodels");
            candidates.emplace_back("/usr/share/kicad/3dmodels");
            candidates.emplace_back("/usr/local/share/kicad/3dmodels");
            candidates.emplace_back("C:/Program Files/KiCad/share/kicad/3dmodels");
        }
        for (const fs::path& candidate : candidates) {
            std::error_code error;
            if (fs::is_directory(candidate, error)) {
                return candidate;
            }
        }
        return std::nullopt;
    }

    Outcome meshed(const fs::path& path) {
        const auto start = std::chrono::steady_clock::now();
        Outcome out;
        out.path = path;
        std::ifstream in(path, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        const auto source = step::Source::parse(text.str());
        if (!source) {
            out.why = source.error().message;
        } else {
            out.read = true;
            const step::Geometry geometry = step::geometryOf(*source);
            out.problems = geometry.problems;
            step::Mesher mesher(geometry, maxError);
            out.bodies = geometry.bodies.size();
            for (std::size_t b = 0; b < geometry.bodies.size(); ++b) {
                const step::Triangles triangles = mesher.body(b);
                out.triangles += triangles.triangles.size();
                if (!std::ranges::all_of(geometry.bodies[b].shells, [](const step::Geometry::Shell& shell) { return shell.closed; })) {
                    continue;
                }
                // Corners at the same place are one; each side must have its
                // twin the other way, as often.
                std::map<std::array<double, 3>, std::size_t> welded;
                std::vector<std::size_t> id;
                id.reserve(triangles.positions.size());
                for (const qicad::Vector3d& p : triangles.positions) {
                    id.push_back(welded.try_emplace({p.x(), p.y(), p.z()}, welded.size()).first->second);
                }
                std::map<std::pair<std::size_t, std::size_t>, int> sides;
                double volume = 0.0;
                for (const auto& t : triangles.triangles) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        ++sides[{id[t[k]], id[t[(k + 1) % 3]]}];
                    }
                    volume += triangles.positions[t[0]].dot(triangles.positions[t[1]].cross(triangles.positions[t[2]])) / 6.0;
                }
                for (const auto& [side, count] : sides) {
                    const auto back = sides.find({side.second, side.first});
                    out.open += back == sides.end() || back->second != count ? 1U : 0U;
                }
                out.inverted += !triangles.triangles.empty() && !(volume > 0.0) ? 1U : 0U;
            }
            for (const std::string& problem : mesher.problems()) {
                if (std::ranges::find(out.problems, problem) == out.problems.end()) {
                    out.problems.push_back(problem);
                }
            }
        }
        out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return out;
    }

}  // namespace

namespace {

    /// Exports the board of stock footprints with `library` as its models'
    /// directory; true when every footprint's model is placed, unwarned.
    bool placesComponents(const fs::path& library) {
        const fs::path path = fs::path(QICAD_TEST_DATA_DIR) / "Step" / "components.kicad_pcb";
        std::ifstream file(path);
        std::stringstream text;
        text << file.rdbuf();
        std::size_t footprints = 0;
        for (std::size_t at = text.str().find("(footprint "); at != std::string::npos; at = text.str().find("(footprint ", at + 1)) {
            ++footprints;
        }
        const auto board = qicad::Board::read(path);
        if (!board) {
            std::printf("FAIL: %s does not read\n", path.string().c_str());
            return false;
        }
        qicad::Environment environment;
        environment.useProcessEnvironment = false;
        environment.environmentVariables["KICAD10_3DMODEL_DIR"] = library.generic_string();
        std::vector<qicad::board::StepWarning> warnings;
        const auto start = std::chrono::steady_clock::now();
        const auto data = board->gltfData(environment, nullptr, {}, &warnings);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!data) {
            std::printf("FAIL: %s does not export to glTF\n", path.string().c_str());
            return false;
        }
        // The JSON chunk of the binary file, after its 12-byte header and the
        // chunk's length and type.
        std::uint32_t length = 0;
        std::memcpy(&length, data->data() + 12, sizeof(length));
        const auto document = nlohmann::json::parse(data->begin() + 20, data->begin() + 20 + static_cast<std::ptrdiff_t>(length));
        std::size_t placed = 0;
        for (const auto& node : document["nodes"]) {
            if (node.value("name", "") == "Components") {
                placed += node.value("children", nlohmann::json::array()).size();
            }
        }
        std::size_t triangles = 0;
        for (const auto& mesh : document["meshes"]) {
            for (const auto& primitive : mesh["primitives"]) {
                triangles += document["accessors"][primitive["indices"].get<std::size_t>()]["count"].get<std::size_t>() / 3;
            }
        }
        std::printf("%s: %zu of %zu footprints' models placed, %zu triangles, %.1f MB in %.2f s\n", path.filename().string().c_str(), placed,
                    footprints, triangles, static_cast<double>(data->size()) / 1e6, seconds);
        for (const auto& warning : warnings) {
            std::printf("  %s\n", warning.message().c_str());
        }
        if (placed != footprints || !warnings.empty()) {
            std::printf("FAIL: not every footprint's model is placed, unwarned\n");
            return false;
        }
        return true;
    }

}  // namespace

int main(int argc, char** argv) {
    const auto found = library(argc, argv);
    if (!found) {
        std::printf("skipped: no KiCad 3D model library (give one, or set QICAD_MODEL_LIBRARY)\n");
        return 77;
    }
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(*found, fs::directory_options::skip_permission_denied)) {
        std::string extension = entry.path().extension().string();
        std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (entry.is_regular_file() && (extension == ".step" || extension == ".stp")) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    if (files.empty()) {
        std::printf("skipped: no STEP files in %s\n", found->string().c_str());
        return 77;
    }

    const auto start = std::chrono::steady_clock::now();
    std::vector<Outcome> outcomes(files.size());
    std::atomic<std::size_t> done = 0;
    std::mutex printing;
    qicad::detail::threadPool().forEach(files.size(), [&](std::size_t i) {
        outcomes[i] = meshed(files[i]);
        if (const std::size_t count = ++done; count % 1000 == 0) {
            const std::scoped_lock lock(printing);
            std::printf("%zu of %zu files meshed\n", count, files.size());
            std::fflush(stdout);
        }
    });
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    std::size_t read = 0;
    std::size_t clean = 0;
    std::size_t open = 0;
    std::size_t inverted = 0;
    std::size_t withProblems = 0;
    std::size_t triangles = 0;
    double busy = 0.0;
    std::map<std::string, std::size_t> problems;
    for (const Outcome& outcome : outcomes) {
        read += outcome.read ? 1 : 0;
        clean += outcome.clean() ? 1U : 0U;
        open += outcome.open > 0 ? 1 : 0;
        inverted += outcome.inverted > 0 ? 1 : 0;
        withProblems += outcome.problems.empty() ? 0U : 1U;
        triangles += outcome.triangles;
        busy += outcome.seconds;
        for (const std::string& problem : outcome.problems) {
            ++problems[problem];
        }
    }
    const auto relative = [&](const fs::path& path) { return path.lexically_relative(*found).generic_string(); };
    std::printf("library %s\n", found->string().c_str());
    std::printf("%zu STEP files: %zu read; %zu meshed into closed solids of positive volume with nothing left out (%.2f%%)\n", files.size(), read, clean,
                100.0 * static_cast<double>(clean) / static_cast<double>(files.size()));
    std::printf("%zu with open edges, %zu with a solid of no positive volume, %zu leaving something out; %zu triangles at %g mm\n", open, inverted,
                withProblems, triangles, maxError);
    std::printf("%.1f s wall, %.1f s busy\n", wall, busy);
    for (const auto& [problem, count] : problems) {
        std::printf("  %zu file(s): %s\n", count, problem.c_str());
    }
    std::vector<const Outcome*> slowest;
    for (const Outcome& outcome : outcomes) {
        slowest.push_back(&outcome);
    }
    std::ranges::sort(slowest, [](const Outcome* a, const Outcome* b) { return a->seconds > b->seconds; });
    std::printf("slowest:\n");
    for (std::size_t i = 0; i < std::min<std::size_t>(5, slowest.size()); ++i) {
        std::printf("  %.2f s %s\n", slowest[i]->seconds, relative(slowest[i]->path).c_str());
    }
    std::printf("left over:\n");
    for (const Outcome& outcome : outcomes) {
        if (outcome.clean()) {
            continue;
        }
        std::string what;
        if (!outcome.read) {
            what = "not read: " + outcome.why;
        } else {
            if (outcome.open) {
                what += std::format("{} open edges", outcome.open);
            }
            if (outcome.inverted) {
                what += std::format("{}{} solids inside out", what.empty() ? "" : ", ", outcome.inverted);
            }
            for (const std::string& problem : outcome.problems) {
                what += (what.empty() ? "" : ", ") + problem;
            }
        }
        std::printf("  %s: %s\n", relative(outcome.path).c_str(), what.c_str());
    }

    bool ok = true;
    if (static_cast<double>(clean) < leastClean * static_cast<double>(files.size())) {
        std::printf("FAIL: fewer than %g%% of the files mesh cleanly\n", leastClean * 100.0);
        ok = false;
    }
    if (inverted > 0) {
        std::printf("FAIL: a closed solid encloses no positive volume\n");
        ok = false;
    }
    if (wall > longest) {
        std::printf("FAIL: the library took longer than %g s\n", longest);
        ok = false;
    }
    return placesComponents(*found) && ok ? 0 : 1;
}
