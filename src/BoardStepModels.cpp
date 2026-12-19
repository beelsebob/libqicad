/// @file
/// Footprints' 3D models in a board's STEP model, as docs/STEP Export.md
/// describes them: which footprints and models are exported, where a model's
/// file is found, which STEP file stands in for a VRML one, and where the
/// model goes.  The files are read here (Detail/StepSource.cpp) and copied
/// into the assembly by Detail/Step.cpp.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <zlib.h>

#include "Detail/EmbeddedData.hpp"
#include "Detail/Files.hpp"
#include "Detail/Paths.hpp"
#include "Detail/StepModels.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/LibraryTable/Variables.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/FootprintLibraries.hpp"

namespace qicad::detail {

    namespace fs = std::filesystem;

    bool wildcard(std::string_view pattern, std::string_view text) {
        std::size_t p = 0;
        std::size_t t = 0;
        std::size_t star = std::string_view::npos;
        std::size_t mark = 0;
        while (t < text.size()) {
            if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                ++p;
                ++t;
            } else if (p < pattern.size() && pattern[p] == '*') {
                star = p++;
                mark = t;
            } else if (star != std::string_view::npos) {
                p = star + 1;
                t = ++mark;
            } else {
                return false;
            }
        }
        while (p < pattern.size() && pattern[p] == '*') {
            ++p;
        }
        return p == pattern.size();
    }

    namespace {

        constexpr double standoff = modelStandoff;

        /// The STEP files tried in place of a VRML one, by extension, in order (docs/STEP Export.md).
        constexpr std::array<std::string_view, 15> substitutes = {"stp",  "step", "STP",     "STEP",   "Stp",  "Step", "stpz", "stpZ",
                                                                  "STPZ", "step.gz", "stp.gz", "iges", "IGES", "igs",  "IGS"};

        constexpr std::string_view embeddedScheme = "kicad-embed://";

        std::string lowered(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        /// The format of a footprint's 3D model.
        enum class Format { Step, Vrml, Iges };

        /// A model's format by its name's extension; any other is taken for STEP.
        Format formatOf(std::string_view name) {
            const std::string lower = lowered(name);
            for (const std::string_view ending : {".wrl", ".wrz", ".wrl.gz"}) {
                if (lower.ends_with(ending)) {
                    return Format::Vrml;
                }
            }
            for (const std::string_view ending : {".igs", ".iges"}) {
                if (lower.ends_with(ending)) {
                    return Format::Iges;
                }
            }
            return Format::Step;
        }

        /// `bytes`, gunzipped when they are gzipped.
        Result<std::string> inflated(std::string bytes) {
            if (bytes.size() < 2 || static_cast<unsigned char>(bytes[0]) != 0x1f || static_cast<unsigned char>(bytes[1]) != 0x8b) {
                return bytes;
            }
            z_stream stream{};
            if (inflateInit2(&stream, 15 + 32) != Z_OK) {
                return std::unexpected(Error{ErrorCode::InvalidArchive, "cannot start decompressing"});
            }
            std::string out;
            std::array<char, 1 << 16> buffer{};
            stream.next_in = reinterpret_cast<Bytef*>(bytes.data());
            stream.avail_in = static_cast<uInt>(bytes.size());
            int status = Z_OK;
            while (status == Z_OK) {
                stream.next_out = reinterpret_cast<Bytef*>(buffer.data());
                stream.avail_out = static_cast<uInt>(buffer.size());
                status = inflate(&stream, Z_NO_FLUSH);
                out.append(buffer.data(), buffer.size() - stream.avail_out);
                if (status == Z_STREAM_END && stream.avail_in > 0) {
                    // Another gzip member follows.
                    status = inflateReset(&stream);
                }
            }
            inflateEnd(&stream);
            if (status != Z_STREAM_END) {
                return std::unexpected(Error{ErrorCode::InvalidArchive, "its gzip data is damaged"});
            }
            return out;
        }

        /// The value of the footprint field `name`, as stored.
        std::optional<std::string> fieldOf(const board::FootprintInstanceItem& footprint, std::string_view name) {
            for (const auto& child : footprint.footprint.items) {
                if (const auto* field = qicad::getIf<board::FootprintProperty>(&child); field && field->name == name) {
                    return field->attributes.text.text;
                }
            }
            return std::nullopt;
        }

        const EmbeddedFile* embeddedNamed(const std::vector<EmbeddedFileEntry>& files, std::string_view name) {
            for (const auto& entry : files) {
                if (const auto* file = std::get_if<EmbeddedFile>(&entry); file && file->name == name) {
                    return file;
                }
            }
            return nullptr;
        }

        /// A model's file: on disk, or embedded.
        struct Located {
            std::optional<fs::path> path;
            const EmbeddedFile* embedded = nullptr;

            [[nodiscard]] std::string name() const { return embedded ? embedded->name : toUtf8(path->filename()); }
        };

        /// A STEP file to place, whether it stands in for a VRML one, and
        /// where it was found (`kicad-embed://<name>` for an embedded one).
        struct Loaded {
            std::shared_ptr<const step::Source> source;
            bool substituted = false;
            fs::path resolved;
        };

        fs::path resolvedPath(const Located& located) {
            return located.embedded ? fromUtf8(std::string(embeddedScheme) + located.embedded->name) : *located.path;
        }

        /// Finds footprints' 3D models, and reads each once.
        class Models {
        public:
            Models(const Board& board, const Environment& environment, const board::StepOptions& options, std::vector<board::StepWarning>* warnings)
                : _board(board), _environment(environment), _options(options), _warnings(warnings) {
                _variables = environment.environmentVariables;
                std::optional<fs::path> project;
                if (environment.projectPath) {
                    project = environment.projectPath->parent_path();
                } else if (environment.boardPath) {
                    project = environment.boardPath->parent_path();  // this library's convention
                }
                if (project) {
                    std::error_code ec;
                    const fs::path absolute = fs::absolute(*project, ec);
                    _projectDirectory = (ec ? *project : absolute).lexically_normal();
                    _variables.try_emplace("KIPRJMOD", toUtf8(*_projectDirectory));
                }
                const std::string modelVariable = std::string(libraryPaths::variablePrefix) + "3DMODEL_DIR";
                if (const auto found = _variables.find(modelVariable); found != _variables.end() && !found->second.empty()) {
                    _modelDirectory = fromUtf8(found->second);
                } else if (environment.useProcessEnvironment) {
                    if (const char* value = std::getenv(modelVariable.c_str()); value && *value) {
                        _modelDirectory = fromUtf8(value);
                    }
                }
            }

            /// The STEP file `model` of `footprint` names, or none (with a warning).
            std::optional<Loaded> load(const board::FootprintInstanceItem& footprint, const board::Model3D& model) {
                const auto warn = [&](const std::string& why) { this->warn(footprint, model, why); };
                auto located = locate(footprint, model.path);
                if (!located) {
                    warn(located.error().message);
                    return std::nullopt;
                }
                const Format format = formatOf(located->name());
                if (format == Format::Iges) {
                    warn("is an IGES file, which this library cannot copy into a STEP file");
                    return std::nullopt;
                }
                if (format == Format::Vrml) {
                    if (!_options.substituteModels) {
                        warn("is a VRML file, which has no mechanical geometry");
                        return std::nullopt;
                    }
                    std::string why = "is a VRML file and no STEP file with its basename was found";
                    fs::path resolved;
                    if (auto substitute = substituteFor(footprint, *located, why, resolved)) {
                        return Loaded{std::move(substitute), true, std::move(resolved)};
                    }
                    warn(why);
                    return std::nullopt;
                }
                auto source = read(*located);
                if (!source) {
                    warn(std::format("cannot be read as a STEP file: {}", source.error().message));
                    return std::nullopt;
                }
                return Loaded{std::move(*source), false, resolvedPath(*located)};
            }

            /// Says why a footprint's model was left out, once for each footprint,
            /// model and reason.
            void warn(const board::FootprintInstanceItem& footprint, const board::Model3D& model, const std::string& why) {
                if (_warnings && _warned.insert(std::format("{}\n{}\n{}", static_cast<const void*>(&footprint), model.path, why)).second) {
                    _warnings->push_back(board::StepWarning{fieldOf(footprint, "Reference").value_or(""), footprint.position().position, model.path, why});
                }
            }

        private:
            /// `text` with its text and environment variables expanded.
            libraryTable::ExpandedUri expanded(std::string_view text) const {
                Environment plain = _environment;
                plain.expandEnvironmentVariables = false;
                const std::string variables = _environment.project ? _environment.project->expandTextVariables(text, plain)
                                                                   : Project().expandTextVariables(text, plain);
                return libraryTable::expandUri(variables, _variables, _environment.useProcessEnvironment, libraryPaths::historicalAlias);
            }

            /// The directory of `footprint`'s library, when the libraries know it.
            std::optional<fs::path> libraryDirectory(const board::FootprintInstanceItem& footprint) const {
                const std::string& id = footprint.footprint.libraryId;
                const std::size_t colon = id.find(':');
                if (!_environment.footprintLibraries || colon == std::string::npos) {
                    return std::nullopt;
                }
                const auto* library = _environment.footprintLibraries->libraries().find(std::string_view(id).substr(0, colon));
                if (!library || library->availability != libraryTable::Availability::Available) {
                    return std::nullopt;
                }
                return fromUtf8(library->uri.text);
            }

            Result<Located> locate(const board::FootprintInstanceItem& footprint, std::string_view text) const {
                const libraryTable::ExpandedUri expansion = expanded(text);
                const std::string& path = expansion.text;
                if (std::string_view(path).starts_with(embeddedScheme)) {
                    const std::string_view name = std::string_view(path).substr(embeddedScheme.size());
                    if (const EmbeddedFile* file = embeddedNamed(footprint.footprint.embeddedFiles, name)) {
                        return Located{std::nullopt, file};
                    }
                    if (const EmbeddedFile* file = embeddedNamed(_board.embeddedFiles(), name)) {
                        return Located{std::nullopt, file};
                    }
                    return std::unexpected(Error{ErrorCode::IoError, "is embedded in neither the footprint nor the board"});
                }
                const fs::path file = fromUtf8(path);
                std::vector<fs::path> candidates;
                if (file.is_absolute()) {
                    candidates.push_back(file);
                } else {
                    candidates.push_back(file);
                    if (_projectDirectory) {
                        candidates.push_back(*_projectDirectory / file);
                    }
                    if (const auto library = libraryDirectory(footprint)) {
                        candidates.push_back(*library / file);
                    }
                    if (_modelDirectory) {
                        candidates.push_back(*_modelDirectory / file);
                    }
                }
                for (const fs::path& candidate : candidates) {
                    std::error_code ec;
                    if (fs::is_regular_file(candidate, ec)) {
                        return Located{candidate.lexically_normal(), nullptr};
                    }
                }
                // An installed 3D model library named as the directory it is in.
                if (_environment.installedLibraries && file.has_parent_path()) {
                    const std::string directory = toUtf8(file.parent_path().filename());
                    constexpr std::string_view suffix = ".3dshapes";
                    if (directory.size() > suffix.size() && directory.ends_with(suffix)) {
                        if (auto found = _environment.installedLibraries->findModel(std::string_view(directory).substr(0, directory.size() - suffix.size()),
                                                                                   file.filename())) {
                            return Located{found->lexically_normal(), nullptr};
                        }
                    }
                }
                std::string why = "was not found";
                for (const std::string& name : expansion.unresolved) {
                    why += std::format(" (${{{}}} has no value)", name);
                }
                return std::unexpected(Error{ErrorCode::IoError, why});
            }

            /// The STEP file standing in for the VRML one `vrml`, or none,
            /// `why` saying why when there is a reason beyond its absence.
            std::shared_ptr<const step::Source> substituteFor(const board::FootprintInstanceItem& footprint, const Located& vrml, std::string& why,
                                                              fs::path& resolved) {
                const auto attempt = [&](const Located& candidate, std::string_view extension) -> std::shared_ptr<const step::Source> {
                    if (formatOf(std::string(".") + std::string(extension)) == Format::Iges) {
                        why = std::format("is a VRML file and its stand-in {} is an IGES file, which this library cannot copy into a STEP file", candidate.name());
                        return nullptr;
                    }
                    auto source = read(candidate);
                    if (!source) {
                        why = std::format("is a VRML file and its stand-in {} cannot be read as a STEP file: {}", candidate.name(), source.error().message);
                        return nullptr;
                    }
                    resolved = resolvedPath(candidate);
                    return *source;
                };
                if (vrml.embedded) {
                    // Embedded files of the same basename, the footprint's first.
                    const std::string& name = vrml.embedded->name;
                    const std::string base = name.substr(0, name.rfind('.'));
                    std::vector<const EmbeddedFile*> alternatives;
                    for (const auto* files : {&footprint.footprint.embeddedFiles, &_board.embeddedFiles()}) {
                        for (const auto& entry : *files) {
                            const auto* file = std::get_if<EmbeddedFile>(&entry);
                            if (file && file->name != name && file->name.rfind('.') != std::string::npos && file->name.substr(0, file->name.rfind('.')) == base) {
                                alternatives.push_back(file);
                            }
                        }
                    }
                    for (const std::string_view extension : substitutes) {
                        for (const EmbeddedFile* file : alternatives) {
                            if (std::string_view(file->name).substr(file->name.rfind('.') + 1) == extension) {
                                if (auto source = attempt(Located{std::nullopt, file}, extension)) {
                                    return source;
                                }
                                break;
                            }
                        }
                    }
                    return nullptr;
                }
                const fs::path directory = vrml.path->parent_path();
                const std::string base = toUtf8(vrml.path->stem());
                for (const std::string_view extension : substitutes) {
                    const fs::path candidate = directory / fromUtf8(base + "." + std::string(extension));
                    std::error_code ec;
                    if (fs::is_regular_file(candidate, ec)) {
                        if (auto source = attempt(Located{candidate, nullptr}, extension)) {
                            return source;
                        }
                    }
                }
                return nullptr;
            }

            /// The STEP file at `located`, read once.
            Result<std::shared_ptr<const step::Source>> read(const Located& located) {
                const std::string key = located.embedded ? std::format("embedded {}", static_cast<const void*>(located.embedded)) : "file " + toUtf8(*located.path);
                if (const auto found = _cache.find(key); found != _cache.end()) {
                    return found->second;
                }
                const auto load = [&]() -> Result<std::shared_ptr<const step::Source>> {
                    Result<std::string> bytes = std::unexpected(Error{});
                    if (located.embedded) {
                        auto contents = embeddedContents(*located.embedded);
                        if (!contents) {
                            return std::unexpected(contents.error());
                        }
                        bytes = std::move(contents->bytes);
                    } else {
                        bytes = readFile(*located.path);
                    }
                    if (!bytes) {
                        return std::unexpected(bytes.error());
                    }
                    auto text = inflated(std::move(*bytes));
                    if (!text) {
                        return std::unexpected(text.error());
                    }
                    auto source = step::Source::parse(*text);
                    if (!source) {
                        return std::unexpected(source.error());
                    }
                    return std::make_shared<const step::Source>(std::move(*source));
                };
                return _cache.emplace(key, load()).first->second;
            }

            const Board& _board;
            const Environment& _environment;
            const board::StepOptions& _options;
            std::vector<board::StepWarning>* _warnings;
            StringMap _variables;
            std::optional<fs::path> _projectDirectory;
            std::optional<fs::path> _modelDirectory;
            std::map<std::string, Result<std::shared_ptr<const step::Source>>> _cache;
            std::set<std::string> _warned;
        };

        bool attribute(const board::FootprintInstanceItem& footprint, std::string_view name) {
            return std::ranges::find(footprint.footprint.attributes, name) != footprint.footprint.attributes.end();
        }

        Matrix4x4d rotation(const Vector3d& axis, double degrees) { return geo::rotationMatrix(axis, Angled(degrees, AngleUnit::Degrees)); }

        /// Where `model` of `footprint` goes (docs/STEP Export.md), but for its scale.
        Matrix4x4d placementOf(const board::FootprintInstanceItem& footprint, const board::Model3D& model, const StepFrame& frame) {
            const Vector3d x(1.0, 0.0, 0.0);
            const Vector3d y(0.0, 1.0, 0.0);
            const Vector3d z(0.0, 0.0, 1.0);
            const Vector3d turns = model.rotate.value_or(Vector3d(0.0, 0.0, 0.0));
            Matrix4x4d out = rotation(z, -turns.z()) * rotation(y, -turns.y()) * rotation(x, -turns.x());
            const Vector3d offset = model.offset.value_or(Vector3d(0.0, 0.0, 0.0));
            if (footprint.layer() == "B.Cu") {
                out = geo::scaleMatrix(Vector3d(1.0, -1.0, -1.0)) * geo::translationMatrix(offset + Vector3d(0.0, 0.0, standoff - frame.back)) * out;
            } else {
                out = geo::translationMatrix(offset + Vector3d(0.0, 0.0, standoff + frame.front)) * out;
            }
            const Point2d anchor = geo::transformPoint(frame.board, footprint.position().position);
            return geo::translationMatrix(Vector3d(anchor.x(), anchor.y(), 0.0)) * rotation(z, footprint.position().angle.degrees()) * out;
        }

    }  // namespace

    bool footprintSelected(const board::FootprintInstanceItem& footprint, const board::StepOptions& options) {
        if (!options.componentFilter.empty()) {
            const std::string reference = fieldOf(footprint, "Reference").value_or("");
            if (!std::ranges::any_of(options.componentFilter, [&](const std::string& pattern) { return wildcard(pattern, reference); })) {
                return false;
            }
        }
        if (!options.includeUnspecified && !attribute(footprint, "smd") && !attribute(footprint, "through_hole")) {
            return false;
        }
        if (!options.includeDnp) {
            bool dnp = attribute(footprint, "dnp");
            if (options.variant) {
                for (const auto& child : footprint.footprint.items) {
                    if (const auto* variant = qicad::getIf<board::FootprintVariant>(&child); variant && variant->name == *options.variant) {
                        dnp = variant->dnp.value_or(dnp);
                    }
                }
            }
            if (dnp) {
                return false;
            }
        }
        return true;
    }

    std::vector<step::Component> stepComponents(const Board& board, const Environment& environment, const board::StepOptions& options,
                                                const StepFrame& frame, std::vector<board::StepWarning>* warnings) {
        std::vector<step::Component> out;
        if (!options.components || options.boardOnly) {
            return out;
        }
        Models models(board, environment, options, warnings);
        std::map<std::pair<const step::Source*, double>, std::size_t> components;
        for (const board::Item& item : board.items()) {
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            if (!footprint || !footprintSelected(*footprint, options)) {
                continue;
            }
            // A footprint naming no model at all (a hidden one is left out
            // by choice, and says nothing).
            const bool named = std::ranges::any_of(footprint->footprint.items, [](const auto& child) {
                const auto* model = qicad::getIf<board::Model3D>(&child);
                return model && !model->path.empty();
            });
            if (!named && warnings) {
                const std::string& id = footprint->footprint.libraryId;
                warnings->push_back(board::StepWarning{fieldOf(*footprint, "Reference").value_or(""), footprint->position().position, {},
                                                       id.empty() ? std::string("the footprint has no 3D model")
                                                                  : std::format("the footprint {} has no 3D model", id)});
            }
            for (const auto& child : footprint->footprint.items) {
                const auto* model = qicad::getIf<board::Model3D>(&child);
                if (!model || model->hide.value_or(false) || model->path.empty()) {
                    continue;
                }
                auto loaded = models.load(*footprint, *model);
                if (!loaded) {
                    continue;
                }
                double scale = 1.0;
                if (!loaded->substituted && model->scale) {
                    const Vector3d& s = *model->scale;
                    if (s.x() != s.y() || s.y() != s.z()) {
                        models.warn(*footprint, *model, std::format("is scaled unevenly ({} {} {}), which cannot be written exactly", s.x(), s.y(), s.z()));
                        continue;
                    }
                    if (!(s.x() > 0.0)) {
                        models.warn(*footprint, *model, std::format("has a scale of {}, which is not positive", s.x()));
                        continue;
                    }
                    scale = s.x();
                }
                if (scale != 1.0 && std::ranges::any_of(loaded->source->contexts(), [](const step::Source::Context& c) { return !c.millimetres; })) {
                    models.warn(*footprint, *model, "is scaled and has a length unit this library cannot scale");
                    continue;
                }
                const auto key = std::pair{loaded->source.get(), scale};
                auto [found, added] = components.try_emplace(key, out.size());
                if (added) {
                    out.push_back(step::Component{loaded->source, scale, {}});
                }
                const std::string reference = fieldOf(*footprint, "Reference").value_or("");
                // Named for its file, in its component's folder.
                std::string name = model->path;
                if (const auto slash = name.find_last_of("/\\"); slash != std::string::npos) {
                    name.erase(0, slash + 1);
                }
                if (const auto dot = name.find('.'); dot != std::string::npos && dot > 0) {
                    name.erase(dot);
                }
                out[found->second].instances.push_back(step::Instance{name, reference, placementOf(*footprint, *model, frame),
                                                                      {"PCB", "Components", reference.empty() ? std::string("unreferenced component") : reference},
                                                                      footprint->position().position, model->path, footprint->id,
                                                                      footprint->layer() == "B.Cu", loaded->resolved});
            }
        }
        return out;
    }

}  // namespace qicad::detail
